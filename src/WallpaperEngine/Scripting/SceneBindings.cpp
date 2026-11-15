#include "SceneBindings.h"

#include <cstdlib>
#include <functional>

#include "WallpaperEngine/Application/Determinism.h"
#include "WallpaperEngine/Assets/AssetLoadException.h"
#include "WallpaperEngine/Audio/AudioContext.h"
#include "WallpaperEngine/Audio/Drivers/Recorders/PlaybackRecorder.h"
#include "WallpaperEngine/Data/Model/Object.h"
#include "WallpaperEngine/Data/Model/Project.h"
#include "WallpaperEngine/Data/Model/Property.h"
#include "WallpaperEngine/Data/Model/UserSetting.h"
#include "WallpaperEngine/Data/Model/Wallpaper.h"
#include "WallpaperEngine/Input/InputContext.h"
#include "WallpaperEngine/Input/MouseInput.h"
#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/Media/MediaSource.h"
#include "WallpaperEngine/Render/CObject.h"
#include "WallpaperEngine/Render/Wallpapers/CScene.h"

using namespace WallpaperEngine::Scripting;
using namespace WallpaperEngine::Data::Model;
using WallpaperEngine::Render::Wallpapers::CScene;

extern float g_Time;
extern float g_TimeLast;
extern float g_Daytime;

namespace {
using As = ScriptTarget::As;

void bindValue (ScriptTarget& target, const char* name, const UserSettingUniquePtr& setting, const As as = As::Stored) {
    if (setting != nullptr && setting->value != nullptr) {
	target.value (name, *setting->value, as);
    }
}

/** Where a wallpaper's script storage lives; one file per wallpaper */
std::optional<std::filesystem::path> storageFileFor (const Project& project, const std::string& title) {
    if (WallpaperEngine::Application::Determinism::get ().enabled) {
	// test renders start from nothing and leave nothing behind
	return std::nullopt;
    }
    std::filesystem::path base;
    if (const char* data = std::getenv ("XDG_DATA_HOME"); data != nullptr && *data != '\0') {
	base = data;
    } else if (const char* home = std::getenv ("HOME"); home != nullptr && *home != '\0') {
	base = std::filesystem::path (home) / ".local" / "share";
    } else {
	return std::nullopt;
    }

    std::string name = project.workshopId;
    if (name.empty () || name == "0") {
	// local projects: a readable name plus a number that tells same-titled ones apart
	for (const char c : title) {
	    name += std::isalnum (static_cast<unsigned char> (c)) ? c : '_';
	}
	name += "-" + std::to_string (std::hash<std::string> {}(title) % 1000000);
    }
    return base / "linux-wallpaperengine" / "scenestorage" / (name + ".json");
}
} // namespace

SceneBindings::SceneBindings (CScene& scene) : m_scene (scene) {
    this->m_engine = std::make_unique<ScriptEngine> (this->makeHost ());

    for (const auto& property : scene.getScene ().project.properties | std::views::values) {
	if (property == nullptr) {
	    continue;
	}
	this->m_stopListening.push_back (property->listen ([this] (const DynamicValue&, DynamicValue::UpdateSource) {
	    this->m_userPropertiesChanged = true;
	}));
    }

    // media players report from their own thread: the events wait for the next frame
    auto& media = scene.getContext ().getMediaSource ();
    using MediaInfo = WallpaperEngine::Media::MediaSource::MediaInfo;
    this->m_stopListening.push_back (media.addMetadataListener ([this] (const MediaInfo& info) {
	const std::lock_guard lock (this->m_pendingLock);
	this->m_pending.emplace_back (
	    ScriptEngine::Event::MediaPropertiesChanged,
	    makeRecord (
		{
		    { "title", info.title },
		    { "artist", info.artist },
		    { "subTitle", std::string () },
		    { "albumTitle", info.album },
		    { "albumArtist", std::string () },
		    { "genres", std::string () },
		    { "contentType", std::string ("music") },
		}
	    )
	);
	this->m_pending.emplace_back (
	    ScriptEngine::Event::MediaPlaybackChanged,
	    makeRecord ({ { "state", static_cast<double> (info.playbackState) } })
	);
	this->m_pending.emplace_back (
	    ScriptEngine::Event::MediaTimelineChanged,
	    makeRecord ({ { "position", info.position }, { "duration", info.duration } })
	);
    }));
    this->m_stopListening.push_back (media.addAlbumArtListener ([this] (const MediaInfo& info) {
	const std::lock_guard lock (this->m_pendingLock);
	// the colours of the cover are not worked out yet: neutral ones
	this->m_pending.emplace_back (
	    ScriptEngine::Event::MediaThumbnailChanged,
	    makeRecord (
		{
		    { "hasThumbnail", info.url.has_value () },
		    { "primaryColor", glm::vec3 (0.12f) },
		    { "secondaryColor", glm::vec3 (0.0f) },
		    { "tertiaryColor", glm::vec3 (0.25f) },
		    { "textColor", glm::vec3 (1.0f) },
		    { "highContrastColor", glm::vec3 (1.0f) },
		}
	    )
	);
    }));
}

SceneBindings::~SceneBindings () {
    for (const auto& stop : this->m_stopListening) {
	if (stop) {
	    stop ();
	}
    }
    // scripts' `destroy` may still use the scene
    this->m_engine.reset ();
}

ScriptHost SceneBindings::makeHost () {
    CScene& scene = this->m_scene;
    ScriptHost host;

    host.read = [&scene] (const std::string& path) -> std::optional<std::string> {
	try {
	    return scene.getAssetLocator ().readString (path);
	} catch (const std::exception&) {
	    return std::nullopt;
	}
    };

    host.environment = [&scene] (const std::string& name) -> ScriptValue {
	if (name == "frametime") {
	    return static_cast<double> (std::max (0.0f, g_Time - g_TimeLast));
	}
	if (name == "runtime") {
	    return static_cast<double> (g_Time);
	}
	if (name == "timeOfDay") {
	    return static_cast<double> (g_Daytime);
	}
	if (name == "screenResolution") {
	    return scene.getScreenSize ();
	}
	if (name == "canvasSize") {
	    return glm::vec2 (scene.getWidth (), scene.getHeight ());
	}
	if (name == "screensaver") {
	    return false;
	}
	if (name == "cursorWorldPosition") {
	    const glm::vec2 pointer = scene.getPointerScene () * glm::vec2 (scene.getWidth (), scene.getHeight ());
	    return glm::vec3 (pointer, 0.0f);
	}
	if (name == "cursorScreenPosition") {
	    // pixels from the top left corner of the screen
	    const glm::vec2 pointer = *scene.getMousePositionNormalized ();
	    return glm::vec2 (pointer.x, 1.0f - pointer.y) * scene.getScreenSize ();
	}
	if (name == "cursorLeftDown") {
	    return scene.getContext ().getInputContext ().getMouseInput ().leftClick ()
		== WallpaperEngine::Input::MouseClickStatus::Clicked;
	}
	return std::monostate ();
    };

    host.audio = [&scene] (const int resolution, float* left, float* right, float* average) {
	const auto& recorder = scene.getAudioContext ().getRecorder ();
	const float* sourceLeft = resolution == 16 ? recorder.audio16Left
	    : resolution == 32                     ? recorder.audio32Left
						   : recorder.audio64Left;
	const float* sourceRight = resolution == 16 ? recorder.audio16Right
	    : resolution == 32                      ? recorder.audio32Right
						    : recorder.audio64Right;
	for (int i = 0; i < resolution; i++) {
	    left[i] = sourceLeft[i];
	    right[i] = sourceRight[i];
	    average[i] = (sourceLeft[i] + sourceRight[i]) * 0.5f;
	}
    };

    host.userProperties = [this] () -> std::optional<std::string> {
	if (!this->m_userPropertiesChanged) {
	    return std::nullopt;
	}
	this->m_userPropertiesChanged = false;
	return this->userPropertiesJson ();
    };

    host.asset = [] (const std::string& file, bool) { return file; };
    host.shortcut = [] (const std::string&) { return false; };

    const Project& project = scene.getScene ().project;
    host.storageFile = storageFileFor (project, project.title);
    host.screen = scene.getScreenName ();
    return host;
}

std::string SceneBindings::userPropertiesJson () const {
    nlohmann::json out = nlohmann::json::object ();
    for (const auto& [name, property] : this->m_scene.getScene ().project.properties) {
	if (property == nullptr) {
	    continue;
	}
	nlohmann::json entry = nlohmann::json::object ();
	if (property->is<PropertyColor> ()) {
	    entry["type"] = "color";
	    entry["value"] = toText (fromDynamic (*property, 1.0f, 3));
	} else if (property->is<PropertyBoolean> ()) {
	    entry["type"] = "bool";
	    entry["value"] = property->getBool ();
	} else if (property->is<PropertySlider> ()) {
	    entry["type"] = "slider";
	    entry["value"] = property->getFloat ();
	} else {
	    entry["type"] = property->is<PropertyCombo> () ? "combo" : "text";
	    switch (property->getType ()) {
		case DynamicValue::Boolean:
		    entry["value"] = property->getBool ();
		    break;
		case DynamicValue::Int:
		    entry["value"] = property->getInt ();
		    break;
		case DynamicValue::Float:
		    entry["value"] = property->getFloat ();
		    break;
		default:
		    entry["value"] = property->getString ();
		    break;
	    }
	}
	out[name] = std::move (entry);
    }
    return out.dump ();
}

int SceneBindings::handleOf (const int objectId) const {
    const auto it = this->m_handles.find (objectId);
    return it == this->m_handles.end () ? 0 : it->second;
}

const Object* SceneBindings::resolveLayer (const ScriptValue& value) const {
    const auto& objects = this->m_scene.getScene ().objects;
    if (const auto* reference = std::get_if<ScriptObjectRef> (&value)) {
	const auto it = this->m_objects.find (reference->handle);
	if (it == this->m_objects.end ()) {
	    return nullptr;
	}
	const auto* found = this->m_scene.getObject (it->second);
	return found != nullptr ? &found->getObject () : nullptr;
    }
    if (const auto* name = std::get_if<std::string> (&value)) {
	for (const auto& object : objects) {
	    if (object->name == *name && this->m_handles.contains (object->id)) {
		return object.get ();
	    }
	}
	return nullptr;
    }
    if (const auto* number = std::get_if<double> (&value)) {
	const auto index = static_cast<long long> (*number);
	if (index >= 0 && index < static_cast<long long> (objects.size ())) {
	    return objects[index].get ();
	}
    }
    return nullptr;
}

void SceneBindings::bind () {
    if (this->m_bound) {
	return;
    }
    this->m_bound = true;

    this->bindScene ();
    for (const auto& object : this->m_scene.getScene ().objects) {
	if (this->m_scene.getObject (object->id) == nullptr) {
	    continue;
	}
	this->bindLayer (*object);
    }
    this->m_engine->start ();
}

void SceneBindings::bindScene () {
    const auto& scene = this->m_scene.getScene ();
    auto target = std::make_unique<ScriptTarget> ("scene");
    target->label = scene.project.title;

    bindValue (*target, "bloom", scene.camera.bloom.enabled, As::Flag);
    bindValue (*target, "bloomstrength", scene.camera.bloom.strength);
    bindValue (*target, "bloomthreshold", scene.camera.bloom.threshold);
    bindValue (*target, "clearenabled", scene.colors.clearEnabled, As::Flag);
    bindValue (*target, "clearcolor", scene.colors.clear, As::Colour);
    bindValue (*target, "ambientcolor", scene.colors.ambient, As::Colour);
    bindValue (*target, "skylightcolor", scene.colors.skylight, As::Colour);
    bindValue (*target, "fov", scene.camera.projection.fov);
    bindValue (*target, "nearz", scene.camera.projection.nearz);
    bindValue (*target, "farz", scene.camera.projection.farz);
    bindValue (*target, "camerafade", scene.camera.fade, As::Flag);
    bindValue (*target, "camerashake", scene.camera.shake.enabled, As::Flag);
    bindValue (*target, "camerashakespeed", scene.camera.shake.speed);
    bindValue (*target, "camerashakeamplitude", scene.camera.shake.amplitude);
    bindValue (*target, "camerashakeroughness", scene.camera.shake.roughness);
    bindValue (*target, "cameraparallax", scene.camera.parallax.enabled, As::Flag);
    bindValue (*target, "cameraparallaxamount", scene.camera.parallax.amount);
    bindValue (*target, "cameraparallaxdelay", scene.camera.parallax.delay);
    bindValue (*target, "cameraparallaxmouseinfluence", scene.camera.parallax.mouseInfluence);

    const auto reference = [this] (const Object* object) -> ScriptValue {
	const int handle = object != nullptr ? this->handleOf (object->id) : 0;
	return handle != 0 ? ScriptValue (ScriptObjectRef { handle }) : ScriptValue (std::monostate ());
    };

    target->method ("getLayer", [this, reference] (const std::vector<ScriptValue>& arguments) -> ScriptValue {
	return arguments.empty () ? ScriptValue (std::monostate ()) : reference (this->resolveLayer (arguments[0]));
    });
    target->method ("getLayerByID", [this, reference] (const std::vector<ScriptValue>& arguments) -> ScriptValue {
	if (arguments.empty ()) {
	    return std::monostate ();
	}
	const int id = static_cast<int> (toNumber (arguments[0], -1.0));
	const auto* found = this->m_scene.getObject (id);
	return reference (found != nullptr ? &found->getObject () : nullptr);
    });
    target->method ("getLayerCount", [this] (const std::vector<ScriptValue>&) -> ScriptValue {
	return static_cast<double> (this->m_handles.size ());
    });
    target->method ("enumerateLayers", [this, reference] (const std::vector<ScriptValue>&) -> ScriptValue {
	std::vector<ScriptValue> layers;
	for (const auto& object : this->m_scene.getScene ().objects) {
	    if (this->m_handles.contains (object->id)) {
		layers.push_back (reference (object.get ()));
	    }
	}
	return makeList (std::move (layers));
    });
    target->method ("getLayerIndex", [this] (const std::vector<ScriptValue>& arguments) -> ScriptValue {
	const Object* wanted = arguments.empty () ? nullptr : this->resolveLayer (arguments[0]);
	double index = 0.0;
	for (const auto& object : this->m_scene.getScene ().objects) {
	    if (object.get () == wanted) {
		return index;
	    }
	    if (this->m_handles.contains (object->id)) {
		index += 1.0;
	    }
	}
	return -1.0;
    });

    const int handle = this->m_engine->addTarget (std::move (target));
    if (handle != ScriptEngine::SceneHandle) {
	sLog.exception ("The scene must be the first object scripts are told about");
    }
}

int SceneBindings::bindLayer (const Object& object) {
    auto target = std::make_unique<ScriptTarget> ("layer");
    target->label = object.name;
    const int id = object.id;

    // the scene data is ours to change: scripts rename layers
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

    if (object.is<Image> ()) {
	const auto* image = object.as<Image> ();
	bindValue (*target, "scale", image->scale);
	bindValue (*target, "angles", image->angles, As::Degrees);
	bindValue (*target, "visible", image->visible, As::Flag);
	bindValue (*target, "parallaxDepth", image->parallaxDepth);
	bindValue (*target, "alpha", image->alpha);
	bindValue (*target, "color", image->color, As::Colour);
	bindValue (*target, "brightness", image->brightness);
	target->property ("size", [image] () -> ScriptValue { return image->size; });
	target->property ("alignment", [image] () -> ScriptValue { return image->alignment; });
    } else if (object.is<Text> ()) {
	const auto* text = object.as<Text> ();
	bindValue (*target, "scale", text->scale);
	bindValue (*target, "angles", text->angles, As::Degrees);
	bindValue (*target, "visible", text->visible, As::Flag);
	bindValue (*target, "parallaxDepth", text->parallaxDepth);
	bindValue (*target, "alpha", text->alpha);
	bindValue (*target, "color", text->color, As::Colour);
	bindValue (*target, "text", text->text, As::Text);
	bindValue (*target, "pointsize", text->pointSize);
	bindValue (*target, "opaquebackground", text->style.background, As::Flag);
	bindValue (*target, "backgroundcolor", text->style.backgroundColor, As::Colour);
    } else if (object.is<Particle> ()) {
	const auto* particle = object.as<Particle> ();
	bindValue (*target, "scale", particle->scale);
	bindValue (*target, "angles", particle->angles, As::Degrees);
	bindValue (*target, "visible", particle->visible, As::Flag);
	bindValue (*target, "parallaxDepth", particle->parallaxDepth);
    } else {
	bindValue (*target, "scale", object.groupScale);
	bindValue (*target, "angles", object.groupAngles, As::Degrees);
	bindValue (*target, "visible", object.groupVisible, As::Flag);
    }

    target->method ("getParent", [this, id] (const std::vector<ScriptValue>&) -> ScriptValue {
	const auto* self = this->m_scene.getObject (id);
	if (self == nullptr || !self->getObject ().parent.has_value ()) {
	    return std::monostate ();
	}
	const int parent = this->handleOf (self->getObject ().parent.value ());
	return parent != 0 ? ScriptValue (ScriptObjectRef { parent }) : ScriptValue (std::monostate ());
    });
    target->method ("getChildren", [this, id] (const std::vector<ScriptValue>&) -> ScriptValue {
	std::vector<ScriptValue> children;
	for (const auto& other : this->m_scene.getScene ().objects) {
	    if (other->parent.has_value () && other->parent.value () == id) {
		if (const int handle = this->handleOf (other->id); handle != 0) {
		    children.emplace_back (ScriptObjectRef { handle });
		}
	    }
	}
	return makeList (std::move (children));
    });

    const int handle = this->m_engine->addTarget (std::move (target));
    this->m_handles[id] = handle;
    this->m_objects[handle] = id;

    if (object.is<Image> ()) {
	this->bindEffects (handle, *object.as<Image> ());
    } else if (object.is<Text> () && object.as<Text> ()->effectLayer != nullptr) {
	// a text layer's effects run on the layer that draws it
	this->bindEffects (handle, *object.as<Text> ()->effectLayer);
    }
    return handle;
}

void SceneBindings::bindEffects (const int layer, const Image& image) {
    const std::string layerName = this->m_engine->getTarget (layer)->label;

    for (const auto& effect : image.effects) {
	if (effect == nullptr) {
	    continue;
	}
	auto target = std::make_unique<ScriptTarget> ("effect");
	target->label = layerName + "/" + effect->name;
	target->layer = layer;
	auto* mutableEffect = effect.get ();
	target->property ("name", [mutableEffect] () -> ScriptValue { return mutableEffect->name; });
	bindValue (*target, "visible", effect->visible, As::Flag);
	this->m_engine->addTarget (std::move (target));

	// the values an effect's passes are given: scripts attached to one see its material
	int index = 0;
	for (const auto& pass : effect->passOverrides) {
	    if (pass == nullptr) {
		continue;
	    }
	    auto material = std::make_unique<ScriptTarget> ("material");
	    material->label = layerName + "/" + effect->name + "/" + std::to_string (index++);
	    material->layer = layer;
	    for (const auto& [name, setting] : pass->constants) {
		if (setting != nullptr && setting->value != nullptr) {
		    material->value (name, *setting->value);
		}
	    }
	    if (!material->propertyNames.empty ()) {
		this->m_engine->addTarget (std::move (material));
	    }
	}
    }
}

void SceneBindings::tick () {
    std::deque<std::pair<ScriptEngine::Event, ScriptValue>> pending;
    {
	const std::lock_guard lock (this->m_pendingLock);
	pending.swap (this->m_pending);
    }
    for (const auto& [event, argument] : pending) {
	this->m_engine->dispatch (event, { argument });
    }
    this->m_engine->tick ();
}
