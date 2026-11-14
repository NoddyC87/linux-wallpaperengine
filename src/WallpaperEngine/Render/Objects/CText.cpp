#include "CText.h"
#include "CImage.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <iterator>
#include <limits>
#include <optional>
#include <vector>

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
    // glyph picture: white with coverage in alpha, colour glyphs in their own colours
    vec4 glyph = texture(uTexture, vUV);
    FragColor = vec4(uColor.rgb * glyph.rgb, uColor.a * glyph.a);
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
}

void CText::setup () {
    const bool scripted = m_text.text->value->getScriptSource ().has_value ();

    buildShader ();
    rebuildTextureFrom (m_text.text->value->getString ());

    if (scripted) {
	initScriptLayer ();
    }

    if (m_text.style.background) {
	uploadMask (m_whiteTexture, 1, 1, { 255 });
    }

    m_valid = m_fonts != nullptr && m_fonts->valid () && m_program != 0;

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

namespace {
int horizontalIndex (const std::string& name) { return name == "center" ? 1 : name == "right" ? 2 : 0; }
int verticalIndex (const std::string& name) { return name == "center" ? 1 : name == "top" ? 2 : 0; }
} // namespace

void CText::rebuildTextureFrom (const std::string& text) {
    // Lays the text out again and draws it into one picture the size of its ink. Called whenever
    // the text or the point size changes; GL handles are reused.
    const float pointSize = m_text.pointSize->value->getFloat ();
    if (m_fonts == nullptr || pointSize != m_lastPointSize) {
	m_fonts = std::make_unique<Typography::FontSet> (
	    m_text.font, pointSize, [this] (const std::string& name) -> std::optional<std::vector<uint8_t>> {
		try {
		    const auto stream = this->getAssetLocator ().read (name);
		    return std::vector<uint8_t> (
			(std::istreambuf_iterator<char> (*stream)), std::istreambuf_iterator<char> ()
		    );
		} catch (const std::exception&) {
		    return std::nullopt;
		}
	    }
	);
	m_lastPointSize = pointSize;
    }
    m_lastRenderedText = text;

    const Typography::LayoutOptions options {
	.spacing = m_text.spacing,
	.horizontalAlign = horizontalIndex (m_text.alignment),
	.verticalAlign = verticalIndex (m_text.verticalalign),
	.maxWidth = m_text.limitWidth ? m_text.maxWidth : 0.0f,
	.maxRows = m_text.limitRows ? m_text.maxRows : 0,
	.ellipsis = m_text.limitUseEllipsis,
	.blockAlign = m_text.blockAlign,
    };
    m_layout = Typography::layoutText (*m_fonts, Typography::decodeUtf8 (text), options);

    GLint maxTextureSize = 0;
    glGetIntegerv (GL_MAX_TEXTURE_SIZE, &maxTextureSize);
    const Typography::Bitmap bitmap
	= Typography::rasterize (*m_fonts, m_layout, std::min<GLint> (maxTextureSize, 8192));

    const bool first = m_texture == 0;
    if (first) {
	glGenTextures (1, &m_texture);
    }
    glBindTexture (GL_TEXTURE_2D, m_texture);
    glPixelStorei (GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D (
	GL_TEXTURE_2D, 0, GL_RGBA8, bitmap.width, bitmap.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, bitmap.rgba.data ()
    );
    // text is often drawn well below its laid-out size
    glGenerateMipmap (GL_TEXTURE_2D);
    if (first) {
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }

    // a picture cut at the texture limit keeps the text's top left corner in place
    const glm::vec2 size = m_layout.size ();
    m_quadSize = { static_cast<float> (bitmap.width), static_cast<float> (bitmap.height) };
    m_quadOffset
	= { -(std::max (size.x, 1.0f) - m_quadSize.x) * 0.5f, (std::max (size.y, 1.0f) - m_quadSize.y) * 0.5f };
    m_textureSize = { bitmap.width, bitmap.height };

    if (m_text.style.outline || m_text.style.dropShadow) {
	std::vector<uint8_t> coverage (static_cast<size_t> (bitmap.width) * bitmap.height);
	for (size_t i = 0; i < coverage.size (); i++) {
	    coverage[i] = bitmap.rgba[i * 4 + 3];
	}
	buildStyleTextures (coverage, bitmap.width, bitmap.height, 1.0f);
    }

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
	// read as white with the coverage in alpha, like the glyph picture
	const GLint swizzle[] = { GL_ONE, GL_ONE, GL_ONE, GL_RED };
	glTexParameteriv (GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_RGBA, swizzle);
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
    // the offset is in the layer's space (y up); the quad is laid out with y down
    const float oy = -m_quadOffset.y;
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
	renderedText = current;
    }

    if (renderedText != m_lastRenderedText || m_text.pointSize->value->getFloat () != m_lastPointSize) {
	rebuildTextureFrom (renderedText);
    }
    if (m_layout.glyphs.empty () && !m_text.style.background) {
#if !NDEBUG
	glPopDebugGroup ();
#endif /* DEBUG */
	return;
    }

    const glm::vec4 color = m_text.color->value->getVec4 ();
    const float alpha = m_text.alpha->value->getFloat ();

    if (m_effectLayer != nullptr && m_target != nullptr) {
	this->ensureEffectLayer ();
	// the effect layer shows the target centred on the text's box
	m_text.effectLayer->layerPivot = m_layout.pivot;
	m_text.effectLayer->sceneShift = this->anchorShift ();
	this->renderIntoTarget (color, alpha);
#if !NDEBUG
	glPopDebugGroup ();
#endif /* DEBUG */
	return;
    }
    const glm::vec3 origin = this->anchorShift ();

    // The layer's world matrix (its own transform inside its parents') in scene space, the pivot
    // the layout worked out from the alignment, then into the draw space. The text quad is laid
    // out with y down, hence the flip.
    glm::mat4 model = getScene ().getSceneToDraw (m_text) * glm::translate (glm::mat4 (1.0f), origin)
	* getScene ().getWorldMatrix (m_text);
    model = glm::translate (model, glm::vec3 (m_layout.pivot, 0.0f));
    model = glm::scale (model, glm::vec3 (1.0f, -1.0f, 1.0f));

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

glm::vec3 CText::anchorShift () const {
    // Anchor: keeps the layer glued to an edge or corner of the *visible* screen. Wallpaper Engine
    // shifts anchored layers by the margins that fitting the scene to the output cut off (zero when
    // the output has the scene's aspect ratio). Scene y is up.
    glm::vec3 shift (0.0f);
    const std::string& anchor = m_text.anchor;
    if (!anchor.empty () && anchor != "none") {
	const glm::vec4 m = this->getScene ().getVisibleMargins (); // left, top, right, bottom
	const bool left = anchor.find ("left") != std::string::npos;
	const bool right = anchor.find ("right") != std::string::npos;
	const bool top = anchor.rfind ("top", 0) == 0;
	const bool bottom = anchor.rfind ("bottom", 0) == 0;
	shift.x += left ? m.x : right ? -m.z : (m.x - m.z) * 0.5f;
	shift.y += bottom ? m.w : top ? -m.y : (m.w - m.y) * 0.5f;
    }
    return shift;
}

bool CText::isOwnVisible () const { return m_text.visible->value->getBool (); }

void CText::renderIntoTarget (const glm::vec4& color, float alpha) {
    const glm::vec2 size (m_targetSize);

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

    // the text's box sits in the middle of the target
    const glm::vec2 at (0.0f);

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
