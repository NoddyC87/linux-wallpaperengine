#include "CText.h"
#include "CImage.h"

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <map>
#include <optional>
#include <vector>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "WallpaperEngine/Data/Model/DynamicValue.h"
#include "WallpaperEngine/Data/Model/Object.h"
#include "WallpaperEngine/Data/Model/UserSetting.h"
#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/Render/Camera.h"
#include "WallpaperEngine/Render/Shaders/GLSLContext.h"
#include "WallpaperEngine/Render/Shaders/Shader.h"
#include "WallpaperEngine/Render/Wallpapers/CScene.h"
#include "WallpaperEngine/Scripting/ScriptEngine.h"

using namespace WallpaperEngine::Render::Objects;
using namespace WallpaperEngine::Render;

namespace {
/**
 * Wallpaper Engine keeps its distance fields at 32 pixels per em with 24 pixels of range, and
 * all the shader's style values are in those pixels. Ours are single-channel fields (it uses
 * multi-channel ones, which keep corners sharp at this size), so they are kept three times
 * larger and every value is scaled to match.
 */
constexpr int kAtlasScale = 3;
constexpr int kAtlasPixelsPerEm = 32 * kAtlasScale;
constexpr int kAtlasRange = 24 * kAtlasScale;
constexpr int kAtlasSize = 2048;

/** Vertex layout shared by every text draw: position (3 floats), texture coordinate (2) */
constexpr GLuint kPositionAttribute = 0;
constexpr GLuint kTexCoordAttribute = 1;
constexpr GLsizei kVertexSize = 5 * sizeof (float);

GLuint compileShader (const GLenum type, const char* source) {
    const GLuint shader = glCreateShader (type);
    glShaderSource (shader, 1, &source, nullptr);
    glCompileShader (shader);

    GLint status = GL_FALSE;
    glGetShaderiv (shader, GL_COMPILE_STATUS, &status);
    if (status != GL_TRUE) {
	char log[1024];
	glGetShaderInfoLog (shader, sizeof (log), nullptr, log);
	sLog.error ("Text shader compile failed: ", log);
	glDeleteShader (shader);
	return 0;
    }
    return shader;
}

GLuint linkProgram (const char* vertex, const char* fragment) {
    const GLuint vs = compileShader (GL_VERTEX_SHADER, vertex);
    const GLuint fs = compileShader (GL_FRAGMENT_SHADER, fragment);
    if (vs == 0 || fs == 0) {
	glDeleteShader (vs);
	glDeleteShader (fs);
	return 0;
    }
    const GLuint program = glCreateProgram ();
    glAttachShader (program, vs);
    glAttachShader (program, fs);
    glBindAttribLocation (program, kPositionAttribute, "a_Position");
    glBindAttribLocation (program, kTexCoordAttribute, "a_TexCoord");
    glLinkProgram (program);
    glDeleteShader (vs);
    glDeleteShader (fs);

    GLint status = GL_FALSE;
    glGetProgramiv (program, GL_LINK_STATUS, &status);
    if (status != GL_TRUE) {
	char log[1024];
	glGetProgramInfoLog (program, sizeof (log), nullptr, log);
	sLog.error ("Text shader link failed: ", log);
	glDeleteProgram (program);
	return 0;
    }
    return program;
}

/** One build of the shipped `font` shader */
struct FontProgram {
    GLuint id = 0;
    GLint mvp = -1;
    GLint color = -1;
    GLint texture0 = -1;
    GLint texture0Resolution = -1;
    GLint texture1 = -1;
    GLint renderVar[4] = { -1, -1, -1, -1 };
};

enum FontVariant : int {
    Variant_Outline = 1,
    Variant_Blur = 2,
    Variant_Shadow = 4,
    Variant_Distance = 8,
    Variant_Colour = 16,
};

/** The `font` shader with the options of `variant`, built once and kept (id 0 when it cannot be built) */
const FontProgram& fontProgram (const WallpaperEngine::Assets::AssetLocator& assets, const int variant) {
    static std::map<int, FontProgram> programs;
    if (const auto found = programs.find (variant); found != programs.end ()) {
	return found->second;
    }
    FontProgram program;
    try {
	WallpaperEngine::Data::Model::ComboMap combos;
	if (variant & Variant_Distance) {
	    combos["MSDF"] = 1;
	}
	if (variant & Variant_Colour) {
	    combos["COLORFONT"] = 1;
	}
	if (variant & Variant_Outline) {
	    combos["OUTLINE_ENABLED"] = 1;
	}
	if (variant & Variant_Blur) {
	    combos["BLUR_ENABLED"] = 1;
	}
	if (variant & Variant_Shadow) {
	    combos["DROP_SHADOW_ENABLED"] = 1;
	}
	Shaders::Shader shader (assets, "font", combos, {}, {}, {}, {});
	const auto [vertex, fragment] = Shaders::GLSLContext::get ().toGlsl (shader.vertex (), shader.fragment ());
	program.id = linkProgram (vertex.c_str (), fragment.c_str ());
    } catch (const std::exception& e) {
	sLog.error ("Text: the font shader cannot be built: ", e.what ());
    }
    if (program.id != 0) {
	program.mvp = glGetUniformLocation (program.id, "g_ModelViewProjectionMatrix");
	program.color = glGetUniformLocation (program.id, "g_Color4");
	program.texture0 = glGetUniformLocation (program.id, "g_Texture0");
	program.texture0Resolution = glGetUniformLocation (program.id, "g_Texture0Resolution");
	program.texture1 = glGetUniformLocation (program.id, "g_Texture1");
	for (int i = 0; i < 4; i++) {
	    program.renderVar[i] = glGetUniformLocation (program.id, ("g_RenderVar" + std::to_string (i)).c_str ());
	}
    }
    return programs.emplace (variant, program).first->second;
}

/** A plain colour, for the opaque background */
GLuint solidProgram () {
    static GLuint program = 0;
    if (program == 0) {
	program = linkProgram (
	    "#version 330 core\n"
	    "in vec3 a_Position;\n"
	    "in vec2 a_TexCoord;\n"
	    "uniform mat4 uMVP;\n"
	    "void main () { gl_Position = uMVP * vec4 (a_Position.xy, 0.0, 1.0); }\n",
	    "#version 330 core\n"
	    "uniform vec4 uColor;\n"
	    "out vec4 FragColor;\n"
	    "void main () { FragColor = uColor; }\n"
	);
    }
    return program;
}

/**
 * The distance fields of every glyph text layers have drawn, in one texture. When it is full it
 * starts over: `generation` changes and the layers put their glyphs in again.
 */
class DistanceAtlas {
public:
    struct Cell {
	int x = 0;
	int y = 0;
	int width = 0;
	int height = 0;
	float left = 0.0f;
	float top = 0.0f;
    };

    static DistanceAtlas& get () {
	static DistanceAtlas instance;
	return instance;
    }

    [[nodiscard]] uint64_t generation () const { return this->m_generation; }
    [[nodiscard]] GLuint texture () const { return this->m_texture; }

    /** The glyph's cell, drawn on first use; null for glyphs without an outline or ink */
    const Cell* cell (Typography::FontSet& fonts, const int face, const uint32_t glyph) {
	const std::string key = fonts.faces ()[face].id + "#" + std::to_string (glyph);
	if (const auto found = this->m_cells.find (key); found != this->m_cells.end ()) {
	    return found->second.width > 0 ? &found->second : nullptr;
	}
	Cell cell;
	const auto field = fonts.distanceGlyph (face, glyph, kAtlasPixelsPerEm, kAtlasRange);
	if (field.has_value () && field->width + 1 < kAtlasSize && field->height + 1 < kAtlasSize) {
	    if (this->m_penX + field->width + 1 > kAtlasSize) {
		this->m_penX = 0;
		this->m_penY += this->m_rowHeight;
		this->m_rowHeight = 0;
	    }
	    if (this->m_penY + field->height + 1 > kAtlasSize) {
		this->reset ();
	    }
	    this->ensureTexture ();
	    cell = { this->m_penX, this->m_penY, field->width, field->height, field->left, field->top };
	    glBindTexture (GL_TEXTURE_2D, this->m_texture);
	    glPixelStorei (GL_UNPACK_ALIGNMENT, 1);
	    glTexSubImage2D (
		GL_TEXTURE_2D, 0, cell.x, cell.y, cell.width, cell.height, GL_RED, GL_UNSIGNED_BYTE,
		field->values.data ()
	    );
	    this->m_penX += field->width + 1;
	    this->m_rowHeight = std::max (this->m_rowHeight, field->height + 1);
	}
	const auto& stored = this->m_cells.emplace (key, cell).first->second;
	return stored.width > 0 ? &stored : nullptr;
    }

private:
    void reset () {
	this->m_cells.clear ();
	this->m_penX = this->m_penY = this->m_rowHeight = 0;
	this->m_generation++;
	if (this->m_texture != 0) {
	    const std::vector<uint8_t> empty (static_cast<size_t> (kAtlasSize) * kAtlasSize, 0);
	    glBindTexture (GL_TEXTURE_2D, this->m_texture);
	    glPixelStorei (GL_UNPACK_ALIGNMENT, 1);
	    glTexSubImage2D (GL_TEXTURE_2D, 0, 0, 0, kAtlasSize, kAtlasSize, GL_RED, GL_UNSIGNED_BYTE, empty.data ());
	}
    }

    void ensureTexture () {
	if (this->m_texture != 0) {
	    return;
	}
	const std::vector<uint8_t> empty (static_cast<size_t> (kAtlasSize) * kAtlasSize, 0);
	glGenTextures (1, &this->m_texture);
	glBindTexture (GL_TEXTURE_2D, this->m_texture);
	glPixelStorei (GL_UNPACK_ALIGNMENT, 1);
	glTexImage2D (GL_TEXTURE_2D, 0, GL_R8, kAtlasSize, kAtlasSize, 0, GL_RED, GL_UNSIGNED_BYTE, empty.data ());
	// the shader takes the median of three channels: the same field in each gives the field
	const GLint swizzle[] = { GL_RED, GL_RED, GL_RED, GL_ONE };
	glTexParameteriv (GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_RGBA, swizzle);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }

    std::map<std::string, Cell> m_cells;
    GLuint m_texture = 0;
    int m_penX = 0;
    int m_penY = 0;
    int m_rowHeight = 0;
    uint64_t m_generation = 1;
};

void uploadPicture (GLuint& texture, const GLint format, const int width, const int height, const uint8_t* pixels) {
    const bool first = texture == 0;
    if (first) {
	glGenTextures (1, &texture);
    }
    glBindTexture (GL_TEXTURE_2D, texture);
    glPixelStorei (GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D (
	GL_TEXTURE_2D, 0, format == GL_RED ? GL_R8 : GL_RGBA8, width, height, 0, static_cast<GLenum> (format),
	GL_UNSIGNED_BYTE, pixels
    );
    // text is often drawn well below its laid-out size
    glGenerateMipmap (GL_TEXTURE_2D);
    if (first) {
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
}

void uploadVertices (GLuint& vao, GLuint& vbo, const std::vector<float>& vertices) {
    const bool first = vao == 0;
    if (first) {
	glGenVertexArrays (1, &vao);
	glGenBuffers (1, &vbo);
    }
    glBindVertexArray (vao);
    glBindBuffer (GL_ARRAY_BUFFER, vbo);
    glBufferData (
	GL_ARRAY_BUFFER, static_cast<GLsizeiptr> (vertices.size () * sizeof (float)), vertices.data (), GL_DYNAMIC_DRAW
    );
    if (first) {
	glEnableVertexAttribArray (kPositionAttribute);
	glVertexAttribPointer (kPositionAttribute, 3, GL_FLOAT, GL_FALSE, kVertexSize, nullptr);
	glEnableVertexAttribArray (kTexCoordAttribute);
	glVertexAttribPointer (
	    kTexCoordAttribute, 2, GL_FLOAT, GL_FALSE, kVertexSize, reinterpret_cast<void*> (3 * sizeof (float))
	);
    }
    glBindVertexArray (0);
}

/** Two triangles: corners given as left, bottom, right, top with the texture coordinates of each side */
void addQuad (std::vector<float>& out, const glm::vec4& box, const glm::vec4& uv) {
    const float vertices[] = {
	box.x, box.y, 0.0f, uv.x, uv.y, box.z, box.y, 0.0f, uv.z, uv.y, box.z, box.w, 0.0f, uv.z, uv.w,
	box.x, box.y, 0.0f, uv.x, uv.y, box.z, box.w, 0.0f, uv.z, uv.w, box.x, box.w, 0.0f, uv.x, uv.w,
    };
    out.insert (out.end (), std::begin (vertices), std::end (vertices));
}

int horizontalIndex (const std::string& name) { return name == "center" ? 1 : name == "right" ? 2 : 0; }
int verticalIndex (const std::string& name) { return name == "center" ? 1 : name == "top" ? 2 : 0; }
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
}

CText::~CText () {
    if (m_layerHandle != Scripting::kInvalidLayerHandle) {
	this->getScene ().getScriptEngine ().destroyLayer (m_layerHandle);
	m_layerHandle = Scripting::kInvalidLayerHandle;
    }
    for (GLuint* buffer : { &m_quadVbo, &m_glyphVbo }) {
	if (*buffer != 0) {
	    glDeleteBuffers (1, buffer);
	}
    }
    for (GLuint* array : { &m_quadVao, &m_glyphVao }) {
	if (*array != 0) {
	    glDeleteVertexArrays (1, array);
	}
    }
    for (GLuint* texture : { &m_plainTexture, &m_colourTexture }) {
	if (*texture != 0) {
	    glDeleteTextures (1, texture);
	}
    }
}

void CText::setup () {
    const bool scripted = m_text.text->value->getScriptSource ().has_value ();

    rebuild (m_text.text->value->getString ());

    if (scripted) {
	initScriptLayer ();
    }

    m_valid = m_fonts != nullptr && m_fonts->valid ();

    if (m_valid) {
	this->ensureEffectLayer ();
    }
}

void CText::ensureEffectLayer () {
    if (m_text.effectLayer == nullptr) {
	return;
    }
    // Wallpaper Engine sizes the layer rect from the glyph bounds plus padding on both sides
    // (padding clamped to 512), not from the editor's "size" box. The size follows the text
    // exactly: effects work on the whole rect, so a rect left over from a wider text would bend
    // or cut the glyphs differently.
    const glm::vec2 pad = glm::min (m_text.padding, glm::vec2 (512.0f));
    const glm::ivec2 needed = glm::max (glm::ivec2 (glm::ceil (m_quadSize + 2.0f * pad)), glm::ivec2 (4));
    if (m_effectLayer != nullptr && needed == m_targetSize) {
	return;
    }
    m_targetSize = needed;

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

bool CText::distanceMode () const {
    const auto& style = m_text.style;
    return style.msdf || style.outline->value->getBool () || style.blur->value->getBool ()
	|| style.dropShadow->value->getBool ();
}

void CText::rebuild (const std::string& text) {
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
    m_lastDistanceMode = this->distanceMode ();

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

    this->buildPictures ();
    if (m_lastDistanceMode) {
	this->buildGlyphMesh ();
    } else {
	m_glyphVertices = 0;
    }
}

void CText::buildPictures () {
    m_hasPlain = false;
    m_hasColour = false;
    if (m_fonts->valid ()) {
	for (const auto& glyph : m_layout.glyphs) {
	    if (m_fonts->faces ()[glyph.face].colour) {
		m_hasColour = true;
	    } else if (!m_lastDistanceMode) {
		m_hasPlain = true;
	    }
	}
    }

    GLint maxTextureSize = 0;
    glGetIntegerv (GL_MAX_TEXTURE_SIZE, &maxTextureSize);
    const int maxSide = std::min<GLint> (maxTextureSize, 8192);

    // a picture cut at the texture limit keeps the text's top left corner in place
    const glm::vec2 size = glm::max (m_layout.size (), glm::vec2 (1.0f));
    m_quadSize = glm::min (size, glm::vec2 (static_cast<float> (maxSide)));
    m_quadOffset = { -(size.x - m_quadSize.x) * 0.5f, (size.y - m_quadSize.y) * 0.5f };
    m_textureSize = glm::ivec2 (m_quadSize);

    if (m_hasPlain) {
	const Typography::Bitmap bitmap
	    = Typography::rasterize (*m_fonts, m_layout, maxSide, Typography::GlyphKind::Plain);
	std::vector<uint8_t> coverage (static_cast<size_t> (bitmap.width) * bitmap.height);
	for (size_t i = 0; i < coverage.size (); i++) {
	    coverage[i] = bitmap.rgba[i * 4 + 3];
	}
	uploadPicture (m_plainTexture, GL_RED, bitmap.width, bitmap.height, coverage.data ());
    }
    if (m_hasColour) {
	const Typography::Bitmap bitmap
	    = Typography::rasterize (*m_fonts, m_layout, maxSide, Typography::GlyphKind::Colour);
	uploadPicture (m_colourTexture, GL_RGBA, bitmap.width, bitmap.height, bitmap.rgba.data ());
    }
    this->uploadQuadVertices ();
}

void CText::uploadQuadVertices () {
    // the text's own space: y up, the centre of its box at the origin; the first picture row is
    // the top of the text
    const float hx = m_quadSize.x * 0.5f;
    const float hy = m_quadSize.y * 0.5f;
    std::vector<float> vertices;
    addQuad (
	vertices, { m_quadOffset.x - hx, m_quadOffset.y - hy, m_quadOffset.x + hx, m_quadOffset.y + hy },
	{ 0.0f, 1.0f, 1.0f, 0.0f }
    );
    uploadVertices (m_quadVao, m_quadVbo, vertices);
}

void CText::buildGlyphMesh () {
    auto& atlas = DistanceAtlas::get ();
    const glm::vec2 centre (
	(m_layout.bounds.x + m_layout.bounds.z) * 0.5f, (m_layout.bounds.y + m_layout.bounds.w) * 0.5f
    );
    std::vector<float> vertices;
    // a full atlas starts over while this runs: the cells handed out before are gone, go again
    for (int attempt = 0; attempt < 2; attempt++) {
	vertices.clear ();
	bool lost = false;
	uint64_t generation = atlas.generation ();
	for (const auto& glyph : m_layout.glyphs) {
	    if (m_fonts->faces ()[glyph.face].colour) {
		continue;
	    }
	    const auto* cell = atlas.cell (*m_fonts, glyph.face, glyph.glyph);
	    if (atlas.generation () != generation) {
		lost = !vertices.empty ();
		generation = atlas.generation ();
		if (lost) {
		    break;
		}
	    }
	    if (cell == nullptr) {
		continue;
	    }
	    // atlas pixels to text pixels
	    const float scale = m_fonts->pixelSizeOf (glyph.face) / static_cast<float> (kAtlasPixelsPerEm);
	    const float left = glyph.x + cell->left * scale - centre.x;
	    const float top = glyph.y + cell->top * scale - centre.y;
	    const auto size = static_cast<float> (kAtlasSize);
	    addQuad (
		vertices,
		{ left, top - static_cast<float> (cell->height) * scale,
		  left + static_cast<float> (cell->width) * scale, top },
		{ static_cast<float> (cell->x) / size, static_cast<float> (cell->y + cell->height) / size,
		  static_cast<float> (cell->x + cell->width) / size, static_cast<float> (cell->y) / size }
	    );
	}
	if (!lost) {
	    break;
	}
    }
    m_atlasGeneration = atlas.generation ();
    m_glyphVertices = static_cast<GLsizei> (vertices.size () / 5);
    uploadVertices (m_glyphVao, m_glyphVbo, vertices);
}

void CText::draw (const glm::mat4& mvp, const glm::vec4& color) {
    const auto& style = m_text.style;

    if (style.background->value->getBool () && m_quadSize.x > 0.0f && m_quadSize.y > 0.0f) {
	// a panel behind the text: its box plus the padding on every side
	const glm::vec2 pad = glm::min (m_text.padding, glm::vec2 (512.0f));
	const glm::vec3 grow ((m_quadSize + 2.0f * pad) / m_quadSize, 1.0f);
	const glm::mat4 panel = glm::scale (mvp, grow);
	const glm::vec3 panelColor
	    = style.backgroundColor->value->getVec3 () * style.backgroundBrightness->value->getFloat ();
	const GLuint program = solidProgram ();
	glUseProgram (program);
	glUniformMatrix4fv (glGetUniformLocation (program, "uMVP"), 1, GL_FALSE, glm::value_ptr (panel));
	glUniform4f (glGetUniformLocation (program, "uColor"), panelColor.r, panelColor.g, panelColor.b, color.a);
	glBindVertexArray (m_quadVao);
	glDrawArrays (GL_TRIANGLES, 0, 6);
    }

    const auto use = [&mvp, &color] (const FontProgram& program, const GLuint texture, const glm::vec2& size) {
	if (program.id == 0) {
	    return false;
	}
	glUseProgram (program.id);
	glUniformMatrix4fv (program.mvp, 1, GL_FALSE, glm::value_ptr (mvp));
	glUniform4f (program.color, color.r, color.g, color.b, color.a);
	glActiveTexture (GL_TEXTURE0);
	glBindTexture (GL_TEXTURE_2D, texture);
	glUniform1i (program.texture0, 0);
	glUniform4f (program.texture0Resolution, size.x, size.y, size.x, size.y);
	return true;
    };

    if (m_lastDistanceMode && m_glyphVertices > 0) {
	// The style values in atlas pixels, with the engine's limits (its atlas is 32 pixels per
	// em and the sizes are text pixels at 300 dpi, hence 0.24 = 72 / 300)
	const float pointSize = std::clamp (m_text.pointSize->value->getFloat (), 1.0f, 256.0f);
	const auto scale = static_cast<float> (kAtlasScale);
	const float k = 32.0f / pointSize * 0.24f * scale;
	const bool shadowOn = style.dropShadow->value->getBool ();
	const float outline
	    = style.outline->value->getBool () ? std::max (style.outlineThickness->value->getFloat (), 1.0f) : 0.0f;
	const float blur = style.blur->value->getBool () ? std::max (style.blurSize->value->getFloat (), 0.01f) : 0.0f;
	const float shadow = shadowOn ? std::max (style.shadowSize->value->getFloat (), 0.01f) : 0.0f;
	const glm::vec2 offset = shadowOn ? style.shadowOffset->value->getVec2 () : glm::vec2 (0.0f);

	float outlineWidth = std::min (k * outline, 5.1f * scale);
	const float blurRadius = std::min (k * blur, 6.0f * scale);
	if (outlineWidth + blurRadius > 5.1f * scale) {
	    outlineWidth = std::max (5.1f * scale - blurRadius, 0.0f);
	}
	const float shadowRadius = std::min (k * shadow, 6.0f * scale);
	const glm::vec2 shadowOffset = glm::clamp (k * offset, glm::vec2 (-6.0f * scale), glm::vec2 (6.0f * scale));

	int variant = Variant_Distance;
	if (outline >= 1.0f) {
	    variant |= Variant_Outline;
	}
	if (blur > 0.0f) {
	    variant |= Variant_Blur;
	}
	if (shadow > 0.0f || glm::dot (offset, offset) > 1.1920929e-7f) {
	    variant |= Variant_Shadow;
	}
	const FontProgram& program = fontProgram (this->getAssetLocator (), variant);
	if (use (program, DistanceAtlas::get ().texture (), glm::vec2 (static_cast<float> (kAtlasSize)))) {
	    const glm::vec3& outlineColor = style.outlineColor->value->getVec3 ();
	    const glm::vec3& shadowColor = style.shadowColor->value->getVec3 ();
	    glUniform4f (
		program.renderVar[0], static_cast<float> (kAtlasRange), outlineWidth, blurRadius, shadowRadius
	    );
	    glUniform4f (program.renderVar[1], outlineColor.r, outlineColor.g, outlineColor.b, shadowOffset.x);
	    glUniform4f (program.renderVar[2], shadowColor.r, shadowColor.g, shadowColor.b, shadowOffset.y);
	    glUniform4f (program.renderVar[3], style.shadowOpacity->value->getFloat (), 0.0f, 0.0f, 0.0f);
	    glBindVertexArray (m_glyphVao);
	    glDrawArrays (GL_TRIANGLES, 0, m_glyphVertices);
	}
    } else if (m_hasPlain) {
	if (use (fontProgram (this->getAssetLocator (), 0), m_plainTexture, glm::vec2 (m_textureSize))) {
	    glBindVertexArray (m_quadVao);
	    glDrawArrays (GL_TRIANGLES, 0, 6);
	}
    }

    if (m_hasColour) {
	if (use (fontProgram (this->getAssetLocator (), Variant_Colour), m_colourTexture, glm::vec2 (m_textureSize))) {
	    glBindVertexArray (m_quadVao);
	    glDrawArrays (GL_TRIANGLES, 0, 6);
	}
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
    std::string renderedText;
    if (m_layerHandle != Scripting::kInvalidLayerHandle) {
	auto& se = this->getScene ().getScriptEngine ();
	se.tickLayer (
	    m_layerHandle, static_cast<double> (getScene ().getTime ()),
	    static_cast<double> (getScene ().getDeltaTime ()), static_cast<double> (getScene ().getFps ())
	);
	renderedText = se.layerText (m_layerHandle);
    } else {
	// a text bound to a user property changes with it
	renderedText = m_text.text->value->getString ();
    }

    if (renderedText != m_lastRenderedText || m_text.pointSize->value->getFloat () != m_lastPointSize
	|| this->distanceMode () != m_lastDistanceMode) {
	rebuild (renderedText);
    } else if (m_lastDistanceMode && m_atlasGeneration != DistanceAtlas::get ().generation ()) {
	this->buildGlyphMesh ();
    }
    if (m_layout.glyphs.empty () && !m_text.style.background->value->getBool ()) {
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

    // The layer's world matrix (its own transform inside its parents') in scene space, the pivot
    // the layout worked out from the alignment, then into the draw space.
    glm::mat4 model = getScene ().getSceneToDraw (m_text) * glm::translate (glm::mat4 (1.0f), this->anchorShift ())
	* getScene ().getWorldMatrix (m_text);
    model = glm::translate (model, glm::vec3 (m_layout.pivot, 0.0f));

    const glm::mat4 mvp = getScene ().getCamera ().getProjection () * getScene ().getCamera ().getLookAt () * model;

    glEnable (GL_BLEND);
    glBlendFunc (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    // Image layers can leave depth testing or face culling on, and alpha writes off; text is a flat
    // overlay drawn in scene order, so none of that may hide it
    glDisable (GL_DEPTH_TEST);
    glDisable (GL_CULL_FACE);
    glColorMask (GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    this->draw (mvp, glm::vec4 (color.r, color.g, color.b, color.a * alpha));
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
    glDisable (GL_CULL_FACE);
    glViewport (0, 0, static_cast<GLsizei> (size.x), static_cast<GLsizei> (size.y));
    glClearColor (0.0f, 0.0f, 0.0f, 0.0f);
    glClear (GL_COLOR_BUFFER_BIT);

    // the text's box sits in the middle of the target; the target's first row is the top
    const glm::mat4 mvp = glm::ortho (-size.x * 0.5f, size.x * 0.5f, -size.y * 0.5f, size.y * 0.5f)
	* glm::scale (glm::mat4 (1.0f), glm::vec3 (1.0f, -1.0f, 1.0f));

    glEnable (GL_BLEND);
    // keep a straight alpha in the target so the layer composites like an image
    glBlendFuncSeparate (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    this->draw (mvp, color);

    glBindFramebuffer (GL_FRAMEBUFFER, static_cast<GLuint> (previousFramebuffer));
    glViewport (previousViewport[0], previousViewport[1], previousViewport[2], previousViewport[3]);

    // the layer's own alpha is applied by the effect layer (its "alpha" binding)
    (void)alpha;
    m_effectLayer->render ();
}
