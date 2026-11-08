#pragma once

#include "PlaybackRecorder.h"
#include "kiss_fftr.h"
#include <chrono>
#include <pulse/pulseaudio.h>
#include <string>
#include <vector>

namespace WallpaperEngine::Audio::Drivers::Recorders {
class PlaybackRecorder;

/**
 * Records the default output's monitor (what is playing) in stereo float and turns it into
 * Wallpaper Engine's spectrum (Research/NOTES.md, "The processor thread"): a windowed FFT per
 * channel, 64 log-spaced bands keeping the peak of their FFT bins, a treble tilt, merged 32/16
 * band arrays, and silence clearing to zero after one second.
 */
class PulseAudioPlaybackRecorder final : public PlaybackRecorder {
public:
    static constexpr size_t kFftSize = 2048;
    static constexpr unsigned kSampleRate = 44100;

    /** State shared with the PulseAudio callbacks */
    struct PulseAudioData {
	/** Last kFftSize frames per channel, as a ring buffer */
	std::vector<float> left = std::vector<float> (kFftSize, 0.0f);
	std::vector<float> right = std::vector<float> (kFftSize, 0.0f);
	size_t writeIndex = 0;
	/** Frames received since the last analysis */
	size_t newFrames = 0;
	/** Loudest absolute sample since the last analysis */
	float peak = 0.0f;
	pa_stream* captureStream = nullptr;
	std::string monitorName;
	/** Source asked for on the command line; empty = the default output's monitor */
	std::string wantedSource;
	float gain = 1.0f;
	/** Rate the stream actually runs at (the device's; set when the stream is ready) */
	unsigned rate = kSampleRate;
    };

    PulseAudioPlaybackRecorder (std::string source = "", float gain = 1.0f, float threshold = 0.0f);
    ~PulseAudioPlaybackRecorder () override;

    void update () override;

private:
    void analyse (const std::vector<float>& ring, float* bands64) const;
    /** FFT bins to bands for the given sample rate */
    void mapBands (unsigned rate);
    unsigned m_mappedRate = 0;

    pa_mainloop* m_mainloop;
    pa_mainloop_api* m_mainloopApi;
    pa_context* m_context;
    PulseAudioData m_captureData;

    kiss_fftr_cfg m_fft;
    std::vector<float> m_window;
    /** FFT bin -> band (0..63), -1 for bins that feed no band */
    std::vector<int> m_binBand;
    /** Per-band gain: the treble tilt and the overall sensitivity */
    float m_bandGain[64] = { 0 };

    float m_targetLeft[64] = { 0 };
    float m_targetRight[64] = { 0 };
    std::chrono::steady_clock::time_point m_lastSound = {};
    std::chrono::steady_clock::time_point m_lastUpdate = {};
    float m_threshold = 0.0f;
    bool m_debug = false;
    std::chrono::steady_clock::time_point m_lastDebug = {};
};
} // namespace WallpaperEngine::Audio::Drivers::Recorders
