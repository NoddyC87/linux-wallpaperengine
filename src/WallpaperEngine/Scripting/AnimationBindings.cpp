// What scripts see of the animation layers of puppets and 3D models, and of their bones.
#include "SceneBindings.h"

#include <cmath>

#include <glm/gtc/matrix_transform.hpp>

#include "WallpaperEngine/Data/Model/Object.h"
#include "WallpaperEngine/Render/CObject.h"
#include "WallpaperEngine/Render/Objects/CImage.h"
#include "WallpaperEngine/Render/Objects/CModel.h"
#include "WallpaperEngine/Render/Objects/CText.h"
#include "WallpaperEngine/Render/PuppetRig.h"
#include "WallpaperEngine/Render/Wallpapers/CScene.h"

using namespace WallpaperEngine::Scripting;
using WallpaperEngine::Render::PuppetAnimator;
using WallpaperEngine::Render::PuppetRig;

namespace {
using Arguments = std::vector<ScriptValue>;

ScriptValue nothing () { return std::monostate (); }

/** A member of an object a script passed, when there is one */
const nlohmann::json* member (const ScriptValue& value, const char* name) {
    const auto* json = std::get_if<nlohmann::json> (&value);
    if (json == nullptr || !json->is_object ()) {
	return nullptr;
    }
    const auto found = json->find (name);
    return found != json->end () && !found->is_null () ? &*found : nullptr;
}

/** An animation a script names: by its name, or its id as a number or text */
const WallpaperEngine::Data::Parsers::MdlAnimation* animationNamed (const PuppetRig& rig, const ScriptValue& value) {
    if (const auto* number = std::get_if<double> (&value)) {
	return rig.findAnimation (std::to_string (static_cast<uint64_t> (std::max (*number, 0.0))));
    }
    if (const auto* json = std::get_if<nlohmann::json> (&value); json != nullptr && json->is_number ()) {
	return rig.findAnimation (std::to_string (json->get<uint64_t> ()));
    }
    return rig.findAnimation (toText (value));
}

/** A layer's settings from the object a script passed (`createAnimationLayer`, `playSingleAnimation`) */
void readConfig (PuppetRig::Config& config, const ScriptValue& value) {
    const auto number = [&value] (const char* name, float& out) {
	if (const auto* found = member (value, name); found != nullptr && found->is_number ()) {
	    out = found->get<float> ();
	}
    };
    const auto flag = [&value] (const char* name, bool& out) {
	if (const auto* found = member (value, name); found != nullptr && found->is_boolean ()) {
	    out = found->get<bool> ();
	}
    };
    number ("rate", config.rate);
    number ("blend", config.blend);
    number ("blendtime", config.blendTime);
    flag ("visible", config.visible);
    flag ("additive", config.additive);
    flag ("blendin", config.blendIn);
    flag ("blendout", config.blendOut);
    flag ("autosort", config.autosort);
    if (const auto* found = member (value, "name"); found != nullptr && found->is_string ()) {
	config.name = found->get<std::string> ();
    }
    if (const auto* found = member (value, "index"); found != nullptr && found->is_number ()) {
	config.index = static_cast<size_t> (std::max (found->get<double> (), 0.0));
    }
}
} // namespace

PuppetRig* SceneBindings::rigOf (const int objectId) const {
    auto* object = const_cast<Render::CObject*> (this->m_scene.getObject (objectId));
    if (object == nullptr) {
	return nullptr;
    }
    if (object->is<Render::Objects::CModel> ()) {
	return object->as<Render::Objects::CModel> ()->getRig ();
    }
    const Render::Objects::CImage* image = this->imageOf (objectId);
    return image != nullptr ? image->getPuppetRig () : nullptr;
}

int SceneBindings::animationLayerTarget (const int layer, const int objectId, const int serial) {
    if (const auto it = this->m_animationLayers.find ({ objectId, serial });
	it != this->m_animationLayers.end () && this->m_engine->getTarget (it->second) != nullptr) {
	return it->second;
    }
    // the layer is looked up on every use: it may be gone (a single play that ended, or destroyed)
    const auto find = [this, objectId, serial] () -> std::pair<PuppetRig*, PuppetRig::Layer*> {
	PuppetRig* rig = this->rigOf (objectId);
	return { rig, rig != nullptr ? rig->find (serial) : nullptr };
    };
    const auto animation = [find] () -> const Data::Parsers::MdlAnimation* {
	const auto [rig, found] = find ();
	return found != nullptr ? rig->animationOf (*found) : nullptr;
    };

    auto target = std::make_unique<ScriptTarget> ("animationlayer");
    const ScriptTarget* layerTarget = this->m_engine->getTarget (layer);
    target->label = layerTarget != nullptr ? layerTarget->label : std::string ();
    target->layer = layer;

    target->property (
	"name",
	[find] () -> ScriptValue {
	    const auto found = find ().second;
	    return found != nullptr ? ScriptValue (found->name) : nothing ();
	},
	[find] (const ScriptValue& value) {
	    if (auto* found = find ().second) {
		found->name = toText (value);
	    }
	}
    );
    target->property ("fps", [animation] () -> ScriptValue {
	const auto* found = animation ();
	return found != nullptr ? static_cast<double> (found->fps) : 0.0;
    });
    target->property ("frameCount", [animation] () -> ScriptValue {
	const auto* found = animation ();
	return found != nullptr ? static_cast<double> (found->frames) : 0.0;
    });
    target->property ("duration", [find] () -> ScriptValue {
	const auto [rig, found] = find ();
	return found != nullptr ? rig->duration (*found) : 0.0;
    });
    const auto number = [&target, find] (const char* name, auto get, auto set) {
	target->property (
	    name,
	    [find, get] () -> ScriptValue {
		const auto found = find ().second;
		return found != nullptr ? ScriptValue (static_cast<double> (get (*found))) : nothing ();
	    },
	    [find, set] (const ScriptValue& value) {
		if (auto* found = find ().second; found != nullptr && isDefined (value)) {
		    set (*found, static_cast<float> (toNumber (value)));
		}
	    }
	);
    };
    number (
	"rate", [] (const PuppetRig::Layer& l) { return l.rate (); },
	[] (PuppetRig::Layer& l, float v) { l.setRate (v); }
    );
    number (
	"blend", [] (const PuppetRig::Layer& l) { return l.blend (); },
	[] (PuppetRig::Layer& l, float v) { l.setBlend (v); }
    );
    number (
	"blendtime", [] (const PuppetRig::Layer& l) { return l.blendTime; },
	[] (PuppetRig::Layer& l, float v) { l.blendTime = std::max (v, 0.0f); }
    );
    const auto flag = [&target, find] (const char* name, auto get, auto set) {
	target->property (
	    name,
	    [find, get] () -> ScriptValue {
		const auto found = find ().second;
		return found != nullptr ? ScriptValue (get (*found)) : nothing ();
	    },
	    [find, set] (const ScriptValue& value) {
		if (auto* found = find ().second; found != nullptr && isDefined (value)) {
		    set (*found, toBool (value));
		}
	    }
	);
    };
    flag (
	"visible", [] (const PuppetRig::Layer& l) { return l.visible (); },
	[] (PuppetRig::Layer& l, bool v) { l.setVisible (v); }
    );
    flag (
	"additive", [] (const PuppetRig::Layer& l) { return l.additive; },
	[] (PuppetRig::Layer& l, bool v) { l.additive = v; }
    );
    flag (
	"blendin", [] (const PuppetRig::Layer& l) { return l.blendIn; },
	[] (PuppetRig::Layer& l, bool v) { l.blendIn = v; }
    );
    flag (
	"blendout", [] (const PuppetRig::Layer& l) { return l.blendOut; },
	[] (PuppetRig::Layer& l, bool v) { l.blendOut = v; }
    );

    target->method ("play", [find] (const Arguments&) -> ScriptValue {
	if (auto [rig, found] = find (); found != nullptr) {
	    // a single play that reached its end starts again
	    const auto* animation = rig->animationOf (*found);
	    if (!found->playing && animation != nullptr && rig->frame (*found) >= animation->frames) {
		rig->setFrame (*found, 0.0);
	    }
	    found->playing = true;
	}
	return nothing ();
    });
    target->method ("pause", [find] (const Arguments&) -> ScriptValue {
	if (auto* found = find ().second) {
	    found->playing = false;
	}
	return nothing ();
    });
    target->method ("stop", [find] (const Arguments&) -> ScriptValue {
	if (auto [rig, found] = find (); found != nullptr) {
	    found->playing = false;
	    rig->setFrame (*found, 0.0);
	}
	return nothing ();
    });
    target->method ("isPlaying", [find] (const Arguments&) -> ScriptValue {
	const auto found = find ().second;
	return found != nullptr && found->playing;
    });
    target->method ("getFrame", [find] (const Arguments&) -> ScriptValue {
	const auto [rig, found] = find ();
	return found != nullptr ? rig->frame (*found) : 0.0;
    });
    target->method ("setFrame", [find] (const Arguments& arguments) -> ScriptValue {
	if (auto [rig, found] = find (); found != nullptr && !arguments.empty ()) {
	    rig->setFrame (*found, toNumber (arguments[0]));
	}
	return nothing ();
    });
    target->method ("addEndedCallback", [this, objectId, serial] (const Arguments& arguments) -> ScriptValue {
	if (!arguments.empty ()) {
	    if (const auto* callback = std::get_if<ScriptCallback> (&arguments[0])) {
		this->m_animationEnded[{ objectId, serial }].push_back (callback->id);
	    }
	}
	return nothing ();
    });

    const int handle = this->m_engine->addTarget (std::move (target));
    this->m_animationLayers[{ objectId, serial }] = handle;
    return handle;
}

void SceneBindings::bindAnimationLayers (ScriptTarget& target, const int handle, const int objectId) {
    // the layer of the rig a script means: by a layer object, a name or an index
    const auto pick = [this, objectId] (PuppetRig& rig, const ScriptValue& value) -> PuppetRig::Layer* {
	if (const auto* reference = std::get_if<ScriptObjectRef> (&value)) {
	    for (const auto& [key, layerHandle] : this->m_animationLayers) {
		if (layerHandle == reference->handle && key.first == objectId) {
		    return rig.find (key.second);
		}
	    }
	    return nullptr;
	}
	if (const auto* number = std::get_if<double> (&value)) {
	    const auto index = static_cast<size_t> (std::max (*number, 0.0));
	    return index < rig.layers ().size () ? &rig.layers ()[index] : nullptr;
	}
	return rig.findNamed (toText (value));
    };
    const auto make = [this, handle, objectId] (const Arguments& arguments, const bool single) -> ScriptValue {
	PuppetRig* rig = this->rigOf (objectId);
	if (rig == nullptr || arguments.empty ()) {
	    return nullptr;
	}
	// an animation's name, or an object naming it with the layer's settings
	const ScriptValue* named = &arguments[0];
	ScriptValue fromObject;
	if (const auto* animation = member (arguments[0], "animation")) {
	    fromObject = animation->is_string () ? ScriptValue (animation->get<std::string> ())
						 : ScriptValue (animation->get<double> ());
	    named = &fromObject;
	}
	const auto* animation = animationNamed (*rig, *named);
	if (animation == nullptr) {
	    return nullptr;
	}
	PuppetRig::Config config;
	config.animation = animation->id;
	config.name = animation->name;
	config.single = single;
	// a single play goes before the layers that add on top, unless told otherwise
	config.autosort = single;
	readConfig (config, arguments[0]);
	if (arguments.size () > 1) {
	    readConfig (config, arguments[1]);
	}
	const PuppetRig::Layer* layer = rig->create (config);
	return ScriptObjectRef { this->animationLayerTarget (handle, objectId, layer->serial) };
    };

    target.method ("getAnimationLayerCount", [this, objectId] (const Arguments&) -> ScriptValue {
	const PuppetRig* rig = this->rigOf (objectId);
	return static_cast<double> (rig != nullptr ? const_cast<PuppetRig*> (rig)->layers ().size () : 0);
    });
    target.method ("getAnimationLayer", [this, handle, objectId, pick] (const Arguments& arguments) -> ScriptValue {
	PuppetRig* rig = this->rigOf (objectId);
	const PuppetRig::Layer* layer = rig != nullptr && !arguments.empty () ? pick (*rig, arguments[0]) : nullptr;
	if (layer == nullptr) {
	    return nullptr;
	}
	return ScriptObjectRef { this->animationLayerTarget (handle, objectId, layer->serial) };
    });
    target.method ("createAnimationLayer", [make] (const Arguments& arguments) { return make (arguments, false); });
    target.method ("playSingleAnimation", [make] (const Arguments& arguments) { return make (arguments, true); });
    target.method ("destroyAnimationLayer", [this, objectId, pick] (const Arguments& arguments) -> ScriptValue {
	PuppetRig* rig = this->rigOf (objectId);
	const PuppetRig::Layer* layer = rig != nullptr && !arguments.empty () ? pick (*rig, arguments[0]) : nullptr;
	if (layer == nullptr) {
	    return false;
	}
	const int serial = layer->serial;
	this->m_animationEnded.erase ({ objectId, serial });
	return rig->destroy (serial);
    });
}

void SceneBindings::bindBones (ScriptTarget& target, const int objectId) {
    // a bone a script names: by its name or its number
    const auto bone = [this, objectId] (const Arguments& arguments) -> std::pair<PuppetRig*, int> {
	PuppetRig* rig = this->rigOf (objectId);
	if (rig == nullptr || arguments.empty ()) {
	    return { rig, -1 };
	}
	if (const auto* number = std::get_if<double> (&arguments[0])) {
	    const auto index = static_cast<int> (*number);
	    return { rig, index >= 0 && static_cast<size_t> (index) < rig->model ().bones.size () ? index : -1 };
	}
	return { rig, rig->bone (toText (arguments[0])) };
    };
    const auto localPose = [] (PuppetRig& rig, const int index) { return rig.skeleton ().local[index]; };

    target.method ("getBoneCount", [this, objectId] (const Arguments&) -> ScriptValue {
	const PuppetRig* rig = this->rigOf (objectId);
	return static_cast<double> (rig != nullptr ? rig->model ().bones.size () : 0);
    });
    target.method ("getBoneIndex", [bone] (const Arguments& arguments) -> ScriptValue {
	return static_cast<double> (bone (arguments).second);
    });
    target.method ("getBoneParentIndex", [bone] (const Arguments& arguments) -> ScriptValue {
	const auto [rig, index] = bone (arguments);
	return static_cast<double> (index >= 0 ? rig->model ().bones[index].parent : -1);
    });
    target.method ("getBoneTransform", [bone] (const Arguments& arguments) -> ScriptValue {
	const auto [rig, index] = bone (arguments);
	return index >= 0 ? ScriptValue (rig->skeleton ().world[index]) : ScriptValue (glm::mat4 (1.0f));
    });
    target.method ("setBoneTransform", [bone] (const Arguments& arguments) -> ScriptValue {
	const auto [rig, index] = bone (arguments);
	if (index >= 0 && arguments.size () > 1) {
	    if (const auto* matrix = std::get_if<glm::mat4> (&arguments[1])) {
		rig->setWorldTransform (index, *matrix);
	    }
	}
	return nothing ();
    });
    target.method ("getLocalBoneTransform", [bone, localPose] (const Arguments& arguments) -> ScriptValue {
	const auto [rig, index] = bone (arguments);
	return index >= 0 ? ScriptValue (PuppetAnimator::matrix (localPose (*rig, index)))
			  : ScriptValue (glm::mat4 (1.0f));
    });
    target.method ("setLocalBoneTransform", [bone] (const Arguments& arguments) -> ScriptValue {
	const auto [rig, index] = bone (arguments);
	if (index >= 0 && arguments.size () > 1) {
	    if (const auto* matrix = std::get_if<glm::mat4> (&arguments[1])) {
		rig->setLocalPose (index, PuppetAnimator::decompose (*matrix));
	    }
	}
	return nothing ();
    });
    // angles in degrees, as layer angles are
    target.method ("getLocalBoneAngles", [bone, localPose] (const Arguments& arguments) -> ScriptValue {
	const auto [rig, index] = bone (arguments);
	return index >= 0 ? glm::degrees (PuppetAnimator::toAngles (localPose (*rig, index).rotation))
			  : glm::vec3 (0.0f);
    });
    target.method ("setLocalBoneAngles", [bone, localPose] (const Arguments& arguments) -> ScriptValue {
	const auto [rig, index] = bone (arguments);
	if (index >= 0 && arguments.size () > 1 && isDefined (arguments[1])) {
	    PuppetAnimator::Pose pose = localPose (*rig, index);
	    pose.rotation = PuppetAnimator::fromAngles (glm::radians (glm::vec3 (toVector (arguments[1]))));
	    rig->setLocalPose (index, pose);
	}
	return nothing ();
    });
    target.method ("getLocalBoneOrigin", [bone, localPose] (const Arguments& arguments) -> ScriptValue {
	const auto [rig, index] = bone (arguments);
	return index >= 0 ? localPose (*rig, index).position : glm::vec3 (0.0f);
    });
    target.method ("setLocalBoneOrigin", [bone, localPose] (const Arguments& arguments) -> ScriptValue {
	const auto [rig, index] = bone (arguments);
	if (index >= 0 && arguments.size () > 1 && isDefined (arguments[1])) {
	    PuppetAnimator::Pose pose = localPose (*rig, index);
	    pose.position = glm::vec3 (toVector (arguments[1]));
	    rig->setLocalPose (index, pose);
	}
	return nothing ();
    });

    // the bone is optional: without it every bone that moves on its own is meant
    const auto physicsBone
	= [this, objectId] (const Arguments& arguments, const size_t vectors) -> std::pair<PuppetRig*, int> {
	PuppetRig* rig = this->rigOf (objectId);
	if (rig == nullptr || arguments.size () <= vectors || components (arguments[0]) >= 2) {
	    return { rig, -1 };
	}
	if (const auto* number = std::get_if<double> (&arguments[0])) {
	    return { rig, static_cast<int> (*number) };
	}
	const int index = rig->bone (toText (arguments[0]));
	return { rig, index >= 0 ? index : -2 };
    };
    target.method ("applyBonePhysicsImpulse", [physicsBone] (const Arguments& arguments) -> ScriptValue {
	const auto [rig, index] = physicsBone (arguments, 2);
	if (rig == nullptr || index == -2) {
	    return nothing ();
	}
	// (bone, push, turn) or (push, turn)
	const size_t first = index >= 0 || arguments.size () > 2 ? 1 : 0;
	const glm::vec3 push = arguments.size () > first ? glm::vec3 (toVector (arguments[first])) : glm::vec3 (0.0f);
	const glm::vec3 turn
	    = arguments.size () > first + 1 ? glm::vec3 (toVector (arguments[first + 1])) : glm::vec3 (0.0f);
	rig->impulse (index, push, turn);
	return nothing ();
    });
    target.method ("resetBonePhysicsSimulation", [physicsBone] (const Arguments& arguments) -> ScriptValue {
	const auto [rig, index] = physicsBone (arguments, 0);
	if (rig != nullptr && index != -2) {
	    rig->resetPhysics (index);
	}
	return nothing ();
    });
    // blend shapes: none of the puppets seen has one (no sample to check them against)
    target.method ("getBlendShapeIndex", [] (const Arguments&) -> ScriptValue { return -1.0; });
    target.method ("getBlendShapeWeight", [] (const Arguments&) -> ScriptValue { return 0.0; });
    target.method ("setBlendShapeWeight", [] (const Arguments&) -> ScriptValue { return nothing (); });
}

void SceneBindings::rigEvents () {
    for (const auto& [objectId, handle] : this->m_handles) {
	PuppetRig* rig = this->rigOf (objectId);
	if (rig == nullptr) {
	    continue;
	}
	for (const auto& event : rig->takeEvents ()) {
	    const auto key = std::make_pair (objectId, event.layer);
	    if (event.kind == PuppetRig::Event::Kind::Animation) {
		if (!this->m_engine->handles (ScriptEngine::Event::AnimationEvent)) {
		    continue;
		}
		ScriptValue layer = nullptr;
		if (rig->find (event.layer) != nullptr) {
		    layer = ScriptObjectRef { this->animationLayerTarget (handle, objectId, event.layer) };
		}
		this->m_engine->dispatch (
		    ScriptEngine::Event::AnimationEvent,
		    { makeRecord ({ { "name", event.name }, { "frame", event.frame } }), layer }, handle
		);
		continue;
	    }
	    // the layer reached its end: the functions scripts left for that
	    const auto listeners = this->m_animationEnded.find (key);
	    if (listeners == this->m_animationEnded.end ()) {
		continue;
	    }
	    const auto callbacks = listeners->second;
	    for (const int callback : callbacks) {
		this->m_engine->invokeCallback (callback);
	    }
	    if (rig->find (event.layer) == nullptr) {
		// a single play that ended is gone
		this->m_animationEnded.erase (key);
	    }
	}
    }
}
