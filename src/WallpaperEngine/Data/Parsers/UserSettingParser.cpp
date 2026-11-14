#include "UserSettingParser.h"
#include "DynamicValueParser.h"

#include "WallpaperEngine/Data/Model/Property.h"
#include "WallpaperEngine/Data/Model/UserSetting.h"

using namespace WallpaperEngine::Data::Parsers;
using namespace WallpaperEngine::Data::Builders;

UserSettingUniquePtr UserSettingParser::parse (const json& data, const Properties& properties, bool expectColor) {
    auto value = DynamicValueParser::parse (data, properties, expectColor);
    PropertySharedPtr property;
    std::optional<ConditionInfo> condition = std::nullopt;

    if (data.is_object ()) {
	const auto user = data.optional ("user");

	if (user.has_value () && !user->is_null ()) {
	    std::string source;

	    // "user" is a property name, or {name, condition, type}. Without a string "name" the
	    // binding is ignored; "condition" is optional (the value then simply follows the property)
	    if (const auto& it = *user; it.is_string ()) {
		source = it;
	    } else if (it.is_object () && it.contains ("name") && it["name"].is_string ()) {
		source = it["name"].get<std::string> ();
		const auto type = it.find ("type");
		const std::string typeName = type != it.end () && type->is_string () ? type->get<std::string> () : "";
		const auto bindingSource = typeName == "system" ? ConditionInfo::Source::System
		    : typeName == "usershortcut"                ? ConditionInfo::Source::UserShortcut
								: ConditionInfo::Source::Property;
		if (const auto cond = it.find ("condition"); cond != it.end () && !cond->is_null ()) {
		    condition = ConditionInfo {
			.name = source,
			.condition = cond->is_string () ? cond->get<std::string> () : cond->dump (),
			.source = bindingSource,
		    };
		}
	    }

	    if (const auto propertyIt = properties.find (source); propertyIt != properties.end ()) {
		property = propertyIt->second;
	    }
	}
    }

    // TODO: This might need to be removed if it causes issues with default values
    // Connect to property if one is specified (this allows property overrides to propagate)
    if (property != nullptr) {
	if (condition.has_value ()) {
	    value->attachCondition (condition.value ());
	}

	value->connect (property.get ());
    }

    return std::make_unique<UserSetting> (UserSetting {
	.value = std::move (value),
	.property = property,
	.condition = condition,
    });
}
