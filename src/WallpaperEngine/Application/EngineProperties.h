#pragma once

#include <optional>
#include <string>

#include "WallpaperEngine/Render/DisplayOptions.h"
#include "WallpaperEngine/Render/WallpaperState.h"

/**
 * The options Wallpaper Engine adds to every wallpaper's property list (its "engine options"):
 * alignment, flip, playback rate, volume, the colour options, the colour filter and mouse parallax.
 * They are stored like the wallpaper's own properties (per wallpaper and monitor, under the same
 * keys), so a front end sends them with the other values; here they become that wallpaper's display
 * settings.
 */
namespace WallpaperEngine::Application::EngineProperties {
/** What the engine keys of one wallpaper amount to */
struct Values {
    Render::DisplayOptions display;
    /** Set only when `alignment` was given */
    std::optional<Render::WallpaperState::TextureUVsScaling> scaling;
    /** The wallpaper's own volume, 0..1; set only when `volume` was given */
    std::optional<float> volume;
    bool parallax = true;
};

/** Whether a property name is one of the engine's own keys */
[[nodiscard]] bool isEngineKey (const std::string& name);

/**
 * Applies one engine key.
 *
 * @return false when the name is not an engine key (nothing changes)
 */
bool apply (const std::string& name, const std::string& value, Values& values);
} // namespace WallpaperEngine::Application::EngineProperties
