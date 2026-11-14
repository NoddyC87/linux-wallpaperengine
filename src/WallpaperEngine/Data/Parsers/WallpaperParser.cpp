#include "WallpaperParser.h"

#include "ObjectParser.h"
#include "WallpaperEngine/Data/Model/Project.h"
#include "WallpaperEngine/Data/Model/Wallpaper.h"
#include "WallpaperEngine/FileSystem/Container.h"
#include "WallpaperEngine/Logging/Log.h"

using namespace WallpaperEngine::Data::Parsers;

WallpaperUniquePtr WallpaperParser::parse (const JSON& file, Project& project) {
    switch (project.type) {
	case Project::Type_Scene:
	    return parseScene (file, project);
	case Project::Type_Video:
	    return parseVideo (file, project);
	case Project::Type_Web:
	    return parseWeb (file, project);
	default:
	    sLog.exception ("Unexpected project type value found... This is likely a bug");
    }
}

SceneUniquePtr WallpaperParser::parseScene (const JSON& file, Project& project) {
    const auto scene = JSON::parse (project.assetLocator->readString (file));
    const auto camera = scene.require ("camera", "Scenes must have a camera section");
    const auto general = scene.require ("general", "Scenes must have a general section");
    const auto objects = scene.require ("objects", "Scenes must have an objects section");
    const auto& properties = project.properties;

    // A scene is orthographic (2D) only when "orthogonalprojection" is an object: either
    // {"auto": true} (the scene takes the size of its first image layer) or a width and a height
    // that are both non-zero. Anything else, including null, is a perspective (3D) scene.
    const auto projection = general.optional ("orthogonalprojection");
    const bool hasProjection = projection.has_value () && projection->is_object ();
    const bool isAuto = hasProjection && projection->optional ("auto", false);
    const int width = hasProjection && !isAuto ? static_cast<int> (projection->optional ("width", 0.0f)) : 0;
    const int height = hasProjection && !isAuto ? static_cast<int> (projection->optional ("height", 0.0f)) : 0;

    if (!isAuto && (width == 0 || height == 0)) {
	sLog.exception ("Perspective (3D) scenes are not supported yet");
    }

    // defaults are Wallpaper Engine's own, used when a key is missing

    return std::make_unique <Scene> (
        WallpaperData {
            .filename = "",
            .project = project
        }, SceneData {
            .colors = {
                .ambient  = general.user ("ambientcolor", properties, glm::vec3 (0.0f)),
                .skylight = general.user ("skylightcolor", properties, glm::vec3 (0.0f)),
                .clear = general.user ("clearcolor", properties, glm::vec3 (0.0f)),
                .clearEnabled = general.user ("clearenabled", properties, true),
            },
            .camera = {
                .fade = general.user ("camerafade", properties, true),
                .preview = general.optional ("camerapreview", false),
                .bloom = {
                    .enabled = general.user ("bloom", properties, true),
                    .strength = general.user ("bloomstrength", properties, 2.0f),
                    .threshold = general.user ("bloomthreshold", properties, 0.65f),
                    .tint = general.user ("bloomtint", properties, glm::vec3 (1.0f)),
                },
                .parallax = {
                    .enabled = general.user ("cameraparallax", properties, false),
                    .amount = general.user ("cameraparallaxamount", properties, 0.5f),
                    .delay = general.user ("cameraparallaxdelay", properties, 0.1f),
                    .mouseInfluence = general.user ("cameraparallaxmouseinfluence", properties, 0.5f),
                },
                .shake = {
                    .enabled = general.user ("camerashake", properties, false),
                    .amplitude = general.user ("camerashakeamplitude", properties, 0.5f),
                    .roughness = general.user ("camerashakeroughness", properties, 1.0f),
                    .speed = general.user ("camerashakespeed", properties, 3.0f),
                },
                .zoom = general.user ("zoom", properties, 1.0f),
                .configuration = {
                    .center = camera.optional <glm::vec3> ("center", glm::vec3 (0.0f, 0.0f, 0.0f)),
                    .eye = camera.optional <glm::vec3> ("eye", glm::vec3 (2.0f, 2.0f, 2.0f)),
                    .up = camera.optional <glm::vec3> ("up", glm::vec3 (0.0f, 1.0f, 0.0f)),
                },
                .projection = {
                    .width  = width,
                    .height = height,
                    .isAuto = isAuto,
                    .nearz = general.user ("nearz", properties, 0.1f),
                    .farz = general.user ("farz", properties, 10000.0f),
                    .fov = general.user ("fov", properties, 50.0f)
                }
            },
            .environment = {
                .gravityDirection = general.user ("gravitydirection", properties, glm::vec3 (0.0f, -1.0f, 0.0f)),
                .gravityStrength = general.user ("gravitystrength", properties, 1.0f),
                .windEnabled = general.user ("windenabled", properties, false),
                .windDirection = general.user ("winddirection", properties, glm::vec3 (0.7071f, 0.7071f, 0.0f)),
                .windStrength = general.user ("windstrength", properties, 1.0f),
            },
            .customSortOrder = general.optional ("customsortorder", false),
            .hdr = general.optional ("hdr", false),
            .refreshDelay = general.optional ("refreshdelay", 0.0f),
            .spritesheetRefreshSync = general.optional ("spritesheetrefreshsync", false),
            .precache = general.optional <std::vector<std::string>> ("precache", {}),
            .objects = parseObjects (objects, project),
        }
    );
}

VideoUniquePtr WallpaperParser::parseVideo (const JSON& file, Project& project) {
    return std::make_unique<Video> (WallpaperData { .filename = file, .project = project });
}

WebUniquePtr WallpaperParser::parseWeb (const JSON& file, Project& project) {
    return std::make_unique<Web> (WallpaperData {
	.filename = file,
	.project = project,
    });
}

ObjectList WallpaperParser::parseObjects (const JSON& objects, const Project& project) {
    ObjectList result = {};

    for (const auto& cur : objects) {
	result.emplace_back (ObjectParser::parse (cur, project));
    }

    return result;
}