#include <cmath>
#include <cstring>
#include <limits>

#include <lz4.h>
#include <nlohmann/json.hpp>

#include "TextureParser.h"

#include "WallpaperEngine/Data/Assets/Texture.h"
#include "WallpaperEngine/Logging/Log.h"
#include <algorithm>
#include <cstring>
#include <stb_image.h>

using namespace WallpaperEngine::Data::Assets;
using namespace WallpaperEngine::Data::Parsers;

TextureUniquePtr TextureParser::parse (const BinaryReader& file) {
    auto result = std::make_unique<Texture> ();

    parseTextureHeader (*result, file);
    parseContainer (*result, file);

    for (uint32_t image = 0; image < result->imageCount; image++) {
	const uint32_t mipmapCount = file.nextUInt32 ();
	MipmapList mipmaps;

	for (uint32_t mipmap = 0; mipmap < mipmapCount; mipmap++) {
	    mipmaps.emplace_back (parseMipmap (file, *result));
	}

	result->images.emplace (image, mipmaps);
    }

    if (!result->isAnimated ()) {
	return result;
    }

    parseAnimations (*result, file);

    return result;
}

MipmapSharedPtr TextureParser::parseMipmap (const BinaryReader& file, const Texture& header) {
    auto result = std::make_shared<Mipmap> ();

    // TEXB0004 has some extra data in the header that has to be handled
    if (header.containerVersion == ContainerVersion_TEXB0004) {
	// some integers that we can ignore as they only seem to affect
	// the editor
	std::ignore = file.nextUInt32 ();
	std::ignore = file.nextUInt32 ();
	// this format includes some json in the header that we might need
	// to parse at some point...
	result->json = file.nextNullTerminatedString ();
	// last ignorable integer
	std::ignore = file.nextUInt32 ();
    }

    result->width = file.nextUInt32 ();
    result->height = file.nextUInt32 ();
    if ((header.flags & TextureFlags_Depth) != 0) {
	result->depth = file.nextUInt32 ();
    }

    // Wallpaper Engine's own limits; beyond them the file is damaged or not a texture
    if (result->width > 0x2000 || result->height > 0x2000 || result->depth > 0x80) {
	sLog.exception ("Invalid texture resolution: w=", result->width, " h=", result->height, " d=", result->depth);
    }

    if (header.containerVersion == ContainerVersion_TEXB0004 || header.containerVersion == ContainerVersion_TEXB0003
	|| header.containerVersion == ContainerVersion_TEXB0002) {
	result->compression = file.nextUInt32 ();
	result->uncompressedSize = file.nextInt ();
    }

    result->compressedSize = file.nextInt ();

    if (result->compressedSize < 0 || result->uncompressedSize < 0) {
	sLog.exception ("Invalid texture data size");
    }

    if (result->compression == 0) {
	// this might be better named as mipmap_bytes_size instead of compressedSize
	// as in uncompressed files this variable actually holds the file length
	result->uncompressedSize = result->compressedSize;
    }

    result->uncompressedData = std::unique_ptr<char[]> (new char[result->uncompressedSize]);

    if (result->compression == 1) {
	result->compressedData = std::unique_ptr<char[]> (new char[result->compressedSize]);
	// read the compressed data into the buffer
	file.next (result->compressedData.get (), result->compressedSize);
	// finally decompress it
	int bytes = LZ4_decompress_safe (
	    result->compressedData.get (), result->uncompressedData.get (), result->compressedSize,
	    result->uncompressedSize
	);

	if (bytes < 0) {
	    sLog.exception ("Cannot decompress texture data, LZ4_decompress_safe returned an error");
	}
    } else {
	file.next (result->uncompressedData.get (), result->uncompressedSize);
    }

    return result;
}

FrameSharedPtr TextureParser::parseFrameV1 (const BinaryReader& file) {
    auto result = std::make_shared<Frame> ();

    result->frameNumber = file.nextUInt32 ();
    result->frametime = file.nextFloat ();
    result->x = static_cast<float> (file.nextUInt32 ());
    result->y = static_cast<float> (file.nextUInt32 ());
    result->width1 = static_cast<float> (file.nextUInt32 ());
    std::ignore = file.nextUInt32 (); // unknown
    std::ignore = file.nextUInt32 (); // unknown
    result->height1 = static_cast<float> (file.nextUInt32 ());

    return result;
}

FrameSharedPtr TextureParser::parseFrame (const BinaryReader& file) {
    auto result = std::make_shared<Frame> ();

    result->frameNumber = file.nextUInt32 ();
    result->frametime = file.nextFloat ();
    result->x = file.nextFloat ();
    result->y = file.nextFloat ();
    result->width1 = file.nextFloat ();
    result->width2 = file.nextFloat ();
    result->height2 = file.nextFloat ();
    result->height1 = file.nextFloat ();

    return result;
}

TextureMap TextureParser::parseTextureMap (const JSON& it) {
    if (!it.is_array ()) {
	return {};
    }

    TextureMap result = {};
    int textureIndex = -1;

    for (const auto& cur : it) {
	textureIndex++;

	if (cur.is_null ()) {
	    continue;
	}

	if (cur.is_object ()) {
	    const auto nameIt = cur.find ("name");
	    if (nameIt != cur.end () && nameIt->is_string ()) {
		result.emplace (textureIndex, nameIt->get<std::string> ());
	    }
	} else if (cur.is_string ()) {
	    std::string texName = cur;
	    if (!texName.empty ()) {
		result.emplace (textureIndex, texName);
	    }
	}
    }

    return result;
}

TextureFormat TextureParser::parseTextureFormat (uint32_t value) {
    switch (value) {
	case TextureFormat_UNKNOWN:
	case TextureFormat_ARGB8888:
	case TextureFormat_RGB888:
	case TextureFormat_RGB565:
	case TextureFormat_DXT5:
	case TextureFormat_DXT3:
	case TextureFormat_DXT1:
	case TextureFormat_RG88:
	case TextureFormat_R8:
	case TextureFormat_RG1616f:
	case TextureFormat_R16f:
	case TextureFormat_BC7:
	case TextureFormat_RGBa1010102:
	case TextureFormat_RGBA16161616f:
	case TextureFormat_RGB161616f:
	    return static_cast<TextureFormat> (value);

	default:
	    sLog.exception ("unknown texture format: ", value);
    }
}

void TextureParser::parseTextureHeader (Texture& header, const BinaryReader& file) {
    char magic[9] = { 0 };

    file.next (magic, 9);

    // TEXV0004 is the old container: the same two blocks, but without their names, without the
    // last header field and with exactly one image
    header.legacy = strncmp (magic, "TEXV0004", 9) == 0;
    if (!header.legacy && strncmp (magic, "TEXV0005", 9) != 0) {
	sLog.exception ("unexpected texture container type: ", std::string_view (magic, 9));
    }

    if (!header.legacy) {
	file.next (magic, 9);

	if (strncmp (magic, "TEXI", 4) != 0) {
	    sLog.exception ("unexpected texture sub-container type: ", std::string_view (magic, 9));
	}
    }

    header.format = parseTextureFormat (file.nextUInt32 ());
    header.flags = parseTextureFlags (file.nextUInt32 ());
    header.textureWidth = file.nextUInt32 ();
    header.textureHeight = file.nextUInt32 ();
    header.width = file.nextUInt32 ();
    header.height = file.nextUInt32 ();
    if ((header.flags & TextureFlags_Depth) != 0) {
	header.depth = std::max<uint32_t> (1, file.nextUInt32 ());
	// for a volume the "picture size" is that of the strip its slices were cut from; the
	// texture itself is as wide and tall as one slice
	header.width = header.textureWidth;
	header.height = header.textureHeight;
    }

    if (!header.legacy) {
	// one more field whose meaning is not known
	std::ignore = file.nextUInt32 ();
    }
}

void TextureParser::parseContainer (Texture& header, const BinaryReader& file) {
    if (header.legacy) {
	// no name, no image count, no compression fields: the layout of the first version
	header.containerVersion = ContainerVersion_TEXB0001;
	header.imageCount = 1;
	return;
    }

    char magic[9] = { 0 };

    file.next (magic, 9);

    header.imageCount = file.nextUInt32 ();

    if (strncmp (magic, "TEXB0004", 9) == 0) {
	header.containerVersion = ContainerVersion_TEXB0004;
	header.freeImageFormat = parseFIF (file.nextUInt32 ());
	header.isVideoMp4 = file.nextUInt32 () == 1;

	if (header.freeImageFormat == FIF_UNKNOWN && header.isVideoMp4) {
	    header.freeImageFormat = FIF_MP4;
	}

	// default to TEXB0003 format here
	if (header.freeImageFormat != FIF_MP4) {
	    header.containerVersion = ContainerVersion_TEXB0003;
	}
    } else if (strncmp (magic, "TEXB0003", 9) == 0) {
	header.containerVersion = ContainerVersion_TEXB0003;
	header.freeImageFormat = parseFIF (file.nextUInt32 ());
    } else if (strncmp (magic, "TEXB0002", 9) == 0) {
	header.containerVersion = ContainerVersion_TEXB0002;
    } else if (strncmp (magic, "TEXB0001", 9) == 0) {
	header.containerVersion = ContainerVersion_TEXB0001;
    } else {
	sLog.exception ("unknown texture format type: ", std::string_view (magic, 9));
    }
}

void TextureParser::parseAnimations (Texture& header, const BinaryReader& file) {
    char magic[9] = { 0 };

    // image is animated, keep parsing the rest of the image info
    file.next (magic, 9);

    if (strncmp (magic, "TEXS0001", 9) == 0) {
	header.animatedVersion = AnimatedVersion_TEXS0001;
    } else if (strncmp (magic, "TEXS0002", 9) == 0) {
	header.animatedVersion = AnimatedVersion_TEXS0002;
    } else if (strncmp (magic, "TEXS0003", 9) == 0) {
	header.animatedVersion = AnimatedVersion_TEXS0003;
    } else {
	sLog.exception ("found animation information of unknown type: ", std::string_view (magic, 9));
    }

    uint32_t frameCount = file.nextUInt32 ();

    if (header.animatedVersion == AnimatedVersion_TEXS0003) {
	header.gifWidth = file.nextUInt32 ();
	header.gifHeight = file.nextUInt32 ();
    }

    while (frameCount-- > 0) {
	if (header.animatedVersion == AnimatedVersion_TEXS0001) {
	    header.frames.push_back (parseFrameV1 (file));
	} else {
	    header.frames.push_back (parseFrame (file));
	}
    }

    // ensure gif width and height is right for TEXS0001, TEXS0002
    if (header.animatedVersion == AnimatedVersion_TEXS0001 || header.animatedVersion == AnimatedVersion_TEXS0002) {
	header.gifWidth = (*header.frames.begin ())->width1;
	header.gifHeight = (*header.frames.begin ())->height1;
    }

    // Calculate spritesheet grid dimensions from animation frames
    // Spritesheets are grid-based textures where each frame is at a specific position
    if (!header.frames.empty () && header.width > 0 && header.height > 0) {
	auto& firstFrame = *header.frames.front ();
	float frameWidth = firstFrame.width1;
	float frameHeight = firstFrame.height1;

	if (frameWidth > 0.0f && frameHeight > 0.0f) {
	    const uint32_t cols = static_cast<uint32_t> (std::round (static_cast<double> (header.width) / frameWidth));
	    const uint32_t rows
		= static_cast<uint32_t> (std::round (static_cast<double> (header.height) / frameHeight));
	    const uint32_t frameCount = static_cast<uint32_t> (header.frames.size ());

	    // Only populate spritesheet metadata if the inferred grid can actually hold all frames
	    // This prevents GIFs (where frameWidth == textureWidth) from being treated as 1×1 spritesheets
	    if (cols > 0 && rows > 0 && cols * rows >= frameCount) {
		header.spritesheetCols = cols;
		header.spritesheetRows = rows;
		header.spritesheetFrames = frameCount;

		float totalDuration = 0.0f;
		for (const auto& frame : header.frames) {
		    totalDuration += frame->frametime;
		}
		header.spritesheetDuration = totalDuration;
	    }
	}
    }
}

uint32_t TextureParser::parseTextureFlags (uint32_t value) {
    // bits this build does not know are kept: they must not make a texture unusable
    return value;
}

FIF TextureParser::parseFIF (uint32_t value) {
    switch (value) {
	case FIF_UNKNOWN:
	case FIF_BMP:
	case FIF_ICO:
	case FIF_JPEG:
	case FIF_JNG:
	case FIF_KOALA:
	case FIF_LBM:
	case FIF_MNG:
	case FIF_PBM:
	case FIF_PBMRAW:
	case FIF_PCD:
	case FIF_PCX:
	case FIF_PGM:
	case FIF_PGMRAW:
	case FIF_PNG:
	case FIF_PPM:
	case FIF_PPMRAW:
	case FIF_RAS:
	case FIF_TARGA:
	case FIF_TIFF:
	case FIF_WBMP:
	case FIF_PSD:
	case FIF_CUT:
	case FIF_XBM:
	case FIF_XPM:
	case FIF_DDS:
	case FIF_GIF:
	case FIF_HDR:
	case FIF_FAXG3:
	case FIF_SGI:
	case FIF_EXR:
	case FIF_J2K:
	case FIF_JP2:
	case FIF_PFM:
	case FIF_PICT:
	case FIF_RAW:
	case FIF_WEBP:
	case FIF_JXR:
	    return static_cast<FIF> (value);

	default:
	    sLog.exception ("unknown free image format: ", value);
    }
}

TextureUniquePtr TextureParser::parse (
    const BinaryReader& file, const std::string& filename,
    std::function<std::string (const std::string&)> metadataLoader
) {
    // Parse the binary .tex file first
    auto result = parse (file);

    // Try to load optional .tex-json metadata for spritesheet data
    if (metadataLoader) {
	parseSpritesheetMetadata (*result, filename, metadataLoader);
    }

    return result;
}

void TextureParser::parseSpritesheetMetadata (
    Texture& header, const std::string& filename, std::function<std::string (const std::string&)> metadataLoader
) {
    try {
	std::string texJsonContent = metadataLoader (filename + ".tex-json");
	nlohmann::json texJson = nlohmann::json::parse (texJsonContent);

	// Check for spritesheet sequences
	if (texJson.contains ("spritesheetsequences") && texJson["spritesheetsequences"].is_array ()) {
	    auto& sequences = texJson["spritesheetsequences"];
	    if (!sequences.empty ()) {
		auto& firstSeq = sequences[0];
		int frames = firstSeq.value ("frames", 0);
		float frameWidth = firstSeq.value ("width", 0.0f);
		float frameHeight = firstSeq.value ("height", 0.0f);
		float duration = firstSeq.value ("duration", 1.0f);

		if (frames > 0 && frameWidth > 0.0f && frameHeight > 0.0f && header.width > 0 && header.height > 0) {
		    // Calculate grid dimensions from texture size and frame size
		    header.spritesheetCols = static_cast<uint32_t> (std::round (header.width / frameWidth));
		    header.spritesheetRows = static_cast<uint32_t> (std::round (header.height / frameHeight));
		    header.spritesheetFrames = static_cast<uint32_t> (frames);
		    header.spritesheetDuration = duration;
		}
	    }
	}
    } catch (const std::exception&) {
	// .tex-json file is optional, only used for spritesheet data
    }
}

std::set<int> TextureParser::parseKeepAspect (const JSON& it) {
    std::set<int> out;
    if (!it.is_array ()) {
	return out;
    }
    int index = -1;
    for (const auto& entry : it) {
	index++;
	if (entry.is_object () && entry.contains ("keepaspect") && entry["keepaspect"].is_boolean ()
	    && entry["keepaspect"].get<bool> ()) {
	    out.insert (index);
	}
    }
    return out;
}

TextureUniquePtr
TextureParser::fromImage (const char* data, const size_t size, const std::string& metadata, const float aspect) {
    const auto* bytes = reinterpret_cast<const stbi_uc*> (data);
    const int length = static_cast<int> (size);
    int width = 0, height = 0, channels = 0;

    if (stbi_info_from_memory (bytes, length, &width, &height, &channels) == 0 || width <= 0 || height <= 0) {
	throw std::runtime_error ("not a readable image");
    }

    auto result = std::make_unique<Texture> ();
    result->containerVersion = ContainerVersion_TEXB0003;
    result->format = TextureFormat_ARGB8888;
    result->width = result->textureWidth = static_cast<uint32_t> (width);
    result->height = result->textureHeight = static_cast<uint32_t> (height);

    if (!metadata.empty ()) {
	try {
	    const nlohmann::json meta = nlohmann::json::parse (metadata);
	    if (meta.value ("nointerpolation", false)) {
		result->flags |= TextureFlags_NoInterpolation;
	    }
	    if (meta.value ("clampuvs", false)) {
		result->flags |= TextureFlags_ClampUVs;
	    }
	} catch (const std::exception&) {
	    // the metadata is optional
	}
    }

    // keepaspect: the middle part of the picture with the wanted width/height ratio (inferred: the
    // study leans to a crop rather than bars)
    int cropX = 0, cropY = 0, cropW = width, cropH = height;
    if (aspect > 0.0f) {
	const float own = static_cast<float> (width) / static_cast<float> (height);
	if (own > aspect) {
	    cropW = std::max (1, static_cast<int> (static_cast<float> (height) * aspect + 0.5f));
	    cropX = (width - cropW) / 2;
	} else if (own < aspect) {
	    cropH = std::max (1, static_cast<int> (static_cast<float> (width) / aspect + 0.5f));
	    cropY = (height - cropH) / 2;
	}
	result->width = result->textureWidth = static_cast<uint32_t> (cropW);
	result->height = result->textureHeight = static_cast<uint32_t> (cropH);
    }
    const auto rawImage = [cropX, cropY, cropW, cropH] (const stbi_uc* pixels, const int w, const int h) {
	auto mipmap = std::make_shared<Mipmap> ();
	mipmap->width = static_cast<uint32_t> (cropW);
	mipmap->height = static_cast<uint32_t> (cropH);
	mipmap->uncompressedSize = cropW * cropH * 4;
	mipmap->uncompressedData = std::make_unique<char[]> (mipmap->uncompressedSize);
	for (int row = 0; row < cropH; row++) {
	    memcpy (
		mipmap->uncompressedData.get () + static_cast<size_t> (row) * cropW * 4,
		pixels + (static_cast<size_t> (row + cropY) * w + cropX) * 4, static_cast<size_t> (cropW) * 4
	    );
	}
	return mipmap;
    };

    const bool gif = size >= 6 && (memcmp (data, "GIF87a", 6) == 0 || memcmp (data, "GIF89a", 6) == 0);
    if (gif) {
	int* delays = nullptr;
	int frames = 0;
	stbi_uc* pixels = stbi_load_gif_from_memory (bytes, length, &delays, &width, &height, &frames, &channels, 4);
	if (pixels == nullptr || frames <= 0) {
	    throw std::runtime_error (std::string ("cannot decode GIF: ") + stbi_failure_reason ());
	}
	// every frame is kept uncompressed: stop before a long GIF takes more than 1 GiB
	const size_t frameBytes = static_cast<size_t> (width) * height * 4;
	const int kept = static_cast<int> (std::min<size_t> (frames, std::max<size_t> (1, (1024u << 20) / frameBytes)));
	if (kept < frames) {
	    sLog.error ("GIF has ", frames, " frames; only the first ", kept, " are kept");
	}
	for (int i = 0; i < kept; i++) {
	    result->images[i].push_back (rawImage (pixels + frameBytes * i, width, height));
	    if (kept > 1) {
		auto frame = std::make_shared<Frame> ();
		frame->frameNumber = static_cast<uint32_t> (i);
		// GIF delays are in milliseconds; browsers and Wallpaper Engine treat 0 as 100 ms
		frame->frametime = (delays != nullptr && delays[i] > 0 ? delays[i] : 100) / 1000.0f;
		frame->width1 = static_cast<float> (cropW);
		frame->height1 = static_cast<float> (cropH);
		result->frames.push_back (frame);
	    }
	}
	result->imageCount = static_cast<uint32_t> (kept);
	if (kept > 1) {
	    result->flags |= TextureFlags_IsGif;
	    result->animatedVersion = AnimatedVersion_TEXS0003;
	    result->gifWidth = static_cast<uint32_t> (cropW);
	    result->gifHeight = static_cast<uint32_t> (cropH);
	}
	stbi_image_free (pixels);
	free (delays);
	return result;
    }

    stbi_uc* pixels = stbi_load_from_memory (bytes, length, &width, &height, &channels, 4);
    if (pixels == nullptr) {
	throw std::runtime_error (std::string ("cannot decode image: ") + stbi_failure_reason ());
    }
    result->images[0].push_back (rawImage (pixels, width, height));
    result->imageCount = 1;
    stbi_image_free (pixels);
    return result;
}

namespace {
/** The first video track's width and height from an MP4/MOV "tkhd" box (16.16 fixed point), or 0x0 */
std::pair<uint32_t, uint32_t> mp4Size (const std::string& data) {
    const auto read32 = [&data] (size_t at) -> uint32_t {
	return (static_cast<uint32_t> (static_cast<uint8_t> (data[at])) << 24)
	    | (static_cast<uint32_t> (static_cast<uint8_t> (data[at + 1])) << 16)
	    | (static_cast<uint32_t> (static_cast<uint8_t> (data[at + 2])) << 8)
	    | static_cast<uint32_t> (static_cast<uint8_t> (data[at + 3]));
    };
    for (size_t at = data.find ("tkhd"); at != std::string::npos && at >= 4; at = data.find ("tkhd", at + 4)) {
	const size_t box = at - 4;
	const uint32_t size = read32 (box);
	if (size < 92 || box + size > data.size ()) {
	    continue;
	}
	const uint32_t width = read32 (box + size - 8) >> 16;
	const uint32_t height = read32 (box + size - 4) >> 16;
	if (width > 0 && height > 0 && width <= 16384 && height <= 16384) {
	    return { width, height };
	}
    }
    return { 0, 0 };
}
} // namespace

TextureUniquePtr TextureParser::fromVideo (std::string contents) {
    if (contents.empty () || contents.size () > static_cast<size_t> (std::numeric_limits<int>::max ())) {
	throw std::runtime_error ("not a usable video file");
    }
    auto [width, height] = mp4Size (contents);
    if (width == 0 || height == 0) {
	// WebM and other containers: the frame is scaled into the texture, so only sharpness and
	// keepaspect depend on this (inferred)
	width = 1920;
	height = 1080;
    }
    auto result = std::make_unique<Texture> ();
    result->containerVersion = ContainerVersion_TEXB0004;
    result->format = TextureFormat_ARGB8888;
    result->freeImageFormat = FIF_MP4;
    result->isVideoMp4 = true;
    result->width = result->textureWidth = width;
    result->height = result->textureHeight = height;
    result->imageCount = 1;
    auto mipmap = std::make_shared<Mipmap> ();
    mipmap->width = width;
    mipmap->height = height;
    mipmap->uncompressedSize = static_cast<int> (contents.size ());
    mipmap->uncompressedData = std::make_unique<char[]> (contents.size ());
    std::memcpy (mipmap->uncompressedData.get (), contents.data (), contents.size ());
    result->images[0].push_back (mipmap);
    return result;
}
