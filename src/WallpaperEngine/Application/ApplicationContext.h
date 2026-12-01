#pragma once

#include "WallpaperEngine/Render/DisplayOptions.h"
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include <glm/vec4.hpp>

#include "ApplicationState.h"
#include "PlaybackRules.h"
#include "Playlist.h"
#include "WallpaperEngine/Data/JSON.h"

#include "../Render/TextureProvider.h"
#include "WallpaperEngine/Render/WallpaperState.h"

#include "WallpaperEngine/Data/Model/Project.h"

namespace WallpaperEngine::Application {
using namespace WallpaperEngine::Data::Assets;
/**
 * Application information as parsed off the command line arguments
 */
class ApplicationContext {
public:
    ApplicationContext (int argc, char* argv[]);

    /**
     * Parses the given argc and argv and builds settings for the app
     */
    void loadSettingsFromArgv ();

    enum WINDOW_MODE {
	/** Default window mode */
	NORMAL_WINDOW = 0,
	/** Draw to the window server desktop */
	DESKTOP_BACKGROUND = 1,
	/** Explicit window mode with specified geometry */
	EXPLICIT_WINDOW = 2,
    };

    /**
     * Wayland-only: which wlr-layer-shell layer to anchor the wallpaper surface to.
     * Different compositors treat layers differently; e.g. niri's
     * `place-within-backdrop` layer-rule only applies to BACKGROUND surfaces.
     */
    enum WAYLAND_LAYER {
	WAYLAND_LAYER_BACKGROUND = 0,
	WAYLAND_LAYER_BOTTOM = 1,
	WAYLAND_LAYER_TOP = 2,
	WAYLAND_LAYER_OVERLAY = 3,
    };

    using PlaylistDefinition = Playlist::Definition;

    struct SpanGroup {
	std::vector<std::string> screens;
	std::filesystem::path background;
	WallpaperEngine::Render::WallpaperState::TextureUVsScaling scaling
	    = WallpaperEngine::Render::WallpaperState::TextureUVsScaling::DefaultUVs;
	TextureFlags clamp = TextureFlags_ClampUVs;
    };

    struct {
	/**
	 * General settings
	 */
	struct {
	    /** If the user requested a list of properties for the given background */
	    bool onlyListProperties;
	    /** If the user requested a dump of the background structure */
	    bool dumpStructure;
	    /** If the user requested the particles to be deactivated */
	    bool disableParticles;
	    /** The path to the assets folder */
	    std::filesystem::path assets;
	    /** Background to load (provided as the final argument) as fallback for multi-screen setups */
	    std::filesystem::path defaultBackground;
	    /** The backgrounds specified for different screens */
	    std::map<std::string, std::filesystem::path> screenBackgrounds;
	    /** Properties to change values for */
	    std::map<std::string, std::string> properties;
	    /** The scaling mode for different screens */
	    std::map<std::string, WallpaperEngine::Render::WallpaperState::TextureUVsScaling> screenScalings;
	    /** The clamping mode for different screens */
	    std::map<std::string, TextureFlags> screenClamps;
	    /** Playlists selected per screen */
	    std::map<std::string, PlaylistDefinition> screenPlaylists;
	    /** Playlist used in window mode */
	    std::optional<PlaylistDefinition> defaultPlaylist;
	    /** Where playlists keep their place between runs (empty: the user's state folder) */
	    std::filesystem::path playlistState;
	    /** The transition for wallpaper changes outside playlists (`browsetransition`) */
	    Playlist::Transition browseTransition;
	    /** Span groups: multiple monitors sharing one stretched wallpaper */
	    std::vector<SpanGroup> spanGroups;
	    /** Unix socket to accept live commands on (empty: none) */
	    std::filesystem::path controlSocket;
	    /** Removed when the renderer exits cleanly (a front end's crash marker; empty: none) */
	    std::filesystem::path cleanExitFile;
	    /** Compile every shader of the assets folder (and of the wallpaper) and report, then exit */
	    bool checkShaders = false;
	    /** General settings received over the control socket that nothing consumes yet (key -> value) */
	    std::map<std::string, std::string> stored;
	    /** Wallpaper Engine's wallpaperconfig.layout: 0 independent, 1 span, 2 duplicate */
	    int layout = 0;
	    /** Duplicate layout: the screen whose wallpaper the others show (profile.source; empty: the first) */
	    std::string cloneSource;
	    /** Screens that show their wallpaper mirrored (profile.monitorconfig.<screen>.flip) */
	    std::set<std::string> mirroredScreens;
	    /** Screens whose wallpaper stays silent (usermonitors.<screen>.videoaudiooutput = false) */
	    std::set<std::string> silentScreens;
	    /** Independent layout: screens split into parts (profile.splits) */
	    nlohmann::json splits = nlohmann::json::object ();
	    /** Wallpapers see what media players play (mediaintegration) */
	    bool mediaIntegration = true;
	    /** Players whose media wallpapers must not see (mediablocklist), by MPRIS name */
	    std::vector<std::string> mediaBlocklist;
	    /** Runs as the screensaver: drawn above everything (Wayland), closes on input, scripts see
	     * engine.isScreensaver () */
	    bool screensaver = false;
	} general;

	/**
	 * Render settings
	 */
	struct {
	    /** Post-processing (the scene bloom) on or off, the app's setting of that name */
	    bool postProcessing = true;
	    /** Samples per pixel 3D scenes are drawn with (1, 2, 4 or 8) */
	    int msaa = 2;
	    /** Shadows of scenes that have them: 0 none, 1 low to 4 ultra (how fine they are) */
	    int shadows = 2;
	    /** The glow of lights in the air: 0 none, 1 low to 4 ultra */
	    int volumetrics = 2;
	    /** Surfaces that mirror the scene */
	    bool reflection = true;
	    /** The mode to run the background in */
	    WINDOW_MODE mode;
	    /** Maximum FPS */
	    int maximumFPS;
	    /** Load textures one mip level down, halving their resolution */
	    bool halfTextureResolution = false;
	    /**
	     * How big a scene is drawn: 0 draws it at the size the screens show it (as Wallpaper
	     * Engine does: its frame buffer is the window's size); a number draws it at that multiple
	     * of the scene's own size (1: the scene's size, as before)
	     */
	    float sceneScale = 0.0f;
	    /** Extra switches for the browser that draws web wallpapers */
	    std::string browserSwitches;
	    /** Port the browser's developer tools listen on (0: off) */
	    int browserDevToolsPort = 0;
	    /** Hardware decoder passed to libmpv */
	    std::string hwdec;
	    /** Flip, colour options and playback rate applied to every wallpaper */
	    WallpaperEngine::Render::DisplayOptions display;
	    /** Indicates if pausing should happen when something goes fullscreen */
	    bool pauseOnFullscreen;
	    /**
	     * Wayland-only: if true, only consider fullscreen toplevels that are also activated.
	     * Useful for compositors with "virtual" fullscreen windows (e.g. scrollable tiling).
	     */
	    bool pauseOnFullscreenOnlyWhenActive;
	    /**
	     * Wayland-only: list of app_id substrings to ignore for fullscreen pause.
	     * Example: "firefox" will match "org.mozilla.firefox".
	     */
	    std::vector<std::string> fullscreenPauseIgnoreAppIds;
	    /** Render debugging switches for scene compatibility work */
	    struct {
		bool baseOnly;
		bool noSolidFinal;
		bool passLog;
		std::optional<int> objectFilter;
		std::vector<int> skipObjects;
		std::vector<int> skipEffects;
	    } debug;

	    struct {
		/** The window size used in explicit window */
		glm::ivec4 geometry;
		TextureFlags clamp;
		WallpaperEngine::Render::WallpaperState::TextureUVsScaling scalingMode;
		/** The window's title in window mode */
		std::string title;
	    } window;

	    struct {
		/** Which wlr-layer-shell layer to use for desktop backgrounds */
		WAYLAND_LAYER layer;
	    } wayland;
	} render;

	/**
	 * Audio settings
	 */
	struct {
	    /** If the audio system is enabled */
	    bool enabled;
	    /** Sound volume (0-128) */
	    int volume;
	    /** If the audio must be muted if something else is playing sound */
	    bool automute;
	    /** If audio processing can be enabled or not */
	    bool audioprocessing;
	    /** PulseAudio source to analyse (empty: the default output's monitor, i.e. what is playing) */
	    std::string source;
	    /** Gain applied to the analysed input (1 = as is), for quiet microphones / line-in */
	    float inputGain;
	    /** Input level (0..1) below which the input counts as silence (noise gate) */
	    float inputThreshold;
	    /** Start with audio-reactive effects still (can be switched on over the control socket) */
	    bool startMuted;
	} audio;

	/**
	 * Mouse input settings
	 */
	struct {
	    /** If the mouse movement is enabled */
	    bool enabled;
	    /** If the mouse parallax should be disabled */
	    bool disableparallax;
	} mouse;

	/**
	 * Screenshot settings
	 */
	struct {
	    /** If an screenshot should be taken */
	    bool take;
	    /** The frames to wait until the screenshot is taken */
	    uint32_t delay;
	    /** The path to where the screenshot must be saved */
	    std::filesystem::path path;
	} screenshot;

	/**
	 * Wallpaper Engine's playback rules (playbackfocus, playbackmaximized, playbackfullscreen,
	 * playbackaudio, playbackonbattery, playbacksleep, apprules) and the settings around them
	 */
	struct {
	    PlaybackRules::Settings rules;
	    /** How often window, power and process state is looked at without an event, in ms (windowupdaterate) */
	    int windowUpdateRate;
	    /** normal or belownormal (processpriority) */
	    std::string processPriority;
	    /** Pause while a lock screen holds the session, as Wallpaper Engine does */
	    bool pauseOnLock;
	} playback;
    } settings = {
        .general = {
            .onlyListProperties = false,
            .dumpStructure = false,
            .assets = "",
            .defaultBackground = "",
            .screenBackgrounds = {},
            .properties = {},
            .screenScalings = {},
            .screenClamps = {},
            .screenPlaylists = {},
            .defaultPlaylist = std::nullopt,
            .playlistState = "",
            .browseTransition = {},
            .spanGroups = {},
            .controlSocket = "",
            .cleanExitFile = "",
        },
        .render = {
            .mode = NORMAL_WINDOW,
            .maximumFPS = 30,
            .hwdec = "auto",
            .display = {},
            .pauseOnFullscreen = true,
            .pauseOnFullscreenOnlyWhenActive = false,
            .fullscreenPauseIgnoreAppIds = {},
            .debug = {
                .baseOnly = false,
                .noSolidFinal = false,
	                .passLog = false,
	                .objectFilter = std::nullopt,
	                .skipObjects = {},
	                .skipEffects = {},
	            },
            .window = {
                .geometry = {},
                .clamp = TextureFlags_ClampUVs,
                .scalingMode = WallpaperEngine::Render::WallpaperState::TextureUVsScaling::DefaultUVs,
                .title = "wallpaperengine",
            },
            .wayland = {
                .layer = WAYLAND_LAYER_BOTTOM,
            },
        },
        .audio = {
            .enabled = true,
            .volume = 15,
            .automute = true,
            .audioprocessing = true,
            .source = "",
            .inputGain = 1.0f,
            .inputThreshold = 0.0f,
            .startMuted = false,
        },
        .mouse = {
            .enabled = true,
            .disableparallax = false,
        },
        .screenshot = {
            .take = false,
            .delay = 5,
            .path = "",
        },
        .playback = {
            // the audio rule follows --noautomute: muting while other sound plays is this renderer's default
            .rules = { .audio = PlaybackRules::Action::Mute },
            .windowUpdateRate = 1000,
            .processPriority = "normal",
            .pauseOnLock = true,
        },
    };

    ApplicationState state;

    [[nodiscard]] int getArgc () const;
    [[nodiscard]] char** getArgv () const;

private:
    /** Program argument count on startup */
    int m_argc;
    /** Program arguments on startup */
    char** m_argv;

    /**
     * Validates the assets folder and ensures a valid one is present
     */
    void validateAssets ();

    /**
     * Validates the screenshot settings
     */
    void validateScreenshot () const;

    /**
     * Validates a background parameter and returns the real bgIdOrPath to it
     *
     * @param bgIdOrPath
     * @return
     */
public:
    static std::filesystem::path translateBackground (const std::string& bgIdOrPath);
    /**
     * Wallpaper Engine's mediablocklist as player names: a JSON array of names or of {"appid": name}
     * objects; plain text is read as names separated by commas. Throws on malformed JSON.
     */
    static std::vector<std::string> parseMediaBlocklist (const std::string& value);

private:
    void loadPlaylistsFromConfig ();
    std::filesystem::path resolvePlaylistItemPath (const std::string& raw) const;
    /** A playlist item's file as a folder that exists, or a web address; empty when neither */
    [[nodiscard]] std::string playlistItemFile (const std::string& raw) const;
    /** Reads a playlist file (`--screen-playlist`) */
    [[nodiscard]] PlaylistDefinition readPlaylistFile (const std::string& path) const;
    std::filesystem::path configFilePath () const;
    std::optional<WallpaperEngine::Data::JSON::JSON> parseConfigJson (const std::filesystem::path& path) const;
    std::optional<PlaylistDefinition> buildPlaylistDefinition (
	const WallpaperEngine::Data::JSON::JSON& playlistJson, const std::string& fallbackName
    ) const;
    void registerPlaylist (PlaylistDefinition&& definition);
    [[nodiscard]] const PlaylistDefinition& getPlaylistFromConfig (const std::string& name);

    std::map<std::string, PlaylistDefinition> m_configPlaylists;
    bool m_loadedConfigPlaylists = false;
};
} // namespace WallpaperEngine::Application
