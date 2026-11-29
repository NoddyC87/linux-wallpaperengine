#pragma once

#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace WallpaperEngine::Application::PlaybackRules {
/** What a rule does, as in Wallpaper Engine's playback settings (run, mute, pause, pauseall, stop) */
enum class Action { Run = 0, Mute = 1, Pause = 2, PauseAll = 3, Stop = 4 };

/** Parses run|mute|pause|pauseall|stop; anything else is run, as in Wallpaper Engine */
[[nodiscard]] Action parseAction (std::string_view name);
[[nodiscard]] const char* actionName (Action action);

/** When an application rule applies */
enum class Condition { Running = 0, Focused = 1, Maximized = 2, Fullscreen = 3, PlayingAudio = 4 };

/** One entry of Wallpaper Engine's `apprules` */
struct AppRule {
    /** Lower-case program name; Wallpaper Engine's ".exe" suffix is dropped */
    std::string executable;
    Condition condition = Condition::Running;
    /** For mute, pause, pauseall and stop */
    Action action = Action::Run;
    /** loadwallpaper, loadplaylist or loadprofile; empty for the actions above */
    std::string load;
    /** What the load action opens */
    std::string file;
};

/**
 * Parses one rule from its JSON fields (`executable`, `condition`, `action`, `file`).
 *
 * @return Nothing when a required field is missing, as Wallpaper Engine skips such entries
 */
[[nodiscard]] std::optional<AppRule> parseAppRule (
    const std::string& executable, const std::string& condition, const std::string& action, const std::string& file
);
/** Program name as rules compare it: lower case, without a directory or an ".exe" suffix */
[[nodiscard]] std::string normaliseExecutable (std::string_view name);

struct Settings {
    Action focus = Action::Run;
    Action maximized = Action::Pause;
    Action fullscreen = Action::Pause;
    Action audio = Action::Run;
    Action onBattery = Action::Run;
    Action sleep = Action::Stop;
    std::vector<AppRule> appRules;
};

/** What one program is doing, for the application rules */
struct AppState {
    std::set<std::string> focused;
    std::set<std::string> maximized;
    std::set<std::string> fullscreen;
    bool playingAudio = false;
};

struct Inputs {
    /** Every screen that shows a wallpaper */
    std::set<std::string> screens;
    /** Screens holding the focused window */
    std::set<std::string> focused;
    /** Screens with a maximised (on Hyprland: tiled or maximised) window */
    std::set<std::string> maximized;
    /** Screens where the focused window is fullscreen */
    std::set<std::string> fullscreen;
    /** Another application plays sound */
    bool audioPlaying = false;
    bool onBattery = false;
    /** Span or duplicate layout: one wallpaper across the screens */
    bool sharedLayout = false;
    /** Running programs, by normalised name */
    std::map<std::string, AppState> apps;
};

struct Outcome {
    bool mute = false;
    /** Screens to pause; every screen when the whole engine pauses */
    std::set<std::string> paused;
    bool stop = false;
    /** The first matching loadwallpaper/loadplaylist/loadprofile rule */
    std::optional<AppRule> load;

    [[nodiscard]] bool pausesEverything (const std::set<std::string>& screens) const;
};

/**
 * Wallpaper Engine's rule evaluation, in its order: fullscreen, maximised, focus, audio, battery,
 * then the application rules (which only add restrictions).
 */
[[nodiscard]] Outcome evaluate (const Settings& settings, const Inputs& inputs);
} // namespace WallpaperEngine::Application::PlaybackRules
