#pragma once

#include <string>

namespace WallpaperEngine::Data::Utils {
/**
 * Wallpaper Engine reads effect, material, model and project files with a reader that allows
 * comments and a comma after the last element. This turns such text into strict JSON: comments
 * become spaces and those commas are dropped. Text inside strings is left alone, and the line
 * count is kept so error positions still point at the right line.
 */
inline std::string lenientJson (const std::string& text) {
    std::string out;
    out.reserve (text.size ());

    bool inString = false;
    for (size_t i = 0; i < text.size (); i++) {
	const char c = text[i];

	if (inString) {
	    out += c;
	    if (c == '\\' && i + 1 < text.size ()) {
		out += text[++i];
	    } else if (c == '"') {
		inString = false;
	    }
	    continue;
	}

	if (c == '"') {
	    inString = true;
	    out += c;
	} else if (c == '/' && i + 1 < text.size () && text[i + 1] == '/') {
	    // to the end of the line
	    while (i < text.size () && text[i] != '\n') {
		i++;
	    }
	    out += '\n';
	} else if (c == '/' && i + 1 < text.size () && text[i + 1] == '*') {
	    for (i += 2; i < text.size () && !(text[i] == '*' && i + 1 < text.size () && text[i + 1] == '/'); i++) {
		if (text[i] == '\n') {
		    out += '\n';
		}
	    }
	    i++;
	    out += ' ';
	} else if (c == '}' || c == ']') {
	    // drop a comma that only blanks separate from this closing bracket
	    size_t back = out.size ();
	    while (
		back > 0
		&& (out[back - 1] == ' ' || out[back - 1] == '\t' || out[back - 1] == '\n' || out[back - 1] == '\r')) {
		back--;
	    }
	    if (back > 0 && out[back - 1] == ',') {
		out[back - 1] = ' ';
	    }
	    out += c;
	} else {
	    out += c;
	}
    }
    return out;
}
} // namespace WallpaperEngine::Data::Utils
