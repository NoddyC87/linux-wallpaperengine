#include "ScriptStorage.h"

#include <fstream>

#include "WallpaperEngine/Logging/Log.h"

using namespace WallpaperEngine::Scripting;
using json = nlohmann::json;

namespace {
json readFile (const std::filesystem::path& file) {
    std::ifstream stream (file);
    if (!stream) {
	return json::object ();
    }
    json content = json::parse (stream, nullptr, false);
    return content.is_object () ? content : json::object ();
}

void fill (std::map<std::string, json>& values, const json& from) {
    if (!from.is_object ()) {
	return;
    }
    for (const auto& [key, value] : from.items ()) {
	values[key] = value;
    }
}
} // namespace

ScriptStorage::ScriptStorage (std::optional<std::filesystem::path> file, std::string screen) :
    m_file (std::move (file)), m_screen (std::move (screen)) {
    this->load ();
}

ScriptStorage::~ScriptStorage () { this->flush (); }

void ScriptStorage::load () {
    if (!this->m_file.has_value ()) {
	return;
    }
    const json content = readFile (*this->m_file);
    if (const auto it = content.find ("global"); it != content.end ()) {
	fill (this->m_global, *it);
    }
    if (const auto screens = content.find ("screens"); screens != content.end () && screens->is_object ()) {
	if (const auto it = screens->find (this->m_screen); it != screens->end ()) {
	    fill (this->m_local, *it);
	}
    }
}

ScriptStorage::Values& ScriptStorage::values (const std::string& location) {
    return location == "global" ? this->m_global : this->m_local;
}

const ScriptStorage::Values& ScriptStorage::values (const std::string& location) const {
    return location == "global" ? this->m_global : this->m_local;
}

void ScriptStorage::touch (const bool global, const std::string& key) {
    if (this->m_changed.empty () && !this->m_clearedGlobal && !this->m_clearedLocal) {
	this->m_changedAt = std::chrono::steady_clock::now ();
    }
    this->m_changed.emplace (global, key);
}

std::optional<std::string> ScriptStorage::get (const std::string& key, const std::string& location) const {
    const auto& all = this->values (location);
    const auto it = all.find (key);
    if (it == all.end ()) {
	return std::nullopt;
    }
    return it->second.dump ();
}

void ScriptStorage::set (const std::string& key, const std::string& value, const std::string& location) {
    json parsed = json::parse (value, nullptr, false);
    if (parsed.is_discarded ()) {
	return;
    }
    auto& all = this->values (location);
    if (const auto it = all.find (key); it != all.end () && it->second == parsed) {
	return;
    }
    all[key] = std::move (parsed);
    this->touch (location == "global", key);
}

bool ScriptStorage::remove (const std::string& key, const std::string& location) {
    if (this->values (location).erase (key) == 0) {
	return false;
    }
    this->touch (location == "global", key);
    return true;
}

void ScriptStorage::clear (const std::string& location) {
    const bool global = location == "global";
    auto& all = this->values (location);
    if (all.empty ()) {
	return;
    }
    all.clear ();
    if (this->m_changed.empty () && !this->m_clearedGlobal && !this->m_clearedLocal) {
	this->m_changedAt = std::chrono::steady_clock::now ();
    }
    std::erase_if (this->m_changed, [global] (const auto& entry) { return entry.first == global; });
    (global ? this->m_clearedGlobal : this->m_clearedLocal) = true;
}

void ScriptStorage::flush (const std::chrono::milliseconds age) {
    const bool pending = !this->m_changed.empty () || this->m_clearedGlobal || this->m_clearedLocal;
    if (!pending) {
	return;
    }
    if (!this->m_file.has_value ()) {
	this->m_changed.clear ();
	this->m_clearedGlobal = this->m_clearedLocal = false;
	return;
    }
    if (std::chrono::steady_clock::now () - this->m_changedAt < age) {
	return;
    }

    // start from what is on disk now: another screen's copy of the wallpaper may have written
    json content = readFile (*this->m_file);
    if (!content.contains ("global") || !content["global"].is_object () || this->m_clearedGlobal) {
	content["global"] = json::object ();
    }
    if (!content.contains ("screens") || !content["screens"].is_object ()) {
	content["screens"] = json::object ();
    }
    json& global = content["global"];
    json& local = content["screens"][this->m_screen];
    if (!local.is_object () || this->m_clearedLocal) {
	local = json::object ();
    }
    const auto apply = [] (json& stored, const Values& mine, const std::string& key) {
	if (const auto it = mine.find (key); it != mine.end ()) {
	    stored[key] = it->second;
	} else {
	    stored.erase (key);
	}
    };
    if (this->m_clearedGlobal) {
	for (const auto& [key, value] : this->m_global) {
	    global[key] = value;
	}
    }
    if (this->m_clearedLocal) {
	for (const auto& [key, value] : this->m_local) {
	    local[key] = value;
	}
    }
    for (const auto& [isGlobal, key] : this->m_changed) {
	apply (isGlobal ? global : local, isGlobal ? this->m_global : this->m_local, key);
    }
    // and take over what the others stored
    this->m_global.clear ();
    fill (this->m_global, global);

    this->m_changed.clear ();
    this->m_clearedGlobal = this->m_clearedLocal = false;

    std::error_code error;
    std::filesystem::create_directories (this->m_file->parent_path (), error);
    const std::filesystem::path temporary = this->m_file->string () + ".tmp";
    {
	std::ofstream stream (temporary, std::ios::trunc);
	if (!stream) {
	    sLog.error ("Cannot write script storage to ", temporary.string ());
	    return;
	}
	stream << content.dump (1, '\t');
    }
    std::filesystem::rename (temporary, *this->m_file, error);
    if (error) {
	sLog.error ("Cannot write script storage to ", this->m_file->string (), ": ", error.message ());
    }
}
