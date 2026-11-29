#include "UserShortcut.h"

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

#include "WallpaperEngine/Logging/Log.h"

extern char** environ;

namespace WallpaperEngine::Application::UserShortcut {
std::optional<Shortcut> parse (const std::string& value) {
    const size_t first = value.find (':');
    if (first == std::string::npos) {
	return std::nullopt;
    }
    const size_t second = value.find (':', first + 1);
    if (second == std::string::npos) {
	return std::nullopt;
    }
    Shortcut out;
    out.type = value.substr (0, first);
    out.machine = value.substr (first + 1, second - first - 1);
    out.path = value.substr (second + 1);
    if (out.type == "file") {
	if (const size_t bar = out.path.find ('|'); bar != std::string::npos) {
	    out.arguments = out.path.substr (bar + 1);
	    out.path.resize (bar);
	}
    }
    if (out.type != "file" && out.type != "directory" && out.type != "web" && out.type != "cmd") {
	return std::nullopt;
    }
    if (out.type == "web" && out.path.find ("://") == std::string::npos) {
	out.path = "https://" + out.path;
    }
    return out;
}

std::string hashOf (const std::string& machineId) {
    // FNV-1a, 24 bits: only needs to tell computers apart, not keep anything secret
    uint32_t hash = 2166136261u;
    for (const unsigned char c : machineId) {
	hash = (hash ^ c) * 16777619u;
    }
    char text[8];
    std::snprintf (text, sizeof (text), "%06x", hash & 0xffffffu);
    return text;
}

std::string machineHash () {
    std::ifstream file ("/etc/machine-id");
    std::string id;
    std::getline (file, id);
    return hashOf (id);
}

namespace {
    /** Starts a program detached from the renderer (it outlives it and leaves no zombie) */
    bool spawnDetached (const std::vector<std::string>& command) {
	const pid_t child = fork ();
	if (child < 0) {
	    return false;
	}
	if (child == 0) {
	    setsid ();
	    std::vector<char*> argv;
	    for (const auto& part : command) {
		argv.push_back (const_cast<char*> (part.c_str ()));
	    }
	    argv.push_back (nullptr);
	    pid_t grandchild = 0;
	    const int failed = posix_spawnp (&grandchild, argv[0], nullptr, nullptr, argv.data (), environ);
	    _exit (failed == 0 ? 0 : 1);
	}
	int status = 0;
	waitpid (child, &status, 0);
	return WIFEXITED (status) && WEXITSTATUS (status) == 0;
    }
} // namespace

bool run (const Shortcut& shortcut) {
    if (shortcut.machine != machineHash ()) {
	sLog.error ("User shortcut set on another computer: not opened");
	return false;
    }
    if (shortcut.path.empty ()) {
	return false;
    }
    if (shortcut.type == "cmd") {
	return spawnDetached ({ "/bin/sh", "-c", shortcut.path });
    }
    if (shortcut.type == "file" && !shortcut.arguments.empty () && access (shortcut.path.c_str (), X_OK) == 0
	&& !std::filesystem::is_directory (shortcut.path)) {
	return spawnDetached ({ "/bin/sh", "-c", "exec \"$0\" " + shortcut.arguments, shortcut.path });
    }
    return spawnDetached ({ "xdg-open", shortcut.path });
}
} // namespace WallpaperEngine::Application::UserShortcut
