#pragma once

#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <vector>

#include "ScriptEngine.h"

namespace WallpaperEngine::Render::Wallpapers {
class CScene;
}
namespace WallpaperEngine::Data::Model {
class Object;
class Image;
}

namespace WallpaperEngine::Scripting {
/**
 * Connects a scene to its script engine: describes the scene, its layers, their effects and
 * materials to scripts, feeds the engine what scripts ask about (time, pointer, screen, audio,
 * user properties), and passes the scene's events on.
 */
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
    void bindEffects (int layer, const Data::Model::Image& image);
    /** The layer a script means by a name, an index or a layer object; null when there is none */
    [[nodiscard]] const Data::Model::Object* resolveLayer (const ScriptValue& value) const;
    [[nodiscard]] std::string userPropertiesJson () const;

    Render::Wallpapers::CScene& m_scene;
    std::unique_ptr<ScriptEngine> m_engine;
    /** Scene object id to script handle and back */
    std::map<int, int> m_handles;
    std::map<int, int> m_objects;
    bool m_bound = false;
    bool m_userPropertiesChanged = true;
    std::vector<std::function<void ()>> m_stopListening;
    /** Events from other threads (media players), delivered with the next frame */
    std::mutex m_pendingLock;
    std::deque<std::pair<ScriptEngine::Event, ScriptValue>> m_pending;
};
} // namespace WallpaperEngine::Scripting
