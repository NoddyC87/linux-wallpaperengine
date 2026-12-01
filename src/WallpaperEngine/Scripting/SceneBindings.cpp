#include "SceneBindings.h"

#include "WallpaperEngine/Render/PuppetRig.h"

#include "ScriptLocale.h"
#include "WallpaperEngine/Data/Model/KeyframeAnimation.h"
#include "WallpaperEngine/Render/Camera.h"
#include "WallpaperEngine/Render/Objects/CImage.h"
#include "WallpaperEngine/Render/Objects/CModel.h"
#include "WallpaperEngine/VideoPlayback/MPV/GLPlayer.h"

#include <cstdlib>
#include <functional>

#include "WallpaperEngine/Application/Determinism.h"
#include "WallpaperEngine/Application/UserShortcut.h"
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
using WallpaperEngine::Render::Objects::CImage;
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

    for (const auto& [name, property] : scene.getScene ().project.properties) {
	if (property == nullptr) {
	    continue;
	}
	this->m_stopListening.push_back (property->listen ([this,
							    name] (const DynamicValue&, DynamicValue::UpdateSource) {
	    this->m_userPropertiesChanged = true;
	    this->m_changedProperties.insert (name);
	}));
    }

    // animations report the events they pass while they are stepped: scripts hear at their turn
    this->m_stopListening.push_back (AnimationRegistry::listen ([this] (DynamicValue& value, const std::string& name) {
	if (this->m_bound) {
	    this->m_animationEvents.emplace_back (&value, name);
	}
    }));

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
	    return scene.getContext ().getApp ().getContext ().settings.general.screensaver;
	}
	if (name == "cursorWorldPosition") {
	    if (scene.isPerspective ()) {
		// a 3D scene has no plane of its own: where the line of sight meets the ground
		// plane (z = 0), or a point one unit along it when it never does
		glm::vec3 origin, direction;
		scene.getCamera ().pointerRay (scene.getPointerScene (), origin, direction);
		const float t = std::abs (direction.z) > 1e-6f ? -origin.z / direction.z : -1.0f;
		return origin + direction * (t > 0.0f ? t : 1.0f);
	    }
	    const glm::vec2 pointer = scene.getPointerScene () * glm::vec2 (scene.getWidth (), scene.getHeight ());
	    return glm::vec3 (pointer, 0.0f);
	}
	if (name == "cursorScreenPosition") {
	    // pixels from the top left corner of the screen
	    const glm::vec2 pointer = *scene.getMousePositionNormalized ();
	    return glm::vec2 (pointer.x, 1.0f - pointer.y) * scene.getScreenSize ();
	}
	if (name == "cursorLeftDown") {
	    return scene.isPointerDown ();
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
	return this->userPropertiesJson (nullptr);
    };

    host.allUserProperties = [this] () { return this->userPropertiesJson (nullptr); };
    host.generalSettings = [] () {
	// the language of the application, as a lower-case tag ("en-us")
	std::string language = userLocale ();
	std::ranges::transform (language, language.begin (), [] (const unsigned char c) { return std::tolower (c); });
	return nlohmann::json ({ { "language", language } }).dump ();
    };

    host.asset = [] (const std::string& file, bool) { return file; };
    // engine.openUserShortcut (name): opens what the user bound to that usershortcut property
    host.shortcut = [this] (const std::string& name) {
	const auto& properties = this->m_scene.getScene ().project.properties;
	const auto property = properties.find (name);
	if (property == properties.end () || property->second == nullptr) {
	    return false;
	}
	const auto shortcut = WallpaperEngine::Application::UserShortcut::parse (property->second->getString ());
	return shortcut.has_value () && WallpaperEngine::Application::UserShortcut::run (*shortcut);
    };
    host.modelData = [this] (const ModelDataChange& change) { return this->changeModelData (change); };

    const Project& project = scene.getScene ().project;
    host.storageFile = storageFileFor (project, project.title);
    host.screen = scene.getScreenName ();
    return host;
}

std::string SceneBindings::userPropertiesJson (const std::set<std::string>* only) const {
    nlohmann::json out = nlohmann::json::object ();
    for (const auto& [name, property] : this->m_scene.getScene ().project.properties) {
	if (property == nullptr || (only != nullptr && !only->contains (name))) {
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

ScriptValue SceneBindings::reference (const Object* object) const {
    const int handle = object != nullptr ? this->handleOf (object->id) : 0;
    return handle != 0 ? ScriptValue (ScriptObjectRef { handle }) : ScriptValue (std::monostate ());
}

const Object* SceneBindings::resolveLayer (const ScriptValue& value) const {
    const auto& objects = this->m_scene.getScene ().objects;
    if (const auto* given = std::get_if<ScriptObjectRef> (&value)) {
	const auto it = this->m_objects.find (given->handle);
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
    this->m_cameraStart = this->m_scene.getScene ().camera.configuration.eye;

    this->bindScene ();
    // by index: scripts add layers while the others are still being described
    const auto& objects = this->m_scene.getScene ().objects;
    const size_t count = objects.size ();
    for (size_t i = 0; i < count && i < objects.size (); i++) {
	if (this->m_scene.getObject (objects[i]->id) != nullptr) {
	    this->bindLayer (*objects[i]);
	}
    }
    this->m_engine->start ();
    this->destroyPending ();
}

ScriptValue SceneBindings::createLayer (const std::vector<ScriptValue>& arguments) {
    if (arguments.empty ()) {
	return std::monostate ();
    }
    // a file of the wallpaper (a model is an image layer, a particle file a particle system), or
    // a layer written out the way scene files do
    const auto fromFile = [] (const std::string& file) {
	nlohmann::json description = nlohmann::json::object ();
	description[file.starts_with ("particles/") ? "particle" : "image"] = file;
	return description;
    };
    nlohmann::json description;
    if (const auto* file = std::get_if<std::string> (&arguments[0])) {
	description = fromFile (*file);
    } else if (const auto* given = std::get_if<nlohmann::json> (&arguments[0])) {
	if (given->is_string ()) {
	    description = fromFile (given->get<std::string> ());
	} else if (given->is_object ()) {
	    description = *given;
	}
    }
    if (!description.is_object ()) {
	return std::monostate ();
    }
    if (!description.contains ("name")) {
	description["name"] = "";
    }

    const Object* created = this->m_scene.addLayer (description.dump ());
    if (created == nullptr) {
	return std::monostate ();
    }
    return ScriptObjectRef { this->bindLayer (*created) };
}

ScriptValue SceneBindings::destroyLayer (const std::vector<ScriptValue>& arguments) {
    const Object* layer = arguments.empty () ? nullptr : this->resolveLayer (arguments[0]);
    if (layer == nullptr) {
	return false;
    }
    if (std::ranges::find (this->m_pendingDestroy, layer->id) == this->m_pendingDestroy.end ()) {
	this->m_pendingDestroy.push_back (layer->id);
    }
    return true;
}

void SceneBindings::destroyPending () {
    // removing a layer runs its scripts' `destroy`, which may remove more
    while (!this->m_pendingDestroy.empty ()) {
	const int id = this->m_pendingDestroy.back ();
	this->m_pendingDestroy.pop_back ();
	if (const int handle = this->handleOf (id); handle != 0) {
	    this->m_engine->removeTarget (handle);
	    this->m_handles.erase (id);
	    this->m_objects.erase (handle);
	    this->m_textureAnimations.erase (handle);
	    this->m_particleInstances.erase (handle);
	}
	this->m_scene.removeLayer (id);
    }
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

    using Arguments = std::vector<ScriptValue>;
    target->method ("getLayer", [this] (const Arguments& arguments) -> ScriptValue {
	return arguments.empty () ? ScriptValue (std::monostate ())
				  : this->reference (this->resolveLayer (arguments[0]));
    });
    target->method ("getLayerByID", [this] (const Arguments& arguments) -> ScriptValue {
	if (arguments.empty ()) {
	    return std::monostate ();
	}
	const int id = static_cast<int> (toNumber (arguments[0], -1.0));
	const auto* found = this->m_scene.getObject (id);
	return this->reference (found != nullptr ? &found->getObject () : nullptr);
    });
    target->method ("getLayerCount", [this] (const Arguments&) -> ScriptValue {
	return static_cast<double> (this->m_scene.getScene ().objects.size ());
    });
    target->method ("enumerateLayers", [this] (const Arguments&) -> ScriptValue {
	std::vector<ScriptValue> layers;
	for (const auto& object : this->m_scene.getScene ().objects) {
	    if (this->m_handles.contains (object->id)) {
		layers.push_back (this->reference (object.get ()));
	    }
	}
	return makeList (std::move (layers));
    });
    target->method ("getLayerIndex", [this] (const Arguments& arguments) -> ScriptValue {
	const Object* wanted = arguments.empty () ? nullptr : this->resolveLayer (arguments[0]);
	double index = 0.0;
	for (const auto& object : this->m_scene.getScene ().objects) {
	    if (object.get () == wanted) {
		return index;
	    }
	    index += 1.0;
	}
	return -1.0;
    });
    target->method ("createLayer", [this] (const Arguments& arguments) { return this->createLayer (arguments); });
    target->method ("destroyLayer", [this] (const Arguments& arguments) { return this->destroyLayer (arguments); });
    target->method ("sortLayer", [this] (const Arguments& arguments) -> ScriptValue {
	const Object* layer = arguments.empty () ? nullptr : this->resolveLayer (arguments[0]);
	if (layer == nullptr || arguments.size () < 2) {
	    return false;
	}
	const double index = std::max (0.0, toNumber (arguments[1]));
	return this->m_scene.moveLayer (layer->id, static_cast<size_t> (index));
    });
    target->method ("getInitialLayerConfig", [this] (const Arguments& arguments) -> ScriptValue {
	const Object* layer = arguments.empty () ? nullptr : this->resolveLayer (arguments[0]);
	if (layer == nullptr || layer->source == nullptr) {
	    return std::monostate ();
	}
	nlohmann::json description = nlohmann::json::parse (*layer->source, nullptr, false);
	return description.is_discarded () ? ScriptValue (std::monostate ()) : ScriptValue (std::move (description));
    });

    target->method ("getCameraTransforms", [this] (const Arguments&) -> ScriptValue {
	const auto& camera = this->m_scene.getScene ().camera;
	return makeRecord (
	    {
		{ "eye", camera.configuration.eye },
		{ "center", camera.configuration.center },
		{ "up", camera.configuration.up },
		{ "zoom", static_cast<double> (camera.zoom->value->getFloat ()) },
	    }
	);
    });
    target->method ("setCameraTransforms", [this] (const Arguments& arguments) -> ScriptValue {
	const auto* given = arguments.empty () ? nullptr : std::get_if<nlohmann::json> (&arguments[0]);
	if (given == nullptr || !given->is_object ()) {
	    return std::monostate ();
	}
	// the scene data is ours to change
	auto& camera = const_cast<SceneData::Camera&> (this->m_scene.getScene ().camera);
	const auto vector = [given] (const char* name, glm::vec3& out) {
	    // vectors arrive the way scene files write them
	    if (const auto it = given->find (name); it != given->end () && it->is_string ()) {
		out = glm::vec3 (toVector (ScriptValue (it->get<std::string> ())));
	    }
	};
	vector ("eye", camera.configuration.eye);
	vector ("center", camera.configuration.center);
	vector ("up", camera.configuration.up);
	if (const auto zoom = given->find ("zoom"); zoom != given->end () && zoom->is_number ()) {
	    camera.zoom->value->update (zoom->get<float> (), DynamicValue::UpdateSource::Script);
	}
	// a flat scene is looked at straight on: moving the camera slides the scene; a 3D
	// scene's camera reads its place every frame
	if (!this->m_scene.isPerspective ()) {
	    this->m_scene.getCamera ().setPan (glm::vec2 (camera.configuration.eye - this->m_cameraStart));
	}
	return std::monostate ();
    });
    this->addAnimationMethod (*target, 0);

    const int handle = this->m_engine->addTarget (std::move (target));
    if (handle != ScriptEngine::SceneHandle) {
	sLog.exception ("The scene must be the first object scripts are told about");
    }
}

void SceneBindings::addAnimationMethod (ScriptTarget& target, const int handle) {
    target.method ("getAnimation", [this, handle] (const std::vector<ScriptValue>& arguments) {
	return this->findAnimation (handle, arguments);
    });
}

ScriptValue SceneBindings::findAnimation (const int handle, const std::vector<ScriptValue>& arguments) {
    const bool named = !arguments.empty () && std::holds_alternative<std::string> (arguments[0]);
    if (!named) {
	// the animation of the value the running script is attached to
	DynamicValue* value = this->m_engine->currentValue ();
	if (value == nullptr || !value->hasAnimation ()) {
	    return std::monostate ();
	}
	const ScriptTarget* owner = this->m_engine->getTarget (this->m_engine->currentObject ());
	return ScriptObjectRef { this->animationTarget (*value, owner != nullptr ? owner->layer : 0) };
    }

    const std::string& name = std::get<std::string> (arguments[0]);
    const auto search = [&] (const ScriptTarget& target) -> DynamicValue* {
	for (const auto& property : target.properties | std::views::values) {
	    if (property.value != nullptr && property.value->hasAnimation ()
		&& property.value->getAnimation ()->name == name) {
		return property.value;
	    }
	}
	return nullptr;
    };
    // the object's own values first, then what belongs to it, then (for the scene) everything
    const auto& targets = this->m_engine->targets ();
    if (const auto own = targets.find (handle); own != targets.end ()) {
	if (DynamicValue* value = search (*own->second)) {
	    return ScriptObjectRef { this->animationTarget (*value, own->second->layer) };
	}
    }
    for (const auto& [other, target] : targets) {
	if (handle != 0 && target->layer != handle) {
	    continue;
	}
	if (DynamicValue* value = search (*target)) {
	    return ScriptObjectRef { this->animationTarget (*value, target->layer) };
	}
    }
    return std::monostate ();
}

int SceneBindings::animationTarget (DynamicValue& value, const int layer) {
    if (const auto it = this->m_animations.find (&value);
	it != this->m_animations.end () && this->m_engine->getTarget (it->second) != nullptr) {
	return it->second;
    }
    using Arguments = std::vector<ScriptValue>;
    DynamicValue* animated = &value;
    const auto animation = value.getAnimation ();

    auto target = std::make_unique<ScriptTarget> ("animation");
    target->label = animation->name;
    target->layer = layer;
    target->property ("fps", [animation] () -> ScriptValue { return static_cast<double> (animation->fps); });
    target->property ("frameCount", [animation] () -> ScriptValue { return static_cast<double> (animation->length); });
    target->property ("duration", [animation] () -> ScriptValue {
	return static_cast<double> (animation->duration ());
    });
    target->property ("name", [animation] () -> ScriptValue { return animation->name; });
    target->property (
	"rate", [animated] () -> ScriptValue { return static_cast<double> (animated->getPlayback ().rate); },
	[animated] (const ScriptValue& rate) {
	    if (isDefined (rate)) {
		animated->getPlayback ().rate = static_cast<float> (toNumber (rate, 1.0));
	    }
	}
    );
    target->method ("play", [animated] (const Arguments&) -> ScriptValue {
	auto& playback = animated->getPlayback ();
	if (playback.finished) {
	    playback.position = 0.0f;
	    playback.finished = false;
	}
	playback.paused = false;
	return std::monostate ();
    });
    target->method ("pause", [animated] (const Arguments&) -> ScriptValue {
	animated->getPlayback ().paused = true;
	return std::monostate ();
    });
    target->method ("stop", [animated] (const Arguments&) -> ScriptValue {
	auto& playback = animated->getPlayback ();
	playback.paused = true;
	playback.position = 0.0f;
	playback.reversing = false;
	playback.finished = false;
	return std::monostate ();
    });
    target->method ("isPlaying", [animated] (const Arguments&) -> ScriptValue {
	const auto& playback = animated->getPlayback ();
	return !playback.paused && !playback.finished;
    });
    target->method ("getFrame", [animated, animation] (const Arguments&) -> ScriptValue {
	return static_cast<double> (animated->getPlayback ().position * animation->fps);
    });
    target->method ("setFrame", [animated, animation] (const Arguments& arguments) -> ScriptValue {
	if (!arguments.empty () && animation->fps > 0.0f) {
	    const float seconds = static_cast<float> (toNumber (arguments[0])) / animation->fps;
	    animated->getPlayback ().position = glm::clamp (seconds, 0.0f, animation->duration ());
	    animated->getPlayback ().finished = false;
	}
	return std::monostate ();
    });

    const int handle = this->m_engine->addTarget (std::move (target));
    this->m_animations[&value] = handle;
    return handle;
}

namespace {
/**
 * Whether the pointer is on a layer: image and text layers by their rectangle, models by the box
 * around them. `point` is the pointer in a flat scene's own units; a 3D scene is tested along
 * the line of sight through the pointer. `world` is where the pointer meets the layer in the
 * scene, `local` the same on the layer: from 0 to the size of an image or text layer, and in a
 * model's own space.
 */
bool hitLayer (const CScene& scene, const Object& object, const glm::vec2& point, glm::vec3& world, glm::vec3& local) {
    glm::vec2 size (0.0f);
    glm::vec3 boxMin (0.0f), boxMax (0.0f);
    const bool flat = object.is<Image> () || object.is<Text> ();
    if (object.is<Image> ()) {
	size = object.as<Image> ()->size;
    } else if (object.is<Text> ()) {
	size = object.as<Text> ()->size;
    } else if (
	!object.is<ModelLayer> ()
	|| !WallpaperEngine::Render::Objects::CModel::bounds (*object.as<ModelLayer> (), boxMin, boxMax)
    ) {
	return false;
    }
    if (flat) {
	boxMin = glm::vec3 (size * -0.5f, 0.0f);
	boxMax = glm::vec3 (size * 0.5f, 0.0f);
    }
    const glm::mat4 layer = scene.getWorldMatrix (object);
    if (std::abs (glm::determinant (layer)) < 1e-12f) {
	return false;
    }
    const glm::mat4 inverse = glm::inverse (layer);
    bool hit = false;

    if (scene.isPerspective ()) {
	glm::vec3 origin, direction;
	scene.getCamera ().pointerRay (scene.getPointerScene (), origin, direction);
	// the same line in the layer's space: a step of t there is a step of t in the scene
	const glm::vec3 from = glm::vec3 (inverse * glm::vec4 (origin, 1.0f));
	const glm::vec3 along = glm::vec3 (inverse * glm::vec4 (direction, 0.0f));
	float t = 0.0f;
	hit = WallpaperEngine::Render::Camera::rayHitsBox (from, along, boxMin, boxMax, t);
	local = from + along * t;
	world = origin + direction * t;
    } else {
	// the layer is drawn moved by the camera parallax; depth plays no part
	const glm::vec2 shown = point - scene.getParallaxOffset (object);
	local = glm::vec3 (inverse * glm::vec4 (shown, 0.0f, 1.0f));
	world = glm::vec3 (point, 0.0f);
	hit = local.x >= boxMin.x && local.x <= boxMax.x && local.y >= boxMin.y && local.y <= boxMax.y;
    }
    if (flat) {
	local += glm::vec3 (size * 0.5f, 0.0f);
    }
    return hit;
}
} // namespace

void SceneBindings::cursorEvents () {
    using Event = ScriptEngine::Event;
    ScriptEngine& engine = *this->m_engine;
    const bool listening = engine.handles (Event::CursorEnter) || engine.handles (Event::CursorLeave)
	|| engine.handles (Event::CursorMove) || engine.handles (Event::CursorClick)
	|| engine.handles (Event::CursorDown) || engine.handles (Event::CursorUp);
    if (!listening) {
	return;
    }

    const glm::vec2 point
	= this->m_scene.getPointerScene () * glm::vec2 (this->m_scene.getWidth (), this->m_scene.getHeight ());
    const bool down = this->m_scene.isPointerDown ();
    const bool moved = !this->m_cursorSeen || point != this->m_cursorLast;
    const bool pressed = down && !this->m_cursorDown;
    const bool released = !down && this->m_cursorDown;
    this->m_cursorSeen = true;
    this->m_cursorLast = point;
    this->m_cursorDown = down;

    // the layers under the pointer, the one drawn last first; ids, as scripts add and remove layers
    std::vector<int> order;
    for (const auto* drawn : this->m_scene.getObjectsByRenderOrder () | std::views::reverse) {
	order.push_back (drawn->getObject ().id);
    }
    glm::vec3 world (point, 0.0f);
    const auto send = [&] (const Event event, const int id, const glm::vec3& local) {
	const int handle = this->handleOf (id);
	if (handle == 0) {
	    return;
	}
	std::vector<std::pair<std::string, ScriptValue>> fields { { "worldPosition", world },
								  { "localPosition", local } };
	// a puppet: the bone whose box the pointer is on, by name (by number when it has none)
	if (auto* rig = this->rigOf (id); rig != nullptr && this->m_scene.getObject (id) != nullptr
	    && this->m_scene.getObject (id)->getObject ().is<Image> ()) {
	    const glm::vec2 size = this->m_scene.getObject (id)->getObject ().as<Image> ()->size;
	    if (const int bone = rig->hitBone (glm::vec2 (local) - size * 0.5f); bone >= 0) {
		const std::string& name = rig->model ().bones[bone].name;
		fields.emplace_back ("hitBox", name.empty () ? std::to_string (bone) : name);
	    }
	}
	// to the layer's own scripts and to the scripts of the scene itself
	engine.dispatch (event, { makeRecord (std::move (fields)) }, handle, true);
    };

    std::set<int> reached;
    for (const int id : order) {
	const auto* drawn = this->m_scene.getObject (id);
	if (drawn == nullptr || !drawn->getObject ().solid || !drawn->isEffectivelyVisible ()) {
	    continue;
	}
	const Object& object = drawn->getObject ();
	const bool stops = object.disablePropagation;
	glm::vec3 local (0.0f);
	const bool hit = hitLayer (this->m_scene, object, point, world, local);
	const bool held = this->m_cursorPressed.contains (id);
	reached.insert (id);

	if (hit) {
	    if (this->m_cursorHover.insert (id).second) {
		send (Event::CursorEnter, id, local);
	    }
	    if (moved) {
		send (Event::CursorMove, id, local);
	    }
	    if (pressed) {
		this->m_cursorPressed.insert (id);
		send (Event::CursorDown, id, local);
	    }
	    if (released) {
		send (Event::CursorUp, id, local);
		if (held) {
		    send (Event::CursorClick, id, local);
		}
	    }
	} else {
	    if (this->m_cursorHover.erase (id) > 0) {
		send (Event::CursorLeave, id, local);
	    }
	    // a layer the button went down on keeps hearing until the button is up again
	    if (held && moved) {
		send (Event::CursorMove, id, local);
	    }
	    if (held && released) {
		send (Event::CursorUp, id, local);
	    }
	}
	if (hit && stops) {
	    // layers underneath do not see the pointer
	    break;
	}
    }
    // what is covered now, hidden or gone has been left
    for (auto it = this->m_cursorHover.begin (); it != this->m_cursorHover.end ();) {
	if (!reached.contains (*it)) {
	    send (Event::CursorLeave, *it, glm::vec3 (0.0f));
	    it = this->m_cursorHover.erase (it);
	} else {
	    ++it;
	}
    }
    if (released) {
	this->m_cursorPressed.clear ();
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

    // user properties changed since the last frame, all in one call
    if (!this->m_changedProperties.empty ()) {
	const std::set<std::string> changed = std::exchange (this->m_changedProperties, {});
	this->m_engine->dispatchUserProperties (this->userPropertiesJson (&changed));
    }

    // the screen changed size (not told when the scene starts)
    if (const glm::vec2 size = this->m_scene.getScreenSize (); size != this->m_screenSize) {
	if (this->m_screenSize.x > 0.0f) {
	    this->m_engine->dispatch (ScriptEngine::Event::ResizeScreen, { size });
	}
	this->m_screenSize = size;
    }

    // events the animations passed: to the scripts of the layer the animated value belongs to
    for (const auto& [value, name] : std::exchange (this->m_animationEvents, {})) {
	if (!this->m_engine->handles (ScriptEngine::Event::AnimationEvent)) {
	    break;
	}
	int owner = -1;
	for (const auto& target : this->m_engine->targets () | std::views::values) {
	    for (const auto& property : target->properties | std::views::values) {
		if (property.value == value) {
		    owner = target->layer;
		}
	    }
	}
	if (owner < 0 || !value->hasAnimation ()) {
	    continue;
	}
	double frame = 0.0;
	for (const auto& event : value->getAnimation ()->events) {
	    if (event.name == name) {
		frame = std::round (event.time * value->getAnimation ()->fps);
		break;
	    }
	}
	this->m_engine->dispatch (
	    ScriptEngine::Event::AnimationEvent, { makeRecord ({ { "name", name }, { "frame", frame } }) }, owner
	);
    }

    // what puppets' and models' animations passed and which of them ended
    this->rigEvents ();

    // videos that reached their end: the functions scripts left for that
    if (!this->m_videoEnded.empty ()) {
	std::set<int> ended;
	for (const int id : this->m_videoEnded | std::views::keys) {
	    const CImage* image = this->imageOf (id);
	    auto* player
		= image != nullptr && image->getTexture () != nullptr ? image->getTexture ()->videoPlayer () : nullptr;
	    if (player != nullptr && !ended.contains (id) && player->takeEnded ()) {
		ended.insert (id);
	    }
	}
	const auto listeners = this->m_videoEnded;
	for (const auto& [id, callback] : listeners) {
	    if (ended.contains (id)) {
		this->m_engine->invokeCallback (callback);
	    }
	}
    }

    this->cursorEvents ();
    this->m_engine->tick ();
    // what scripts removed goes once every script has run
    this->destroyPending ();
}

std::optional<std::filesystem::path> WallpaperEngine::Scripting::scriptStorageFile (const Project& project) {
    return storageFileFor (project, project.title);
}
