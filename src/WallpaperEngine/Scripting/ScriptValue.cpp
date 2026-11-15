#include "ScriptValue.h"

#include <cmath>
#include <sstream>

using namespace WallpaperEngine::Scripting;
using WallpaperEngine::Data::Model::DynamicValue;

namespace {
template <class... Ts> struct Overloaded : Ts... {
    using Ts::operator()...;
};
template <class... Ts> Overloaded (Ts...) -> Overloaded<Ts...>;

/** Numbers in a string, separated by spaces; how many were read */
int parseNumbers (const std::string& text, glm::vec4& out) {
    std::istringstream stream (text);
    int count = 0;
    float number = 0.0f;
    while (count < 4 && stream >> number) {
	out[count++] = number;
    }
    return count;
}

std::string numberText (const double value) {
    if (std::isfinite (value) && value == std::floor (value) && std::fabs (value) < 1e15) {
	return std::to_string (static_cast<long long> (value));
    }
    std::ostringstream stream;
    stream.precision (15);
    stream << value;
    return stream.str ();
}
} // namespace

ScriptValue WallpaperEngine::Scripting::makeRecord (std::vector<std::pair<std::string, ScriptValue>> fields) {
    auto record = std::make_shared<ScriptRecord> ();
    record->fields = std::move (fields);
    return record;
}

ScriptValue WallpaperEngine::Scripting::makeList (std::vector<ScriptValue> items) {
    auto list = std::make_shared<ScriptList> ();
    list->items = std::move (items);
    return list;
}

bool WallpaperEngine::Scripting::isDefined (const ScriptValue& value) {
    return !std::holds_alternative<std::monostate> (value);
}

double WallpaperEngine::Scripting::toNumber (const ScriptValue& value, const double fallback) {
    return std::visit (
	Overloaded {
	    [&] (const bool v) -> double { return v ? 1.0 : 0.0; },
	    [&] (const double v) -> double { return v; },
	    [&] (const std::string& v) -> double {
		try {
		    std::size_t used = 0;
		    const double number = std::stod (v, &used);
		    return used > 0 ? number : fallback;
		} catch (const std::exception&) {
		    return fallback;
		}
	    },
	    [&] (const glm::vec2& v) -> double { return v.x; },
	    [&] (const glm::vec3& v) -> double { return v.x; },
	    [&] (const glm::vec4& v) -> double { return v.x; },
	    [&] (const nlohmann::json& v) -> double { return v.is_number () ? v.get<double> () : fallback; },
	    [&] (const auto&) -> double { return fallback; },
	},
	value
    );
}

bool WallpaperEngine::Scripting::toBool (const ScriptValue& value, const bool fallback) {
    return std::visit (
	Overloaded {
	    [&] (const bool v) { return v; },
	    [&] (const double v) { return v != 0.0 && !std::isnan (v); },
	    [&] (const std::string& v) { return !v.empty () && v != "0" && v != "false"; },
	    [&] (const std::nullptr_t) { return false; },
	    [&] (const std::monostate) { return fallback; },
	    [&] (const auto&) { return true; },
	},
	value
    );
}

std::string WallpaperEngine::Scripting::toText (const ScriptValue& value) {
    return std::visit (
	Overloaded {
	    [] (const std::monostate) -> std::string { return "undefined"; },
	    [] (const std::nullptr_t) -> std::string { return "null"; },
	    [] (const bool v) -> std::string { return v ? "true" : "false"; },
	    [] (const double v) -> std::string { return numberText (v); },
	    [] (const std::string& v) -> std::string { return v; },
	    [] (const glm::vec2& v) -> std::string { return numberText (v.x) + " " + numberText (v.y); },
	    [] (const glm::vec3& v) -> std::string {
		return numberText (v.x) + " " + numberText (v.y) + " " + numberText (v.z);
	    },
	    [] (const glm::vec4& v) -> std::string {
		return numberText (v.x) + " " + numberText (v.y) + " " + numberText (v.z) + " " + numberText (v.w);
	    },
	    [] (const ScriptObjectRef&) -> std::string { return "[object]"; },
	    [] (const nlohmann::json& v) -> std::string { return v.is_string () ? v.get<std::string> () : v.dump (); },
	    [] (const auto&) -> std::string { return "[object]"; },
	},
	value
    );
}

glm::vec4 WallpaperEngine::Scripting::toVector (const ScriptValue& value) {
    return std::visit (
	Overloaded {
	    [] (const bool v) { return glm::vec4 (v ? 1.0f : 0.0f); },
	    [] (const double v) { return glm::vec4 (static_cast<float> (v)); },
	    [] (const std::string& v) {
		glm::vec4 out (0.0f);
		if (parseNumbers (v, out) == 1) {
		    out = glm::vec4 (out.x);
		}
		return out;
	    },
	    [] (const glm::vec2& v) { return glm::vec4 (v, 0.0f, 0.0f); },
	    [] (const glm::vec3& v) { return glm::vec4 (v, 0.0f); },
	    [] (const glm::vec4& v) { return v; },
	    [] (const auto&) { return glm::vec4 (0.0f); },
	},
	value
    );
}

int WallpaperEngine::Scripting::components (const ScriptValue& value) {
    return std::visit (
	Overloaded {
	    [] (const bool) { return 1; },
	    [] (const double) { return 1; },
	    [] (const glm::vec2&) { return 2; },
	    [] (const glm::vec3&) { return 3; },
	    [] (const glm::vec4&) { return 4; },
	    [] (const auto&) { return 0; },
	},
	value
    );
}

ScriptValue
WallpaperEngine::Scripting::fromDynamic (const DynamicValue& value, const float scale, const int maxComponents) {
    switch (value.getType ()) {
	case DynamicValue::Boolean:
	    return value.getBool ();
	case DynamicValue::Int:
	    return static_cast<double> (value.getInt ()) * scale;
	case DynamicValue::Float:
	    return static_cast<double> (value.getFloat ()) * scale;
	case DynamicValue::String:
	    return value.getString ();
	case DynamicValue::Vec2:
	    return value.getVec2 () * scale;
	case DynamicValue::Vec3:
	    if (maxComponents < 3) {
		return value.getVec2 () * scale;
	    }
	    return value.getVec3 () * scale;
	case DynamicValue::Vec4:
	    if (maxComponents < 3) {
		return value.getVec2 () * scale;
	    }
	    if (maxComponents < 4) {
		return value.getVec3 () * scale;
	    }
	    return value.getVec4 () * scale;
	default:
	    return nullptr;
    }
}

void WallpaperEngine::Scripting::assignDynamic (
    DynamicValue& target, const ScriptValue& value, const DynamicValue::UnderlyingType declared, const float scale
) {
    constexpr auto source = DynamicValue::UpdateSource::Script;
    if (!isDefined (value) || std::holds_alternative<ScriptObjectRef> (value)) {
	return;
    }
    const float divide = scale != 0.0f ? 1.0f / scale : 1.0f;

    switch (declared) {
	case DynamicValue::Boolean:
	    target.update (toBool (value), source);
	    return;
	case DynamicValue::Int:
	    // whole numbers stay whole; a script may still give a property loaded as "1" a fraction
	    if (const double number = toNumber (value) * divide; number == std::floor (number)) {
		target.update (static_cast<int> (number), source);
	    } else {
		target.update (static_cast<float> (number), source);
	    }
	    return;
	case DynamicValue::Float:
	    if (std::holds_alternative<std::nullptr_t> (value)) {
		return;
	    }
	    target.update (static_cast<float> (toNumber (value) * divide), source);
	    return;
	case DynamicValue::String:
	    if (std::holds_alternative<std::nullptr_t> (value)) {
		target.update (std::string (), source);
	    } else {
		target.update (toText (value), source);
	    }
	    return;
	case DynamicValue::Vec2:
	case DynamicValue::Vec3:
	case DynamicValue::Vec4:
	    {
		int given = components (value);
		glm::vec4 vector = toVector (value);
		if (const auto* text = std::get_if<std::string> (&value)) {
		    glm::vec4 parsed (0.0f);
		    given = parseNumbers (*text, parsed);
		    vector = given == 1 ? glm::vec4 (parsed.x) : parsed;
		}
		if (given == 0) {
		    return;
		}
		vector *= divide;
		const int wanted = declared == DynamicValue::Vec2 ? 2 : declared == DynamicValue::Vec3 ? 3 : 4;
		// a number fills every component a script vector would have; what a shorter vector
		// leaves out stays as it is (the alpha of a colour)
		const glm::vec4 current = wanted == 2 ? glm::vec4 (target.getVec2 (), 0.0f, 0.0f)
		    : wanted == 3                     ? glm::vec4 (target.getVec3 (), 0.0f)
						      : target.getVec4 ();
		const int filled = given == 1 ? std::min (wanted, 3) : given;
		for (int i = filled; i < 4; i++) {
		    vector[i] = current[i];
		}
		if (wanted == 2) {
		    target.update (glm::vec2 (vector), source);
		} else if (wanted == 3) {
		    target.update (glm::vec3 (vector), source);
		} else {
		    target.update (vector, source);
		}
		return;
	    }
	default:
	    break;
    }

    // a property that held nothing takes whatever the script gives it
    std::visit (
	Overloaded {
	    [&] (const bool v) { target.update (v, source); },
	    [&] (const double v) { target.update (static_cast<float> (v * divide), source); },
	    [&] (const std::string& v) { target.update (v, source); },
	    [&] (const glm::vec2& v) { target.update (v * divide, source); },
	    [&] (const glm::vec3& v) { target.update (v * divide, source); },
	    [&] (const glm::vec4& v) { target.update (v * divide, source); },
	    [&] (const auto&) { },
	},
	value
    );
}
