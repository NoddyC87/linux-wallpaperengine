#pragma once

#include <optional>
#include <string>

#include <nlohmann/json.hpp>

namespace WallpaperEngine::Scripting {
/**
 * Month and day names, separators and the usual field order of a locale ("de-DE", "en_GB", or
 * empty for the user's own), from the system's locale data. Nothing when the system does not have
 * the locale.
 */
[[nodiscard]] std::optional<nlohmann::json> localeNames (const std::string& tag);
/** The user's locale as scripts name it ("en-GB") */
[[nodiscard]] std::string userLocale ();
/** The user's time zone ("Europe/London"), "UTC" when it cannot be told */
[[nodiscard]] std::string userTimeZone ();
/** Minutes a time zone is ahead of UTC at an instant; nothing for unknown zones */
[[nodiscard]] std::optional<int> zoneOffsetMinutes (const std::string& zone, double epochMilliseconds);
} // namespace WallpaperEngine::Scripting
