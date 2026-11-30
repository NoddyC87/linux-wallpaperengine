#include "WPSchemeHandler.h"

#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <random>
#include <sstream>

#include <nlohmann/json.hpp>

#include "WPSchemeHandlerFactory.h"
#include "WallpaperEngine/Assets/AssetLoadException.h"
#include "WallpaperEngine/Data/Model/Property.h"
#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/WebBrowser/UserDirectory.h"
#include <iostream>

#include "MimeTypes.h"
#include "include/cef_parser.h"

#include "WallpaperEngine/Data/Model/Project.h"

using namespace WallpaperEngine::WebBrowser::CEF;

WPSchemeHandler::WPSchemeHandler (const Project& project) :
    m_project (project), m_assetLoader (*this->m_project.assetLocator) { }

namespace {
struct CompatibilityPatch {
    std::string file;
    std::string replace;
    std::string insert;
};

/** The corrections Wallpaper Engine ships for a Workshop item (assets/zcompat/web/<id>.json); read once per item */
const std::vector<CompatibilityPatch>&
compatibilityPatches (const AssetLocator& assets, const std::string& workshopId) {
    static std::mutex lock;
    static std::map<std::string, std::vector<CompatibilityPatch>> known;
    const std::lock_guard guard (lock);
    if (const auto it = known.find (workshopId); it != known.end ()) {
	return it->second;
    }
    auto& patches = known[workshopId];
    try {
	const auto description
	    = nlohmann::json::parse (assets.readString ("zcompat/web/" + workshopId + ".json"), nullptr, false);
	if (description.is_object () && description.contains ("actions") && description["actions"].is_array ()) {
	    for (const auto& action : description["actions"]) {
		if (action.is_object () && action.value ("file", "") != "" && action.contains ("replace")
		    && action.contains ("insert") && action["replace"].is_string () && action["insert"].is_string ()) {
		    patches.push_back ({ action["file"], action["replace"], action["insert"] });
		}
	    }
	}
    } catch (const std::exception&) {
	// most wallpapers have none
    }
    return patches;
}
} // namespace

bool WPSchemeHandler::Open (CefRefPtr<CefRequest> request, bool& handle_request, CefRefPtr<CefCallback> callback) {
    DCHECK (!CefCurrentlyOn (TID_UI) && !CefCurrentlyOn (TID_IO));

#if !NDEBUG
    std::cout << "Processing request for path " << request->GetURL ().c_str () << std::endl;
#endif
    // url contains the full path, we need to get rid of the protocol
    // otherwise files won't be found
    CefURLParts parts;

    // url parsing is a must
    if (!CefParseURL (request->GetURL (), parts)) {
	return false;
    }

    // the path arrives percent-encoded
    const std::string path = decodeUrlPart (CefString (&parts.path).ToString ());
    const std::string query = CefString (&parts.query);
    const std::string file = path.empty () ? path : path.substr (1);
    const std::string scheme
	= WPSchemeHandlerFactory::baseUrl (CefString (&parts.host).ToString ()); // the base user file URLs go under

    // never out of the wallpaper's folder
    bool inside = !file.empty ();
    for (const auto& part : std::filesystem::path (file)) {
	inside = inside && part != "..";
    }

    // the folder a "directory" property points to; empty when there is no such property
    const auto folderOf = [this] (const std::string& name) -> std::string {
	const auto it = this->m_project.properties.find (name);
	if (it == this->m_project.properties.end () || it->second == nullptr || !it->second->is<PropertyFile> ()) {
	    return {};
	}
	return it->second->getString ();
    };
    const auto answer = [this, &callback] (const std::string& text, const char* mime) {
	this->m_mimeType = mime;
	this->m_contents = std::make_shared<std::istringstream> (text);
	callback->Continue ();
    };

    try {
	if (!inside) {
	    sLog.error ("Deny request: ", file, " is not inside the project directory");
	} else if (file == "__lwe/random") {
	    // one file of the property's folder, picked at random
	    const std::string name
		= decodeUrlPart (query.substr (query.find ('=') == std::string::npos ? 0 : query.find ('=') + 1));
	    const auto files = userDirectoryFiles (folderOf (name));
	    nlohmann::json reply = nlohmann::json::object ();
	    if (!files.empty ()) {
		static std::mt19937 random { std::random_device {}() };
		std::uniform_int_distribution<size_t> pick (0, files.size () - 1);
		reply["file"] = userFileUrl (scheme, name, files[pick (random)]);
	    }
	    answer (reply.dump (), "application/json");
	} else if (file.starts_with ("__lwe/user/")) {
	    // a file of a property's folder: __lwe/user/<property>/<file name>
	    const std::string rest = file.substr (11);
	    const auto slash = rest.find ('/');
	    const std::string folder = slash == std::string::npos ? std::string () : folderOf (rest.substr (0, slash));
	    const std::string name = slash == std::string::npos ? std::string () : rest.substr (slash + 1);
	    const std::filesystem::path wanted = std::filesystem::path (folder) / name;
	    std::error_code error;
	    if (folder.empty () || name.empty () || name.find ('/') != std::string::npos
		|| std::filesystem::is_symlink (wanted, error) || !std::filesystem::is_regular_file (wanted, error)) {
		sLog.error ("Deny request: ", file, " is a symlink or not a file");
	    } else {
		const char* mime = MimeTypes::getType (name.c_str ());
		this->m_mimeType = mime != nullptr ? mime : "application/octet+stream";
		this->m_contents = std::make_shared<std::ifstream> (wanted, std::ios::binary);
		callback->Continue ();
	    }
	} else {
	    // try to read the file on the current container, if the file doesn't exists
	    // an exception will be thrown
	    if (const char* mime = MimeTypes::getType (file.c_str ()); !mime) {
		this->m_mimeType = "application/octet+stream";
	    } else {
		this->m_mimeType = mime;
	    }

	    // Wallpaper Engine ships corrections for some wallpapers: text of a file to replace
	    const auto patches = compatibilityPatches (this->m_assetLoader, this->m_project.workshopId);
	    bool patched = false;
	    for (const auto& patch : patches) {
		if (patch.file != file) {
		    continue;
		}
		if (!patched) {
		    std::ostringstream whole;
		    whole << this->m_assetLoader.read (file)->rdbuf ();
		    this->m_patched = whole.str ();
		    patched = true;
		}
		for (size_t at = this->m_patched.find (patch.replace);
		     !patch.replace.empty () && at != std::string::npos;
		     at = this->m_patched.find (patch.replace, at + patch.insert.size ())) {
		    this->m_patched.replace (at, patch.replace.size (), patch.insert);
		}
	    }
	    if (patched) {
		this->m_contents = std::make_shared<std::istringstream> (this->m_patched);
	    } else {
		this->m_contents = this->m_assetLoader.read (file);
	    }
	    callback->Continue ();
	}
    } catch (AssetLoadException&) {
#if !NDEBUG
	std::cout << "Cannot read file " << file << std::endl;
#endif
    } catch (const std::exception& error) {
	sLog.error ("Cannot answer the page's request for ", file, ": ", error.what ());
    }

    handle_request = true;

    return true;
}

void WPSchemeHandler::GetResponseHeaders (
    CefRefPtr<CefResponse> response, int64_t& response_length, CefString& redirectUrl
) {
    CEF_REQUIRE_IO_THREAD ();

    if (!this->m_contents) {
	response->SetError (ERR_FILE_NOT_FOUND);
	response->SetStatus (404);
	response_length = 0;
	return;
    }

    response->SetMimeType (this->m_mimeType);
    response->SetStatus (200);

    // signals an unknown-length file
    response_length = -1;
}

void WPSchemeHandler::Cancel () { CEF_REQUIRE_IO_THREAD (); }

bool WPSchemeHandler::Read (
    void* data_out, int bytes_to_read, int& bytes_read, CefRefPtr<CefResourceReadCallback> callback
) {
    DCHECK (!CefCurrentlyOn (TID_UI) && !CefCurrentlyOn (TID_IO));

    bytes_read = 0;

    if (this->m_contents->eof ()) {
	return false;
    }

    try {
	this->m_contents->read (static_cast<std::istream::char_type*> (data_out), bytes_to_read);
    } catch (std::ios::failure&) {
	bytes_read = -1;
	return false;
    }

    bytes_read = this->m_contents->gcount ();

    return true;
}