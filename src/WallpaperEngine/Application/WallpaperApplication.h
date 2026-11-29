#pragma once

#include <thread>

#include <chrono>
#include <csignal>
#include <random>

#include "WallpaperEngine/Application/ApplicationContext.h"
#include "WallpaperEngine/Application/ControlSocket.h"
#include "WallpaperEngine/Assets/AssetLocator.h"

#include "WallpaperEngine/Render/CWallpaper.h"
#include "WallpaperEngine/Render/Drivers/Detectors/FullScreenDetector.h"
#include "WallpaperEngine/Render/Drivers/Detectors/HyprlandWindowDetector.h"
#include "WallpaperEngine/Render/Drivers/GLFWOpenGLDriver.h"
#include "WallpaperEngine/Render/Drivers/Output/GLFWWindowOutput.h"
#include "WallpaperEngine/Render/RenderContext.h"

#include "WallpaperEngine/Audio/Drivers/SDLAudioDriver.h"

#include "WallpaperEngine/Input/InputContext.h"
#include "WallpaperEngine/WebBrowser/WebBrowserContext.h"

#include "WallpaperEngine/Data/Model/Types.h"
#include "WallpaperEngine/Media/MediaSource.h"

#include <map>
#include <optional>
#include <set>

namespace WallpaperEngine::Application {
/** Set by the process's signal handler (SIGINT/SIGTERM); the main loop stops when it is non-zero */
extern volatile std::sig_atomic_t g_pendingStopSignal;

using namespace WallpaperEngine::Assets;
using namespace WallpaperEngine::Data::Model;
/**
 * Small wrapper class over the actual wallpaper's main application skeleton
 */
class WallpaperApplication {
public:
    explicit WallpaperApplication (ApplicationContext& context);

    /**
     * Prepares the application for rendering.
     */
    void setup ();
    /**
     * Renders a frame of the application.
     */
    void render ();
    /**
     * Cleans up all the resources used by the application.
     */
    static void cleanup ();
    /**
     * Shows the application until it's closed
     */
    void show ();
    /**
     * Handles a OS signal sent to this PID
     *
     * @param signal
     */
    void signal (int signal);
    /**
     * @return Maps screens to loaded backgrounds
     */
    [[nodiscard]] const std::map<std::string, ProjectUniquePtr>& getBackgrounds () const;
    /** A wallpaper that is being built and is not in getBackgrounds () yet (nullptr when none) */
    [[nodiscard]] const Project* getLoadingProject () const { return this->m_loadingProject; }
    /**
     * @return The current application context
     */
    [[nodiscard]] ApplicationContext& getContext () const;
    /**
     * Renders a frame
     */
    void update (Render::Drivers::Output::OutputViewport* viewport);
    /**
     * Evaluates Wallpaper Engine's playback rules for this frame and applies mute, stop and the
     * application rules' loads; fills m_rulePausedScreens.
     *
     * @return Whether everything pauses (every screen paused, stopped, display asleep or locked)
     */
    bool evaluateRules ();
    /** Unloads every wallpaper for the "stop" outcome; the screens keep their last frame */
    void stopWallpapers ();
    /** Loads the wallpapers "stop" unloaded */
    void resumeWallpapers ();
    /** Applies (or, with nothing, undoes) an application rule's loadwallpaper/loadprofile */
    void applyRuleLoad (const std::optional<PlaybackRules::AppRule>& rule);
    /** Makes the audio auto-mute and the audio watch follow the audio rules */
    void syncAudioRule ();
    /** Hands the layout settings (duplicate, splits, mirroring) to the render context */
    void applyLayout ();
    /**
     * Gets the output
     */
    [[nodiscard]] const WallpaperEngine::Render::Drivers::Output::Output& getOutput () const;
    /**
     * Sets the destination framebuffer for rendering. If not called, the default framebuffer will be used.
     */
    void setDestinationFramebuffer (GLuint framebuffer);

    /**
     * Gets the currently set destination framebuffer for rendering. If not set, returns 0 (the default framebuffer).
     */
    [[nodiscard]] GLuint getDestinationFramebuffer () const;

private:
    /**
     * Sets up an asset locator for the given background
     *
     * @param bg
     */
    AssetLocatorUniquePtr
    setupAssetLocator (const std::string& bg, const std::map<std::string, JSON>& extraFiles = {}) const;
    /**
     * Initializes subsystems required for application operation
     */
    void initializeSubsystems ();

    /**
     * Loads projects based off the settings
     */
    void loadBackgrounds ();
    /**
     * Loads the given project
     *
     * @param bg
     * @return
     */
    [[nodiscard]] ProjectUniquePtr loadBackground (const std::string& bg);
    /**
     * Prepares all background's values and updates their properties if required
     */
    void setupProperties ();
    /**
     * Updates the properties for the given background based on the current context
     *
     * @param project
     */
    void setupPropertiesForProject (const Project& project);
    /** Handles one live command from the control socket and returns the reply line */
    std::string handleControlCommand (const std::string& command, const std::string& arguments);
    /** Rebuilds the scene of one background in-process, keeping the current property values */
    void reloadBackground (const std::string& background);
    /**
     * Loads the wallpaper at `path` onto a screen that is already being drawn, replacing what is there.
     * The current wallpaper stays when loading fails.
     * @return an empty string, or what went wrong
     */
    std::string openBackground (
	const std::string& screen, const std::filesystem::path& path, int transition = Playlist::TransitionNone,
	int transitionMs = 0
    );
    /**
     * The transition to play on a screen now (0..26, -2 or none): none while the screen does not
     * move (paused or stopped)
     */
    [[nodiscard]] int transitionFor (const std::string& screen, const Playlist::Transition& transition);
    /**
     * Changes a property of the wallpapers that have it (`only`: the wallpaper on that screen).
     * Wallpaper Engine's own options (alignment, colours, rate, volume...) count as properties.
     */
    std::string setProperty (const std::string& name, const std::string& value, const std::string& only);
    /** Gives a screen's wallpaper the display settings its engine options ask for */
    void refreshEngineValues (const std::string& screen);
    /** The engine volume option of a screen's wallpaper, 0..1, when it has one */
    [[nodiscard]] std::optional<float> engineVolume (const std::string& screen) const;
    /** Volume and audio response follow mute state and the loaded wallpapers */
    void applyAudioState ();
    /** Compiles every shader that can be found and prints the ones that fail (--check-shaders) */
    void checkShaders ();
    [[nodiscard]] std::string statusJson () const;
    /**
     * Prepares CEF browser to be used
     */
    void setupBrowser ();
    /**
     * Prepares desktop environment-related things (like render, window, fullscreen detector, etc)
     */
    void setupOutput ();
    /**
     * Prepares all audio-related things (like detector, output, etc)
     */
    void setupAudio ();
    /**
     * Prepares the render-context of all the backgrounds so they can be displayed on the screen
     */
    void prepareOutputs ();
    /**
     * Prepares output debugging for all opengl errors
     */
    void setupOpenGLDebugging ();
    /**
     * Takes an screenshot of the background and saves it to the specified path
     *
     * @param filename
     */
    void takeScreenshot (const std::filesystem::path& filename) const;
    /**
     * @return Whether every background has content ready to be captured
     */
    [[nodiscard]] bool backgroundsReadyForScreenshot () const;

    /** Sets up the playlists given at startup, each with its place from the last run, before loading */
    void initializePlaylists ();
    /** Lets the playlists' time pass and changes wallpapers when they say so (every frame) */
    void updatePlaylists ();
    /**
     * Asks a screen's playlist for its next item and shows it when it differs from what is showing.
     * @return Whether something new is showing
     */
    bool advancePlaylist (const std::string& screen, Playlist::Reason reason);
    /** Shows a playlist item on a screen, with its properties; false when it could not be loaded */
    bool showPlaylistItem (const std::string& screen, const Playlist::Item& item);
    /** Starts (or replaces) a screen's playlist and shows its first item */
    void startPlaylist (const std::string& screen, const Playlist::Definition& definition, const std::string& source);
    /** Writes where every playlist is to the state file */
    void savePlaylistState () const;
    [[nodiscard]] std::filesystem::path playlistStatePath () const;
    /** The place of every playlist in the state file, read once at startup */
    void readPlaylistState ();
    void ensureBrowserForProject (const Project& project);
    bool makeAnyViewportCurrent () const;

    /** The application context that contains the current app settings */
    ApplicationContext& m_context;
    /** Maps screens to backgrounds */
    std::map<std::string, ProjectUniquePtr> m_backgrounds {};
    /** The property values each screen's wallpaper plays with (its own, engine options included) */
    std::map<std::string, std::map<std::string, std::string>> m_screenProperties {};
    /** The playlist playing on each screen, and the JSON it came from (to tell when it changes) */
    std::map<std::string, Playlist::Runner> m_playlists {};
    std::map<std::string, std::string> m_playlistSources {};
    /** The playlists an application rule's load put aside, to play again when it ends */
    std::map<std::string, Playlist::Runner> m_playlistsBeforeLoad {};
    std::map<std::string, std::string> m_playlistSourcesBeforeLoad {};
    /** Saved places per screen from the last run, and how long the program was closed since */
    std::map<std::string, Playlist::SavedState> m_savedPlaylists {};
    double m_playlistDowntime = 0.0;
    std::chrono::steady_clock::time_point m_lastPlaylistTick {};
    /** When to write the state file (a few seconds after a change; zero: nothing to write) */
    std::chrono::steady_clock::time_point m_playlistSaveAt {};

    std::unique_ptr<WallpaperEngine::Audio::Drivers::Detectors::AudioPlayingDetector> m_audioDetector = nullptr;
    std::unique_ptr<WallpaperEngine::Audio::AudioContext> m_audioContext = nullptr;
    std::unique_ptr<WallpaperEngine::Audio::Drivers::SDLAudioDriver> m_audioDriver = nullptr;
    std::unique_ptr<WallpaperEngine::Audio::Drivers::Recorders::PlaybackRecorder> m_audioRecorder = nullptr;
    std::unique_ptr<WallpaperEngine::Render::RenderContext> m_renderContext = nullptr;
    std::unique_ptr<WallpaperEngine::Render::Drivers::VideoDriver> m_videoDriver = nullptr;
    std::unique_ptr<WallpaperEngine::Render::Drivers::Detectors::FullScreenDetector> m_fullScreenDetector = nullptr;
    /** Windows for the playback rules (Hyprland only) */
    std::unique_ptr<WallpaperEngine::Render::Drivers::Detectors::HyprlandWindowDetector> m_windowDetector = nullptr;
    /** Screens the playback rules pause, as of this frame */
    std::set<std::string> m_rulePausedScreens = {};
    /** The last rule evaluation, for status */
    PlaybackRules::Outcome m_ruleOutcome = {};
    /** Muted by a playback rule */
    bool m_ruleMuted = false;
    /** Stopped over the control socket ("stop"), until "play" */
    bool m_commandStopped = false;
    /** Wallpapers unloaded by "stop", per screen, to load again */
    std::map<std::string, std::filesystem::path> m_stoppedScreens = {};
    bool m_stopped = false;
    /** The application rule whose load is shown, and what the screens showed before it */
    std::optional<PlaybackRules::AppRule> m_activeLoad = {};
    std::map<std::string, std::filesystem::path> m_beforeLoad = {};
    std::map<std::string, std::string> m_propertiesBeforeLoad = {};
    /** System state looked at every windowupdaterate */
    std::chrono::steady_clock::time_point m_lastSystemLook = {};
    bool m_onBattery = false;
    std::set<std::string> m_runningPrograms = {};
    /** Other applications' sound counts for five seconds after it stops, as in Wallpaper Engine */
    std::chrono::steady_clock::time_point m_lastOtherAudio = {};
    /** Why everything paused this frame, for status */
    bool m_asleep = false;
    bool m_locked = false;
    std::unique_ptr<WallpaperEngine::WebBrowser::WebBrowserContext> m_browserContext = nullptr;
    std::unique_ptr<ControlSocket> m_controlSocket = nullptr;
    /** Backgrounds to rebuild after live changes that bindings only read at load time */
    std::set<std::string> m_pendingReloads = {};
    std::chrono::steady_clock::time_point m_reloadAt = {};
    std::unique_ptr<WallpaperEngine::Media::MediaSource> m_mediaSource = nullptr;
    std::mt19937 m_playlistRng { std::random_device {}() };
    /** The project whose wallpaper is being built by openBackground, if any */
    const Project* m_loadingProject = nullptr;
    bool m_isPaused = false;
    /** Paused over the control socket ("pause"), until "play" */
    bool m_userPaused = false;
    /** Muted over the control socket */
    bool m_muted = false;
    /** "audio off" over the control socket: audio-reactive effects stay still whatever the wallpaper */
    bool m_audioResponseOff = false;
    /** Driver time at the previous frame; negative right after a pause so scene time does not jump */
    float m_lastRealTime = -1.0f;
    bool m_screenShotTaken = false;
    /** Saves the last screenshot; mutable because capturing does not change the application */
    mutable std::thread m_screenshotWriter;
    uint32_t m_nextFrameScreenshot = 0;
    std::chrono::steady_clock::time_point m_screenshotDeadline {};
    uint32_t m_screenshotReadyFrame = 0;
    std::chrono::steady_clock::time_point m_pauseStart {};
    GLuint m_destinationFramebuffer = 0;
};
} // namespace WallpaperEngine::Application
