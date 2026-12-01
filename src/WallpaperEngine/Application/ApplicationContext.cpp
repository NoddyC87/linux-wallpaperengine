#include "ApplicationContext.h"
#include "Determinism.h"

#include "Steam/FileSystem/FileSystem.h"
#include "WallpaperEngine/Data/JSON.h"
#include "WallpaperEngine/Logging/Log.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string_view>

#include <argparse/argparse.hpp>

#define WORKSHOP_APP_ID 431960
#define APP_DIRECTORY "wallpaper_engine"

using namespace WallpaperEngine::Application;
using WallpaperEngine::Data::JSON::JSON;

std::vector<std::string> ApplicationContext::parseMediaBlocklist (const std::string& value) {
    std::vector<std::string> names;
    const auto start = value.find_first_not_of (" \t");
    if (start != std::string::npos && value[start] == '[') {
	const auto list = nlohmann::json::parse (value);
	for (const auto& entry : list) {
	    if (entry.is_string ()) {
		names.push_back (entry.get<std::string> ());
	    } else if (entry.is_object () && entry.contains ("appid") && entry["appid"].is_string ()) {
		names.push_back (entry["appid"].get<std::string> ());
	    }
	}
	return names;
    }
    std::stringstream stream (value);
    std::string name;
    while (std::getline (stream, name, ',')) {
	name.erase (0, name.find_first_not_of (" \t"));
	name.erase (name.find_last_not_of (" \t") + 1);
	if (!name.empty ()) {
	    names.push_back (name);
	}
    }
    return names;
}

std::filesystem::path ApplicationContext::resolvePlaylistItemPath (const std::string& raw) const {
    if (raw.empty ()) {
	return {};
    }

    std::string cleaned = raw;

    constexpr std::string_view windowsPrefix = "\\\\?\\";

    if (cleaned.rfind (windowsPrefix, 0) == 0) {
	cleaned = cleaned.substr (windowsPrefix.length ());
    }

    std::replace (cleaned.begin (), cleaned.end (), '\\', '/');

    if (cleaned.size () > 1 && cleaned[1] == ':') {
	cleaned = cleaned.substr (2);
    }

    if (!cleaned.empty () && cleaned.front () != '/') {
	cleaned.insert (cleaned.begin (), '/');
    }

    std::filesystem::path path = std::filesystem::path (cleaned).lexically_normal ();

    if (std::filesystem::is_regular_file (path)) {
	path = path.parent_path ();
    }

    return path;
}

std::filesystem::path ApplicationContext::configFilePath () const {
    try {
	return Steam::FileSystem::appDirectory (APP_DIRECTORY, "") / "config.json";
    } catch (std::runtime_error&) {
	sLog.exception ("Cannot locate wallpaper engine installation to read config.json");
	return {};
    }
}

std::optional<JSON> ApplicationContext::parseConfigJson (const std::filesystem::path& path) const {
    if (path.empty ()) {
	return std::nullopt;
    }

    std::ifstream configFile (path);

    if (!configFile.is_open ()) {
	sLog.exception ("Cannot open wallpaper engine config file at ", path);
	return std::nullopt;
    }

    try {
	return JSON::parse (configFile);
    } catch (const std::exception& e) {
	sLog.error ("Failed parsing wallpaper engine config.json: ", e.what ());
	return std::nullopt;
    }
}

std::string ApplicationContext::playlistItemFile (const std::string& raw) const {
    if (raw.rfind ("http://", 0) == 0 || raw.rfind ("https://", 0) == 0) {
	return raw;
    }
    const auto path = this->resolvePlaylistItemPath (raw);
    if (path.empty () || !std::filesystem::exists (path)) {
	sLog.error ("Skipping playlist item not found: ", raw);
	return "";
    }
    return path.string ();
}

std::optional<ApplicationContext::PlaylistDefinition>
ApplicationContext::buildPlaylistDefinition (const JSON& playlistJson, const std::string& fallbackName) const {
    auto definition = Playlist::parse (nlohmann::json::parse (playlistJson.dump ()), [this] (const std::string& raw) {
	return this->playlistItemFile (raw);
    });
    if (!definition) {
	sLog.error ("Skipping playlist ", fallbackName, ": fewer than two usable items");
	return std::nullopt;
    }
    if (definition->name.empty ()) {
	if (fallbackName.empty ()) {
	    sLog.error ("Skipping playlist with no name");
	    return std::nullopt;
	}
	definition->name = fallbackName;
    }
    return definition;
}

ApplicationContext::PlaylistDefinition ApplicationContext::readPlaylistFile (const std::string& path) const {
    std::ifstream stream (path);
    if (!stream.is_open ()) {
	sLog.exception ("Cannot open playlist file ", path);
    }
    nlohmann::json json;
    try {
	json = nlohmann::json::parse (stream);
    } catch (const std::exception& e) {
	sLog.exception ("Cannot read playlist file ", path, ": ", e.what ());
    }
    auto definition = Playlist::parse (json, [] (const std::string& file) -> std::string {
	if (file.rfind ("http://", 0) == 0 || file.rfind ("https://", 0) == 0) {
	    return file;
	}
	try {
	    return translateBackground (file).string ();
	} catch (const std::exception&) {
	    sLog.error ("Skipping playlist item not found: ", file);
	    return "";
	}
    });
    if (!definition) {
	sLog.exception ("Playlist file ", path, " has fewer than two usable items");
    }
    if (definition->name.empty ()) {
	definition->name = std::filesystem::path (path).stem ().string ();
    }
    return *definition;
}

void ApplicationContext::registerPlaylist (PlaylistDefinition&& definition) {
    this->m_configPlaylists.insert_or_assign (definition.name, std::move (definition));
}

void ApplicationContext::loadPlaylistsFromConfig () {
    if (this->m_loadedConfigPlaylists) {
	return;
    }

    this->m_loadedConfigPlaylists = true;

    const auto configPath = this->configFilePath ();
    const auto root = this->parseConfigJson (configPath);
    if (!root.has_value ()) {
	return;
    }

    const auto steamUser = root->optional ("steamuser");

    if (!steamUser.has_value ()) {
	sLog.exception ("Cannot find steamuser section in config.json");
    }

    auto addPlaylist = [this] (const JSON& playlistJson, const std::string& fallbackName) {
	auto definition = this->buildPlaylistDefinition (playlistJson, fallbackName);
	if (!definition) {
	    return;
	}
	this->registerPlaylist (std::move (*definition));
    };

    if (const auto general = steamUser->optional ("general")) {
	if (const auto playlists = general->optional ("playlists")) {
	    for (const auto& playlist : *playlists) {
		try {
		    addPlaylist (playlist, playlist.optional<std::string> ("name", ""));
		} catch (const std::exception& e) {
		    sLog.error ("Failed parsing playlist: ", e.what ());
		}
	    }
	}
    }

    if (const auto wallpaperConfig = steamUser->optional ("wallpaperconfig")) {
	if (const auto selected = wallpaperConfig->optional ("selectedwallpapers")) {
	    for (const auto& entry : selected->items ()) {
		const auto playlist = entry.value ().optional ("playlist");

		if (!playlist.has_value ()) {
		    continue;
		}

		try {
		    addPlaylist (*playlist, entry.key ());
		} catch (const std::exception& e) {
		    sLog.error ("Failed parsing playlist for ", entry.key (), ": ", e.what ());
		}
	    }
	}
    }
}

const ApplicationContext::PlaylistDefinition& ApplicationContext::getPlaylistFromConfig (const std::string& name) {
    if (!this->m_loadedConfigPlaylists) {
	this->loadPlaylistsFromConfig ();
    }

    const auto cur = this->m_configPlaylists.find (name);

    if (cur == this->m_configPlaylists.end ()) {
	std::string available;

	for (auto it = this->m_configPlaylists.begin (); it != this->m_configPlaylists.end (); ++it) {
	    available += it->first;
	    if (std::next (it) != this->m_configPlaylists.end ()) {
		available += ", ";
	    }
	}

	const std::string availableText = available.empty () ? "" : std::string (". Available: ") + available;

	sLog.exception ("Playlist not found in config.json: ", name, availableText);
	throw std::runtime_error ("Playlist not found: " + name);
    }

    return cur->second;
}

ApplicationContext::ApplicationContext (int argc, char* argv[]) : m_argc (argc), m_argv (argv) { }

void ApplicationContext::loadSettingsFromArgv () {
    std::string lastScreen;

    argparse::ArgumentParser program ("linux-wallpaperengine", "0.0", argparse::default_arguments::help);

    auto& backgroundGroup = program.add_group ("Background options");
    auto& backgroundMode = backgroundGroup.add_mutually_exclusive_group (false);

    backgroundGroup.add_argument ("background id")
	.help ("The background to use as default for screens with no background specified")
	.default_value ("")
	.action ([this] (const std::string& value) -> void {
	    if (!value.empty ()) {
		this->settings.general.defaultBackground = translateBackground (value);
	    }
	});

    backgroundMode.add_argument ("--window-title")
	.help ("Title of the window in window mode (default \"wallpaperengine\")")
	.action ([this] (const std::string& value) -> void { this->settings.render.window.title = value; });
    backgroundMode.add_argument ("-w", "--window")
	.help ("Window geometry to use for the given screen")
	.action ([this] (const std::string& value) -> void {
	    if (this->settings.render.mode == DESKTOP_BACKGROUND) {
		sLog.exception ("Cannot run in both background and window mode");
	    }
	    if (this->settings.render.mode == EXPLICIT_WINDOW) {
		sLog.exception ("Only one window at a time can be specified in explicit window mode");
	    }

	    this->settings.render.mode = EXPLICIT_WINDOW;

	    if (value.empty ()) {
		sLog.exception ("Window geometry cannot be empty");
	    }

	    const char* str = value.c_str ();
	    const char* delim1 = strchr (str, 'x');
	    const char* delim2 = delim1 ? strchr (delim1 + 1, 'x') : nullptr;
	    const char* delim3 = delim2 ? strchr (delim2 + 1, 'x') : nullptr;

	    if (delim1 == nullptr || delim2 == nullptr || delim3 == nullptr) {
		sLog.exception ("Window geometry must be in the format: XxYxWxH");
	    }

	    this->settings.render.window.geometry.x = strtol (str, nullptr, 10);
	    this->settings.render.window.geometry.y = strtol (delim1 + 1, nullptr, 10);
	    this->settings.render.window.geometry.z = strtol (delim2 + 1, nullptr, 10);
	    this->settings.render.window.geometry.w = strtol (delim3 + 1, nullptr, 10);
	})
	.append ();
    backgroundMode.add_argument ("-r", "--screen-root")
	.help ("The screen the following settings will have an effect on")
	.action ([this, &lastScreen] (const std::string& value) -> void {
	    if (this->settings.general.screenBackgrounds.find (value)
		!= this->settings.general.screenBackgrounds.end ()) {
		sLog.exception ("Cannot specify the same screen more than once: ", value);
	    }
	    for (const auto& group : this->settings.general.spanGroups) {
		if (std::find (group.screens.begin (), group.screens.end (), value) != group.screens.end ()) {
		    sLog.exception ("--screen-root: screen '", value, "' already belongs to a span group");
		}
	    }
	    if (this->settings.render.mode == EXPLICIT_WINDOW) {
		sLog.exception ("Cannot run in both background and window mode");
	    }

	    this->settings.render.mode = DESKTOP_BACKGROUND;
	    lastScreen = value;
	    this->settings.general.screenBackgrounds[lastScreen] = "";
	    this->settings.general.screenScalings[lastScreen] = this->settings.render.window.scalingMode;
	    this->settings.general.screenClamps[lastScreen] = this->settings.render.window.clamp;
	})
	.append ();
    backgroundGroup.add_argument ("--screen-span")
	.help ("Comma-separated list of screens to span a single wallpaper across")
	.action ([this, &lastScreen] (const std::string& value) -> void {
	    if (this->settings.render.mode == EXPLICIT_WINDOW) {
		sLog.exception ("Cannot run in both background and window mode");
	    }

	    this->settings.render.mode = DESKTOP_BACKGROUND;

	    SpanGroup group;
	    std::string screen;
	    std::istringstream ss (value);

	    while (std::getline (ss, screen, ',')) {
		if (screen.empty ()) {
		    continue;
		}
		if (this->settings.general.screenBackgrounds.find (screen)
		    != this->settings.general.screenBackgrounds.end ()) {
		    sLog.exception ("--screen-span: screen '", screen, "' is already configured individually");
		}
		// reject duplicates within this group
		if (std::find (group.screens.begin (), group.screens.end (), screen) != group.screens.end ()) {
		    sLog.exception ("--screen-span: duplicate screen name '", screen, "'");
		}
		// reject screens already claimed by another span group
		for (const auto& existing : this->settings.general.spanGroups) {
		    if (std::find (existing.screens.begin (), existing.screens.end (), screen)
			!= existing.screens.end ()) {
			sLog.exception ("--screen-span: screen '", screen, "' already belongs to another span group");
		    }
		}
		group.screens.push_back (screen);
	    }

	    if (group.screens.size () < 2) {
		sLog.exception ("--screen-span requires at least two comma-separated screen names");
	    }

	    group.scaling = this->settings.render.window.scalingMode;
	    group.clamp = this->settings.render.window.clamp;
	    this->settings.general.spanGroups.push_back (std::move (group));
	    // set lastScreen to a synthetic name so --bg/--scaling/--clamp can target this group
	    lastScreen = "span:" + value;
	    // register the synthetic name in screenBackgrounds so the rest of the pipeline sees it
	    this->settings.general.screenBackgrounds[lastScreen] = "";
	})
	.append ();
    backgroundGroup.add_argument ("-b", "--bg")
	.help ("After --screen-root or --screen-span, specifies the background to use")
	.action ([this, &lastScreen] (const std::string& value) -> void {
	    this->settings.general.screenBackgrounds[lastScreen] = translateBackground (value);
	    // set the default background to the last one used
	    this->settings.general.defaultBackground = translateBackground (value);
	    // if this targets a span group, update the group's background too
	    if (lastScreen.rfind ("span:", 0) == 0 && !this->settings.general.spanGroups.empty ()) {
		this->settings.general.spanGroups.back ().background = translateBackground (value);
	    }
	})
	.append ();
    const auto usePlaylist = [this, &lastScreen] (const PlaylistDefinition& playlist) {
	// the first item until the playlist chooses at startup
	const std::filesystem::path first = playlist.items.front ().file;
	if (lastScreen.empty ()) {
	    this->settings.general.defaultPlaylist = playlist;
	} else {
	    this->settings.general.screenPlaylists[lastScreen] = playlist;
	    this->settings.general.screenBackgrounds[lastScreen] = first;
	}
	if (this->settings.general.defaultBackground.empty ()) {
	    this->settings.general.defaultBackground = first;
	}
    };
    backgroundGroup.add_argument ("--playlist")
	.help (
	    "Uses a playlist from wallpaper engine's config.json. If used after --screen-root it is applied to that "
	    "screen, otherwise it is used in window mode."
	)
	.action ([this, usePlaylist] (const std::string& value) -> void {
	    usePlaylist (this->getPlaylistFromConfig (value));
	})
	.append ();
    backgroundGroup.add_argument ("--screen-playlist")
	.help (
	    "Plays the playlist in a JSON file (Wallpaper Engine's playlist object: name, settings, items). After "
	    "--screen-root it is applied to that screen, otherwise it is used in window mode."
	)
	.action ([this, usePlaylist] (const std::string& value) -> void {
	    usePlaylist (this->readPlaylistFile (value));
	})
	.append ();
    backgroundGroup.add_argument ("--playlist-state")
	.help ("Where playlists keep their place between runs (default: ~/.local/state/linux-wallpaperengine)")
	.action ([this] (const std::string& value) -> void { this->settings.general.playlistState = value; });
    backgroundGroup.add_argument ("--browse-transition")
	.help (
	    "Transition for wallpaper changes outside playlists (opened over the control socket), as Wallpaper "
	    "Engine's browsetransition: {\"transition\": \"0\"-\"26\"|\"none\"|\"random\"|\"-2\", "
	    "\"transitiontime\": 1500, \"transitionpool\": [...]}"
	)
	.action ([this] (const std::string& value) -> void {
	    try {
		this->settings.general.browseTransition = Playlist::parseTransition (nlohmann::json::parse (value));
	    } catch (const std::exception& e) {
		sLog.exception ("--browse-transition: ", e.what ());
	    }
	});
    backgroundGroup.add_argument ("--scaling")
	.help (
	    "Scaling mode to use when rendering the background, this applies to the previous --window, --screen-root, "
	    "or --screen-span output, or the default background if no other background is specified"
	)
	.choices ("stretch", "fit", "fill", "cover", "free", "zoom", "default")
	.action ([this, &lastScreen] (const std::string& value) -> void {
	    WallpaperEngine::Render::WallpaperState::TextureUVsScaling mode;

	    if (value == "stretch") {
		mode = WallpaperEngine::Render::WallpaperState::TextureUVsScaling::StretchUVs;
	    } else if (value == "fit") {
		mode = WallpaperEngine::Render::WallpaperState::TextureUVsScaling::ZoomFitUVs;
	    } else if (value == "fill" || value == "cover") {
		mode = WallpaperEngine::Render::WallpaperState::TextureUVsScaling::ZoomFillUVs;
	    } else if (value == "free") {
		mode = WallpaperEngine::Render::WallpaperState::TextureUVsScaling::FreeUVs;
	    } else if (value == "zoom") {
		mode = WallpaperEngine::Render::WallpaperState::TextureUVsScaling::LensUVs;
	    } else if (value == "default") {
		mode = WallpaperEngine::Render::WallpaperState::TextureUVsScaling::DefaultUVs;
	    } else {
		sLog.exception ("Invalid scaling mode: ", value);
	    }

	    if (this->settings.render.mode == DESKTOP_BACKGROUND) {
		this->settings.general.screenScalings[lastScreen] = mode;
		// also update span group if targeting one
		if (lastScreen.rfind ("span:", 0) == 0 && !this->settings.general.spanGroups.empty ()) {
		    this->settings.general.spanGroups.back ().scaling = mode;
		}
	    } else {
		this->settings.render.window.scalingMode = mode;
	    }
	})
	.append ();
    backgroundGroup.add_argument ("--layout")
	.help ("independent (default) or duplicate: every screen shows the --clone-source screen's wallpaper")
	.choices ("independent", "duplicate")
	.action ([this] (const std::string& value) -> void {
	    this->settings.general.layout = value == "duplicate" ? 2 : 0;
	});
    backgroundGroup.add_argument ("--clone-source")
	.help ("Duplicate layout: the screen whose wallpaper every screen shows (default: the first)")
	.store_into (this->settings.general.cloneSource);
    backgroundGroup.add_argument ("--screen-mirror")
	.help ("Show this screen's wallpaper mirrored (repeatable)")
	.action ([this] (const std::string& value) -> void { this->settings.general.mirroredScreens.insert (value); })
	.append ();
    backgroundGroup.add_argument ("--screen-audio-off")
	.help ("Keep this screen's wallpaper silent (repeatable)")
	.action ([this] (const std::string& value) -> void { this->settings.general.silentScreens.insert (value); })
	.append ();
    backgroundGroup.add_argument ("--screen-split")
	.help (
	    "Split a screen in two, repeatable: <screen>:<h|v>:<position 0-1>. h puts the parts side by side, v one "
	    "above the other; the parts are <screen>/L (left or top) and <screen>/R, and can be split again. Give "
	    "each part a wallpaper with --screen-root <screen>/L --bg ..."
	)
	.action ([this] (const std::string& value) -> void {
	    const size_t second = value.rfind (':');
	    const size_t first = second == std::string::npos ? std::string::npos : value.rfind (':', second - 1);
	    if (first == std::string::npos || first == 0) {
		sLog.exception ("--screen-split ", value, ": expected <screen>:<h|v>:<position>");
	    }
	    const std::string direction = value.substr (first + 1, second - first - 1);
	    const float position = std::stof (value.substr (second + 1));
	    if ((direction != "h" && direction != "v") || position <= 0.0f || position >= 1.0f) {
		sLog.exception ("--screen-split ", value, ": the direction is h or v and the position between 0 and 1");
	    }
	    this->settings.general.splits[value.substr (0, first)]
		= { { "direction", direction == "v" ? 1 : 0 }, { "position", position } };
	})
	.append ();
    backgroundGroup.add_argument ("--clamp")
	.help (
	    "Clamp mode to use when rendering the background, this applies to the previous --window, --screen-root, "
	    "or --screen-span output, or the default background if no other background is specified"
	)
	.choices ("clamp", "border", "repeat")
	.action ([this, &lastScreen] (const std::string& value) -> void {
	    TextureFlags flags;

	    if (value == "clamp") {
		flags = TextureFlags_ClampUVs;
	    } else if (value == "border") {
		flags = TextureFlags_ClampUVsBorder;
	    } else if (value == "repeat") {
		flags = TextureFlags_NoFlags;
	    } else {
		sLog.exception ("Invalid clamp mode: ", value);
	    }

	    if (this->settings.render.mode == DESKTOP_BACKGROUND) {
		this->settings.general.screenClamps[lastScreen] = flags;
		// also update span group if targeting one
		if (lastScreen.rfind ("span:", 0) == 0 && !this->settings.general.spanGroups.empty ()) {
		    this->settings.general.spanGroups.back ().clamp = flags;
		}
	    } else {
		this->settings.render.window.clamp = flags;
	    }
	})
	.append ();

    backgroundGroup.add_argument ("--layer")
	.help (
	    "Wayland-only: which wlr-layer-shell layer to anchor the wallpaper to "
	    "(background, bottom, top, overlay). Default: bottom. "
	    "Use 'background' on niri to pair with the `place-within-backdrop` layer-rule, "
	    "otherwise the wallpaper will be cloned to every workspace in the overview."
	)
	.choices ("background", "bottom", "top", "overlay")
	.default_value (std::string ("bottom"))
	.action ([this] (const std::string& value) -> void {
	    if (value == "background") {
		this->settings.render.wayland.layer = WAYLAND_LAYER_BACKGROUND;
	    } else if (value == "bottom") {
		this->settings.render.wayland.layer = WAYLAND_LAYER_BOTTOM;
	    } else if (value == "top") {
		this->settings.render.wayland.layer = WAYLAND_LAYER_TOP;
	    } else if (value == "overlay") {
		this->settings.render.wayland.layer = WAYLAND_LAYER_OVERLAY;
	    } else {
		sLog.exception ("Invalid wlr-layer-shell layer: ", value);
	    }
	});

    auto& performanceGroup = program.add_group ("Performance options");

    performanceGroup.add_argument ("-f", "--fps")
	.help ("Limits the FPS to the given number, useful to keep battery consumption low (0: no limit)")
	.default_value (30)
	.store_into (this->settings.render.maximumFPS);

    performanceGroup.add_argument ("--web-switches")
	.help ("Extra Chromium switches for web wallpapers, for example \"--disable-gpu --force-dark-mode\"")
	.store_into (this->settings.render.browserSwitches);
    performanceGroup.add_argument ("--web-devtools-port")
	.help ("Serve Chromium's developer tools for web wallpapers on this port of localhost (open it in a browser)")
	.default_value (0)
	.store_into (this->settings.render.browserDevToolsPort);

    performanceGroup.add_argument ("--texture-resolution")
	.help (
	    "Texture quality: full, or half to load textures at half their resolution where they allow it (auto, "
	    "Wallpaper Engine's third choice, is full here)"
	)
	.choices ("full", "half", "auto")
	.action ([this] (const std::string& value) -> void {
	    this->settings.render.halfTextureResolution = value == "half";
	});

    performanceGroup.add_argument ("--scene-resolution")
	.help (
	    "How big scenes are drawn: screen (default) draws them at the size the screens show them, as "
	    "Wallpaper Engine does; scene draws them at their own size; a number draws them at that multiple of "
	    "their own size"
	)
	.action ([this] (const std::string& value) -> void {
	    if (value == "screen") {
		this->settings.render.sceneScale = 0.0f;
	    } else if (value == "scene") {
		this->settings.render.sceneScale = 1.0f;
	    } else {
		try {
		    this->settings.render.sceneScale = std::clamp (std::stof (value), 0.05f, 4.0f);
		} catch (const std::exception&) {
		    sLog.exception ("--scene-resolution takes screen, scene or a number, not ", value);
		}
	    }
	});

    performanceGroup.add_argument ("--hwdec")
	.help ("Selects the libmpv hardware decoder (auto, nvdec-copy, or no). Default: auto")
	.choices ("auto", "nvdec-copy", "no")
	.store_into (this->settings.render.hwdec);

    performanceGroup.add_argument ("--no-fullscreen-pause")
	.help ("Prevents the background pausing when an app is fullscreen")
	.flag ()
	.action ([this] (const std::string& value) -> void {
	    this->settings.render.pauseOnFullscreen = false;
	    this->settings.playback.rules.fullscreen = PlaybackRules::Action::Run;
	});

    performanceGroup.add_argument ("--fullscreen-pause-only-active")
	.help ("Wayland only: pause only when a fullscreen window is active (activated)")
	.flag ()
	.action ([this] (const std::string& value) -> void {
	    this->settings.render.pauseOnFullscreenOnlyWhenActive = true;
	});

    performanceGroup.add_argument ("--fullscreen-pause-ignore-appid")
	.help ("Wayland only: ignore fullscreen windows whose app_id contains this value (repeatable)")
	.action ([this] (const std::string& value) -> void {
	    if (!value.empty ()) {
		this->settings.render.fullscreenPauseIgnoreAppIds.push_back (value);
	    }
	})
	.append ();

    // Wallpaper Engine's playback rules; each takes run, mute, pause, pauseall or stop
    const auto ruleOption = [&performanceGroup] (const char* name, const char* help, PlaybackRules::Action& target) {
	performanceGroup.add_argument (name)
	    .help (help)
	    .choices ("run", "mute", "pause", "pauseall", "stop")
	    .action ([&target] (const std::string& value) -> void { target = PlaybackRules::parseAction (value); });
    };
    auto& rules = this->settings.playback.rules;
    ruleOption (
	"--playback-focus", "Hyprland only: while another window has focus: run (default), mute, pause or pauseall",
	rules.focus
    );
    ruleOption (
	"--playback-maximized",
	"Hyprland only: while a tiled, maximised or fullscreen window covers a screen: run, mute, pause (that "
	"screen; default), pauseall or stop",
	rules.maximized
    );
    ruleOption (
	"--playback-fullscreen", "While a fullscreen window has focus: run, mute, pause (default), pauseall or stop",
	rules.fullscreen
    );
    ruleOption (
	"--playback-audio", "While another application plays sound: run, mute (default) or pauseall", rules.audio
    );
    ruleOption ("--playback-on-battery", "On battery power: run (default), pause or stop", rules.onBattery);
    ruleOption (
	"--playback-sleep", "Hyprland only: while every display is off: run, pause or stop (default)", rules.sleep
    );

    performanceGroup.add_argument ("--app-rule")
	.help (
	    "Rule for one program, repeatable: <program>:<condition>:<action>[:<file>]. Conditions: running, "
	    "focused, maximized, fullscreen, playingaudio. Actions: mute, pause, pauseall, stop, loadwallpaper, "
	    "loadprofile"
	)
	.action ([this] (const std::string& value) -> void {
	    std::vector<std::string> parts;
	    for (size_t start = 0;;) {
		const size_t colon = value.find (':', start);
		// the file may itself hold colons
		if (parts.size () == 3 || colon == std::string::npos) {
		    parts.push_back (value.substr (start));
		    break;
		}
		parts.push_back (value.substr (start, colon - start));
		start = colon + 1;
	    }
	    parts.resize (4);
	    const auto rule = PlaybackRules::parseAppRule (parts[0], parts[1], parts[2], parts[3]);
	    if (!rule) {
		sLog.exception ("--app-rule ", value, ": expected <program>:<condition>:<action>[:<file>]");
	    }
	    this->settings.playback.rules.appRules.push_back (*rule);
	})
	.append ();

    performanceGroup.add_argument ("--window-update-rate")
	.help ("How often window, power and process state is checked without an event, in ms (50-5000, default 1000)")
	.action ([this] (const std::string& value) -> void {
	    this->settings.playback.windowUpdateRate = std::clamp (std::stoi (value), 50, 5000);
	});

    performanceGroup.add_argument ("--process-priority")
	.help ("normal (default) or belownormal: lower CPU and disk priority")
	.choices ("normal", "belownormal")
	.store_into (this->settings.playback.processPriority);

    performanceGroup.add_argument ("--no-lock-pause")
	.help ("Keep playing while a lock screen holds the session")
	.flag ()
	.action ([this] (const std::string& value) -> void { this->settings.playback.pauseOnLock = false; });

    auto& audioGroup = program.add_group ("Sound settings");
    auto& audioSettingsGroup = audioGroup.add_mutually_exclusive_group (false);

    audioSettingsGroup.add_argument ("-v", "--volume")
	.help ("Volume for all the sounds in the background, 0-128")
	.default_value (15)
	.store_into (this->settings.audio.volume);

    audioSettingsGroup.add_argument ("-s", "--silent")
	.help ("Mutes all the sound the wallpaper might produce")
	.flag ()
	.action ([this] (const std::string& value) -> void { this->settings.audio.enabled = false; });

    audioGroup.add_argument ("--noautomute")
	.help ("Disables the automute when an app is playing sound")
	.flag ()
	.action ([this] (const std::string& value) -> void {
	    this->settings.audio.automute = false;
	    this->settings.playback.rules.audio = PlaybackRules::Action::Run;
	});

    audioGroup.add_argument ("--no-audio-processing")
	.help ("Disables audio processing for backgrounds")
	.flag ()
	.action ([this] (const std::string& value) -> void { this->settings.audio.audioprocessing = false; });

    audioGroup.add_argument ("--audio-source")
	.help ("PulseAudio source to react to (default: the default output's monitor; see `pactl list short sources`)")
	.action ([this] (const std::string& value) -> void { this->settings.audio.source = value; });

    audioGroup.add_argument ("--audio-muted")
	.help ("Start with audio-reactive effects still; \"audio on\" on the control socket switches them on")
	.flag ()
	.action ([this] (const std::string& value) -> void { this->settings.audio.startMuted = true; });

    audioGroup.add_argument ("--audio-gain")
	.help ("Gain for the audio being analysed (1 = as is; raise it for a quiet microphone or line-in)")
	.action ([this] (const std::string& value) -> void { this->settings.audio.inputGain = std::stof (value); });

    audioGroup.add_argument ("--audio-threshold")
	.help ("Input level (0-1) below which the audio counts as silence")
	.action ([this] (const std::string& value) -> void {
	    this->settings.audio.inputThreshold = std::stof (value);
	});

    auto& screenshotGroup = program.add_group ("Screenshot options");

    screenshotGroup.add_argument ("--screenshot")
	.help ("Takes a screenshot of the background for it's use with tools like PyWAL")
	.default_value ("")
	.action ([this] (const std::string& value) -> void {
	    this->settings.screenshot.take = true;
	    this->settings.screenshot.path = value;
	});

    screenshotGroup.add_argument ("--screenshot-delay")
	.help ("Minimum frames to wait before taking the screenshot (video wallpapers also wait for their first frame)")
	.default_value<uint32_t> (5)
	.store_into (this->settings.screenshot.delay);

    auto& contentGroup = program.add_group ("Content options");

    contentGroup.add_argument ("--assets-dir")
	.help ("Folder where the assets are stored")
	.default_value ("")
	.action ([this] (const std::string& value) -> void { this->settings.general.assets = value; });

    auto& configurationGroup = program.add_group ("Wallpaper configuration options");

    configurationGroup.add_argument ("--disable-particles")
	.help ("Disables particles for the backgrounds")
	.flag ()
	.action ([this] (const std::string& value) -> void { this->settings.general.disableParticles = true; });

    configurationGroup.add_argument ("--disable-mouse")
	.help ("Disables mouse interaction with the backgrounds")
	.flag ()
	.action ([this] (const std::string& value) -> void { this->settings.mouse.enabled = false; });
    configurationGroup.add_argument ("--disable-parallax")
	.help ("Disables parallax effect for the backgrounds")
	.flag ()
	.action ([this] (const std::string& value) -> void { this->settings.mouse.disableparallax = true; });

    configurationGroup.add_argument ("-l", "--list-properties")
	.help ("List all the available properties and their configuration")
	.flag ()
	.store_into (this->settings.general.onlyListProperties);

    configurationGroup.add_argument ("--flip")
	.help ("Mirror the wallpaper horizontally")
	.flag ()
	.action ([this] (const std::string& value) -> void { this->settings.render.display.flip = true; });
    for (const auto& [flag, member, help] :
	 std::initializer_list<std::tuple<const char*, float WallpaperEngine::Render::DisplayOptions::*, const char*>> {
	     { "--brightness", &WallpaperEngine::Render::DisplayOptions::brightness,
	       "Brightness, 0-100 (50 = unchanged)" },
	     { "--contrast", &WallpaperEngine::Render::DisplayOptions::contrast, "Contrast, 0-100 (50 = unchanged)" },
	     { "--saturation", &WallpaperEngine::Render::DisplayOptions::saturation,
	       "Saturation, 0-100 (50 = unchanged)" },
	     { "--hue", &WallpaperEngine::Render::DisplayOptions::hue, "Hue shift, 0-100 (50 = unchanged)" },
	     { "--align-position", &WallpaperEngine::Render::DisplayOptions::alignPosition,
	       "Which part cover and fit keep, 0-100 (50 = centred)" },
	     { "--align-x", &WallpaperEngine::Render::DisplayOptions::alignX,
	       "Horizontal position for the free and zoom scaling modes, 0-100" },
	     { "--align-y", &WallpaperEngine::Render::DisplayOptions::alignY,
	       "Vertical position for the free and zoom scaling modes, 0-100" },
	     { "--align-zoom", &WallpaperEngine::Render::DisplayOptions::alignZoom,
	       "Magnification of the zoom scaling mode in percent (100 = none)" },
	     { "--playback-rate", &WallpaperEngine::Render::DisplayOptions::rate,
	       "Playback rate in percent (100 = normal)" },
	 }) {
	configurationGroup.add_argument (flag).help (help).action ([this, member] (const std::string& value) -> void {
	    this->settings.render.display.*member = std::stof (value);
	});
    }

    configurationGroup.add_argument ("--lut")
	.help ("Colour lookup table filter: the name of a table in the assets' materials/lut folder")
	.action ([this] (const std::string& value) -> void {
	    this->settings.render.display.lut = value == "none" ? "" : value;
	});
    configurationGroup.add_argument ("--lut-amount")
	.help ("How much of the lookup table filter is mixed in, 0-100")
	.action ([this] (const std::string& value) -> void {
	    this->settings.render.display.lutAmount = std::stof (value);
	});
    configurationGroup.add_argument ("--post-processing")
	.help ("Post-processing (bloom): disabled, enabled or ultra")
	.choices ("disabled", "enabled", "ultra")
	.action ([this] (const std::string& value) -> void {
	    this->settings.render.postProcessing = value != "disabled";
	    this->settings.general.stored["postprocessing"] = value;
	});

    configurationGroup.add_argument ("--msaa")
	.help ("Anti-aliasing of 3D scenes: none, x2, x4 or x8")
	.choices ("none", "x2", "x4", "x8")
	.action ([this] (const std::string& value) -> void {
	    this->settings.render.msaa = value == "x2" ? 2 : value == "x4" ? 4 : value == "x8" ? 8 : 1;
	    this->settings.general.stored["msaa"] = value;
	});

    configurationGroup.add_argument ("--shadows")
	.help ("Shadows of scenes that have them: off, low, medium, high or ultra")
	.choices ("off", "low", "medium", "high", "ultra")
	.action ([this] (const std::string& value) -> void {
	    this->settings.render.shadows = value == "low" ? 1
		: value == "medium"                        ? 2
		: value == "high"                          ? 3
		: value == "ultra"                         ? 4
							   : 0;
	    this->settings.general.stored["shadows"] = value;
	});

    configurationGroup.add_argument ("--volumetrics")
	.help ("The glow of lights in the air, in scenes that have it: off, low, medium, high or ultra")
	.choices ("off", "low", "medium", "high", "ultra")
	.action ([this] (const std::string& value) -> void {
	    this->settings.render.volumetrics = value == "low" ? 1
		: value == "medium"                            ? 2
		: value == "high"                              ? 3
		: value == "ultra"                             ? 4
							       : 0;
	    this->settings.general.stored["volumetrics"] = value;
	});

    configurationGroup.add_argument ("--reflection")
	.help ("Surfaces that mirror the scene, in scenes that have them: on or off")
	.choices ("on", "off")
	.action ([this] (const std::string& value) -> void {
	    this->settings.render.reflection = value != "off";
	    this->settings.general.stored["reflection"] = value;
	});

    configurationGroup.add_argument ("--control-socket")
	.help ("Listen on this Unix socket for live commands (see docs/CONTROL.md)")
	.action ([this] (const std::string& value) -> void { this->settings.general.controlSocket = value; });

    configurationGroup.add_argument ("--log-level")
	.help ("How much the renderer writes: none, error, warning, info (default) or debug")
	.choices ("none", "error", "warning", "info", "debug")
	.action ([this] (const std::string& value) -> void {
	    sLog.setLevel (value);
	    this->settings.general.stored["loglevel"] = value;
	});

    configurationGroup.add_argument ("--no-media-integration")
	.help ("Wallpapers do not see what media players play (title, artist, cover, playback state)")
	.flag ()
	.action ([this] (const std::string&) -> void { this->settings.general.mediaIntegration = false; });

    configurationGroup.add_argument ("--media-blocklist")
	.help ("Media players wallpapers must not see: a JSON list of MPRIS names or {\"appid\": name} objects")
	.action ([this] (const std::string& value) -> void {
	    this->settings.general.mediaBlocklist = parseMediaBlocklist (value);
	});

    configurationGroup.add_argument ("--screensaver")
	.help ("Run as the screensaver: above every window (Wayland), closed by a key, a click or moving the mouse")
	.flag ()
	.action ([this] (const std::string&) -> void { this->settings.general.screensaver = true; });

    configurationGroup.add_argument ("--clean-exit-file")
	.help ("Delete this file when the renderer exits cleanly (a front end leaves it to spot crashes)")
	.action ([this] (const std::string& value) -> void { this->settings.general.cleanExitFile = value; });

    configurationGroup.add_argument ("--set-property", "--property")
	.help ("Overrides the default value of the given property")
	.action ([this] (const std::string& value) -> void {
	    const std::string::size_type equals = value.find ('=');

	    // properties without value are treated as booleans for now
	    if (equals == std::string::npos) {
		this->settings.general.properties[value] = "1";
	    } else {
		this->settings.general.properties[value.substr (0, equals)] = value.substr (equals + 1);
	    }
	})
	.append ();

    auto& debuggingGroup = program.add_group ("Debugging options");

    debuggingGroup.add_argument ("--capabilities").help ("Prints what this build supports as JSON and exits").flag ();

    debuggingGroup.add_argument ("--check-shaders")
	.help ("Compiles every shader in the assets folder and in the wallpaper's folder, prints which fail, and exits")
	.flag ()
	.store_into (this->settings.general.checkShaders);

    debuggingGroup.add_argument ("--deterministic")
	.help (
	    "Repeatable rendering for tests: fixed time step per frame, seeded random numbers, fixed script clock, "
	    "synthetic audio spectrum; exits after --screenshot"
	)
	.flag ()
	.store_into (Determinism::get ().enabled);

    debuggingGroup.add_argument ("--time-step")
	.help ("Scene seconds per frame with --deterministic (default 1/30)")
	.action ([] (const std::string& value) -> void { Determinism::get ().step = std::stof (value); });

    debuggingGroup.add_argument ("--pointer")
	.help ("Fixed pointer position \"x,y\", each 0-1 across the screen from the top left (for test renders)")
	.action ([] (const std::string& value) -> void {
	    const auto comma = value.find (',');
	    if (comma == std::string::npos) {
		sLog.exception ("--pointer expects x,y");
	    }
	    Determinism::get ().pointerX = std::stod (value.substr (0, comma));
	    Determinism::get ().pointerY = std::stod (value.substr (comma + 1));
	});

    debuggingGroup.add_argument ("--pointer-path")
	.help (
	    "A pointer that moves and clicks during a test render: \"time:x,y[,down] ...\" with the time in scene "
	    "seconds and x,y as for --pointer; the position glides between entries"
	)
	.action ([] (const std::string& value) -> void {
	    std::istringstream entries (value);
	    std::string entry;
	    while (entries >> entry) {
		Determinism::PointerKey key;
		char colon = 0, comma = 0;
		std::istringstream fields (entry);
		if (!(fields >> key.time >> colon >> key.x >> comma >> key.y) || colon != ':' || comma != ',') {
		    sLog.exception ("--pointer-path expects entries like 0.5:0.25,0.75,down");
		}
		std::string rest;
		fields >> rest;
		key.down = rest == ",down";
		Determinism::get ().pointerPath.push_back (key);
	    }
	});

    debuggingGroup.add_argument ("--seed")
	.help ("Random seed with --deterministic (default 1)")
	.action ([] (const std::string& value) -> void {
	    Determinism::get ().seed = static_cast<uint32_t> (std::stoul (value));
	});

    debuggingGroup.add_argument ("--clock")
	.help ("With --deterministic: the time scripts see at the start, in seconds since the epoch (UTC)")
	.action ([] (const std::string& value) -> void { Determinism::get ().clockStart = std::stod (value); });

    debuggingGroup.add_argument ("-z", "--dump-structure")
	.help ("Dumps the structure of the backgrounds")
	.flag ()
	.store_into (this->settings.general.dumpStructure);

    debuggingGroup.add_argument ("--render-debug")
	.help (
	    "Scene render debug mode: base-only, no-solid-final, pass-log, object=<id>, skip-object=<id>, or "
	    "skip-effect=<id>. Can be repeated."
	)
	.action ([this] (const std::string& value) -> void {
	    const auto parseDebugId = [&value] (const std::string& prefix) -> std::optional<int> {
		try {
		    return std::stoi (value.substr (prefix.length ()));
		} catch (const std::invalid_argument&) {
		    sLog.exception ("Invalid numeric value for --render-debug ", value);
		} catch (const std::out_of_range&) {
		    sLog.exception ("Out-of-range numeric value for --render-debug ", value);
		}
		return std::nullopt;
	    };

	    if (value == "base-only") {
		this->settings.render.debug.baseOnly = true;
	    } else if (value == "no-solid-final") {
		this->settings.render.debug.noSolidFinal = true;
	    } else if (value == "pass-log") {
		this->settings.render.debug.passLog = true;
	    } else if (value.rfind ("object=", 0) == 0) {
		this->settings.render.debug.objectFilter = parseDebugId ("object=");
	    } else if (value.rfind ("skip-object=", 0) == 0) {
		if (const auto id = parseDebugId ("skip-object="); id.has_value ()) {
		    this->settings.render.debug.skipObjects.emplace_back (*id);
		}
	    } else if (value.rfind ("skip-effect=", 0) == 0) {
		if (const auto id = parseDebugId ("skip-effect="); id.has_value ()) {
		    this->settings.render.debug.skipEffects.emplace_back (*id);
		}
	    } else {
		sLog.exception ("Invalid render debug mode: ", value);
	    }
	})
	.append ();

    program.add_epilog (
	"Usage examples:\n"
	"  linux-wallpaperengine --screen-root HDMI-1 --bg 2317494988 --scaling fill --clamp border\n"
	"    Runs the background 2317494988 on screen HDMI-1, scaling it to fill the screen and clamping the UVs to "
	"the border\n\n"
	"  linux-wallpaperengine 2317494988\n"
	"    Previews the background 2317494988 on a window\n\n"
	"  linux-wallpaperengine --screen-root HDMI-1 --bg 2317494988 --screen-root HDMI-2 --bg 1108150151\n"
	"    Runs two backgrounds on two screens, one on HDMI-1 and the other on HDMI-2\n\n"
	"  linux-wallpaperengine --screen-root HDMI-1 --screen-root HDMI-2 2317494988\n"
	"    Runs the background 2317494988 on two screens, one on HDMI-1 and the other on HDMI-2\n\n"
	"  linux-wallpaperengine --screen-span HDMI-1,HDMI-2 --bg 2317494988 --scaling fill\n"
	"    Spans the background 2317494988 across HDMI-1 and HDMI-2 as a single stretched wallpaper\n\n"
    );

    try {
	program.parse_known_args (this->m_argc, this->m_argv);

	if (this->settings.general.defaultBackground.empty ()) {
	    throw std::runtime_error ("At least one background ID must be specified");
	}

	this->settings.audio.volume = std::max (0, std::min (this->settings.audio.volume, 128));

	// use std::cout on this in case logging is disabled, this way it's easy to look at what is running
	std::stringbuf buffer;
	std::ostream bufferStream (&buffer);

	bufferStream << "Running with: ";

	for (int i = 0; i < this->m_argc; i++) {
	    bufferStream << this->m_argv[i];
	    bufferStream << " ";
	}

	std::cout << buffer.str () << std::endl;
	// perform some extra validation on the inputs
	this->validateAssets ();
	this->validateScreenshot ();

	// the screensaver covers every window: rules about windows, power and programs don't apply
	// (Wallpaper Engine drops the application rules in screensaver mode)
	if (this->settings.general.screensaver) {
	    this->settings.playback.rules = PlaybackRules::Settings {
		.focus = PlaybackRules::Action::Run,
		.maximized = PlaybackRules::Action::Run,
		.fullscreen = PlaybackRules::Action::Run,
		.audio = PlaybackRules::Action::Run,
		.onBattery = PlaybackRules::Action::Run,
		.sleep = PlaybackRules::Action::Run,
	    };
	    this->settings.playback.pauseOnLock = false;
	}

	// fullscreen windows are watched only when a rule acts on them
	this->settings.render.pauseOnFullscreen
	    = this->settings.playback.rules.fullscreen != PlaybackRules::Action::Run;

	// setup application state
	this->state.general.keepRunning = true;
	this->state.audio.enabled = this->settings.audio.enabled;
	this->state.audio.volume = this->settings.audio.volume;
	this->state.mouse.enabled = this->settings.mouse.enabled;

#if DEMOMODE
	sLog.error ("WARNING: RUNNING IN DEMO MODE WILL STOP WALLPAPERS AFTER 5 SECONDS SO VIDEO CAN BE RECORDED");
	// special settings for demomode
	this->settings.render.maximumFPS = 30;
	this->settings.screenshot.take = false;
	this->settings.render.pauseOnFullscreen = false;
#endif /* DEMOMODE */
    } catch (const std::runtime_error& e) {
	throw std::runtime_error (
	    std::string (e.what ()) + ". Use " + std::string (this->m_argv[0]) + " --help for more information"
	);
    }
}

int ApplicationContext::getArgc () const { return this->m_argc; }

char** ApplicationContext::getArgv () const { return this->m_argv; }

std::filesystem::path ApplicationContext::translateBackground (const std::string& bgIdOrPath) {
    if (bgIdOrPath.find ('/') == std::string::npos) {
	return Steam::FileSystem::workshopDirectory (WORKSHOP_APP_ID, bgIdOrPath);
    }

    return bgIdOrPath;
}

void ApplicationContext::validateAssets () {
    if (!this->settings.general.assets.empty ()) {
	sLog.out (
	    "Using wallpaper engine's assets at ", this->settings.general.assets, " based on --assets-dir parameter"
	);
	return;
    }

    try {
	this->settings.general.assets = Steam::FileSystem::appDirectory (APP_DIRECTORY, "assets");
    } catch (std::runtime_error&) {
	// set current path as assets' folder
	this->settings.general.assets = std::filesystem::canonical ("/proc/self/exe").parent_path () / "assets";
    }
}

void ApplicationContext::validateScreenshot () const {
    if (!this->settings.screenshot.take) {
	return;
    }

    if (!this->settings.screenshot.path.has_extension ()) {
	sLog.exception ("Cannot determine screenshot format");
    }

    const std::string extension = this->settings.screenshot.path.extension ();

    if (extension != ".bmp" && extension != ".png" && extension != ".jpeg" && extension != ".jpg") {
	sLog.exception ("Cannot determine screenshot format, unknown extension ", extension);
    }
}
