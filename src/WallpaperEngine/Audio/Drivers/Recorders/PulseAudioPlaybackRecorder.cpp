#include "PulseAudioPlaybackRecorder.h"
#include "WallpaperEngine/Logging/Log.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace WallpaperEngine::Audio::Drivers::Recorders {
namespace {
    // Lowest and highest frequencies spread over the 64 bands
    constexpr float kLowestHz = 20.0f;
    constexpr float kHighestHz = 12000.0f;
    // Wallpaper Engine boosts the treble by a tilt factor (its config value is not known): music has
    // far less energy up there, and without it the right half of a visualiser barely moves
    constexpr float kTilt = 4.0f;
    // Scales the FFT amplitude (1.0 = a full-scale sine) to the 0..1 range visualisers expect;
    // calibrated on music at normal desktop volume
    constexpr float kSensitivity = 2.5f;
    // Below this the input counts as silence; after a second of it the spectrum is cleared
    constexpr float kSilence = 1.0e-4f;
} // namespace

void pa_stream_notify_cb (pa_stream* stream, void* userdata) {
    switch (pa_stream_get_state (stream)) {
	case PA_STREAM_FAILED:
	    sLog.error ("Cannot open stream for capture. Audio processing is disabled");
	    break;
	case PA_STREAM_READY:
	    {
		// FIX_RATE: the stream runs at the device's rate, which the band map must follow
		const pa_sample_spec* spec = pa_stream_get_sample_spec (stream);
		if (spec != nullptr && spec->rate > 0) {
		    static_cast<PulseAudioPlaybackRecorder::PulseAudioData*> (userdata)->rate = spec->rate;
		}
		sLog.debug ("Capture stream ready");
		break;
	    }
	default:
	    break;
    }
}

void pa_stream_read_cb (pa_stream* stream, const size_t /*nbytes*/, void* userdata) {
    auto* recorder = static_cast<PulseAudioPlaybackRecorder::PulseAudioData*> (userdata);

    // Careful when to pa_stream_peek() and pa_stream_drop()!
    // c.f. https://www.freedesktop.org/software/pulseaudio/doxygen/stream_8h.html#ac2838c449cde56e169224d7fe3d00824
    const void* data = nullptr;
    size_t size = 0;
    if (pa_stream_peek (stream, &data, &size) != 0) {
	sLog.error ("Failed to peek at stream data...");
	return;
    }

    if (data == nullptr && size == 0) {
	return;
    }

    // a hole (data == nullptr) is dropped without reading
    if (data != nullptr) {
	const auto* samples = static_cast<const float*> (data);
	const size_t frames = size / (2 * sizeof (float));
	const size_t ring = PulseAudioPlaybackRecorder::kFftSize;
	for (size_t i = 0; i < frames; i++) {
	    const float l = samples[2 * i] * recorder->gain;
	    const float r = samples[2 * i + 1] * recorder->gain;
	    recorder->left[recorder->writeIndex] = std::isfinite (l) ? l : 0.0f;
	    recorder->right[recorder->writeIndex] = std::isfinite (r) ? r : 0.0f;
	    recorder->writeIndex = (recorder->writeIndex + 1) % ring;
	    recorder->peak = std::max (recorder->peak, std::max (std::fabs (l), std::fabs (r)));
	}
	recorder->newFrames += frames;
    }

    if (pa_stream_drop (stream) != 0) {
	sLog.error ("Failed to drop data after peeking");
    }
}

void pa_server_info_cb (pa_context* ctx, const pa_server_info* info, void* userdata) {
    if (info == nullptr) {
	return;
    }

    auto* recorder = static_cast<PulseAudioPlaybackRecorder::PulseAudioData*> (userdata);

    pa_sample_spec spec;
    spec.format = PA_SAMPLE_FLOAT32LE;
    spec.rate = PulseAudioPlaybackRecorder::kSampleRate;
    spec.channels = 2;

    std::string monitor_name = recorder->wantedSource;
    if (monitor_name.empty ()) {
	monitor_name = std::string (info->default_sink_name) + ".monitor";
    }

    // Every sink/source event lands here; keep a healthy stream that already
    // records the default sink's monitor instead of opening another one.
    if (recorder->captureStream) {
	const pa_stream_state_t state = pa_stream_get_state (recorder->captureStream);
	// A ready stream can be moved to another source: check where it records now.
	// One still connecting is checked against the source it was asked for.
	const char* device = state == PA_STREAM_READY ? pa_stream_get_device_name (recorder->captureStream) : nullptr;
	const bool current = state == PA_STREAM_READY
	    ? (device != nullptr && monitor_name == device)
	    : (state == PA_STREAM_CREATING && recorder->monitorName == monitor_name);
	if (current) {
	    return;
	}
    }

    // unref alone leaves a connected stream recording on the server: disconnect first.
    if (recorder->captureStream) {
	pa_stream_disconnect (recorder->captureStream);
	pa_stream_unref (recorder->captureStream);
	recorder->captureStream = nullptr;
    }
    recorder->monitorName = monitor_name;

    recorder->captureStream = pa_stream_new (ctx, "output monitor", &spec, nullptr);

    pa_stream_set_state_callback (recorder->captureStream, &pa_stream_notify_cb, userdata);
    pa_stream_set_read_callback (recorder->captureStream, &pa_stream_read_cb, userdata);

    // setup latency
    pa_buffer_attr attr {};

    // 10 = latency msecs, 750 = max msecs to store
    size_t bytesPerSec = pa_bytes_per_second (&spec);
    attr.fragsize = bytesPerSec * 10 / 100;
    attr.maxlength = attr.fragsize + bytesPerSec * 750 / 100;

    // FIX_RATE: take the device's rate instead of asking for one, and DONT_INHIBIT_AUTO_SUSPEND
    // (PipeWire: a passive node): listening must never keep the graph running or pin its rate,
    // so PipeWire stays free to switch between 44.1 and 48 kHz to match the music being played.
    const auto flags = static_cast<pa_stream_flags_t> (
	PA_STREAM_ADJUST_LATENCY | PA_STREAM_FIX_RATE | PA_STREAM_DONT_INHIBIT_AUTO_SUSPEND
    );
    if (pa_stream_connect_record (recorder->captureStream, monitor_name.c_str (), &attr, flags) != 0) {
	sLog.error ("Failed to connect to input for recording");
    }
}

void pa_context_subscribe_cb (pa_context* ctx, pa_subscription_event_type_t t, uint32_t idx, void* userdata) {
    // sink changes mean re-take the stream
    pa_operation* o = pa_context_get_server_info (ctx, &pa_server_info_cb, userdata);
    if (o) {
	pa_operation_unref (o);
    }
}

void pa_context_notify_cb (pa_context* ctx, void* userdata) {
    switch (pa_context_get_state (ctx)) {
	case PA_CONTEXT_READY:
	    {
		// set callback
		pa_context_set_subscribe_callback (ctx, pa_context_subscribe_cb, userdata);
		// set events mask and enable event callback.
		pa_operation* o = pa_context_subscribe (
		    ctx, static_cast<pa_subscription_mask_t> (PA_SUBSCRIPTION_MASK_SINK | PA_SUBSCRIPTION_MASK_SOURCE),
		    nullptr, nullptr
		);

		if (o) {
		    pa_operation_unref (o);
		}

		// context being ready means to fetch the sink too
		pa_operation* o2 = pa_context_get_server_info (ctx, &pa_server_info_cb, userdata);

		if (o2) {
		    pa_operation_unref (o2);
		}

		break;
	    }
	case PA_CONTEXT_FAILED:
	    sLog.error ("PulseAudio context initialization failed. Audio processing is disabled");
	    break;
	default:
	    break;
    }
}

PulseAudioPlaybackRecorder::PulseAudioPlaybackRecorder (std::string source, float gain, float threshold) :
    m_fft (kiss_fftr_alloc (kFftSize, 0, nullptr, nullptr)), m_window (kFftSize), m_binBand (kFftSize / 2 + 1, -1) {
    m_debug = std::getenv ("LWE_AUDIO_DEBUG") != nullptr;
    m_captureData.wantedSource = std::move (source);
    m_captureData.gain = gain > 0.0f ? gain : 1.0f;
    m_threshold = std::max (threshold, kSilence);

    // Hann window
    for (size_t i = 0; i < kFftSize; i++) {
	m_window[i] = 0.5f - 0.5f * std::cos (2.0f * static_cast<float> (M_PI) * i / (kFftSize - 1));
    }

    this->mapBands (kSampleRate);
    for (int band = 0; band < 64; band++) {
	m_bandGain[band] = kSensitivity * (1.0f + kTilt * band / 63.0f);
    }

    this->m_mainloop = pa_mainloop_new ();
    this->m_mainloopApi = pa_mainloop_get_api (this->m_mainloop);
    this->m_context = pa_context_new (this->m_mainloopApi, "wallpaperengine-audioprocessing");

    pa_context_set_state_callback (this->m_context, &pa_context_notify_cb, &this->m_captureData);

    if (pa_context_connect (this->m_context, nullptr, PA_CONTEXT_NOFLAGS, nullptr) < 0) {
	sLog.error ("PulseAudio connection failed! Audio processing is disabled");
	return;
    }

    // wait until the context is ready
    while (pa_context_get_state (this->m_context) != PA_CONTEXT_READY) {
	pa_mainloop_iterate (this->m_mainloop, 1, nullptr);
    }
}

PulseAudioPlaybackRecorder::~PulseAudioPlaybackRecorder () {
    if (m_captureData.captureStream) {
	pa_stream_disconnect (m_captureData.captureStream);
	pa_stream_unref (m_captureData.captureStream);
    }

    free (this->m_fft);

    pa_context_disconnect (this->m_context);
    pa_context_unref (this->m_context);
    pa_mainloop_free (this->m_mainloop);
}

void PulseAudioPlaybackRecorder::mapBands (const unsigned rate) {
    // Bins to 64 log-spaced bands. Like Wallpaper Engine a bin may move at most one band past the
    // previous one, so the bass bands each get their own bin instead of sharing one.
    std::fill (m_binBand.begin (), m_binBand.end (), -1);
    const float binHz = static_cast<float> (rate) / kFftSize;
    int previous = -1;
    for (size_t k = 1; k <= kFftSize / 2; k++) {
	const float hz = k * binHz;
	if (hz < kLowestHz || hz > kHighestHz) {
	    continue;
	}
	const float x = std::log (hz / kLowestHz) / std::log (kHighestHz / kLowestHz);
	const int band = std::min ({ static_cast<int> (x * 64.0f), previous + 1, 63 });
	m_binBand[k] = std::max (band, 0);
	previous = m_binBand[k];
    }
    m_mappedRate = rate;
}

void PulseAudioPlaybackRecorder::analyse (const std::vector<float>& ring, float* bands64) const {
    // oldest sample first, windowed
    std::vector<float> samples (kFftSize);
    for (size_t i = 0; i < kFftSize; i++) {
	samples[i] = ring[(m_captureData.writeIndex + i) % kFftSize] * m_window[i];
    }
    std::vector<kiss_fft_cpx> bins (kFftSize / 2 + 1);
    kiss_fftr (m_fft, samples.data (), bins.data ());

    // amplitude of each bin, 1.0 for a full-scale sine (a Hann window sums to N/2)
    const float norm = 2.0f / (kFftSize * 0.5f);
    std::fill (bands64, bands64 + 64, 0.0f);
    for (size_t k = 1; k < bins.size (); k++) {
	const int band = m_binBand[k];
	if (band < 0) {
	    continue;
	}
	const float amplitude = std::sqrt (bins[k].r * bins[k].r + bins[k].i * bins[k].i) * norm;
	bands64[band] = std::max (bands64[band], amplitude * m_bandGain[band]);
    }
    for (int band = 0; band < 64; band++) {
	bands64[band] = std::min (bands64[band], 1.0f);
    }
}

void PulseAudioPlaybackRecorder::update () {
    // one iteration handles one event, and capture packets arrive faster than frames are drawn:
    // drain everything pending, or the stream falls behind and the spectrum keeps dropping out
    for (int i = 0; i < 64 && pa_mainloop_iterate (this->m_mainloop, 0, nullptr) > 0; i++) { }

    const auto now = std::chrono::steady_clock::now ();
    const float dt = m_lastUpdate.time_since_epoch ().count () == 0
	? 0.0f
	: std::chrono::duration<float> (now - m_lastUpdate).count ();
    m_lastUpdate = now;

    if (m_captureData.rate != m_mappedRate) {
	this->mapBands (m_captureData.rate);
    }

    if (m_captureData.newFrames > 0) {
	if (m_captureData.peak > m_threshold) {
	    m_lastSound = now;
	}
	m_captureData.peak = 0.0f;
	m_captureData.newFrames = 0;
	this->analyse (m_captureData.left, m_targetLeft);
	this->analyse (m_captureData.right, m_targetRight);
    }

    // a second without sound (or without any data) clears the spectrum, as Wallpaper Engine does;
    // so does switching the wallpaper's audio off
    if (now - m_lastSound > std::chrono::seconds (1) || !this->enabled) {
	std::fill (std::begin (m_targetLeft), std::end (m_targetLeft), 0.0f);
	std::fill (std::begin (m_targetRight), std::end (m_targetRight), 0.0f);
    }

    // rise at once, fall smoothly (about 100 ms), so bars don't flicker between analyses
    const float fall = std::min (1.0f, dt * 10.0f);
    for (int band = 0; band < 64; band++) {
	audio64Left[band] = m_targetLeft[band] > audio64Left[band]
	    ? m_targetLeft[band]
	    : audio64Left[band] + (m_targetLeft[band] - audio64Left[band]) * fall;
	audio64Right[band] = m_targetRight[band] > audio64Right[band]
	    ? m_targetRight[band]
	    : audio64Right[band] + (m_targetRight[band] - audio64Right[band]) * fall;
    }
    // 32 and 16 bands are merged from the 64: each keeps its loudest band
    for (int band = 0; band < 32; band++) {
	audio32Left[band] = std::max (audio64Left[2 * band], audio64Left[2 * band + 1]);
	audio32Right[band] = std::max (audio64Right[2 * band], audio64Right[2 * band + 1]);
    }
    for (int band = 0; band < 16; band++) {
	audio16Left[band] = std::max (audio32Left[2 * band], audio32Left[2 * band + 1]);
	audio16Right[band] = std::max (audio32Right[2 * band], audio32Right[2 * band + 1]);
    }

    if (m_debug && now - m_lastDebug > std::chrono::seconds (1)) {
	m_lastDebug = now;
	std::string line = "audio16L";
	for (const float v : audio16Left) {
	    char buf[16];
	    snprintf (buf, sizeof (buf), " %.2f", v);
	    line += buf;
	}
	sLog.out (line);
    }
}
} // namespace WallpaperEngine::Audio::Drivers::Recorders
