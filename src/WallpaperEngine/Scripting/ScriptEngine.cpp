#include "ScriptEngine.h"

#include <sstream>

#include <algorithm>
#include <cstring>

#include "ScriptLocale.h"
#include "WallpaperEngine/Application/Determinism.h"
#include "WallpaperEngine/Data/Model/UserSetting.h"
#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/Scripting/Resources.generated.h"

using namespace WallpaperEngine::Scripting;
using WallpaperEngine::Data::Model::DynamicValue;

namespace {
/** Longest a single call into a script may take before it is stopped */
constexpr auto CallLimit = std::chrono::seconds (3);
/** Errors shown per script; a script failing every frame would flood the log */
constexpr int ErrorLimit = 3;

enum Native : int {
    NativeDescribe,
    NativeGet,
    NativeSet,
    NativeCall,
    NativeValid,
    NativeEnv,
    NativeLog,
    NativeCurrent,
    NativeEnter,
    NativeStorageGet,
    NativeStorageSet,
    NativeStorageDelete,
    NativeStorageClear,
    NativeAudio,
    NativeUserProperties,
    NativeAsset,
    NativeShortcut,
    NativeLocaleNames,
    NativeZoneOffset,
    NativeModel,
};

struct NativeEntry {
    const char* name;
    Native id;
    int arguments;
};

constexpr NativeEntry Natives[] = {
    { "describe", NativeDescribe, 1 },
    { "get", NativeGet, 2 },
    { "set", NativeSet, 3 },
    { "call", NativeCall, 2 },
    { "valid", NativeValid, 1 },
    { "env", NativeEnv, 1 },
    { "log", NativeLog, 2 },
    { "current", NativeCurrent, 0 },
    { "enter", NativeEnter, 1 },
    { "storageGet", NativeStorageGet, 2 },
    { "storageSet", NativeStorageSet, 3 },
    { "storageDelete", NativeStorageDelete, 2 },
    { "storageClear", NativeStorageClear, 1 },
    { "audio", NativeAudio, 4 },
    { "userProperties", NativeUserProperties, 0 },
    { "asset", NativeAsset, 2 },
    { "shortcut", NativeShortcut, 1 },
    { "localeNames", NativeLocaleNames, 1 },
    { "zoneOffset", NativeZoneOffset, 2 },
    { "model", NativeModel, 3 },
};

template <class... Ts> struct Overloaded : Ts... {
    using Ts::operator()...;
};
template <class... Ts> Overloaded (Ts...) -> Overloaded<Ts...>;

std::string textOf (JSContext* context, JSValueConst value) {
    size_t length = 0;
    const char* text = JS_ToCStringLen (context, &length, value);
    if (text == nullptr) {
	JS_FreeValue (context, JS_GetException (context));
	return {};
    }
    std::string out (text, length);
    JS_FreeCString (context, text);
    return out;
}

int intOf (JSContext* context, JSValueConst value) {
    int32_t out = 0;
    if (JS_ToInt32 (context, &out, value) < 0) {
	JS_FreeValue (context, JS_GetException (context));
    }
    return out;
}

bool numberOf (JSContext* context, JSValueConst value, double& out) {
    if (!JS_IsNumber (value)) {
	return false;
    }
    return JS_ToFloat64 (context, &out, value) == 0;
}

JSValue stringValue (JSContext* context, const std::string& text) {
    return JS_NewStringLen (context, text.data (), text.size ());
}

/** The floats behind a Float32Array of at least `count` elements */
float* floatsOf (JSContext* context, JSValueConst array, const int count) {
    size_t offset = 0, length = 0, element = 0;
    JSValue buffer = JS_GetTypedArrayBuffer (context, array, &offset, &length, &element);
    if (JS_IsException (buffer)) {
	JS_FreeValue (context, JS_GetException (context));
	return nullptr;
    }
    size_t size = 0;
    uint8_t* bytes = JS_GetArrayBuffer (context, &size, buffer);
    JS_FreeValue (context, buffer);
    if (bytes == nullptr || element != sizeof (float) || length < static_cast<size_t> (count) * sizeof (float)) {
	return nullptr;
    }
    return reinterpret_cast<float*> (bytes + offset);
}

/** The bytes behind a typed array and the size of one element; null for anything else */
const uint8_t* typedBytes (JSContext* context, JSValueConst array, size_t& bytes, size_t& element) {
    if (!JS_IsObject (array)) {
	return nullptr;
    }
    size_t offset = 0;
    JSValue buffer = JS_GetTypedArrayBuffer (context, array, &offset, &bytes, &element);
    if (JS_IsException (buffer)) {
	JS_FreeValue (context, JS_GetException (context));
	return nullptr;
    }
    size_t size = 0;
    const uint8_t* data = JS_GetArrayBuffer (context, &size, buffer);
    JS_FreeValue (context, buffer);
    return data != nullptr ? data + offset : nullptr;
}
} // namespace

const char* ScriptEngine::eventName (const Event event) {
    static constexpr const char* names[] = {
	"init",
	"update",
	"destroy",
	"resizeScreen",
	"applyUserProperties",
	"applyGeneralSettings",
	"animationEvent",
	"cursorEnter",
	"cursorLeave",
	"cursorMove",
	"cursorClick",
	"cursorDown",
	"cursorUp",
	"mediaStatusChanged",
	"mediaPlaybackChanged",
	"mediaPropertiesChanged",
	"mediaThumbnailChanged",
	"mediaTimelineChanged",
    };
    return names[static_cast<size_t> (event)];
}

ScriptEngine::ScriptEngine (ScriptHost host) :
    m_host (std::move (host)), m_storage (m_host.storageFile, m_host.screen) {
    this->m_runtime = JS_NewRuntime ();
    if (this->m_runtime == nullptr) {
	sLog.exception ("Cannot create the script runtime");
    }
    this->m_context = JS_NewContext (this->m_runtime);
    if (this->m_context == nullptr) {
	JS_FreeRuntime (this->m_runtime);
	sLog.exception ("Cannot create the script context");
    }
    JS_SetContextOpaque (this->m_context, this);
    JS_SetModuleLoaderFunc (this->m_runtime, nullptr, &ScriptEngine::loadModule, this);
    JS_SetInterruptHandler (this->m_runtime, &ScriptEngine::interrupt, this);
}

ScriptEngine::~ScriptEngine () {
    JSContext* context = this->m_context;

    for (auto& script : this->m_scripts | std::views::values) {
	if (!script.dead) {
	    JS_FreeValue (context, this->call (script, Event::Destroy, 0, nullptr));
	}
    }
    for (auto& script : this->m_scripts | std::views::values) {
	this->release (script);
    }
    this->m_scripts.clear ();
    for (const auto& wrapper : this->m_wrappers | std::views::values) {
	JS_FreeValue (context, wrapper);
    }
    this->m_wrappers.clear ();
    for (const JSValue value :
	 { this->m_build, this->m_tick, this->m_applyProperties, this->m_convertUserProperties, this->m_stringify }) {
	JS_FreeValue (context, value);
    }
    for (const JSValue value : this->m_vectors) {
	JS_FreeValue (context, value);
    }
    for (const JSValue value : this->m_matrices) {
	JS_FreeValue (context, value);
    }
    for (const auto& callback : this->m_callbacks | std::views::values) {
	JS_FreeValue (context, callback.function);
    }
    this->m_callbacks.clear ();
    this->m_storage.flush ();

    JS_FreeContext (context);
    JS_FreeRuntime (this->m_runtime);
}

int ScriptEngine::interrupt (JSRuntime*, void* opaque) {
    const auto* self = static_cast<ScriptEngine*> (opaque);
    return self->m_depth > 0 && std::chrono::steady_clock::now () > self->m_deadline ? 1 : 0;
}

JSModuleDef* ScriptEngine::loadModule (JSContext* context, const char* name, void* opaque) {
    const auto* self = static_cast<ScriptEngine*> (opaque);

    // scripts import Wallpaper Engine's modules by bare name: 'WEMath' is jsmodules/wemath.js
    std::string file = name;
    std::ranges::transform (file, file.begin (), [] (const unsigned char c) { return std::tolower (c); });
    if (file.starts_with ("./")) {
	file.erase (0, 2);
    }
    if (!file.ends_with (".js")) {
	file += ".js";
    }
    std::optional<std::string> source;
    if (file.find ("..") == std::string::npos && self->m_host.read) {
	source = self->m_host.read ("scripts/jsmodules/" + file);
    }
    if (!source.has_value ()) {
	JS_ThrowReferenceError (context, "Cannot find module '%s'", name);
	return nullptr;
    }

    const JSValue compiled
	= JS_Eval (context, source->c_str (), source->size (), name, JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
    if (JS_IsException (compiled)) {
	return nullptr;
    }
    auto* module = static_cast<JSModuleDef*> (JS_VALUE_GET_PTR (compiled));
    JS_FreeValue (context, compiled);
    return module;
}

void ScriptEngine::log (const int level, const std::string& text) {
    if (this->m_keepMessages) {
	this->m_messages.push_back (text);
    }
    if (level >= 2) {
	sLog.error ("[script] ", text);
    } else {
	sLog.out ("[script] ", text);
    }
}

std::vector<std::string> ScriptEngine::takeMessages () { return std::exchange (this->m_messages, {}); }

void ScriptEngine::failWith (Script* script, const std::string& where, JSValueConst error) {
    JSContext* context = this->m_context;
    std::string message = textOf (context, error);
    if (JS_IsObject (error)) {
	const JSValue stack = JS_GetPropertyStr (context, error, "stack");
	if (JS_IsString (stack)) {
	    std::string lines = textOf (context, stack);
	    while (!lines.empty () && (lines.back () == '\n' || lines.back () == ' ')) {
		lines.pop_back ();
	    }
	    if (!lines.empty ()) {
		message += "\n" + lines;
	    }
	}
	JS_FreeValue (context, stack);
    }

    if (script != nullptr) {
	if (++script->errors > ErrorLimit) {
	    return;
	}
	message = script->label + " (" + where + "): " + message;
	if (script->errors == ErrorLimit) {
	    message += "\n(further errors of this script are not shown)";
	}
    } else {
	message = where + ": " + message;
    }
    this->log (2, message);
}

void ScriptEngine::fail (Script* script, const std::string& where) {
    const JSValue error = JS_GetException (this->m_context);
    this->failWith (script, where, error);
    JS_FreeValue (this->m_context, error);
}

void ScriptEngine::runJobs () {
    JSContext* context = nullptr;
    this->m_depth++;
    this->m_deadline = std::chrono::steady_clock::now () + CallLimit;
    while (true) {
	const int status = JS_ExecutePendingJob (this->m_runtime, &context);
	if (status == 0) {
	    break;
	}
	if (status < 0) {
	    this->fail (nullptr, "promise");
	}
    }
    this->m_depth--;
}

JSValue ScriptEngine::toJs (const ScriptValue& value) {
    JSContext* context = this->m_context;
    const auto vector = [&] (const float* numbers, const int count) {
	const JSValue prototype = this->m_vectors[count - 2];
	const JSValue object
	    = JS_IsUndefined (prototype) ? JS_NewObject (context) : JS_NewObjectProto (context, prototype);
	static constexpr const char* names[] = { "x", "y", "z", "w" };
	for (int i = 0; i < count; i++) {
	    JS_SetPropertyStr (context, object, names[i], JS_NewFloat64 (context, numbers[i]));
	}
	return object;
    };

    // Mat3 and Mat4 keep their numbers in `m`, column by column
    const auto matrix = [&] (const float* numbers, const int count) {
	const JSValue prototype = this->m_matrices[count == 9 ? 0 : 1];
	const JSValue object
	    = JS_IsUndefined (prototype) ? JS_NewObject (context) : JS_NewObjectProto (context, prototype);
	const JSValue array = JS_NewArray (context);
	for (int i = 0; i < count; i++) {
	    JS_SetPropertyUint32 (context, array, static_cast<uint32_t> (i), JS_NewFloat64 (context, numbers[i]));
	}
	JS_SetPropertyStr (context, object, "m", array);
	return object;
    };

    return std::visit (
	Overloaded {
	    [&] (const std::monostate) { return JS_UNDEFINED; },
	    [&] (const std::nullptr_t) { return JS_NULL; },
	    [&] (const bool v) { return JS_NewBool (context, v); },
	    [&] (const double v) { return JS_NewFloat64 (context, v); },
	    [&] (const std::string& v) { return stringValue (context, v); },
	    [&] (const glm::vec2& v) { return vector (&v.x, 2); },
	    [&] (const glm::vec3& v) { return vector (&v.x, 3); },
	    [&] (const glm::vec4& v) { return vector (&v.x, 4); },
	    [&] (const ScriptObjectRef& v) { return this->wrapper (v.handle); },
	    [&] (const nlohmann::json& v) {
		const std::string text = v.dump ();
		const JSValue parsed = JS_ParseJSON (context, text.c_str (), text.size (), "<value>");
		if (JS_IsException (parsed)) {
		    JS_FreeValue (context, JS_GetException (context));
		    return JS_UNDEFINED;
		}
		return parsed;
	    },
	    [&] (const std::shared_ptr<ScriptRecord>& v) {
		const JSValue object = JS_NewObject (context);
		if (v != nullptr) {
		    for (const auto& [name, field] : v->fields) {
			JS_SetPropertyStr (context, object, name.c_str (), this->toJs (field));
		    }
		}
		return object;
	    },
	    [&] (const ScriptCallback& v) {
		const auto it = this->m_callbacks.find (v.id);
		return it != this->m_callbacks.end () ? JS_DupValue (context, it->second.function) : JS_UNDEFINED;
	    },
	    [&] (const glm::mat3& v) { return matrix (&v[0][0], 9); },
	    [&] (const glm::mat4& v) { return matrix (&v[0][0], 16); },
	    [&] (const std::shared_ptr<ScriptList>& v) {
		const JSValue array = JS_NewArray (context);
		if (v != nullptr) {
		    uint32_t index = 0;
		    for (const auto& item : v->items) {
			JS_SetPropertyUint32 (context, array, index++, this->toJs (item));
		    }
		}
		return array;
	    },
	},
	value
    );
}

ScriptValue ScriptEngine::fromJs (JSValueConst value) {
    JSContext* context = this->m_context;

    if (JS_IsUndefined (value) || JS_IsUninitialized (value) || JS_IsException (value)) {
	return std::monostate ();
    }
    if (JS_IsNull (value)) {
	return nullptr;
    }
    if (JS_IsBool (value)) {
	return JS_ToBool (context, value) > 0;
    }
    if (double number = 0.0; numberOf (context, value, number)) {
	return number;
    }
    if (JS_IsString (value)) {
	return textOf (context, value);
    }
    if (JS_IsFunction (context, value)) {
	// kept so the renderer can call it later
	const int id = this->m_nextCallback++;
	this->m_callbacks[id] = { JS_DupValue (context, value), this->m_current };
	return ScriptCallback { id };
    }
    if (!JS_IsObject (value)) {
	return std::monostate ();
    }

    const JSValue handle = JS_GetPropertyStr (context, value, "__handle");
    if (JS_IsNumber (handle)) {
	const int object = intOf (context, handle);
	JS_FreeValue (context, handle);
	return ScriptObjectRef { object };
    }
    JS_FreeValue (context, handle);

    // a matrix: nine or sixteen numbers in `m`
    if (const JSValue m = JS_GetPropertyStr (context, value, "m"); JS_IsArray (m)) {
	float numbers[16] = {};
	int count = 0;
	for (; count < 17; count++) {
	    const JSValue item = JS_GetPropertyUint32 (context, m, static_cast<uint32_t> (count));
	    double number = 0.0;
	    const bool ok = numberOf (context, item, number);
	    JS_FreeValue (context, item);
	    if (!ok) {
		break;
	    }
	    if (count < 16) {
		numbers[count] = static_cast<float> (number);
	    }
	}
	JS_FreeValue (context, m);
	if (count == 9) {
	    glm::mat3 out;
	    std::memcpy (&out[0][0], numbers, sizeof (float) * 9);
	    return out;
	}
	if (count == 16) {
	    glm::mat4 out;
	    std::memcpy (&out[0][0], numbers, sizeof (float) * 16);
	    return out;
	}
    } else {
	JS_FreeValue (context, m);
    }

    // anything with numeric x and y is a vector: scripts also pass plain objects for them
    double numbers[4] = { 0.0, 0.0, 0.0, 0.0 };
    int count = 0;
    for (const char* name : { "x", "y", "z", "w" }) {
	const JSValue component = JS_GetPropertyStr (context, value, name);
	const bool number = numberOf (context, component, numbers[count]);
	JS_FreeValue (context, component);
	if (!number) {
	    break;
	}
	count++;
    }
    if (count == 2) {
	return glm::vec2 (numbers[0], numbers[1]);
    }
    if (count == 3) {
	return glm::vec3 (numbers[0], numbers[1], numbers[2]);
    }
    if (count == 4) {
	return glm::vec4 (numbers[0], numbers[1], numbers[2], numbers[3]);
    }

    // the rest as JSON; the base classes write vectors inside it the way scene files do
    JSValue text;
    if (JS_IsFunction (context, this->m_stringify)) {
	text = JS_Call (context, this->m_stringify, JS_UNDEFINED, 1, &value);
    } else {
	text = JS_JSONStringify (context, value, JS_UNDEFINED, JS_UNDEFINED);
    }
    if (JS_IsException (text)) {
	JS_FreeValue (context, JS_GetException (context));
	return std::monostate ();
    }
    ScriptValue out = std::monostate ();
    if (JS_IsString (text)) {
	nlohmann::json parsed = nlohmann::json::parse (textOf (context, text), nullptr, false);
	if (!parsed.is_discarded ()) {
	    out = std::move (parsed);
	}
    }
    JS_FreeValue (context, text);
    return out;
}

JSValue ScriptEngine::wrapper (const int handle) {
    JSContext* context = this->m_context;
    if (handle == 0 || !this->m_targets.contains (handle) || !JS_IsFunction (context, this->m_build)) {
	return JS_UNDEFINED;
    }
    if (const auto it = this->m_wrappers.find (handle); it != this->m_wrappers.end ()) {
	return JS_DupValue (context, it->second);
    }
    JSValue argument = JS_NewInt32 (context, handle);
    const JSValue object = JS_Call (context, this->m_build, JS_UNDEFINED, 1, &argument);
    if (JS_IsException (object)) {
	this->fail (nullptr, "object");
	return JS_UNDEFINED;
    }
    this->m_wrappers[handle] = object;
    return JS_DupValue (context, object);
}

JSValue ScriptEngine::native (JSContext* context, JSValueConst, int argc, JSValueConst* argv, int magic) {
    auto* self = static_cast<ScriptEngine*> (JS_GetContextOpaque (context));
    const auto argument = [&] (const int index) { return index < argc ? argv[index] : JS_UNDEFINED; };
    const auto target = [&] () -> ScriptTarget* { return self->getTarget (intOf (context, argument (0))); };

    try {
	switch (static_cast<Native> (magic)) {
	    case NativeDescribe:
		{
		    const ScriptTarget* object = target ();
		    if (object == nullptr) {
			return JS_UNDEFINED;
		    }
		    const JSValue out = JS_NewObject (context);
		    JS_SetPropertyStr (context, out, "kind", stringValue (context, object->kind));
		    const auto list = [&] (const std::vector<std::string>& names) {
			const JSValue array = JS_NewArray (context);
			uint32_t index = 0;
			for (const auto& name : names) {
			    JS_SetPropertyUint32 (context, array, index++, stringValue (context, name));
			}
			return array;
		    };
		    JS_SetPropertyStr (context, out, "properties", list (object->propertyNames));
		    JS_SetPropertyStr (context, out, "methods", list (object->methodNames));
		    JS_SetPropertyStr (
			context, out, "dynamic", JS_NewBool (context, static_cast<bool> (object->dynamicGet))
		    );
		    return out;
		}
	    case NativeGet:
		{
		    const ScriptTarget* object = target ();
		    const std::string name = textOf (context, argument (1));
		    const auto* property = object != nullptr ? object->find (name) : nullptr;
		    if (property == nullptr && object != nullptr && object->dynamicGet) {
			return self->toJs (object->dynamicGet (name));
		    }
		    if (property == nullptr || !property->get) {
			return JS_UNDEFINED;
		    }
		    return self->toJs (property->get ());
		}
	    case NativeSet:
		{
		    const ScriptTarget* object = target ();
		    const std::string name = textOf (context, argument (1));
		    const auto* property = object != nullptr ? object->find (name) : nullptr;
		    if (property != nullptr && property->set) {
			property->set (self->fromJs (argument (2)));
		    } else if (property == nullptr && object != nullptr && object->dynamicSet) {
			object->dynamicSet (name, self->fromJs (argument (2)));
		    }
		    return JS_UNDEFINED;
		}
	    case NativeCall:
		{
		    const ScriptTarget* object = target ();
		    const auto* method
			= object != nullptr ? object->findMethod (textOf (context, argument (1))) : nullptr;
		    if (method == nullptr) {
			return JS_UNDEFINED;
		    }
		    std::vector<ScriptValue> arguments;
		    for (int i = 2; i < argc; i++) {
			arguments.push_back (self->fromJs (argv[i]));
		    }
		    // the method may remove the object it belongs to: keep the function itself
		    const ScriptTarget::Method function = *method;
		    return self->toJs (function (arguments));
		}
	    case NativeValid:
		return JS_NewBool (context, target () != nullptr);
	    case NativeEnv:
		{
		    const std::string name = textOf (context, argument (0));
		    if (name == "timeZone") {
			return stringValue (context, userTimeZone ());
		    }
		    if (!self->m_host.environment) {
			return JS_UNDEFINED;
		    }
		    return self->toJs (self->m_host.environment (name));
		}
	    case NativeLog:
		self->log (intOf (context, argument (0)), textOf (context, argument (1)));
		return JS_UNDEFINED;
	    case NativeCurrent:
		return JS_NewInt32 (context, self->m_current);
	    case NativeEnter:
		return JS_NewBool (context, self->enter (intOf (context, argument (0))));
	    case NativeStorageGet:
		{
		    const auto stored
			= self->m_storage.get (textOf (context, argument (0)), textOf (context, argument (1)));
		    return stored.has_value () ? stringValue (context, *stored) : JS_UNDEFINED;
		}
	    case NativeStorageSet:
		self->m_storage.set (
		    textOf (context, argument (0)), textOf (context, argument (1)), textOf (context, argument (2))
		);
		return JS_UNDEFINED;
	    case NativeStorageDelete:
		return JS_NewBool (
		    context, self->m_storage.remove (textOf (context, argument (0)), textOf (context, argument (1)))
		);
	    case NativeStorageClear:
		self->m_storage.clear (textOf (context, argument (0)));
		return JS_UNDEFINED;
	    case NativeAudio:
		{
		    const int resolution = intOf (context, argument (0));
		    if (resolution != 16 && resolution != 32 && resolution != 64) {
			return JS_UNDEFINED;
		    }
		    float* left = floatsOf (context, argument (1), resolution);
		    float* right = floatsOf (context, argument (2), resolution);
		    float* average = floatsOf (context, argument (3), resolution);
		    if (left != nullptr && right != nullptr && average != nullptr && self->m_host.audio) {
			self->m_host.audio (resolution, left, right, average);
		    }
		    return JS_UNDEFINED;
		}
	    case NativeUserProperties:
		{
		    const auto changed = self->m_host.userProperties ? self->m_host.userProperties () : std::nullopt;
		    return changed.has_value () ? stringValue (context, *changed) : JS_UNDEFINED;
		}
	    case NativeAsset:
		{
		    const std::string file = textOf (context, argument (0));
		    return stringValue (
			context,
			self->m_host.asset ? self->m_host.asset (file, JS_ToBool (context, argument (1)) > 0) : file
		    );
		}
	    case NativeShortcut:
		return JS_NewBool (
		    context, self->m_host.shortcut && self->m_host.shortcut (textOf (context, argument (0)))
		);
	    case NativeLocaleNames:
		{
		    // test renders read the same on every machine: English, whatever the system speaks
		    if (WallpaperEngine::Application::Determinism::get ().enabled) {
			return JS_UNDEFINED;
		    }
		    const auto names = localeNames (textOf (context, argument (0)));
		    return names.has_value () ? self->toJs (*names) : JS_UNDEFINED;
		}
	    case NativeModel:
		{
		    // model(kind, name, shape, vertices, indices, format, material, dynamic vertices,
		    // dynamic indices); for "bounds": model(kind, name, 0, lowest corner, highest corner)
		    if (!self->m_host.modelData) {
			return JS_UNDEFINED;
		    }
		    using Kind = ModelDataChange::Kind;
		    static const std::map<std::string, Kind> kinds = {
			{ "shape", Kind::Shape },     { "apply", Kind::Apply },   { "replace", Kind::Replace },
			{ "remove", Kind::Remove },   { "bounds", Kind::Bounds }, { "commit", Kind::Commit },
			{ "destroy", Kind::Destroy },
		    };
		    const auto kind = kinds.find (textOf (context, argument (0)));
		    if (kind == kinds.end ()) {
			return JS_UNDEFINED;
		    }
		    ModelDataChange change;
		    change.kind = kind->second;
		    change.model = textOf (context, argument (1));
		    change.shape = intOf (context, argument (2));
		    if (change.kind == Kind::Bounds) {
			change.boundsMin = glm::vec3 (toVector (self->fromJs (argument (3))));
			change.boundsMax = glm::vec3 (toVector (self->fromJs (argument (4))));
		    } else if (
			change.kind == Kind::Shape || change.kind == Kind::Apply || change.kind == Kind::Replace
		    ) {
			size_t bytes = 0, element = 0;
			if (const uint8_t* data = typedBytes (context, argument (3), bytes, element);
			    data != nullptr && element == sizeof (float)) {
			    change.hasVertices = true;
			    change.vertices = { reinterpret_cast<const float*> (data), bytes / sizeof (float) };
			}
			if (JS_IsNull (argument (4))) {
			    change.hasIndices = true;
			} else if (
			    const uint8_t* data = typedBytes (context, argument (4), bytes, element);
			    data != nullptr && (element == 2 || element == 4)
			) {
			    change.hasIndices = true;
			    change.indices.resize (bytes / element);
			    for (size_t i = 0; i < change.indices.size (); i++) {
				if (element == 2) {
				    uint16_t index = 0;
				    std::memcpy (&index, data + i * 2, 2);
				    change.indices[i] = index;
				} else {
				    std::memcpy (&change.indices[i], data + i * 4, 4);
				}
			    }
			}
			if (JS_IsString (argument (5))) {
			    change.hasFormat = true;
			    std::istringstream names (textOf (context, argument (5)));
			    for (std::string name; std::getline (names, name, ',');) {
				change.format.push_back (name);
			    }
			}
			if (JS_IsString (argument (6))) {
			    change.hasMaterial = true;
			    change.material = textOf (context, argument (6));
			}
			change.dynamicVertices = JS_ToBool (context, argument (7)) > 0;
			change.dynamicIndices = JS_ToBool (context, argument (8)) > 0;
		    }
		    const std::string error = self->m_host.modelData (change);
		    return error.empty () ? JS_UNDEFINED : stringValue (context, error);
		}
	    case NativeZoneOffset:
		{
		    double when = 0.0;
		    JS_ToFloat64 (context, &when, argument (1));
		    const auto offset = zoneOffsetMinutes (textOf (context, argument (0)), when);
		    return offset.has_value () ? JS_NewInt32 (context, *offset) : JS_UNDEFINED;
		}
	}
    } catch (const std::exception& error) {
	return JS_ThrowTypeError (context, "%s", error.what ());
    }
    return JS_UNDEFINED;
}

bool ScriptEngine::boot () {
    if (this->m_booted) {
	return !this->m_broken;
    }
    this->m_booted = true;
    this->m_broken = true;
    JSContext* context = this->m_context;
    const JSValue global = JS_GetGlobalObject (context);
    this->m_depth++;
    this->m_deadline = std::chrono::steady_clock::now () + CallLimit;

    const auto finish = [&] (const bool ok) {
	this->m_depth--;
	JS_FreeValue (context, global);
	this->m_broken = !ok;
	return ok;
    };

    // Wallpaper Engine's own base classes: the vector and matrix classes, script properties,
    // `shared` and the helpers the host calls
    const auto base = this->m_host.read ? this->m_host.read ("scripts/jsclasses/baseclasses.js") : std::nullopt;
    if (!base.has_value ()) {
	this->log (
	    2,
	    "Wallpaper Engine's script classes (assets/scripts/jsclasses/baseclasses.js) were not found: "
	    "the scripts of this wallpaper do not run"
	);
	return finish (false);
    }
    const JSValue loaded = JS_Eval (context, base->c_str (), base->size (), "baseclasses.js", JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException (loaded)) {
	this->fail (nullptr, "baseclasses.js");
	return finish (false);
    }
    JS_FreeValue (context, loaded);

    static constexpr const char* prototypes[] = { "_Vec2", "_Vec3", "_Vec4" };
    for (int i = 0; i < 3; i++) {
	this->m_vectors[i] = JS_GetPropertyStr (context, global, prototypes[i]);
	if (!JS_IsObject (this->m_vectors[i])) {
	    JS_FreeValue (context, this->m_vectors[i]);
	    this->m_vectors[i] = JS_UNDEFINED;
	}
    }
    static constexpr const char* matrices[] = { "_Mat3", "_Mat4" };
    for (int i = 0; i < 2; i++) {
	this->m_matrices[i] = JS_GetPropertyStr (context, global, matrices[i]);
	if (!JS_IsObject (this->m_matrices[i])) {
	    JS_FreeValue (context, this->m_matrices[i]);
	    this->m_matrices[i] = JS_UNDEFINED;
	}
    }
    const JSValue internal = JS_GetPropertyStr (context, global, "_Internal");
    if (JS_IsObject (internal)) {
	this->m_stringify = JS_GetPropertyStr (context, internal, "stringifyConfig");
    }
    JS_FreeValue (context, internal);

    JSValue functions = JS_NewObject (context);
    for (const auto& entry : Natives) {
	JS_SetPropertyStr (
	    context, functions, entry.name,
	    JS_NewCFunctionMagic (
		context, &ScriptEngine::native, entry.name, entry.arguments, JS_CFUNC_generic_magic, entry.id
	    )
	);
    }

    // our own part: each file is one function taking the functions above
    const auto run = [&] (const char* source, const char* name) -> JSValue {
	const JSValue function = JS_Eval (context, source, std::strlen (source), name, JS_EVAL_TYPE_GLOBAL);
	if (JS_IsException (function)) {
	    this->fail (nullptr, name);
	    return JS_EXCEPTION;
	}
	const JSValue result = JS_Call (context, function, JS_UNDEFINED, 1, &functions);
	JS_FreeValue (context, function);
	if (JS_IsException (result)) {
	    this->fail (nullptr, name);
	}
	return result;
    };

    const JSValue locale = run (SCENE_SCRIPT_INTL, "intl.js");
    const JSValue host = JS_IsException (locale) ? JS_EXCEPTION : run (SCENE_SCRIPT_HOST, "host.js");
    JS_FreeValue (context, locale);
    JS_FreeValue (context, functions);
    if (JS_IsException (host)) {
	return finish (false);
    }
    this->m_build = JS_GetPropertyStr (context, host, "build");
    this->m_tick = JS_GetPropertyStr (context, host, "tick");
    this->m_applyProperties = JS_GetPropertyStr (context, host, "applyProperties");
    this->m_convertUserProperties = JS_GetPropertyStr (context, host, "convertUserProperties");
    JS_FreeValue (context, host);

    if (const auto& determinism = WallpaperEngine::Application::Determinism::get (); determinism.enabled) {
	// test renders: scripts get a seeded Math.random and a clock that follows scene time
	JS_SetPropertyStr (
	    context, global, "__sceneEpochMs",
	    JS_NewCFunction (
		context,
		[] (JSContext* ctx, JSValueConst, int, JSValueConst*) -> JSValue {
		    return JS_NewFloat64 (ctx, WallpaperEngine::Application::Determinism::scriptEpochMs ());
		},
		"__sceneEpochMs", 0
	    )
	);
	const std::string prelude = "(function(){var s=" + std::to_string (determinism.seed)
	    + ">>>0;Math.random=function(){s=(s+0x6D2B79F5)|0;var t=Math.imul(s^(s>>>15),1|s);"
	      "t=(t+Math.imul(t^(t>>>7),61|t))^t;return((t^(t>>>14))>>>0)/4294967296;};"
	      "var R=Date;function D(){if(!new.target)return new R(__sceneEpochMs()).toString();"
	      "return arguments.length?new R(...arguments):new R(__sceneEpochMs());}"
	      "D.prototype=R.prototype;D.now=function(){return __sceneEpochMs();};D.parse=R.parse;D.UTC=R.UTC;"
	      "globalThis.Date=D;})();";
	const JSValue patched
	    = JS_Eval (context, prelude.c_str (), prelude.size (), "<deterministic>", JS_EVAL_TYPE_GLOBAL);
	if (JS_IsException (patched)) {
	    this->fail (nullptr, "deterministic clock");
	}
	JS_FreeValue (context, patched);
    }

    this->m_broken = false;
    JS_SetPropertyStr (context, global, "thisScene", this->wrapper (SceneHandle));
    return finish (true);
}

int ScriptEngine::addTarget (std::unique_ptr<ScriptTarget> target) {
    const int handle = this->m_nextHandle++;
    if (target->kind == "layer" && target->layer == 0) {
	target->layer = handle;
    }
    this->m_targets.emplace (handle, std::move (target));

    if (this->m_started && !this->m_broken) {
	const int before = this->m_nextScript;
	this->startScripts (handle);
	for (int id = before; id < this->m_nextScript; id++) {
	    if (const auto it = this->m_scripts.find (id); it != this->m_scripts.end ()) {
		this->initialise (it->second);
	    }
	    this->announce (id);
	}
    }
    return handle;
}

ScriptTarget* ScriptEngine::getTarget (const int handle) {
    const auto it = this->m_targets.find (handle);
    return it == this->m_targets.end () ? nullptr : it->second.get ();
}

void ScriptEngine::refreshTarget (const int handle) {
    if (const auto it = this->m_wrappers.find (handle); it != this->m_wrappers.end ()) {
	JS_FreeValue (this->m_context, it->second);
	this->m_wrappers.erase (it);
    }
}

void ScriptEngine::removeTarget (const int handle) {
    if (!this->m_targets.contains (handle)) {
	return;
    }
    // what belongs to a layer (its effects and materials) goes with it
    std::vector<int> removed = { handle };
    for (const auto& [other, target] : this->m_targets) {
	if (other != handle && target->layer == handle) {
	    removed.push_back (other);
	}
    }
    for (auto& script : this->m_scripts | std::views::values) {
	if (!script.dead && std::ranges::find (removed, script.object) != removed.end ()) {
	    this->destroyScript (script);
	}
    }
    for (const int gone : removed) {
	this->refreshTarget (gone);
	this->m_targets.erase (gone);
    }
    this->sweep ();
}

void ScriptEngine::start () {
    if (this->m_started) {
	return;
    }
    this->m_started = true;

    // nothing to load for the many scenes without scripts
    bool any = false;
    for (const auto& target : this->m_targets | std::views::values) {
	for (const auto& property : target->properties | std::views::values) {
	    any = any || (property.value != nullptr && property.value->getScriptSource ().has_value ());
	}
    }
    if (!any || !this->boot ()) {
	return;
    }

    std::vector<int> handles;
    for (const int handle : this->m_targets | std::views::keys) {
	handles.push_back (handle);
    }
    for (const int handle : handles) {
	this->startScripts (handle);
    }
    std::vector<int> ids;
    for (const int id : this->m_scripts | std::views::keys) {
	ids.push_back (id);
    }
    for (const int id : ids) {
	if (const auto it = this->m_scripts.find (id); it != this->m_scripts.end ()) {
	    this->initialise (it->second);
	}
    }
    for (const int id : ids) {
	this->announce (id);
    }
    this->runJobs ();
    this->sweep ();
}

void ScriptEngine::startScripts (const int handle) {
    const ScriptTarget* target = this->getTarget (handle);
    if (target == nullptr || !this->boot ()) {
	return;
    }
    // the names first: a script may change the scene while it loads
    const std::vector<std::string> names = target->propertyNames;
    for (const auto& name : names) {
	target = this->getTarget (handle);
	if (target == nullptr) {
	    return;
	}
	const auto* property = target->find (name);
	if (property == nullptr || property->value == nullptr || !property->value->getScriptSource ().has_value ()) {
	    continue;
	}
	// one script per value, however many names lead to it
	const bool taken = std::ranges::any_of (this->m_scripts | std::views::values, [&] (const Script& script) {
	    return !script.dead && script.value == property->value;
	});
	if (!taken) {
	    this->createScript (handle, name, *property);
	}
    }
}

void ScriptEngine::createScript (const int handle, const std::string& name, const ScriptTarget::Property& property) {
    JSContext* context = this->m_context;
    const ScriptTarget& target = *this->getTarget (handle);

    const int id = this->m_nextScript++;
    Script& script = this->m_scripts[id];
    script.id = id;
    script.object = handle;
    script.layer = target.layer;
    script.property = name;
    script.binding = property;
    script.value = property.value;
    script.label = target.kind + " '" + target.label + "', " + name;
    script.handlers.fill (JS_UNDEFINED);

    const std::string source = *property.value->getScriptSource ();
    const std::string moduleName = "script:" + std::to_string (id) + ":" + target.label + ":" + name;

    const int previous = this->m_current;
    this->enter (id);
    this->m_depth++;
    this->m_deadline = std::chrono::steady_clock::now () + CallLimit;

    bool ok = false;
    const JSValue compiled = JS_Eval (
	context, source.c_str (), source.size (), moduleName.c_str (), JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY
    );
    if (JS_IsException (compiled)) {
	this->fail (&script, "load");
    } else {
	auto* module = static_cast<JSModuleDef*> (JS_VALUE_GET_PTR (compiled));
	const JSValue result = JS_EvalFunction (context, compiled);
	if (JS_IsException (result)) {
	    this->fail (&script, "load");
	} else {
	    this->runJobs ();
	    if (JS_PromiseState (context, result) == JS_PROMISE_REJECTED) {
		const JSValue error = JS_PromiseResult (context, result);
		this->failWith (&script, "load", error);
		JS_FreeValue (context, error);
	    } else {
		script.module = JS_GetModuleNamespace (context, module);
		ok = !JS_IsException (script.module);
		if (!ok) {
		    script.module = JS_UNDEFINED;
		    this->fail (&script, "load");
		}
	    }
	}
	JS_FreeValue (context, result);
    }

    if (ok) {
	for (size_t i = 0; i < script.handlers.size (); i++) {
	    const JSValue handler = JS_GetPropertyStr (context, script.module, eventName (static_cast<Event> (i)));
	    if (JS_IsFunction (context, handler)) {
		script.handlers[i] = handler;
	    } else {
		if (JS_IsException (handler)) {
		    JS_FreeValue (context, JS_GetException (context));
		}
		JS_FreeValue (context, handler);
	    }
	}

	auto& properties = property.value->getProperties ();
	script.hasProperties = !properties.empty ();
	for (const auto& setting : properties | std::views::values) {
	    if (setting == nullptr || setting->value == nullptr) {
		continue;
	    }
	    script.stopListening.push_back (
		setting->value->listen ([this, id] (const DynamicValue&, DynamicValue::UpdateSource) {
		    if (const auto it = this->m_scripts.find (id); it != this->m_scripts.end ()) {
			it->second.propertiesDirty = true;
		    }
		})
	    );
	}
	this->applyProperties (script);
    } else {
	script.dead = true;
    }

    this->m_depth--;
    if (previous != 0) {
	this->enter (previous);
    }
}

void ScriptEngine::applyProperties (Script& script) {
    script.propertiesDirty = false;
    if (!script.hasProperties || script.value == nullptr || !JS_IsFunction (this->m_context, this->m_applyProperties)) {
	return;
    }
    JSContext* context = this->m_context;

    nlohmann::json values = nlohmann::json::object ();
    for (const auto& [name, setting] : script.value->getProperties ()) {
	if (setting == nullptr || setting->value == nullptr) {
	    continue;
	}
	const DynamicValue& value = *setting->value;
	switch (value.getType ()) {
	    case DynamicValue::Boolean:
		values[name] = value.getBool ();
		break;
	    case DynamicValue::Int:
		values[name] = value.getInt ();
		break;
	    case DynamicValue::Float:
		values[name] = value.getFloat ();
		break;
	    case DynamicValue::String:
		values[name] = value.getString ();
		break;
	    case DynamicValue::Vec2:
	    case DynamicValue::Vec3:
	    case DynamicValue::Vec4:
		// vectors travel the way scene files write them; colours are three numbers
		values[name] = toText (fromDynamic (value, 1.0f, 3));
		break;
	    default:
		break;
	}
    }

    JSValue arguments[] = { JS_DupValue (context, script.module), stringValue (context, values.dump ()) };
    const JSValue result = JS_Call (context, this->m_applyProperties, JS_UNDEFINED, 2, arguments);
    if (JS_IsException (result)) {
	this->fail (&script, "script properties");
    }
    JS_FreeValue (context, result);
    JS_FreeValue (context, arguments[0]);
    JS_FreeValue (context, arguments[1]);
}

void ScriptEngine::initialise (Script& script) {
    if (script.dead || script.initialised) {
	return;
    }
    script.initialised = true;
    if (JS_IsUndefined (script.handlers[static_cast<size_t> (Event::Init)])) {
	return;
    }
    JSContext* context = this->m_context;
    const int id = script.id;
    JSValue argument = script.binding.get ? this->toJs (script.binding.get ()) : JS_UNDEFINED;
    const JSValue result = this->call (script, Event::Init, 1, &argument);
    const ScriptValue returned = this->fromJs (result);
    JS_FreeValue (context, result);
    JS_FreeValue (context, argument);
    // `script` may be gone by now
    if (const auto it = this->m_scripts.find (id);
	it != this->m_scripts.end () && !it->second.dead && isDefined (returned) && it->second.binding.set) {
	it->second.binding.set (returned);
    }
}

bool ScriptEngine::enter (const int id) {
    const auto it = this->m_scripts.find (id);
    if (it == this->m_scripts.end () || it->second.dead) {
	return false;
    }
    if (this->m_current == id) {
	return true;
    }
    this->m_current = id;
    JSContext* context = this->m_context;
    const JSValue global = JS_GetGlobalObject (context);
    JS_SetPropertyStr (context, global, "thisLayer", this->wrapper (it->second.layer));
    JS_SetPropertyStr (context, global, "thisObject", this->wrapper (it->second.object));
    JS_FreeValue (context, global);
    return true;
}

JSValue ScriptEngine::call (Script& script, const Event event, const int argc, JSValueConst* argv) {
    JSContext* context = this->m_context;
    const JSValue handler = script.handlers[static_cast<size_t> (event)];
    if (script.dead || JS_IsUndefined (handler)) {
	return JS_UNDEFINED;
    }
    const int previous = this->m_current;
    if (!this->enter (script.id)) {
	return JS_UNDEFINED;
    }

    // the script may remove itself while it runs: it stays in the list until the call is over
    this->m_depth++;
    if (this->m_depth == 1) {
	this->m_deadline = std::chrono::steady_clock::now () + CallLimit;
    }
    JSValue result = JS_Call (context, handler, JS_UNDEFINED, argc, argv);
    if (JS_IsException (result)) {
	this->fail (&script, eventName (event));
	result = JS_UNDEFINED;
    }
    this->m_depth--;

    if (previous != 0 && previous != script.id) {
	this->enter (previous);
    }
    return result;
}

void ScriptEngine::release (Script& script) {
    JSContext* context = this->m_context;
    for (const auto& stop : script.stopListening) {
	stop ();
    }
    script.stopListening.clear ();
    for (JSValue& handler : script.handlers) {
	JS_FreeValue (context, handler);
	handler = JS_UNDEFINED;
    }
    JS_FreeValue (context, script.module);
    script.module = JS_UNDEFINED;
}

void ScriptEngine::destroyScript (Script& script) {
    if (script.dead) {
	return;
    }
    JS_FreeValue (this->m_context, this->call (script, Event::Destroy, 0, nullptr));
    script.dead = true;
    if (this->m_current == script.id) {
	this->m_current = 0;
    }
}

void ScriptEngine::sweep () {
    if (this->m_depth > 0) {
	return;
    }
    for (auto it = this->m_scripts.begin (); it != this->m_scripts.end ();) {
	if (it->second.dead) {
	    this->release (it->second);
	    it = this->m_scripts.erase (it);
	} else {
	    ++it;
	}
    }
}

void ScriptEngine::tick () {
    if (!this->m_started || this->m_broken || !this->m_booted) {
	return;
    }
    JSContext* context = this->m_context;
    this->m_storage.flush (std::chrono::seconds (2));

    // timers and audio buffers first, so `update` sees this frame's
    if (JS_IsFunction (context, this->m_tick)) {
	this->m_depth++;
	this->m_deadline = std::chrono::steady_clock::now () + CallLimit;
	const JSValue result = JS_Call (context, this->m_tick, JS_UNDEFINED, 0, nullptr);
	if (JS_IsException (result)) {
	    this->fail (nullptr, "timers");
	}
	JS_FreeValue (context, result);
	this->m_depth--;
    }

    std::vector<int> ids;
    ids.reserve (this->m_scripts.size ());
    for (const int id : this->m_scripts | std::views::keys) {
	ids.push_back (id);
    }
    for (const int id : ids) {
	auto it = this->m_scripts.find (id);
	if (it == this->m_scripts.end () || it->second.dead) {
	    continue;
	}
	Script& script = it->second;
	if (script.propertiesDirty) {
	    this->applyProperties (script);
	}
	if (JS_IsUndefined (script.handlers[static_cast<size_t> (Event::Update)])) {
	    continue;
	}
	JSValue argument = script.binding.get ? this->toJs (script.binding.get ()) : JS_UNDEFINED;
	const JSValue result = this->call (script, Event::Update, 1, &argument);
	const ScriptValue returned = this->fromJs (result);
	JS_FreeValue (context, result);
	JS_FreeValue (context, argument);

	it = this->m_scripts.find (id);
	if (it != this->m_scripts.end () && !it->second.dead && isDefined (returned) && it->second.binding.set) {
	    it->second.binding.set (returned);
	}
    }

    this->runJobs ();
    this->sweep ();
    this->m_current = 0;
}

void ScriptEngine::dispatch (
    const Event event, const std::vector<ScriptValue>& arguments, const int only, const bool unowned
) {
    if (!this->m_started || this->m_broken || !this->m_booted) {
	return;
    }
    JSContext* context = this->m_context;
    std::vector<int> ids;
    for (const auto& [id, script] : this->m_scripts) {
	if (!script.dead && !JS_IsUndefined (script.handlers[static_cast<size_t> (event)])
	    && (only == 0 || script.layer == only || script.object == only || (unowned && script.layer == 0))) {
	    ids.push_back (id);
	}
    }
    if (ids.empty ()) {
	return;
    }

    std::vector<JSValue> values;
    values.reserve (arguments.size ());
    for (const auto& argument : arguments) {
	values.push_back (this->toJs (argument));
    }
    for (const int id : ids) {
	if (const auto it = this->m_scripts.find (id); it != this->m_scripts.end ()) {
	    JS_FreeValue (context, this->call (it->second, event, static_cast<int> (values.size ()), values.data ()));
	}
    }
    for (const JSValue value : values) {
	JS_FreeValue (context, value);
    }
    this->runJobs ();
    this->sweep ();
}

bool ScriptEngine::handles (const Event event, const int layer) const {
    return std::ranges::any_of (this->m_scripts | std::views::values, [&] (const Script& script) {
	return !script.dead && !JS_IsUndefined (script.handlers[static_cast<size_t> (event)])
	    && (layer == 0 || script.layer == layer || script.object == layer);
    });
}

ScriptValue ScriptEngine::evaluate (const std::string& source) {
    if (!this->boot ()) {
	return std::monostate ();
    }
    JSContext* context = this->m_context;
    this->m_depth++;
    this->m_deadline = std::chrono::steady_clock::now () + CallLimit;
    const JSValue result = JS_Eval (context, source.c_str (), source.size (), "<evaluate>", JS_EVAL_TYPE_GLOBAL);
    this->m_depth--;
    if (JS_IsException (result)) {
	this->fail (nullptr, "evaluate");
	return std::monostate ();
    }
    ScriptValue out = this->fromJs (result);
    JS_FreeValue (context, result);
    this->runJobs ();
    return out;
}

DynamicValue* ScriptEngine::currentValue () const {
    const auto it = this->m_scripts.find (this->m_current);
    return it == this->m_scripts.end () ? nullptr : it->second.value;
}

int ScriptEngine::currentObject () const {
    const auto it = this->m_scripts.find (this->m_current);
    return it == this->m_scripts.end () ? 0 : it->second.object;
}

JSValue ScriptEngine::userPropertiesObject (const std::string& json) {
    JSContext* context = this->m_context;
    if (!JS_IsFunction (context, this->m_convertUserProperties)) {
	return JS_UNDEFINED;
    }
    JSValue text = stringValue (context, json);
    const JSValue object = JS_Call (context, this->m_convertUserProperties, JS_UNDEFINED, 1, &text);
    JS_FreeValue (context, text);
    if (JS_IsException (object)) {
	this->fail (nullptr, "user properties");
	return JS_UNDEFINED;
    }
    return object;
}

void ScriptEngine::announce (const int id) {
    JSContext* context = this->m_context;
    const auto has = [&] (const Event event) {
	const auto it = this->m_scripts.find (id);
	return it != this->m_scripts.end () && !it->second.dead
	    && !JS_IsUndefined (it->second.handlers[static_cast<size_t> (event)]);
    };
    // every user property and setting counts as changed when a script starts
    if (has (Event::ApplyUserProperties) && this->m_host.allUserProperties) {
	JSValue properties = this->userPropertiesObject (this->m_host.allUserProperties ());
	if (!JS_IsUndefined (properties)) {
	    JS_FreeValue (context, this->call (this->m_scripts.at (id), Event::ApplyUserProperties, 1, &properties));
	}
	JS_FreeValue (context, properties);
    }
    if (has (Event::ApplyGeneralSettings) && this->m_host.generalSettings) {
	const nlohmann::json settings = nlohmann::json::parse (this->m_host.generalSettings (), nullptr, false);
	if (settings.is_object ()) {
	    JSValue argument = this->toJs (settings);
	    JS_FreeValue (context, this->call (this->m_scripts.at (id), Event::ApplyGeneralSettings, 1, &argument));
	    JS_FreeValue (context, argument);
	}
    }
}

void ScriptEngine::dispatchUserProperties (const std::string& json) {
    if (!this->m_started || this->m_broken || !this->m_booted || !this->handles (Event::ApplyUserProperties)) {
	return;
    }
    JSContext* context = this->m_context;
    JSValue properties = this->userPropertiesObject (json);
    if (JS_IsUndefined (properties)) {
	return;
    }
    std::vector<int> ids;
    for (const int id : this->m_scripts | std::views::keys) {
	ids.push_back (id);
    }
    for (const int id : ids) {
	if (const auto it = this->m_scripts.find (id); it != this->m_scripts.end ()) {
	    JS_FreeValue (context, this->call (it->second, Event::ApplyUserProperties, 1, &properties));
	}
    }
    JS_FreeValue (context, properties);
    this->runJobs ();
    this->sweep ();
}

void ScriptEngine::invokeCallback (const int id, const std::vector<ScriptValue>& arguments) {
    const auto it = this->m_callbacks.find (id);
    if (it == this->m_callbacks.end () || this->m_broken) {
	return;
    }
    JSContext* context = this->m_context;
    const int previous = this->m_current;
    // as the script that handed it over, when that script is still there
    this->enter (it->second.script);
    std::vector<JSValue> values;
    for (const auto& argument : arguments) {
	values.push_back (this->toJs (argument));
    }
    const JSValue function = JS_DupValue (context, it->second.function);
    this->m_depth++;
    if (this->m_depth == 1) {
	this->m_deadline = std::chrono::steady_clock::now () + CallLimit;
    }
    const JSValue result = JS_Call (context, function, JS_UNDEFINED, static_cast<int> (values.size ()), values.data ());
    this->m_depth--;
    if (JS_IsException (result)) {
	const auto script = this->m_scripts.find (this->m_current);
	this->fail (script != this->m_scripts.end () ? &script->second : nullptr, "callback");
    }
    JS_FreeValue (context, result);
    JS_FreeValue (context, function);
    for (const JSValue value : values) {
	JS_FreeValue (context, value);
    }
    if (previous != 0) {
	this->enter (previous);
    }
    this->runJobs ();
    this->sweep ();
}
