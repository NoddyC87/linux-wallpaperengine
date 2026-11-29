#pragma once

#include <chrono>
#include <optional>
#include <set>
#include <string>

#include <nlohmann/json.hpp>

namespace WallpaperEngine::Render::Drivers::Detectors {
/**
 * Tells which monitors have a window over the wallpaper, for Wallpaper Engine's "maximised" playback
 * rule. On Windows the rule fires for a maximised window; on Hyprland a monitor counts as covered when
 * its visible workspace (or the special workspace shown on it) holds a tiled, maximised or fullscreen
 * window. Floating windows and empty workspaces leave the wallpaper playing.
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
    /** Reads waiting events and refreshes the covered monitors when something changed */
    void update ();
    /** @return Names of the monitors with a window over the wallpaper, as of the last update() */
    [[nodiscard]] const std::set<std::string>& coveredOutputs () const;

    /**
     * The rule itself, from the output of Hyprland's `j/monitors` and `j/clients` requests.
     *
     * @return Names of the monitors that have a covering window on a workspace they show
     */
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
    std::set<std::string> m_covered;
};
} // namespace WallpaperEngine::Render::Drivers::Detectors
