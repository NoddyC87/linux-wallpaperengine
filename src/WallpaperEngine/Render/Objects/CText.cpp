#include "CText.h"
#include "CImage.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <vector>

#include <ft2build.h>
#include FT_FREETYPE_H

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "WallpaperEngine/Data/Model/DynamicValue.h"
#include "WallpaperEngine/Data/Model/Object.h"
#include "WallpaperEngine/Data/Model/UserSetting.h"
#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/Render/Camera.h"
#include "WallpaperEngine/Render/Wallpapers/CScene.h"
#include "WallpaperEngine/Scripting/ScriptEngine.h"

using namespace WallpaperEngine::Render::Objects;

namespace {
// TODO: Phase 2 – load font from wallpaper's materials/fonts/ using AssetLocator
// Phase 1 uses a system font instead of the font shipped by the wallpaper.
// Wallpaper Engine bundles .ttf files in `materials/fonts/`; wiring those in
// is deferred to Phase 2 along with dynamic/scripted text.
const std::vector<std::string> kFontCandidates = {
    "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
    "/usr/share/fonts/TTF/DejaVuSans.ttf",
    "/usr/share/fonts/dejavu/DejaVuSans.ttf",
    "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
};

const char* kVertexShader = R"glsl(
#version 330 core
layout(location = 0) in vec2 aPos;
layout(location = 1) in vec2 aUV;
uniform mat4 uMVP;
out vec2 vUV;
void main() {
    vUV = aUV;
    gl_Position = uMVP * vec4(aPos, 0.0, 1.0);
}
)glsl";

const char* kFragmentShader = R"glsl(
#version 330 core
in vec2 vUV;
uniform sampler2D uTexture;
uniform vec4 uColor;
out vec4 FragColor;
void main() {
    float coverage = texture(uTexture, vUV).r;
    FragColor = vec4(uColor.rgb, uColor.a * coverage);
}
)glsl";

GLuint compileShader (GLenum type, const char* source) {
    GLuint shader = glCreateShader (type);
    glShaderSource (shader, 1, &source, nullptr);
    glCompileShader (shader);

    GLint status = GL_FALSE;
    glGetShaderiv (shader, GL_COMPILE_STATUS, &status);
    if (status != GL_TRUE) {
	char log[1024];
	glGetShaderInfoLog (shader, sizeof (log), nullptr, log);
	sLog.error ("CText shader compile failed: ", log);
	glDeleteShader (shader);
	return 0;
    }
    return shader;
}
} // namespace

namespace {
void uploadMask (GLuint& texture, int width, int height, const std::vector<uint8_t>& pixels);
} // namespace

CText::CText (Wallpapers::CScene& scene, const Text& text) :
    CObject (scene, text), ScriptableObject (scene, text), m_text (text) {
    this->registerProperty ("color", *text.color->value);
    this->registerProperty ("alpha", *text.alpha->value);
    this->registerProperty ("origin", *text.origin->value);
    this->registerProperty ("scale", *text.scale->value);
    this->registerProperty ("visible", *text.visible->value);
    this->registerProperty ("pointSize", *text.pointSize->value);
    this->registerProperty ("text", *text.text->value);
    this->registerProperty ("pointSize", *text.pointSize->value);
}

CText::~CText () {
    if (m_layerHandle != Scripting::kInvalidLayerHandle) {
	this->getScene ().getScriptEngine ().destroyLayer (m_layerHandle);
	m_layerHandle = Scripting::kInvalidLayerHandle;
    }
    if (m_vbo != 0) {
	glDeleteBuffers (1, &m_vbo);
    }
    if (m_vao != 0) {
	glDeleteVertexArrays (1, &m_vao);
    }
    if (m_program != 0) {
	glDeleteProgram (m_program);
    }
    if (m_texture != 0) {
	glDeleteTextures (1, &m_texture);
    }
    for (GLuint* texture : { &m_outlineTexture, &m_shadowTexture, &m_whiteTexture }) {
	if (*texture != 0) {
	    glDeleteTextures (1, texture);
	}
    }
    if (m_ftFace != nullptr) {
	FT_Done_Face (m_ftFace);
    }
    if (m_ftLibrary != nullptr) {
	FT_Done_FreeType (m_ftLibrary);
    }
}

void CText::setup () {
    const bool scripted = m_text.text->value->getScriptSource ().has_value ();
    const auto& text = m_text.text->value->getString ();

    // Nothing to render and no script to produce text later → bail.
    if (text.empty () && !scripted) {
	return;
    }

    if (!initFreeType ()) {
	return;
    }

    if (!loadEmbeddedFont () && !loadSystemFont ()) {
	return;
    }

    m_requestedPixelSize = computeRequestedPixelSize ();
    m_lastPixelSize = computeEffectivePixelSize (m_requestedPixelSize);
    FT_Set_Pixel_Sizes (m_ftFace, 0, static_cast<FT_UInt> (m_lastPixelSize));

    buildShader ();
    // Scripted text may have an empty placeholder; use a single space so the
    // glyph texture has non-zero dimensions until the script produces a value.
    rebuildTextureFrom (text.empty () ? std::string (" ") : text);

    if (scripted) {
	initScriptLayer ();
    }

    if (m_text.style.background) {
	uploadMask (m_whiteTexture, 1, 1, { 255 });
    }

    m_valid = m_texture != 0 && m_program != 0 && m_vao != 0;

    if (m_valid) {
	this->ensureEffectLayer ();
    }
}

void CText::ensureEffectLayer () {
    if (m_text.effectLayer == nullptr) {
	return;
    }
    // Wallpaper Engine sizes the layer rect from the glyph bounds plus padding on both sides
    // (padding clamped to 512), not from the editor's "size" box (Research/NOTES.md, text layer
    // rect). Grow only, so a clock or day name changing length doesn't rebuild every frame.
    const glm::vec2 pad = glm::min (m_text.padding, glm::vec2 (512.0f));
    const glm::ivec2 needed = glm::max (glm::ivec2 (glm::ceil (m_quadSize + 2.0f * pad)), glm::ivec2 (4));
    if (m_effectLayer != nullptr && needed.x <= m_targetSize.x && needed.y <= m_targetSize.y) {
	return;
    }
    m_targetSize = glm::max (m_targetSize, needed);

    auto& layer = *m_text.effectLayer;
    layer.size = glm::vec2 (m_targetSize);
    layer.model->width = m_targetSize.x;
    layer.model->height = m_targetSize.y;

    const glm::vec2 size (m_targetSize);
    m_target
	= this->getScene ().create (m_text.targetName, TextureFormat_ARGB8888, TextureFlags_NoFlags, 1, size, size);
    m_effectLayer = std::make_unique<CImage> (this->getScene (), layer);
    m_effectLayer->setup ();
}

bool CText::initFreeType () {
    if (FT_Init_FreeType (&m_ftLibrary) == 0) {
	return true;
    }
    sLog.error ("CText: FT_Init_FreeType failed for object ", m_text.name);
    return false;
}

bool CText::loadEmbeddedFont () {
    // Wallpapers packed in .pkg don't expose physical paths, so we read the font
    // into memory and use FT_New_Memory_Face. m_fontData must outlive the face.
    // `systemfont_*` references signal "use a system font"; let the fallback handle them.
    if (m_text.font.empty () || m_text.font.rfind ("systemfont_", 0) == 0) {
	return false;
    }

    try {
	auto stream = getAssetLocator ().read (m_text.font);
	stream->seekg (0, std::ios::end);
	const auto size = stream->tellg ();
	stream->seekg (0, std::ios::beg);
	m_fontData.resize (static_cast<size_t> (size));
	stream->read (reinterpret_cast<char*> (m_fontData.data ()), size);

	if (FT_New_Memory_Face (
		m_ftLibrary, m_fontData.data (), static_cast<FT_Long> (m_fontData.size ()), 0, &m_ftFace
	    )
	    == 0) {
	    return true;
	}

	sLog.error ("CText: FT_New_Memory_Face failed for '", m_text.font, "', falling back to system font");
    } catch (const std::exception& e) {
	sLog.error ("CText: cannot read font '", m_text.font, "': ", e.what (), ", falling back to system font");
    }

    m_fontData.clear ();
    return false;
}

bool CText::loadSystemFont () {
    std::string fontPath;
    for (const auto& candidate : kFontCandidates) {
	if (std::filesystem::exists (candidate)) {
	    fontPath = candidate;
	    break;
	}
    }
    if (fontPath.empty ()) {
	sLog.error ("CText: no usable system font found");
	return false;
    }
    if (FT_New_Face (m_ftLibrary, fontPath.c_str (), 0, &m_ftFace) != 0) {
	sLog.error ("CText: FT_New_Face failed for ", fontPath);
	return false;
    }
    return true;
}

namespace {
// Wallpaper Engine sizes text at about four scene pixels per point. Measured from
// the bounding "size" the editor stores for each text object: rendering its text
// with its own font, 12 of 18 objects in 5 workshop scenes match at 3.9-4.3 px per
// point (median 4.07). Sizing glyphs at one pixel per point drew all text about
// four times too small.
constexpr float kScenePixelsPerPoint = 4.0f;
// Upper bound for the glyph pixel size, far above anything real scenes use
constexpr float kMaxPixelSize = 16384.0f;
// Lower bound for the glyph pixel size when rasterizing below the requested size
constexpr float kMinRasterPixelSize = 32.0f;
// Upper bound for one text bitmap's pixel count (16 MiB at one byte per pixel).
// The GL size limit is per side, so on its own it still allows bitmaps of
// several hundred MiB.
constexpr double kMaxTextPixels = 16.0 * 1024.0 * 1024.0;

// How much the text has to shrink to fit both limits (1 when it already fits)
float fitFactor (int width, int height, GLint maxTextureSize) {
    const double side = static_cast<double> (maxTextureSize) / static_cast<double> (std::max (width, height));
    const double area = std::sqrt (kMaxTextPixels / (static_cast<double> (width) * static_cast<double> (height)));
    return static_cast<float> (std::min ({ 1.0, side, area }));
}
} // namespace

float CText::computeRequestedPixelSize () const {
    // The glyph size in scene units, before the object's scale is applied in render()
    const float pixelSize = m_text.pointSize->value->getFloat () * kScenePixelsPerPoint;

    // a negative or NaN point size (e.g. from a script) can't be converted to unsigned
    if (!(pixelSize >= 1.0f)) {
	return 1.0f;
    }
    // +inf would make the quad stretch infinite; treat it as the cap
    if (!std::isfinite (pixelSize)) {
	return kMaxPixelSize;
    }

    return pixelSize;
}

unsigned int CText::computeEffectivePixelSize (float requested) const {
    // WE text objects often have a scale well below 1, which render() applies
    // to the quad. Rasterize closer to the size the text ends up at, so the
    // texture isn't heavily minified; rebuildTextureFrom() sizes the quad back
    // to the requested size, so only the texture resolution depends on the
    // scale, not the size on screen.
    // The scale is rounded up to a power of two: the texture is at most twice
    // the on-screen size, and an animated scale only re-rasterizes when it
    // crosses one. Scales of 1 and above rasterize at the requested size.
    // Include the parents' scale: that is the size the text ends up at.
    const glm::vec3 scale = CImage::resolveTransform (this->getScene (), m_text).scale;
    const float avgScale = (std::abs (scale.x) + std::abs (scale.y)) * 0.5f;
    float factor = 1.0f;
    if (avgScale > 0.0f && avgScale < 1.0f) {
	factor = std::exp2 (std::ceil (std::log2 (avgScale)));
    }

    // Small rasters round glyph metrics to whole pixels, and the quad would
    // magnify that error, so don't go below kMinRasterPixelSize.
    const float rasterSize = std::max (requested * factor, std::min (requested, kMinRasterPixelSize));
    return static_cast<unsigned int> (std::clamp (rasterSize, 1.0f, kMaxPixelSize));
}

void CText::initScriptLayer () {
    const auto& script = m_text.text->value->getScriptSource ();

    if (!script.has_value ()) {
	return;
    }

    m_layerHandle = this->getScene ().getScriptEngine ().createLayerScript (
	*script, m_text.text->value->getProperties (), m_text.text->value->getString ()
    );

    if (m_layerHandle == Scripting::kInvalidLayerHandle) {
	sLog.error ("CText: createLayerScript failed for '", m_text.name, "'");
    }
}

CText::TextExtent CText::measureText (const std::string& text) const {
    // Measures the text at the face's current pixel size.
    // penX is 64-bit so a very long line at a huge size can't overflow.
    FT_GlyphSlot slot = m_ftFace->glyph;
    int64_t penX = 0;
    int maxAscent = 0;
    int maxDescent = 0;

    for (unsigned char c : text) {
	if (FT_Load_Char (m_ftFace, static_cast<FT_ULong> (c), FT_LOAD_RENDER) != 0) {
	    continue;
	}
	penX += slot->advance.x >> 6;
	maxAscent = std::max (maxAscent, slot->bitmap_top);
	maxDescent = std::max (maxDescent, static_cast<int> (slot->bitmap.rows) - slot->bitmap_top);
    }

    // Wallpaper Engine's text line is 1.25 x the pixel size tall whatever the font: the editor's
    // stored box (minus 2 x padding when the layer has effects) is 1.22-1.25 x the size for every
    // text layer in Audi F1, Vice City Landscape and Lonely Cat (e.g. 620 px for the 496 px Audi
    // clock, whose ink is ~380 px). Effects such as Perspective rely on that headroom. The spare
    // height goes above the ascender (the Audi clock then sits where it does in Wallpaper
    // Engine screenshots); never cut off ink that sticks out of the line.
    if (m_ftFace->size != nullptr) {
	const int fontAscent = static_cast<int> (m_ftFace->size->metrics.ascender >> 6);
	const int fontDescent = static_cast<int> (-(m_ftFace->size->metrics.descender >> 6));
	const int line = static_cast<int> (std::lround (1.25 * m_ftFace->size->metrics.y_ppem));
	const int ascent = fontAscent + std::max (0, line - fontAscent - fontDescent);
	maxAscent = std::max (maxAscent, ascent);
	maxDescent = std::max (maxDescent, line - ascent);
    }

    return {
	static_cast<int> (std::clamp<int64_t> (penX, 1, std::numeric_limits<int>::max ())),
	std::max (1, maxAscent + maxDescent),
	maxAscent,
    };
}

bool CText::shrinkToTextureLimit (const std::string& text, TextExtent& extent, glm::vec2& kept) {
    // A long line at a large point size can exceed the GPU's texture size limit,
    // and glTexImage2D would then fail and leave the text blank, or need a huge
    // bitmap. Rasterize at a smaller pixel size instead; the quad stretches it
    // back to full size.
    // Returns true when the face was left at a reduced size. kept receives the
    // part of the text (0-1 per axis) that still fits after a last-resort clip.
    kept = { 1.0f, 1.0f };
    GLint maxTextureSize = 0;
    glGetIntegerv (GL_MAX_TEXTURE_SIZE, &maxTextureSize);

    if (maxTextureSize <= 0 || fitFactor (extent.width, extent.height, maxTextureSize) >= 1.0f) {
	return false;
    }

    // Glyph metrics don't scale exactly with the pixel size, so shrink again if
    // the first guess still doesn't fit. Clipping is only a last resort.
    unsigned int reducedSize = m_lastPixelSize;
    for (int attempt = 0;
	 attempt < 4 && fitFactor (extent.width, extent.height, maxTextureSize) < 1.0f && reducedSize > 1; attempt++) {
	const float factor = fitFactor (extent.width, extent.height, maxTextureSize);
	reducedSize = std::max (1u, static_cast<unsigned int> (static_cast<float> (reducedSize) * factor));

	if (FT_Set_Pixel_Sizes (m_ftFace, 0, static_cast<FT_UInt> (reducedSize)) != 0) {
	    break;
	}

	extent = measureText (text);
    }

    // Clipping keeps only part of the text, so the quad has to shrink by the
    // same amount or the clipped bitmap would be stretched over the full size.
    kept = { std::min (1.0f, static_cast<float> (maxTextureSize) / static_cast<float> (extent.width)),
	     std::min (1.0f, static_cast<float> (maxTextureSize) / static_cast<float> (extent.height)) };
    extent.width = std::min (extent.width, static_cast<int> (maxTextureSize));
    extent.height = std::min (extent.height, static_cast<int> (maxTextureSize));
    return true;
}

namespace {
// Copies one glyph bitmap into the text bitmap, skipping pixels outside it
void blitGlyph (
    const FT_Bitmap& bmp, int64_t originX, int originY, int width, int height, std::vector<uint8_t>& pixels
) {
    for (unsigned int row = 0; row < bmp.rows; ++row) {
	const int dstY = originY + static_cast<int> (row);
	if (dstY < 0 || dstY >= height) {
	    continue;
	}
	for (unsigned int col = 0; col < bmp.width; ++col) {
	    const int64_t dstX = originX + static_cast<int64_t> (col);
	    if (dstX < 0 || dstX >= width) {
		continue;
	    }
	    pixels[static_cast<size_t> (dstY) * width + static_cast<size_t> (dstX)] = bmp.buffer[row * bmp.pitch + col];
	}
    }
}
} // namespace

std::vector<uint8_t> CText::rasterize (const std::string& text, const TextExtent& extent) const {
    FT_GlyphSlot slot = m_ftFace->glyph;
    std::vector<uint8_t> pixels (static_cast<size_t> (extent.width) * extent.height, 0);

    int64_t penX = 0;
    for (unsigned char c : text) {
	if (FT_Load_Char (m_ftFace, static_cast<FT_ULong> (c), FT_LOAD_RENDER) != 0) {
	    continue;
	}

	blitGlyph (
	    slot->bitmap, penX + slot->bitmap_left, extent.ascent - slot->bitmap_top, extent.width, extent.height,
	    pixels
	);
	penX += slot->advance.x >> 6;
    }

    return pixels;
}

void CText::uploadTexture (int width, int height, const std::vector<uint8_t>& pixels) {
    const bool firstUpload = (m_texture == 0);
    if (firstUpload) {
	glGenTextures (1, &m_texture);
    }
    glBindTexture (GL_TEXTURE_2D, m_texture);
    glPixelStorei (GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D (GL_TEXTURE_2D, 0, GL_RED, width, height, 0, GL_RED, GL_UNSIGNED_BYTE, pixels.data ());
    if (firstUpload) {
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
}

void CText::rebuildTextureFrom (const std::string& text) {
    // Two-pass rasterization: first measure the bounding box, then rasterize
    // every glyph into a single grayscale bitmap. Phase 1 renders one line —
    // multi-line wrapping, alignment, and padding come with Phase 2.
    //
    // Safe to call repeatedly: GL handles (texture, VAO, VBO) are reused when
    // already allocated, so dynamic/scripted text can regenerate the glyph
    // bitmap every time the rendered string changes without leaking.
    TextExtent extent = measureText (text);

    // The quad always gets the requested size, so the text covers the same area
    // on screen whatever size it was rasterized at: the object's scale, the
    // kMaxPixelSize cap, or the texture limit below.
    const float quadScale = m_requestedPixelSize / static_cast<float> (m_lastPixelSize);
    glm::vec2 quadSize
	= { static_cast<float> (extent.width) * quadScale, static_cast<float> (extent.height) * quadScale };

    glm::vec2 kept;
    const bool shrunk = shrinkToTextureLimit (text, extent, kept);
    // keep the text's start (left and top) where it was and drop the clipped
    // end; quad y- is the top of the text (see uploadQuadVertices)
    m_quadOffset = -(quadSize - quadSize * kept) * 0.5f;
    quadSize *= kept;
    const std::vector<uint8_t> pixels = rasterize (text, extent);
    uploadTexture (extent.width, extent.height, pixels);
    if (m_text.style.outline || m_text.style.dropShadow) {
	// bitmap pixels per unit of the text's own space
	buildStyleTextures (
	    pixels, extent.width, extent.height, static_cast<float> (extent.width) / std::max (quadSize.x, 1.0f)
	);
    }

    if (shrunk) {
	FT_Set_Pixel_Sizes (m_ftFace, 0, static_cast<FT_UInt> (m_lastPixelSize));
    }

    m_textureSize = { extent.width, extent.height };
    m_quadSize = quadSize;
    m_lastRenderedText = text;

    uploadQuadVertices ();
}

namespace {
// Grows the mask by `radius` pixels: a max filter, horizontal then vertical (a square
// neighbourhood, close enough to round at outline widths and linear in the radius)
void dilate (std::vector<uint8_t>& mask, int width, int height, int radius) {
    if (radius <= 0) {
	return;
    }
    std::vector<uint8_t> pass (mask.size ());
    for (int y = 0; y < height; y++) {
	for (int x = 0; x < width; x++) {
	    uint8_t best = 0;
	    for (int k = std::max (0, x - radius); k <= std::min (width - 1, x + radius) && best < 255; k++) {
		best = std::max (best, mask[static_cast<size_t> (y) * width + k]);
	    }
	    pass[static_cast<size_t> (y) * width + x] = best;
	}
    }
    for (int y = 0; y < height; y++) {
	for (int x = 0; x < width; x++) {
	    uint8_t best = 0;
	    for (int k = std::max (0, y - radius); k <= std::min (height - 1, y + radius) && best < 255; k++) {
		best = std::max (best, pass[static_cast<size_t> (k) * width + x]);
	    }
	    mask[static_cast<size_t> (y) * width + x] = best;
	}
    }
}

// Box blur with running sums, twice per axis (close to a Gaussian)
void blur (std::vector<uint8_t>& mask, int width, int height, int radius) {
    if (radius <= 0) {
	return;
    }
    std::vector<uint8_t> pass (mask.size ());
    const int window = 2 * radius + 1;
    for (int round = 0; round < 2; round++) {
	for (int y = 0; y < height; y++) {
	    int sum = 0;
	    for (int x = -radius; x < width; x++) {
		if (x + radius < width) {
		    sum += mask[static_cast<size_t> (y) * width + x + radius];
		}
		if (x - radius - 1 >= 0) {
		    sum -= mask[static_cast<size_t> (y) * width + x - radius - 1];
		}
		if (x >= 0) {
		    pass[static_cast<size_t> (y) * width + x] = static_cast<uint8_t> (sum / window);
		}
	    }
	}
	for (int x = 0; x < width; x++) {
	    int sum = 0;
	    for (int y = -radius; y < height; y++) {
		if (y + radius < height) {
		    sum += pass[static_cast<size_t> (y + radius) * width + x];
		}
		if (y - radius - 1 >= 0) {
		    sum -= pass[static_cast<size_t> (y - radius - 1) * width + x];
		}
		if (y >= 0) {
		    mask[static_cast<size_t> (y) * width + x] = static_cast<uint8_t> (sum / window);
		}
	    }
	}
    }
}

void uploadMask (GLuint& texture, int width, int height, const std::vector<uint8_t>& pixels) {
    const bool first = texture == 0;
    if (first) {
	glGenTextures (1, &texture);
    }
    glBindTexture (GL_TEXTURE_2D, texture);
    glPixelStorei (GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D (GL_TEXTURE_2D, 0, GL_RED, width, height, 0, GL_RED, GL_UNSIGNED_BYTE, pixels.data ());
    if (first) {
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
}
} // namespace

void CText::buildStyleTextures (const std::vector<uint8_t>& pixels, int width, int height, float pixelsPerUnit) {
    const auto& style = m_text.style;
    const int outlineRadius = style.outline
	? std::clamp (static_cast<int> (std::lround (style.outlineThickness * pixelsPerUnit)), 1, 64)
	: 0;
    const int shadowRadius
	= style.dropShadow ? std::clamp (static_cast<int> (std::lround (style.shadowSize * pixelsPerUnit)), 0, 64) : 0;
    // room for the grown outline and for the blurred shadow (which starts from the outlined shape)
    const int margin = outlineRadius + 2 * shadowRadius + 1;
    const int paddedWidth = width + 2 * margin;
    const int paddedHeight = height + 2 * margin;

    std::vector<uint8_t> padded (static_cast<size_t> (paddedWidth) * paddedHeight, 0);
    for (int y = 0; y < height; y++) {
	std::copy_n (
	    pixels.begin () + static_cast<size_t> (y) * width, width,
	    padded.begin () + static_cast<size_t> (y + margin) * paddedWidth + margin
	);
    }

    dilate (padded, paddedWidth, paddedHeight, outlineRadius);
    if (style.outline) {
	uploadMask (m_outlineTexture, paddedWidth, paddedHeight, padded);
    }
    if (style.dropShadow) {
	blur (padded, paddedWidth, paddedHeight, shadowRadius);
	uploadMask (m_shadowTexture, paddedWidth, paddedHeight, padded);
    }
    m_styleScale = { static_cast<float> (paddedWidth) / width, static_cast<float> (paddedHeight) / height };
}

void CText::drawMask (const glm::mat4& mvp, GLuint texture, const glm::vec4& color) const {
    glUniformMatrix4fv (m_uMVP, 1, GL_FALSE, glm::value_ptr (mvp));
    glUniform4f (m_uColor, color.r, color.g, color.b, color.a);
    glActiveTexture (GL_TEXTURE0);
    glBindTexture (GL_TEXTURE_2D, texture);
    glUniform1i (m_uTexture, 0);
    glBindVertexArray (m_vao);
    glDrawArrays (GL_TRIANGLES, 0, 6);
    glBindVertexArray (0);
}

void CText::drawStyled (const glm::mat4& mvp, const glm::vec4& color) const {
    const auto& style = m_text.style;
    glUseProgram (m_program);

    if (style.background && m_whiteTexture != 0 && m_quadSize.x > 0.0f && m_quadSize.y > 0.0f) {
	// a panel behind the text: its bounds plus the padding on every side
	const glm::vec2 pad = glm::min (m_text.padding, glm::vec2 (512.0f));
	const glm::vec3 grow ((m_quadSize + 2.0f * pad) / m_quadSize, 1.0f);
	this->drawMask (
	    glm::scale (mvp, grow), m_whiteTexture,
	    glm::vec4 (style.backgroundColor * style.backgroundBrightness, color.a)
	);
    }
    const glm::mat4 styleMvp = glm::scale (mvp, glm::vec3 (m_styleScale, 1.0f));
    if (style.dropShadow && m_shadowTexture != 0) {
	// offset in the text's own space, y up (the quad's local -y is up on screen)
	const glm::mat4 shifted = glm::translate (mvp, glm::vec3 (style.shadowOffset.x, -style.shadowOffset.y, 0.0f))
	    * glm::scale (glm::mat4 (1.0f), glm::vec3 (m_styleScale, 1.0f));
	this->drawMask (shifted, m_shadowTexture, glm::vec4 (style.shadowColor, color.a * style.shadowOpacity));
    }
    if (style.outline && m_outlineTexture != 0) {
	this->drawMask (styleMvp, m_outlineTexture, glm::vec4 (style.outlineColor, color.a));
    }
    this->drawMask (mvp, m_texture, color);
}

void CText::buildShader () {
    GLuint vs = compileShader (GL_VERTEX_SHADER, kVertexShader);
    GLuint fs = compileShader (GL_FRAGMENT_SHADER, kFragmentShader);
    if (vs == 0 || fs == 0) {
	if (vs) {
	    glDeleteShader (vs);
	}
	if (fs) {
	    glDeleteShader (fs);
	}
	return;
    }

    m_program = glCreateProgram ();
    glAttachShader (m_program, vs);
    glAttachShader (m_program, fs);
    glLinkProgram (m_program);
    glDeleteShader (vs);
    glDeleteShader (fs);

    GLint status = GL_FALSE;
    glGetProgramiv (m_program, GL_LINK_STATUS, &status);
    if (status != GL_TRUE) {
	char log[1024];
	glGetProgramInfoLog (m_program, sizeof (log), nullptr, log);
	sLog.error ("CText program link failed: ", log);
	glDeleteProgram (m_program);
	m_program = 0;
	return;
    }

    m_uMVP = glGetUniformLocation (m_program, "uMVP");
    m_uColor = glGetUniformLocation (m_program, "uColor");
    m_uTexture = glGetUniformLocation (m_program, "uTexture");
}

void CText::uploadQuadVertices () {
    // Quad centered at the origin, sized in pixels. Scene-space placement is
    // done via the model matrix using the object's origin/scale. VBO contents
    // are re-uploaded whenever the glyph bitmap is rebuilt so the quad always
    // matches the current texture dimensions.
    const float hx = m_quadSize.x * 0.5f;
    const float hy = m_quadSize.y * 0.5f;
    const float ox = m_quadOffset.x;
    const float oy = m_quadOffset.y;
    // v=0 is the first bitmap row, which FreeType fills with the top of the glyphs.
    // It sits on the quad's low-y edge, which ends up at the top of the screen like
    // CImage's texcoords do, so the text comes out upright.
    const float verts[] = {
	// pos        // uv
	ox - hx, oy - hy, 0.0f, 0.0f, ox + hx, oy - hy, 1.0f, 0.0f, ox + hx, oy + hy, 1.0f, 1.0f,
	ox - hx, oy - hy, 0.0f, 0.0f, ox + hx, oy + hy, 1.0f, 1.0f, ox - hx, oy + hy, 0.0f, 1.0f,
    };

    const bool firstUpload = (m_vao == 0);
    if (firstUpload) {
	glGenVertexArrays (1, &m_vao);
	glGenBuffers (1, &m_vbo);
    }
    glBindVertexArray (m_vao);
    glBindBuffer (GL_ARRAY_BUFFER, m_vbo);
    glBufferData (GL_ARRAY_BUFFER, sizeof (verts), verts, GL_DYNAMIC_DRAW);
    if (firstUpload) {
	glEnableVertexAttribArray (0);
	glVertexAttribPointer (0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof (float), reinterpret_cast<void*> (0));
	glEnableVertexAttribArray (1);
	glVertexAttribPointer (
	    1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof (float), reinterpret_cast<void*> (2 * sizeof (float))
	);
    }
    glBindVertexArray (0);
}

void CText::render () {
    if (!m_valid) {
	return;
    }
    if (!this->isEffectivelyVisible ()) {
	return;
    }

#if !NDEBUG
    std::string str = "Text " + this->getObject ().name + " (" + std::to_string (this->getObject ().id) + ")";
    glPushDebugGroup (GL_DEBUG_SOURCE_APPLICATION, 0, -1, str.c_str ());
#endif /* DEBUG */
    std::string renderedText = m_lastRenderedText;
    if (m_layerHandle != Scripting::kInvalidLayerHandle) {
	auto& se = this->getScene ().getScriptEngine ();
	se.tickLayer (
	    m_layerHandle, static_cast<double> (getScene ().getTime ()),
	    static_cast<double> (getScene ().getDeltaTime ()), static_cast<double> (getScene ().getFps ())
	);
	const std::string current = se.layerText (m_layerHandle);
	renderedText = current.empty () ? std::string (" ") : current;
    }

    // The quad size follows the requested size even when the glyph size stays
    // put (past the cap, or after rounding), so rebuild when either changes.
    const float requested = computeRequestedPixelSize ();
    const unsigned int pixelSize = computeEffectivePixelSize (requested);
    const bool requestedChanged = requested != m_requestedPixelSize;
    m_requestedPixelSize = requested;
    if (pixelSize != m_lastPixelSize) {
	m_lastPixelSize = pixelSize;
	FT_Set_Pixel_Sizes (m_ftFace, 0, static_cast<FT_UInt> (m_lastPixelSize));
	rebuildTextureFrom (renderedText);
    } else if (requestedChanged || renderedText != m_lastRenderedText) {
	rebuildTextureFrom (renderedText);
    }

    const glm::vec4 color = m_text.color->value->getVec4 ();
    const float alpha = m_text.alpha->value->getFloat ();

    if (m_effectLayer != nullptr && m_target != nullptr) {
	this->ensureEffectLayer ();
	this->renderIntoTarget (color, alpha);
#if !NDEBUG
	glPopDebugGroup ();
#endif /* DEBUG */
	return;
    }
    // Text inside groups (clocks are usually a group of text layers) is positioned relative to
    // its parents: fold in the parent chain like images do.
    const auto transform = CImage::resolveTransform (this->getScene (), m_text);
    const glm::vec3 scale = transform.scale;
    glm::vec3 origin = transform.origin;

    // Anchor: keeps the layer glued to an edge or corner of the *visible* screen. Wallpaper Engine
    // shifts anchored layers by the margins that fitting the scene to the output cut off (zero when
    // the output has the scene's aspect ratio). Scene y is up. (Research/NOTES.md "Anchors")
    const std::string& anchor = m_text.anchor;
    if (!anchor.empty () && anchor != "none") {
	const glm::vec4 m = this->getScene ().getVisibleMargins (); // left, top, right, bottom
	const bool left = anchor.find ("left") != std::string::npos;
	const bool right = anchor.find ("right") != std::string::npos;
	const bool top = anchor.rfind ("top", 0) == 0;
	const bool bottom = anchor.rfind ("bottom", 0) == 0;
	origin.x += left ? m.x : right ? -m.z : (m.x - m.z) * 0.5f;
	origin.y += bottom ? m.w : top ? -m.y : (m.w - m.y) * 0.5f;
    }

    // Alignment pivots the text on its origin: right-aligned text ends at the origin, bottom-aligned
    // text sits on it, and so on (consistent with the reference screenshots). Applied in the text's
    // own unscaled space, after scale and rotation. Local -y is up on screen here.
    glm::vec2 pivot (0.0f);
    if (m_text.alignment == "left") {
	pivot.x = m_quadSize.x * 0.5f;
    } else if (m_text.alignment == "right") {
	pivot.x = -m_quadSize.x * 0.5f;
    }
    if (m_text.verticalalign == "bottom") {
	pivot.y = -m_quadSize.y * 0.5f;
    } else if (m_text.verticalalign == "top") {
	pivot.y = m_quadSize.y * 0.5f;
    }

    // Text origins use the same scene coordinates as images and particles: y is
    // measured up from the bottom of the scene. Place the quad the way CImage
    // does (scene_h/2 - origin.y); using origin.y - scene_h/2 mirrored text
    // vertically in GLFW windows on both Wayland and XWayland.
    const float scene_w = getScene ().getCamera ().getWidth ();
    const float scene_h = getScene ().getCamera ().getHeight ();
    const glm::vec3 gl_origin = {
	origin.x - scene_w * 0.5f,
	scene_h * 0.5f - origin.y,
	origin.z,
    };

    glm::mat4 model = glm::translate (glm::mat4 (1.0f), gl_origin);
    if (const glm::vec2 parallax = getScene ().getParallaxOffset (m_text); parallax.x != 0.0f || parallax.y != 0.0f) {
	model = glm::translate (model, glm::vec3 (parallax.x, -parallax.y, 0.0f));
    }
    if (transform.angle != 0.0f) {
	model = glm::rotate (model, transform.angle, glm::vec3 (0.0f, 0.0f, 1.0f));
    }
    model = glm::scale (model, scale);
    model = glm::translate (model, glm::vec3 (pivot, 0.0f));

    const glm::mat4 mvp = getScene ().getCamera ().getProjection () * getScene ().getCamera ().getLookAt () * model;

    glEnable (GL_BLEND);
    glBlendFunc (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    // Image layers can leave depth testing or face culling on, and alpha writes off; text is a flat
    // overlay drawn in scene order, so none of that may hide it
    glDisable (GL_DEPTH_TEST);
    glDisable (GL_CULL_FACE);
    glColorMask (GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    this->drawStyled (mvp, glm::vec4 (color.r, color.g, color.b, color.a * alpha));
#if !NDEBUG
    glPopDebugGroup ();
#endif /* DEBUG */
}

bool CText::isOwnVisible () const { return m_text.visible->value->getBool (); }

void CText::renderIntoTarget (const glm::vec4& color, float alpha) {
    const glm::vec2 size (m_targetSize);
    const glm::vec2 pad = glm::min (m_text.padding, glm::vec2 (512.0f));

    GLint previousFramebuffer = 0;
    GLint previousViewport[4] = { 0, 0, 0, 0 };
    glGetIntegerv (GL_FRAMEBUFFER_BINDING, &previousFramebuffer);
    glGetIntegerv (GL_VIEWPORT, previousViewport);

    glBindFramebuffer (GL_FRAMEBUFFER, m_target->getFramebuffer ());
    // image layers leave alpha writes off after their final pass; the target needs alpha
    glColorMask (GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDisable (GL_DEPTH_TEST);
    glViewport (0, 0, static_cast<GLsizei> (size.x), static_cast<GLsizei> (size.y));
    glClearColor (0.0f, 0.0f, 0.0f, 0.0f);
    glClear (GL_COLOR_BUFFER_BIT);

    // Place the glyphs inside the layer box by their alignment and padding (local -y is up on
    // screen for the glyph quad).
    glm::vec2 at (0.0f);
    if (m_text.alignment == "left") {
	at.x = -size.x * 0.5f + pad.x + m_quadSize.x * 0.5f;
    } else if (m_text.alignment == "right") {
	at.x = size.x * 0.5f - pad.x - m_quadSize.x * 0.5f;
    }
    if (m_text.verticalalign == "top") {
	at.y = -(size.y * 0.5f - pad.y - m_quadSize.y * 0.5f);
    } else if (m_text.verticalalign == "bottom") {
	at.y = size.y * 0.5f - pad.y - m_quadSize.y * 0.5f;
    }

    const glm::mat4 projection = glm::ortho (-size.x * 0.5f, size.x * 0.5f, -size.y * 0.5f, size.y * 0.5f);
    const glm::mat4 mvp = projection * glm::translate (glm::mat4 (1.0f), glm::vec3 (at, 0.0f));

    glEnable (GL_BLEND);
    // keep a straight alpha in the target so the layer composites like an image
    glBlendFuncSeparate (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    this->drawStyled (mvp, color);

    glBindFramebuffer (GL_FRAMEBUFFER, static_cast<GLuint> (previousFramebuffer));
    glViewport (previousViewport[0], previousViewport[1], previousViewport[2], previousViewport[3]);

    // the layer's own alpha is applied by the effect layer (its "alpha" binding)
    (void)alpha;
    m_effectLayer->render ();
}
