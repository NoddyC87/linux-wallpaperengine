#pragma once

#include "PlaybackRecorder.h"
#include "WallpaperEngine/Audio/Spectrum.h"
#include <chrono>
#include <memory>
#include <pulse/pulseaudio.h>
#include <string>
#include <vector>

namespace WallpaperEngine::Audio::Drivers::Recorders {
class PlaybackRecorder;

/**
 * Captures what the speakers play (or a microphone) through PulseAudio and turns it into
 * Wallpaper Engine's spectrum: see SpectrumAnalyser and SpectrumLevels.
 */
class PulseAudioPlaybackRecorder final : public PlaybackRecorder {
public:
    static constexpr unsigned kSampleRate = 44100;

    /** State shared with the PulseAudio callbacks */
    struct PulseAudioData {
	/** Frames waiting to be analysed, per channel */
	std::vector<float> left;
	std::vector<float> right;
	pa_stream* captureStream = nullptr;
	std::string monitorName;
	/** Source asked for on the command line; empty = the default output's monitor */
	std::string wantedSource;
	/** Rate the stream actually runs at (the device's; set when the stream is ready) */
	unsigned rate = kSampleRate;
    };

    PulseAudioPlaybackRecorder (std::string source = "", float gain = 1.0f, float threshold = 0.0f);
    ~PulseAudioPlaybackRecorder () override;

    void update () override;

private:
    pa_mainloop* m_mainloop;
    pa_mainloop_api* m_mainloopApi;
    pa_context* m_context;
    PulseAudioData m_captureData;

    std::unique_ptr<SpectrumAnalyser> m_analyser;
    SpectrumLevels m_levels;
    std::chrono::steady_clock::time_point m_lastData = {};
    std::chrono::steady_clock::time_point m_lastUpdate = {};
    /** The input volume setting as a factor */
    float m_gain = 1.0f;
    /** Loudest sample (1 is full scale) below which the input counts as silence */
    float m_threshold = 0.0f;
    bool m_microphone = false;
    bool m_debug = false;
    std::chrono::steady_clock::time_point m_lastDebug = {};
};
} // namespace WallpaperEngine::Audio::Drivers::Recorders
