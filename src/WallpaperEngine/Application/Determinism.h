#pragma once

#include <chrono>
#include <cstdint>

namespace WallpaperEngine::Application {
/**
 * Deterministic rendering for the conformance harness: scene time advances by a fixed step per
 * frame, every random generator is seeded from one seed, scripts see a fixed clock and the audio
 * spectrum is synthetic. Two runs with the same options then draw the same frames.
 */
struct Determinism {
    bool enabled = false;
    /** Scene seconds per rendered frame */
    float step = 1.0f / 30.0f;
    uint32_t seed = 1;
    /** What the script clock shows at scene time 0, in seconds since the epoch (default: noon, 1 Jan 2025 UTC) */
    double clockStart = 1735732800.0;
    /** A fixed pointer position for test renders: 0-1 across the viewport, (0, 0) at the top left; negative = none */
    double pointerX = -1.0;
    double pointerY = -1.0;

    /** A seed for one consumer; `salt` is anything stable that tells consumers apart (an object id) */
    [[nodiscard]] uint32_t seedFor (uint32_t salt) const;

    /** steady_clock::now (), or scene time as a time point when deterministic */
    [[nodiscard]] static std::chrono::steady_clock::time_point now ();

    /** Wall-clock milliseconds since the epoch that scripts see when deterministic (noon, 1 Jan 2025 UTC + scene time)
     */
    [[nodiscard]] static double scriptEpochMs ();

    static Determinism& get ();
};
} // namespace WallpaperEngine::Application
