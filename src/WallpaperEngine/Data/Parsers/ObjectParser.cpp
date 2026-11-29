#include "ObjectParser.h"
#include "EffectParser.h"
#include "MaterialParser.h"
#include "ModelParser.h"

#include "ShaderConstantParser.h"
#include "TextureParser.h"
#include "UserSettingParser.h"
#include "WallpaperEngine/Data/Builders/ColorBuilder.h"
#include "WallpaperEngine/Data/Model/Object.h"
#include "WallpaperEngine/Data/Model/Project.h"
#include "WallpaperEngine/Logging/Log.h"

#include <glm/gtc/constants.hpp>
#include <optional>

#include "DynamicValueParser.h"
#include "WallpaperEngine/Data/Utils/LenientJson.h"
#include <sstream>

using namespace WallpaperEngine::Data::Parsers;
using namespace WallpaperEngine::Data::Model;

namespace {
/**
 * A shape layer as Wallpaper Engine builds one: an effect-only layer. It draws only its last effect, with
 * DIRECTDRAW forced on in every pass (the effect paints into the frame without reading the layer
 * underneath). Nothing when it has no effect with a file.
 */
std::optional<WallpaperEngine::Data::JSON::JSON> shapeAsEffectLayer (const WallpaperEngine::Data::JSON::JSON& it) {
    const auto effects = it.find ("effects");
    if (effects == it.end () || !effects->is_array ()) {
	return std::nullopt;
    }
    std::optional<WallpaperEngine::Data::JSON::JSON> last;
    for (const auto& effect : *effects) {
	if (effect.is_object () && effect.contains ("file") && effect["file"].is_string ()) {
	    last = effect;
	}
    }
    if (!last.has_value ()) {
	return std::nullopt;
    }
    auto& effect = *last;
    if (!effect.contains ("passes") || !effect["passes"].is_array () || effect["passes"].empty ()) {
	effect["passes"] = WallpaperEngine::Data::JSON::JSON::array ({ WallpaperEngine::Data::JSON::JSON::object () });
    }
    for (auto& pass : effect["passes"]) {
	if (!pass.is_object ()) {
	    pass = WallpaperEngine::Data::JSON::JSON::object ();
	}
	if (!pass.contains ("combos") || !pass["combos"].is_object ()) {
	    pass["combos"] = WallpaperEngine::Data::JSON::JSON::object ();
	}
	pass["combos"]["DIRECTDRAW"] = 1;
    }
    WallpaperEngine::Data::JSON::JSON layer = it;
    layer.erase ("shape");
    layer["effects"] = WallpaperEngine::Data::JSON::JSON::array ({ effect });
    return layer;
}
} // namespace

std::vector<CameraLayerPath> ObjectParser::parseCameraLayerPaths (const JSON& it, const Project& project) {
    std::vector<CameraLayerPath> out;
    const auto file = it.optional<std::string> ("path", "");
    if (file.empty () || project.assetLocator == nullptr) {
	return out;
    }
    JSON root;
    try {
	// read leniently, as Wallpaper Engine does for these files (comments and trailing commas)
	root = JSON::parse (Utils::lenientJson (project.assetLocator->readString (file)));
    } catch (const std::exception& e) {
	sLog.error ("Cannot read camera path ", file, ": ", e.what ());
	return out;
    }
    const auto paths = root.find ("paths");
    if (paths == root.end () || !paths->is_array ()) {
	return out;
    }
    for (const auto& entry : *paths) {
	const auto options = entry.find ("options");
	if (!entry.is_object () || options == entry.end () || !options->is_object ()) {
	    continue;
	}
	if ((entry.contains ("enabled") && entry["enabled"].is_boolean () && !entry["enabled"].get<bool> ())
	    || (entry.contains ("disabled") && entry["disabled"].is_boolean () && entry["disabled"].get<bool> ())) {
	    continue;
	}
	const auto track = [&entry, &options] (const char* key) -> std::shared_ptr<KeyframeAnimation> {
	    const auto value = entry.find (key);
	    if (value == entry.end ()) {
		return nullptr;
	    }
	    JSON animation = value->is_array () ? JSON { { "c0", *value } } : *value;
	    if (!animation.is_object ()) {
		return nullptr;
	    }
	    animation["options"] = *options;
	    auto parsed = DynamicValueParser::parseAnimation (animation, JSON ("0 0 0"));
	    return parsed != nullptr && !parsed->channels.empty () ? parsed : nullptr;
	};
	CameraLayerPath path { .eye = track ("eye"),
			       .center = track ("center"),
			       .up = track ("up"),
			       .zoom = track ("zoom"),
			       .fov = track ("fov") };
	if (path.timing () != nullptr) {
	    out.push_back (std::move (path));
	}
    }
    return out;
}

ObjectData ObjectParser::parseBaseData (const JSON& it, const Project& project) {
    // Layers written by hand (and the shipped GIF template) can lack an id or a name, and some
    // particle layers have a number for a name. Missing ids get unique negative ones.
    static int generatedId = -1000;
    const auto idIt = it.find ("id");
    const auto nameIt = it.find ("name");
    std::string name;
    if (nameIt != it.end ()) {
	name = nameIt->is_string () ? nameIt->get<std::string> () : nameIt->is_null () ? "" : nameIt->dump ();
    }

    ObjectData basedata {
	.id = idIt != it.end () && idIt->is_number () ? idIt->get<int> () : generatedId--,
	.name = std::move (name),
	.dependencies = parseDependencies (it),
	.parent = it.optional<int> ("parent"),
	.origin = it.user ("origin", project.properties, glm::vec3 (0.0f)),
	.groupScale = it.user ("scale", project.properties, glm::vec3 (1.0f)),
	.groupAngles = it.user ("angles", project.properties, glm::vec3 (0.0f)),
	.groupVisible = it.user ("visible", project.properties, true),
    };
    basedata.sortOrder = it.optional ("sortorder", 0);
    // on unless the scene says otherwise: the shipped scenes with cursor scripts never write it
    basedata.solid = it.optional ("solid", true);
    basedata.disablePropagation = it.optional ("disablepropagation", false);
    basedata.reflected = it.optional ("reflected", true);
    basedata.castShadow = it.optional ("castshadow", false);
    basedata.ledSource = it.optional ("ledsource", false);
    basedata.instanced = it.optional ("instanced", false);
    basedata.lockTransforms = it.optional ("locktransforms", false);
    basedata.source = std::make_shared<const std::string> (it.dump ());

    return basedata;
}

ObjectUniquePtr ObjectParser::parse (const JSON& it, const Project& project) {
    // What a layer is depends on which of these keys it has and on the key's JSON type; the
    // editor writes every key and sets the unused ones to null. First match wins, in this order.
    const auto has = [&it] (const char* key) {
	const auto found = it.find (key);
	return found != it.end () && !found->is_null ();
    };
    const auto isString = [&it] (const char* key) {
	const auto found = it.find (key);
	return found != it.end () && found->is_string ();
    };
    const auto particleIt = it.find ("particle");
    // Only an inline definition or a file path is a particle system; other objects (text
    // objects, for example) can carry a placeholder like "particle": "None".
    const bool hasParticle = particleIt != it.end ()
	&& (particleIt->is_object ()
	    || (particleIt->is_string () && !particleIt->get<std::string> ().empty ()
		&& particleIt->get<std::string> () != "None"));

    ObjectData basedata = parseBaseData (it, project);

    if (has ("model")) {
	basedata.placeholderKind = "model";
	if (isString ("model")) {
	    if (auto model = parseModelLayer (it, project, basedata); model != nullptr) {
		return model;
	    }
	}
    } else if (hasParticle) {
	return parseParticle (it, project, std::move (basedata));
    } else if (isString ("image")) {
	return parseImage (it, project, std::move (basedata), it["image"]);
    } else if (isString ("sprite")) {
	basedata.placeholderKind = "sprite";
	try {
	    SpriteLayerData sprite { .material = MaterialParser::load (project, it["sprite"].get<std::string> ()) };
	    if (!sprite.material->passes.empty ()) {
		return std::make_unique<SpriteLayer> (std::move (basedata), std::move (sprite));
	    }
	} catch (const std::exception& error) {
	    sLog.error ("Cannot read the sprite of layer ", basedata.id, ": ", error.what ());
	}
    } else if (has ("text")) {
	return parseText (it, project, std::move (basedata));
    } else if (isString ("light")) {
	basedata.placeholderKind = "light";
	return std::make_unique<Light> (
	    std::move (basedata),
	    LightData {
		.kind = it["light"].get<std::string> (),
		.color = it.user ("color", project.properties, glm::vec3 (0.0f)),
		.intensity = it.user ("intensity", project.properties, 0.0f),
		.radius = it.user ("radius", project.properties, 1.0f),
		.exponent = it.user ("exponent", project.properties, 2.0f),
		.innerCone = it.user ("innercone", project.properties, 20.0f),
		.outerCone = it.user ("outercone", project.properties, 30.0f),
		.controlPoint = it.user ("controlpoint", project.properties, glm::vec3 (2.0f, 0.0f, 0.0f)),
		.useCookie = it.optional ("usecookie", false),
		.cookie = it.optional ("cookie", std::string ("cookie/flashlight1")),
		.castVolumetrics = it.optional ("castvolumetrics", false),
		.density = it.user ("density", project.properties, 2.0f),
		.volumetricsExponent = it.user ("volumetricsexponent", project.properties, 1.0f),
		.cascadeDistance = { it.optional ("cascadedistance0", 3.0f), it.optional ("cascadedistance1", 10.0f),
				     it.optional ("cascadedistance2", 100.0f) },
		.lightSourceSize = it.optional ("lightsourcesize", 0.0f),
	    }
	);
    } else if (has ("sound")) {
	// one file name or a list of them
	if (it["sound"].is_array () || it["sound"].is_string ()) {
	    return parseSound (it, project, std::move (basedata));
	}
    } else if (isString ("camera")) {
	basedata.placeholderKind = "camera";
	return std::make_unique<CameraLayer> (
	    std::move (basedata),
	    CameraLayerData {
		.fov = it.user ("fov", project.properties, 50.0f),
		.zoom = it.user ("zoom", project.properties, 1.0f),
		.queueMode = it.optional ("queuemode", std::string ("random")),
		.paths = parseCameraLayerPaths (it, project),
	    }
	);
    } else if (isString ("shape")) {
	// A shape ("quad"; no other kind has been seen) is an effect-only layer: its last effect paints
	// straight into the frame (DIRECTDRAW, forced on as Wallpaper Engine does), inside a quad as tall
	// as the scene, under the layer's transform. A solid layer carries it; DIRECTDRAW ignores what
	// it shows.
	if (auto quad = shapeAsEffectLayer (it)) {
	    if (!quad->contains ("size")) {
		// Shapes carry no size: Wallpaper Engine makes them a square as tall as the scene's
		// projection, then applies "scale". Automatic and perspective scenes have no height
		// here yet, so they keep a 512 square (inferred).
		const int side = shapeSide (project.sceneHeight);
		(*quad)["size"] = std::to_string (side) + " " + std::to_string (side);
	    }
	    (*quad)["color"] = "0 0 0";
	    return parseImage (*quad, project, std::move (basedata), "models/util/solidlayer.json");
	}
	// without an effect a shape draws nothing; it still places its children
	basedata.placeholderKind = "shape";
    }

    // everything else is a group: a node that only positions (and hides) its children
    if (!basedata.placeholderKind.empty ()) {
	sLog.out (
	    "Layer ", basedata.id, " (", basedata.name, ") is a ", basedata.placeholderKind,
	    " layer that is not drawn; it still places its children"
	);
    }
    return std::make_unique<Object> (std::move (basedata));
}

ObjectUniquePtr ObjectParser::parseModelLayer (const JSON& it, const Project& project, ObjectData& base) {
    ModelLayerData data { .filename = it["model"].get<std::string> (), .skin = it.optional ("skin", 0) };
    data.perspective = it.optional ("perspective", false);
    // models cast shadows unless the scene says otherwise
    base.castShadow = it.optional ("castshadow", true);
    data.rootMotion = it.optional ("rootmotion", true);

    if (const auto built = project.scriptModels.find (data.filename); built != project.scriptModels.end ()) {
	// made by a script of the scene
	data.mesh = built->second;
    } else {
	try {
	    const auto stream = project.assetLocator->read (data.filename);
	    const std::vector<uint8_t> bytes { std::istreambuf_iterator<char> (*stream),
					       std::istreambuf_iterator<char> () };
	    data.mesh = MdlParser::parse (bytes);
	} catch (const std::exception& error) {
	    sLog.error ("Cannot read the model ", data.filename, " of layer ", base.id, ": ", error.what ());
	    return nullptr;
	}
    }
    if (data.mesh.meshes.empty ()) {
	sLog.error ("The model ", data.filename, " of layer ", base.id, " has no meshes that can be drawn");
	return nullptr;
    }
    if (const auto layers = it.optional ("animationlayers"); layers.has_value ()) {
	data.animationLayers = parseAnimationLayers (*layers, project);
    }

    loadModelMaterials (project, data);

    return std::make_unique<ModelLayer> (std::move (base), std::move (data));
}

void ObjectParser::loadModelMaterials (const Project& project, ModelLayerData& data) {
    data.materials.clear ();
    for (const auto& mesh : data.mesh.meshes) {
	MaterialUniquePtr material;
	if (!mesh.materials.empty ()) {
	    // a skin the model does not have is its first one
	    const size_t skin = data.skin >= 0 && static_cast<size_t> (data.skin) < mesh.materials.size ()
		? static_cast<size_t> (data.skin)
		: 0;
	    try {
		material = MaterialParser::load (project, mesh.materials[skin]);
	    } catch (const std::exception& error) {
		sLog.error (
		    "Cannot read the material ", mesh.materials[skin], " of ", data.filename, ": ", error.what ()
		);
	    }
	}
	data.materials.push_back (std::move (material));
    }
}

std::vector<int> ObjectParser::parseDependencies (const JSON& it) {
    const auto dependenciesIt = it.find ("dependencies");

    if (dependenciesIt == it.end () || !dependenciesIt->is_array ()) {
	return {};
    }

    std::vector<int> result = {};

    for (const auto& cur : *dependenciesIt) {
	// plain ids, or objects such as {"id": 12, "index": 0, "type": "collisionmodel"}
	if (cur.is_number ()) {
	    result.push_back (cur.get<int> ());
	} else if (cur.is_object () && cur.contains ("id") && cur["id"].is_number ()) {
	    result.push_back (cur["id"].get<int> ());
	}
    }

    return result;
}

SoundUniquePtr ObjectParser::parseSound (const JSON& it, const Project& project, ObjectData base) {
    const auto soundIt = it.require ("sound", "Object must have a sound");
    std::vector<std::string> sounds = {};

    if (soundIt.is_string ()) {
	sounds.push_back (soundIt.get<std::string> ());
    } else {
	for (const auto& cur : soundIt) {
	    if (cur.is_string ()) {
		sounds.push_back (cur);
	    }
	}
    }

    return std::make_unique<Sound> (
	std::move (base),
	SoundData {
	    .playbackmode = it.optional<std::string> ("playbackmode"),
	    .sounds = sounds,
	    .startSilent = it.optional ("startsilent", false),
	    .volume = it.user ("volume", project.properties, 1.0f),
	    // seconds of silence between sounds in random mode
	    .minTime = it.optional ("mintime", 1.0f),
	    .maxTime = it.optional ("maxtime", 5.0f),
	}
    );
}

TextUniquePtr ObjectParser::parseText (const JSON& it, const Project& project, ObjectData base) {
    auto text = std::make_unique<Text> (
	std::move (base),
	TextData {
	    .text = it.user ("text", project.properties),
	    .font = it.optional ("font", std::string ("systemfont_arial")),
	    .pointSize = it.user ("pointsize", project.properties, 32.0f),
	    .size = it.optional ("size", glm::vec2 (0.0f)),
	    .scale = it.user ("scale", project.properties, glm::vec3 (1.0f)),
	    .color = it.color ("color", project.properties, Builders::ColorBuilder::White),
	    .alpha = it.user ("alpha", project.properties, 1.0f),
	    .visible = it.user ("visible", project.properties, true),
	    .alignment = it.optional ("horizontalalign", it.optional ("alignment", std::string ("center"))),
	    .verticalalign = it.optional ("verticalalign", std::string ("center")),
	    .padding = it.optional ("padding", glm::vec2 (32.0f)),
	    .anchor = it.optional ("anchor", std::string ("none")),
	}
    );

    text->parallaxDepth = it.user ("parallaxDepth", project.properties, glm::vec2 (1.0f));
    text->angles = it.user ("angles", project.properties, glm::vec3 (0.0f));

    // A text layer's content is text even when it looks like a number: the generic value parser
    // turned Dino Run's score "00000" into the number 0, whose string form is empty, so the layer
    // was never drawn. Keep the literal string.
    if (const auto raw = it.find ("text"); raw != it.end ()) {
	const JSON& literal = raw->is_object () && raw->contains ("value") ? (*raw)["value"] : *raw;
	if (literal.is_string () && text->text->value->getType () != DynamicValue::UnderlyingType::String) {
	    text->text->value->update (literal.get<std::string> (), DynamicValue::UpdateSource::Initialization);
	}
    }

    // plain switches
    const auto flag = [&it] (const char* key) {
	const auto value = it.find (key);
	if (value == it.end ()) {
	    return false;
	}
	const JSON& plain = value->is_object () && value->contains ("value") ? (*value)["value"] : *value;
	return plain.is_boolean () ? plain.get<bool> () : (plain.is_number () && plain.get<double> () != 0.0);
    };
    text->spacing = it.optional ("spacing", glm::vec2 (0.0f));
    text->maxWidth = it.optional ("maxwidth", 500.0f);
    text->maxRows = it.optional ("maxrows", 1);
    text->limitWidth = flag ("limitwidth");
    text->limitRows = flag ("limitrows");
    text->limitUseEllipsis = flag ("limituseellipsis");
    text->blockAlign = flag ("blockalign");
    // styles, with the engine's defaults
    const auto& properties = project.properties;
    text->style.msdf = flag ("msdf");
    text->style.outline = it.user ("outline", properties, false);
    text->style.outlineThickness = it.user ("outlinethickness", properties, 4.0f);
    text->style.outlineColor = it.user ("outlinecolor", properties, glm::vec3 (0.0f));
    text->style.blur = it.user ("blur", properties, false);
    text->style.blurSize = it.user ("blursize", properties, 6.0f);
    text->style.dropShadow = it.user ("dropshadow", properties, false);
    text->style.shadowSize = it.user ("dropshadowsize", properties, 6.0f);
    text->style.shadowOpacity = it.user ("dropshadowopacity", properties, 1.0f);
    text->style.shadowColor = it.user ("dropshadowcolor", properties, glm::vec3 (0.0f));
    text->style.shadowOffset = it.user ("dropshadowoffset", properties, glm::vec2 (4.0f));
    text->style.background = it.user ("opaquebackground", properties, false);
    text->style.backgroundColor = it.user ("backgroundcolor", properties, glm::vec3 (0.0f));
    text->style.backgroundBrightness = it.user ("backgroundbrightness", properties, 1.0f);

    const auto effects = it.find ("effects");
    if (effects == it.end () || !effects->is_array () || effects->empty ()) {
	return text;
    }

    // Wallpaper Engine draws a text layer with effects into its own render target and runs the
    // effect chain on it (Research/NOTES.md, "Effect chain renderer" and "Perspective effect
    // shader"). Do the same with an image layer built from this object's JSON (same origin, scale,
    // angles, parent, visibility and effects) whose texture is the text's render target.
    const int padX = static_cast<int> (std::min (text->padding.x, 512.0f));
    const int padY = static_cast<int> (std::min (text->padding.y, 512.0f));
    glm::ivec2 size = glm::ivec2 (text->size);
    if (size.x <= 0 || size.y <= 0) {
	// no authored box: a generous single-line estimate from the point size (4 px per point)
	const float points = text->pointSize->value->getFloat ();
	size = glm::ivec2 (static_cast<int> (points * 4.0f * 12.0f), static_cast<int> (points * 4.0f * 1.6f));
    }
    size = glm::max (size + glm::ivec2 (2 * padX, 2 * padY), glm::ivec2 (4));
    text->targetSize = size;
    text->targetName = "_rt_textLayer_" + std::to_string (text->id);

    JSON layer = it;
    for (const char* key : { "text", "font", "pointsize", "padding", "color", "brightness", "anchor", "horizontalalign",
			     "verticalalign", "spacing" }) {
	layer.erase (key);
    }
    layer["size"] = std::to_string (size.x) + " " + std::to_string (size.y);
    // the text layer places the quad itself (see CText): the layout decides the pivot
    layer["alignment"] = "center";

    const JSON material = { { "passes",
			      JSON::array (
				  { { { "shader", "genericimage2" },
				      { "blending", "translucent" },
				      { "cullmode", "nocull" },
				      { "depthtest", "disabled" },
				      { "depthwrite", "disabled" },
				      { "textures", JSON::array ({ text->targetName }) } } }
			      ) } };
    auto model = std::make_unique<ModelStruct> (ModelStruct {
	.filename = "textlayer_" + std::to_string (text->id),
	.material
	= MaterialParser::parse (material, "materials/textlayer_" + std::to_string (text->id) + ".json", project),
	.solidlayer = false,
	.fullscreen = false,
	.passthrough = false,
	.autosize = false,
	.nopadding = false,
	.width = size.x,
	.height = size.y,
	.puppet = std::nullopt,
    });

    text->effectLayer = parseImage (layer, project, parseBaseData (layer, project), std::move (model));
    return text;
}

ImageUniquePtr
ObjectParser::parseImage (const JSON& it, const Project& project, ObjectData base, const std::string& image) {
    return parseImage (it, project, std::move (base), ModelParser::load (project, image));
}

ImageUniquePtr
ObjectParser::parseImage (const JSON& it, const Project& project, ObjectData base, ModelUniquePtr model) {
    const auto& properties = project.properties;
    const auto& effects = it.optional ("effects");
    const auto& animationLayers = it.optional ("animationlayers");

    auto result = std::make_unique<Image> (
	std::move (base),
	ImageData {
	    .scale = it.user ("scale", properties, glm::vec3 (1.0f)),
	    .angles = it.user ("angles", properties, glm::vec3 (0.0f)),
	    .visible = it.user ("visible", properties, true),
	    .alpha = it.user ("alpha", properties, 1.0f),
	    .color = it.color ("color", properties, Builders::ColorBuilder::White),
	    .alignment = it.optional ("horizontalalign", it.optional ("alignment", std::string ("center"))),
	    .size = it.user ("size", properties, glm::vec2 (0.0f))->value->getVec2 (),
	    .parallaxDepth = it.user ("parallaxDepth", properties, glm::vec2 (1.0f)),
	    .colorBlendMode = it.user ("colorBlendMode", properties, 0),
	    .brightness = it.user ("brightness", properties, 1.0f),
	    .model = std::move (model),
	    .effects = effects.has_value () ? parseEffects (*effects, project) : std::vector<ImageEffectUniquePtr> {},
	    .animationLayers = animationLayers.has_value () ? parseAnimationLayers (*animationLayers, project)
							    : std::vector<ImageAnimationLayerUniquePtr> {},
	}
    );

    // layer switches that may be a plain bool or a {user, value} object
    const auto flag = [&it] (const char* key) {
	const auto found = it.find (key);
	if (found == it.end ()) {
	    return false;
	}
	const auto& value = found->is_object () && found->contains ("value") ? (*found)["value"] : *found;
	return value.is_boolean () && value.get<bool> ();
    };
    result->noInterpolation = flag ("nointerpolation");
    result->clampUVs = flag ("clampuvs");
    result->perspective = flag ("perspective");
    result->copyBackground = flag ("copybackground");

    const auto instance = it.optional ("instance");

    if (instance.has_value () && instance->is_object () && !result->model->material->passes.empty ()) {
	auto& firstPass = **result->model->material->passes.begin ();
	const auto instanceTextures = instance->optional ("textures");

	if (instanceTextures.has_value ()) {
	    const auto parsed = TextureParser::parseTextureMap (*instanceTextures);
	    firstPass.textures.insert (parsed.begin (), parsed.end ());
	}

	const auto instanceUserTextures = instance->optional ("usertextures");

	if (instanceUserTextures.has_value ()) {
	    const auto parsed = TextureParser::parseTextureMap (*instanceUserTextures);
	    firstPass.usertextures.insert (parsed.begin (), parsed.end ());
	    const auto aspect = TextureParser::parseKeepAspect (*instanceUserTextures);
	    firstPass.userTextureKeepAspect.insert (aspect.begin (), aspect.end ());
	}
    }

    return result;
}

std::vector<ImageEffectUniquePtr> ObjectParser::parseEffects (const JSON& it, const Project& project) {
    if (!it.is_array ()) {
	return {};
    }

    std::vector<ImageEffectUniquePtr> result = {};

    for (const auto& cur : it) {
	result.push_back (parseEffect (cur, project));
    }

    return result;
}

ImageEffectUniquePtr ObjectParser::parseEffect (const JSON& it, const Project& project) {
    const auto& passsOverrides = it.optional ("passes");
    auto result = std::make_unique<ImageEffect> (ImageEffect {
	.id = it.optional<int> ("id", -1),
	.name = it.optional<std::string> ("name", "Effect without name"),
	.visible = it.user ("visible", project.properties, true),
	.passOverrides = passsOverrides.has_value () ? parseEffectPassOverrides (passsOverrides.value (), project)
						     : std::vector<ImageEffectPassOverrideUniquePtr> {},
	.effect = EffectParser::load (project, it.require ("file", "Image effect must have an effect")) });

    // Conditions in the effect are checked against the instance's own "combos". Scenes written
    // by the editor keep their options per pass, so those are taken as well (the instance's own
    // win).
    for (const auto& override : result->passOverrides) {
	result->combos.insert (override->combos.begin (), override->combos.end ());
    }
    if (const auto combos = it.optional ("combos"); combos.has_value ()) {
	for (const auto& [name, value] : parseComboMap (*combos)) {
	    result->combos.insert_or_assign (name, value);
	}
    }
    return result;
}

std::vector<ImageEffectPassOverrideUniquePtr>
ObjectParser::parseEffectPassOverrides (const JSON& it, const Project& project) {
    if (!it.is_array ()) {
	return {};
    }

    std::vector<ImageEffectPassOverrideUniquePtr> result = {};

    for (const auto& cur : it) {
	result.push_back (parseEffectPass (cur, project));
    }

    return result;
}

ImageEffectPassOverrideUniquePtr ObjectParser::parseEffectPass (const JSON& it, const Project& project) {
    const auto& combos = it.optional ("combos");
    const auto& textures = it.optional ("textures");
    const auto& constants = it.optional ("constantshadervalues");
    const auto& usertextures = it.optional ("usertextures");

    // TODO: PARSE CONSTANT SHADER VALUES AND FIND REFS?
    return std::make_unique<ImageEffectPassOverride> (ImageEffectPassOverride {
	.id = it.optional<int> ("id", -1),
	.combos = combos.has_value () ? parseComboMap (combos.value ()) : ComboMap {},
	.constants
	= constants.has_value () ? ShaderConstantParser::parse (constants.value (), project) : ShaderConstantMap {},
	.textures = textures.has_value () ? TextureParser::parseTextureMap (textures.value ()) : TextureMap {},
	.usertextures
	= usertextures.has_value () ? TextureParser::parseTextureMap (usertextures.value ()) : TextureMap {},
	.userTextureKeepAspect
	= usertextures.has_value () ? TextureParser::parseKeepAspect (usertextures.value ()) : std::set<int> {},
    });
}

ComboMap ObjectParser::parseComboMap (const JSON& it) {
    if (!it.is_object ()) {
	return {};
    }

    ComboMap result = {};

    for (const auto& cur : it.items ()) {
	result.emplace (cur.key (), cur.value ());
    }

    return result;
}

std::vector<ImageAnimationLayerUniquePtr> ObjectParser::parseAnimationLayers (const JSON& it, const Project& project) {
    if (!it.is_array ()) {
	return {};
    }

    std::vector<ImageAnimationLayerUniquePtr> result = {};

    for (const auto& cur : it.items ()) {
	result.push_back (parseAnimationLayer (cur.value (), project));
    }

    return result;
}

ImageAnimationLayerUniquePtr ObjectParser::parseAnimationLayer (const JSON& it, const Project& project) {
    const auto& properties = project.properties;

    return std::make_unique<ImageAnimationLayer> (ImageAnimationLayer {
	.id = it.require<int> ("id", "Animation layer must have an id"),
	.rate = it.user ("rate", properties, 1.0f),
	.visible = it.user ("visible", properties, false),
	.blend = it.user ("blend", properties, 1.0f),
	.animation = it.user ("animation", properties, 0),
	.additive = it.optional ("additive", false),
	.name = it.optional ("name", std::string ()),
	.blendIn = it.optional ("blendin", false),
	.blendOut = it.optional ("blendout", false),
	.blendTime = it.optional ("blendtime", 0.5f),
    });
}

ParticleUniquePtr ObjectParser::parseParticle (const JSON& it, const Project& project, ObjectData base) {
    try {
	const auto& properties = project.properties;
	const auto particleIt = it.find ("particle");

	if (particleIt == it.end ()) {
	    sLog.error ("Particle object must have a particle definition");
	    return std::make_unique<Particle> (
		std::move (base),
		ParticleData {
		    .scale = it.user ("scale", properties, glm::vec3 (1.0f)),
		    .angles = it.user ("angles", properties, glm::vec3 (0.0f)),
		    .visible = it.user ("visible", properties, true),
		    .parallaxDepth = it.user ("parallaxDepth", properties, glm::vec2 (1.0f)),
		    .particleFile = "",
		    .animationMode = "sequence",
		    .sequenceMultiplier = 1.0f,
		    .maxCount = 100,
		    .startTime = 0,
		    .flags = 0,
		    .material = nullptr,
		    .emitters = {},
		    .initializers = {},
		    .operators = {},
		    .renderers = {},
		    .controlPoints = {},
		    .children = {},
		    .instanceOverride = {
		        .enabled = Builders::UserSettingBuilder::fromValue(false),
			.alpha = Builders::UserSettingBuilder::fromValue(1.0f),
			.size = Builders::UserSettingBuilder::fromValue(1.0f),
			.lifetime = Builders::UserSettingBuilder::fromValue(1.0f),
			.rate = Builders::UserSettingBuilder::fromValue(1.0f),
			.speed = Builders::UserSettingBuilder::fromValue(1.0f),
			.count = Builders::UserSettingBuilder::fromValue(1.0f),
			.color = Builders::UserSettingBuilder::fromValue(1.0f),
			.colorn = Builders::UserSettingBuilder::fromValue(1.0f),
		    },
		}
	    );
	}

	std::string particleFile;
	if (particleIt->is_string ()) {
	    particleFile = particleIt->get<std::string> ();
	}

	// Load particle definition from file if it's a string reference
	JSON particleJson = JSON::object ();
	if (!particleFile.empty ()) {
	    try {
		particleJson
		    = WallpaperEngine::Data::JSON::JSON::parse (project.assetLocator->readString (particleFile));
	    } catch (std::runtime_error& e) {
		sLog.error ("Cannot load particle file: ", particleFile, " - ", e.what ());
	    }
	} else if (particleIt->is_object ()) {
	    particleJson = *particleIt;
	}

	// Parse emitters (note: field is named "emitter" not "emitters")
	std::vector<ParticleEmitter> emitters;
	const auto emittersIt = particleJson.find ("emitter");
	if (emittersIt != particleJson.end () && emittersIt->is_array ()) {
	    for (const auto& emitter : *emittersIt) {
		emitters.push_back (parseParticleEmitter (emitter, project.pixelScale));
	    }
	}

	// Parse initializers (note: field is named "initializer" not "initializers")
	std::vector<ParticleInitializerUniquePtr> initializers;
	const auto initializersIt = particleJson.find ("initializer");
	if (initializersIt != particleJson.end () && initializersIt->is_array ()) {
	    for (const auto& initializer : *initializersIt) {
		auto init = parseParticleInitializer (initializer, project.properties, project.pixelScale);
		if (!init && initializer.is_object () && initializer.contains ("name")) {
		    // read by the simulation straight from its keys
		    init = std::make_unique<GenericParticleInitializer> ();
		}
		if (init) {
		    init->source = nlohmann::json::parse (initializer.dump ());
		    initializers.push_back (std::move (init));
		}
	    }
	}

	// Parse operators (note: field is named "operator" not "operators")
	std::vector<ParticleOperatorUniquePtr> operators;
	const auto operatorsIt = particleJson.find ("operator");
	if (operatorsIt != particleJson.end () && operatorsIt->is_array ()) {
	    for (const auto& op : *operatorsIt) {
		auto oper = parseParticleOperator (op, project.properties, project.pixelScale);
		if (!oper && op.is_object () && op.contains ("name")) {
		    oper = std::make_unique<GenericParticleOperator> ();
		}
		if (oper) {
		    oper->source = nlohmann::json::parse (op.dump ());
		    operators.push_back (std::move (oper));
		}
	    }
	}

	// Parse renderers (note: field is named "renderer" not "renderers")
	std::vector<ParticleRenderer> renderers;
	const auto renderersIt = particleJson.find ("renderer");
	if (renderersIt != particleJson.end () && renderersIt->is_array ()) {
	    for (const auto& renderer : *renderersIt) {
		renderers.push_back (parseParticleRenderer (renderer));
	    }
	}

	// Add default sprite renderer if none specified
	if (renderers.empty ()) {
	    renderers.push_back (
		ParticleRenderer {
		    .name = "sprite",
		    .length = 0.05f,
		    .maxLength = 10.0f,
		    .minLength = 0.0f,
		    .subdivision = 1.0f,
		    .segments = 4.0f,
		    .uvScale = 1.0f,
		    .uvScrolling = false,
		    .uvSmoothing = true,
		    .fadeAlpha = false,
		    .fadeSize = false,
		}
	    );
	}

	// Parse control points (note: field is named "controlpoint" not "controlpoints")
	std::vector<ParticleControlPoint> controlPoints;
	const auto controlPointsIt = particleJson.find ("controlpoint");
	if (controlPointsIt != particleJson.end () && controlPointsIt->is_array ()) {
	    for (const auto& cp : *controlPointsIt) {
		controlPoints.push_back (parseParticleControlPoint (cp));
	    }
	}

	// Parse children
	std::vector<ParticleChild> children;
	const auto childrenIt = particleJson.optional ("children");
	if (childrenIt.has_value () && childrenIt->is_array ()) {
	    for (const auto& child : *childrenIt) {
		children.push_back (parseParticleChild (child, project, base.id));
	    }
	}

	// Parse instance override
	ParticleInstanceOverride instanceOverride = {
	    .enabled = Builders::UserSettingBuilder::fromValue (false),
	    .alpha = Builders::UserSettingBuilder::fromValue (1.0f),
	    .size = Builders::UserSettingBuilder::fromValue (1.0f),
	    .lifetime = Builders::UserSettingBuilder::fromValue (1.0f),
	    .rate = Builders::UserSettingBuilder::fromValue (1.0f),
	    .speed = Builders::UserSettingBuilder::fromValue (1.0f),
	    .count = Builders::UserSettingBuilder::fromValue (1.0f),
	    .color = Builders::UserSettingBuilder::fromValue (1.0f),
	    .colorn = Builders::UserSettingBuilder::fromValue (1.0f),
	};
	const auto instanceOverrideIt = it.optional ("instanceoverride");
	if (instanceOverrideIt.has_value ()) {
	    instanceOverride = parseParticleInstanceOverride (*instanceOverrideIt, project.properties);
	}

	// Parse material - particles reference materials directly, not models
	ModelUniquePtr material = nullptr;
	const auto materialIt = particleJson.find ("material");
	if (materialIt != particleJson.end () && materialIt->is_string ()) {
	    try {
		std::string materialPath = materialIt->get<std::string> ();

		// Particle materials are stored as just material definitions, not model files
		// So we need to wrap them in a model structure
		auto mat = MaterialParser::load (project, materialPath);

		material = std::make_unique<ModelStruct> (ModelStruct {
		    .filename = materialPath,
		    .material = std::move (mat),
		    .solidlayer = false,
		    .fullscreen = false,
		    .passthrough = false,
		    .autosize = false,
		    .nopadding = false,
		    .width = std::nullopt,
		    .height = std::nullopt,
		    .puppet = std::nullopt,
		});
	    } catch (std::runtime_error& e) {
		sLog.error ("Cannot load particle material: ", materialIt->get<std::string> (), " - ", e.what ());
	    }
	}

	// Parse string fields safely
	std::string animationMode = "sequence";
	const auto animModeIt = particleJson.find ("animationmode");
	if (animModeIt != particleJson.end () && animModeIt->is_string ()) {
	    animationMode = animModeIt->get<std::string> ();
	}

	// Parse numeric fields safely
	float sequenceMultiplier = 1.0f;
	uint32_t maxCount = 100;
	float startTime = 0.0f;
	uint32_t flags = 0;

	const auto seqMultIt = particleJson.find ("sequencemultiplier");
	if (seqMultIt != particleJson.end () && seqMultIt->is_number ()) {
	    sequenceMultiplier = seqMultIt->get<float> ();
	}

	const auto maxCountIt = particleJson.find ("maxcount");
	if (maxCountIt != particleJson.end () && maxCountIt->is_number ()) {
	    maxCount = maxCountIt->get<uint32_t> ();
	}

	const auto startTimeIt = particleJson.find ("starttime");
	if (startTimeIt != particleJson.end () && startTimeIt->is_number ()) {
	    startTime = startTimeIt->get<float> ();
	}

	const auto flagsIt = particleJson.find ("flags");
	if (flagsIt != particleJson.end () && flagsIt->is_number ()) {
	    flags = flagsIt->get<uint32_t> ();
	}

	return std::make_unique<Particle> (
	    std::move (base),
	    ParticleData {
		.scale = it.user ("scale", properties, glm::vec3 (1.0f)),
		.angles = it.user ("angles", properties, glm::vec3 (0.0f)),
		.visible = it.user ("visible", properties, true),
		.parallaxDepth = it.user ("parallaxDepth", properties, glm::vec2 (1.0f)),
		.particleFile = particleFile,
		.animationMode = animationMode,
		.sequenceMultiplier = sequenceMultiplier,
		.maxCount = maxCount,
		.startTime = startTime,
		.flags = flags,
		.pixelScale = project.pixelScale,
		.material = std::move (material),
		.emitters = std::move (emitters),
		.initializers = std::move (initializers),
		.operators = std::move (operators),
		.renderers = std::move (renderers),
		.controlPoints = std::move (controlPoints),
		.children = std::move (children),
		.instanceOverride = std::move (instanceOverride),
	    }
	);
    } catch (nlohmann::json::exception& e) {
	sLog.error ("Error parsing particle '", base.name, "': ", e.what ());
	sLog.error ("Particle JSON: ", it.dump ());
	throw;
    }
}

ParticleEmitter ObjectParser::parseParticleEmitter (const JSON& it, const bool pixel) {
    // Parse string name safely
    std::string name;
    const auto nameIt = it.find ("name");
    if (nameIt != it.end () && nameIt->is_string ()) {
	name = nameIt->get<std::string> ();
    }

    // Helper lambda to parse vec3 fields that might be strings, arrays, single numbers, or missing
    auto parseVec3 = [&] (const char* fieldName, const glm::vec3& defaultValue) -> glm::vec3 {
	const auto fieldIt = it.find (fieldName);
	if (fieldIt == it.end ()) {
	    return defaultValue;
	}
	if (fieldIt->is_string ()) {
	    return it.optional (fieldName, defaultValue);
	}
	if (fieldIt->is_number ()) {
	    // Single number - use for all components (common for distancemax/distancemin)
	    float val = fieldIt->get<float> ();
	    return glm::vec3 (val, val, val);
	}
	if (fieldIt->is_array () && fieldIt->size () >= 3) {
	    return glm::vec3 ((*fieldIt)[0].get<float> (), (*fieldIt)[1].get<float> (), (*fieldIt)[2].get<float> ());
	}
	return defaultValue;
    };

    auto parseIVec3 = [&] (const char* fieldName, const glm::ivec3& defaultValue) -> glm::ivec3 {
	const auto fieldIt = it.find (fieldName);
	if (fieldIt == it.end ()) {
	    return defaultValue;
	}
	if (fieldIt->is_array () && fieldIt->size () >= 3) {
	    return glm::ivec3 ((*fieldIt)[0].get<int> (), (*fieldIt)[1].get<int> (), (*fieldIt)[2].get<int> ());
	}
	if (fieldIt->is_string ()) {
	    // the usual form: "x y z"
	    return glm::ivec3 (glm::round (it.optional (fieldName, glm::vec3 (defaultValue))));
	}
	return defaultValue;
    };

    auto parseVec2 = [&] (const char* fieldName, const glm::vec2& defaultValue) -> glm::vec2 {
	const auto fieldIt = it.find (fieldName);
	if (fieldIt == it.end ()) {
	    return defaultValue;
	}
	if (fieldIt->is_string ()) {
	    return it.optional (fieldName, defaultValue);
	}
	if (fieldIt->is_array () && fieldIt->size () >= 2) {
	    return glm::vec2 ((*fieldIt)[0].get<float> (), (*fieldIt)[1].get<float> ());
	}
	return defaultValue;
    };

    // Wallpaper Engine's defaults: pixel-sized in orthographic scenes, unit-sized otherwise; a
    // sphere's distance is one number, a box's three
    const bool box = name == "boxrandom";
    const bool layerImage = name == "layerimage";
    const glm::vec3 directions = box && !pixel ? glm::vec3 (1.0f) : glm::vec3 (1.0f, 1.0f, 0.0f);
    const glm::vec3 distanceMax
	= box ? (pixel ? glm::vec3 (256.0f, 256.0f, 0.0f) : glm::vec3 (1.0f)) : glm::vec3 (pixel ? 256.0f : 1.0f);

    try {
	return ParticleEmitter {
	    .id = it.optional ("id", -1),
	    .name = name,
	    .directions = parseVec3 ("directions", directions),
	    .distanceMin = parseVec3 ("distancemin", glm::vec3 (0.0f, 0.0f, 0.0f)),
	    .distanceMax = parseVec3 ("distancemax", distanceMax),
	    .origin = parseVec3 ("origin", glm::vec3 (0.0f)),
	    .sign = parseIVec3 ("sign", glm::ivec3 (0)),
	    .instantaneous = it.optional ("instantaneous", 0u),
	    .speedMin = it.optional ("speedmin", layerImage ? 0.1f : 0.0f),
	    .speedMax = it.optional ("speedmax", layerImage ? 0.2f : 0.0f),
	    .rate = it.optional ("rate", 10.0f),
	    .controlPoint = it.optional ("controlpoint", 0),
	    .flags = it.optional ("flags", 0u),
	    .cone = it.optional ("cone", 0.0f),
	    .delay = it.optional ("delay", 0.0f),
	    .duration = it.optional ("duration", 0.0f),
	    .audioProcessingBounds = parseVec2 ("audioprocessingbounds", glm::vec2 (0.8f, 1.0f)),
	    .audioProcessingExponent = it.optional ("audioprocessingexponent", 2),
	    .audioProcessingFrequencyStart = it.optional ("audioprocessingfrequencystart", 0),
	    .audioProcessingFrequencyEnd = it.optional ("audioprocessingfrequencyend", 1),
	    .audioProcessingMode = it.optional ("audioprocessingmode", 0),
	    .minPeriodicDelay = it.optional ("minperiodicdelay", 1.0f),
	    .maxPeriodicDelay = it.optional ("maxperiodicdelay", 2.0f),
	    .minPeriodicDuration = it.optional ("minperiodicduration", 2.0f),
	    .maxPeriodicDuration = it.optional ("maxperiodicduration", 3.0f),
	    .maxToEmitPerPeriod = it.optional ("maxtoemitperperiod", 0u),
	};
    } catch (nlohmann::json::exception& e) {
	sLog.error ("Error parsing emitter: ", e.what ());
	sLog.error ("Emitter JSON: ", it.dump ());
	throw;
    }
}

ParticleInitializerUniquePtr
ObjectParser::parseParticleInitializer (const JSON& it, const Properties& properties, const bool pixel) {
    std::string name = it.optional<std::string> ("name", "");

    if (name == "colorrandom") {
	return std::make_unique<ColorRandomInitializer> (
	    it.color ("min", properties, Builders::ColorBuilder::Black),
	    it.color ("max", properties, Builders::ColorBuilder::White), it.user ("exponent", properties, 1.0f)
	);
    } else if (name == "sizerandom") {
	return std::make_unique<SizeRandomInitializer> (
	    it.user ("min", properties, pixel ? 5.0f : 0.001f), it.user ("max", properties, pixel ? 50.0f : 1.0f),
	    it.user ("exponent", properties, 1.0f)
	);
    } else if (name == "alpharandom") {
	return std::make_unique<AlphaRandomInitializer> (
	    it.user ("min", properties, 0.05f), it.user ("max", properties, 1.0f),
	    it.user ("exponent", properties, 1.0f)
	);
    } else if (name == "lifetimerandom") {
	return std::make_unique<LifetimeRandomInitializer> (
	    it.user ("min", properties, 0.0f), it.user ("max", properties, 1.0f), it.user ("exponent", properties, 1.0f)
	);
    } else if (name == "velocityrandom") {
	return std::make_unique<VelocityRandomInitializer> (
	    it.user ("min", properties, pixel ? glm::vec3 (-32.0f, -32.0f, 0.0f) : glm::vec3 (-1.0f)),
	    it.user ("max", properties, pixel ? glm::vec3 (32.0f, 32.0f, 0.0f) : glm::vec3 (1.0f)),
	    it.user ("exponent", properties, 1.0f)
	);
    } else if (name == "rotationrandom") {
	return std::make_unique<RotationRandomInitializer> (
	    it.user ("min", properties, glm::vec3 (0.0f)),
	    it.user ("max", properties, glm::vec3 (0.0f, 0.0f, glm::two_pi<float> ())),
	    it.user ("exponent", properties, 1.0f)
	);
    } else if (name == "angularvelocityrandom") {
	return std::make_unique<AngularVelocityRandomInitializer> (
	    it.user ("min", properties, glm::vec3 (0.0f, 0.0f, -5.0f)),
	    it.user ("max", properties, glm::vec3 (0.0f, 0.0f, 5.0f)), it.user ("exponent", properties, 1.0f)
	);
    } else if (name == "turbulentvelocityrandom") {
	return std::make_unique<TurbulentVelocityRandomInitializer> (
	    it.user ("speedmin", properties, pixel ? 100.0f : 0.5f),
	    it.user ("speedmax", properties, pixel ? 250.0f : 1.0f), it.user ("scale", properties, 1.0f),
	    it.user ("offset", properties, 0.0f), it.user ("forward", properties, glm::vec3 (0.0f, 1.0f, 0.0f)),
	    it.user ("timescale", properties, 1.0f), it.user ("phasemin", properties, 0.0f),
	    it.user ("phasemax", properties, 0.1f), it.user ("right", properties, glm::vec3 (0.0f, 0.0f, 1.0f))
	);
    } else if (name == "mapsequencearoundcontrolpoint") {
	return std::make_unique<MapSequenceAroundControlPointInitializer> (
	    it.user ("controlpoint", properties, 0), it.user ("count", properties, 32),
	    it.user ("speedmin", properties, glm::vec3 (0.0f)), it.user ("speedmax", properties, glm::vec3 (0.0f))
	);
    }

    return nullptr;
}

ParticleOperatorUniquePtr
ObjectParser::parseParticleOperator (const JSON& it, const Properties& properties, const bool pixel) {
    std::string name = it.optional<std::string> ("name", "");

    if (name == "movement") {
	return std::make_unique<MovementOperator> (
	    it.user ("drag", properties, 0.0f), it.user ("gravity", properties, glm::vec3 (0.0f))
	);
    } else if (name == "angularmovement") {
	return std::make_unique<AngularMovementOperator> (
	    it.user ("drag", properties, 0.0f), it.user ("force", properties, glm::vec3 (0.0f))
	);
    } else if (name == "alphafade") {
	return std::make_unique<AlphaFadeOperator> (
	    it.user ("fadeintime", properties, 0.5f), it.user ("fadeouttime", properties, 0.5f)
	);
    } else if (name == "sizechange") {
	return std::make_unique<SizeChangeOperator> (
	    it.user ("starttime", properties, 0.0f), it.user ("endtime", properties, 1.0f),
	    it.user ("startvalue", properties, 1.0f), it.user ("endvalue", properties, 0.0f)
	);
    } else if (name == "alphachange") {
	return std::make_unique<AlphaChangeOperator> (
	    it.user ("starttime", properties, 0.0f), it.user ("endtime", properties, 1.0f),
	    it.user ("startvalue", properties, 1.0f), it.user ("endvalue", properties, 0.0f)
	);
    } else if (name == "colorchange") {
	return std::make_unique<ColorChangeOperator> (
	    it.user ("starttime", properties, 0.0f), it.user ("endtime", properties, 1.0f),
	    it.user ("startvalue", properties, glm::vec3 (1.0f)), it.user ("endvalue", properties, glm::vec3 (0.0f))
	);
    } else if (name == "turbulence") {
	return std::make_unique<TurbulenceOperator> (
	    it.user ("scale", properties, pixel ? 0.01f : 0.5f),
	    it.user ("speedmin", properties, pixel ? 500.0f : 1.0f),
	    it.user ("speedmax", properties, pixel ? 1000.0f : 5.0f),
	    it.user ("timescale", properties, pixel ? 20.0f : 1.0f),
	    it.user ("mask", properties, pixel ? glm::vec3 (1.0f, 1.0f, 0.0f) : glm::vec3 (1.0f)),
	    it.user ("phasemin", properties, 0.0f), it.user ("phasemax", properties, 0.0f),
	    it.user ("audioprocessingmode", properties, 0),
	    it.user ("audioprocessingbounds", properties, glm::vec2 (0.8f, 1.0f)),
	    it.user ("audioprocessingexponent", properties, 2.0f),
	    it.user ("audioprocessingfrequencystart", properties, 0),
	    it.user ("audioprocessingfrequencyend", properties, 1)
	);
    } else if (name == "vortex" || name == "vortex_v2") {
	return std::make_unique<VortexOperator> (
	    it.optional ("controlpoint", 0),
	    it.optional ("flags", 0), // 1 = infinite axis, 2 = maintain distance, 4 = ring shape
	    it.user ("axis", properties, glm::vec3 (0.0f, 0.0f, 1.0f)),
	    it.user ("offset", properties, glm::vec3 (0.0f)),
	    it.user ("distanceinner", properties, pixel ? 500.0f : 1.0f),
	    it.user ("distanceouter", properties, pixel ? 650.0f : 2.0f),
	    it.user ("speedinner", properties, pixel ? 2500.0f : 1.0f), it.user ("speedouter", properties, 0.0f),
	    it.user ("centerforce", properties, 1.0f), it.user ("ringradius", properties, pixel ? 300.0f : 1.0f),
	    it.user ("ringwidth", properties, pixel ? 50.0f : 0.2f),
	    it.user ("ringpulldistance", properties, pixel ? 50.0f : 0.25f),
	    it.user ("ringpullforce", properties, pixel ? 10.0f : 0.05f),
	    it.user ("audioprocessingmode", properties, 0),
	    it.user ("audioprocessingbounds", properties, glm::vec2 (0.8f, 1.0f))
	);
    } else if (name == "controlpointattract") {
	return std::make_unique<ControlPointAttractOperator> (
	    it.optional ("controlpoint", 0), it.user ("origin", properties, glm::vec3 (0.0f)),
	    it.user ("scale", properties, pixel ? 512.0f : 20.0f),
	    it.user ("threshold", properties, pixel ? 512.0f : 5.0f)
	);
    } else if (name == "oscillatealpha") {
	return std::make_unique<OscillateAlphaOperator> (
	    it.user ("frequencymin", properties, 1.0f), it.user ("frequencymax", properties, 10.0f),
	    it.user ("scalemin", properties, 0.0f), it.user ("scalemax", properties, 1.0f),
	    it.user ("phasemin", properties, 0.0f), it.user ("phasemax", properties, glm::two_pi<float> ())
	);
    } else if (name == "oscillatesize") {
	return std::make_unique<OscillateSizeOperator> (
	    it.user ("frequencymin", properties, 1.0f), it.user ("frequencymax", properties, 10.0f),
	    it.user ("scalemin", properties, 0.8f), it.user ("scalemax", properties, 1.2f),
	    it.user ("phasemin", properties, 0.0f), it.user ("phasemax", properties, glm::two_pi<float> ())
	);
    } else if (name == "oscillateposition") {
	return std::make_unique<OscillatePositionOperator> (
	    it.user ("frequencymin", properties, 1.0f), it.user ("frequencymax", properties, 5.0f),
	    it.user ("scalemin", properties, 0.0f), it.user ("scalemax", properties, 10.0f),
	    it.user ("phasemin", properties, 0.0f), it.user ("phasemax", properties, glm::two_pi<float> ()),
	    it.user ("mask", properties, glm::vec3 (1.0f, 1.0f, 0.0f))
	);
    }

    return nullptr;
}

ParticleRenderer ObjectParser::parseParticleRenderer (const JSON& it) {
    std::string name = "sprite";
    const auto nameIt = it.find ("name");
    if (nameIt != it.end () && nameIt->is_string ()) {
	name = nameIt->get<std::string> ();
    }

    // Renderer-type-specific defaults
    float subdivisionDefault = (name == "rope") ? 4.0f : 1.0f;
    float lengthDefault = (name == "ropetrail") ? 1.0f : 0.05f;

    return ParticleRenderer {
	.name = name,
	.length = it.optional ("length", lengthDefault),
	.maxLength = it.optional ("maxlength", 10.0f),
	.minLength = it.optional ("minlength", 0.0f),
	.subdivision = it.optional ("subdivision", subdivisionDefault),
	.segments = it.optional ("segments", 4.0f),
	.uvScale = it.optional ("uvscale", 1.0f),
	.uvScrolling = it.optional ("uvscrolling", false),
	.uvSmoothing = it.optional ("uvsmoothing", true),
	.fadeAlpha = it.optional ("fadealpha", false),
	.fadeSize = it.optional ("fadesize", false),
    };
}

ParticleControlPoint ObjectParser::parseParticleControlPoint (const JSON& it) {
    // Parse offset - can be string "x y z" or array [x,y,z]
    glm::vec3 offset (0.0f);
    const auto offsetIt = it.find ("offset");
    if (offsetIt != it.end ()) {
	if (offsetIt->is_string ()) {
	    // Parse string format "x y z"
	    std::string offsetStr = offsetIt->get<std::string> ();
	    std::istringstream iss (offsetStr);
	    iss >> offset.x >> offset.y >> offset.z;
	} else {
	    // Try parsing as vec3 directly
	    try {
		offset = it.optional ("offset", glm::vec3 (0.0f));
	    } catch (...) {
		offset = glm::vec3 (0.0f);
	    }
	}
    }

    return ParticleControlPoint {
	.id = it.optional ("id", -1),
	.flags = it.optional ("flags", 0u),
	.offset = offset,
	.lockToPointer = it.optional ("locktopointer", false),
    };
}

ParticleChild ObjectParser::parseParticleChild (const JSON& it, const Project& project, const int parentId) {
    std::string particleFile = "";
    const auto particleIt = it.find ("particle");
    if (particleIt != it.end () && particleIt->is_string ()) {
	particleFile = particleIt->get<std::string> ();
    }

    std::string type = "static";
    const auto typeIt = it.find ("type");
    if (typeIt != it.end () && typeIt->is_string ()) {
	type = typeIt->get<std::string> ();
    }

    std::string name = "";
    const auto nameIt = it.find ("name");
    if (nameIt != it.end () && nameIt->is_string ()) {
	name = nameIt->get<std::string> ();
    }
    // the editor writes the child's particle file as its name
    if (particleFile.empty () && name.ends_with (".json")) {
	particleFile = name;
    }

    // Helper lambda to parse vec3 fields that might be strings, arrays, single numbers, or missing
    auto parseVec3 = [&] (const char* fieldName, const glm::vec3& defaultValue) -> glm::vec3 {
	const auto fieldIt = it.find (fieldName);
	if (fieldIt == it.end ()) {
	    return defaultValue;
	}
	if (fieldIt->is_string ()) {
	    return it.optional (fieldName, defaultValue);
	}
	if (fieldIt->is_number ()) {
	    // Single number - use for all components
	    float val = fieldIt->get<float> ();
	    return glm::vec3 (val, val, val);
	}
	if (fieldIt->is_array () && fieldIt->size () >= 3) {
	    return glm::vec3 ((*fieldIt)[0].get<float> (), (*fieldIt)[1].get<float> (), (*fieldIt)[2].get<float> ());
	}
	return defaultValue;
    };

    // The child is a particle layer of its own, placed relative to the parent's. Systems that
    // name each other in a circle stop at a fixed depth.
    std::shared_ptr<Particle> definition;
    static int depth = 0;
    if (!particleFile.empty () && depth < 4) {
	depth++;
	try {
	    const auto triple = [] (const glm::vec3& v) {
		return std::to_string (v.x) + " " + std::to_string (v.y) + " " + std::to_string (v.z);
	    };
	    JSON layer = JSON::object ();
	    layer["particle"] = particleFile;
	    layer["name"] = name;
	    layer["parent"] = parentId;
	    layer["origin"] = triple (parseVec3 ("origin", glm::vec3 (0.0f)));
	    layer["angles"] = triple (parseVec3 ("angles", glm::vec3 (0.0f)));
	    layer["scale"] = triple (parseVec3 ("scale", glm::vec3 (1.0f)));
	    definition = parseParticle (layer, project, parseBaseData (layer, project));
	} catch (const std::exception& e) {
	    sLog.error ("Cannot load child particle system '", particleFile, "': ", e.what ());
	}
	depth--;
    }

    return ParticleChild {
	.type = type,
	.name = name,
	.maxCount = it.optional ("maxcount", 10),
	.controlPointStartIndex = it.optional ("controlpointstartindex", 0),
	.probability = it.optional ("probability", 1.0f),
	.angles = parseVec3 ("angles", glm::vec3 (0.0f)),
	.origin = parseVec3 ("origin", glm::vec3 (0.0f)),
	.scale = parseVec3 ("scale", glm::vec3 (1.0f)),
	.particleFile = particleFile,
	.definition = std::move (definition),
    };
}

ParticleInstanceOverride ObjectParser::parseParticleInstanceOverride (const JSON& it, const Properties& properties) {
    ParticleInstanceOverride result {
	.enabled = it.user ("enabled", properties, true),
	.alpha = it.user ("alpha", properties, 1.0f),
	.size = it.user ("size", properties, 1.0f),
	.lifetime = it.user ("lifetime", properties, 1.0f),
	.rate = it.user ("rate", properties, 1.0f),
	.speed = it.user ("speed", properties, 1.0f),
	.count = it.user ("count", properties, 1.0f),
	.color = it.user ("color", properties, glm::vec3 (1.0f)),
	.colorn = it.user ("colorn", properties, glm::vec3 (1.0f)),
    };
    // where this layer puts the system's control points
    for (int point = 0; point < 8; point++) {
	const std::string key = "controlpoint" + std::to_string (point);
	if (const auto found = it.find (key); found != it.end () && found->is_string ()) {
	    result.controlPoints[point] = it.optional (key, glm::vec3 (0.0f));
	}
    }
    return result;
}
