#pragma once

#include "WallpaperEngine/Data/Assets/Texture.h"

#include <functional>
#include <iostream>

#include "WallpaperEngine/Data/JSON.h"
#include "WallpaperEngine/Data/Model/Types.h"
#include "WallpaperEngine/Data/Utils/BinaryReader.h"

namespace WallpaperEngine::Data::Parsers {
using JSON = WallpaperEngine::Data::JSON::JSON;
using namespace WallpaperEngine::Data::Utils;
using namespace WallpaperEngine::Data::Assets;
using namespace WallpaperEngine::Data::Model;

class TextureParser {
public:
    static TextureUniquePtr parse (const BinaryReader& file);
    static TextureUniquePtr parse (
	const BinaryReader& file, const std::string& filename,
	std::function<std::string (const std::string&)> metadataLoader
    );
    /**
     * Builds a texture from an ordinary image file (PNG, JPEG, BMP, TGA, GIF...) instead of a
     * compiled .tex: Wallpaper Engine compiles such files when it loads them. An animated GIF
     * becomes one image per frame with the GIF's own timings.
     *
     * @param metadata contents of the optional "<name>.tex-json" beside it (may be empty)
     * @throws std::runtime_error when the data is not an image this build can read
     */
    static TextureUniquePtr fromImage (const char* data, size_t size, const std::string& metadata);
    static MipmapSharedPtr parseMipmap (const BinaryReader& file, const Texture& header);
    static FrameSharedPtr parseFrame (const BinaryReader& file);
    static FrameSharedPtr parseFrameV1 (const BinaryReader& file);
    static TextureMap parseTextureMap (const JSON& it);

private:
    static void parseTextureHeader (Texture& header, const BinaryReader& file);
    static void parseContainer (Texture& header, const BinaryReader& file);
    static void parseAnimations (Texture& header, const BinaryReader& file);
    static void parseSpritesheetMetadata (
	Texture& header, const std::string& filename, std::function<std::string (const std::string&)> metadataLoader
    );
    static TextureFormat parseTextureFormat (uint32_t value);
    static uint32_t parseTextureFlags (uint32_t value);
    static FIF parseFIF (uint32_t value);
};
}