#pragma once

#include <optional>
#include <string>

/**
 * Wallpaper Engine's user shortcuts (`usershortcut` properties): a wallpaper's script asks for one
 * by name (engine.openUserShortcut) and the engine opens what the user bound to it. The value is
 * "<type>:<machine>:<path>[|<arguments>]" with type none, file, directory, web or cmd; <machine> ties
 * it to the computer it was set on, so a shared preset cannot bring a command along.
 */
namespace WallpaperEngine::Application::UserShortcut {
struct Shortcut {
    std::string type;
    std::string machine;
    std::string path;
    std::string arguments;
};

[[nodiscard]] std::optional<Shortcut> parse (const std::string& value);

/** Six hex digits for this computer (from /etc/machine-id), as front ends write them */
[[nodiscard]] std::string machineHash ();
/** The same for a given machine id */
[[nodiscard]] std::string hashOf (const std::string& machineId);

/**
 * Opens a shortcut: web addresses, files and folders with the desktop's default handler (a file
 * with arguments that can be run is run with them), commands through the shell. Nothing runs for
 * another computer's shortcut.
 *
 * @return Whether something was started
 */
bool run (const Shortcut& shortcut);
} // namespace WallpaperEngine::Application::UserShortcut
