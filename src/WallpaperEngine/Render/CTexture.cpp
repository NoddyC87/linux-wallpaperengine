#include "CTexture.h"
#include "WallpaperEngine/Logging/Log.h"

#include <lz4.h>

#define STB_IMAGE_IMPLEMENTATION
#include "RenderContext.h"

#include <cstring>
#include <stb_image.h>
#include <vector>

using namespace WallpaperEngine::Render;

CTexture::CTexture (RenderContext& context, TextureUniquePtr header) :
    Helpers::ContextAware (context), m_header (std::move (header)) {
    // ensure the header is parsed
    this->setupResolution ();
    // fails here, before anything is created, when the format cannot be loaded
    std::ignore = this->setupInternalFormat ();

    // videos are a bit special, they only have one framebuffer, one mipmap
    if (this->m_header->isVideoMp4 || this->m_header->flags & TextureFlags_Video) {
	if (this->m_header->images.empty () || this->m_header->images.begin ()->second.empty ()) {
	    sLog.exception ("Cannot load video texture, no mipmaps found");
	}

	// generate the texture and set it up to be used by the player
	this->m_textureID = new GLuint[1];
	glGenTextures (1, this->m_textureID);
	this->setupOpenGLParameters (0);

	const auto mipmap = *this->m_header->images.begin ()->second.begin ();

	this->m_player = std::make_unique<GLPlayer> (
	    this->getContext (), this->m_textureID[0],
	    std::make_unique<MemoryStreamProtocol> (mipmap->uncompressedData.get (), mipmap->uncompressedSize),
	    this->m_header->textureWidth, this->m_header->textureHeight
	);
	// setup texture video player
	this->m_player->setMuted ();
	this->m_player->setVolume (0.0f);
	this->m_player->setUntimed ();
	// texture is ready, nothing else to do
	return;
    }

    // allocate texture ids list
    this->m_textureID = new GLuint[this->m_header->imageCount];
    // ask opengl for the correct amount of textures and framebuffers
    glGenTextures (this->m_header->imageCount, this->m_textureID);

    // half texture resolution: start one mip down when the file has more than one
    const bool half = this->getContext ().getApp ().getContext ().settings.render.halfTextureResolution;

    for (const auto& [index, mipmaps] : this->m_header->images) {
	this->setupOpenGLParameters (index);

	const size_t skip = half && this->m_header->depth <= 1 && mipmaps.size () > 1 ? 1 : 0;
	if (skip != 0) {
	    this->m_reductionScale = 2.0f;
	    glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, static_cast<GLint> (mipmaps.size () - 1 - skip));
	}
	int level = 0;

	for (size_t mip = skip; mip < mipmaps.size (); mip++) {
	    const auto& mipmap = mipmaps[mip];
	    stbi_uc* handle = nullptr;
	    const void* dataptr = mipmap->uncompressedData.get ();
	    int width = mipmap->width;
	    int height = mipmap->height;
	    const uint32_t bufferSize = mipmap->uncompressedSize;

	    if (this->m_header->freeImageFormat != FIF_UNKNOWN) {
		int fileChannels;

		dataptr = handle = stbi_load_from_memory (
		    reinterpret_cast<unsigned char*> (mipmap->uncompressedData.get ()), mipmap->uncompressedSize,
		    &width, &height, &fileChannels, 4
		);
		if (handle == nullptr) {
		    sLog.exception ("Cannot decode the image inside a texture: ", stbi_failure_reason ());
		}
	    }

	    if (this->m_header->depth > 1) {
		this->uploadVolume (level, *mipmap, static_cast<const uint8_t*> (dataptr), width, height);
	    } else {
		const UploadFormat format = this->m_header->freeImageFormat != FIF_UNKNOWN
		    ? UploadFormat { GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, false, 4 }
		    : uploadFormat (this->m_header->format);
		// rows of the narrow formats are not padded to four bytes
		glPixelStorei (GL_UNPACK_ALIGNMENT, 1);
		if (format.compressed) {
		    glCompressedTexImage2D (
			GL_TEXTURE_2D, level, format.internal, width, height, 0, bufferSize, dataptr
		    );
		} else {
		    // (an image decoded just above is as large as its own header said)
		    if (handle == nullptr
			&& bufferSize < static_cast<uint32_t> (width) * height * format.bytesPerPixel) {
			sLog.exception ("Texture data is shorter than its size says");
		    }
		    glTexImage2D (
			GL_TEXTURE_2D, level, format.internal, width, height, 0, format.layout, format.type, dataptr
		    );
		}
		glPixelStorei (GL_UNPACK_ALIGNMENT, 4);
	    }

	    // stbi_image buffer won't be used anymore, so free memory
	    if (handle != nullptr) {
		stbi_image_free (handle);
	    }

	    level++;
	}
    }
}

CTexture::UploadFormat CTexture::uploadFormat (const TextureFormat format) {
    // internal format, layout and component type of the bytes in the file, compressed?, bytes per pixel
    switch (format) {
	case TextureFormat_ARGB8888:
	    return { GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, false, 4 };
	case TextureFormat_RGB888:
	    return { GL_RGB8, GL_RGB, GL_UNSIGNED_BYTE, false, 3 };
	case TextureFormat_RGB565:
	    return { GL_RGB565, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, false, 2 };
	case TextureFormat_RG88:
	    return { GL_RG8, GL_RG, GL_UNSIGNED_BYTE, false, 2 };
	case TextureFormat_R8:
	    return { GL_R8, GL_RED, GL_UNSIGNED_BYTE, false, 1 };
	case TextureFormat_RG1616f:
	    return { GL_RG16F, GL_RG, GL_HALF_FLOAT, false, 4 };
	case TextureFormat_R16f:
	    return { GL_R16F, GL_RED, GL_HALF_FLOAT, false, 2 };
	case TextureFormat_RGBa1010102:
	    return { GL_RGB10_A2, GL_RGBA, GL_UNSIGNED_INT_2_10_10_10_REV, false, 4 };
	case TextureFormat_RGBA16161616f:
	    return { GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT, false, 8 };
	case TextureFormat_RGB161616f:
	    return { GL_RGB16F, GL_RGB, GL_HALF_FLOAT, false, 6 };
	case TextureFormat_DXT1:
	    return { GL_COMPRESSED_RGBA_S3TC_DXT1_EXT, 0, 0, true, 0 };
	case TextureFormat_DXT3:
	    return { GL_COMPRESSED_RGBA_S3TC_DXT3_EXT, 0, 0, true, 0 };
	case TextureFormat_DXT5:
	    return { GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 0, 0, true, 0 };
	case TextureFormat_BC7:
	    return { GL_COMPRESSED_RGBA_BPTC_UNORM, 0, 0, true, 0 };
	default:
	    sLog.exception ("Cannot load texture, unknown format ", static_cast<uint32_t> (format));
    }
}

void CTexture::uploadVolume (
    const int level, const Mipmap& mipmap, const uint8_t* pixels, const int imageWidth, const int imageHeight
) const {
    // A volume is stored as its slices side by side (a 32 x 32 x 32 lookup table is a 1024 x 32
    // picture): gather them into slice order. Raw data may also already be slice after slice.
    const int width = mipmap.width;
    const int height = mipmap.height;
    const int depth = mipmap.depth;
    std::vector<uint8_t> volume (static_cast<size_t> (width) * height * depth * 4);

    if (imageWidth == width * depth && imageHeight == height) {
	for (int z = 0; z < depth; z++) {
	    for (int y = 0; y < height; y++) {
		memcpy (
		    &volume[(static_cast<size_t> (z) * height + y) * width * 4],
		    pixels + (static_cast<size_t> (y) * imageWidth + static_cast<size_t> (z) * width) * 4,
		    static_cast<size_t> (width) * 4
		);
	    }
	}
    } else if (
	static_cast<size_t> (imageWidth) * imageHeight * 4 >= volume.size ()
	|| static_cast<size_t> (mipmap.uncompressedSize) >= volume.size ()
    ) {
	memcpy (volume.data (), pixels, volume.size ());
    } else {
	sLog.exception ("Volume texture data does not match its size");
    }

    glTexImage3D (GL_TEXTURE_3D, level, GL_RGBA8, width, height, depth, 0, GL_RGBA, GL_UNSIGNED_BYTE, volume.data ());
}

CTexture::~CTexture () {
    // first release the player to prevent using null references
    this->m_player.reset ();

    if (this->m_header->isVideoMp4 || this->m_header->flags & TextureFlags_Video) {
	glDeleteTextures (1, this->m_textureID);
    } else {
	glDeleteTextures (this->m_header->imageCount, this->m_textureID);
    }

    delete[] this->m_textureID;
}

void CTexture::setupResolution () {
    if (this->isAnimated ()) {
	this->m_resolution = { this->m_header->textureWidth, this->m_header->textureHeight, this->m_header->gifWidth,
			       this->m_header->gifHeight };
    } else {
	if (this->m_header->freeImageFormat != FIF_UNKNOWN) {
	    // wpengine-texture format always has one mipmap
	    // get first image size
	    const auto element = this->m_header->images.find (0)->second.begin ();

	    // set the texture resolution
	    this->m_resolution
		= { (*element)->width, (*element)->height, this->m_header->width, this->m_header->height };
	} else {
	    // set the texture resolution
	    this->m_resolution = { this->m_header->textureWidth, this->m_header->textureHeight, this->m_header->width,
				   this->m_header->height };
	}
    }
}

GLint CTexture::setupInternalFormat () const {
    if (this->m_header->freeImageFormat != FIF_UNKNOWN) {
	return GL_RGBA8;
    }
    return static_cast<GLint> (uploadFormat (this->m_header->format).internal);
}

void CTexture::setupOpenGLParameters (const uint32_t textureID) const {
    const GLenum target = this->getTarget ();
    // TODO: LABEL ELEMENTS TOO
    // bind the texture to assign information to it
    glBindTexture (target, this->m_textureID[textureID]);

    // set mipmap levels
    glTexParameteri (target, GL_TEXTURE_BASE_LEVEL, 0);
    glTexParameteri (target, GL_TEXTURE_MAX_LEVEL, this->m_header->images[textureID].size () - 1);

    // setup texture wrapping and filtering
    if (this->m_header->flags & TextureFlags_ClampUVs) {
	glTexParameteri (target, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri (target, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glTexParameteri (target, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
    } else {
	glTexParameteri (target, GL_TEXTURE_WRAP_S, GL_REPEAT);
	glTexParameteri (target, GL_TEXTURE_WRAP_T, GL_REPEAT);
    }

    if (this->m_header->flags & TextureFlags_NoInterpolation) {
	glTexParameteri (target, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexParameteri (target, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
    } else {
	glTexParameteri (target, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri (target, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    }

    glTexParameterf (target, GL_TEXTURE_MAX_ANISOTROPY, 8.0f);
}

GLenum CTexture::getTarget () const { return this->m_header->depth > 1 ? GL_TEXTURE_3D : GL_TEXTURE_2D; }

float CTexture::getReductionScale () const { return this->m_reductionScale; }

GLuint CTexture::getTextureID (const uint32_t imageIndex) const {
    // ensure we do not go out of bounds
    if (imageIndex >= this->m_header->imageCount) {
	return this->m_textureID[0];
    }

    return this->m_textureID[imageIndex];
}

uint32_t CTexture::getTextureWidth (const uint32_t imageIndex) const {
    if (imageIndex >= this->m_header->imageCount) {
	return this->getHeader ().textureWidth;
    }

    return (*this->m_header->images[imageIndex].begin ())->width;
}

uint32_t CTexture::getTextureHeight (const uint32_t imageIndex) const {
    if (imageIndex >= this->m_header->imageCount) {
	return this->getHeader ().textureHeight;
    }

    return (*this->m_header->images[imageIndex].begin ())->height;
}

uint32_t CTexture::getRealWidth () const {
    return this->isAnimated () ? this->getHeader ().gifWidth : this->getHeader ().width;
}

uint32_t CTexture::getRealHeight () const {
    return this->isAnimated () ? this->getHeader ().gifHeight : this->getHeader ().height;
}

TextureFormat CTexture::getFormat () const { return this->getHeader ().format; }

uint32_t CTexture::getFlags () const { return this->getHeader ().flags; }

const Texture& CTexture::getHeader () const { return *this->m_header; }

const glm::vec4* CTexture::getResolution () const { return &this->m_resolution; }

const std::vector<FrameSharedPtr>& CTexture::getFrames () const { return this->getHeader ().frames; }

bool CTexture::isAnimated () const { return this->getHeader ().isAnimated (); }

uint32_t CTexture::getSpritesheetCols () const { return this->getHeader ().spritesheetCols; }

uint32_t CTexture::getSpritesheetRows () const { return this->getHeader ().spritesheetRows; }

uint32_t CTexture::getSpritesheetFrames () const { return this->getHeader ().spritesheetFrames; }

float CTexture::getSpritesheetDuration () const { return this->getHeader ().spritesheetDuration; }

void CTexture::incrementUsageCount () const {
    if (this->m_player) {
	this->m_player->incrementUsageCount ();
    }
}

void CTexture::decrementUsageCount () const {
    if (this->m_player) {
	this->m_player->decrementUsageCount ();
    }
}

void CTexture::update () const {
    if (this->m_player) {
	this->m_player->render ();
    }
}

// CTextures are always ready to be rendered at all times
bool CTexture::isReady () const { return true; }

uint32_t CTexture::getMipmapCount () const {
    const auto first = this->m_header->images.find (0);
    return first == this->m_header->images.end () ? 1 : std::max<uint32_t> (1, first->second.size ());
}
