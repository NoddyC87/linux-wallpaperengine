#include "ScriptLocale.h"

#include <algorithm>
#include <chrono>
#include <clocale>
#include <cstdlib>
#include <filesystem>
#include <langinfo.h>
#include <locale.h>
#include <vector>

using namespace WallpaperEngine::Scripting;
using json = nlohmann::json;

namespace {
/** "de-DE" -> "de_DE"; the encoding and modifiers are dropped */
std::string normalise (std::string tag) {
    if (const auto cut = tag.find_first_of (".@"); cut != std::string::npos) {
	tag.erase (cut);
    }
    std::ranges::replace (tag, '-', '_');
    return tag;
}

locale_t open (const std::string& tag) {
    if (tag.empty ()) {
	return newlocale (LC_ALL_MASK, "", nullptr);
    }
    const std::string name = normalise (tag);
    std::vector<std::string> candidates = { name + ".UTF-8", name + ".utf8", name };
    if (name.find ('_') == std::string::npos && name.size () >= 2) {
	// a bare language: its home country
	std::string country = name;
	std::ranges::transform (country, country.begin (), [] (const unsigned char c) { return std::toupper (c); });
	candidates.push_back (name + "_" + country + ".UTF-8");
    }
    for (const auto& candidate : candidates) {
	if (const locale_t found = newlocale (LC_ALL_MASK, candidate.c_str (), nullptr)) {
	    return found;
	}
    }
    return nullptr;
}

std::string item (const nl_item which, const locale_t locale) {
    const char* text = nl_langinfo_l (which, locale);
    return text != nullptr ? text : "";
}

std::string environmentLocale () {
    for (const char* name : { "LC_ALL", "LC_TIME", "LANG" }) {
	if (const char* value = std::getenv (name); value != nullptr && *value != '\0') {
	    return value;
	}
    }
    return "";
}
} // namespace

std::optional<json> WallpaperEngine::Scripting::localeNames (const std::string& tag) {
    const locale_t locale = open (tag);
    if (locale == nullptr) {
	return std::nullopt;
    }

    json out = json::object ();
    json months = json::array (), monthsShort = json::array (), days = json::array (), daysShort = json::array ();
    for (int i = 0; i < 12; i++) {
	months.push_back (item (MON_1 + i, locale));
	monthsShort.push_back (item (ABMON_1 + i, locale));
    }
    for (int i = 0; i < 7; i++) {
	days.push_back (item (DAY_1 + i, locale));
	daysShort.push_back (item (ABDAY_1 + i, locale));
    }
    out["months"] = months;
    out["monthsShort"] = monthsShort;
    out["days"] = days;
    out["daysShort"] = daysShort;
    if (const std::string am = item (AM_STR, locale); !am.empty ()) {
	out["am"] = am;
    }
    if (const std::string pm = item (PM_STR, locale); !pm.empty ()) {
	out["pm"] = pm;
    }
    if (const std::string decimal = item (RADIXCHAR, locale); !decimal.empty ()) {
	out["decimal"] = decimal;
	// locales without a grouping character group with a thin space or a full stop in the Unicode
	// data; the opposite of the decimal mark is the closest plain choice
	const std::string group = item (THOUSEP, locale);
	out["group"] = !group.empty () ? group : (decimal == "," ? "." : ",");
    }

    // the order of day, month and year and what separates them, from the short date layout
    const std::string date = item (D_FMT, locale);
    std::string order, separator;
    for (size_t i = 0; i + 1 < date.size (); i++) {
	if (date[i] != '%') {
	    if (!order.empty () && order.size () < 3 && separator.empty ()) {
		separator = date[i];
	    }
	    continue;
	}
	char code = date[++i];
	if (code == '-' || code == 'E' || code == 'O') {
	    code = i + 1 < date.size () ? date[++i] : '\0';
	}
	char field = '\0';
	switch (code) {
	    case 'd':
	    case 'e':
		field = 'd';
		break;
	    case 'm':
	    case 'b':
	    case 'B':
		field = 'm';
		break;
	    case 'y':
	    case 'Y':
		field = 'y';
		break;
	    case 'D':
		order = "mdy";
		separator = "/";
		break;
	    case 'F':
		order = "ymd";
		separator = "-";
		break;
	    default:
		break;
	}
	if (field != '\0' && order.find (field) == std::string::npos) {
	    order += field;
	}
    }
    if (order.size () == 3) {
	out["order"] = order;
	out["separator"] = separator.empty () ? "/" : separator;
    }
    // twelve-hour clocks have a layout with a day period
    out["hour12"] = !item (T_FMT_AMPM, locale).empty ()
	&& (item (T_FMT, locale).find ("%I") != std::string::npos
	    || item (T_FMT, locale).find ("%r") != std::string::npos
	    || item (T_FMT, locale).find ("%p") != std::string::npos);
    if (tag.empty ()) {
	out["tag"] = userLocale ();
    }

    freelocale (locale);
    return out;
}

std::string WallpaperEngine::Scripting::userLocale () {
    std::string name = normalise (environmentLocale ());
    if (name.empty () || name == "C" || name == "POSIX") {
	return "en-US";
    }
    std::ranges::replace (name, '_', '-');
    return name;
}

std::string WallpaperEngine::Scripting::userTimeZone () {
    if (const char* zone = std::getenv ("TZ"); zone != nullptr && *zone != '\0' && *zone != ':') {
	return zone;
    }
    std::error_code error;
    const auto target = std::filesystem::read_symlink ("/etc/localtime", error);
    if (!error) {
	const std::string path = target.string ();
	if (const auto at = path.find ("zoneinfo/"); at != std::string::npos) {
	    return path.substr (at + 9);
	}
    }
    return "UTC";
}

std::optional<int>
WallpaperEngine::Scripting::zoneOffsetMinutes (const std::string& zone, const double epochMilliseconds) {
    try {
	const auto* found = std::chrono::locate_zone (zone);
	const std::chrono::sys_time<std::chrono::milliseconds> when {
	    std::chrono::milliseconds (static_cast<long long> (epochMilliseconds))
	};
	const auto info = found->get_info (std::chrono::time_point_cast<std::chrono::seconds> (when));
	return static_cast<int> (std::chrono::duration_cast<std::chrono::minutes> (info.offset).count ());
    } catch (const std::exception&) {
	return std::nullopt;
    }
}
