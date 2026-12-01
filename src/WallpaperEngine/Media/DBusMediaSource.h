#pragma once

#include "MediaSource.h"
#include <dbus/dbus.h>
#include <map>

namespace WallpaperEngine::Media {
class DBusMediaSource : public MediaSource {
public:
    explicit DBusMediaSource (std::chrono::milliseconds updateInterval);
    ~DBusMediaSource () override;

    void parseMetadata (DBusMessageIter& variant);
    void parsePlaybackStatus (DBusMessageIter& variant, const char* sender);
    void parsePosition (DBusMessageIter& variant);

    void update () override;

    void setEnabled (bool enabled) override;
    void setBlocklist (std::vector<std::string> names) override;
    /** Whether media from this bus name (a player's name or its unique connection name) may be seen */
    bool accepts (const char* sender);

protected:
    void performUpdate () override;
    void initialStatusFetch ();
    void detectPlayer ();
    /** The MPRIS players on the bus (org.mpris.MediaPlayer2.*) */
    std::vector<std::string> listPlayers ();
    /** Whether a player's name is on the blocklist ("firefox" also blocks "firefox.instance_1_2") */
    bool isBlockedName (const std::string& name) const;

    DBusMessage* dbusMessage (
	const char* bus_name, const char* path, const char* interface, const char* method, const char* iface = nullptr,
	const char* prop = nullptr
    );

    std::optional<std::string> m_currentPlayer = std::nullopt;
    /** Connection name -> blocked, worked out once per name (cleared when the blocklist changes) */
    std::map<std::string, bool> m_blockedSenders;

    DBusConnection* m_connection;
};
}