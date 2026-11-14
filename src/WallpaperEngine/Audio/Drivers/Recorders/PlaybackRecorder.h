#pragma once

namespace WallpaperEngine::Audio::Drivers::Recorders {
class PlaybackRecorder {
public:
    virtual ~PlaybackRecorder () = default;

    virtual void update ();

    /** When false the spectrum stays at zero (a wallpaper's "Audio responsive" switched off) */
    bool enabled = true;

    /**
     * Audio spectrum as Wallpaper Engine hands it to shaders: 64 log-spaced bands per channel,
     * with the 32- and 16-band arrays merged from the 64 (each keeps the loudest of its bands).
     * Values are about 0..1 for loud music and drop to 0 after a second of silence.
     */
    float audio16Left[16] = { 0 };
    float audio16Right[16] = { 0 };
    float audio32Left[32] = { 0 };
    float audio32Right[32] = { 0 };
    float audio64Left[64] = { 0 };
    float audio64Right[64] = { 0 };

    /**
     * Wallpaper Engine's per-object audio response (audioprocessing* keys): the loudest of the
     * 16-band range [start, end] (both channels), raised to `exponent` and mapped into
     * [bounds.x, bounds.y]. Mode 0 means "not audio driven" and gives 1.
     */
    [[nodiscard]] float
    response (int mode, float boundsLow, float boundsHigh, float exponent, int start, int end) const {
	if (mode == 0) {
	    return 1.0f;
	}
	start = start < 0 ? 0 : (start > 15 ? 15 : start);
	end = end < 0 ? 0 : (end > 15 ? 15 : end);
	if (end < start) {
	    const int swap = start;
	    start = end;
	    end = swap;
	}
	float level = 0.0f;
	for (int band = start; band <= end; band++) {
	    const float v = (audio16Left[band] + audio16Right[band]) * 0.5f;
	    level = v > level ? v : level;
	}
	level = level > 1.0f ? 1.0f : level;
	float shaped = level;
	for (int i = 1; i < static_cast<int> (exponent); i++) {
	    shaped *= level;
	}
	return boundsLow + (boundsHigh - boundsLow) * shaped;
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
