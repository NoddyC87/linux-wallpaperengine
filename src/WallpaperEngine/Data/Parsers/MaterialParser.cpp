#include "MaterialParser.h"
#include "WallpaperEngine/Data/Utils/LenientJson.h"

#include <algorithm>
#include <cctype>

#include "TextureParser.h"
#include "WallpaperEngine/Data/Model/Material.h"
#include "WallpaperEngine/Data/Model/Project.h"
#include "WallpaperEngine/Data/Parsers/ShaderConstantParser.h"
#include "WallpaperEngine/FileSystem/Container.h"

using namespace WallpaperEngine::Data::Parsers;
using namespace WallpaperEngine::Data::Model;

MaterialUniquePtr MaterialParser::load (const Project& project, const std::string& filename) {
    const auto materialJson = JSON::parse (Utils::lenientJson (project.assetLocator->readString (filename)));

    return parse (materialJson, filename, project);
}

MaterialUniquePtr MaterialParser::parse (const JSON& it, const std::string& filename, const Project& project) {
    return std::make_unique<Material> (Material {
	.filename = filename,
	.passes = parsePasses (it.require ("passes", "Material must have passes to render"), project),
    });
}

std::vector<MaterialPassUniquePtr> MaterialParser::parsePasses (const JSON& it, const Project& project) {
    std::vector<MaterialPassUniquePtr> result = {};

    if (!it.is_array ()) {
	return result;
    }

    for (const auto& cur : it) {
	result.push_back (parsePass (cur, project));
    }

    return result;
}

MaterialPassUniquePtr MaterialParser::parsePass (const JSON& it, const Project& project) {
    const auto textures = it.optional ("textures");
    const auto usertextures = it.optional ("usertextures");
    const auto combos = it.optional ("combos");
    // "usershadervalues" binds a material constant to a project property the other way round
    // from constantshadervalues: { "<property>": "<constant>" } (Eagle Flag's flag colours).
    // Fold them into the constants as property-bound values so they follow the property.
    JSON constantValues = it.optional ("constantshadervalues", JSON::object ());
    if (!constantValues.is_object ()) {
	constantValues = JSON::object ();
    }
    if (const auto userValues = it.optional ("usershadervalues"); userValues.has_value () && userValues->is_object ()) {
	for (const auto& [property, constant] : userValues->items ()) {
	    if (!constant.is_string () || !project.properties.contains (property)) {
		continue;
	    }
	    const std::string name = constant.get<std::string> ();
	    // the value is only a placeholder of the right kind: the property's value replaces it
	    JSON bound = { { "user", property },
			   { "value", constantValues.contains (name) ? constantValues[name] : JSON (0) } };
	    if (bound["value"].is_object ()) {
		continue; // already bound to something
	    }
	    constantValues[name] = bound;
	}
    }
    const std::optional<JSON> constants = constantValues.empty () ? std::nullopt : std::optional<JSON> (constantValues);

    auto result = std::make_unique<MaterialPass> (MaterialPass {
	// TODO: REMOVE THIS UGLY STD::STRING CREATION
	.blending = parseBlendMode (it.optional ("blending", std::string ("normal"))),
	// a state the material does not name is left to the scene: on in 3D scenes, off in 2D ones
	.cullmode = it.contains ("cullmode") ? parseCullMode (it.optional ("cullmode", std::string ("nocull")))
					     : CullingMode_Unknown,
	.depthtest = it.contains ("depthtest")
	    ? parseDepthtestMode (it.optional ("depthtest", std::string ("disabled")))
	    : DepthtestMode_Unknown,
	.depthwrite = it.contains ("depthwrite")
	    ? parseDepthwriteMode (it.optional ("depthwrite", std::string ("disabled")))
	    : DepthwriteMode_Unknown,
	.shader = it.require<std::string> ("shader", "Material pass must have a shader"),
	.textures = textures.has_value () ? TextureParser::parseTextureMap (*textures) : TextureMap {},
	.usertextures = usertextures.has_value () ? TextureParser::parseTextureMap (*usertextures) : TextureMap {},
	.userTextureKeepAspect
	= usertextures.has_value () ? TextureParser::parseKeepAspect (*usertextures) : std::set<int> {},
	.combos = combos.has_value () ? parseCombos (*combos) : ComboMap {},
	.constants = constants.has_value () ? ShaderConstantParser::parse (*constants, project) : ShaderConstantMap {},
    });

    const std::string alphaWriting = it.optional ("alphawriting", std::string ("default"));
    result->alphaWriting = alphaWriting == "enabled" ? AlphaWritingMode_Enabled
	: alphaWriting == "disabled"                 ? AlphaWritingMode_Disabled
						     : AlphaWritingMode_Default;

    // option names are upper case whatever the file says, and two blend modes switch on an
    // option of their own
    ComboMap upper;
    for (const auto& [name, value] : result->combos) {
	std::string key = name;
	std::ranges::transform (key, key.begin (), [] (const unsigned char c) { return std::toupper (c); });
	upper.insert_or_assign (key, value);
    }
    result->combos = std::move (upper);
    if (result->blending == BlendingMode_Additive) {
	result->combos.emplace ("ADDITIVE", 1);
    } else if (result->blending == BlendingMode_AlphaToCoverage) {
	result->combos.emplace ("ALPHATOCOVERAGE", 1);
    }

    return result;
}

std::map<std::string, int> MaterialParser::parseCombos (const JSON& it) {
    std::map<std::string, int> result = {};

    if (!it.is_object ()) {
	return result;
    }

    for (const auto& cur : it.items ()) {
	result.emplace (cur.key (), cur.value ());
    }

    return result;
}

BlendingMode MaterialParser::parseBlendMode (const std::string& mode) {
    if (mode == "normal") {
	return BlendingMode_Normal;
    }

    if (mode == "additive") {
	return BlendingMode_Additive;
    }

    if (mode == "translucent") {
	return BlendingMode_Translucent;
    }

    if (mode == "alphatocoverage") {
	return BlendingMode_AlphaToCoverage;
    }

    // an unknown name is the first of the list, as on Windows
    return BlendingMode_Normal;
}

CullingMode MaterialParser::parseCullMode (const std::string& mode) {
    if (mode == "nocull") {
	return CullingMode_Disable;
    }

    if (mode == "normal") {
	return CullingMode_Normal;
    }

    // an unknown name takes the first of Wallpaper Engine's list, as it does
    sLog.error ("Unknown culling mode: ", mode, " defaulting to normal");
    return CullingMode_Normal;
}

DepthtestMode MaterialParser::parseDepthtestMode (const std::string& mode) {
    if (mode == "disabled") {
	return DepthtestMode_Disabled;
    }

    if (mode == "enabled") {
	return DepthtestMode_Enabled;
    }

    sLog.error ("Unknown depthtest mode: ", mode, " defaulting to enabled");
    return DepthtestMode_Enabled;
}

DepthwriteMode MaterialParser::parseDepthwriteMode (const std::string& mode) {
    if (mode == "disabled") {
	return DepthwriteMode_Disabled;
    }

    if (mode == "enabled") {
	return DepthwriteMode_Enabled;
    }

    sLog.error ("Unknown depthwrite mode: ", mode, " defaulting to enabled");
    return DepthwriteMode_Enabled;
}
