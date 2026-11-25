#include "PuppetRig.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <utility>

#include "WallpaperEngine/Data/Model/UserSetting.h"

using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::Data::Parsers;
using WallpaperEngine::Data::Model::DynamicValue;
using WallpaperEngine::Data::Model::ImageAnimationLayer;
using WallpaperEngine::Data::Model::ImageAnimationLayerUniquePtr;

namespace {
constexpr auto FromScript = DynamicValue::UpdateSource::Script;

DynamicValue* valueOf (const WallpaperEngine::Data::Model::UserSettingUniquePtr& setting) {
    return setting != nullptr ? setting->value.get () : nullptr;
}

/** How many of the places `at + k * period` lie after `from` and up to `to` */
int passes (const double at, const double period, const double from, const double to) {
    if (period <= 0.0) {
	return from < at && at <= to ? 1 : 0;
    }
    return static_cast<int> (std::floor ((to - at) / period) - std::floor ((from - at) / period));
}
} // namespace

uint64_t PuppetRig::Layer::animation () const {
    const DynamicValue* value = this->source != nullptr ? valueOf (this->source->animation) : nullptr;
    return value != nullptr ? static_cast<uint64_t> (std::max (value->getInt (), 0)) : this->m_animation;
}

float PuppetRig::Layer::rate () const {
    const DynamicValue* value = this->source != nullptr ? valueOf (this->source->rate) : nullptr;
    return value != nullptr ? value->getFloat () : this->m_rate;
}

float PuppetRig::Layer::blend () const {
    const DynamicValue* value = this->source != nullptr ? valueOf (this->source->blend) : nullptr;
    return value != nullptr ? value->getFloat () : this->m_blend;
}

bool PuppetRig::Layer::visible () const {
    const DynamicValue* value = this->source != nullptr ? valueOf (this->source->visible) : nullptr;
    return value != nullptr ? value->getBool () : this->m_visible;
}

void PuppetRig::Layer::setAnimation (const uint64_t animation) {
    if (DynamicValue* value = this->source != nullptr ? valueOf (this->source->animation) : nullptr) {
	value->update (static_cast<int> (animation), FromScript);
    }
    this->m_animation = animation;
}

void PuppetRig::Layer::setRate (const float rate) {
    if (DynamicValue* value = this->source != nullptr ? valueOf (this->source->rate) : nullptr) {
	value->update (rate, FromScript);
    }
    this->m_rate = rate;
}

void PuppetRig::Layer::setBlend (const float blend) {
    if (DynamicValue* value = this->source != nullptr ? valueOf (this->source->blend) : nullptr) {
	value->update (blend, FromScript);
    }
    this->m_blend = blend;
}

void PuppetRig::Layer::setVisible (const bool visible) {
    if (DynamicValue* value = this->source != nullptr ? valueOf (this->source->visible) : nullptr) {
	value->update (visible, FromScript);
    }
    this->m_visible = visible;
}

PuppetRig::PuppetRig (const MdlFile& model, const std::vector<ImageAnimationLayerUniquePtr>& layers) : m_model (model) {
    this->m_base.reserve (model.bones.size ());
    for (const auto& bone : model.bones) {
	this->m_base.push_back (PuppetAnimator::rest (bone));
    }
    for (const auto& source : layers) {
	if (source == nullptr) {
	    continue;
	}
	Layer layer;
	layer.serial = this->m_nextSerial++;
	layer.source = source.get ();
	layer.name = source->name;
	layer.additive = source->additive;
	layer.blendIn = source->blendIn;
	layer.blendOut = source->blendOut;
	layer.blendTime = source->blendTime;
	this->m_layers.push_back (std::move (layer));
    }
}

const MdlAnimation* PuppetRig::animationOf (const Layer& layer) const {
    const uint64_t id = layer.animation ();
    const auto found = std::ranges::find_if (this->m_model.animations, [id] (const MdlAnimation& animation) {
	return animation.id == id;
    });
    return found != this->m_model.animations.end () ? &*found : nullptr;
}

const MdlAnimation* PuppetRig::findAnimation (const std::string& nameOrId) const {
    for (const auto& animation : this->m_model.animations) {
	if (animation.name == nameOrId) {
	    return &animation;
	}
    }
    if (!nameOrId.empty () && std::ranges::all_of (nameOrId, [] (const char c) {
	    return std::isdigit (static_cast<unsigned char> (c)) != 0;
	})) {
	const uint64_t id = std::stoull (nameOrId);
	for (const auto& animation : this->m_model.animations) {
	    if (animation.id == id) {
		return &animation;
	    }
	}
    }
    return nullptr;
}

double PuppetRig::duration (const Layer& layer) const {
    const MdlAnimation* animation = this->animationOf (layer);
    return animation != nullptr && animation->fps > 0.0f ? animation->frames / static_cast<double> (animation->fps)
							 : 0.0;
}

double PuppetRig::frame (const Layer& layer) const {
    const MdlAnimation* animation = this->animationOf (layer);
    return animation != nullptr ? PuppetAnimator::frameAt (*animation, layer.time) : 0.0;
}

void PuppetRig::setFrame (Layer& layer, const double frame) {
    const MdlAnimation* animation = this->animationOf (layer);
    if (animation == nullptr || animation->fps <= 0.0f) {
	return;
    }
    layer.time = std::clamp (frame, 0.0, static_cast<double> (animation->frames)) / animation->fps;
    // events at the frame it was put on are not passed again
    layer.m_started = true;
    this->m_solved = false;
}

float PuppetRig::weight (Layer& layer) const {
    float weight = layer.blend ();
    const double length = this->duration (layer);
    if ((!layer.blendIn && !layer.blendOut) || length <= 0.0) {
	return weight;
    }
    const MdlAnimation* animation = this->animationOf (layer);
    const double elapsed = PuppetAnimator::frameAt (*animation, layer.time) / animation->fps;
    const double fade = std::min (static_cast<double> (layer.blendTime), length * 0.5);
    if (layer.blendIn) {
	const double ratio = fade > 1.19e-7 ? std::min (1.0, elapsed / fade) : 1.0;
	weight *= static_cast<float> (ratio);
	if (ratio >= 1.0) {
	    // faded in once; a loop does not fade in again
	    layer.blendIn = false;
	}
    }
    if (layer.blendOut) {
	const double ratio = fade > 1.19e-7 ? std::min (1.0, (length - elapsed) / fade) : 1.0;
	weight *= static_cast<float> (std::max (ratio, 0.0));
    }
    return weight;
}

void PuppetRig::step (const double seconds) {
    std::vector<int> finished;
    for (auto& layer : this->m_layers) {
	const MdlAnimation* animation = this->animationOf (layer);
	if (animation == nullptr || !layer.visible () || animation->fps <= 0.0f || animation->frames == 0) {
	    continue;
	}
	const double frames = animation->frames;
	// frames counted on and on, without wrapping
	const double from = layer.m_started ? layer.time * animation->fps : -1e-6;
	if (layer.playing) {
	    layer.time += seconds * layer.rate ();
	}
	if (layer.time < 0.0) {
	    layer.time = 0.0;
	}
	layer.m_started = true;
	double to = layer.time * animation->fps;

	const bool once = animation->mode == "single" || layer.single;
	if (once && to >= frames) {
	    to = frames;
	    layer.time = frames / animation->fps;
	}
	if (to <= from) {
	    continue;
	}

	// events between where it was and where it is now
	const double period = once ? 0.0 : (animation->mode == "mirror" ? frames * 2.0 : frames);
	for (const auto& [at, name] : animation->events) {
	    int count = passes (at, period, from, to);
	    if (animation->mode == "mirror" && !once && at > 0 && at < frames) {
		// passed again on the way back
		count += passes (frames * 2.0 - at, period, from, to);
	    }
	    if (count > 0) {
		this->m_events.push_back ({ Event::Kind::Animation, layer.serial, name, static_cast<double> (at) });
	    }
	}

	// the end: once for a single play, at the end of every pass for the others
	const bool ended = once ? from < frames && to >= frames : passes (0.0, period, std::max (from, 0.0), to) > 0;
	if (ended) {
	    this->m_events.push_back ({ Event::Kind::Ended, layer.serial, layer.name, frames });
	    if (once) {
		layer.playing = false;
		if (layer.single) {
		    finished.push_back (layer.serial);
		}
	    }
	}
    }
    for (const int serial : finished) {
	this->destroy (serial);
    }
    this->solve ();
}

void PuppetRig::solve () {
    std::vector<PuppetLayer> layers;
    layers.reserve (this->m_layers.size ());
    for (auto& layer : this->m_layers) {
	layers.push_back (
	    { .animation = layer.animation (),
	      .blend = this->weight (layer),
	      .additive = layer.additive,
	      .visible = layer.visible (),
	      .time = layer.time }
	);
    }
    this->m_skeleton = PuppetAnimator::solve (this->m_model, layers, &this->m_base);
    this->m_solved = true;
}

const PuppetAnimator::Skeleton& PuppetRig::skeleton () {
    if (!this->m_solved) {
	this->solve ();
    }
    return this->m_skeleton;
}

std::vector<PuppetRig::Event> PuppetRig::takeEvents () { return std::exchange (this->m_events, {}); }

PuppetRig::Layer* PuppetRig::find (const int serial) {
    const auto found
	= std::ranges::find_if (this->m_layers, [serial] (const Layer& layer) { return layer.serial == serial; });
    return found != this->m_layers.end () ? &*found : nullptr;
}

PuppetRig::Layer* PuppetRig::findNamed (const std::string& name) {
    for (auto& layer : this->m_layers) {
	if (layer.name == name) {
	    return &layer;
	}
    }
    for (auto& layer : this->m_layers) {
	if (const MdlAnimation* animation = this->animationOf (layer);
	    animation != nullptr && animation->name == name) {
	    return &layer;
	}
    }
    return nullptr;
}

PuppetRig::Layer* PuppetRig::create (const Config& config) {
    Layer layer;
    layer.serial = this->m_nextSerial++;
    layer.name = config.name;
    layer.m_animation = config.animation;
    layer.m_rate = config.rate;
    layer.m_blend = config.blend;
    layer.m_visible = config.visible;
    layer.additive = config.additive;
    layer.blendIn = config.blendIn;
    layer.blendOut = config.blendOut;
    layer.blendTime = config.blendTime;
    layer.single = config.single;

    size_t at = this->m_layers.size ();
    if (config.autosort) {
	// after the layers that replace, before the ones that add
	while (at > 0 && this->m_layers[at - 1].additive) {
	    at--;
	}
    } else if (config.index.has_value ()) {
	at = std::min (*config.index, this->m_layers.size ());
    }
    const auto inserted = this->m_layers.insert (this->m_layers.begin () + static_cast<std::ptrdiff_t> (at), layer);
    this->m_solved = false;
    return &*inserted;
}

bool PuppetRig::destroy (const int serial) {
    const auto removed
	= std::erase_if (this->m_layers, [serial] (const Layer& layer) { return layer.serial == serial; });
    this->m_solved = false;
    return removed > 0;
}

int PuppetRig::bone (const std::string& nameOrIndex) const {
    for (size_t i = 0; i < this->m_model.bones.size (); i++) {
	if (this->m_model.bones[i].name == nameOrIndex) {
	    return static_cast<int> (i);
	}
    }
    if (!nameOrIndex.empty () && std::ranges::all_of (nameOrIndex, [] (const char c) {
	    return std::isdigit (static_cast<unsigned char> (c)) != 0;
	})) {
	const auto index = std::stoul (nameOrIndex);
	if (index < this->m_model.bones.size ()) {
	    return static_cast<int> (index);
	}
    }
    return -1;
}

void PuppetRig::setLocalPose (const int bone, const PuppetAnimator::Pose& pose) {
    if (bone < 0 || static_cast<size_t> (bone) >= this->m_base.size ()) {
	return;
    }
    this->m_base[bone] = pose;
    this->m_solved = false;
}

void PuppetRig::setWorldTransform (const int bone, const glm::mat4& transform) {
    if (bone < 0 || static_cast<size_t> (bone) >= this->m_base.size ()) {
	return;
    }
    const int parent = this->m_model.bones[bone].parent;
    const auto& world = this->skeleton ().world;
    const glm::mat4 inParent = parent >= 0 && parent < bone ? glm::inverse (world[parent]) * transform : transform;
    this->setLocalPose (bone, PuppetAnimator::decompose (inParent));
}
