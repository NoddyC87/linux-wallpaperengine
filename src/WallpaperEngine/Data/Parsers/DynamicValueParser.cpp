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
	valueIt = data.require ("value", "User setting must have a value");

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
	    auto animation = std::make_shared<KeyframeAnimation> ();

	    if (const auto options = anim->find ("options"); options != anim->end () && options->is_object ()) {
		animation->fps = options->value ("fps", 30.0f);
		animation->length = options->value ("length", 0.0f);
		animation->wrapLoop = options->value ("wraploop", true);
		const std::string mode = options->value ("mode", std::string ("loop"));
		animation->mode = mode == "mirror"	 ? KeyframeAnimation::Mode::Mirror
				  : mode == "single" ? KeyframeAnimation::Mode::Single
						     : KeyframeAnimation::Mode::Loop;
	    }

	    for (int channel = 0; channel < 4; channel++) {
		const auto keys = anim->find ("c" + std::to_string (channel));
		if (keys == anim->end () || !keys->is_array ()) {
		    break;
		}

		std::vector<Keyframe> frames;
		for (const auto& key : *keys) {
		    if (!key.is_object () || !key.contains ("frame") || !key.contains ("value") || !key["value"].is_number ()) {
			continue;
		    }
		    const auto handleOn = [&key] (const char* name) {
			const auto h = key.find (name);
			return h != key.end () && h->is_object () && h->value ("enabled", false);
		    };
		    frames.push_back ({
			.frame = key["frame"].get<float> (),
			.value = key["value"].get<float> (),
			.eased = handleOn ("back") || handleOn ("front"),
		    });
		}
		std::sort (frames.begin (), frames.end (), [] (const Keyframe& a, const Keyframe& b) { return a.frame < b.frame; });
		animation->channels.push_back (std::move (frames));
	    }

	    if (!animation->channels.empty () && !animation->channels.front ().empty ()) {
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