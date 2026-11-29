#include "HyprlandWindowDetector.h"

#include <array>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string_view>

#include <fcntl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include "WallpaperEngine/Logging/Log.h"

namespace WallpaperEngine::Render::Drivers::Detectors {
namespace {
    // events that never change which windows cover a monitor; anything else (including events added
    // by newer Hyprland versions) triggers a fresh look
    constexpr std::array<std::string_view, 14> IGNORED_EVENTS = {
	"activewindow",    "activewindowv2", "windowtitle", "windowtitlev2", "submap",
	"activelayout",    "screencast",     "urgent",      "bell",          "lockgroups",
	"ignoregrouplock", "configreloaded", "openlayer",   "closelayer",
    };

    // a missed event is caught by this regular look
    constexpr auto FALLBACK_REFRESH = std::chrono::seconds (2);
    // a burst of events (a workspace switch sends several) is read once
    constexpr auto COALESCE = std::chrono::milliseconds (30);
    constexpr auto RECONNECT = std::chrono::seconds (2);

    int connectTo (const std::string& path, bool nonBlocking) {
	sockaddr_un addr {};
	if (path.empty () || path.size () >= sizeof (addr.sun_path)) {
	    return -1;
	}

	const int fd = socket (AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
	if (fd < 0) {
	    return -1;
	}

	addr.sun_family = AF_UNIX;
	std::strncpy (addr.sun_path, path.c_str (), sizeof (addr.sun_path) - 1);

	if (connect (fd, reinterpret_cast<sockaddr*> (&addr), sizeof (addr)) != 0) {
	    close (fd);
	    return -1;
	}

	if (nonBlocking) {
	    fcntl (fd, F_SETFL, fcntl (fd, F_GETFL) | O_NONBLOCK);
	} else {
	    timeval timeout {};
	    timeout.tv_usec = 100000;
	    setsockopt (fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof (timeout));
	    setsockopt (fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof (timeout));
	}

	return fd;
    }

    int fullscreenState (const nlohmann::json& client) {
	const auto it = client.find ("fullscreen");
	if (it == client.end ()) {
	    return 0;
	}
	// older Hyprland versions report a boolean, newer ones a mode (1 maximised, 2 fullscreen)
	if (it->is_boolean ()) {
	    return it->get<bool> () ? 2 : 0;
	}
	return it->is_number () ? it->get<int> () : 0;
    }

    int workspaceId (const nlohmann::json& object, const char* key) {
	const auto it = object.find (key);
	if (it == object.end () || !it->is_object ()) {
	    return 0;
	}
	return it->value ("id", 0);
    }
} // namespace

HyprlandWindowDetector::HyprlandWindowDetector () {
    const char* signature = std::getenv ("HYPRLAND_INSTANCE_SIGNATURE");
    const char* runtime = std::getenv ("XDG_RUNTIME_DIR");
    if (!signature || !runtime || !*signature) {
	return;
    }

    const std::string base = std::string (runtime) + "/hypr/" + signature;
    this->m_requestPath = base + "/.socket.sock";
    this->m_eventPath = base + "/.socket2.sock";
    this->connectEvents ();
    sLog.out ("Hyprland found: the wallpaper pauses on monitors covered by tiled or maximised windows");
}

HyprlandWindowDetector::~HyprlandWindowDetector () {
    if (this->m_eventFd >= 0) {
	close (this->m_eventFd);
    }
}

bool HyprlandWindowDetector::available () const { return !this->m_requestPath.empty (); }

const std::set<std::string>& HyprlandWindowDetector::coveredOutputs () const { return this->m_covered; }

void HyprlandWindowDetector::connectEvents () {
    this->m_lastConnect = std::chrono::steady_clock::now ();
    this->m_eventFd = connectTo (this->m_eventPath, true);
    this->m_partialLine.clear ();
    // whatever happened while not listening is unknown
    this->m_dirty = true;
}

void HyprlandWindowDetector::readEvents () {
    if (this->m_eventFd < 0) {
	if (std::chrono::steady_clock::now () - this->m_lastConnect >= RECONNECT) {
	    this->connectEvents ();
	}
	return;
    }

    char buffer[4096];
    while (true) {
	const ssize_t count = recv (this->m_eventFd, buffer, sizeof (buffer), 0);
	if (count > 0) {
	    this->m_partialLine.append (buffer, static_cast<size_t> (count));
	    continue;
	}
	if (count < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
	    break;
	}
	if (count < 0 && errno == EINTR) {
	    continue;
	}
	// closed: Hyprland went away or restarted
	close (this->m_eventFd);
	this->m_eventFd = -1;
	this->m_dirty = true;
	break;
    }

    size_t start = 0;
    for (size_t end = this->m_partialLine.find ('\n'); end != std::string::npos;
	 end = this->m_partialLine.find ('\n', start)) {
	const std::string_view line (this->m_partialLine.data () + start, end - start);
	const std::string_view name = line.substr (0, line.find (">>"));
	bool ignored = false;
	for (const auto& event : IGNORED_EVENTS) {
	    ignored = ignored || name == event;
	}
	this->m_dirty = this->m_dirty || !ignored;
	start = end + 1;
    }
    this->m_partialLine.erase (0, start);
}

std::optional<std::string> HyprlandWindowDetector::request (const char* command) const {
    const int fd = connectTo (this->m_requestPath, false);
    if (fd < 0) {
	return std::nullopt;
    }

    if (send (fd, command, std::strlen (command), MSG_NOSIGNAL) < 0) {
	close (fd);
	return std::nullopt;
    }
    shutdown (fd, SHUT_WR);

    std::string response;
    char buffer[8192];
    ssize_t count;
    while ((count = recv (fd, buffer, sizeof (buffer), 0)) > 0) {
	response.append (buffer, static_cast<size_t> (count));
    }
    close (fd);
    return response;
}

void HyprlandWindowDetector::refresh () {
    const auto monitors = this->request ("j/monitors");
    const auto clients = this->request ("j/clients");
    if (!monitors || !clients) {
	// keep the last known state; the fallback timer tries again
	return;
    }

    try {
	this->m_covered = coveredOutputs (nlohmann::json::parse (*monitors), nlohmann::json::parse (*clients));
	this->m_dirty = false;
    } catch (const std::exception& e) {
	sLog.error ("Could not read Hyprland's window list: ", e.what ());
    }
}

void HyprlandWindowDetector::update () {
    if (!this->available ()) {
	return;
    }

    this->readEvents ();

    const auto now = std::chrono::steady_clock::now ();
    const auto sinceRefresh = now - this->m_lastRefresh;
    if ((this->m_dirty && sinceRefresh >= COALESCE) || sinceRefresh >= FALLBACK_REFRESH) {
	this->m_lastRefresh = now;
	this->refresh ();
    }
}

std::set<std::string>
HyprlandWindowDetector::coveredOutputs (const nlohmann::json& monitors, const nlohmann::json& clients) {
    std::set<std::string> covered;
    if (!monitors.is_array () || !clients.is_array ()) {
	return covered;
    }

    // which monitor shows each workspace: its active one, and the special workspace opened over it
    std::map<int, std::string> shownOn;
    for (const auto& monitor : monitors) {
	if (!monitor.is_object () || monitor.value ("disabled", false)) {
	    continue;
	}
	const std::string name = monitor.value ("name", "");
	if (const int active = workspaceId (monitor, "activeWorkspace"); active != 0) {
	    shownOn[active] = name;
	}
	if (const int special = workspaceId (monitor, "specialWorkspace"); special != 0) {
	    shownOn[special] = name;
	}
    }

    for (const auto& client : clients) {
	if (!client.is_object () || !client.value ("mapped", true) || client.value ("hidden", false)) {
	    continue;
	}
	// a floating window covers only when it is maximised or fullscreen
	if (client.value ("floating", false) && fullscreenState (client) == 0) {
	    continue;
	}
	if (const auto monitor = shownOn.find (workspaceId (client, "workspace")); monitor != shownOn.end ()) {
	    covered.insert (monitor->second);
	}
    }

    return covered;
}
} // namespace WallpaperEngine::Render::Drivers::Detectors
