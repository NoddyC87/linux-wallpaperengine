#pragma once

#include <functional>
#include <map>
#include <string>
#include <vector>

#include "ScriptValue.h"

namespace WallpaperEngine::Scripting {
/**
 * What scripts see of one scene object (the scene, a layer, an effect, a material): named
 * properties they read and write, and methods they call. Scripts get an object with exactly these
 * members.
 */
class ScriptTarget {
public:
    using Getter = std::function<ScriptValue ()>;
    using Setter = std::function<void (const ScriptValue&)>;
    using Method = std::function<ScriptValue (const std::vector<ScriptValue>&)>;

    struct Property {
	Getter get;
	/** Empty for read-only properties */
	Setter set;
	/** The scene value behind the property, when it is one: a script may be attached to it */
	Data::Model::DynamicValue* value = nullptr;
	Data::Model::DynamicValue::UnderlyingType declared = Data::Model::DynamicValue::Null;
	float scale = 1.0f;
	int maxComponents = 4;
    };

    /** How a scene value is shown to scripts */
    enum class As {
	/** As it is stored */
	Stored,
	/** Stored in radians, shown in degrees */
	Degrees,
	/** Stored with an alpha, shown as Vec3 */
	Colour,
	/** Always a string, whatever the stored value looks like */
	Text,
	/** Always true or false */
	Flag,
    };

    explicit ScriptTarget (std::string kind) : kind (std::move (kind)) { }

    /** A property backed by a scene value; scripts attached to that value run with this object */
    ScriptTarget& value (const std::string& name, Data::Model::DynamicValue& value, As as = As::Stored);
    ScriptTarget& property (const std::string& name, Getter get, Setter set = nullptr);
    ScriptTarget& method (const std::string& name, Method method);

    /**
     * For objects whose members are not known ahead (a material has whatever values its shader
     * takes): asked for every name that is not a listed property. `dynamicGet` gives `undefined`
     * for names the object does not have.
     */
    std::function<ScriptValue (const std::string& name)> dynamicGet;
    std::function<void (const std::string& name, const ScriptValue& value)> dynamicSet;

    [[nodiscard]] const Property* find (const std::string& name) const;
    [[nodiscard]] const Method* findMethod (const std::string& name) const;

    /** "scene", "layer", "effect", "material", ... */
    std::string kind;
    /** For messages: the layer's name and the like */
    std::string label;
    /** The layer scripts of this object run for (`thisLayer`); the object itself for layers */
    int layer = 0;
    /** In the order they were added */
    std::vector<std::string> propertyNames;
    std::vector<std::string> methodNames;
    std::map<std::string, Property> properties;
    std::map<std::string, Method> methods;
};
} // namespace WallpaperEngine::Scripting
