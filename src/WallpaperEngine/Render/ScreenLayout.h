#pragma once

#include <map>
#include <string>

#include <glm/vec2.hpp>
#include <glm/vec4.hpp>
#include <nlohmann/json.hpp>

namespace WallpaperEngine::Render::ScreenLayout {
/**
 * Splits a screen into parts as Wallpaper Engine's `profile.splits` does:
 * `{ "<screen>": { "direction": 0|1, "position": 0..1 }, "<screen>/L": {...}, ... }`. Direction 1
 * cuts top from bottom, anything else left from right; the first part is "<name>/L" (left or top),
 * the second "<name>/R". A part that has an entry of its own is split again.
 *
 * @param screen The screen's name
 * @param size The screen's size in pixels (the cut falls on whole pixels, as on Windows)
 * @param splits The splits object
 * @return Each part's rectangle (x, y from the top-left, width, height) in fractions of the screen;
 *         empty when the screen is not split
 */
[[nodiscard]] std::map<std::string, glm::vec4>
splitScreen (const std::string& screen, const glm::ivec2& size, const nlohmann::json& splits);
} // namespace WallpaperEngine::Render::ScreenLayout
