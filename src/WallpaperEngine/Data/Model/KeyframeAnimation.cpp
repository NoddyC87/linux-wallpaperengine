#include "KeyframeAnimation.h"

#include <algorithm>
#include <cmath>

#include "DynamicValue.h"

using namespace WallpaperEngine::Data::Model;

glm::vec4 KeyframeAnimation::evaluate (float seconds) const {
    float frame = seconds * (this->fps > 0.0f ? this->fps : 30.0f);

    if (this->length > 0.0f) {
	switch (this->mode) {
	    case Mode::Loop: frame = std::fmod (frame, this->length); break;
	    case Mode::Mirror: {
		const float cycle = std::fmod (frame, this->length * 2.0f);
		frame = cycle <= this->length ? cycle : this->length * 2.0f - cycle;
		break;
	    }
	    case Mode::Single: frame = std::min (frame, this->length); break;
	}
    }

    glm::vec4 result (0.0f);

    for (size_t i = 0; i < this->channels.size () && i < 4; i++) {
	result[static_cast<int> (i)] = this->evaluateChannel (this->channels[i], frame);
    }

    return result;
}

float KeyframeAnimation::evaluateChannel (const std::vector<Keyframe>& keys, float frame) const {
    if (keys.empty ()) {
	return 0.0f;
    }
    if (keys.size () == 1) {
	return keys.front ().value;
    }

    const Keyframe* from = nullptr;
    const Keyframe* to = nullptr;
    float start = 0.0f;
    float end = 0.0f;

    if (frame < keys.front ().frame) {
	// before the first key: wrap from the last one if the loop wraps, otherwise hold
	if (!(this->wrapLoop && this->mode == Mode::Loop && this->length > 0.0f)) {
	    return keys.front ().value;
	}
	from = &keys.back ();
	to = &keys.front ();
	start = keys.back ().frame - this->length;
	end = keys.front ().frame;
    } else if (frame >= keys.back ().frame) {
	// after the last key: wrap into the first one at the end of the loop, otherwise hold
	if (!(this->wrapLoop && this->mode == Mode::Loop && this->length > keys.back ().frame)) {
	    return keys.back ().value;
	}
	from = &keys.back ();
	to = &keys.front ();
	start = keys.back ().frame;
	end = keys.front ().frame + this->length;
    } else {
	const auto next = std::upper_bound (keys.begin (), keys.end (), frame,
					    [] (float f, const Keyframe& k) { return f < k.frame; });
	to = &*next;
	from = &*(next - 1);
	start = from->frame;
	end = to->frame;
    }

    if (end <= start) {
	return to->value;
    }

    float t = std::clamp ((frame - start) / (end - start), 0.0f, 1.0f);

    if (from->eased || to->eased) {
	t = t * t * (3.0f - 2.0f * t);
    }

    return from->value + (to->value - from->value) * t;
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
