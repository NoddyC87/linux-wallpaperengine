#include "CFBO.h"
#include "WallpaperEngine/Logging/Log.h"
#include <algorithm>

using namespace WallpaperEngine::Render;

namespace {
struct PixelFormat {
    GLint internal;
    GLenum layout;
    GLenum type;
};

/** The format of a target's pixels: 8-bit RGBA unless the effect asks for something else */
PixelFormat pixelFormat (const TextureFormat format) {
    GLint internal = GL_RGBA8;
    GLenum layout = GL_RGBA;
    GLenum type = GL_UNSIGNED_BYTE;
    switch (format) {
	case TextureFormat_RGB888:
	    internal = GL_RGB8;
	    layout = GL_RGB;
	    break;
	case TextureFormat_RG88:
	    internal = GL_RG8;
	    layout = GL_RG;
	    break;
	case TextureFormat_R8:
	    internal = GL_R8;
	    layout = GL_RED;
	    break;
	case TextureFormat_RG1616f:
	    internal = GL_RG16F;
	    layout = GL_RG;
	    type = GL_HALF_FLOAT;
	    break;
	case TextureFormat_R16f:
	    internal = GL_R16F;
	    layout = GL_RED;
	    type = GL_HALF_FLOAT;
	    break;
	case TextureFormat_RGBA16161616f:
	    internal = GL_RGBA16F;
	    type = GL_HALF_FLOAT;
	    break;
	case TextureFormat_RGB161616f:
	    internal = GL_RGB16F;
	    layout = GL_RGB;
	    type = GL_HALF_FLOAT;
	    break;
	case TextureFormat_RGBa1010102:
	    internal = GL_RGB10_A2;
	    type = GL_UNSIGNED_INT_2_10_10_10_REV;
	    break;
	default:
	    break;
    }
    return { internal, layout, type };
}
} // namespace

CFBO::CFBO (
    std::string name, const TextureFormat format, const uint32_t flags, const float scale, uint32_t realWidth,
    uint32_t realHeight, uint32_t textureWidth, uint32_t textureHeight
) : m_scale (scale), m_name (std::move (name)), m_format (format), m_flags (flags) {
    // create an empty texture that'll be free'd so the FBO is transparent
    constexpr GLenum drawBuffers[1] = { GL_COLOR_ATTACHMENT0 };
    // create the main framebuffer
    glGenFramebuffers (1, &this->m_framebuffer);
    glBindFramebuffer (GL_FRAMEBUFFER, this->m_framebuffer);
    // create the main texture
    glGenTextures (1, &this->m_texture);
    // bind the new texture to set settings on it
    glBindTexture (GL_TEXTURE_2D, this->m_texture);
    // give OpenGL an empty image
    {
	const auto [internal, layout, type] = pixelFormat (format);
	glTexImage2D (GL_TEXTURE_2D, 0, internal, textureWidth, textureHeight, 0, layout, type, nullptr);
    }
    // label stuff for debugging
#if !NDEBUG
    glObjectLabel (GL_TEXTURE, this->m_texture, -1, this->m_name.c_str ());
#endif /* DEBUG */
    // set filtering parameters, otherwise the texture is not rendered
    if (flags & TextureFlags_ClampUVs) {
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    } else if (flags & TextureFlags_ClampUVsBorder) {
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
    } else {
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    }

    if (flags & TextureFlags_NoInterpolation) {
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    } else {
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    }

    glTexParameterf (GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY, 8.0f);

    // set the texture as the colour attachmend #0
    glFramebufferTexture2D (GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, this->m_texture, 0);
    // finally set the list of draw buffers
    glDrawBuffers (1, drawBuffers);

    // ensure first framebuffer is okay
    if (glCheckFramebufferStatus (GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
	sLog.exception ("Framebuffers are not properly set");
    }

    // Layer framebuffers must start transparent. The scene clear color is often opaque,
    // and using it here makes empty layer areas render as solid rectangles.
    GLfloat previousClearColor[4] = {};
    glGetFloatv (GL_COLOR_CLEAR_VALUE, previousClearColor);
    glClearColor (0.0f, 0.0f, 0.0f, 0.0f);
    glClear (GL_COLOR_BUFFER_BIT);
    glClearColor (previousClearColor[0], previousClearColor[1], previousClearColor[2], previousClearColor[3]);

    this->m_resolution = { textureWidth, textureHeight, realWidth, realHeight };

    // create the textureframe entries
    const auto frame = std::make_shared<Frame> ();

    frame->frameNumber = 0;
    frame->frametime = 0;
    frame->height1 = textureHeight;
    frame->height2 = realHeight;
    frame->width1 = textureWidth;
    frame->width2 = realWidth;
    frame->x = 0;
    frame->y = 0;

    this->m_frames.push_back (frame);
}

CFBO::~CFBO () {
    // free opengl texture and framebuffer
    glDeleteTextures (1, &this->m_texture);
    glDeleteFramebuffers (1, &this->m_framebuffer);
    if (this->m_depthbuffer != GL_NONE) {
	glDeleteRenderbuffers (1, &this->m_depthbuffer);
    }
    if (this->m_sampledFramebuffer != GL_NONE) {
	glDeleteRenderbuffers (1, &this->m_sampledColour);
	glDeleteFramebuffers (1, &this->m_sampledFramebuffer);
    }
}

const std::string& CFBO::getName () const { return this->m_name; }

const float& CFBO::getScale () const { return this->m_scale; }

TextureFormat CFBO::getFormat () const { return this->m_format; }

uint32_t CFBO::getFlags () const { return this->m_flags; }

GLuint CFBO::getFramebuffer () const {
    if (this->m_sampledFramebuffer != GL_NONE) {
	// whoever asks is about to draw (or to copy from it, which brings the samples together too)
	this->m_sampledAhead = true;
	return this->m_sampledFramebuffer;
    }
    return this->m_framebuffer;
}

GLuint CFBO::getDepthbuffer () const { return this->m_depthbuffer; }

void CFBO::makeFloat () const {
    if (this->m_format == TextureFormat_RGBA16161616f) {
	return;
    }
    this->m_format = TextureFormat_RGBA16161616f;
    glBindTexture (GL_TEXTURE_2D, this->m_texture);
    glTexImage2D (
	GL_TEXTURE_2D, 0, GL_RGBA16F, static_cast<GLsizei> (this->m_resolution.x),
	static_cast<GLsizei> (this->m_resolution.y), 0, GL_RGBA, GL_HALF_FLOAT, nullptr
    );
    glBindTexture (GL_TEXTURE_2D, 0);
}

void CFBO::enableMipmaps () const {
    uint32_t levels = 1;
    for (auto size = static_cast<uint32_t> (std::max (this->m_resolution.x, this->m_resolution.y)); size > 1;
	 size /= 2) {
	levels++;
    }
    this->m_mipmaps = levels;
    glBindTexture (GL_TEXTURE_2D, this->m_texture);
    glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glGenerateMipmap (GL_TEXTURE_2D);
    glBindTexture (GL_TEXTURE_2D, 0);
}

void CFBO::updateMipmaps () const {
    if (this->m_mipmaps <= 1) {
	return;
    }
    glBindTexture (GL_TEXTURE_2D, this->m_texture);
    glGenerateMipmap (GL_TEXTURE_2D);
    glBindTexture (GL_TEXTURE_2D, 0);
}

void CFBO::makeDepthPicture () const {
    this->m_depthPicture = true;
    GLint previous = 0;
    glGetIntegerv (GL_FRAMEBUFFER_BINDING, &previous);
    glBindTexture (GL_TEXTURE_2D, this->m_texture);
    glTexImage2D (
	GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, static_cast<GLsizei> (this->m_resolution.x),
	static_cast<GLsizei> (this->m_resolution.y), 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, nullptr
    );
    glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameterf (GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY, 1.0f);
    // reading gives 1 where the depth asked about is not behind what is stored
    glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
    glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
    glBindTexture (GL_TEXTURE_2D, 0);

    glBindFramebuffer (GL_FRAMEBUFFER, this->m_framebuffer);
    glFramebufferTexture2D (GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
    glFramebufferTexture2D (GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, this->m_texture, 0);
    glDrawBuffer (GL_NONE);
    glReadBuffer (GL_NONE);
    if (glCheckFramebufferStatus (GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
	sLog.error ("The shadow picture ", this->m_name, " cannot be drawn into");
    }
    glBindFramebuffer (GL_FRAMEBUFFER, static_cast<GLuint> (previous));
}

void CFBO::addDepth (int samples) const {
    if (this->m_depthbuffer != GL_NONE) {
	return;
    }
    GLint limit = 1;
    glGetIntegerv (GL_MAX_SAMPLES, &limit);
    samples = std::clamp (samples, 1, std::max (limit, 1));
    this->m_samples = samples;
    const auto width = static_cast<GLsizei> (this->m_resolution.x);
    const auto height = static_cast<GLsizei> (this->m_resolution.y);

    GLint previous = 0;
    glGetIntegerv (GL_FRAMEBUFFER_BINDING, &previous);
    glGenRenderbuffers (1, &this->m_depthbuffer);
    glBindRenderbuffer (GL_RENDERBUFFER, this->m_depthbuffer);
    if (samples > 1) {
	glRenderbufferStorageMultisample (GL_RENDERBUFFER, samples, GL_DEPTH_COMPONENT32F, width, height);
	glGenRenderbuffers (1, &this->m_sampledColour);
	glBindRenderbuffer (GL_RENDERBUFFER, this->m_sampledColour);
	glRenderbufferStorageMultisample (
	    GL_RENDERBUFFER, samples, this->m_format == TextureFormat_RGBA16161616f ? GL_RGBA16F : GL_RGBA8, width,
	    height
	);
	glGenFramebuffers (1, &this->m_sampledFramebuffer);
	glBindFramebuffer (GL_FRAMEBUFFER, this->m_sampledFramebuffer);
	glFramebufferRenderbuffer (GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, this->m_sampledColour);
    } else {
	glRenderbufferStorage (GL_RENDERBUFFER, GL_DEPTH_COMPONENT32F, width, height);
	glBindFramebuffer (GL_FRAMEBUFFER, this->m_framebuffer);
    }
    glFramebufferRenderbuffer (GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, this->m_depthbuffer);
    if (glCheckFramebufferStatus (GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
	sLog.error ("Cannot give ", this->m_name, " a depth buffer");
    }
    glBindFramebuffer (GL_FRAMEBUFFER, static_cast<GLuint> (previous));
    glBindRenderbuffer (GL_RENDERBUFFER, 0);
}

void CFBO::resolve () const {
    if (this->m_sampledFramebuffer == GL_NONE || !this->m_sampledAhead) {
	return;
    }
    this->m_sampledAhead = false;
    const auto width = static_cast<GLint> (this->m_resolution.x);
    const auto height = static_cast<GLint> (this->m_resolution.y);
    GLint previousRead = 0, previousDraw = 0;
    glGetIntegerv (GL_READ_FRAMEBUFFER_BINDING, &previousRead);
    glGetIntegerv (GL_DRAW_FRAMEBUFFER_BINDING, &previousDraw);
    GLboolean mask[4] = {};
    glGetBooleanv (GL_COLOR_WRITEMASK, mask);
    const GLboolean scissor = glIsEnabled (GL_SCISSOR_TEST);
    glColorMask (GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDisable (GL_SCISSOR_TEST);
    glBindFramebuffer (GL_READ_FRAMEBUFFER, this->m_sampledFramebuffer);
    glBindFramebuffer (GL_DRAW_FRAMEBUFFER, this->m_framebuffer);
    glBlitFramebuffer (0, 0, width, height, 0, 0, width, height, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glColorMask (mask[0], mask[1], mask[2], mask[3]);
    if (scissor) {
	glEnable (GL_SCISSOR_TEST);
    }
    glBindFramebuffer (GL_READ_FRAMEBUFFER, static_cast<GLuint> (previousRead));
    glBindFramebuffer (GL_DRAW_FRAMEBUFFER, static_cast<GLuint> (previousDraw));
}

GLuint CFBO::getReadFramebuffer () const {
    this->resolve ();
    return this->m_framebuffer;
}

GLuint CFBO::getTextureID (uint32_t imageIndex) const {
    this->resolve ();
    return this->m_texture;
}

uint32_t CFBO::getTextureWidth (uint32_t imageIndex) const { return this->m_resolution.x; }

uint32_t CFBO::getTextureHeight (uint32_t imageIndex) const { return this->m_resolution.y; }

uint32_t CFBO::getRealWidth () const { return this->m_resolution.z; }

uint32_t CFBO::getRealHeight () const { return this->m_resolution.w; }

const std::vector<FrameSharedPtr>& CFBO::getFrames () const { return this->m_frames; }

const glm::vec4* CFBO::getResolution () const { return &this->m_resolution; }

bool CFBO::isAnimated () const { return false; }

uint32_t CFBO::getSpritesheetCols () const {
    return 0; // FBOs don't have spritesheets
}

uint32_t CFBO::getSpritesheetRows () const {
    return 0; // FBOs don't have spritesheets
}

uint32_t CFBO::getSpritesheetFrames () const {
    return 0; // FBOs don't have spritesheets
}

float CFBO::getSpritesheetDuration () const {
    return 0.0f; // FBOs don't have spritesheets
}

void CFBO::incrementUsageCount () const { }
void CFBO::decrementUsageCount () const { }
void CFBO::update () const { }
// FBOs are always ready
bool CFBO::isReady () const { return true; }

void CFBO::clear (const glm::vec4& colour) const {
    GLint previous = 0;
    GLfloat previousColour[4] = {};
    glGetIntegerv (GL_DRAW_FRAMEBUFFER_BINDING, &previous);
    glGetFloatv (GL_COLOR_CLEAR_VALUE, previousColour);

    glBindFramebuffer (GL_FRAMEBUFFER, this->m_framebuffer);
    glColorMask (GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glClearColor (colour.r, colour.g, colour.b, colour.a);
    glClear (GL_COLOR_BUFFER_BIT);

    glClearColor (previousColour[0], previousColour[1], previousColour[2], previousColour[3]);
    glBindFramebuffer (GL_FRAMEBUFFER, static_cast<GLuint> (previous));
}

void CFBO::swapContents (CFBO& other) {
    std::swap (this->m_framebuffer, other.m_framebuffer);
    std::swap (this->m_depthbuffer, other.m_depthbuffer);
    std::swap (this->m_texture, other.m_texture);
    std::swap (this->m_resolution, other.m_resolution);
    std::swap (this->m_format, other.m_format);
    std::swap (this->m_flags, other.m_flags);
    std::swap (this->m_scale, other.m_scale);
    std::swap (this->m_frames, other.m_frames);
}

void CFBO::resize (const uint32_t width, const uint32_t height) const {
    const uint32_t w = std::max (width, 1u);
    const uint32_t h = std::max (height, 1u);
    if (static_cast<uint32_t> (this->m_resolution.x) == w && static_cast<uint32_t> (this->m_resolution.y) == h) {
	return;
    }
    this->m_resolution = { w, h, w, h };
    for (const auto& frame : this->m_frames) {
	frame->width1 = frame->width2 = static_cast<float> (w);
	frame->height1 = frame->height2 = static_cast<float> (h);
    }

    glBindTexture (GL_TEXTURE_2D, this->m_texture);
    if (this->m_depthPicture) {
	glTexImage2D (
	    GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, static_cast<GLsizei> (w), static_cast<GLsizei> (h), 0,
	    GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, nullptr
	);
    } else {
	const auto [internal, layout, type] = pixelFormat (this->m_format);
	glTexImage2D (
	    GL_TEXTURE_2D, 0, internal, static_cast<GLsizei> (w), static_cast<GLsizei> (h), 0, layout, type, nullptr
	);
    }
    if (this->m_mipmaps > 1) {
	uint32_t levels = 1;
	for (uint32_t size = std::max (w, h); size > 1; size /= 2) {
	    levels++;
	}
	this->m_mipmaps = levels;
	glGenerateMipmap (GL_TEXTURE_2D);
    }
    glBindTexture (GL_TEXTURE_2D, 0);

    if (this->m_depthbuffer != GL_NONE) {
	glBindRenderbuffer (GL_RENDERBUFFER, this->m_depthbuffer);
	if (this->m_samples > 1) {
	    glRenderbufferStorageMultisample (
		GL_RENDERBUFFER, this->m_samples, GL_DEPTH_COMPONENT32F, static_cast<GLsizei> (w),
		static_cast<GLsizei> (h)
	    );
	} else {
	    glRenderbufferStorage (
		GL_RENDERBUFFER, GL_DEPTH_COMPONENT32F, static_cast<GLsizei> (w), static_cast<GLsizei> (h)
	    );
	}
    }
    if (this->m_sampledColour != GL_NONE) {
	glBindRenderbuffer (GL_RENDERBUFFER, this->m_sampledColour);
	glRenderbufferStorageMultisample (
	    GL_RENDERBUFFER, this->m_samples, this->m_format == TextureFormat_RGBA16161616f ? GL_RGBA16F : GL_RGBA8,
	    static_cast<GLsizei> (w), static_cast<GLsizei> (h)
	);
	this->m_sampledAhead = false;
    }
    glBindRenderbuffer (GL_RENDERBUFFER, 0);

    if (!this->m_depthPicture) {
	this->clear (glm::vec4 (0.0f));
    }
}
