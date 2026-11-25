#include "PuppetRig.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <utility>

#include <glm/gtc/matrix_transform.hpp>

#include <nlohmann/json.hpp>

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
    for (size_t i = 0; i < model.bones.size (); i++) {
	this->m_base.push_back (PuppetAnimator::rest (model.bones[i]));
	if (auto physics = BonePhysics::parse (model.bones[i].constraints)) {
	    this->m_physics.push_back ({ .bone = static_cast<int> (i), .settings = *physics });
	}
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
    this->simulate (seconds);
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

namespace {
glm::vec3 vectorOf (const nlohmann::json& value, const glm::vec3& fallback) {
    if (!value.is_string ()) {
	return fallback;
    }
    glm::vec3 out = fallback;
    if (std::sscanf (value.get<std::string> ().c_str (), "%f %f %f", &out.x, &out.y, &out.z) < 2) {
	return fallback;
    }
    return out;
}

float numberOf (const nlohmann::json& object, const char* name, const float fallback) {
    const auto found = object.find (name);
    return found != object.end () && found->is_number () ? found->get<float> () : fallback;
}

bool flagOf (const nlohmann::json& object, const char* name, const bool fallback = false) {
    const auto found = object.find (name);
    return found != object.end () && found->is_boolean () ? found->get<bool> () : fallback;
}

/** How hard gravity pulls, in model units a second squared, for a bone of mass 100 (inferred) */
constexpr float Gravity = 400.0f;
/** Steps the motion is worked out in, a second: small enough to stay steady at any stiffness */
constexpr double StepsPerSecond = 240.0;
} // namespace

std::optional<BonePhysics> BonePhysics::parse (const std::string& json) {
    if (json.empty () || json.front () != '{') {
	return std::nullopt;
    }
    const auto object = nlohmann::json::parse (json, nullptr, false);
    if (!object.is_object ()) {
	return std::nullopt;
    }
    BonePhysics out;
    // a bone moves on its own when it swings or gives way, as a spring ("se") or held stiff ("re")
    const bool moving = flagOf (object, "se") || flagOf (object, "re");
    out.rotation = moving && flagOf (object, "r");
    out.translation = moving && flagOf (object, "t");
    if (!out.rotation && !out.translation) {
	return std::nullopt;
    }
    out.rotationStiffness = numberOf (object, "rs", 0.0f);
    out.rotationFriction = numberOf (object, "rf", 0.0f);
    out.rotationInertia = numberOf (object, "ri", 0.0f);
    out.translationStiffness = numberOf (object, "ts", 0.0f);
    out.translationFriction = numberOf (object, "tf", 0.0f);
    out.translationInertia = numberOf (object, "ti", 0.0f);
    out.gravity = flagOf (object, "ge");
    if (const auto found = object.find ("gd"); found != object.end ()) {
	out.gravityDirection = vectorOf (*found, out.gravityDirection);
    }
    out.mass = numberOf (object, "m", 100.0f);
    if (const auto found = object.find ("tp"); found != object.end ()) {
	out.tip = vectorOf (*found, out.tip);
    }
    out.tip *= numberOf (object, "tm", 100.0f) / 100.0f;
    out.limitAngles = flagOf (object, "la");
    if (const auto found = object.find ("lamin"); found != object.end ()) {
	out.angleMin = vectorOf (*found, out.angleMin);
    }
    if (const auto found = object.find ("lamax"); found != object.end ()) {
	out.angleMax = vectorOf (*found, out.angleMax);
    }
    out.limitTranslation = flagOf (object, "lt");
    out.translationMax = numberOf (object, "ltmax", out.translationMax);
    out.translationAxes = { flagOf (object, "tax", true), flagOf (object, "tay", true), flagOf (object, "taz", true) };
    return out;
}

void PuppetRig::simulate (const double seconds) {
    if (this->m_physics.empty () || seconds <= 0.0) {
	return;
    }
    auto& skeleton = this->m_skeleton;
    const auto& bones = this->m_model.bones;
    // a long pause (a skipped frame, the wallpaper held) is not played out
    const double span = std::min (seconds, 0.1);
    const int steps = std::max (1, static_cast<int> (std::ceil (span * StepsPerSecond)));
    const auto h = static_cast<float> (span / steps);

    bool moved = false;
    for (auto& motion : this->m_physics) {
	const int i = motion.bone;
	if (i < 0 || static_cast<size_t> (i) >= skeleton.world.size ()) {
	    continue;
	}
	const BonePhysics& settings = motion.settings;
	// where the animations (and the bones above, already moved) put it
	const int parent = bones[i].parent;
	const glm::mat4 parentWorld = parent >= 0 && parent < i ? skeleton.world[parent] : glm::mat4 (1.0f);
	glm::mat4 world = parentWorld * PuppetAnimator::matrix (skeleton.local[i]);
	const glm::vec3 joint = glm::vec3 (world[3]);
	const glm::vec3 pull = settings.gravity
	    ? glm::normalize (settings.gravityDirection + glm::vec3 (1e-9f)) * Gravity * settings.mass / 100.0f
	    : glm::vec3 (0.0f);

	if (!motion.started) {
	    motion.started = true;
	    motion.tip = glm::vec3 (world * glm::vec4 (settings.tip, 1.0f));
	    motion.tipSpeed = glm::vec3 (0.0f);
	    motion.shift = glm::vec3 (0.0f);
	    motion.shiftSpeed = glm::vec3 (0.0f);
	    motion.joint = joint;
	    motion.jointSpeed = glm::vec3 (0.0f);
	}
	// how the joint itself was moved by the animations: what a bone that gives way lags behind
	const glm::vec3 jointSpeed = (joint - motion.joint) / static_cast<float> (span);
	const glm::vec3 jointPush = (jointSpeed - motion.jointSpeed) / static_cast<float> (span);
	motion.joint = joint;
	motion.jointSpeed = jointSpeed;

	if (settings.translation) {
	    const float stiffness = std::max (settings.translationStiffness, 0.0f);
	    const float friction = std::clamp (settings.translationFriction, 0.0f, 100.0f) / 100.0f * 20.0f;
	    const float inertia = std::clamp (1.0f - settings.translationInertia / 100.0f, 0.0f, 2.0f);
	    for (int step = 0; step < steps; step++) {
		const glm::vec3 force
		    = -stiffness * motion.shift - friction * motion.shiftSpeed + pull - jointPush * inertia;
		motion.shiftSpeed += force * h;
		motion.shift += motion.shiftSpeed * h;
		motion.shift *= glm::vec3 (settings.translationAxes);
		motion.shiftSpeed *= glm::vec3 (settings.translationAxes);
		if (settings.limitTranslation && glm::length (motion.shift) > settings.translationMax) {
		    motion.shift = glm::normalize (motion.shift) * settings.translationMax;
		    motion.shiftSpeed = glm::vec3 (0.0f);
		}
	    }
	    world = glm::translate (glm::mat4 (1.0f), motion.shift) * world;
	}

	if (settings.rotation) {
	    const glm::vec3 pivot = glm::vec3 (world[3]);
	    const glm::vec3 target = glm::vec3 (world * glm::vec4 (settings.tip, 1.0f));
	    const float length = glm::length (target - pivot);
	    if (length > 1e-3f) {
		const float stiffness = std::max (std::abs (settings.rotationStiffness), 1.0f)
		    * std::clamp (1.0f - settings.rotationInertia / 100.0f, 0.1f, 2.0f);
		const float friction = std::clamp (settings.rotationFriction, 0.0f, 100.0f) / 100.0f * 20.0f;
		for (int step = 0; step < steps; step++) {
		    const glm::vec3 force = stiffness * (target - motion.tip) - friction * motion.tipSpeed + pull;
		    motion.tipSpeed += force * h;
		    motion.tip += motion.tipSpeed * h;
		    // the end stays as far from the joint as the bone is long; the swing stays flat
		    glm::vec3 arm = motion.tip - pivot;
		    arm.z = target.z - pivot.z;
		    motion.tip = pivot + (glm::length (arm) > 1e-6f ? glm::normalize (arm) * length : target - pivot);
		}
		const glm::vec2 from = glm::vec2 (target - pivot);
		const glm::vec2 to = glm::vec2 (motion.tip - pivot);
		float turn = std::atan2 (from.x * to.y - from.y * to.x, glm::dot (from, to));
		if (settings.limitAngles) {
		    const float clamped = std::clamp (turn, settings.angleMin.z, settings.angleMax.z);
		    if (clamped != turn) {
			turn = clamped;
			// held at the limit: the end goes no further
			const float c = std::cos (turn), s = std::sin (turn);
			motion.tip
			    = pivot + glm::vec3 (from.x * c - from.y * s, from.x * s + from.y * c, target.z - pivot.z);
			motion.tipSpeed = glm::vec3 (0.0f);
		    }
		}
		world = glm::translate (glm::mat4 (1.0f), pivot)
		    * glm::rotate (glm::mat4 (1.0f), turn, glm::vec3 (0, 0, 1))
		    * glm::translate (glm::mat4 (1.0f), -pivot) * world;
	    }
	}

	// back into the bone's pose in its parent, so the bones below follow
	PuppetAnimator::Pose pose = PuppetAnimator::decompose (glm::inverse (parentWorld) * world);
	skeleton.local[i] = pose;
	skeleton.world[i] = world;
	for (size_t child = static_cast<size_t> (i) + 1; child < bones.size (); child++) {
	    const int above = bones[child].parent;
	    if (above >= 0 && static_cast<size_t> (above) < child) {
		skeleton.world[child] = skeleton.world[above] * PuppetAnimator::matrix (skeleton.local[child]);
	    }
	}
	moved = true;
    }
    if (moved) {
	skeleton = PuppetAnimator::compose (this->m_model, std::move (skeleton.local));
    }
}

void PuppetRig::impulse (const int bone, const glm::vec3& push, const glm::vec3& turn) {
    for (auto& motion : this->m_physics) {
	if (bone >= 0 && motion.bone != bone) {
	    continue;
	}
	motion.tipSpeed += push + glm::cross (turn, motion.tip - motion.joint);
	motion.shiftSpeed += push;
    }
}

void PuppetRig::resetPhysics (const int bone) {
    for (auto& motion : this->m_physics) {
	if (bone < 0 || motion.bone == bone) {
	    motion.started = false;
	}
    }
}

int PuppetRig::hitBone (const glm::vec2& point) {
    const auto& palette = this->skeleton ().palette;
    int found = -1;
    for (size_t i = 0; i < this->m_model.bones.size () && i < palette.size (); i++) {
	const auto& bone = this->m_model.bones[i];
	if (!bone.hasHitBox) {
	    continue;
	}
	// the box moves with the bone, from where it is in the model as stored
	const glm::vec4 local = glm::inverse (palette[i] * bone.hitBox) * glm::vec4 (point, 0.0f, 1.0f);
	if (std::abs (local.x) <= bone.hitBoxSize.x / 2.0f && std::abs (local.y) <= bone.hitBoxSize.y / 2.0f) {
	    // later bones lie over earlier ones
	    found = static_cast<int> (i);
	}
    }
    return found;
}
