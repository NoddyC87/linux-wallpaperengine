#pragma once

#include <array>
#include <chrono>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <vector>

#include "ScriptStorage.h"
#include "ScriptTarget.h"
#include "ScriptValue.h"

extern "C" {
#include "quickjs.h"
}

namespace WallpaperEngine::Scripting {
/** What a script does to a model it builds (`thisScene.createModelData` and the object that gives) */
struct ModelDataChange {
    enum class Kind {
	/** A shape of a new model */
	Shape,
	/** New numbers for a shape, of the same kind and no more of them (may come every frame) */
	Apply,
	/** A shape replaced by whatever is given; what is not given stays */
	Replace,
	/** A shape taken away */
	Remove,
	/** The box around the whole model */
	Bounds,
	/** The shapes sent since the last time are complete: layers showing the model follow */
	Commit,
	/** The model is no longer needed */
	Destroy,
    };
    Kind kind = Kind::Commit;
    /** The name layers refer to the model by */
    std::string model;
    int shape = 0;
    bool hasVertices = false;
    std::span<const float> vertices;
    /** `hasIndices` without any: the shape loses its indices (every three vertices are a triangle) */
    bool hasIndices = false;
    std::vector<uint32_t> indices;
    bool hasFormat = false;
    std::vector<std::string> format;
    bool hasMaterial = false;
    std::string material;
    bool dynamicVertices = false;
    bool dynamicIndices = false;
    glm::vec3 boundsMin = glm::vec3 (0.0f);
    glm::vec3 boundsMax = glm::vec3 (0.0f);
};

/** What a script engine needs from whatever it runs in (a scene, or a test) */
struct ScriptHost {
    /** A text file of the wallpaper or of Wallpaper Engine's assets; nothing when it is missing */
    std::function<std::optional<std::string> (const std::string& path)> read;
    /**
     * Values scripts read from `engine` and `input`: `frametime`, `runtime`, `timeOfDay`,
     * `screenResolution`, `canvasSize`, `screensaver`, `cursorWorldPosition`,
     * `cursorScreenPosition`, `cursorLeftDown`
     */
    std::function<ScriptValue (const std::string& name)> environment;
    /** Fills the audio spectrum of `resolution` (16, 32 or 64) bands per channel */
    std::function<void (int resolution, float* left, float* right, float* average)> audio;
    /** The wallpaper's user properties as JSON, when they changed since the last call */
    std::function<std::optional<std::string> ()> userProperties;
    /** All user properties as JSON, for the call every script gets when it starts */
    std::function<std::string ()> allUserProperties;
    /** The application settings scripts are told about, as a JSON object (`language`) */
    std::function<std::string ()> generalSettings;
    /** A file a script wants to create layers from; returns the name scripts refer to it by */
    std::function<std::string (const std::string& file, bool precache)> asset;
    std::function<bool (const std::string& property)> shortcut;
    /** A script builds or changes a model; the text of an error for the script, empty when fine */
    std::function<std::string (const ModelDataChange& change)> modelData;
    /** Where `localStorage` is kept; nothing keeps it in memory only */
    std::optional<std::filesystem::path> storageFile;
    /** The part of the storage this screen has to itself */
    std::string screen;
};

/**
 * Runs the scripts of a scene (SceneScript) on QuickJS.
 *
 * Scripts are ES modules attached to one property of a scene object. Every script gets the same
 * global objects; `thisLayer` and `thisObject` are switched to the script's own before each call.
 * The base classes (Vec2, Vec3, Mat4, `createScriptProperties`, `shared`, ...) and the modules
 * scripts import (`WEMath`, `WEColor`, `WEVector`) are Wallpaper Engine's own files, loaded from
 * its assets when the engine starts.
 */
class ScriptEngine {
public:
    /** The functions a script may export, called by name */
    enum class Event {
	Init,
	Update,
	Destroy,
	ResizeScreen,
	ApplyUserProperties,
	ApplyGeneralSettings,
	AnimationEvent,
	CursorEnter,
	CursorLeave,
	CursorMove,
	CursorClick,
	CursorDown,
	CursorUp,
	MediaStatusChanged,
	MediaPlaybackChanged,
	MediaPropertiesChanged,
	MediaThumbnailChanged,
	MediaTimelineChanged,
	Count
    };
    [[nodiscard]] static const char* eventName (Event event);

    /** The handle of the scene itself (`thisScene`): the first object added must be it */
    static constexpr int SceneHandle = 1;

    explicit ScriptEngine (ScriptHost host);
    ~ScriptEngine ();
    ScriptEngine (const ScriptEngine&) = delete;
    ScriptEngine& operator= (const ScriptEngine&) = delete;

    /** Makes an object known to scripts; its handle stays valid until `removeTarget` */
    int addTarget (std::unique_ptr<ScriptTarget> target);
    /** The handle the next `addTarget` gives: an object's methods can name the object itself */
    [[nodiscard]] int peekHandle () const { return this->m_nextHandle; }
    [[nodiscard]] ScriptTarget* getTarget (int handle);
    /** Ends the object's scripts (their `destroy` runs) and makes scripts' references to it stale */
    void removeTarget (int handle);
    /** The object's members changed: scripts get a fresh object for it */
    void refreshTarget (int handle);

    /**
     * Loads the base classes, then the scripts of every object added so far, in the order the
     * objects were added, and runs their `init`. Objects added later start their scripts at once.
     */
    void start ();
    [[nodiscard]] bool started () const { return this->m_started; }
    /** One frame: timers, then every script's `update` */
    void tick ();
    /**
     * Calls an event function of every script that has it.
     * @param only when not 0, only scripts of this layer
     * @param unowned with `only`: also scripts that belong to no layer (the scene's own)
     */
    void dispatch (Event event, const std::vector<ScriptValue>& arguments = {}, int only = 0, bool unowned = false);
    /** `applyUserProperties` for every script, with these properties (JSON as `allUserProperties` gives) */
    void dispatchUserProperties (const std::string& json);
    /** Calls a function a script handed over, as the script that gave it */
    void invokeCallback (int id, const std::vector<ScriptValue>& arguments = {});
    /** Whether any script (of this layer, when given) exports the function */
    [[nodiscard]] bool handles (Event event, int layer = 0) const;

    /** Runs a piece of script outside any module and returns its value (for tests and tools) */
    ScriptValue evaluate (const std::string& source);
    /** Keep what scripts log, for `takeMessages` (tests) */
    void keepMessages (bool keep) { this->m_keepMessages = keep; }
    /** The messages scripts logged and the errors they raised since the last call */
    std::vector<std::string> takeMessages ();
    [[nodiscard]] size_t scriptCount () const { return this->m_scripts.size (); }
    [[nodiscard]] ScriptStorage& storage () { return this->m_storage; }
    /** The scene value the running script is attached to; null outside a script */
    [[nodiscard]] Data::Model::DynamicValue* currentValue () const;
    /** The object the running script belongs to; 0 outside a script */
    [[nodiscard]] int currentObject () const;
    [[nodiscard]] const std::map<int, std::unique_ptr<ScriptTarget>>& targets () const { return this->m_targets; }

private:
    struct Script {
	int id = 0;
	int object = 0;
	int layer = 0;
	std::string property;
	std::string label;
	/** The scene value the script is attached to, and how scripts see it */
	Data::Model::DynamicValue* value = nullptr;
	ScriptTarget::Property binding;
	/** Ended; removed from the list once no call is running */
	bool dead = false;
	JSValue module = JS_UNDEFINED;
	std::array<JSValue, static_cast<size_t> (Event::Count)> handlers;
	bool propertiesDirty = false;
	bool hasProperties = false;
	bool initialised = false;
	int errors = 0;
	std::vector<std::function<void ()>> stopListening;
    };

    static JSValue native (JSContext* context, JSValueConst self, int argc, JSValueConst* argv, int magic);
    static JSModuleDef* loadModule (JSContext* context, const char* name, void* opaque);
    static int interrupt (JSRuntime* runtime, void* opaque);

    bool boot ();
    void startScripts (int handle);
    void createScript (int handle, const std::string& name, const ScriptTarget::Property& property);
    void initialise (Script& script);
    /** The calls a script gets once when it starts, after `init` */
    void announce (int id);
    [[nodiscard]] JSValue userPropertiesObject (const std::string& json);
    void destroyScript (Script& script);
    void release (Script& script);
    /** Drops ended scripts when no call is running */
    void sweep ();
    void applyProperties (Script& script);
    /** Sets `thisLayer` and `thisObject`; false when the script is gone */
    bool enter (int script);
    /** Calls an event function; the result is the caller's to free */
    JSValue call (Script& script, Event event, int argc, JSValueConst* argv);
    void runJobs ();
    /** Reports the pending exception */
    void fail (Script* script, const std::string& where);
    void failWith (Script* script, const std::string& where, JSValueConst error);
    void log (int level, const std::string& text);

    [[nodiscard]] JSValue toJs (const ScriptValue& value);
    [[nodiscard]] ScriptValue fromJs (JSValueConst value);
    /** The script object for a scene object (a new reference); undefined for 0 and stale handles */
    [[nodiscard]] JSValue wrapper (int handle);

    ScriptHost m_host;
    ScriptStorage m_storage;
    JSRuntime* m_runtime = nullptr;
    JSContext* m_context = nullptr;
    bool m_booted = false;
    bool m_broken = false;
    bool m_started = false;

    JSValue m_build = JS_UNDEFINED;
    JSValue m_tick = JS_UNDEFINED;
    JSValue m_applyProperties = JS_UNDEFINED;
    JSValue m_convertUserProperties = JS_UNDEFINED;
    JSValue m_stringify = JS_UNDEFINED;
    /** The prototypes of Vec2, Vec3 and Vec4 */
    std::array<JSValue, 3> m_vectors = { JS_UNDEFINED, JS_UNDEFINED, JS_UNDEFINED };
    /** The prototypes of Mat3 and Mat4 */
    std::array<JSValue, 2> m_matrices = { JS_UNDEFINED, JS_UNDEFINED };

    int m_nextHandle = 1;
    std::map<int, std::unique_ptr<ScriptTarget>> m_targets;
    std::map<int, JSValue> m_wrappers;
    int m_nextScript = 1;
    struct Callback {
	JSValue function;
	/** The script that handed it over */
	int script;
    };
    int m_nextCallback = 1;
    std::map<int, Callback> m_callbacks;
    /** By id, which is the order the scripts were made in */
    std::map<int, Script> m_scripts;
    int m_current = 0;
    /** Calls into scripts in progress */
    int m_depth = 0;
    std::chrono::steady_clock::time_point m_deadline;
    std::vector<std::string> m_messages;
    bool m_keepMessages = false;
};
} // namespace WallpaperEngine::Scripting
