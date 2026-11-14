#pragma once

#include <string>

namespace WallpaperEngine::Application {
/**
 * What this build can do, as JSON (printed by --capabilities). Front ends use it to decide what
 * to offer and to tell a user which features of a wallpaper will not render; the parity matrix
 * (docs/PARITY.md) is the human-readable companion.
 *
 * Keep the lists in step with the code: add a name here in the same change that implements it.
 */
[[nodiscard]] std::string capabilitiesJson ();

/** Version of the control socket's command set (see ControlSocket.h) */
inline constexpr int CONTROL_SCHEMA = 2;
} // namespace WallpaperEngine::Application
