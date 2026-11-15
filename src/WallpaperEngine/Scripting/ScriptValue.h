#pragma once

#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include <glm/glm.hpp>
#include <nlohmann/json.hpp>

#include "WallpaperEngine/Data/Model/DynamicValue.h"

namespace WallpaperEngine::Scripting {
/** A scene object a script holds (a layer, the scene, an effect, a material); 0 is no object */
struct ScriptObjectRef {
    int handle = 0;
    bool operator== (const ScriptObjectRef&) const = default;
};
/** A function a script handed over, to be called later (`ScriptEngine::invokeCallback`) */
struct ScriptCallback {
    int id = 0;
    bool operator== (const ScriptCallback&) const = default;
};
struct ScriptRecord;
struct ScriptList;

/**
 * What crosses between scripts and the renderer: `undefined`, `null`, booleans, numbers, strings,
 * vectors and matrices (the script classes Vec2, Vec3, Vec4, Mat3 and Mat4), scene objects, and
 * anything else as JSON.
 * The renderer can also hand scripts an object with named members or an array, made of these.
 */
using ScriptValue = std::variant<
    std::monostate, std::nullptr_t, bool, double, std::string, glm::vec2, glm::vec3, glm::vec4, ScriptObjectRef,
    nlohmann::json, std::shared_ptr<ScriptRecord>, std::shared_ptr<ScriptList>, glm::mat3, glm::mat4, ScriptCallback>;

/** An object for scripts: members in order */
struct ScriptRecord {
    std::vector<std::pair<std::string, ScriptValue>> fields;
};
/** An array for scripts */
struct ScriptList {
    std::vector<ScriptValue> items;
};
[[nodiscard]] ScriptValue makeRecord (std::vector<std::pair<std::string, ScriptValue>> fields);
[[nodiscard]] ScriptValue makeList (std::vector<ScriptValue> items);

/** Whether a script passed a value at all (`undefined` and a missing argument are not values) */
[[nodiscard]] bool isDefined (const ScriptValue& value);
[[nodiscard]] double toNumber (const ScriptValue& value, double fallback = 0.0);
[[nodiscard]] bool toBool (const ScriptValue& value, bool fallback = false);
[[nodiscard]] std::string toText (const ScriptValue& value);
/** Vectors of any size, a number (repeated) or a string of numbers; missing components are 0 */
[[nodiscard]] glm::vec4 toVector (const ScriptValue& value);
/** 1 for numbers and booleans, 2 to 4 for vectors, 0 for the rest */
[[nodiscard]] int components (const ScriptValue& value);

/**
 * The value of a scene property for a script. `scale` multiplies numbers and vectors on the way
 * out (angles are kept in radians and scripts see degrees); vectors are cut to `maxComponents`
 * (colours are kept with an alpha and scripts see Vec3).
 */
[[nodiscard]] ScriptValue
fromDynamic (const Data::Model::DynamicValue& value, float scale = 1.0f, int maxComponents = 4);
/**
 * Stores a script's value in a scene property, converted to the kind of value the property held
 * when it was loaded (`declared`). A vector with fewer components than the property keeps the
 * property's remaining ones. `undefined` and unusable values leave the property alone.
 */
void assignDynamic (
    Data::Model::DynamicValue& target, const ScriptValue& value, Data::Model::DynamicValue::UnderlyingType declared,
    float scale = 1.0f
);
} // namespace WallpaperEngine::Scripting
