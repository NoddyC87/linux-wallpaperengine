#include "DynamicValueParser.h"

#include "UserSettingParser.h"
#include "WallpaperEngine/Data/Model/DynamicValue.h"
#include "WallpaperEngine/Data/Model/KeyframeAnimation.h"

#include <algorithm>
#include <sstream>

using namespace WallpaperEngine::Data::Parsers;
using namespace WallpaperEngine::Data::Model;

DynamicValueUniquePtr DynamicValueParser::parse (const json& data, const Properties& properties, bool expectColor) {
    auto value = std::make_unique<DynamicValue> ();
    auto valueIt = data;
    std::optional<std::string> scriptSource = std::nullopt;
    std::optional<json> scriptPropsJson = std::nullopt;

    if (data.is_object ()) {
	const auto user = data.optional ("user");
	const auto script = data.optional ("script");
	// an object without "value" (only a binding) starts from nothing
	const auto staticValue = data.find ("value");
	valueIt = staticValue != data.end () ? json (*staticValue) : json ();

	if (script.has_value () && !script->is_null ()) {
	    scriptSource = script->get<std::string> ();
	    scriptPropsJson = data.optional ("scriptproperties");
	}
    }

    // actual value parsing
    if (valueIt.is_string ()) {
	if (expectColor) {
	    value->update (Builders::ColorBuilder::parse (valueIt), DynamicValue::UpdateSource::Initialization);
	} else {
	    std::string str = valueIt;
	    int size = Builders::VectorBuilder::preparseSize (str);

	    // Only all-numeric, space-separated strings are vectors ("1 0.5 0"). Text values such as
	    // a date format "{day}, {month} {date}" were parsed as Vec3, so scripts calling string
	    // methods on them failed.
	    if (size > 1) {
		std::istringstream tokens (str);
		std::string token;
		while (tokens >> token) {
		    std::size_t parsed = 0;
		    try {
			std::stof (token, &parsed);
		    } catch (const std::exception&) {
			parsed = 0;
		    }
		    if (parsed != token.size ()) {
			size = 1;
			break;
		    }
		}
	    }

	    if (size == 1) {
		// scalar? text value?
		std::size_t parsed = 0;
		try {
		    float f = std::stof (str, &parsed);

		    if (parsed == str.size ()) {
			value->update (f, DynamicValue::UpdateSource::Initialization);
		    } else {
			value->update (str, DynamicValue::UpdateSource::Initialization);
		    }
		} catch (const std::exception&) {
		    value->update (str, DynamicValue::UpdateSource::Initialization);
		}
	    } else if (size == 2) {
		value->update (static_cast<glm::vec2> (valueIt), DynamicValue::UpdateSource::Initialization);
	    } else if (size == 3) {
		value->update (static_cast<glm::vec3> (valueIt), DynamicValue::UpdateSource::Initialization);
	    } else {
		value->update (static_cast<glm::vec4> (valueIt), DynamicValue::UpdateSource::Initialization);
	    }
	}
    } else if (valueIt.is_number_integer ()) {
	value->update (valueIt.get<int> (), DynamicValue::UpdateSource::Initialization);
    } else if (valueIt.is_number_float ()) {
	value->update (valueIt.get<float> (), DynamicValue::UpdateSource::Initialization);
    } else if (valueIt.is_boolean ()) {
	value->update (valueIt.get<bool> (), DynamicValue::UpdateSource::Initialization);
    } else if (valueIt.is_null ()) {
	// null value with no connection to property
	value->update (DynamicValue::UpdateSource::Initialization);
    }

    // timeline (keyframe) animation: {"value": x, "animation": {"c0": [...], "options": {...}}}
    if (data.is_object ()) {
	if (const auto anim = data.find ("animation"); anim != data.end () && anim->is_object ()) {
	    if (auto animation = parseAnimation (*anim, valueIt)) {
		value->setAnimation (std::move (animation));
	    }
	}
    }

    if (scriptSource.has_value ()) {
	std::map<std::string, UserSettingUniquePtr> scriptProps;

	if (scriptPropsJson.has_value () && scriptPropsJson->is_object ()) {
	    for (const auto& [key, propData] : scriptPropsJson->items ()) {
		scriptProps[key] = UserSettingParser::parse (propData, properties);
	    }
	}

	value->setProperties (std::move (scriptProps));
	value->setScriptSource (scriptSource.value ());
    }

    return value;
}

std::shared_ptr<KeyframeAnimation> DynamicValueParser::parseAnimation (const json& anim, const json& staticValue) {
    const auto number = [] (const json& object, const char* key, float& out) {
	const auto it = object.find (key);
	if (it == object.end () || !it->is_number ()) {
	    return false;
	}
	out = it->get<float> ();
	return true;
    };

    // "length" (frames) and "fps" are both required, and both must give a positive duration
    const auto options = anim.find ("options");
    float length = 0.0f, fps = 0.0f;
    if (options == anim.end () || !options->is_object () || !number (*options, "length", length)
	|| !number (*options, "fps", fps) || fps <= 0.0f || static_cast<int> (length) <= 0) {
	return nullptr;
    }

    auto animation = std::make_shared<KeyframeAnimation> ();
    animation->fps = fps;
    animation->length = static_cast<int> (length);
    const auto flag = [&options] (const char* key) {
	const auto it = options->find (key);
	return it != options->end () && it->is_boolean () && it->get<bool> ();
    };
    animation->wrapLoop = flag ("wraploop");
    animation->random = flag ("random");
    animation->startPaused = flag ("startpaused");
    if (const auto mode = options->find ("mode"); mode != options->end () && mode->is_string ()) {
	const std::string name = mode->get<std::string> ();
	animation->mode = name == "mirror" ? KeyframeAnimation::Mode::Mirror
	    : name == "single"             ? KeyframeAnimation::Mode::Single
					   : KeyframeAnimation::Mode::Loop;
    }
    if (const auto name = options->find ("name"); name != options->end () && name->is_string ()) {
	animation->name = name->get<std::string> ();
    }
    if (const auto events = options->find ("events"); events != options->end () && events->is_array ()) {
	for (const auto& event : *events) {
	    float frame = 0.0f;
	    if (event.is_object () && number (event, "frame", frame) && event.contains ("name")
		&& event["name"].is_string ()) {
		animation->events.push_back ({ .time = frame / fps, .name = event["name"].get<std::string> () });
	    }
	}
    }

    // "relative": the keys are offsets from the static value (only when that value is a vector
    // written as a string)
    glm::vec3 offset (0.0f);
    if (anim.contains ("relative") && staticValue.is_string ()
	&& Builders::VectorBuilder::preparseSize (staticValue.get<std::string> ()) == 3) {
	try {
	    offset = static_cast<glm::vec3> (staticValue);
	} catch (const std::exception&) {
	    offset = glm::vec3 (0.0f);
	}
    }

    // one channel per component; a channel is only read when the one before it was there
    for (int channel = 0; channel < 4; channel++) {
	const auto keys = anim.find ("c" + std::to_string (channel));
	if (keys == anim.end () || !keys->is_array ()) {
	    break;
	}

	std::vector<Keyframe> frames;
	for (const auto& key : *keys) {
	    float frame = 0.0f, keyValue = 0.0f;
	    if (!key.is_object () || !number (key, "frame", frame) || !number (key, "value", keyValue)) {
		continue;
	    }
	    // frames must rise; a key that does not is dropped
	    if (!frames.empty () && static_cast<int> (frame) <= frames.back ().frame) {
		continue;
	    }

	    Keyframe parsed { .frame = static_cast<int> (frame), .value = keyValue };
	    if (channel < 3) {
		parsed.value += offset[channel];
	    }
	    if (const auto step = key.find ("step"); step != key.end () && step->is_boolean () && step->get<bool> ()) {
		parsed.step = true;
	    } else {
		// a handle counts when it is an object and "enabled" is true or missing
		const auto handle = [&key, &number] (const char* name, glm::vec2& out) {
		    const auto it = key.find (name);
		    if (it == key.end () || !it->is_object ()) {
			return false;
		    }
		    if (const auto enabled = it->find ("enabled");
			enabled != it->end () && enabled->is_boolean () && !enabled->get<bool> ()) {
			return false;
		    }
		    number (*it, "x", out.x);
		    number (*it, "y", out.y);
		    return true;
		};
		handle ("back", parsed.back);
		parsed.hasFront = handle ("front", parsed.front);
	    }
	    frames.push_back (parsed);
	}
	animation->channels.push_back (std::move (frames));
    }

    if (animation->channels.empty () || animation->channels.front ().empty ()) {
	return nullptr;
    }
    animation->prepare ();
    return animation;
}
