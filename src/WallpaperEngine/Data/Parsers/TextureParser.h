#pragma once

#include <set>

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
    /**
     * @param aspect When above 0, the picture is cut down to that width/height ratio about its middle
     *               (Wallpaper Engine's "keepaspect" for user textures)
     */
    static TextureUniquePtr fromImage (const char* data, size_t size, const std::string& metadata, float aspect = 0.0f);
    /**
     * A video file (MP4, WebM, ...) as a video texture, as the packaged MP4 textures are: played by
     * mpv from memory. The size comes from the MP4 track header when there is one (else 1920x1080)
     */
    static TextureUniquePtr fromVideo (std::string contents);
    /** The slots of a pass's `usertextures` whose picture keeps its aspect ratio ("keepaspect": true) */
    [[nodiscard]] static std::set<int> parseKeepAspect (const JSON& it);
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