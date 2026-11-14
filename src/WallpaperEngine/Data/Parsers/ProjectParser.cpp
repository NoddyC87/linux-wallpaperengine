#include <algorithm>

#include "ProjectParser.h"
#include "WallpaperEngine/Logging/Log.h"

#include "WallpaperParser.h"

#include "PropertyParser.h"
#include "WallpaperEngine/Data/Model/Wallpaper.h"
#include "WallpaperEngine/FileSystem/Container.h"

using namespace WallpaperEngine::Data::Parsers;

static int backgroundId = 0;

ProjectUniquePtr ProjectParser::parse (const JSON& data, AssetLocatorUniquePtr container) {
    const auto general = data.optional ("general");
    const auto workshopId = data.optional ("workshopid");
    auto actualWorkshopId = std::to_string (--backgroundId);
    const auto file = data.require<std::string> ("file", "Project's main file missing");

    if (workshopId.has_value ()) {
	if (workshopId->is_number ()) {
	    actualWorkshopId = std::to_string (workshopId->get<int64_t> ());
	} else if (workshopId->is_string ()) {
	    actualWorkshopId = workshopId->get<std::string> ();
	} else {
	    sLog.error ("Invalid workshop id: ", workshopId->dump ());
	}
    }

    // the kind of wallpaper comes from the main file, not from "type" (which some shipped
    // projects do not even have)
    Project::Type type = Project::Type_Unknown;
    switch (classify (file)) {
	case FileKind::Scene:
	case FileKind::Gif:
	case FileKind::Image:
	    type = Project::Type_Scene;
	    break;
	case FileKind::Web:
	    type = Project::Type_Web;
	    break;
	case FileKind::Video:
	    type = Project::Type_Video;
	    break;
	case FileKind::Application:
	    sLog.exception ("Application wallpapers are Windows programs and cannot run here (", file, ")");
	default:
	    sLog.exception ("Unsupported wallpaper file ", file);
    }

    auto result = std::make_unique<Project> (Project {
	.title = data.optional<std::string> ("title", file),
	.type = type,
	.workshopId = actualWorkshopId,
	.supportsAudioProcessing = general.has_value () && general.value ().optional ("supportsaudioprocessing", false),
	.properties = parseProperties (general),
	.assetLocator = std::move (container),
    });

    result->wallpaper = WallpaperParser::parse (data.require ("file", "Project's main file missing"), *result);

    return result;
}

ProjectParser::FileKind ProjectParser::classify (const std::string& file) {
    std::string lower = file;
    std::ranges::transform (lower, lower.begin (), [] (const unsigned char c) { return std::tolower (c); });

    for (const char* prefix : { "http://", "https://", "www." }) {
	if (lower.starts_with (prefix)) {
	    return FileKind::Web;
	}
    }

    const auto dot = lower.rfind ('.');
    const std::string extension = dot == std::string::npos ? "" : lower.substr (dot);
    const auto in = [&extension] (std::initializer_list<const char*> list) {
	return std::ranges::any_of (list, [&extension] (const char* candidate) { return extension == candidate; });
    };

    if (in ({ ".json", ".pkg" })) {
	return FileKind::Scene;
    }
    if (extension == ".gif") {
	return FileKind::Gif;
    }
    if (in ({ ".html", ".htm" })) {
	return FileKind::Web;
    }
    if (extension == ".exe") {
	return FileKind::Application;
    }
    if (in ({ ".mp4", ".wmv", ".avi", ".m4v", ".mov", ".webm", ".mkv" })) {
	return FileKind::Video;
    }
    if (in ({ ".png", ".bmp", ".jpeg", ".jpg", ".jfif" })) {
	return FileKind::Image;
    }
    return FileKind::Unknown;
}

Properties ProjectParser::parseProperties (const std::optional<JSON>& data) {
    if (!data.has_value ()) {
	return {};
    }

    const auto properties = data.value ().optional ("properties");

    if (!properties.has_value ()) {
	return {};
    }

    Properties result = {};

    for (const auto& cur : properties.value ().items ()) {
	const auto& property = PropertyParser::parse (cur.value (), cur.key ());

	// ignore properties that failed, these are generally groups
	if (property == nullptr) {
	    continue;
	}

	result.emplace (cur.key (), property);
    }

    return result;
}
