#include "PulseAudioPlaybackRecorder.h"
#include "WallpaperEngine/Logging/Log.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace WallpaperEngine::Audio::Drivers::Recorders {
namespace {
    // After this long without data the spectrum is cleared
    constexpr auto kSilenceAfter = std::chrono::seconds (1);
    // Samples kept waiting for analysis: more than this and the oldest are dropped
    constexpr size_t kMaxPending = 16384;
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
	for (size_t i = 0; i < frames; i++) {
	    const float l = samples[2 * i];
	    const float r = samples[2 * i + 1];
	    recorder->left.push_back (std::isfinite (l) ? l : 0.0f);
	    recorder->right.push_back (std::isfinite (r) ? r : 0.0f);
	}
	if (recorder->left.size () > kMaxPending) {
	    const auto extra = static_cast<std::ptrdiff_t> (recorder->left.size () - kMaxPending);
	    recorder->left.erase (recorder->left.begin (), recorder->left.begin () + extra);
	    recorder->right.erase (recorder->right.begin (), recorder->right.begin () + extra);
	}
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

PulseAudioPlaybackRecorder::PulseAudioPlaybackRecorder (std::string source, float gain, float threshold) {
    m_debug = std::getenv ("LWE_AUDIO_DEBUG") != nullptr;
    // a source that is not the monitor of an output is a microphone: its levels are passed on
    // as they are, without the automatic levelling speaker output gets
    m_microphone = !source.empty () && !source.ends_with (".monitor");
    m_captureData.wantedSource = std::move (source);
    m_gain = gain > 0.0f ? gain : 1.0f;
    m_threshold = std::max (threshold, 0.0f);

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

    pa_context_disconnect (this->m_context);
    pa_context_unref (this->m_context);
    pa_mainloop_free (this->m_mainloop);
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

    if (m_analyser == nullptr || m_analyser->sampleRate () != m_captureData.rate) {
	m_analyser = std::make_unique<SpectrumAnalyser> (m_captureData.rate);
    }

    // every `hop` new samples are analysed; when frames were slow only the newest count
    const auto hop = static_cast<size_t> (m_analyser->hop ());
    auto& left = m_captureData.left;
    auto& right = m_captureData.right;
    if (left.size () >= hop) {
	const size_t start = left.size () - hop - (left.size () % hop);
	// the gate: the loudest sample (above zero) must reach the threshold
	const float loudest = std::max (
	    *std::max_element (left.begin () + start, left.begin () + start + hop),
	    *std::max_element (right.begin () + start, right.begin () + start + hop)
	);
	if (m_threshold > 0.0f && m_threshold > loudest) {
	    std::fill (std::begin (rawBands), std::end (rawBands), 0.0f);
	} else {
	    m_analyser->analyse (left.data () + start, m_gain, rawBands);
	    m_analyser->analyse (right.data () + start, m_gain, rawBands + 64);
	}
	left.erase (left.begin (), left.begin () + static_cast<std::ptrdiff_t> (start + hop));
	right.erase (right.begin (), right.begin () + static_cast<std::ptrdiff_t> (start + hop));
	m_lastData = now;
    }

    // no data for a second clears the spectrum, as Wallpaper Engine does; so does switching the
    // wallpaper's audio off
    if (now - m_lastData > kSilenceAfter || !this->enabled) {
	std::fill (std::begin (rawBands), std::end (rawBands), 0.0f);
    }

    m_levels.step (rawBands, dt, m_microphone);
    this->publish (m_levels);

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
