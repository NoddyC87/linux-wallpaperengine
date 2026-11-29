#pragma once

#include <chrono>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace WallpaperEngine::Render::Drivers::Detectors {
/** What the compositor shows, as Wallpaper Engine's playback rules see it */
struct WindowState {
    struct Window {
	/** The window's class (app id) */
	std::string windowClass;
	int pid = 0;
	/** The screen the window is on */
	std::string screen;
	bool focused = false;
	/** Tiled, or maximised: it covers the wallpaper ("maximised" rule) */
	bool covering = false;
	/** Fullscreen and focused ("fullscreen" rule) */
	bool fullscreen = false;
    };

    /** Screens with a tiled, maximised or fullscreen window on a workspace they show */
    std::set<std::string> maximized;
    /** The screen holding the focused window */
    std::set<std::string> focused;
    /** The screen where the focused window is fullscreen */
    std::set<std::string> fullscreen;
    /** Screens whose display is off (DPMS) */
    std::set<std::string> asleep;
    /** Every enabled screen */
    std::set<std::string> screens;
    /** A lock screen holds the session */
    bool locked = false;
    /** Windows on the workspaces the screens show, and the focused one */
    std::vector<Window> windows;
};

/**
 * Follows Hyprland's windows for Wallpaper Engine's playback rules. On Windows the "maximised"
 * rule fires for a maximised window; on Hyprland a screen counts as covered when its visible
 * workspace (or the special workspace shown on it) holds a tiled, maximised or fullscreen window.
 * Floating windows and empty workspaces leave the wallpaper playing.
 *
 * Window changes come from Hyprland's event socket; the state itself is read from its request socket.
 * Nothing here blocks: update() reads whatever events are waiting.
 */
class HyprlandWindowDetector {
public:
    HyprlandWindowDetector ();
    ~HyprlandWindowDetector ();

    HyprlandWindowDetector (const HyprlandWindowDetector&) = delete;
    HyprlandWindowDetector& operator= (const HyprlandWindowDetector&) = delete;

    /** @return Whether this session runs under Hyprland */
    [[nodiscard]] bool available () const;
    /**
     * Reads waiting events and refreshes the state when something changed, or when the regular
     * look is due
     *
     * @param interval How often to look even without events (Wallpaper Engine's windowupdaterate)
     * @return Whether the state was read again
     */
    bool update (std::chrono::milliseconds interval);
    /** @return The state as of the last refresh */
    [[nodiscard]] const WindowState& state () const;
    /** @return Screens with a covering window, as of the last refresh */
    [[nodiscard]] const std::set<std::string>& coveredOutputs () const;

    /** The state from the output of Hyprland's `j/monitors`, `j/clients` and `j/activewindow` requests */
    [[nodiscard]] static WindowState
    parse (const nlohmann::json& monitors, const nlohmann::json& clients, const nlohmann::json& active);
    /** @return Names of the monitors that have a covering window on a workspace they show */
    [[nodiscard]] static std::set<std::string>
    coveredOutputs (const nlohmann::json& monitors, const nlohmann::json& clients);

private:
    [[nodiscard]] std::optional<std::string> request (const char* command) const;
    void connectEvents ();
    void readEvents ();
    void refresh ();

    std::string m_requestPath;
    std::string m_eventPath;
    int m_eventFd = -1;
    std::string m_partialLine;
    bool m_dirty = true;
    std::chrono::steady_clock::time_point m_lastRefresh {};
    std::chrono::steady_clock::time_point m_lastConnect {};
    WindowState m_state;
};
} // namespace WallpaperEngine::Render::Drivers::Detectors
