#pragma once

#include <filesystem>

#include <map>
#include <memory>
#include <string>

#include "Types.h"
#include "WallpaperEngine/Assets/AssetLocator.h"
#include "WallpaperEngine/Data/Parsers/MdlParser.h"

namespace WallpaperEngine::Data::Model {
using namespace WallpaperEngine::Assets;
/**
 * Represents a wallpaper engine project
 */
struct Project {
    enum Type { Type_Scene = 0, Type_Web = 1, Type_Video = 2, Type_Unknown = 3 };

    /** Wallpapers title */
    std::string title;
    /** Wallpaper's type */
    Type type;
    /** Workshop ID of the background or a negative id if not present */
    std::string workshopId;
    /** Indicates if the background uses audio processing or not */
    bool supportsAudioProcessing;
    /** All the available properties that the project defines for the user to change */
    Properties properties;
    /** The wallpaper this project defines */
    WallpaperUniquePtr wallpaper;
    /** Abstraction over asset loading to provide access to them */
    AssetLocatorUniquePtr assetLocator;
    /**
     * For wallpapers that are a plain image or GIF: the file on disk, and the texture name the
     * scene built around it uses for it
     */
    std::filesystem::path sourceImage = {};
    std::string sourceImageTexture = {};
    /** Models the scene's scripts built, by the name layers refer to them with */
    std::map<std::string, Parsers::MdlFile> scriptModels = {};
    /** The scene's projection height (0 for automatic or perspective scenes): shape layers' size */
    int sceneHeight = 0;
    /**
     * The scene has an orthographic (pixel) projection, automatic or sized. Particle settings a
     * file leaves out then take Wallpaper Engine's pixel-sized defaults instead of unit-sized ones.
     */
    bool pixelScale = true;
};
};
