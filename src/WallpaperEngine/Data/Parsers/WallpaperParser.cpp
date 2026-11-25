#include "WallpaperParser.h"

#include <algorithm>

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

    const bool perspective = !isAuto && (width == 0 || height == 0);
    project.sceneHeight = perspective ? 0 : height;
    project.pixelScale = !perspective;

    // camera paths: files listing moves, each a list of timed places
    std::vector<CameraPath> paths;
    if (const auto files = camera.optional ("paths"); files.has_value () && files->is_array ()) {
	for (const auto& file : *files) {
	    if (!file.is_string ()) {
		continue;
	    }
	    try {
		const auto json = JSON::parse (project.assetLocator->readString (file.get<std::string> ()));
		const auto list = json.optional ("paths");
		if (!list.has_value () || !list->is_array ()) {
		    continue;
		}
		// as Wallpaper Engine reads them: the list stops at the first entry that is not a
		// path with places, `disabled` paths and places are left out, a place without a time
		// gets its share of the duration, and a missing eye or centre is the origin
		for (const auto& entry : *list) {
		    if (!entry.is_object ()) {
			break;
		    }
		    const auto keys = entry.optional ("transforms");
		    if (!keys.has_value () || !keys->is_array () || keys->empty ()) {
			break;
		    }
		    if (entry.optional ("disabled", false)) {
			continue;
		    }
		    CameraPath path { .duration = entry.optional ("duration", 0.0f) };
		    const size_t count = keys->size ();
		    for (size_t index = 0; index < count; index++) {
			const auto& key = (*keys)[index];
			if (!key.is_object () || key.optional ("disabled", false)) {
			    continue;
			}
			const float share = count > 1
			    ? static_cast<float> (index) / static_cast<float> (count - 1) * path.duration
			    : 0.0f;
			glm::vec3 up = key.optional<glm::vec3> ("up", glm::vec3 (0.0f));
			if (glm::length (up) < 1e-6f) {
			    // the engine keeps a zero up; a view cannot be built from one
			    up = glm::vec3 (0.0f, 1.0f, 0.0f);
			}
			path.keys.push_back (
			    {
				.time = key.optional ("timestamp", share),
				.eye = key.optional<glm::vec3> ("eye", glm::vec3 (0.0f)),
				.center = key.optional<glm::vec3> ("center", glm::vec3 (0.0f)),
				.up = up,
				.zoom = key.optional ("zoom", 1.0f),
			    }
			);
		    }
		    if (!path.keys.empty ()) {
			std::ranges::stable_sort (path.keys, {}, &CameraKey::time);
			path.duration = std::max (path.duration, path.keys.back ().time);
			paths.push_back (std::move (path));
		    }
		}
	    } catch (const std::exception& error) {
		sLog.error ("Cannot read the camera path ", file.get<std::string> (), ": ", error.what ());
	    }
	}
    }
    // how many lights materials are built for; numbers past what a field holds wrap, as in
    // Wallpaper Engine (16 point lights are none)
    SceneData::LightConfig lightConfig;
    if (const auto config = general.find ("lightconfig"); config != general.end () && config->is_object ()) {
	const auto count = [&config] (const char* key, const int mask) {
	    const auto it = config->find (key);
	    return it != config->end () && it->is_number () ? static_cast<int> (it->get<double> ()) & mask : 0;
	};
	lightConfig.point = count ("point", 0xf);
	lightConfig.spot = count ("spot", 0xf);
	lightConfig.tube = count ("tube", 0xf);
	lightConfig.directional = count ("directional", 0xf);
	lightConfig.spotShadow = count ("spotshadow", 3);
	lightConfig.spotCookie = count ("spotcookie", 3);
	lightConfig.spotShadowCookie = count ("spotshadowcookie", 3);
	lightConfig.directionalShadow = count ("directionalshadow", 3);
	lightConfig.pointShadow = count ("pointshadow", 3);
    }
    const auto fog = [&general, &properties] (const std::string& kind, const float end) {
	return SceneData::Fog {
	    .enabled = general.user ("fog" + kind, properties, false),
	    .color = general.user ("fog" + kind + "color", properties, glm::vec3 (0.0f)),
	    .start = general.user ("fog" + kind + "start", properties, 1.0f),
	    .end = general.user ("fog" + kind + "end", properties, end),
	    .startDensity = general.user ("fog" + kind + "startdensity", properties, 0.0f),
	    .endDensity = general.user ("fog" + kind + "enddensity", properties, 1.0f),
	};
    };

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
                    .hdrStrength = general.user ("bloomhdrstrength", properties, 2.0f),
                    .hdrThreshold = general.user ("bloomhdrthreshold", properties, 1.0f),
                    .hdrFeather = general.user ("bloomhdrfeather", properties, 0.1f),
                    .hdrScatter = general.user ("bloomhdrscatter", properties, 1.619f),
                    .hdrIterations = general.optional ("bloomhdriterations", 8),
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
                .paths = std::move (paths),
                .projection = {
                    .width  = width,
                    .height = height,
                    .isAuto = isAuto,
                    .perspective = perspective,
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
            .fogDistance = fog ("distance", 5.0f),
            .fogHeight = fog ("height", -3.0f),
            .lightConfig = lightConfig,
            .transparentSorting = general.optional ("transparentsorting", false),
            .perspectiveOverrideFov = general.optional ("perspectiveoverridefov", 95.0f),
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