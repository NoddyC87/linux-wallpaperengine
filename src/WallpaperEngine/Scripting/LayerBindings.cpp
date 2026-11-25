// What scripts see of a layer, its effects, materials, animated texture and particle system.
// The scene-wide part is in SceneBindings.cpp.
#define GLM_ENABLE_EXPERIMENTAL
#include "SceneBindings.h"

#include "WallpaperEngine/Render/Objects/CModel.h"

#include <glm/gtc/matrix_inverse.hpp>
#include <glm/gtx/euler_angles.hpp>

#include "WallpaperEngine/Data/Model/Effect.h"
#include "WallpaperEngine/Data/Model/Material.h"
#include "WallpaperEngine/Data/Model/Model.h"
#include "WallpaperEngine/Data/Model/Object.h"
#include "WallpaperEngine/Data/Model/UserSetting.h"
#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/Render/CObject.h"
#include "WallpaperEngine/Render/Objects/CImage.h"
#include "WallpaperEngine/Render/Objects/CParticle.h"
#include "WallpaperEngine/Render/Objects/CSound.h"
#include "WallpaperEngine/Render/Objects/CText.h"
#include "WallpaperEngine/Render/Objects/Effects/CPass.h"
#include "WallpaperEngine/Render/Shaders/Shader.h"
#include "WallpaperEngine/Render/Wallpapers/CScene.h"
#include "WallpaperEngine/VideoPlayback/MPV/GLPlayer.h"

using namespace WallpaperEngine::Scripting;
using namespace WallpaperEngine::Data::Model;
using WallpaperEngine::Render::Objects::CImage;
using WallpaperEngine::Render::Objects::CParticle;
using WallpaperEngine::Render::Objects::CText;
using WallpaperEngine::Render::Wallpapers::CScene;

namespace {
using As = ScriptTarget::As;
using Arguments = std::vector<ScriptValue>;
constexpr auto FromScript = DynamicValue::UpdateSource::Script;

void bindValue (ScriptTarget& target, const char* name, const UserSettingUniquePtr& setting, const As as = As::Stored) {
    if (setting != nullptr && setting->value != nullptr) {
	target.value (name, *setting->value, as);
    }
}

/** The values a layer's own transform is kept in, whatever kind of layer it is */
struct LocalValues {
    DynamicValue* origin = nullptr;
    DynamicValue* scale = nullptr;
    DynamicValue* angles = nullptr;
};

LocalValues localValues (const Object& object) {
    const auto value
	= [] (const UserSettingUniquePtr& setting) { return setting != nullptr ? setting->value.get () : nullptr; };
    LocalValues out;
    out.origin = value (object.origin);
    if (object.is<Image> ()) {
	out.scale = value (object.as<Image> ()->scale);
	out.angles = value (object.as<Image> ()->angles);
    } else if (object.is<Particle> ()) {
	out.scale = value (object.as<Particle> ()->scale);
	out.angles = value (object.as<Particle> ()->angles);
    } else if (object.is<Text> ()) {
	out.scale = value (object.as<Text> ()->scale);
	out.angles = value (object.as<Text> ()->angles);
    } else {
	out.scale = value (object.groupScale);
	out.angles = value (object.groupAngles);
    }
    return out;
}

/** A rotation as a layer's angles: about x, then y, then z, in radians */
glm::vec3 anglesOf (const glm::mat4& rotation) {
    float x = 0.0f, y = 0.0f, z = 0.0f;
    glm::extractEulerAngleZYX (rotation, z, y, x);
    return { x, y, z };
}

glm::mat4 rotationOf (const glm::vec3& angles) { return glm::eulerAngleZYX (angles.z, angles.y, angles.x); }

/** The rotation in a transform, without its scale */
glm::mat4 rotationPart (const glm::mat4& transform) {
    glm::mat4 out (1.0f);
    for (int i = 0; i < 3; i++) {
	const glm::vec3 axis (transform[i]);
	const float length = glm::length (axis);
	out[i] = glm::vec4 (length > 0.0f ? axis / length : glm::vec3 (i == 0, i == 1, i == 2), 0.0f);
    }
    return out;
}

/** Gives a layer the own transform that puts it at `local` inside its parent */
void setLocal (const Object& object, const glm::mat4& local) {
    const LocalValues values = localValues (object);
    if (values.origin != nullptr) {
	values.origin->update (glm::vec3 (local[3]), FromScript);
    }
    if (values.scale != nullptr) {
	values.scale->update (
	    glm::vec3 (
		glm::length (glm::vec3 (local[0])), glm::length (glm::vec3 (local[1])),
		glm::length (glm::vec3 (local[2]))
	    ),
	    FromScript
	);
    }
    if (values.angles != nullptr) {
	values.angles->update (anglesOf (rotationPart (local)), FromScript);
    }
}

ScriptValue nothing () { return std::monostate (); }

/** A new scene value of the kind a shader value has, for a material value the scene did not list */
UserSettingUniquePtr makeSetting (const DynamicValue& like) {
    auto setting = std::make_unique<UserSetting> ();
    setting->value = std::make_unique<DynamicValue> ();
    setting->value->update (like, DynamicValue::UpdateSource::Initialization);
    return setting;
}

UserSettingUniquePtr makeSetting (const ScriptValue& value) {
    auto setting = std::make_unique<UserSetting> ();
    setting->value = std::make_unique<DynamicValue> ();
    assignDynamic (*setting->value, value, DynamicValue::Null);
    return setting;
}
} // namespace

CImage* SceneBindings::imageOf (const int objectId) const {
    // the scene hands out its objects read-only; scripts change them
    auto* object = const_cast<Render::CObject*> (this->m_scene.getObject (objectId));
    if (object == nullptr) {
	return nullptr;
    }
    if (object->is<CImage> ()) {
	return object->as<CImage> ();
    }
    if (object->is<CText> ()) {
	return object->as<CText> ()->effectLayer ();
    }
    return nullptr;
}

int SceneBindings::bindLayer (const Object& object) {
    // the methods name the layer by the handle it is about to get
    const int handle = this->m_engine->peekHandle ();
    const int id = object.id;
    auto target = std::make_unique<ScriptTarget> ("layer");
    target->label = object.name;

    // the scene data is ours to change: scripts rename and re-parent layers
    auto* mutableObject = const_cast<Object*> (&object);
    target->property (
	"name", [mutableObject] () -> ScriptValue { return mutableObject->name; },
	[mutableObject] (const ScriptValue& value) {
	    if (isDefined (value)) {
		mutableObject->name = toText (value);
	    }
	}
    );
    bindValue (*target, "origin", object.origin);
    target->property (
	"solid", [mutableObject] () -> ScriptValue { return mutableObject->solid; },
	[mutableObject] (const ScriptValue& value) { mutableObject->solid = toBool (value, mutableObject->solid); }
    );

    this->bindLayerKind (*target, handle, object);

    CScene& scene = this->m_scene;
    const auto self = [&scene, id] () -> const Object* {
	const auto* found = scene.getObject (id);
	return found != nullptr ? &found->getObject () : nullptr;
    };

    target->method ("getParent", [this, self] (const Arguments&) -> ScriptValue {
	const Object* layer = self ();
	if (layer == nullptr || !layer->parent.has_value ()) {
	    return nothing ();
	}
	const int parent = this->handleOf (layer->parent.value ());
	return parent != 0 ? ScriptValue (ScriptObjectRef { parent }) : nothing ();
    });
    target->method ("getChildren", [this, id] (const Arguments&) -> ScriptValue {
	std::vector<ScriptValue> children;
	for (const auto& other : this->m_scene.getScene ().objects) {
	    if (other->parent.has_value () && other->parent.value () == id) {
		if (const int child = this->handleOf (other->id); child != 0) {
		    children.emplace_back (ScriptObjectRef { child });
		}
	    }
	}
	return makeList (std::move (children));
    });
    // setParent (parent, adjustTransforms) or setParent (parent, attachment, adjustTransforms)
    target->method ("setParent", [this, self, &scene] (const Arguments& arguments) -> ScriptValue {
	const Object* layer = self ();
	if (layer == nullptr) {
	    return nothing ();
	}
	const Object* parent = arguments.empty () ? nullptr : this->resolveLayer (arguments[0]);
	const bool adjust = arguments.size () > 1 && toBool (arguments.back ());
	// a layer cannot hang off itself or off one of its own children
	for (const Object* up = parent; up != nullptr;) {
	    if (up == layer) {
		sLog.error ("[script] Invalid parent configuration.");
		return nothing ();
	    }
	    const auto* next = up->parent.has_value () ? scene.getObject (up->parent.value ()) : nullptr;
	    up = next != nullptr ? &next->getObject () : nullptr;
	}

	const glm::mat4 world = scene.getWorldMatrix (*layer);
	auto* changed = const_cast<Object*> (layer);
	changed->parent = parent != nullptr ? std::optional<int> (parent->id) : std::nullopt;
	if (adjust) {
	    // stays where it is: its own transform becomes the old place seen from the new parent
	    const glm::mat4 parentWorld = parent != nullptr ? scene.getWorldMatrix (*parent) : glm::mat4 (1.0f);
	    setLocal (*layer, glm::inverse (parentWorld) * world);
	}
	return nothing ();
    });
    target->method ("getTransformMatrix", [self, &scene] (const Arguments&) -> ScriptValue {
	const Object* layer = self ();
	return layer != nullptr ? ScriptValue (scene.getWorldMatrix (*layer)) : nothing ();
    });
    target->method ("rotateObjectSpace", [self] (const Arguments& arguments) -> ScriptValue {
	const Object* layer = self ();
	const LocalValues values = layer != nullptr ? localValues (*layer) : LocalValues ();
	if (values.angles == nullptr || arguments.empty () || components (arguments[0]) < 3) {
	    return nothing ();
	}
	// about the layer's own axes as they point now
	const glm::vec3 by = glm::radians (glm::vec3 (toVector (arguments[0])));
	values.angles->update (anglesOf (rotationOf (values.angles->getVec3 ()) * rotationOf (by)), FromScript);
	return nothing ();
    });
    const auto lookAt = [self, &scene] (const Arguments& arguments, const bool level) -> ScriptValue {
	const Object* layer = self ();
	const LocalValues values = layer != nullptr ? localValues (*layer) : LocalValues ();
	if (values.angles == nullptr || arguments.empty () || components (arguments[0]) < 2) {
	    return nothing ();
	}
	const glm::vec3 from (scene.getWorldMatrix (*layer)[3]);
	glm::vec3 up (0.0f, 1.0f, 0.0f);
	if (arguments.size () > 1 && components (arguments[1]) >= 3) {
	    up = glm::vec3 (toVector (arguments[1]));
	}
	glm::vec3 direction = glm::vec3 (toVector (arguments[0])) - from;
	if (level && glm::length (up) > 0.0f) {
	    // only turn: what points along the up axis is dropped
	    const glm::vec3 axis = glm::normalize (up);
	    direction -= axis * glm::dot (direction, axis);
	}
	if (glm::length (direction) < 1e-6f || glm::length (glm::cross (direction, up)) < 1e-6f) {
	    return nothing ();
	}
	glm::mat4 rotation = rotationPart (glm::inverse (glm::lookAt (from, from + direction, up)));
	if (layer->parent.has_value ()) {
	    if (const auto* parent = scene.getObject (layer->parent.value ())) {
		rotation = glm::inverse (rotationPart (scene.getWorldMatrix (parent->getObject ()))) * rotation;
	    }
	}
	values.angles->update (anglesOf (rotation), FromScript);
	return nothing ();
    };
    target->method ("lookAt", [lookAt] (const Arguments& arguments) { return lookAt (arguments, false); });
    target->method ("lookAtYaw", [lookAt] (const Arguments& arguments) { return lookAt (arguments, true); });
    this->addAnimationMethod (*target, handle);

    const int given = this->m_engine->addTarget (std::move (target));
    if (given != handle) {
	sLog.exception ("Script objects were numbered out of order");
    }
    this->m_handles[id] = handle;
    this->m_objects[handle] = id;

    if (object.is<Image> ()) {
	this->bindEffects (handle, id, *object.as<Image> ());
    } else if (object.is<Text> () && object.as<Text> ()->effectLayer != nullptr) {
	// a text layer's effects run on the layer that draws it
	this->bindEffects (handle, id, *object.as<Text> ()->effectLayer);
    }
    return handle;
}

void SceneBindings::bindLayerKind (ScriptTarget& target, const int handle, const Object& object) {
    const int id = object.id;
    CScene& scene = this->m_scene;

    // image and text layers: effects and the layer's own material
    const auto addEffectMembers = [this, &target, handle, id] (const Image* image) {
	target.method ("getEffectCount", [image] (const Arguments&) -> ScriptValue {
	    return static_cast<double> (image != nullptr ? image->effects.size () : 0);
	});
	target.method ("getEffect", [this, image] (const Arguments& arguments) -> ScriptValue {
	    if (image == nullptr || arguments.empty ()) {
		return nothing ();
	    }
	    const ImageEffect* found = nullptr;
	    if (const auto* name = std::get_if<std::string> (&arguments[0])) {
		for (const auto& effect : image->effects) {
		    if (effect != nullptr && effect->name == *name) {
			found = effect.get ();
			break;
		    }
		}
	    } else if (const auto* number = std::get_if<double> (&arguments[0])) {
		const auto index = static_cast<long long> (*number);
		if (index >= 0 && index < static_cast<long long> (image->effects.size ())) {
		    found = image->effects[index].get ();
		}
	    }
	    const auto it = this->m_effects.find (found);
	    return found != nullptr && it != this->m_effects.end () ? ScriptValue (ScriptObjectRef { it->second })
								    : nothing ();
	});
	if (image == nullptr || image->model == nullptr || image->model->material == nullptr) {
	    return;
	}
	const auto count = static_cast<int> (image->model->material->passes.size ());
	target.method ("getMaterialCount", [count] (const Arguments&) -> ScriptValue {
	    return static_cast<double> (count);
	});
	target.method ("getMaterial", [this, handle, id, count] (const Arguments& arguments) -> ScriptValue {
	    const int index = arguments.empty () ? 0 : static_cast<int> (toNumber (arguments[0]));
	    if (index < 0 || index >= count) {
		return nothing ();
	    }
	    return ScriptObjectRef { this->materialTarget (handle, id, nullptr, index) };
	});
	target.method ("setMaterialProperty", [this, handle, id, count] (const Arguments& arguments) -> ScriptValue {
	    if (arguments.size () < 2) {
		return nothing ();
	    }
	    for (int index = 0; index < count; index++) {
		const ScriptTarget* material
		    = this->m_engine->getTarget (this->materialTarget (handle, id, nullptr, index));
		if (material != nullptr && isDefined (material->dynamicGet (toText (arguments[0])))) {
		    material->dynamicSet (toText (arguments[0]), arguments[1]);
		}
	    }
	    return nothing ();
	});
	// effects can declare functions (clearing a buffer, for example); none are run yet
	target.method ("executeMaterialFunction", [] (const Arguments&) -> ScriptValue { return nothing (); });
    };

    if (object.is<Image> ()) {
	const auto* image = object.as<Image> ();
	auto* mutableImage = const_cast<Image*> (image);
	// puppets: animation layers and bones (layers without a puppet have none of either)
	this->bindAnimationLayers (target, handle, id);
	this->bindBones (target, id);
	bindValue (target, "scale", image->scale);
	bindValue (target, "angles", image->angles, As::Degrees);
	bindValue (target, "visible", image->visible, As::Flag);
	bindValue (target, "parallaxDepth", image->parallaxDepth);
	bindValue (target, "alpha", image->alpha);
	bindValue (target, "color", image->color, As::Colour);
	bindValue (target, "brightness", image->brightness);
	target.property ("size", [image] () -> ScriptValue { return image->size; });
	target.property ("alignment", [image] () -> ScriptValue { return image->alignment; });
	target.property (
	    "perspective", [image] () -> ScriptValue { return image->perspective; },
	    [mutableImage] (const ScriptValue& value) {
		mutableImage->perspective = toBool (value, mutableImage->perspective);
	    }
	);
	addEffectMembers (image);
	target.method ("getTextureAnimation", [this, handle, id] (const Arguments&) -> ScriptValue {
	    return ScriptObjectRef { this->textureAnimationTarget (handle, id) };
	});
	target.method ("getVideoTexture", [this, handle, id] (const Arguments&) -> ScriptValue {
	    return ScriptObjectRef { this->videoTextureTarget (handle, id) };
	});
    } else if (object.is<Text> ()) {
	const auto* text = object.as<Text> ();
	auto* mutableText = const_cast<Text*> (text);
	bindValue (target, "scale", text->scale);
	bindValue (target, "angles", text->angles, As::Degrees);
	bindValue (target, "visible", text->visible, As::Flag);
	bindValue (target, "parallaxDepth", text->parallaxDepth);
	bindValue (target, "alpha", text->alpha);
	bindValue (target, "color", text->color, As::Colour);
	bindValue (target, "text", text->text, As::Text);
	bindValue (target, "pointsize", text->pointSize);
	bindValue (target, "opaquebackground", text->style.background, As::Flag);
	bindValue (target, "backgroundcolor", text->style.backgroundColor, As::Colour);

	// the keys the layout is made from: a change lays the text out again
	const auto relayout = [&scene, id] () {
	    auto* drawn = const_cast<Render::CObject*> (scene.getObject (id));
	    if (drawn != nullptr && drawn->is<CText> ()) {
		drawn->as<CText> ()->layoutChanged ();
	    }
	};
	const auto textKey = [&target, relayout] (const char* name, std::string* member) {
	    target.property (
		name, [member] () -> ScriptValue { return *member; },
		[member, relayout] (const ScriptValue& value) {
		    if (isDefined (value) && toText (value) != *member) {
			*member = toText (value);
			relayout ();
		    }
		}
	    );
	};
	textKey ("font", &mutableText->font);
	textKey ("horizontalalign", &mutableText->alignment);
	textKey ("verticalalign", &mutableText->verticalalign);
	textKey ("anchor", &mutableText->anchor);
	const auto flagKey = [&target, relayout] (const char* name, bool* member) {
	    target.property (
		name, [member] () -> ScriptValue { return *member; },
		[member, relayout] (const ScriptValue& value) {
		    if (isDefined (value) && toBool (value) != *member) {
			*member = toBool (value);
			relayout ();
		    }
		}
	    );
	};
	flagKey ("limitrows", &mutableText->limitRows);
	flagKey ("limitwidth", &mutableText->limitWidth);
	target.property (
	    "maxrows", [text] () -> ScriptValue { return static_cast<double> (text->maxRows); },
	    [mutableText, relayout] (const ScriptValue& value) {
		if (isDefined (value)) {
		    mutableText->maxRows = static_cast<int> (toNumber (value, mutableText->maxRows));
		    relayout ();
		}
	    }
	);
	target.property (
	    "maxwidth", [text] () -> ScriptValue { return static_cast<double> (text->maxWidth); },
	    [mutableText, relayout] (const ScriptValue& value) {
		if (isDefined (value)) {
		    mutableText->maxWidth = static_cast<float> (toNumber (value, mutableText->maxWidth));
		    relayout ();
		}
	    }
	);
	target.property (
	    "padding", [text] () -> ScriptValue { return static_cast<double> (text->padding.x); },
	    [mutableText, relayout] (const ScriptValue& value) {
		if (components (value) >= 2) {
		    mutableText->padding = glm::vec2 (toVector (value));
		} else if (isDefined (value)) {
		    mutableText->padding = glm::vec2 (static_cast<float> (toNumber (value)));
		}
		relayout ();
	    }
	);
	target.property ("size", [text] () -> ScriptValue { return text->size; });
	addEffectMembers (text->effectLayer.get ());
    } else if (object.is<Particle> ()) {
	const auto* particle = object.as<Particle> ();
	bindValue (target, "scale", particle->scale);
	bindValue (target, "angles", particle->angles, As::Degrees);
	bindValue (target, "visible", particle->visible, As::Flag);
	bindValue (target, "parallaxDepth", particle->parallaxDepth);

	const auto system = [&scene, id] () -> CParticle* {
	    auto* drawn = const_cast<Render::CObject*> (scene.getObject (id));
	    return drawn != nullptr && drawn->is<CParticle> () ? drawn->as<CParticle> () : nullptr;
	};
	target.method ("play", [system] (const Arguments&) -> ScriptValue {
	    if (auto* particles = system ()) {
		particles->play ();
	    }
	    return nothing ();
	});
	target.method ("pause", [system] (const Arguments&) -> ScriptValue {
	    if (auto* particles = system ()) {
		particles->pause ();
	    }
	    return nothing ();
	});
	target.method ("stop", [system] (const Arguments&) -> ScriptValue {
	    if (auto* particles = system ()) {
		particles->stop ();
	    }
	    return nothing ();
	});
	target.method ("isPlaying", [system] (const Arguments&) -> ScriptValue {
	    const auto* particles = system ();
	    return particles != nullptr && particles->isPlaying ();
	});
	target.method ("emitParticles", [system] (const Arguments& arguments) -> ScriptValue {
	    if (auto* particles = system ()) {
		const double count = arguments.empty () ? 1.0 : toNumber (arguments[0], 1.0);
		particles->emitParticles (static_cast<uint32_t> (glm::clamp (count, 0.0, 100000.0)));
	    }
	    return nothing ();
	});
	target.property ("instance", [this, handle, id] () -> ScriptValue {
	    return ScriptObjectRef { this->particleInstanceTarget (handle, id) };
	});
    } else if (object.is<Sound> ()) {
	bindValue (target, "scale", object.groupScale);
	bindValue (target, "angles", object.groupAngles, As::Degrees);
	bindValue (target, "visible", object.groupVisible, As::Flag);
	bindValue (target, "volume", object.as<Sound> ()->volume);
	const auto sound = [&scene, id] () -> Render::Objects::CSound* {
	    auto* drawn = const_cast<Render::CObject*> (scene.getObject (id));
	    return drawn != nullptr && drawn->is<Render::Objects::CSound> () ? drawn->as<Render::Objects::CSound> ()
									     : nullptr;
	};
	target.method ("play", [sound] (const Arguments&) -> ScriptValue {
	    if (auto* layer = sound ()) {
		layer->play ();
	    }
	    return nothing ();
	});
	target.method ("stop", [sound] (const Arguments&) -> ScriptValue {
	    if (auto* layer = sound ()) {
		layer->stop ();
	    }
	    return nothing ();
	});
	target.method ("pause", [sound] (const Arguments&) -> ScriptValue {
	    if (auto* layer = sound ()) {
		layer->pause ();
	    }
	    return nothing ();
	});
	target.method ("isPlaying", [sound] (const Arguments&) -> ScriptValue {
	    const auto* layer = sound ();
	    return layer != nullptr && layer->isPlaying ();
	});
    } else {
	bindValue (target, "scale", object.groupScale);
	bindValue (target, "angles", object.groupAngles, As::Degrees);
	bindValue (target, "visible", object.groupVisible, As::Flag);
    }

    if (object.is<ModelLayer> ()) {
	auto* model = const_cast<ModelLayer*> (object.as<ModelLayer> ());
	target.property (
	    "perspective", [model] () -> ScriptValue { return model->perspective; },
	    [model] (const ScriptValue& value) { model->perspective = toBool (value, model->perspective); }
	);
	target.property (
	    "castshadow", [model] () -> ScriptValue { return model->castShadow; },
	    [model] (const ScriptValue& value) { model->castShadow = toBool (value, model->castShadow); }
	);
	target.property (
	    "rootmotion", [model] () -> ScriptValue { return model->rootMotion; },
	    [model] (const ScriptValue& value) { model->rootMotion = toBool (value, model->rootMotion); }
	);
	this->bindAnimationLayers (target, handle, id);
	this->bindBones (target, id);

	const auto count = [model] () {
	    int passes = 0;
	    for (const auto& material : model->materials) {
		passes += material != nullptr ? static_cast<int> (material->passes.size ()) : 0;
	    }
	    return passes;
	};
	target.method ("getMaterialCount", [count] (const Arguments&) -> ScriptValue {
	    return static_cast<double> (count ());
	});
	target.method ("getMaterial", [this, handle, id, count] (const Arguments& arguments) -> ScriptValue {
	    const int index = arguments.empty () ? 0 : static_cast<int> (toNumber (arguments[0]));
	    if (index < 0 || index >= count ()) {
		return nothing ();
	    }
	    return ScriptObjectRef { this->materialTarget (handle, id, nullptr, index) };
	});
	target.method ("setMaterialProperty", [this, handle, id, count] (const Arguments& arguments) -> ScriptValue {
	    if (arguments.size () < 2) {
		return nothing ();
	    }
	    for (int index = 0; index < count (); index++) {
		const ScriptTarget* material
		    = this->m_engine->getTarget (this->materialTarget (handle, id, nullptr, index));
		if (material != nullptr && isDefined (material->dynamicGet (toText (arguments[0])))) {
		    material->dynamicSet (toText (arguments[0]), arguments[1]);
		}
	    }
	    return nothing ();
	});
	target.method ("executeMaterialFunction", [] (const Arguments&) -> ScriptValue { return nothing (); });
    } else if (object.is<CameraLayer> ()) {
	auto* camera = const_cast<CameraLayer*> (object.as<CameraLayer> ());
	bindValue (target, "fov", camera->fov);
	bindValue (target, "zoom", camera->zoom);
	target.property (
	    "queuemode", [camera] () -> ScriptValue { return camera->queueMode; },
	    [camera] (const ScriptValue& value) {
		if (const std::string mode = toText (value); mode == "sequential" || mode == "random") {
		    camera->queueMode = mode;
		}
	    }
	);
    } else if (object.is<Light> ()) {
	const auto* light = object.as<Light> ();
	bindValue (target, "color", light->color, As::Colour);
	bindValue (target, "intensity", light->intensity);
	bindValue (target, "radius", light->radius);
	bindValue (target, "exponent", light->exponent);
	bindValue (target, "innercone", light->innerCone);
	bindValue (target, "outercone", light->outerCone);
    }
}

void SceneBindings::bindEffects (const int layer, const int objectId, const Image& image) {
    const std::string layerName = this->m_engine->getTarget (layer)->label;

    for (const auto& effect : image.effects) {
	if (effect == nullptr) {
	    continue;
	}
	const ImageEffect* current = effect.get ();
	int count = 0;
	if (effect->effect != nullptr) {
	    for (const auto& pass : effect->effect->passes) {
		count += pass != nullptr && pass->material.has_value () ? 1 : 0;
	    }
	}

	const int handle = this->m_engine->peekHandle ();
	auto target = std::make_unique<ScriptTarget> ("effect");
	target->label = layerName + "/" + effect->name;
	target->layer = layer;
	target->property ("name", [current] () -> ScriptValue { return current->name; });
	bindValue (*target, "visible", effect->visible, As::Flag);
	target->method ("getMaterialCount", [count] (const Arguments&) -> ScriptValue {
	    return static_cast<double> (count);
	});
	target->method (
	    "getMaterial", [this, layer, objectId, current, count] (const Arguments& arguments) -> ScriptValue {
		const int index = arguments.empty () ? 0 : static_cast<int> (toNumber (arguments[0]));
		if (index < 0 || index >= count) {
		    return nothing ();
		}
		return ScriptObjectRef { this->materialTarget (layer, objectId, current, index) };
	    }
	);
	// every material of the effect that has the value takes it
	target->method (
	    "setMaterialProperty", [this, layer, objectId, current, count] (const Arguments& arguments) -> ScriptValue {
		if (arguments.size () < 2) {
		    return nothing ();
		}
		for (int index = 0; index < count; index++) {
		    const ScriptTarget* material
			= this->m_engine->getTarget (this->materialTarget (layer, objectId, current, index));
		    if (material != nullptr && isDefined (material->dynamicGet (toText (arguments[0])))) {
			material->dynamicSet (toText (arguments[0]), arguments[1]);
		    }
		}
		return nothing ();
	    }
	);
	target->method ("executeMaterialFunction", [] (const Arguments&) -> ScriptValue { return nothing (); });
	this->addAnimationMethod (*target, handle);
	this->m_effects[current] = this->m_engine->addTarget (std::move (target));

	// materials the scene gives values: a script attached to one runs with the material
	for (int index = 0; index < static_cast<int> (effect->passOverrides.size ()); index++) {
	    const auto& pass = effect->passOverrides[index];
	    if (pass != nullptr && !pass->constants.empty () && index < std::max (count, 1)) {
		this->materialTarget (layer, objectId, current, index);
	    }
	}
    }
}

int SceneBindings::materialTarget (const int layer, const int objectId, const ImageEffect* effect, const int index) {
    // the layer's own material is told apart from its effects' by the layer itself as the key
    const void* owner = effect != nullptr ? static_cast<const void*> (effect) : this->m_scene.getObject (objectId);
    const auto key = std::make_pair (owner, index);
    if (const auto it = this->m_materials.find (key);
	it != this->m_materials.end () && this->m_engine->getTarget (it->second) != nullptr) {
	return it->second;
    }

    // Where the scene keeps the material's values: an effect's per-pass settings, or the passes
    // of the layer's own material. Scripts may set values the scene did not list; those are
    // added here, so they outlive the passes, which are rebuilt when effects switch on and off.
    const auto constants = [this, objectId, effect, index] (const bool create) -> ShaderConstantMap* {
	if (effect != nullptr) {
	    auto& overrides = const_cast<ImageEffect*> (effect)->passOverrides;
	    while (create && static_cast<int> (overrides.size ()) <= index) {
		overrides.push_back (std::make_unique<ImageEffectPassOverride> (ImageEffectPassOverride { .id = -1 }));
	    }
	    if (index >= static_cast<int> (overrides.size ()) || overrides[index] == nullptr) {
		return nullptr;
	    }
	    return &overrides[index]->constants;
	}
	if (const auto* drawn = this->m_scene.getObject (objectId);
	    drawn != nullptr && drawn->getObject ().is<ModelLayer> ()) {
	    // a model: the passes of its meshes' materials, one mesh after the other
	    int left = index;
	    for (const auto& material : drawn->getObject ().as<ModelLayer> ()->materials) {
		if (material == nullptr) {
		    continue;
		}
		for (const auto& pass : material->passes) {
		    if (left-- == 0) {
			return pass != nullptr ? &const_cast<MaterialPass*> (pass.get ())->constants : nullptr;
		    }
		}
	    }
	    return nullptr;
	}
	const CImage* image = this->imageOf (objectId);
	if (image == nullptr || image->getImage ().model == nullptr || image->getImage ().model->material == nullptr) {
	    return nullptr;
	}
	const auto& passes = image->getImage ().model->material->passes;
	if (index >= static_cast<int> (passes.size ()) || passes[index] == nullptr) {
	    return nullptr;
	}
	return &const_cast<MaterialPass*> (passes[index].get ())->constants;
    };
    // the value as the shader drawing the material right now has it (its default included)
    const auto modelOf = [this, objectId] () -> Render::Objects::CModel* {
	auto* drawn = const_cast<Render::CObject*> (this->m_scene.getObject (objectId));
	return drawn != nullptr && drawn->is<Render::Objects::CModel> () ? drawn->as<Render::Objects::CModel> ()
									 : nullptr;
    };
    const auto passOf = [this, objectId, effect, index, modelOf] () -> const Render::Objects::Effects::CPass* {
	if (const auto* model = modelOf ()) {
	    return model->findPass (index);
	}
	const CImage* image = this->imageOf (objectId);
	return image != nullptr ? image->findPass (effect, index) : nullptr;
    };
    const auto shaderValue = [passOf] (const std::string& name) -> const DynamicValue* {
	const auto* pass = passOf ();
	if (pass == nullptr || pass->getShader () == nullptr) {
	    return nullptr;
	}
	const auto [vertex, fragment] = pass->getShader ()->findParameter (name);
	return vertex != nullptr ? vertex : fragment;
    };

    auto target = std::make_unique<ScriptTarget> ("material");
    const ScriptTarget* layerTarget = this->m_engine->getTarget (layer);
    target->label = (layerTarget != nullptr ? layerTarget->label : std::string ()) + "/"
	+ (effect != nullptr ? effect->name : std::string ("material")) + "/" + std::to_string (index);
    target->layer = layer;
    const int handle = this->m_engine->peekHandle ();

    if (const ShaderConstantMap* listed = constants (false)) {
	for (const auto& [name, setting] : *listed) {
	    if (setting != nullptr && setting->value != nullptr) {
		target->value (name, *setting->value);
	    }
	}
    }
    target->dynamicGet = [constants, shaderValue] (const std::string& name) -> ScriptValue {
	if (const ShaderConstantMap* listed = constants (false)) {
	    if (const auto it = listed->find (name); it != listed->end () && it->second != nullptr) {
		return fromDynamic (*it->second->value);
	    }
	}
	const DynamicValue* value = shaderValue (name);
	return value != nullptr ? fromDynamic (*value) : nothing ();
    };
    target->dynamicSet = [this, objectId, constants, shaderValue, passOf,
			  modelOf] (const std::string& name, const ScriptValue& value) {
	if (!isDefined (value)) {
	    return;
	}
	ShaderConstantMap* listed = constants (true);
	if (listed == nullptr) {
	    return;
	}
	if (const auto it = listed->find (name); it != listed->end () && it->second != nullptr) {
	    assignDynamic (*it->second->value, value, it->second->value->getType ());
	    return;
	}
	// new to the scene: it takes the kind of value the shader has for it
	const DynamicValue* like = shaderValue (name);
	CImage* image = this->imageOf (objectId);
	if (like == nullptr && passOf () != nullptr) {
	    // the material is being drawn and its shader takes no such value
	    return;
	}
	UserSettingUniquePtr setting = like != nullptr ? makeSetting (*like) : makeSetting (value);
	if (like != nullptr) {
	    assignDynamic (*setting->value, value, like->getType ());
	}
	listed->insert_or_assign (name, std::move (setting));
	if (auto* model = modelOf ()) {
	    model->rebuild ();
	} else if (image != nullptr) {
	    // the passes pick the new value up when the chain is built again
	    image->chainChanged ();
	}
    };
    this->addAnimationMethod (*target, handle);

    this->m_materials[key] = this->m_engine->addTarget (std::move (target));
    return handle;
}

int SceneBindings::textureAnimationTarget (const int layer, const int objectId) {
    if (const auto it = this->m_textureAnimations.find (layer);
	it != this->m_textureAnimations.end () && this->m_engine->getTarget (it->second) != nullptr) {
	return it->second;
    }
    const auto image = [this, objectId] () { return this->imageOf (objectId); };
    // the frames of the layer's texture and how long each shows
    const auto frames = [image] () -> std::vector<float> {
	std::vector<float> out;
	const CImage* drawn = image ();
	if (drawn != nullptr && drawn->getTexture () != nullptr && drawn->getTexture ()->isAnimated ()) {
	    for (const auto& frame : drawn->getTexture ()->getFrames ()) {
		out.push_back (frame->frametime);
	    }
	}
	return out;
    };

    auto target = std::make_unique<ScriptTarget> ("textureanimation");
    const ScriptTarget* layerTarget = this->m_engine->getTarget (layer);
    target->label = layerTarget != nullptr ? layerTarget->label : std::string ();
    target->layer = layer;
    target->property ("frameCount", [frames] () -> ScriptValue { return static_cast<double> (frames ().size ()); });
    target->property ("duration", [image] () -> ScriptValue {
	const CImage* drawn = image ();
	return drawn != nullptr ? drawn->getAnimationTime () : 0.0;
    });
    target->property (
	"rate",
	[image] () -> ScriptValue {
	    const CImage* drawn = image ();
	    return drawn != nullptr ? drawn->getTextureClock ().rate : 1.0;
	},
	[image] (const ScriptValue& value) {
	    if (CImage* drawn = image (); drawn != nullptr && isDefined (value)) {
		drawn->ownTextureClock ().rate = toNumber (value, 1.0);
	    }
	}
    );
    target->method ("play", [image] (const Arguments&) -> ScriptValue {
	if (CImage* drawn = image ()) {
	    drawn->ownTextureClock ().playing = true;
	}
	return nothing ();
    });
    target->method ("pause", [image] (const Arguments&) -> ScriptValue {
	if (CImage* drawn = image ()) {
	    drawn->ownTextureClock ().playing = false;
	}
	return nothing ();
    });
    target->method ("stop", [image] (const Arguments&) -> ScriptValue {
	if (CImage* drawn = image ()) {
	    auto& clock = drawn->ownTextureClock ();
	    clock.playing = false;
	    clock.time = 0.0;
	}
	return nothing ();
    });
    target->method ("isPlaying", [image] (const Arguments&) -> ScriptValue {
	const CImage* drawn = image ();
	return drawn != nullptr && (!drawn->getTextureClock ().own || drawn->getTextureClock ().playing);
    });
    target->method ("getFrame", [image, frames] (const Arguments&) -> ScriptValue {
	const CImage* drawn = image ();
	if (drawn == nullptr) {
	    return 0.0;
	}
	double left = drawn->textureTime ();
	const auto times = frames ();
	for (size_t i = 0; i < times.size (); i++) {
	    left -= times[i];
	    if (left <= 0.0) {
		return static_cast<double> (i);
	    }
	}
	return times.empty () ? 0.0 : static_cast<double> (times.size () - 1);
    });
    target->method ("setFrame", [image, frames] (const Arguments& arguments) -> ScriptValue {
	CImage* drawn = image ();
	const auto times = frames ();
	if (drawn == nullptr || times.empty () || arguments.empty ()) {
	    return nothing ();
	}
	const auto frame
	    = static_cast<size_t> (glm::clamp (toNumber (arguments[0]), 0.0, static_cast<double> (times.size () - 1)));
	double start = 0.0;
	for (size_t i = 0; i < frame; i++) {
	    start += times[i];
	}
	// just inside the frame: the end of one frame's time still shows that frame
	drawn->ownTextureClock ().time = start + std::min (1e-4, times[frame] * 0.5);
	return nothing ();
    });
    target->method ("join", [image] (const Arguments&) -> ScriptValue {
	if (CImage* drawn = image ()) {
	    drawn->joinTextureClock ();
	}
	return nothing ();
    });

    const int handle = this->m_engine->addTarget (std::move (target));
    this->m_textureAnimations[layer] = handle;
    return handle;
}

int SceneBindings::particleInstanceTarget (const int layer, const int objectId) {
    if (const auto it = this->m_particleInstances.find (layer);
	it != this->m_particleInstances.end () && this->m_engine->getTarget (it->second) != nullptr) {
	return it->second;
    }
    auto target = std::make_unique<ScriptTarget> ("particleinstance");
    const ScriptTarget* layerTarget = this->m_engine->getTarget (layer);
    target->label = layerTarget != nullptr ? layerTarget->label : std::string ();
    target->layer = layer;

    CScene& scene = this->m_scene;
    const auto* drawn = scene.getObject (objectId);
    if (drawn != nullptr && drawn->getObject ().is<Particle> ()) {
	const auto& instance = drawn->getObject ().as<Particle> ()->instanceOverride;
	bindValue (*target, "alpha", instance.alpha);
	bindValue (*target, "size", instance.size);
	bindValue (*target, "count", instance.count);
	bindValue (*target, "speed", instance.speed);
	bindValue (*target, "lifetime", instance.lifetime);
	bindValue (*target, "rate", instance.rate);
	// a colour, whatever the scene file wrote for it (one number stands for a grey)
	if (instance.colorn != nullptr && instance.colorn->value != nullptr) {
	    DynamicValue* colour = instance.colorn->value.get ();
	    target->property (
		"colorn", [colour] () -> ScriptValue { return colour->getVec3 (); },
		[colour] (const ScriptValue& value) {
		    if (components (value) > 0) {
			const glm::vec4 given = toVector (value);
			colour->update (components (value) == 1 ? glm::vec3 (given.x) : glm::vec3 (given), FromScript);
		    }
		}
	    );
	}
    }
    for (int point = 0; point < 8; point++) {
	const auto system = [&scene, objectId] () -> CParticle* {
	    auto* object = const_cast<Render::CObject*> (scene.getObject (objectId));
	    return object != nullptr && object->is<CParticle> () ? object->as<CParticle> () : nullptr;
	};
	target->property (
	    "controlpoint" + std::to_string (point),
	    [system, point] () -> ScriptValue {
		const auto* particles = system ();
		return particles != nullptr ? particles->getControlPoint (point) : glm::vec3 (0.0f);
	    },
	    [system, point] (const ScriptValue& value) {
		if (auto* particles = system (); particles != nullptr && components (value) >= 2) {
		    particles->setControlPoint (point, glm::vec3 (toVector (value)));
		}
	    }
	);
    }

    const int handle = this->m_engine->addTarget (std::move (target));
    this->m_particleInstances[layer] = handle;
    return handle;
}

int SceneBindings::videoTextureTarget (const int layer, const int objectId) {
    if (const auto it = this->m_videoTextures.find (layer);
	it != this->m_videoTextures.end () && this->m_engine->getTarget (it->second) != nullptr) {
	return it->second;
    }
    using Player = WallpaperEngine::VideoPlayback::MPV::GLPlayer;
    // nothing for layers whose texture is not a video: the members then do nothing and read 0
    const auto player = [this, objectId] () -> Player* {
	const CImage* image = this->imageOf (objectId);
	return image != nullptr && image->getTexture () != nullptr ? image->getTexture ()->videoPlayer () : nullptr;
    };

    auto target = std::make_unique<ScriptTarget> ("videotexture");
    const ScriptTarget* layerTarget = this->m_engine->getTarget (layer);
    target->label = layerTarget != nullptr ? layerTarget->label : std::string ();
    target->layer = layer;
    target->property ("duration", [player] () -> ScriptValue {
	const Player* video = player ();
	return video != nullptr ? video->getDuration () : 0.0;
    });
    target->property (
	"rate",
	[player] () -> ScriptValue {
	    const Player* video = player ();
	    return video != nullptr ? video->getSpeed () : 1.0;
	},
	[player] (const ScriptValue& value) {
	    if (Player* video = player (); video != nullptr && isDefined (value)) {
		video->setSpeed (toNumber (value, 1.0));
	    }
	}
    );
    target->property (
	"loop",
	[player] () -> ScriptValue {
	    const Player* video = player ();
	    return video == nullptr || video->getLoop ();
	},
	[player] (const ScriptValue& value) {
	    if (Player* video = player (); video != nullptr && isDefined (value)) {
		video->setLoop (toBool (value));
	    }
	}
    );
    target->method ("play", [player] (const Arguments&) -> ScriptValue {
	if (Player* video = player ()) {
	    // from the start again when it had reached its end
	    if (video->isEnded ()) {
		video->seek (0.0);
	    }
	    video->clearPaused ();
	}
	return nothing ();
    });
    target->method ("pause", [player] (const Arguments&) -> ScriptValue {
	if (Player* video = player ()) {
	    video->setPaused ();
	}
	return nothing ();
    });
    target->method ("stop", [player] (const Arguments&) -> ScriptValue {
	if (Player* video = player ()) {
	    video->setPaused ();
	    video->seek (0.0);
	}
	return nothing ();
    });
    target->method ("isPlaying", [player] (const Arguments&) -> ScriptValue {
	const Player* video = player ();
	return video != nullptr && !video->isPaused () && !video->isEnded ();
    });
    target->method ("getCurrentTime", [player] (const Arguments&) -> ScriptValue {
	const Player* video = player ();
	return video != nullptr ? video->getPosition () : 0.0;
    });
    target->method ("setCurrentTime", [player] (const Arguments& arguments) -> ScriptValue {
	if (Player* video = player (); video != nullptr && !arguments.empty ()) {
	    video->seek (toNumber (arguments[0]));
	}
	return nothing ();
    });
    target->method ("addEndedCallback", [this, objectId] (const Arguments& arguments) -> ScriptValue {
	if (!arguments.empty ()) {
	    if (const auto* callback = std::get_if<ScriptCallback> (&arguments[0])) {
		this->m_videoEnded.emplace_back (objectId, callback->id);
	    }
	}
	return nothing ();
    });

    const int handle = this->m_engine->addTarget (std::move (target));
    this->m_videoTextures[layer] = handle;
    return handle;
}
