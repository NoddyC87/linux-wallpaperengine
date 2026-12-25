#include "CWallpaper.h"
#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/Render/Wallpapers/CScene.h"
#include "WallpaperEngine/Render/Wallpapers/CVideo.h"
#include "WallpaperEngine/Render/Wallpapers/CWeb.h"
#include <algorithm>
#include <cmath>

#include "WallpaperEngine/Data/Model/Project.h"
#include "WallpaperEngine/Data/Model/Wallpaper.h"

using namespace WallpaperEngine::Render;

CWallpaper::CWallpaper (
    const Wallpaper& wallpaperData, RenderContext& context, AudioContext& audioContext,
    const WallpaperState::TextureUVsScaling& scalingMode, const uint32_t& clampMode
) :
    ContextAware (context), FBOProvider (nullptr), m_wallpaperData (wallpaperData), m_audioContext (audioContext),
    m_state (scalingMode, clampMode), m_display (context.getApp ().getContext ().settings.render.display) {
    // generate the VAO to stop opengl from complaining
    glGenVertexArrays (1, &this->m_vaoBuffer);
    glBindVertexArray (this->m_vaoBuffer);

    this->setupShaders ();

    constexpr GLfloat texCoords[] = { 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 1.0f, 0.0f, 1.0f, 1.0f };

    // inverted positions so the final texture is rendered properly
    constexpr GLfloat position[] = { -1.0f, 1.0f,  0.0f, 1.0,  1.0f, 0.0f, -1.0f, -1.0f, 0.0f,
				     -1.0f, -1.0f, 0.0f, 1.0f, 1.0f, 0.0f, 1.0f,  -1.0f, 0.0f };

    glGenBuffers (1, &this->m_texCoordBuffer);
    glBindBuffer (GL_ARRAY_BUFFER, this->m_texCoordBuffer);
    glBufferData (GL_ARRAY_BUFFER, sizeof (texCoords), texCoords, GL_STATIC_DRAW);

    glGenBuffers (1, &this->m_positionBuffer);
    glBindBuffer (GL_ARRAY_BUFFER, this->m_positionBuffer);
    glBufferData (GL_ARRAY_BUFFER, sizeof (position), position, GL_STATIC_DRAW);
}

CWallpaper::~CWallpaper () {
    // destroy shader programs
    GLuint attachedShaders[2];
    GLsizei attachedCount = 0;

    // destroy shaders (we only attach 2 to each program)
    glGetAttachedShaders (this->m_shader, 2, &attachedCount, attachedShaders);

    for (auto i = 0; i < attachedCount; i++) {
	glDeleteShader (attachedShaders[i]);
    }

    glDeleteProgram (this->m_shader);

    // destroy used buffers
    glDeleteBuffers (1, &this->m_texCoordBuffer);
    glDeleteBuffers (1, &this->m_positionBuffer);
    glDeleteVertexArrays (1, &this->m_vaoBuffer);
}

bool CWallpaper::isReadyForScreenshot () const { return true; }

const AssetLocator& CWallpaper::getAssetLocator () const { return *this->m_wallpaperData.project.assetLocator; }

const Wallpaper& CWallpaper::getWallpaperData () const { return this->m_wallpaperData; }

GLuint CWallpaper::getWallpaperFramebuffer () const { return this->m_sceneFBO->getReadFramebuffer (); }

GLuint CWallpaper::getWallpaperTexture () const { return this->m_sceneFBO->getTextureID (0); }

void CWallpaper::setupShaders () {
    // reserve shaders in OpenGL
    const GLuint vertexShaderID = glCreateShader (GL_VERTEX_SHADER);

    // give shader's source code to OpenGL to be compiled
    const char* sourcePointer = "#version 330\n"
				"precision highp float;\n"
				"in vec3 a_Position;\n"
				"in vec2 a_TexCoord;\n"
				"out vec2 v_TexCoord;\n"
				"void main () {\n"
				"gl_Position = vec4 (a_Position, 1.0);\n"
				"v_TexCoord = a_TexCoord;\n"
				"}";

    glShaderSource (vertexShaderID, 1, &sourcePointer, nullptr);
    glCompileShader (vertexShaderID);

    GLint result = GL_FALSE;
    int infoLogLength = 0;

    // ensure the vertex shader was correctly compiled
    glGetShaderiv (vertexShaderID, GL_COMPILE_STATUS, &result);
    glGetShaderiv (vertexShaderID, GL_INFO_LOG_LENGTH, &infoLogLength);

    if (infoLogLength > 0) {
	const auto logBuffer = new char[infoLogLength + 1];
	// ensure logBuffer ends with a \0
	memset (logBuffer, 0, infoLogLength + 1);
	// get information about the error
	glGetShaderInfoLog (vertexShaderID, infoLogLength, nullptr, logBuffer);
	// throw an exception about the issue
	const std::string message = logBuffer;
	// free the buffer
	delete[] logBuffer;
	// throw an exception
	sLog.exception (message);
    }

    // reserve shaders in OpenGL
    const GLuint fragmentShaderID = glCreateShader (GL_FRAGMENT_SHADER);

    // give shader's source code to OpenGL to be compiled
    sourcePointer
	= "#version 330\n"
	  "precision highp float;\n"
	  "uniform sampler2D g_Texture0;\n"
	  "uniform sampler3D g_Texture1;\n"
	  "uniform vec4 g_Params;\n"
	  "uniform float g_LutParams;\n"
	  "uniform int g_ColourMode;\n"
	  "uniform vec4 g_BarColor;\n"
	  "uniform int g_BarMode;\n"
	  "in vec2 v_TexCoord;\n"
	  "out vec4 out_FragColor;\n"
	  "vec3 toHsv (vec3 c) {\n"
	  "float high = max (c.r, max (c.g, c.b));\n"
	  "float chroma = high - min (c.r, min (c.g, c.b));\n"
	  "float h = 0.0;\n"
	  "if (chroma > 1e-10) {\n"
	  "if (high == c.r) h = (c.g - c.b) / chroma;\n"
	  "else if (high == c.g) h = 2.0 + (c.b - c.r) / chroma;\n"
	  "else h = 4.0 + (c.r - c.g) / chroma;\n"
	  "h = fract (h / 6.0);\n"
	  "}\n"
	  "return vec3 (h, chroma / (high + 1e-10), high);\n"
	  "}\n"
	  "vec3 toRgb (vec3 c) {\n"
	  "vec3 k = clamp (abs (fract (c.xxx + vec3 (0.0, 2.0 / 3.0, 1.0 / 3.0)) * 6.0 - 3.0) - 1.0, 0.0, 1.0);\n"
	  "return c.z * (1.0 + c.y * (k - 1.0));\n"
	  "}\n"
	  "void main () {\n"
	  "vec4 color = texture (g_Texture0, v_TexCoord);\n"
	  // outside the wallpaper (fit and free modes leave bars): g_BarColor.a switches this on, and
	  // g_BarMode picks the fill: 0 the scene's clear colour, 1 black, 2 the edge pixels repeated,
	  // 3 the edge blurred along its length (33 samples over a quarter of the wallpaper)
	  "bool outside = g_BarColor.a > 0.5 && clamp (v_TexCoord, vec2 (0.0), vec2 (1.0)) != v_TexCoord;\n"
	  "if (outside) {\n"
	  "vec2 texel = 0.5 / vec2 (textureSize (g_Texture0, 0));\n"
	  "vec2 edge = clamp (v_TexCoord, texel, vec2 (1.0) - texel);\n"
	  "if (g_BarMode == 2) color = vec4 (texture (g_Texture0, edge).rgb, 1.0);\n"
	  "else if (g_BarMode == 3) {\n"
	  "vec2 along = (v_TexCoord.y < 0.0 || v_TexCoord.y > 1.0) ? vec2 (1.0, 0.0) : vec2 (0.0, 1.0);\n"
	  "vec3 sum = vec3 (0.0);\n"
	  "for (int i = -16; i <= 16; i++)\n"
	  "sum += texture (g_Texture0, clamp (edge + along * (float (i) / 128.0), texel, vec2 (1.0) - texel)).rgb;\n"
	  "color = vec4 (sum / 33.0, 1.0);\n"
	  "} else color = vec4 (g_BarMode == 1 ? vec3 (0.0) : g_BarColor.rgb, 1.0);\n"
	  "}\n"
	  // the colour options, as the engine's colour correction pass does them (bit 0), then the
	  // lookup table (bit 1)
	  "if ((g_ColourMode & 1) != 0) {\n"
	  "color.rgb = mix (vec3 (0.5), color.rgb, g_Params.y);\n"
	  "vec3 hsv = toHsv (color.rgb);\n"
	  "hsv.z *= g_Params.x; hsv.y *= g_Params.z; hsv.x += g_Params.w;\n"
	  "color.rgb = toRgb (hsv);\n"
	  "}\n"
	  "if ((g_ColourMode & 2) != 0) color.rgb = mix (color.rgb, texture (g_Texture1, color.rgb).rgb, "
	  "g_LutParams);\n"
	  "out_FragColor = vec4 (clamp (color.rgb, 0.0, 1.0), color.a);\n"
	  // black bands stay black whatever the colour options do
	  "if (outside && g_BarMode == 1) out_FragColor = vec4 (0.0, 0.0, 0.0, 1.0);\n"
	  "}";

    glShaderSource (fragmentShaderID, 1, &sourcePointer, nullptr);
    glCompileShader (fragmentShaderID);

    result = GL_FALSE;
    infoLogLength = 0;

    // ensure the vertex shader was correctly compiled
    glGetShaderiv (fragmentShaderID, GL_COMPILE_STATUS, &result);
    glGetShaderiv (fragmentShaderID, GL_INFO_LOG_LENGTH, &infoLogLength);

    if (infoLogLength > 0) {
	const auto logBuffer = new char[infoLogLength + 1];
	// ensure logBuffer ends with a \0
	memset (logBuffer, 0, infoLogLength + 1);
	// get information about the error
	glGetShaderInfoLog (fragmentShaderID, infoLogLength, nullptr, logBuffer);
	// throw an exception about the issue
	const std::string message = logBuffer;
	// free the buffer
	delete[] logBuffer;
	// throw an exception
	sLog.exception (message);
    }

    // create the final program
    this->m_shader = glCreateProgram ();
    // link the shaders together
    glAttachShader (this->m_shader, vertexShaderID);
    glAttachShader (this->m_shader, fragmentShaderID);
    glLinkProgram (this->m_shader);
    // check that the shader was properly linked
    result = GL_FALSE;
    infoLogLength = 0;

    glGetProgramiv (this->m_shader, GL_LINK_STATUS, &result);
    glGetProgramiv (this->m_shader, GL_INFO_LOG_LENGTH, &infoLogLength);

    if (infoLogLength > 0) {
	const auto logBuffer = new char[infoLogLength + 1];
	// ensure logBuffer ends with a \0
	memset (logBuffer, 0, infoLogLength + 1);
	// get information about the error
	glGetProgramInfoLog (this->m_shader, infoLogLength, nullptr, logBuffer);
	// throw an exception about the issue
	const std::string message = logBuffer;
	// free the buffer
	delete[] logBuffer;
	// throw an exception
	sLog.exception (message);
    }

    // after being liked shaders can be dettached and deleted
    glDetachShader (this->m_shader, vertexShaderID);
    glDetachShader (this->m_shader, fragmentShaderID);

    glDeleteShader (vertexShaderID);
    glDeleteShader (fragmentShaderID);

    // get textures
    this->g_Texture0 = glGetUniformLocation (this->m_shader, "g_Texture0");
    this->g_Texture1 = glGetUniformLocation (this->m_shader, "g_Texture1");
    this->g_Params = glGetUniformLocation (this->m_shader, "g_Params");
    this->g_LutParams = glGetUniformLocation (this->m_shader, "g_LutParams");
    this->g_ColourMode = glGetUniformLocation (this->m_shader, "g_ColourMode");
    this->g_BarColor = glGetUniformLocation (this->m_shader, "g_BarColor");
    this->g_BarMode = glGetUniformLocation (this->m_shader, "g_BarMode");
    this->a_Position = glGetAttribLocation (this->m_shader, "a_Position");
    this->a_TexCoord = glGetAttribLocation (this->m_shader, "a_TexCoord");
}

std::shared_ptr<const TextureProvider> CWallpaper::getLut () {
    const std::string& name = this->m_display.lut;
    if (name != this->m_lutName) {
	this->m_lutName = name;
	this->m_lut = nullptr;
	if (!name.empty () && name != "none") {
	    try {
		const auto texture = this->getContext ().resolveTexture ("lut/" + name);
		if (texture != nullptr && texture->getTarget () == GL_TEXTURE_3D) {
		    // read with the plain colour as coordinate: no repeat, no mipmaps
		    glBindTexture (GL_TEXTURE_3D, texture->getTextureID (0));
		    glTexParameteri (GL_TEXTURE_3D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		    glTexParameteri (GL_TEXTURE_3D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		    glTexParameteri (GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
		    glTexParameteri (GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		    glTexParameteri (GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		    glBindTexture (GL_TEXTURE_3D, 0);
		    this->m_lut = texture;
		} else {
		    sLog.error ("Colour lookup table '", name, "' is not a volume texture");
		}
	    } catch (const std::exception& e) {
		sLog.error ("Cannot load colour lookup table '", name, "': ", e.what ());
	    }
	}
    }
    return this->m_lut;
}

void CWallpaper::setDestinationFramebuffer (GLuint framebuffer) { this->m_destFramebuffer = framebuffer; }

void CWallpaper::setSpanInfo (const SpanInfo& spanInfo) { this->m_spanInfo = spanInfo; }

const CWallpaper::SpanInfo* CWallpaper::getSpanInfo () const {
    return this->m_spanInfo.has_value () ? &this->m_spanInfo.value () : nullptr;
}

void CWallpaper::updateUVs (const glm::ivec4& viewport, const bool vflip) {
    {
	const DisplayOptions& display = this->m_display;
	this->m_state.setAlignment (
	    {
		.position = glm::clamp (display.alignPosition, 0.0f, 100.0f) * 0.01f,
		.x = glm::clamp (display.alignX, 0.0f, 100.0f) * 0.01f,
		.y = glm::clamp (display.alignY, 0.0f, 100.0f) * 0.01f,
		.zoom = display.alignZoom * 0.01f,
	    }
	);
    }
    // update UVs if something has changed, otherwise use old values
    if (this->m_state.hasChanged (viewport, vflip, this->getWidth (), this->getHeight ())) {
	// Update wallpaper state
	this->m_state.updateState (viewport, vflip, this->getWidth (), this->getHeight ());
    }
}

void CWallpaper::render (
    const glm::ivec4& viewport, const bool vflip, const glm::ivec2& globalPosition, const glm::ivec2& logicalSize,
    const bool mirror
) {
    // Get current frame counter from the driver to avoid redundant scene renders
    const uint32_t currentFrame = this->getContext ().getDriver ().getFrameCounter ();
    const bool needsSceneRender = (currentFrame != this->m_lastRenderedFrame);
    const glm::ivec4 sceneViewport = this->m_spanInfo.has_value ()
	? glm::ivec4 { 0, 0, this->m_spanInfo->totalBounds.z, this->m_spanInfo->totalBounds.w }
	: viewport;

    float ustart, uend, vstart, vend;

    if (this->m_spanInfo.has_value ()) {
	// Span mode: treat bounding box as virtual viewport, scale wallpaper using
	// the normal scaling rules (fill/fit/stretch/default), then slice per monitor.
	const auto& span = this->m_spanInfo.value ();
	const float spanW = static_cast<float> (span.totalBounds.z);
	const float spanH = static_cast<float> (span.totalBounds.w);
	const float spanX = static_cast<float> (span.totalBounds.x);
	const float spanY = static_cast<float> (span.totalBounds.y);

	// Compute base UVs for the wallpaper scaled to the bounding box
	this->updateUVs (span.totalBounds, vflip);
	auto [baseUstart, baseUend, baseVstart, baseVend] = this->m_state.getTextureUVs ();

	// This viewport's relative position within the bounding box [0..1]
	// Use logicalSize (same coordinate space as globalPosition and totalBounds)
	const float relLeft = (static_cast<float> (globalPosition.x) - spanX) / spanW;
	const float relRight = (static_cast<float> (globalPosition.x + logicalSize.x) - spanX) / spanW;
	const float relTop = (static_cast<float> (globalPosition.y) - spanY) / spanH;
	const float relBottom = (static_cast<float> (globalPosition.y + logicalSize.y) - spanY) / spanH;

	// Interpolate within the base UVs to get this viewport's slice
	const float baseURange = baseUend - baseUstart;
	const float baseVRange = baseVend - baseVstart;

	ustart = baseUstart + relLeft * baseURange;
	uend = baseUstart + relRight * baseURange;
	vstart = baseVstart + relTop * baseVRange;
	vend = baseVstart + relBottom * baseVRange;

	// Log span debug info only on first few frames
	if (this->m_lastRenderedFrame < 5) {
	    sLog.debug (
		"SPAN DEBUG: viewport=", viewport.z, "x", viewport.w, " globalPos=(", globalPosition.x, ",",
		globalPosition.y, ")", " span=(", span.totalBounds.x, ",", span.totalBounds.y, ",", span.totalBounds.z,
		",", span.totalBounds.w, ")", " rel=[", relLeft, ",", relRight, "]x[", relTop, ",", relBottom, "]",
		" baseUV=[", baseUstart, ",", baseUend, "]x[", baseVstart, ",", baseVend, "]", " finalUV=[", ustart,
		",", uend, "]x[", vstart, ",", vend, "]"
	    );
	}
    } else {
	// Normal mode: compute UVs based on viewport dimensions and wallpaper resolution
	updateUVs (viewport, vflip);
	auto uvs = this->m_state.getTextureUVs ();
	ustart = uvs.ustart;
	uend = uvs.uend;
	vstart = uvs.vstart;
	vend = uvs.vend;
    }

    // The scene is drawn at the size the screens show it. Every screen this wallpaper is on says
    // how big it shows it; a frame is drawn at the largest size the screens of the frame before
    // asked for (the very first frame at its first screen's)
    const float shown = shownScale ({ this->getWidth (), this->getHeight () }, viewport, ustart, uend, vstart, vend);
    if (needsSceneRender) {
	this->applyRenderScale (this->m_shownScale > 0.0f ? this->m_shownScale : shown);
	this->m_shownScale = shown;
    } else {
	this->m_shownScale = std::max (this->m_shownScale, shown);
    }

#if !NDEBUG
    glPushDebugGroup (GL_DEBUG_SOURCE_APPLICATION, 0, -1, "Rendering scene");
#endif /* !NDEBUG */
    if (needsSceneRender) {
	this->renderFrame (sceneViewport);
	this->m_lastRenderedFrame = currentFrame;
    }
#if !NDEBUG
    glPopDebugGroup ();
    glPushDebugGroup (GL_DEBUG_SOURCE_APPLICATION, 0, -1, "Rendering scene to output");
#endif /* !NDEBUG */

    // per-wallpaper display options: mirror, colour options
    const DisplayOptions& display = this->m_display;
    // the screen's own mirroring (duplicate layout) adds to the wallpaper's
    if (display.flip != mirror) {
	std::swap (ustart, uend);
    }
    const auto lut = this->getLut ();
    const int colourMode = (display.colourNeutral () ? 0 : 1) | (lut != nullptr ? 2 : 0);

    const GLfloat texCoords[] = {
	ustart, vstart, uend, vstart, ustart, vend, ustart, vend, uend, vstart, uend, vend,
    };

    glViewport (viewport.x, viewport.y, viewport.z, viewport.w);

    glBindFramebuffer (GL_FRAMEBUFFER, this->m_destFramebuffer);

    glBindVertexArray (this->m_vaoBuffer);

    glDisable (GL_BLEND);
    glDisable (GL_DEPTH_TEST);
    glDisable (GL_CULL_FACE);
    // do not use any shader
    glUseProgram (this->m_shader);
    // activate scene texture
    glActiveTexture (GL_TEXTURE0);
    glBindTexture (GL_TEXTURE_2D, this->getWallpaperTexture ());
    // set uniforms and attribs
    glEnableVertexAttribArray (this->a_TexCoord);
    glBindBuffer (GL_ARRAY_BUFFER, this->m_texCoordBuffer);
    glBufferData (GL_ARRAY_BUFFER, sizeof (texCoords), texCoords, GL_STATIC_DRAW);
    glVertexAttribPointer (this->a_TexCoord, 2, GL_FLOAT, GL_FALSE, 0, nullptr);

    glEnableVertexAttribArray (this->a_Position);
    glBindBuffer (GL_ARRAY_BUFFER, this->m_positionBuffer);
    glVertexAttribPointer (this->a_Position, 3, GL_FLOAT, GL_FALSE, 0, nullptr);

    glUniform1i (this->g_Texture0, 0);
    {
	const glm::vec4 params = display.colourParams ();
	glUniform4fv (this->g_Params, 1, &params[0]);
	glUniform1f (this->g_LutParams, glm::clamp (display.lutAmount, 0.0f, 100.0f) / 100.0f);
	glUniform1i (this->g_ColourMode, colourMode);
	glUniform1i (this->g_Texture1, 1);
	if (lut != nullptr) {
	    glActiveTexture (GL_TEXTURE1);
	    glBindTexture (GL_TEXTURE_3D, lut->getTextureID (0));
	    glActiveTexture (GL_TEXTURE0);
	}
    }
    {
	const glm::vec3 bars = this->getBarColour ();
	glUniform4f (this->g_BarColor, bars.r, bars.g, bars.b, this->m_state.hasBars () ? 1.0f : 0.0f);
	glUniform1i (this->g_BarMode, display.bars);
    }
    // write the framebuffer to the screen
    glBindBuffer (GL_ARRAY_BUFFER, this->m_texCoordBuffer);
    glDrawArrays (GL_TRIANGLES, 0, 6);

#if !NDEBUG
    glPopDebugGroup ();
#endif /* !NDEBUG */
}

void CWallpaper::setPause (bool newState) { }

void CWallpaper::setupFramebuffers () {
    // the scene's own size until a screen says how big it is shown
    const uint32_t width = std::max (this->getWidth (), 1);
    const uint32_t height = std::max (this->getHeight (), 1);
    this->setRenderSize ({ width, height });
    const uint32_t clamp = this->m_state.getClampingMode ();

    // create framebuffer for the scene
    this->m_sceneFBO = this->create (
	"_rt_FullFrameBuffer", TextureFormat_ARGB8888, clamp, 1.0, { width, height }, { width, height }
    );

    this->alias ("_rt_MipMappedFrameBuffer", "_rt_FullFrameBuffer");
}

AudioContext& CWallpaper::getAudioContext () const { return this->m_audioContext; }

const WallpaperState& CWallpaper::getState () const { return this->m_state; }

std::shared_ptr<const CFBO> CWallpaper::findFBO (const std::string& name) const {
    const auto fbo = this->find (name);

    if (fbo == nullptr) {
	sLog.exception ("Cannot find FBO ", name);
    }

    return fbo;
}

std::shared_ptr<const CFBO> CWallpaper::getFBO () const { return this->m_sceneFBO; }

void CWallpaper::setRenderSize (const glm::uvec2 size) {
    this->m_renderSize = size;
    const glm::vec2 pixels (std::max (size.x, 1u), std::max (size.y, 1u));
    this->m_screenUniform = glm::vec3 (pixels, pixels.x / pixels.y);
    this->m_texelSizeUniform = 1.0f / pixels;
    this->m_texelSizeHalfUniform = 0.5f / pixels;
}

void CWallpaper::followSceneSize (const std::shared_ptr<const CFBO>& target, const uint32_t divisor) {
    if (target == nullptr) {
	return;
    }
    const uint32_t by = std::max (divisor, 1u);
    this->m_sizeFollowers.emplace_back (target, by);
    target->resize (std::max (this->m_renderSize.x / by, 1u), std::max (this->m_renderSize.y / by, 1u));
}

float CWallpaper::shownScale (
    const glm::ivec2 scene, const glm::ivec4& viewport, const float ustart, const float uend, const float vstart,
    const float vend
) {
    const float width = static_cast<float> (scene.x) * std::abs (uend - ustart);
    const float height = static_cast<float> (scene.y) * std::abs (vend - vstart);
    if (!(width > 0.0f) || !(height > 0.0f) || viewport.z <= 0 || viewport.w <= 0) {
	return 0.0f;
    }
    // a stretched picture is drawn sharp along both sides
    return std::max (static_cast<float> (viewport.z) / width, static_cast<float> (viewport.w) / height);
}

glm::uvec2 CWallpaper::renderSizeFor (const glm::ivec2 scene, float scale, const int limit) {
    const auto sceneWidth = static_cast<float> (std::max (scene.x, 1));
    const auto sceneHeight = static_cast<float> (std::max (scene.y, 1));
    const auto most = static_cast<uint32_t> (std::max (limit, 8));
    scale = std::min ({ scale, static_cast<float> (most) / sceneWidth, static_cast<float> (most) / sceneHeight });
    return {
	std::clamp (static_cast<uint32_t> (std::lround (sceneWidth * scale)), 8u, most),
	std::clamp (static_cast<uint32_t> (std::lround (sceneHeight * scale)), 8u, most),
    };
}

void CWallpaper::applyRenderScale (float scale) {
    if (!this->drawsAtShownSize () || this->m_sceneFBO == nullptr) {
	return;
    }
    const float forced = this->getContext ().getApp ().getContext ().settings.render.sceneScale;
    if (forced > 0.0f) {
	scale = forced;
    }
    if (!(scale > 0.0f) || !std::isfinite (scale)) {
	return;
    }

    // what the GPU can hold, asked once
    static GLint limit = 0;
    if (limit == 0) {
	GLint texture = 0, renderbuffer = 0, viewportDims[2] = {};
	glGetIntegerv (GL_MAX_TEXTURE_SIZE, &texture);
	glGetIntegerv (GL_MAX_RENDERBUFFER_SIZE, &renderbuffer);
	glGetIntegerv (GL_MAX_VIEWPORT_DIMS, viewportDims);
	limit = std::max (
	    std::min (
		{ texture > 0 ? texture : 4096, renderbuffer > 0 ? renderbuffer : 4096,
		  viewportDims[0] > 0 ? viewportDims[0] : 4096, viewportDims[1] > 0 ? viewportDims[1] : 4096 }
	    ),
	    64
	);
    }
    const glm::uvec2 size = renderSizeFor ({ this->getWidth (), this->getHeight () }, scale, limit);
    if (size == this->m_renderSize) {
	return;
    }
    sLog.out (
	"Drawing the scene at ", size.x, "x", size.y, " (its own size is ", this->getWidth (), "x", this->getHeight (),
	")"
    );
    this->setRenderSize (size);
    this->m_sceneFBO->resize (size.x, size.y);
    std::erase_if (this->m_sizeFollowers, [] (const auto& follower) { return follower.first.expired (); });
    for (const auto& [weak, divisor] : this->m_sizeFollowers) {
	if (const auto target = weak.lock ()) {
	    target->resize (std::max (size.x / divisor, 1u), std::max (size.y / divisor, 1u));
	}
    }
}

std::shared_ptr<const CFBO> CWallpaper::captureFrame () {
    const auto width = static_cast<GLint> (this->m_sceneFBO->getRealWidth ());
    const auto height = static_cast<GLint> (this->m_sceneFBO->getRealHeight ());

    if (this->m_frameCopy != nullptr) {
	this->m_frameCopy->resize (static_cast<uint32_t> (width), static_cast<uint32_t> (height));
    } else {
	this->m_frameCopy = std::make_shared<CFBO> (
	    "_rt_FullFrameBufferCopy", TextureFormat_ARGB8888, TextureFlags_ClampUVs, 1.0f, width, height, width, height
	);
    }

    GLint previousRead = 0, previousDraw = 0;
    glGetIntegerv (GL_READ_FRAMEBUFFER_BINDING, &previousRead);
    glGetIntegerv (GL_DRAW_FRAMEBUFFER_BINDING, &previousDraw);
    // the copy must be complete whatever the pass about to draw has masked
    GLboolean mask[4] = {};
    glGetBooleanv (GL_COLOR_WRITEMASK, mask);
    glColorMask (GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

    glBindFramebuffer (GL_READ_FRAMEBUFFER, this->m_sceneFBO->getFramebuffer ());
    glBindFramebuffer (GL_DRAW_FRAMEBUFFER, this->m_frameCopy->getFramebuffer ());
    glBlitFramebuffer (0, 0, width, height, 0, 0, width, height, GL_COLOR_BUFFER_BIT, GL_NEAREST);

    glColorMask (mask[0], mask[1], mask[2], mask[3]);
    glBindFramebuffer (GL_READ_FRAMEBUFFER, static_cast<GLuint> (previousRead));
    glBindFramebuffer (GL_DRAW_FRAMEBUFFER, static_cast<GLuint> (previousDraw));
    return this->m_frameCopy;
}

std::unique_ptr<CWallpaper> CWallpaper::fromWallpaper (
    const Wallpaper& wallpaper, RenderContext& context, AudioContext& audioContext,
    WebBrowser::WebBrowserContext* browserContext, const WallpaperState::TextureUVsScaling& scalingMode,
    const uint32_t& clampMode
) {
    if (wallpaper.is<Scene> ()) {
	return std::make_unique<WallpaperEngine::Render::Wallpapers::CScene> (
	    wallpaper, context, audioContext, scalingMode, clampMode
	);
    }

    if (wallpaper.is<Video> ()) {
	return std::make_unique<WallpaperEngine::Render::Wallpapers::CVideo> (
	    wallpaper, context, audioContext, scalingMode, clampMode
	);
    }

    if (wallpaper.is<Web> ()) {
	return std::make_unique<WallpaperEngine::Render::Wallpapers::CWeb> (
	    wallpaper, context, audioContext, *browserContext, scalingMode, clampMode
	);
    }

    sLog.exception ("Unsupported wallpaper type");
}

glm::vec4 CWallpaper::getVisibleMargins () const {
    const auto uvs = this->m_state.getTextureUVs ();
    const float w = static_cast<float> (this->getWidth ());
    const float h = static_cast<float> (this->getHeight ());
    const float u0 = std::clamp (std::min (uvs.ustart, uvs.uend), 0.0f, 1.0f);
    const float u1 = std::clamp (std::max (uvs.ustart, uvs.uend), 0.0f, 1.0f);
    const float v0 = std::clamp (std::min (uvs.vstart, uvs.vend), 0.0f, 1.0f);
    const float v1 = std::clamp (std::max (uvs.vstart, uvs.vend), 0.0f, 1.0f);
    // v runs from the top of the scene texture; scene y runs up from the bottom
    return { u0 * w, v0 * h, (1.0f - u1) * w, (1.0f - v1) * h };
}
