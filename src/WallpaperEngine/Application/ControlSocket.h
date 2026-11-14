#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace WallpaperEngine::Application {
/**
 * A small line-based control channel on a Unix socket, so a front end can change a running
 * wallpaper without restarting it. Polled from the render loop (never blocks); every command gets
 * one reply line.
 *
 * Command set 2 (see docs/CONTROL.md for the full description):
 *
 *   ping                      -> ok
 *   status                    -> ok {json}           (screens, paused, muted, fps, settings, GL version)
 *   open <screen|*> <path>[<TAB><property>=<value>]...
 *                             -> ok | error <reason> (replace the wallpaper in place; the old one stays on error)
 *   close <screen|*>          -> ok                  (the screen goes black)
 *   pause | play              -> ok
 *   mute on|off               -> ok
 *   general <key> <value>     -> ok | ok stored | error ...   (fps, volume; quality keys are stored)
 *   set <name> <value>        -> ok | error <reason> (value is the rest of the line)
 *   reload                    -> ok                  (rebuild the scenes with the current values)
 *   display <key> <value>     -> ok | error ...      (flip on|off; brightness, contrast, saturation,
 *                                                     hue 0-100 with 50 neutral; rate in percent)
 *   audio on|off              -> ok                  (audio-reactive effects follow the sound, or stay still)
 *   screenshot <file>         -> ok | error ...      (png, jpg or bmp; written before the reply)
 */
class ControlSocket {
public:
    /** Returns the reply line (without the newline) for one command line */
    using Handler = std::function<std::string (const std::string& command, const std::string& arguments)>;

    ControlSocket (std::filesystem::path path, Handler handler);
    ~ControlSocket ();
    ControlSocket (const ControlSocket&) = delete;
    ControlSocket& operator= (const ControlSocket&) = delete;

    /** Accepts new clients and handles complete lines from connected ones */
    void poll ();

private:
    struct Client {
	int fd;
	std::string buffer;
    };

    std::filesystem::path m_path;
    Handler m_handler;
    int m_listen = -1;
    std::vector<Client> m_clients;
};
} // namespace WallpaperEngine::Application
