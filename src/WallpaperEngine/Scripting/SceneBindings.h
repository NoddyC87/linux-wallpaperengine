#pragma once

#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <vector>

#include "ScriptEngine.h"
#include "WallpaperEngine/Data/Model/Project.h"

namespace WallpaperEngine::Render::Wallpapers {
class CScene;
}
namespace WallpaperEngine::Render::Objects {
class CImage;
}
namespace WallpaperEngine::Render {
class PuppetRig;
}
namespace WallpaperEngine::Data::Model {
class Object;
class Image;
struct ImageEffect;
}

namespace WallpaperEngine::Scripting {
/**
 * Connects a scene to its script engine: describes the scene, its layers, their effects and
 * materials to scripts, feeds the engine what scripts ask about (time, pointer, screen, audio,
 * user properties), and passes the scene's events on.
 */
/** Where a wallpaper's script storage (localStorage) is kept; nothing for test renders */
[[nodiscard]] std::optional<std::filesystem::path> scriptStorageFile (const Data::Model::Project& project);

class SceneBindings {
public:
    explicit SceneBindings (Render::Wallpapers::CScene& scene);
    ~SceneBindings ();
    SceneBindings (const SceneBindings&) = delete;
    SceneBindings& operator= (const SceneBindings&) = delete;

    [[nodiscard]] ScriptEngine& engine () { return *this->m_engine; }
    /** Describes everything in the scene to scripts and starts them; once, when the scene is built */
    void bind ();
    /** One frame of scripts */
    void tick ();
    /** The script handle of a layer by its scene id; 0 when scripts do not know it */
    [[nodiscard]] int handleOf (int objectId) const;

private:
    [[nodiscard]] ScriptHost makeHost ();
    void bindScene ();
    int bindLayer (const Data::Model::Object& object);
    /** The members a kind of layer has beyond the common ones (LayerBindings.cpp) */
    void bindLayerKind (ScriptTarget& target, int handle, const Data::Model::Object& object);
    void bindEffects (int layer, int objectId, const Data::Model::Image& image);
    /** The layer a script means by a name, an index or a layer object; null when there is none */
    [[nodiscard]] const Data::Model::Object* resolveLayer (const ScriptValue& value) const;
    [[nodiscard]] ScriptValue reference (const Data::Model::Object* object) const;
    /** The user properties as scripts get them; only the named ones when `only` is given */
    [[nodiscard]] std::string userPropertiesJson (const std::set<std::string>* only) const;
    /** Tells scripts what the pointer did since the last frame */
    void cursorEvents ();

    /** `getAnimation` for an object: by name in it (0: in the whole scene), or the running script's */
    void addAnimationMethod (ScriptTarget& target, int handle);
    [[nodiscard]] ScriptValue findAnimation (int handle, const std::vector<ScriptValue>& arguments);
    /** Script objects made when first asked for; each returns its handle */
    int animationTarget (Data::Model::DynamicValue& value, int layer);
    int materialTarget (int layer, int objectId, const Data::Model::ImageEffect* effect, int index);
    int textureAnimationTarget (int layer, int objectId);
    int particleInstanceTarget (int layer, int objectId);
    int videoTextureTarget (int layer, int objectId);
    /** Animation layers and bones of puppets and 3D models (AnimationBindings.cpp) */
    void bindAnimationLayers (ScriptTarget& target, int handle, int objectId);
    void bindBones (ScriptTarget& target, int objectId);
    int animationLayerTarget (int layer, int objectId, int serial);
    /** Passes on what the puppets' and models' animations did in the last frame */
    void rigEvents ();
    /** The animations of a puppet or model layer; null when it has none */
    [[nodiscard]] Render::PuppetRig* rigOf (int objectId) const;
    /** The image that draws a layer's material and effects (a text draws through one); may be null */
    [[nodiscard]] Render::Objects::CImage* imageOf (int objectId) const;

    [[nodiscard]] ScriptValue createLayer (const std::vector<ScriptValue>& arguments);
    [[nodiscard]] ScriptValue destroyLayer (const std::vector<ScriptValue>& arguments);
    void destroyPending ();
    /** A script builds or changes a model (ModelBindings.cpp); the text of an error, empty when fine */
    [[nodiscard]] std::string changeModelData (const ModelDataChange& change);

    Render::Wallpapers::CScene& m_scene;
    std::unique_ptr<ScriptEngine> m_engine;
    /** Scene object id to script handle and back */
    std::map<int, int> m_handles;
    std::map<int, int> m_objects;
    std::map<const Data::Model::ImageEffect*, int> m_effects;
    std::map<std::pair<const void*, int>, int> m_materials;
    std::map<const Data::Model::DynamicValue*, int> m_animations;
    std::map<int, int> m_textureAnimations;
    std::map<int, int> m_particleInstances;
    std::map<int, int> m_videoTextures;
    /** Animation layers scripts hold, by scene id of the layer and the animation layer's serial */
    std::map<std::pair<int, int>, int> m_animationLayers;
    std::map<std::pair<int, int>, std::vector<int>> m_animationEnded;
    /** Functions scripts want called when a layer's video ends: scene id of the layer, callback */
    std::vector<std::pair<int, int>> m_videoEnded;
    /** The models scripts built, by name: every shape as the script gave it */
    struct ScriptShape {
	bool present = false;
	std::vector<float> vertices;
	std::vector<uint32_t> indices;
	std::vector<std::string> format;
	std::string material;
	bool dynamicVertices = false;
	bool dynamicIndices = false;
    };
    struct ScriptModel {
	std::vector<ScriptShape> shapes;
	bool hasBounds = false;
	glm::vec3 boundsMin = glm::vec3 (0.0f);
	glm::vec3 boundsMax = glm::vec3 (0.0f);
    };
    std::map<std::string, ScriptModel> m_models;
    /** Layers scripts removed this frame: they go once every script has run */
    std::vector<int> m_pendingDestroy;
    /** Where the camera was when the scene loaded: moving it pans the scene */
    glm::vec3 m_cameraStart = { 0.0f, 0.0f, 0.0f };
    bool m_bound = false;
    bool m_userPropertiesChanged = true;
    std::set<std::string> m_changedProperties;
    std::vector<std::pair<Data::Model::DynamicValue*, std::string>> m_animationEvents;
    glm::vec2 m_screenSize = { 0.0f, 0.0f };
    /** The pointer as scripts last heard of it, the layers it is over and the ones it was pressed on (scene ids) */
    bool m_cursorSeen = false;
    bool m_cursorDown = false;
    glm::vec2 m_cursorLast = { 0.0f, 0.0f };
    std::set<int> m_cursorHover;
    std::set<int> m_cursorPressed;
    std::vector<std::function<void ()>> m_stopListening;
    /** Events from other threads (media players), delivered with the next frame */
    std::mutex m_pendingLock;
    std::deque<std::pair<ScriptEngine::Event, ScriptValue>> m_pending;
};
} // namespace WallpaperEngine::Scripting
