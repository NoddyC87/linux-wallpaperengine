#pragma once

#include <chrono>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>

#include <nlohmann/json.hpp>

namespace WallpaperEngine::Scripting {
/**
 * What scripts keep in `localStorage`: values by key, either shared by every screen showing the
 * wallpaper ("global") or for one screen ("screen"). Kept in one JSON file per wallpaper and
 * written a moment after a change, merged with what another screen's copy wrote meanwhile.
 */
class ScriptStorage {
public:
    /** @param file nothing keeps the values in memory only */
    ScriptStorage (std::optional<std::filesystem::path> file, std::string screen);
    ~ScriptStorage ();
    ScriptStorage (const ScriptStorage&) = delete;
    ScriptStorage& operator= (const ScriptStorage&) = delete;

    /** The stored value as JSON text */
    [[nodiscard]] std::optional<std::string> get (const std::string& key, const std::string& location) const;
    /** @param value JSON text */
    void set (const std::string& key, const std::string& value, const std::string& location);
    bool remove (const std::string& key, const std::string& location);
    void clear (const std::string& location);
    /** Writes pending changes when they are older than `age` */
    void flush (std::chrono::milliseconds age = std::chrono::milliseconds (0));

private:
    using Values = std::map<std::string, nlohmann::json>;
    [[nodiscard]] Values& values (const std::string& location);
    [[nodiscard]] const Values& values (const std::string& location) const;
    void touch (bool global, const std::string& key);
    void load ();

    std::optional<std::filesystem::path> m_file;
    std::string m_screen;
    Values m_global;
    Values m_local;
    /** Keys changed since the last write: (global, key) */
    std::set<std::pair<bool, std::string>> m_changed;
    bool m_clearedGlobal = false;
    bool m_clearedLocal = false;
    std::chrono::steady_clock::time_point m_changedAt;
};
} // namespace WallpaperEngine::Scripting
