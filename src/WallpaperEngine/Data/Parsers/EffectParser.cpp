#include "EffectParser.h"
#include "WallpaperEngine/Data/Utils/LenientJson.h"

#include "MaterialParser.h"
#include <algorithm>
#include <sstream>

#include "WallpaperEngine/Data/Model/DynamicValue.h"
#include "WallpaperEngine/Data/Model/Effect.h"
#include "WallpaperEngine/Data/Model/Material.h"
#include "WallpaperEngine/Data/Model/Project.h"
#include "WallpaperEngine/FileSystem/Container.h"

using namespace WallpaperEngine::Data::Parsers;
using namespace WallpaperEngine::Data::Model;

EffectUniquePtr EffectParser::load (const Project& project, const std::string& filename) {
    const auto effectJson = JSON::parse (Utils::lenientJson (project.assetLocator->readString (filename)));

    return parse (effectJson, project);
}

EffectUniquePtr EffectParser::parse (const JSON& it, const Project& project) {
    const auto dependencies = it.optional ("dependencies");
    const auto fbos = it.optional ("fbos");

    return std::make_unique<Effect> (Effect {
	.name = it.optional<std::string> ("name", ""),
	.description = it.optional<std::string> ("description", ""),
	.group = it.optional<std::string> ("group", ""),
	.preview = it.optional<std::string> ("preview", ""),
	.dependencies = dependencies.has_value () ? parseDependencies (*dependencies) : std::vector<std::string> {},
	.passes = parseEffectPasses (it.require ("passes", "Effect file must have passes"), project),
	.fbos = fbos.has_value () ? parseFBOs (*fbos) : std::vector<FBOUniquePtr> {},
    });
}

std::vector<std::string> EffectParser::parseDependencies (const JSON& it) {
    std::vector<std::string> result = {};

    if (!it.is_array ()) {
	return result;
    }

    for (const auto& cur : it) {
	result.push_back (cur);
    }

    return result;
}

std::vector<EffectPassUniquePtr> EffectParser::parseEffectPasses (const JSON& it, const Project& project) {
    std::vector<EffectPassUniquePtr> result = {};

    if (!it.is_array ()) {
	return result;
    }

    for (const auto& cur : it) {
	if (!cur.is_object ()) {
	    continue;
	}
	const auto binds = cur.optional ("bind");
	const auto command = cur.optional ("command");
	const auto material = cur.optional ("material");
	const auto conditions = cur.optional ("conditions");
	const bool isCommand = command.has_value () && command->is_string ();

	auto pass = std::make_unique<EffectPass> (EffectPass {
	    .material = material.has_value () && !isCommand ? MaterialParser::load (project, *material)
							    : std::optional<MaterialUniquePtr> {},
	    .binds = binds.has_value () ? parseBinds (binds.value ()) : std::map<int, std::string> {},
	    .command = isCommand ? (command->get<std::string> () == "copy" ? Command_Copy : Command_Swap)
				 : std::optional<PassCommandType> {},
	    .source = cur.optional<std::string> ("source"),
	    .target = cur.optional<std::string> ("target"),
	});
	pass->conditions = conditions.has_value () ? parseConditions (*conditions) : EffectConditions {};
	pass->compose = cur.optional ("compose", false);
	if (binds.has_value () && binds->is_array ()) {
	    for (const auto& bind : *binds) {
		if (bind.is_object () && bind.contains ("conditions") && bind.contains ("index")
		    && bind["index"].is_number ()) {
		    pass->bindConditions[bind["index"].get<int> ()] = parseConditions (bind["conditions"]);
		}
	    }
	}
	result.push_back (std::move (pass));
    }

    return result;
}

EffectConditions EffectParser::parseConditions (const JSON& it) {
    EffectConditions result;

    // a list of objects; each key is an option name, each value a number or {value, op}
    if (!it.is_array ()) {
	return result;
    }
    for (const auto& element : it) {
	if (!element.is_object ()) {
	    continue;
	}
	for (const auto& [key, spec] : element.items ()) {
	    EffectCondition condition { .combo = key };
	    if (spec.is_number ()) {
		condition.value = static_cast<int> (spec.get<double> ());
	    } else if (spec.is_object ()) {
		if (const auto value = spec.find ("value"); value != spec.end () && value->is_number ()) {
		    condition.value = static_cast<int> (value->get<double> ());
		}
		if (const auto op = spec.find ("op"); op != spec.end () && op->is_string ()) {
		    const std::string name = op->get<std::string> ();
		    condition.op = name == "ge" ? EffectCondition::Operator::GreaterOrEqual
			: name == "gt"          ? EffectCondition::Operator::Greater
			: name == "le"          ? EffectCondition::Operator::LessOrEqual
			: name == "lt"          ? EffectCondition::Operator::Less
						: EffectCondition::Operator::Equal;
		}
	    } else {
		// anything else cannot fail
		continue;
	    }
	    result.push_back (std::move (condition));
	}
    }
    return result;
}

bool WallpaperEngine::Data::Model::conditionsHold (const EffectConditions& conditions, const ComboMap& combos) {
    for (const auto& condition : conditions) {
	const auto found = combos.find (condition.combo);
	const int current = found == combos.end () ? 0 : found->second;
	bool holds = false;
	switch (condition.op) {
	    case EffectCondition::Operator::GreaterOrEqual:
		holds = current >= condition.value;
		break;
	    case EffectCondition::Operator::Greater:
		holds = current > condition.value;
		break;
	    case EffectCondition::Operator::LessOrEqual:
		holds = current <= condition.value;
		break;
	    case EffectCondition::Operator::Less:
		holds = current < condition.value;
		break;
	    default:
		holds = current == condition.value;
		break;
	}
	if (!holds) {
	    return false;
	}
    }
    return true;
}

std::map<int, std::string> EffectParser::parseBinds (const JSON& it) {
    std::map<int, std::string> result = {};

    if (!it.is_array ()) {
	return result;
    }

    for (const auto& cur : it) {
	// each binding needs a name and a numeric slot; anything else is skipped
	if (!cur.is_object () || !cur.contains ("name") || !cur["name"].is_string () || !cur.contains ("index")
	    || !cur["index"].is_number ()) {
	    continue;
	}
	result.emplace (cur["index"].get<int> (), cur["name"].get<std::string> ());
    }

    return result;
}

std::vector<FBOUniquePtr> EffectParser::parseFBOs (const JSON& it) {
    std::vector<FBOUniquePtr> result = {};

    if (!it.is_array ()) {
	return result;
    }

    for (const auto& cur : it) {
	// a target needs a name and a format, both text
	if (!cur.is_object () || !cur.contains ("name") || !cur["name"].is_string () || !cur.contains ("format")
	    || !cur["format"].is_string ()) {
	    continue;
	}
	const auto number = [&cur] (const char* key) -> std::optional<int> {
	    const auto found = cur.find (key);
	    if (found == cur.end () || !found->is_number ()) {
		return std::nullopt;
	    }
	    return static_cast<int> (found->get<double> ());
	};

	auto fbo = std::make_unique<FBO> (FBO {
	    .name = cur["name"].get<std::string> (),
	    .format = cur["format"].get<std::string> (),
	    .scale = static_cast<float> (std::max (1, number ("scale").value_or (1))),
	    .unique = cur.optional ("unique", false),
	});
	fbo->width = number ("width");
	fbo->height = number ("height");
	fbo->fit = number ("fit");
	fbo->repeat = cur.optional<std::string> ("uvs", "") == "repeat";
	if (const auto clear = cur.find ("clear"); clear != cur.end () && clear->is_string ()) {
	    // "r g b a": only a full set of four numbers counts
	    std::istringstream stream (clear->get<std::string> ());
	    glm::vec4 colour (0.0f);
	    if (stream >> colour.r >> colour.g >> colour.b >> colour.a) {
		fbo->clear = colour;
	    }
	}
	if (const auto conditions = cur.find ("conditions"); conditions != cur.end ()) {
	    fbo->conditions = parseConditions (*conditions);
	}
	result.push_back (std::move (fbo));
    }

    return result;
}