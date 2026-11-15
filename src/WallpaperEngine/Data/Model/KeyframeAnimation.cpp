#include "KeyframeAnimation.h"

#include <map>
#include <ranges>

#include <algorithm>
#include <cmath>

#include "DynamicValue.h"

using namespace WallpaperEngine::Data::Model;

float KeyframeAnimation::duration () const {
    return this->fps > 0.0f && this->length > 0 ? static_cast<float> (this->length) / this->fps : 0.0f;
}

void KeyframeAnimation::prepare () {
    this->m_frames.clear ();

    for (auto& keys : this->channels) {
	std::erase_if (keys, [this] (const Keyframe& key) { return key.frame > this->length; });

	if (!this->wrapLoop || keys.empty () || keys.back ().frame >= this->length) {
	    continue;
	}

	// close the loop: the first key again at the end, its incoming handle the mirror image
	// of the first key's outgoing one so the curve passes through smoothly
	const Keyframe& first = keys.front ();
	Keyframe closing { .frame = this->length, .value = first.value };
	if (first.hasFront) {
	    closing.back = -first.front;
	}
	keys.push_back (closing);
    }
}

float KeyframeAnimation::solve (const Keyframe& from, const Keyframe& to, const int frame) {
    const auto t0 = static_cast<float> (from.frame);
    const auto t1 = static_cast<float> (to.frame);
    const auto target = static_cast<float> (frame);

    if (frame <= from.frame || to.step) {
	return from.value;
    }

    // Control points: the keys, and each key plus its handle. Handle x offsets are measured in
    // half segments; y offsets are plain value units.
    const float half = (t1 - t0) * 0.5f;
    const float x1 = t0 + half * from.front.x;
    const float x2 = t1 + half * to.back.x;
    const float y1 = from.value + from.front.y;
    const float y2 = to.value + to.back.y;

    const auto bezier = [] (const float s, const float p0, const float p1, const float p2, const float p3) {
	const float r = 1.0f - s;
	return r * r * r * p0 + 3.0f * r * r * s * p1 + 3.0f * r * s * s * p2 + s * s * s * p3;
    };

    // find the curve parameter whose x is the frame, by halving steps from 0
    float s = 0.0f;
    float step = 0.999f;
    for (int i = 0; i < 1000; i++) {
	const float x = bezier (s, t0, x1, x2, t1);
	if (std::abs (x - target) < 0.01f) {
	    break;
	}
	step *= 0.5f;
	s += x <= target ? step : -step;
    }
    s = std::clamp (s, 0.0f, 1.0f);

    return bezier (s, from.value, y1, y2, to.value);
}

float KeyframeAnimation::atFrame (const size_t channel, const int frame) const {
    const auto& keys = this->channels[channel];
    if (keys.empty ()) {
	return 0.0f;
    }
    if (frame <= keys.front ().frame) {
	return keys.front ().value;
    }
    if (frame >= keys.back ().frame) {
	return keys.back ().value;
    }

    if (this->m_frames.size () != this->channels.size ()) {
	this->m_frames.assign (this->channels.size (), {});
    }
    auto& cache = this->m_frames[channel];
    if (cache.empty ()) {
	// every whole frame between the first and the last key
	const int first = keys.front ().frame;
	cache.resize (static_cast<size_t> (keys.back ().frame - first + 1));
	size_t next = 1;
	for (int f = first; f <= keys.back ().frame; f++) {
	    while (next < keys.size () - 1 && keys[next].frame <= f) {
		next++;
	    }
	    cache[static_cast<size_t> (f - first)]
		= f >= keys.back ().frame ? keys.back ().value : solve (keys[next - 1], keys[next], f);
	}
    }
    return cache[static_cast<size_t> (frame - keys.front ().frame)];
}

glm::vec4 KeyframeAnimation::valueAt (const float position) const {
    // The curve is known per whole frame; between frames the value moves in a straight line
    const float frame = std::max (0.0f, position * this->fps);
    const int whole = static_cast<int> (std::floor (frame));
    const float fraction = frame - static_cast<float> (whole);

    glm::vec4 result (0.0f);
    for (size_t i = 0; i < this->channels.size () && i < 4; i++) {
	const float a = this->atFrame (i, whole);
	result[static_cast<int> (i)] = fraction > 0.0f ? a + (this->atFrame (i, whole + 1) - a) * fraction : a;
    }
    return result;
}

void KeyframeAnimation::advance (Playback& playback, float dt, const EventSink& sink) const {
    const float length = this->duration ();
    if (playback.paused || playback.finished || length <= 0.0f) {
	return;
    }
    if (this->mode == Mode::Single && playback.position >= length) {
	return;
    }
    if (playback.reversing) {
	dt = -dt;
    }

    const float before = playback.position;
    const float after = before + dt;

    // events between the old and the new position, the new end excluded going forwards
    const auto fire = [this, &sink] (const float low, const float high, const bool includeLow) {
	if (!sink) {
	    return;
	}
	for (const auto& event : this->events) {
	    if (includeLow ? (event.time >= low && event.time < high) : (event.time > low && event.time <= high)) {
		sink (event.name);
	    }
	}
    };
    if (dt > 0.0f) {
	fire (before, after, true);
    } else {
	fire (after, before, false);
    }

    playback.position = after;
    switch (this->mode) {
	case Mode::Loop:
	    if (after < 0.0f) {
		playback.position = std::fmod (after + length, length);
		fire (playback.position, length, false);
	    }
	    if (playback.position >= length) {
		playback.position = std::fmod (playback.position, length);
		fire (0.0f, playback.position, true);
	    }
	    break;
	case Mode::Mirror:
	    // turns round at each end, carrying the overshoot into the way back
	    if (!playback.reversing && after >= length) {
		playback.reversing = true;
		playback.position = length - std::fmod (after, length);
	    } else if (playback.reversing && after <= 0.0f) {
		playback.reversing = false;
		playback.position = -std::fmod (after, length);
	    }
	    break;
	case Mode::Single:
	    if (after >= length) {
		playback.finished = true;
		playback.position = length;
	    }
	    break;
    }
}

glm::vec4 KeyframeAnimation::evaluate (float seconds) const {
    Playback playback;
    // in steps short enough that a mirror animation turns at every end it passes
    const float step = std::max (this->duration () * 0.5f, 1e-3f);
    while (seconds > 0.0f) {
	const float dt = std::min (seconds, step);
	this->advance (playback, dt);
	seconds -= dt;
    }
    return this->valueAt (playback.position);
}

std::function<void (DynamicValue&, const std::string&)> AnimationRegistry::onEvent = {};

namespace {
using EventListener = std::function<void (DynamicValue&, const std::string&)>;
std::map<int, EventListener>& eventListeners () {
    static std::map<int, EventListener> listeners;
    return listeners;
}
} // namespace

std::function<void ()> AnimationRegistry::listen (EventListener listener) {
    static int next = 1;
    const int id = next++;
    eventListeners ().emplace (id, std::move (listener));
    return [id] { eventListeners ().erase (id); };
}

void AnimationRegistry::fire (DynamicValue& value, const std::string& name) {
    if (onEvent) {
	onEvent (value, name);
    }
    for (const auto& listener : eventListeners () | std::views::values) {
	listener (value, name);
    }
}

std::unordered_set<DynamicValue*>& AnimationRegistry::values () {
    static std::unordered_set<DynamicValue*> registry;
    return registry;
}

void AnimationRegistry::add (DynamicValue* value) { values ().insert (value); }

void AnimationRegistry::remove (DynamicValue* value) { values ().erase (value); }

void AnimationRegistry::tick (float seconds) {
    for (auto* value : values ()) {
	value->applyAnimation (seconds);
    }
}
