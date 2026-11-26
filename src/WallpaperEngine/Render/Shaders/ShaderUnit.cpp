#include "ShaderUnit.h"

#include "WallpaperEngine/Render/LightBuffer.h"

#include "WallpaperEngine/Logging/Log.h"
#include <exception>
#include <mutex>
#include <unordered_map>
#include <regex>
#include <sstream>
#include <stack>
#include <string>
#include <utility>

#include "GLSLContext.h"
#include "ShaderPreprocessor.h"
#include "WallpaperEngine/Assets/AssetLoadException.h"
#include "WallpaperEngine/Render/Shaders/Variables/ShaderVariable.h"
#include "WallpaperEngine/Render/Shaders/Variables/ShaderVariableFloat.h"
#include "WallpaperEngine/Render/Shaders/Variables/ShaderVariableInteger.h"
#include "WallpaperEngine/Render/Shaders/Variables/ShaderVariableVector2.h"
#include "WallpaperEngine/Render/Shaders/Variables/ShaderVariableVector3.h"
#include "WallpaperEngine/Render/Shaders/Variables/ShaderVariableVector4.h"
#include <GL/glew.h>

#include "WallpaperEngine/Data/Builders/VectorBuilder.h"
#include "WallpaperEngine/FileSystem/Container.h"

#define SHADER_HEADER(filename)                                                                                        \
    "#version 330\n"                                                                                                   \
    "// ======================================================\n"                                                      \
    "// Processed shader "                                                                                             \
	+ filename                                                                                                     \
	+ "\n"                                                                                                         \
	  "// ======================================================\n"                                                \
	  "precision highp float;\n"                                                                                   \
	  "#define mul(x, y) ((y) * (x))\n"                                                                            \
	  "#define max(x, y) max (y, x)\n"                                                                             \
	  "#define lerp mix\n"                                                                                         \
	  "#define frac fract\n"                                                                                       \
	  "#define CASTI(x) (int(x))\n"                                                                                \
	  "#define CASTU(x) (uint(x))\n"                                                                               \
	  "#define CASTF(x) (float(x))\n"                                                                              \
	  "#define CAST4U(x) (uvec4(x))\n"                                                                             \
	  "#define CAST2(x) (vec2(x))\n"                                                                               \
	  "#define CAST3(x) (vec3(x))\n"                                                                               \
	  "#define CAST4(x) (vec4(x))\n"                                                                               \
	  "#define CAST3X3(x) (mat3(x))\n"                                                                             \
	  "#define float2 vec2\n"                                                                                      \
	  "#define float3 vec3\n"                                                                                      \
	  "#define float4 vec4\n"                                                                                      \
	  "#define int2 ivec2\n"                                                                                       \
	  "#define int3 ivec3\n"                                                                                       \
	  "#define int4 ivec4\n"                                                                                       \
	  "#define uint4 uvec4\n"                                                                                      \
	  "#define float2x2 mat2\n"                                                                                    \
	  "#define float3x3 mat3\n"                                                                                    \
	  "#define float4x4 mat4\n"                                                                                    \
	  "#define float4x3 mat4x3\n"                                                                                  \
	  "#define sampler2DComparison sampler2DShadow\n"                                                              \
	  "#define sampler2DBackBuffer sampler2D\n"                                                                    \
	  "#define DECLARE_SAMPLER2D_PARAMETER(t) sampler2D t\n"                                                       \
	  "#define MAKE_SAMPLER2D_ARGUMENT(t) t\n"                                                                     \
	  "#define DECLARE_SAMPLER2D_COMPARE_PARAMETER(t) sampler2DShadow t\n"                                         \
	  "#define MAKE_SAMPLER2D_COMPARE_ARGUMENT(t) t\n"                                                             \
	  "#define texSample2DCompare(s, u, d) vec4(texture(s, vec3(u, d)))\n"                                         \
	  "#define texLoad2D(s, u, r) texelFetch(s, ivec2((u) * (r)), 0)\n"                                            \
	  "#define texSample3D texture\n"                                                                              \
	  "#define texSample2DBackBuffer(s, u, r) texture(s, (u))\n"                                                   \
	  "#define clip(x) if ((x) < 0.0) discard\n"                                                                   \
	  "#define saturate(x) (clamp(x, 0.0, 1.0))\n"                                                                 \
	  "#define texSample2D texture\n"                                                                              \
	  "#define texSample2DLod textureLod\n"                                                                        \
	  "#define log10(x) (log2(x) * 0.301029995663981)\n"                                                           \
	  "#define atan2 atan\n"                                                                                       \
	  "#define fmod(x, y) ((x)-(y)*trunc((x)/(y)))\n"                                                              \
	  "#define ddx dFdx\n"                                                                                         \
	  "#define ddy(x) dFdy(-(x))\n"                                                                                \
	  "#define GLSL 1\n\n";
#define FRAGMENT_SHADER_DEFINES                                                                                        \
    "out vec4 out_FragColor;\n"                                                                                        \
    "#define varying in\n"
#define VERTEX_SHADER_DEFINES                                                                                          \
    "#define attribute in\n"                                                                                           \
    "#define varying out\n"
#define DEFINE_COMBO(name, value) "#define " + name + " " + std::to_string (value) + "\n";

using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::Data::Builders;
using namespace WallpaperEngine::Render::Shaders;

namespace {
/** The type Wallpaper Engine gives each vertex attribute it knows, or nullptr for other names */
const char* attributeType (const std::string& name) {
    static const std::map<std::string, const char*> fixed = {
	{ "a_Position", "vec3" }, { "a_PositionVec4", "vec4" },  { "a_PositionC1", "vec3" },   { "a_Normal", "vec3" },
	{ "a_Tangent4", "vec4" }, { "a_BlendIndices", "uvec4" }, { "a_BlendWeights", "vec4" }, { "a_Color", "vec4" },
    };
    if (const auto found = fixed.find (name); found != fixed.end ()) {
	return found->second;
    }
    // a_TexCoord, a_TexCoordVec3, a_TexCoordVec4, each optionally followed by C1 to C5
    static const std::regex texCoord (R"(^a_TexCoord(Vec3|Vec4)?(C[1-5])?$)");
    std::smatch match;
    if (std::regex_match (name, match, texCoord)) {
	return match[1] == "Vec3" ? "vec3" : match[1] == "Vec4" ? "vec4" : "vec2";
    }
    return nullptr;
}
} // namespace

ShaderUnit::ShaderUnit (
    const GLSLContext::UnitType type, std::string file, std::string content, const AssetLocator& assetLocator,
    const ShaderConstantMap& constants, const TextureMap& passTextures, const TextureMap& overrideTextures,
    const ComboMap& combos, const ComboMap& overrideCombos
) :
    m_type (type), m_file (std::move (file)), m_content (std::move (content)), m_combos (combos),
    m_overrideCombos (overrideCombos), m_constants (constants), m_passTextures (passTextures),
    m_overrideTextures (overrideTextures), m_link (nullptr), m_assetLocator (assetLocator) {
    // pre-process the shader so the units are clear
    this->preprocess ();
}

void ShaderUnit::preprocess () {
    this->m_preprocessed = this->m_content;
    this->m_includes = "";

    this->preprocessIncludes ();
    this->preprocessRequires ();
    this->preprocessVariables ();

    // replace gl_FragColor with the equivalent
    const std::string from = "gl_FragColor";
    const std::string to = "out_FragColor";

    size_t start_pos = 0;
    while ((start_pos = this->m_preprocessed.find (from, start_pos)) != std::string::npos) {
	this->m_preprocessed.replace (start_pos, from.length (), to);
	start_pos += to.length (); // Handles case where 'to' is a substring of 'from'
    }
}

void ShaderUnit::preprocessVariables () {
    size_t start = 0, end = 0;
    while ((end = this->m_preprocessed.find ('\n', start)) != std::string::npos) {
	// Extract a line from the string
	std::string line = this->m_preprocessed.substr (start, end - start);
	const size_t combo = line.find ("// [COMBO] ");
	const size_t uniform = line.find ("uniform ");
	const size_t comment = line.find ("// ");
	const size_t semicolon = line.find (';');

	if (combo != std::string::npos) {
	    this->parseComboConfiguration (line.substr (combo + strlen ("// [COMBO] ")), 0);
	} else if (
	    uniform != std::string::npos && comment != std::string::npos && semicolon != std::string::npos &&
	    // this check ensures that the comment is after the semicolon (so it's not a commented-out line)
	    // this needs further refining as it's not taking into account block comments
	    semicolon < comment
	) {
	    // uniforms with comments should never have a value assigned, use this fact to detect the required parts
	    const size_t last_space = line.find_last_of (' ', semicolon);

	    if (last_space != std::string::npos) {
		const size_t previous_space = line.find_last_of (' ', last_space - 1);

		if (previous_space != std::string::npos) {
		    // extract type and name
		    std::string type = line.substr (previous_space + 1, last_space - previous_space - 1);
		    std::string name = line.substr (last_space + 1, semicolon - last_space - 1);
		    std::string json = line.substr (comment + 2);

		    this->parseParameterConfiguration (type, name, json);
		}
	    }
	}

	// Move to the next line
	start = end + 1;
    }
}

void ShaderUnit::preprocessIncludes () {
    // each include goes where its #include line is, once per shader, includes of includes too
    this->m_preprocessed = ShaderPreprocessor::expandIncludes (
	this->m_preprocessed, [this] (const std::string& name) -> std::optional<std::string> {
	    try {
		return this->m_assetLocator.includeShader (name);
	    } catch (AssetLoadException&) {
		return std::nullopt;
	    }
	}
    );
}

void ShaderUnit::preprocessRequires () {
    size_t start = 0, end = 0;

    while ((start = this->m_preprocessed.find ("#require", end)) != std::string::npos) {
	const size_t lineEnd = this->m_preprocessed.find_first_of ('\n', start);

	const size_t nameStart = start + std::string ("#require ").length ();

	if (nameStart >= lineEnd) {
	    sLog.error ("Malformed #require directive (no module name) in shader ", this->m_file);
	    end = lineEnd;
	    continue;
	}

	std::string moduleName = this->m_preprocessed.substr (nameStart, lineEnd - nameStart);

	while (!moduleName.empty () && (moduleName.back () == ' ' || moduleName.back () == '\r')) {
	    moduleName.pop_back ();
	}

	if (moduleName.empty ()) {
	    sLog.error ("Malformed #require directive (empty module name) in shader ", this->m_file);
	    end = lineEnd;
	    continue;
	}

	sLog.out ("Resolving require module: ", moduleName, " in shader ", this->m_file);

	std::string moduleCode = this->resolveRequireModule (moduleName);

	// comment out the #require directive
	this->m_preprocessed = this->m_preprocessed.replace (start, 2, "//");

	if (!moduleCode.empty ()) {
	    // insert the generated code directly into m_preprocessed at the #require location
	    // (m_includes was already consumed by preprocessIncludes, so appending there would be lost)
	    this->m_preprocessed.insert (start, moduleCode);
	    end = start + moduleCode.length ();
	} else {
	    end = lineEnd;
	}
    }
}

std::string ShaderUnit::resolveRequireModule (const std::string& moduleName) const {
    if (moduleName == "LightingV1") {
	return this->generateLightingV1 ();
    }

    sLog.error ("Unknown #require module: ", moduleName, " in shader ", this->m_file);
    return "";
}

std::string ShaderUnit::generateLightingV1 () const {
    // the function that adds up the scene's lights, for as many lights as the scene's materials
    // are built for (the LIGHTS_ switches); none when the scene has no such lights
    const auto count = [this] (const char* name) {
	const auto it = this->m_combos.find (name);
	return it != this->m_combos.end () ? it->second : 0;
    };
    LightCounts counts { count ("LIGHTS_POINT"), count ("LIGHTS_SPOT"), count ("LIGHTS_TUBE"),
			 count ("LIGHTS_DIRECTIONAL") };
    counts.spotShadow = count ("LIGHTS_SPOT_SHADOW");
    counts.spotCookie = count ("LIGHTS_SPOT_COOKIE");
    counts.spotShadowCookie = count ("LIGHTS_SPOT_SHADOW_COOKIE");
    counts.directionalShadow = count ("LIGHTS_DIRECTIONAL_SHADOW");
    counts.pointShadow = count ("LIGHTS_POINT_SHADOW");
    counts.shadowQuality = count ("LIGHTS_SHADOW_MAPPING_QUALITY");
    return LightBuffer::shaderModule (counts);
}

std::string ShaderUnit::applyLinkedVaryingCompatibility (std::string source) const {
    if (this->m_type != GLSLContext::UnitType_Vertex || this->m_link == nullptr) {
	return source;
    }

    std::regex fragmentVec4Varying (R"(\bvarying\s+vec4\s+([A-Za-z_][A-Za-z0-9_]*)\s*;)");
    std::smatch varyingMatch;
    std::string linked = this->m_link->m_preprocessed;
    size_t linkedOffset = 0;

    while (std::regex_search (linked.cbegin () + linkedOffset, linked.cend (), varyingMatch, fragmentVec4Varying)) {
	const std::string name = varyingMatch[1].str ();
	linkedOffset += varyingMatch.position () + varyingMatch.length ();

	const std::regex vertexVec2Decl ("\\bvarying\\s+vec2\\s+" + name + "\\s*;");
	if (!std::regex_search (source, vertexVec2Decl)) {
	    continue;
	}
	// a shader that declares the value both ways (one per option) fills each itself
	if (std::regex_search (source, std::regex ("\\bvarying\\s+vec4\\s+" + name + "\\s*;"))) {
	    continue;
	}

	source = std::regex_replace (source, vertexVec2Decl, "varying vec4 " + name + ";");

	const std::regex assignment ("(^|\\n)([ \\t]*)" + name + "\\s*=\\s*([^;\\n]+);");
	std::smatch assignmentMatch;
	size_t offset = 0;
	while (std::regex_search (source.cbegin () + offset, source.cend (), assignmentMatch, assignment)) {
	    const std::string prefix = assignmentMatch[1].str ();
	    const std::string indent = assignmentMatch[2].str ();
	    const std::string expression = assignmentMatch[3].str ();
	    const std::string replacement = prefix + indent + name + " = vec4(" + expression + ", 0.0, 1.0);";
	    const size_t position = offset + assignmentMatch.position ();
	    source.replace (position, assignmentMatch.length (), replacement);
	    offset = position + replacement.length ();
	}
    }

    return source;
}

std::string ShaderUnit::applyNarrowFragmentVaryingCompatibility (std::string source) const {
    if (this->m_type != GLSLContext::UnitType_Fragment || this->m_link == nullptr) {
	return source;
    }

    static const std::regex vertexWideVarying (R"(\bvarying\s+vec([34])\s+([A-Za-z_][A-Za-z0-9_]*)\s*;)");
    const std::string& vertex = this->m_link->m_preprocessed;

    for (auto it = std::sregex_iterator (vertex.begin (), vertex.end (), vertexWideVarying);
	 it != std::sregex_iterator (); ++it) {
	const int wide = std::stoi ((*it)[1].str ());
	const std::string name = (*it)[2].str ();

	// The sources still hold every #if branch: only act when the vertex shader never declares
	// this varying any narrower and the fragment shader never declares it this wide, so a
	// shader with per-combo declarations is left alone.
	if (std::regex_search (vertex, std::regex ("\\bvarying\\s+(vec2|float)\\s+" + name + "\\s*;"))
	    || std::regex_search (
		source, std::regex ("\\bvarying\\s+vec" + std::to_string (wide) + "\\s+" + name + "\\s*;")
	    )) {
	    continue;
	}

	for (int narrow = 2; narrow < wide; narrow++) {
	    const std::regex declaration ("\\bvarying\\s+vec" + std::to_string (narrow) + "\\s+" + name + "\\s*;");
	    if (!std::regex_search (source, declaration)) {
		continue;
	    }

	    const std::string swizzle = narrow == 2 ? ".xy" : ".xyz";
	    // bare uses become name.xy; uses that already pick components are fine as they are
	    source = std::regex_replace (
		source, declaration, "varying vec" + std::to_string (wide) + " " + name + "__WIDE;"
	    );
	    source
		= std::regex_replace (source, std::regex ("\\b" + name + "\\b(?!\\s*\\.)(?!__WIDE)"), name + swizzle);
	    source = std::regex_replace (source, std::regex ("\\b" + name + "__WIDE\\b"), name);
	    sLog.out ("Widened fragment varying ", name, " to vec", wide, " in ", this->m_file);
	    break;
	}
    }

    return source;
}

std::string ShaderUnit::applyVaryingArrayLimit (std::string source) {
    static int cap = -1;
    if (cap < 0) {
	GLint components = 0;
	glGetIntegerv (GL_MAX_VERTEX_OUTPUT_COMPONENTS, &components);
	// leave room for the shader's other varyings
	cap = std::max (8, (components > 0 ? components / 4 : 32) - 8);
    }

    static const std::regex arrayVarying (R"(\bvarying\s+(\w+)\s+(\w+)\s*\[\s*([^\]\n]+?)\s*\]\s*;)");
    const std::string limit = std::to_string (cap);
    return std::regex_replace (source, arrayVarying, "varying $1 $2[(($3) < " + limit + " ? ($3) : " + limit + ")];");
}

std::string ShaderUnit::applyWritableFragmentInputs (std::string source) {
    static const std::regex input (R"(\bvarying\s+(\w+)\s+([A-Za-z_]\w*)\s*;)");
    static const std::regex mainStart (R"(\bvoid\s+main\s*\(\s*(void)?\s*\)\s*\{)");

    std::vector<std::pair<std::string, std::string>> inputs;
    for (auto it = std::sregex_iterator (source.begin (), source.end (), input); it != std::sregex_iterator (); ++it) {
	const std::string name = (*it)[2].str ();
	if (std::ranges::none_of (inputs, [&name] (const auto& known) { return known.second == name; })) {
	    inputs.emplace_back ((*it)[1].str (), name);
	}
    }

    std::string copies;
    for (const auto& [type, name] : inputs) {
	// written: assigned to (whole or some components, plain or compound) or stepped
	const std::regex written (
	    "\\b" + name + R"(\b(\s*\.\s*\w+)?(\s*\[[^\]]*\])?\s*([-+*/%&|^]|<<|>>)?=(?!=))"
	);
	const std::regex stepped ("(\\+\\+|--)\\s*" + name + "\\b|\\b" + name + "\\b\\s*(\\+\\+|--)");
	if (!std::regex_search (source, written) && !std::regex_search (source, stepped)) {
	    continue;
	}
	const std::string copy = name + "__rw";
	// every use takes the copy, then the declarations take back the input's own name
	source = std::regex_replace (source, std::regex ("\\b" + name + "\\b"), copy);
	source = std::regex_replace (
	    source, std::regex ("\\bvarying\\s+(\\w+)\\s+" + copy + "\\s*;"), "varying $1 " + name + "; $1 " + copy + ";"
	);
	copies += " " + copy + " = " + name + ";";
    }

    std::smatch found;
    if (!copies.empty () && std::regex_search (source, found, mainStart)) {
	source.insert (static_cast<size_t> (found.position () + found.length ()), copies);
    }
    return source;
}

std::string ShaderUnit::applyFragmentTexCoordCompatibility (std::string source) const {
    if (this->m_type != GLSLContext::UnitType_Fragment) {
	return source;
    }

    const std::regex texCoordBeforeCast2 (R"(\bv_TexCoord\b(\s*[-+*/]\s*CAST2\s*\())");
    const std::regex cast2BeforeTexCoord (R"((CAST2\s*\([^)]+\)\s*[-+*/]\s*)\bv_TexCoord\b)");

    const std::regex wideTexCoordDecl (R"(\bvarying\s+vec[34]\s+v_TexCoord\s*;)");
    if (!std::regex_search (source, wideTexCoordDecl)
	|| (!std::regex_search (source, texCoordBeforeCast2) && !std::regex_search (source, cast2BeforeTexCoord))) {
	return source;
    }

    const std::string original = source;
    source = std::regex_replace (source, texCoordBeforeCast2, "v_TexCoord.xy$1");
    source = std::regex_replace (source, cast2BeforeTexCoord, "$1v_TexCoord.xy");

    if (source != original) {
	sLog.out ("Applied fragment TexCoord vec2 compatibility in ", this->m_file);
    }

    return source;
}

void ShaderUnit::parseComboConfiguration (const std::string& content, const int defaultValue) {
    // TODO: SUPPORT REQUIRES SO WE PROPERLY FOLLOW THE REQUIRED CHAIN
    JSON data;
    try {
	data = JSON::parse (content);
    } catch (const std::exception& e) {
	sLog.error ("Cannot parse combo metadata in shader ", this->m_file, ": ", e.what ());
	return;
    }
    const auto combo = data.require<std::string> ("combo", "cannot parse combo information");
    // ignore type as it seems to be used only on the editor
    // const auto type = data.find ("type");
    const auto defvalue = data.find ("default");

    // check the combos
    const auto entry = this->m_combos.find (combo);
    const auto entryOverride = this->m_overrideCombos.find (combo);

    // add the combo to the found list
    this->m_usedCombos.emplace (combo, true);

    // if the combo was not found in the predefined values this means that the default value in the JSON data can be
    // used so only define the ones that are not already defined
    if (entry == this->m_combos.end () && entryOverride == this->m_overrideCombos.end ()) {
	// if no combo is defined just load the default settings
	if (defvalue == data.end ()) {
	    // TODO: PROPERLY SUPPORT EMPTY COMBOS
	    this->m_discoveredCombos.emplace (combo, defaultValue);
	} else if (defvalue->is_number ()) {
	    // combos are whole numbers; a fraction is cut off
	    this->m_discoveredCombos.emplace (combo, static_cast<int> (defvalue->get<double> ()));
	} else if (defvalue->is_string ()) {
	    // a number written as text counts; any other text is 0
	    this->m_discoveredCombos.emplace (combo, std::atoi (defvalue->get<std::string> ().c_str ()));
	} else if (defvalue->is_boolean ()) {
	    this->m_discoveredCombos.emplace (combo, defvalue->get<bool> () ? 1 : 0);
	} else {
	    this->m_discoveredCombos.emplace (combo, defaultValue);
	}
    }
}

void ShaderUnit::parseParameterConfiguration (
    const std::string& type, const std::string& name, const std::string& content
) {
    JSON data;
    try {
	data = JSON::parse (content);
    } catch (const std::exception& e) {
	sLog.error ("Cannot parse parameter metadata for ", name, " in shader ", this->m_file, ": ", e.what ());
	return;
    }
    const auto material = data.optional ("material");
    const auto defvalue = data.optional ("default");
    // auto range = data.find ("range");
    const auto combo = data.find ("combo");

    // this is not a real parameter
    auto constant = this->m_constants.end ();

    if (material.has_value ()) {
	constant = this->m_constants.find (*material);
    }

    // A default may be missing (the value is then 0 until the material sets it), may be a number
    // or text, and a vector default may name fewer components than the type has
    const auto components = [&defvalue] (const int count) {
	glm::vec4 result (0.0f);
	if (!defvalue.has_value ()) {
	    return result;
	}
	if (defvalue->is_number ()) {
	    return glm::vec4 (defvalue->get<float> ());
	}
	if (defvalue->is_string ()) {
	    std::istringstream stream (defvalue->get<std::string> ());
	    for (int i = 0; i < count && (stream >> result[i]); i++) { }
	}
	return result;
    };

    Variables::ShaderVariable* parameter = nullptr;

    if (type == "vec4") {
	parameter = new Variables::ShaderVariableVector4 (components (4));
    } else if (type == "vec3") {
	parameter = new Variables::ShaderVariableVector3 (glm::vec3 (components (3)));
    } else if (type == "vec2") {
	parameter = new Variables::ShaderVariableVector2 (glm::vec2 (components (2)));
    } else if (type == "float") {
	parameter = new Variables::ShaderVariableFloat (components (1).x);
    } else if (type == "int") {
	parameter = new Variables::ShaderVariableInteger (static_cast<int> (components (1).x));
    } else if (type == "sampler2D" || type == "sampler2DComparison") {
	// samplers can have special requirements, check what sampler we're working with and create definitions
	// if needed
	const auto textureName = data.find ("default");
	// TODO: CREATE TEXTURE WITH THE GIVEN COLOR
	// extract the texture number from the name
	const char value = name.at (std::string ("g_Texture").length ());
	const auto requireany = data.find ("requireany");
	const auto require = data.find ("require");
	// now convert it to integer
	// TODO: BETTER CONVERSION HERE
	size_t index = value - '0';
	// TODO: SUPPORT USER TEXTURES!!

	if (combo != data.end ()) {
	    // TODO: CLEANUP HOW THIS IS DETERMINED FIRST
	    // if the texture exists (and is not null), add to the combo
	    const auto textureSlotUsed
		= this->m_passTextures.contains (index) || this->m_overrideTextures.contains (index);
	    bool isRequired = false;
	    int comboValue = 1;

	    if (textureSlotUsed) {
		// nothing extra to do, the texture exists, the combo must be set
		// these tend to not have default value
		isRequired = true;
	    } else if (require != data.end ()) {
		// this is required based on certain conditions
		if (requireany != data.end () && requireany->get<bool> ()) {
		    // any of the values set are valid, check for them
		    for (const auto& item : require->items ()) {
			const std::string& macro = item.key ();
			const auto it = this->m_combos.find (macro);

			// if any of the values matched, this option is required
			if (it == this->m_combos.end () || this->m_overrideCombos.contains (macro)
			    || it->second != item.value ()) {
			    isRequired = true;
			    break;
			}
		    }
		} else {
		    isRequired = true;

		    // all values must match for it to be required
		    for (const auto& item : require->items ()) {
			const std::string& macro = item.key ();
			const auto it = this->m_combos.find (macro);

			// these can not exist and that'd be fine, we just care about the values
			if ((it != this->m_combos.end () || this->m_overrideCombos.contains (macro))
			    && it->second == item.value ()) {
			    isRequired = false;
			    break;
			}
		    }
		}
	    }

	    if (isRequired && !textureSlotUsed) {
		if (!defvalue.has_value ()) {
		    isRequired = false;
		} else {
		    // is the combo registered already?
		    // if not, add it with the default value
		    // there's already a combo providing this value, so it doesn't need to be added
		    if (this->m_combos.contains (*combo) || this->m_overrideCombos.contains (*combo)) {
			isRequired = false;
			// otherwise a default value must be used
		    } else if (defvalue->is_string ()) {
			comboValue = std::stoi (defvalue->get<std::string> ().c_str ());
		    } else if (defvalue->is_number ()) {
			comboValue = *defvalue;
		    } else {
			sLog.exception (
			    "Cannot determine default value for combo ", combo->get<std::string> (),
			    " because it's not specified by the shader and is not given a default value: ", this->m_file
			);
		    }
		}
	    }

	    if (isRequired) {
		// add the new combo to the list
		this->m_discoveredCombos.emplace (*combo, comboValue);
		// textures linked to combos need to be tracked too
		this->m_usedCombos.emplace (*combo, true);
	    }
	}

	if (textureName != data.end ()) {
	    this->m_defaultTextures.emplace (index, *textureName);
	}

	// "formatcombo": the shader is told the format of whatever is bound to this slot through
	// TEX<slot>FORMAT. 0 (plain RGBA) unless the pass knows better.
	if (const auto formatCombo = data.find ("formatcombo");
	    formatCombo != data.end () && formatCombo->is_boolean () && formatCombo->get<bool> ()) {
	    const std::string formatName = "TEX" + std::to_string (index) + "FORMAT";
	    if (!this->m_combos.contains (formatName) && !this->m_overrideCombos.contains (formatName)) {
		this->m_discoveredCombos.emplace (formatName, 0);
	    }
	}

	// samplers are not saved, we can ignore them for now
	return;
    } else {
	sLog.error ("Unknown parameter type: ", type, " for ", name, " in shader ", this->m_file);
	return;
    }

    if (material.has_value () && parameter != nullptr) {
	parameter->setIdentifierName (*material);
	parameter->setName (name);

	this->m_parameters.push_back (parameter);
    }
}

const ComboMap& ShaderUnit::getCombos () const { return this->m_combos; }

const ComboMap& ShaderUnit::getDiscoveredCombos () const { return this->m_discoveredCombos; }

void ShaderUnit::linkToUnit (const ShaderUnit* unit) { this->m_link = unit; }

const ShaderUnit* ShaderUnit::getLinkedUnit () const { return this->m_link; }

const std::string& ShaderUnit::compile () {
    if (!this->m_final.empty ()) {
	return this->m_final;
    }

    // "#version" has to stay the first line; everything else of the header is resolved together
    // with the shader so its definitions count in the shader's conditions
    this->m_final = SHADER_HEADER (this->m_file);

    if (this->m_type == GLSLContext::UnitType_Fragment) {
	this->m_final += FRAGMENT_SHADER_DEFINES;
    } else {
	this->m_final += VERTEX_SHADER_DEFINES;
    }

    std::map<std::string, bool> addedCombos;

    for (const auto& [name, value] : this->m_overrideCombos) {
	std::string uppercase;
	std::ranges::transform (name, std::back_inserter (uppercase), ::toupper);

	if (!addedCombos.contains (uppercase)) {
	    this->m_final += DEFINE_COMBO (uppercase, value);
	    addedCombos.emplace (uppercase, true);
	}
    }

    // now add all the combos to the source
    for (const auto& [name, value] : this->m_combos) {
	std::string uppercase;
	std::ranges::transform (name, std::back_inserter (uppercase), ::toupper);

	if (!addedCombos.contains (uppercase)) {
	    this->m_final += DEFINE_COMBO (uppercase, value);
	    addedCombos.emplace (uppercase, true);
	}
    }

    for (const auto& [name, value] : this->m_discoveredCombos) {
	std::string uppercase;
	std::ranges::transform (name, std::back_inserter (uppercase), ::toupper);

	if (!addedCombos.contains (uppercase)) {
	    this->m_final += DEFINE_COMBO (uppercase, value);
	    addedCombos.emplace (uppercase, true);
	}
    }

    if (this->m_link != nullptr) {
	for (const auto& [name, value] : this->m_link->getCombos ()) {
	    std::string uppercase;
	    std::ranges::transform (name, std::back_inserter (uppercase), ::toupper);

	    if (!addedCombos.contains (uppercase)) {
		this->m_final += DEFINE_COMBO (uppercase, value);
		addedCombos.emplace (uppercase, true);
	    }
	}

	for (const auto& [name, value] : this->m_link->getDiscoveredCombos ()) {
	    std::string uppercase;
	    std::ranges::transform (name, std::back_inserter (uppercase), ::toupper);

	    if (!addedCombos.contains (uppercase)) {
		this->m_final += DEFINE_COMBO (uppercase, value);
		addedCombos.emplace (uppercase, true);
	    }
	}
    }

    // Shaders that pack audio bands into a varying array (the workshop audio oscilloscope) crash
    // Mesa's shader compiler at 64 bands (a 60-step loop indexing a 15 x vec4 varying array); 32
    // bands compile. Both stages get the same cap so their varyings still match.
    static const std::regex varyingArray (R"(\bvarying\s+\w+\s+\w+\s*\[)");
    if (std::regex_search (this->m_preprocessed, varyingArray)
	|| (this->m_link != nullptr && std::regex_search (this->m_link->m_preprocessed, varyingArray))) {
	this->m_final
	    += "#if defined(RESOLUTION) && RESOLUTION > 32\n#undef RESOLUTION\n#define RESOLUTION 32\n#endif\n";
    }

    // this should be the rest of the shader
    // The rewrites below depend only on this text and the linked stage's, and are slow (regular
    // expressions over the whole shader): a scene with hundreds of layers on the same shader would
    // redo them for every layer, so each distinct shader is rewritten once.
    static std::mutex bodiesLock;
    static std::unordered_map<std::string, std::string> bodies;
    const std::string bodyKey = std::to_string (static_cast<int> (this->m_type)) + '\0' + this->m_preprocessed + '\0'
	+ (this->m_link != nullptr ? this->m_link->m_preprocessed : std::string ());
    std::string body;
    {
	std::scoped_lock lock (bodiesLock);
	if (const auto found = bodies.find (bodyKey); found != bodies.end ()) {
	    body = found->second;
	}
    }
    if (body.empty ()) {
	body = applyVaryingArrayLimit (this->applyNarrowFragmentVaryingCompatibility (
	    this->applyFragmentTexCoordCompatibility (this->applyLinkedVaryingCompatibility (this->m_preprocessed))
	));
	if (this->m_type == GLSLContext::UnitType_Fragment) {
	    body = applyWritableFragmentInputs (std::move (body));
	}
	std::scoped_lock lock (bodiesLock);
	bodies.emplace (bodyKey, body);
    }

    // Resolve #if and friends by Wallpaper Engine's rules (an identifier nobody defined is 0),
    // header and shader as one text so the header's definitions are seen
    const auto headerLines = std::ranges::count (this->m_final, '\n');
    ShaderPreprocessor::Defines defines;
    std::string resolved = ShaderPreprocessor::resolveConditionals (this->m_final + body, defines);

    size_t split = 0;
    for (auto line = headerLines; line > 0 && split != std::string::npos; line--) {
	split = resolved.find ('\n', split);
	split = split == std::string::npos ? split : split + 1;
    }
    std::string header = resolved.substr (0, split);
    std::string code = split == std::string::npos ? "" : resolved.substr (split);

    // Declarations move to the top: Wallpaper Engine regenerates them there, so shader code and
    // includes may use a uniform or varying that is only declared further down
    std::string declarations;
    std::set<std::string> declared;
    for (auto& declaration : ShaderPreprocessor::extractDeclarations (code)) {
	// the vertex number, instance number, viewport index and the like are built in here
	if (declaration.name.starts_with ("gl_")) {
	    if (declaration.name == "gl_ViewportIndex" && this->m_type == GLSLContext::UnitType_Vertex) {
		// written by shadow-casting vertex shaders; this GLSL version has no such output in
		// the vertex stage, so the value goes to a plain variable until shadows are rendered
		declarations += "int wpe_ViewportIndex;\n#define gl_ViewportIndex wpe_ViewportIndex\n";
	    }
	    continue;
	}
	// the same uniform may be declared by the shader and by an include
	if (!declared.insert (declaration.name).second) {
	    continue;
	}
	std::string line = declaration.line;
	// a vertex attribute's type is fixed by its name, whatever the declaration says
	if (declaration.kind == "attribute") {
	    if (const char* type = attributeType (declaration.name); type != nullptr) {
		line = std::string ("attribute ") + type + " " + declaration.name + ";";
	    }
	}
	// an array sized by a name defined later in the shader text needs the number itself up here
	if (const auto size = defines.find (declaration.arraySize);
	    !declaration.arraySize.empty () && size != defines.end ()) {
	    const auto open = line.find ('[');
	    const auto close = line.find (']', open);
	    if (open != std::string::npos && close != std::string::npos) {
		line.replace (open + 1, close - open - 1, size->second);
	    }
	}
	declarations += line + "\n";
    }

    this->m_final = header + declarations + code;

    // the pass itself handles shader compilation, the unit doesn't have enough information for this step
    return this->m_final;
}

const std::vector<Variables::ShaderVariable*>& ShaderUnit::getParameters () const { return this->m_parameters; }
const TextureMap& ShaderUnit::getTextures () const { return this->m_defaultTextures; }
