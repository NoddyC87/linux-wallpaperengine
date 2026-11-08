#include "ControlSocket.h"

#include "WallpaperEngine/Logging/Log.h"

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

using namespace WallpaperEngine::Application;

ControlSocket::ControlSocket (std::filesystem::path path, Handler handler) :
    m_path (std::move (path)), m_handler (std::move (handler)) {
    sockaddr_un address {};
    address.sun_family = AF_UNIX;
    const std::string native = m_path.string ();
    if (native.size () >= sizeof (address.sun_path)) {
	sLog.error ("Control socket path too long: ", native);
	return;
    }
    std::memcpy (address.sun_path, native.c_str (), native.size () + 1);

    m_listen = socket (AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (m_listen < 0) {
	sLog.error ("Control socket: socket() failed: ", std::strerror (errno));
	return;
    }
    // a stale socket from a previous run would make bind() fail
    std::error_code ignored;
    std::filesystem::remove (m_path, ignored);
    if (bind (m_listen, reinterpret_cast<sockaddr*> (&address), sizeof (address)) != 0 || listen (m_listen, 4) != 0) {
	sLog.error ("Control socket: cannot listen on ", native, ": ", std::strerror (errno));
	close (m_listen);
	m_listen = -1;
	return;
    }
    sLog.out ("Control socket listening on ", native);
}

ControlSocket::~ControlSocket () {
    for (const auto& client : m_clients) {
	close (client.fd);
    }
    if (m_listen >= 0) {
	close (m_listen);
	std::error_code ignored;
	std::filesystem::remove (m_path, ignored);
    }
}

void ControlSocket::poll () {
    if (m_listen < 0) {
	return;
    }

    for (int fd; (fd = accept4 (m_listen, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC)) >= 0;) {
	m_clients.push_back ({ fd, {} });
    }

    for (auto it = m_clients.begin (); it != m_clients.end ();) {
	char chunk[1024];
	bool closed = false;
	for (;;) {
	    const ssize_t got = read (it->fd, chunk, sizeof (chunk));
	    if (got > 0) {
		it->buffer.append (chunk, static_cast<size_t> (got));
		// a client that never sends a newline must not grow the buffer forever
		if (it->buffer.size () > 64 * 1024) {
		    closed = true;
		    break;
		}
		continue;
	    }
	    closed = got == 0 || (errno != EAGAIN && errno != EWOULDBLOCK);
	    break;
	}

	for (size_t newline; (newline = it->buffer.find ('\n')) != std::string::npos;) {
	    std::string line = it->buffer.substr (0, newline);
	    it->buffer.erase (0, newline + 1);
	    if (!line.empty () && line.back () == '\r') {
		line.pop_back ();
	    }
	    if (line.empty ()) {
		continue;
	    }
	    const size_t space = line.find (' ');
	    const std::string command = line.substr (0, space);
	    const std::string arguments = space == std::string::npos ? "" : line.substr (space + 1);
	    const std::string reply = m_handler (command, arguments) + "\n";
	    // replies are tiny; a client that doesn't read them just misses them
	    (void)!write (it->fd, reply.data (), reply.size ());
	}

	if (closed) {
	    close (it->fd);
	    it = m_clients.erase (it);
	} else {
	    ++it;
	}
    }
}
