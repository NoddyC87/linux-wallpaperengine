#pragma once

#include <cmath>

#include "WallpaperEngine/Audio/Spectrum.h"

namespace WallpaperEngine::Audio::Drivers::Recorders {
class PlaybackRecorder {
public:
    virtual ~PlaybackRecorder () = default;

    virtual void update ();

    /** When false the spectrum stays at zero (a wallpaper's "Audio responsive" switched off) */
    bool enabled = true;

    /**
     * Audio spectrum as Wallpaper Engine hands it to shaders: 64 bands per channel, and the 32-
     * and 16-band arrays merged from them (each keeps the loudest of its bands). Speaker output
     * is levelled to about 0..1; everything drops to 0 after a second of silence.
     */
    float audio16Left[16] = { 0 };
    float audio16Right[16] = { 0 };
    float audio32Left[32] = { 0 };
    float audio32Right[32] = { 0 };
    float audio64Left[64] = { 0 };
    float audio64Right[64] = { 0 };
    /** The bands before levelling and smoothing, 64 left then 64 right: what web wallpapers get */
    float rawBands[128] = { 0 };

    /**
     * Wallpaper Engine's per-object audio response (audioprocessing* keys): the loudest of the
     * 16-band range [start, end] of the left channel (mode 1), the right (2) or their mean (3),
     * brought from [boundsLow, boundsHigh] to 0..1, smoothed at both ends and raised to
     * `exponent`. Mode 0 means "not audio driven" and gives 1.
     */
    [[nodiscard]] float
    response (int mode, float boundsLow, float boundsHigh, float exponent, int start, int end) const {
	if (mode == 0) {
	    return 1.0f;
	}
	start = start < 0 ? 0 : (start > 15 ? 15 : start);
	end = end < 0 ? 0 : (end > 15 ? 15 : end);
	float level = 0.0f;
	for (int band = start; band <= end; band++) {
	    const float v = mode == 1 ? audio16Left[band]
		: mode == 2           ? audio16Right[band]
		: mode == 3           ? (audio16Left[band] + audio16Right[band]) * 0.5f
				      : 0.0f;
	    level = v > level ? v : level;
	}
	const float span = boundsHigh - boundsLow;
	float t = span != 0.0f ? (level - boundsLow) / span : (level >= boundsHigh ? 1.0f : 0.0f);
	t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
	const float smooth = (3.0f - 2.0f * t) * t * t;
	const float shaped = std::pow (smooth, exponent);
	return shaped < 0.0f ? 0.0f : (shaped > 1.0f ? 1.0f : shaped);
    }

protected:
    /** Copies a frame's levels into the arrays above */
    void publish (const SpectrumLevels& levels) {
	for (int i = 0; i < 64; i++) {
	    audio64Left[i] = levels.bands64[i];
	    audio64Right[i] = levels.bands64[64 + i];
	}
	for (int i = 0; i < 32; i++) {
	    audio32Left[i] = levels.bands32[i];
	    audio32Right[i] = levels.bands32[32 + i];
	}
	for (int i = 0; i < 16; i++) {
	    audio16Left[i] = levels.bands16[i];
	    audio16Right[i] = levels.bands16[16 + i];
	}
    }
};

/**
 * A made-up spectrum that depends only on scene time, for repeatable test renders: a bump that
 * sweeps up and down the bands on top of a bass-heavy floor, slightly different per channel.
 */
class SyntheticPlaybackRecorder final : public PlaybackRecorder {
public:
    void update () override;
};
} // namespace WallpaperEngine::Audio::Drivers::Recorders
