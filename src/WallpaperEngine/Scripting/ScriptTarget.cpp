#include "ScriptTarget.h"

#include <glm/gtc/constants.hpp>

using namespace WallpaperEngine::Scripting;
using WallpaperEngine::Data::Model::DynamicValue;

ScriptTarget& ScriptTarget::value (const std::string& name, DynamicValue& value, const As as) {
    Property entry;
    entry.value = &value;
    entry.declared = value.getType ();

    switch (as) {
	case As::Degrees:
	    entry.scale = 180.0f / glm::pi<float> ();
	    break;
	case As::Colour:
	    entry.maxComponents = 3;
	    break;
	case As::Text:
	    entry.declared = DynamicValue::String;
	    break;
	case As::Flag:
	    entry.declared = DynamicValue::Boolean;
	    break;
	default:
	    break;
    }

    const auto declared = entry.declared;
    const float scale = entry.scale;
    const int maxComponents = entry.maxComponents;
    DynamicValue* target = &value;

    entry.get = [target, declared, scale, maxComponents] () -> ScriptValue {
	ScriptValue current = fromDynamic (*target, scale, maxComponents);
	if (declared == DynamicValue::String && !std::holds_alternative<std::string> (current)) {
	    return std::holds_alternative<std::nullptr_t> (current) ? std::string () : toText (current);
	}
	if (declared == DynamicValue::Boolean && !std::holds_alternative<bool> (current)) {
	    return toBool (current);
	}
	return current;
    };
    const Getter get = entry.get;
    // scripts hand back what they were given most frames: only a new value is stored, so what
    // follows the value (uniforms, text layout) is not woken for nothing
    entry.set = [target, declared, scale, get] (const ScriptValue& given) {
	if (given == get ()) {
	    return;
	}
	assignDynamic (*target, given, declared, scale);
    };

    if (!this->properties.contains (name)) {
	this->propertyNames.push_back (name);
    }
    this->properties[name] = std::move (entry);
    return *this;
}

ScriptTarget& ScriptTarget::property (const std::string& name, Getter get, Setter set) {
    if (!this->properties.contains (name)) {
	this->propertyNames.push_back (name);
    }
    Property entry;
    entry.get = std::move (get);
    entry.set = std::move (set);
    this->properties[name] = std::move (entry);
    return *this;
}

ScriptTarget& ScriptTarget::method (const std::string& name, Method method) {
    if (!this->methods.contains (name)) {
	this->methodNames.push_back (name);
    }
    this->methods[name] = std::move (method);
    return *this;
}

const ScriptTarget::Property* ScriptTarget::find (const std::string& name) const {
    const auto it = this->properties.find (name);
    return it == this->properties.end () ? nullptr : &it->second;
}

const ScriptTarget::Method* ScriptTarget::findMethod (const std::string& name) const {
    const auto it = this->methods.find (name);
    return it == this->methods.end () ? nullptr : &it->second;
}
