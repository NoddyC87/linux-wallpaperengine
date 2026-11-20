#pragma once

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

namespace WallpaperEngine::WebBrowser {
/**
 * The files of a folder the user picked for a "directory" property, by name: plain files only,
 * no links, not the folders inside it. Empty when the folder does not exist.
 */
inline std::vector<std::string> userDirectoryFiles (const std::string& directory) {
    std::vector<std::string> files;
    std::error_code error;
    if (directory.empty () || !std::filesystem::is_directory (directory, error)) {
	return files;
    }
    for (const auto& entry : std::filesystem::directory_iterator (directory, error)) {
	if (entry.is_regular_file (error) && !entry.is_symlink (error)) {
	    files.push_back (entry.path ().filename ().string ());
	}
    }
    std::ranges::sort (files);
    return files;
}

/** Percent-encodes one part of a URL path */
inline std::string encodeUrlPart (const std::string& text) {
    static const char* digits = "0123456789ABCDEF";
    std::string out;
    for (const unsigned char c : text) {
	if (std::isalnum (c) || c == '-' || c == '_' || c == '.' || c == '~') {
	    out += static_cast<char> (c);
	} else {
	    out += '%';
	    out += digits[c >> 4];
	    out += digits[c & 15];
	}
    }
    return out;
}

inline std::string decodeUrlPart (const std::string& text) {
    std::string out;
    for (size_t i = 0; i < text.size (); i++) {
	if (text[i] == '%' && i + 2 < text.size () + 0 && std::isxdigit (static_cast<unsigned char> (text[i + 1]))
	    && std::isxdigit (static_cast<unsigned char> (text[i + 2]))) {
	    out += static_cast<char> (std::stoi (text.substr (i + 1, 2), nullptr, 16));
	    i += 2;
	} else {
	    out += text[i];
	}
    }
    return out;
}

/** The address the page reads a file of a property's folder from */
inline std::string userFileUrl (const std::string& scheme, const std::string& property, const std::string& file) {
    return scheme + "://root/__lwe/user/" + encodeUrlPart (property) + "/" + encodeUrlPart (file);
}
} // namespace WallpaperEngine::WebBrowser
