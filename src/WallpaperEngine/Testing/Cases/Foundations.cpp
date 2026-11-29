#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>
#include <unistd.h>

#include <nlohmann/json.hpp>

#include "WallpaperEngine/Application/Capabilities.h"
#include "WallpaperEngine/Application/Determinism.h"
#include "WallpaperEngine/Application/PlaybackRules.h"
#include "WallpaperEngine/Application/SystemState.h"
#include "WallpaperEngine/Audio/Drivers/Recorders/PlaybackRecorder.h"
#include "WallpaperEngine/Audio/Spectrum.h"
#include "WallpaperEngine/Data/Parsers/EffectParser.h"
#include "WallpaperEngine/Data/Parsers/ObjectParser.h"
#include "WallpaperEngine/Data/Parsers/ProjectParser.h"
#include "WallpaperEngine/Data/Parsers/TextureParser.h"
#include "WallpaperEngine/Data/Utils/BinaryReader.h"
#include "WallpaperEngine/Data/Utils/LenientJson.h"
#include "WallpaperEngine/Data/Utils/MemoryStream.h"
#include "WallpaperEngine/Maths.h"
#include "WallpaperEngine/Render/CTexture.h"
#include "WallpaperEngine/Render/Camera.h"
#include "WallpaperEngine/Render/DisplayOptions.h"
#include "WallpaperEngine/Render/Drivers/Detectors/HyprlandWindowDetector.h"
#include "WallpaperEngine/Render/FBOProvider.h"
#include "WallpaperEngine/Render/ScreenLayout.h"
#include "WallpaperEngine/Render/Shaders/GLSLContext.h"
#include "WallpaperEngine/Render/Shaders/ShaderPreprocessor.h"
#include "WallpaperEngine/Render/Shaders/ShaderUnit.h"
#include "WallpaperEngine/Render/Text/TextLayout.h"
#include "WallpaperEngine/Render/Utils/NoiseUtils.h"
#include "WallpaperEngine/Render/WallpaperState.h"
#include "WallpaperEngine/Render/Wallpapers/CScene.h"

#include <catch2/catch_approx.hpp>

extern float g_Time;

using WallpaperEngine::Application::Determinism;
using WallpaperEngine::Render::Shaders::GLSLContext;

TEST_CASE ("Capability report is valid JSON and names the control command set") {
    const auto caps = nlohmann::json::parse (WallpaperEngine::Application::capabilitiesJson ());

    REQUIRE (caps["control"]["schema"] == WallpaperEngine::Application::CONTROL_SCHEMA);
    for (const char* command : { "open", "close", "pause", "play", "mute", "general", "status" }) {
	INFO (command);
	REQUIRE (std::ranges::count (caps["control"]["commands"], command) == 1);
    }
    REQUIRE (caps["wallpaperTypes"].is_array ());
    REQUIRE (caps["particles"]["operators"].is_array ());

    // what front ends decide compatibility from must match what is drawn
    const auto has = [] (const nlohmann::json& list, const char* name) { return std::ranges::count (list, name) == 1; };
    REQUIRE (has (caps["objects"]["rendered"], "sprite"));
    // only the direct-draw quad of the shapes is drawn
    REQUIRE_FALSE (has (caps["objects"]["rendered"], "shape"));
    REQUIRE (has (caps["objects"]["parsedOnly"], "shape"));
    REQUIRE (caps["objects"]["partial"]["shape"] == "directdraw-quad");
    // a scene texture's value is not used by materials yet
    REQUIRE_FALSE (has (caps["propertyTypes"], "scenetexture"));
    REQUIRE (has (caps["parsedOnlyPropertyTypes"], "scenetexture"));
    // every control command the report names is one the socket answers
    REQUIRE (has (caps["control"]["commands"], "resetstorage"));
    REQUIRE (caps["models3d"]["cameraLayers"] == "placement");
}

TEST_CASE ("Deterministic seeds repeat and differ per consumer") {
    Determinism a;
    a.seed = 7;
    Determinism b;
    b.seed = 7;

    REQUIRE (a.seedFor (12) == b.seedFor (12));
    REQUIRE (a.seedFor (12) != a.seedFor (13));
    b.seed = 8;
    REQUIRE (a.seedFor (12) != b.seedFor (12));
}

TEST_CASE ("Deterministic clock follows scene time") {
    auto& determinism = Determinism::get ();
    const bool wasEnabled = determinism.enabled;
    const float savedTime = g_Time;

    determinism.enabled = true;
    g_Time = 2.0f;
    const auto first = Determinism::now ();
    const double firstMs = Determinism::scriptEpochMs ();
    g_Time = 3.5f;
    REQUIRE (std::chrono::duration<double> (Determinism::now () - first).count () == 1.5);
    REQUIRE (Determinism::scriptEpochMs () - firstMs == 1500.0);

    determinism.enabled = wasEnabled;
    g_Time = savedTime;
}

TEST_CASE ("Synthetic spectrum depends only on scene time and merges bands by maximum") {
    const float savedTime = g_Time;
    WallpaperEngine::Audio::Drivers::Recorders::SyntheticPlaybackRecorder first, second;

    g_Time = 4.25f;
    first.update ();
    second.update ();
    for (int band = 0; band < 64; band++) {
	REQUIRE (first.audio64Left[band] == second.audio64Left[band]);
	REQUIRE (first.audio64Left[band] >= 0.0f);
	REQUIRE (first.audio64Left[band] <= 1.0f);
    }
    REQUIRE (first.audio32Right[5] == std::max (first.audio64Right[10], first.audio64Right[11]));
    REQUIRE (first.audio16Left[3] == std::max (first.audio32Left[6], first.audio32Left[7]));

    g_Time = 5.0f;
    second.update ();
    bool changed = false;
    for (int band = 0; band < 64; band++) {
	changed = changed || first.audio64Left[band] != second.audio64Left[band];
    }
    REQUIRE (changed);
    g_Time = savedTime;
}

TEST_CASE ("Shader translation accepts an optional geometry stage") {
    const std::string vertex
	= "#version 330\nin vec3 a_Position;\nvoid main () { gl_Position = vec4 (a_Position, 1.0); }\n";
    const std::string fragment = "#version 330\nout vec4 out_Color;\nvoid main () { out_Color = vec4 (1.0); }\n";
    const std::string geometry
	= "#version 330\nlayout (points) in;\nlayout (triangle_strip, max_vertices = 4) out;\n"
	  "void main () {\n"
	  "    for (int i = 0; i < 4; i++) {\n"
	  "        gl_Position = gl_in[0].gl_Position + vec4 (float (i & 1), float (i >> 1), 0.0, 0.0);\n"
	  "        EmitVertex ();\n"
	  "    }\n"
	  "    EndPrimitive ();\n"
	  "}\n";

    const auto without = GLSLContext::get ().toGlsl (vertex, fragment, "");
    REQUIRE_FALSE (without.vertex.empty ());
    REQUIRE_FALSE (without.fragment.empty ());
    REQUIRE (without.geometry.empty ());

    const auto with = GLSLContext::get ().toGlsl (vertex, fragment, geometry);
    REQUIRE_FALSE (with.vertex.empty ());
    REQUIRE (with.geometry.find ("EmitVertex") != std::string::npos);

    // the two-stage call is unchanged
    const auto [v, f] = GLSLContext::get ().toGlsl (vertex, fragment);
    REQUIRE (v == without.vertex);
    REQUIRE (f == without.fragment);
}

using Catch::Approx;
using WallpaperEngine::Data::Parsers::ProjectParser;
using WallpaperEngine::Render::WallpaperState;
using Scaling = WallpaperEngine::Render::WallpaperState::TextureUVsScaling;

TEST_CASE ("Wallpaper kind comes from the main file's extension") {
    using Kind = ProjectParser::FileKind;
    REQUIRE (ProjectParser::classify ("scene.json") == Kind::Scene);
    REQUIRE (ProjectParser::classify ("Scene.PKG") == Kind::Scene);
    REQUIRE (ProjectParser::classify ("cat.gif") == Kind::Gif);
    REQUIRE (ProjectParser::classify ("index.html") == Kind::Web);
    REQUIRE (ProjectParser::classify ("https://example.org/page") == Kind::Web);
    REQUIRE (ProjectParser::classify ("clip.MP4") == Kind::Video);
    REQUIRE (ProjectParser::classify ("clip.webm") == Kind::Video);
    REQUIRE (ProjectParser::classify ("photo.jfif") == Kind::Image);
    REQUIRE (ProjectParser::classify ("sheep.exe") == Kind::Application);
    REQUIRE (ProjectParser::classify ("notes.txt") == Kind::Unknown);
}

TEST_CASE ("Cover cuts the overflow and fit adds bars, split by the alignment position") {
    // a square scene on a 16:9 screen
    auto trims = WallpaperState::fitTrims (Scaling::ZoomFillUVs, 1000, 1000, 1920, 1080, {});
    REQUIRE (trims.left == 0.0f);
    REQUIRE (trims.right == 0.0f);
    REQUIRE (trims.top == Approx (218.75f));
    REQUIRE (trims.bottom == Approx (218.75f));

    trims = WallpaperState::fitTrims (Scaling::ZoomFillUVs, 1000, 1000, 1920, 1080, { .position = 0.0f });
    REQUIRE (trims.top == 0.0f);
    REQUIRE (trims.bottom == Approx (437.5f));

    trims = WallpaperState::fitTrims (Scaling::ZoomFitUVs, 1000, 1000, 1920, 1080, {});
    REQUIRE (trims.left == Approx (-388.889f));
    REQUIRE (trims.right == Approx (-388.889f));
    REQUIRE (trims.top == 0.0f);

    trims = WallpaperState::fitTrims (Scaling::StretchUVs, 1000, 1000, 1920, 1080, {});
    REQUIRE (trims.left + trims.right + trims.top + trims.bottom == 0.0f);

    // a wide scene on the same screen: cover cuts the sides instead
    trims = WallpaperState::fitTrims (Scaling::ZoomFillUVs, 3840, 1080, 1920, 1080, {});
    REQUIRE (trims.left == Approx (960.0f));
    REQUIRE (trims.right == Approx (960.0f));
    REQUIRE (trims.top == 0.0f);
}

TEST_CASE ("Free shows one scene unit per pixel and zoom magnifies about the alignment point") {
    auto trims = WallpaperState::fitTrims (Scaling::FreeUVs, 3840, 2160, 1920, 1080, {});
    REQUIRE (3840 - trims.left - trims.right == Approx (1920.0f));
    REQUIRE (2160 - trims.top - trims.bottom == Approx (1080.0f));
    REQUIRE (trims.left == Approx (trims.right));

    trims = WallpaperState::fitTrims (Scaling::FreeUVs, 3840, 2160, 1920, 1080, { .x = 0.0f, .y = 1.0f });
    REQUIRE (trims.left == 0.0f);
    REQUIRE (trims.bottom == 0.0f);

    // zoom 1 is the free window; a higher zoom shows less of the scene
    trims = WallpaperState::fitTrims (Scaling::LensUVs, 3840, 2160, 1920, 1080, { .zoom = 1.0f });
    REQUIRE (3840 - trims.left - trims.right == Approx (1920.0f));
    const auto closer = WallpaperState::fitTrims (Scaling::LensUVs, 3840, 2160, 1920, 1080, { .zoom = 1.1f });
    REQUIRE (3840 - closer.left - closer.right == Approx (1920.0f * 0.6561f));
}

TEST_CASE ("Camera shake follows speed, amplitude and roughness") {
    using WallpaperEngine::Render::Camera;
    // at time 0 the camera is displaced along x only: amplitude * 0.1 * a tenth of the height
    auto offset = Camera::shakeOffset (0.0f, 3.0f, 0.5f, 1.0f, 1080.0f);
    REQUIRE (offset.x == Approx (5.4f));
    REQUIRE (offset.y == Approx (0.0f).margin (1e-5));

    // phase = speed squared * time
    offset = Camera::shakeOffset (0.5f, 2.0f, 1.0f, 1.0f, 1000.0f);
    REQUIRE (offset.x == Approx (10.0f * std::cos (2.0f)));
    REQUIRE (offset.y == Approx (10.0f * std::sin (2.0f * 1.333f)));

    // roughness reshapes the length of the direction, not its angle
    const auto rough = Camera::shakeOffset (0.5f, 2.0f, 1.0f, 2.0f, 1000.0f);
    REQUIRE (rough.y / rough.x == Approx (offset.y / offset.x));
    REQUIRE (glm::length (rough) != Approx (glm::length (offset)));
}

TEST_CASE ("Parallax position eases towards the pointer") {
    using WallpaperEngine::Render::Wallpapers::CScene;
    const glm::vec2 scene = { 1920.0f, 1080.0f };
    const glm::vec2 centre = scene * 0.5f;

    // no delay: straight to the target; no mouse influence: the target is the centre
    REQUIRE (CScene::stepParallaxPosition (centre, { 1.0f, 1.0f }, scene, 1.0f, 0.0f, 0.016f) == scene);
    REQUIRE (CScene::stepParallaxPosition ({ 0.0f, 0.0f }, { 1.0f, 1.0f }, scene, 0.0f, 0.0f, 0.016f) == centre);

    // half influence, pointer at the right edge: three quarters of the way across
    const auto target = CScene::stepParallaxPosition (centre, { 1.0f, 0.5f }, scene, 0.5f, 0.0f, 0.016f);
    REQUIRE (target.x == Approx (1440.0f));
    REQUIRE (target.y == Approx (540.0f));

    // delay 0.1 at 60 fps covers (1 - 0.1 / 3) * 10 / 60 of the distance per frame
    const auto step = CScene::stepParallaxPosition (centre, { 1.0f, 0.5f }, scene, 1.0f, 0.1f, 1.0f / 60.0f);
    REQUIRE (step.x == Approx (960.0f + 960.0f * (1.0f - 0.1f / 3.0f) * 10.0f / 60.0f));
}

TEST_CASE ("An ordinary image file becomes a texture") {
    // a 2 x 1 uncompressed 24-bit BMP: blue, then red (rows are padded to 4 bytes)
    const unsigned char bmp[] = { 'B', 'M', 62, 0, 0, 0, 0, 0,  0, 0, 54, 0, 0,   0, 40, 0, 0, 0,   2,  0, 0,
				  0,   1,   0,  0, 0, 1, 0, 24, 0, 0, 0,  0, 0,   8, 0,  0, 0, 19,  11, 0, 0,
				  19,  11,  0,  0, 0, 0, 0, 0,  0, 0, 0,  0, 255, 0, 0,  0, 0, 255, 0,  0 };
    const auto texture = WallpaperEngine::Data::Parsers::TextureParser::fromImage (
	reinterpret_cast<const char*> (bmp), sizeof (bmp), R"({"clampuvs": true})"
    );

    REQUIRE (texture->width == 2);
    REQUIRE (texture->height == 1);
    REQUIRE (texture->imageCount == 1);
    REQUIRE_FALSE (texture->isAnimated ());
    REQUIRE ((texture->flags & WallpaperEngine::Data::Assets::TextureFlags_ClampUVs) != 0);
    const auto& pixels = texture->images.at (0).front ()->uncompressedData;
    REQUIRE (static_cast<unsigned char> (pixels[2]) == 255); // first pixel is blue
    REQUIRE (static_cast<unsigned char> (pixels[4]) == 255); // second pixel is red

    REQUIRE_THROWS (WallpaperEngine::Data::Parsers::TextureParser::fromImage ("nope", 4, ""));
}

TEST_CASE ("A layer's matrix scales, then rotates about x, y and z, then moves") {
    using WallpaperEngine::Render::Wallpapers::CScene;
    const float ax = 0.3f, ay = -0.5f, az = 1.1f;
    const glm::mat4 matrix = CScene::localMatrix ({ 10.0f, 20.0f, 30.0f }, { 2.0f, 3.0f, 4.0f }, { ax, ay, az });

    // the layer's x, y and z axes in its parent's space, as Wallpaper Engine builds them
    const float cx = std::cos (ax), sx = std::sin (ax), cy = std::cos (ay), sy = std::sin (ay), cz = std::cos (az),
		sz = std::sin (az);
    const glm::vec3 xAxis = { cy * cz, cy * sz, -sy };
    const glm::vec3 yAxis = { sy * cz * sx - cx * sz, sy * sz * sx + cx * cz, sx * cy };
    const glm::vec3 zAxis = { cx * cz * sy + sx * sz, cx * sz * sy - sx * cz, cx * cy };

    for (int i = 0; i < 3; i++) {
	REQUIRE (matrix[0][i] == Approx (2.0f * xAxis[i]).margin (1e-5));
	REQUIRE (matrix[1][i] == Approx (3.0f * yAxis[i]).margin (1e-5));
	REQUIRE (matrix[2][i] == Approx (4.0f * zAxis[i]).margin (1e-5));
    }
    REQUIRE (glm::vec3 (matrix[3]) == glm::vec3 (10.0f, 20.0f, 30.0f));

    // a quarter turn about z takes +x to +y: angles are radians, anticlockwise with y up
    const glm::vec4 turned
	= CScene::localMatrix ({}, glm::vec3 (1.0f), { 0.0f, 0.0f, 1.5707963f }) * glm::vec4 (1, 0, 0, 1);
    REQUIRE (turned.x == Approx (0.0f).margin (1e-5));
    REQUIRE (turned.y == Approx (1.0f));
}

using WallpaperEngine::Render::Shaders::ShaderPreprocessor;

TEST_CASE ("Shader #if expressions follow Wallpaper Engine's rules") {
    const ShaderPreprocessor::Defines defines = { { "A", "1" }, { "B", "0" }, { "N", "3" }, { "ALIAS", "N + 1" } };
    const auto value = [&defines] (const char* text) { return ShaderPreprocessor::evaluate (text, defines); };

    REQUIRE (value ("A") == 1);
    REQUIRE (value ("UNKNOWN") == 0); // not an error: an identifier nobody defined is 0
    REQUIRE (value ("A && !B") == 1);
    REQUIRE (value ("N == 3 && N > 2 && N <= 3") == 1);
    REQUIRE (value ("ALIAS * 2") == 5); // the text is substituted as written: 3 + 1 * 2
    REQUIRE (value ("defined(B) && !defined(UNKNOWN) && defined A") == 1); // defined as 0 is still defined
    REQUIRE (value ("(1 << 4) | 3") == 19);
    REQUIRE (value ("7 / 0") == 0);
    REQUIRE (value ("1 << 40") == 0);
    REQUIRE (value ("0x10 + 2.5f") == 18); // fractions are dropped
    REQUIRE (value ("-N + ~0") == -4);
    REQUIRE (value ("A || UNKNOWN // comment") == 1);
}

TEST_CASE ("Shader conditionals are resolved and blanked, definitions tracked") {
    ShaderPreprocessor::Defines defines = { { "MODE", "2" } };
    const std::string source = "#define LOCAL 5\n"
			       "#if MODE == 1\n"
			       "one\n"
			       "#elif MODE == 2 && LOCAL > 4\n"
			       "two /* note\n"
			       "#if 1 this is inside a comment */ still two\n"
			       "#else\n"
			       "three\n"
			       "#endif\n"
			       "#ifdef NEVER\n"
			       "#define HIDDEN 1\n"
			       "#endif\n"
			       "#if SHADERVERSION >= 60 && !HIDDEN\n"
			       "tail\n"
			       "#endif\n";
    const std::string result = ShaderPreprocessor::resolveConditionals (source, defines);

    // same number of lines; only the taken branches survive
    REQUIRE (std::ranges::count (result, '\n') == std::ranges::count (source, '\n'));
    REQUIRE (result.find ("#define LOCAL 5") != std::string::npos);
    REQUIRE (result.find ("one") == std::string::npos);
    REQUIRE (result.find ("two /* note") != std::string::npos);
    REQUIRE (result.find ("still two") != std::string::npos);
    REQUIRE (result.find ("three") == std::string::npos);
    REQUIRE (result.find ("tail") != std::string::npos);
    REQUIRE (result.find ("#if MODE") == std::string::npos); // directives go; the "#if" inside the comment is text
    REQUIRE (result.find ("#endif") == std::string::npos);
    REQUIRE (defines.at ("LOCAL") == "5");
    REQUIRE_FALSE (defines.contains ("HIDDEN"));
}

TEST_CASE ("Shader includes are spliced in place, each file once") {
    int loads = 0;
    const auto loader = [&loads] (const std::string& name) -> std::optional<std::string> {
	loads++;
	if (name == "a.h") {
	    return "#include \"b.h\"\nfrom a\n";
	}
	if (name == "b.h") {
	    return "from b\n";
	}
	return std::nullopt;
    };
    const std::string result = ShaderPreprocessor::expandIncludes (
	"first\n#include \"a.h\"\nmiddle\n#include \"b.h\"\n #include \"a.h\"\n#include \"missing.h\"\nlast\n", loader
    );

    REQUIRE (result.find ("from b") < result.find ("from a"));
    REQUIRE (result.find ("from a") < result.find ("middle"));
    REQUIRE (result.find ("from b") == result.rfind ("from b")); // b.h came in through a.h; not again
    REQUIRE (result.find (" #include \"a.h\"") != std::string::npos); // only at the start of a line
    REQUIRE (result.find ("last") != std::string::npos);
    REQUIRE (loads == 3);
}

TEST_CASE ("Shader declarations are found at the start of a line and taken out") {
    std::string source = "uniform sampler2D g_Texture0; // {\"material\":\"x\"}\n"
			 "varying mediump vec2 v_TexCoord;\n"
			 "attribute vec3 a_Position;\n"
			 "uniform vec4 g_Things[COUNT];\n"
			 "\tuniform float indented;\n"
			 "in uint gl_VertexID;\n"
			 "void main () { float uniformity = 1.0; }\n";
    const auto found = ShaderPreprocessor::extractDeclarations (source);

    REQUIRE (found.size () == 5);
    REQUIRE (found[0].kind == "uniform");
    REQUIRE (found[0].type == "sampler2D");
    REQUIRE (found[0].name == "g_Texture0");
    REQUIRE (found[0].line.find ("material") != std::string::npos);
    REQUIRE (found[1].type == "vec2"); // the precision word is skipped
    REQUIRE (found[2].kind == "attribute");
    REQUIRE (found[3].arraySize == "COUNT");
    REQUIRE (found[4].name == "gl_VertexID");
    REQUIRE (source.find ("uniform sampler2D") == std::string::npos);
    REQUIRE (source.find ("\tuniform float indented;") != std::string::npos);
    REQUIRE (source.find ("void main ()") != std::string::npos);
}

namespace {
/** Bytes of a texture file, built field by field */
struct TexBytes {
    std::string data;
    TexBytes& tag (const char* name) {
	data.append (name, 9);
	return *this;
    }
    TexBytes& u32 (const uint32_t value) {
	data.append (reinterpret_cast<const char*> (&value), 4);
	return *this;
    }
    TexBytes& bytes (const size_t count, const char fill) {
	data.append (count, fill);
	return *this;
    }
    [[nodiscard]] WallpaperEngine::Data::Assets::TextureUniquePtr parse () const {
	auto buffer = std::make_unique<char[]> (data.size ());
	memcpy (buffer.get (), data.data (), data.size ());
	const WallpaperEngine::Data::Utils::BinaryReader reader (
	    std::make_shared<WallpaperEngine::Data::Utils::MemoryStream> (std::move (buffer), data.size ())
	);
	return WallpaperEngine::Data::Parsers::TextureParser::parse (reader);
    }
};
} // namespace

TEST_CASE ("Texture container: mip chains, the legacy layout and volumes") {
    using namespace WallpaperEngine::Data::Assets;

    // current container, two mip levels of raw RGBA
    TexBytes current;
    current.tag ("TEXV0005").tag ("TEXI0001").u32 (0).u32 (2).u32 (4).u32 (4).u32 (3).u32 (3).u32 (0);
    current.tag ("TEXB0003").u32 (1).u32 (0xFFFFFFFF).u32 (2);
    current.u32 (4).u32 (4).u32 (0).u32 (64).u32 (64).bytes (64, 'a');
    current.u32 (2).u32 (2).u32 (0).u32 (16).u32 (16).bytes (16, 'b');
    const auto texture = current.parse ();
    REQUIRE (texture->format == TextureFormat_ARGB8888);
    REQUIRE (texture->textureWidth == 4);
    REQUIRE (texture->width == 3); // the picture is smaller than the texture that holds it
    REQUIRE (texture->depth == 1);
    REQUIRE (texture->images.at (0).size () == 2);
    REQUIRE (texture->images.at (0)[1]->width == 2);
    REQUIRE (texture->images.at (0)[1]->uncompressedData[0] == 'b');

    // the old container: no block names, no last header field, one image, no compression fields
    TexBytes legacy;
    legacy.tag ("TEXV0004").u32 (9).u32 (0).u32 (2).u32 (2).u32 (2).u32 (2);
    legacy.u32 (1).u32 (2).u32 (2).u32 (4).bytes (4, 'c');
    const auto old = legacy.parse ();
    REQUIRE (old->legacy);
    REQUIRE (old->format == TextureFormat_R8);
    REQUIRE (old->imageCount == 1);
    REQUIRE (old->images.at (0).front ()->uncompressedSize == 4);

    // a volume: the header and every mip carry a depth, and the picture size is one slice
    TexBytes volume;
    volume.tag ("TEXV0005").tag ("TEXI0001").u32 (0).u32 (2 | 64).u32 (2).u32 (2).u32 (8).u32 (2).u32 (4).u32 (0);
    volume.tag ("TEXB0003").u32 (1).u32 (0xFFFFFFFF).u32 (1);
    volume.u32 (2).u32 (2).u32 (4).u32 (0).u32 (64).u32 (64).bytes (64, 'd');
    const auto cube = volume.parse ();
    REQUIRE (cube->depth == 4);
    REQUIRE (cube->width == 2);
    REQUIRE (cube->images.at (0).front ()->depth == 4);

    // unknown flag bits do not make a texture unusable; absurd sizes do
    TexBytes flags;
    flags.tag ("TEXV0005").tag ("TEXI0001").u32 (0).u32 (0x10 | 0x100000).u32 (1).u32 (1).u32 (1).u32 (1).u32 (0);
    flags.tag ("TEXB0001").u32 (1).u32 (1).u32 (1).u32 (1).u32 (4).bytes (4, 'e');
    REQUIRE (flags.parse ()->flags == (0x10 | 0x100000));

    TexBytes huge;
    huge.tag ("TEXV0005").tag ("TEXI0001").u32 (0).u32 (0).u32 (1).u32 (1).u32 (1).u32 (1).u32 (0);
    huge.tag ("TEXB0001").u32 (1).u32 (1).u32 (100000).u32 (1).u32 (4).bytes (4, 'f');
    REQUIRE_THROWS (huge.parse ());
}

TEST_CASE ("Every texture format has an upload description") {
    using namespace WallpaperEngine::Data::Assets;
    using WallpaperEngine::Render::CTexture;

    REQUIRE (CTexture::uploadFormat (TextureFormat_RGB888).bytesPerPixel == 3);
    REQUIRE (CTexture::uploadFormat (TextureFormat_RGB565).bytesPerPixel == 2);
    REQUIRE (CTexture::uploadFormat (TextureFormat_RG1616f).bytesPerPixel == 4);
    REQUIRE (CTexture::uploadFormat (TextureFormat_RGBA16161616f).bytesPerPixel == 8);
    REQUIRE (CTexture::uploadFormat (TextureFormat_RGBa1010102).bytesPerPixel == 4);
    for (const auto format : { TextureFormat_DXT1, TextureFormat_DXT3, TextureFormat_DXT5, TextureFormat_BC7 }) {
	REQUIRE (CTexture::uploadFormat (format).compressed);
    }
    REQUIRE_FALSE (CTexture::uploadFormat (TextureFormat_R16f).compressed);
}

TEST_CASE ("Effect conditions compare instance options, missing ones counting as 0") {
    using namespace WallpaperEngine::Data::Model;
    using WallpaperEngine::Data::JSON::JSON;
    using WallpaperEngine::Data::Parsers::EffectParser;

    const auto conditions = EffectParser::parseConditions (
	JSON::parse (
	    R"([{"LIGHTING": 1}, {"QUALITY": {"value": 2, "op": "ge"}, "MASK": {"value": 1, "op": "lt"}}, "ignored", {"NOTE": "text"}])"
	)
    );
    REQUIRE (conditions.size () == 3); // the text value cannot fail, so it is not kept

    REQUIRE (conditionsHold (conditions, { { "LIGHTING", 1 }, { "QUALITY", 3 } })); // MASK missing = 0 < 1
    REQUIRE_FALSE (conditionsHold (conditions, { { "LIGHTING", 1 }, { "QUALITY", 1 } }));
    REQUIRE_FALSE (conditionsHold (conditions, { { "QUALITY", 2 } })); // LIGHTING missing = 0, wanted 1
    REQUIRE_FALSE (conditionsHold (conditions, { { "LIGHTING", 1 }, { "QUALITY", 2 }, { "MASK", 1 } }));

    // no list at all, or something that is not a list, always holds
    REQUIRE (conditionsHold (EffectParser::parseConditions (JSON::parse ("{}")), {}));
    REQUIRE (conditionsHold ({}, {}));
}

TEST_CASE ("Effect targets take their size from the layer, fixed sizes, fit and scale") {
    using WallpaperEngine::Data::Model::FBO;
    using WallpaperEngine::Render::FBOProvider;
    const glm::vec2 layer = { 1920.0f, 1080.0f };

    FBO plain { .name = "a", .format = "rgba8888", .scale = 1.0f, .unique = false };
    REQUIRE (FBOProvider::targetSize (plain, layer) == glm::ivec2 (1920, 1080));

    FBO quarter { .name = "b", .format = "rgba8888", .scale = 4.0f, .unique = false };
    REQUIRE (FBOProvider::targetSize (quarter, layer) == glm::ivec2 (480, 270));

    // fit: the longer side becomes 512, the other keeps the aspect ratio (cut to a whole number)
    FBO fitted { .name = "c", .format = "rgba8888", .scale = 1.0f, .unique = false };
    fitted.fit = 512;
    REQUIRE (FBOProvider::targetSize (fitted, layer) == glm::ivec2 (512, 288));
    REQUIRE (FBOProvider::targetSize (fitted, { 600.0f, 1200.0f }) == glm::ivec2 (256, 512));
    // a layer smaller than the fit is not enlarged
    REQUIRE (FBOProvider::targetSize (fitted, { 200.0f, 100.0f }) == glm::ivec2 (200, 100));

    // fixed sizes win over the layer's; nothing is ever smaller than 2 x 2
    FBO fixed { .name = "d", .format = "r8", .scale = 1.0f, .unique = false };
    fixed.width = 256;
    fixed.height = 256;
    REQUIRE (FBOProvider::targetSize (fixed, layer) == glm::ivec2 (256, 256));
    FBO tiny { .name = "e", .format = "r8", .scale = 8.0f, .unique = false };
    REQUIRE (FBOProvider::targetSize (tiny, { 4.0f, 4.0f }) == glm::ivec2 (2, 2));

    using namespace WallpaperEngine::Data::Assets;
    REQUIRE (FBOProvider::targetFormat ("rg1616f") == TextureFormat_RG1616f);
    REQUIRE (FBOProvider::targetFormat ("rgba_backbuffer") == TextureFormat_ARGB8888);
    REQUIRE (FBOProvider::targetFormat ("something new") == TextureFormat_ARGB8888);
}

TEST_CASE ("Colour options follow the engine's colour correction maths") {
    using WallpaperEngine::Render::DisplayOptions;
    DisplayOptions options;
    REQUIRE (options.colourNeutral ());
    REQUIRE (options.colourParams () == glm::vec4 (1.0f, 1.0f, 1.0f, 0.0f));

    // HSV round trip
    const glm::vec3 colour (0.2f, 0.6f, 0.9f);
    const glm::vec3 back = DisplayOptions::hsvToRgb (DisplayOptions::rgbToHsv (colour));
    REQUIRE (back.r == Catch::Approx (colour.r).margin (1e-5));
    REQUIRE (back.g == Catch::Approx (colour.g).margin (1e-5));
    REQUIRE (back.b == Catch::Approx (colour.b).margin (1e-5));

    // saturation 0: every channel becomes the HSV value (the largest channel)
    options.saturation = 0.0f;
    glm::vec3 out = options.applyColour (colour);
    REQUIRE (out.r == Catch::Approx (0.9f));
    REQUIRE (out.g == Catch::Approx (0.9f));
    REQUIRE (out.b == Catch::Approx (0.9f));

    // contrast 0 is mid grey, brightness scales the value
    options = DisplayOptions ();
    options.contrast = 0.0f;
    options.brightness = 75.0f;
    out = options.applyColour (colour);
    REQUIRE (out.r == Catch::Approx (0.75f));
    REQUIRE (out.b == Catch::Approx (0.75f));

    // hue 0 and 100 are half a turn either way: red becomes cyan
    options = DisplayOptions ();
    options.hue = 100.0f;
    out = options.applyColour (glm::vec3 (1.0f, 0.0f, 0.0f));
    REQUIRE (out.r == Catch::Approx (0.0f).margin (1e-5));
    REQUIRE (out.g == Catch::Approx (1.0f));
    REQUIRE (out.b == Catch::Approx (1.0f));
    // a sixth of a turn: red becomes yellow
    options.hue = 50.0f + 100.0f / 6.0f;
    out = options.applyColour (glm::vec3 (1.0f, 0.0f, 0.0f));
    REQUIRE (out.r == Catch::Approx (1.0f));
    REQUIRE (out.g == Catch::Approx (1.0f).margin (1e-4));
    REQUIRE (out.b == Catch::Approx (0.0f).margin (1e-5));
}

TEST_CASE ("A volume is read like a clamped, linearly filtered texture") {
    // 2 x 2 x 2: red rises along x, green along y, blue along z
    std::vector<float> data;
    for (int z = 0; z < 2; z++) {
	for (int y = 0; y < 2; y++) {
	    for (int x = 0; x < 2; x++) {
		data.insert (data.end (), { static_cast<float> (x), static_cast<float> (y), static_cast<float> (z) });
	    }
	}
    }
    const glm::ivec3 size (2);
    using WallpaperEngine::Render::sampleVolume;
    // texel centres are at 0.25 and 0.75
    glm::vec3 out = sampleVolume (data.data (), size, glm::vec3 (0.25f, 0.75f, 0.5f));
    REQUIRE (out.r == Catch::Approx (0.0f));
    REQUIRE (out.g == Catch::Approx (1.0f));
    REQUIRE (out.b == Catch::Approx (0.5f));
    // outside the centres the edge texel is kept
    out = sampleVolume (data.data (), size, glm::vec3 (0.0f, 1.0f, 2.0f));
    REQUIRE (out.r == Catch::Approx (0.0f));
    REQUIRE (out.g == Catch::Approx (1.0f));
    REQUIRE (out.b == Catch::Approx (1.0f));
}

TEST_CASE ("Lenient JSON: comments and trailing commas are dropped") {
    using WallpaperEngine::Data::Utils::lenientJson;
    const std::string text
	= "{\n  // a comment\n  \"a\": [1, 2, ], /* block */\n  \"b\": \"x // not a comment, }\",\n}";
    const auto json = nlohmann::json::parse (lenientJson (text));
    REQUIRE (json["a"].size () == 2);
    REQUIRE (json["b"] == "x // not a comment, }");
    // the line count is kept
    REQUIRE (std::ranges::count (lenientJson (text), '\n') == std::ranges::count (text, '\n'));
}

TEST_CASE ("UTF-8 is decoded to code points, bad bytes become U+FFFD") {
    using WallpaperEngine::Render::Typography::decodeUtf8;
    REQUIRE (decodeUtf8 ("a\xC3\xBC\xE2\x82\xAC\xF0\x9F\x98\x80") == U"a\u00FC\u20AC\U0001F600");
    REQUIRE (decodeUtf8 ("a\xFFz") == U"a\uFFFDz");
    // cut off in the middle of a character, and an overlong form
    REQUIRE (decodeUtf8 ("\xE2\x82") == U"\uFFFD\uFFFD");
    REQUIRE (decodeUtf8 ("\xC0\xAF") == U"\uFFFD\uFFFD");
    REQUIRE (decodeUtf8 ("").empty ());
}

TEST_CASE ("System font names map to their Windows families") {
    using WallpaperEngine::Render::Typography::FontSet;
    REQUIRE (FontSet::systemFamily ("systemfont_arial") == "Arial");
    REQUIRE (FontSet::systemFamily ("systemfont_segoe") == "Segoe UI");
    REQUIRE (FontSet::systemFamily ("fonts/own.ttf").empty ());
}

TEST_CASE ("Text layout: rows, wrapping, limits and pivots") {
    using namespace WallpaperEngine::Render::Typography;
    FontSet fonts ("systemfont_arial", 10.0f, nullptr);
    if (!fonts.valid ()) {
	SKIP ("no system font available");
    }
    // 10 pt at 300 dpi
    REQUIRE (fonts.pixelSize () == Catch::Approx (10.0f * 300.0f / 72.0f).margin (1.0));

    LayoutOptions options;
    const Layout one = layoutText (fonts, U"Hello world", options);
    REQUIRE (one.rows == 1);
    REQUIRE (!one.glyphs.empty ());
    REQUIRE (one.rowAdvance == fonts.lineHeight ());
    // centred: no horizontal pivot; the middle between ascender and baseline sits on the origin
    REQUIRE (one.pivot.x == 0.0f);
    REQUIRE (one.pivot.y == Catch::Approx ((one.bounds.y + one.bounds.w) * 0.5f - fonts.ascender () * 0.5f));

    // explicit lines; extra line height
    options.spacing = { 0.0f, 7.0f };
    const Layout three = layoutText (fonts, U"a\nbb\r\nccc", options);
    REQUIRE (three.rows == 3);
    REQUIRE (three.rowAdvance == fonts.lineHeight () + 7.0f);
    REQUIRE (three.rowWidths[0] < three.rowWidths[1]);
    REQUIRE (three.rowWidths[1] < three.rowWidths[2]);
    options.spacing = glm::vec2 (0.0f);

    // extra advance per glyph
    LayoutOptions spaced;
    spaced.spacing = { 5.0f, 0.0f };
    REQUIRE (
	layoutText (fonts, U"abc", spaced).rowWidths[0] == layoutText (fonts, U"abc", options).rowWidths[0] + 15.0f
    );

    // left and right: the box starts or ends at the origin
    options.horizontalAlign = 0;
    Layout aligned = layoutText (fonts, U"Hello", options);
    REQUIRE (aligned.pivot.x == aligned.size ().x * 0.5f);
    options.horizontalAlign = 2;
    aligned = layoutText (fonts, U"Hello", options);
    REQUIRE (aligned.pivot.x == -aligned.size ().x * 0.5f);
    // top: the ascender line sits on the origin; bottom: the descender of the last row
    options.verticalAlign = 2;
    aligned = layoutText (fonts, U"Hello\nyou", options);
    REQUIRE (aligned.pivot.y == Catch::Approx ((aligned.bounds.y + aligned.bounds.w) * 0.5f - fonts.ascender ()));
    options.verticalAlign = 0;
    aligned = layoutText (fonts, U"Hello\nyou", options);
    REQUIRE (
	aligned.pivot.y
	== Catch::Approx ((aligned.bounds.y + aligned.bounds.w) * 0.5f - (fonts.descender () - aligned.rowAdvance))
    );

    // wrapping: no row is wider than the limit, words stay whole
    LayoutOptions wrap;
    const float full = layoutText (fonts, U"one two three four five six", wrap).rowWidths[0];
    wrap.maxWidth = full * 0.4f;
    const Layout wrapped = layoutText (fonts, U"one two three four five six", wrap);
    REQUIRE (wrapped.rows >= 3);
    for (const float width : wrapped.rowWidths) {
	REQUIRE (width <= wrap.maxWidth + 1.0f);
    }
    // a word longer than the limit is split rather than lost
    wrap.maxWidth = layoutText (fonts, U"abc", wrap).rowWidths[0];
    wrap.maxWidth += 1.0f;
    REQUIRE (layoutText (fonts, U"abcabcabc", wrap).rows >= 3);

    // row limit, with and without the ellipsis
    LayoutOptions limit;
    limit.maxRows = 2;
    const Layout cut = layoutText (fonts, U"a\nb\nc\nd", limit);
    REQUIRE (cut.rows == 2);
    limit.ellipsis = true;
    const Layout dotted = layoutText (fonts, U"a\nb\nc\nd", limit);
    REQUIRE (dotted.rows == 2);
    REQUIRE (dotted.rowWidths[1] > cut.rowWidths[1]);
    // nothing was cut: no ellipsis
    REQUIRE (layoutText (fonts, U"a\nb", limit).rowWidths[1] == cut.rowWidths[1]);

    // empty text and spaces draw nothing
    REQUIRE (layoutText (fonts, U"", options).glyphs.empty ());
    REQUIRE (layoutText (fonts, U"   ", options).glyphs.empty ());

    // the picture has the size of the ink box
    const Bitmap bitmap = rasterize (fonts, one, 8192);
    REQUIRE (bitmap.width == static_cast<int> (one.size ().x));
    REQUIRE (bitmap.height == static_cast<int> (one.size ().y));
    REQUIRE (std::ranges::any_of (bitmap.rgba, [] (const uint8_t value) { return value != 255 && value != 0; }));
}

TEST_CASE ("Glyph distance fields: multi-channel, outline at the middle value, margin of half the range") {
    using namespace WallpaperEngine::Render::Typography;
    FontSet fonts ("systemfont_arial", 10.0f, nullptr);
    if (!fonts.valid ()) {
	SKIP ("no system font available");
    }
    const Layout layout = layoutText (fonts, U"H", LayoutOptions ());
    REQUIRE (layout.glyphs.size () == 1);
    const float advanceBefore = layoutText (fonts, U"HHHH", LayoutOptions ()).rowWidths[0];

    const auto field = fonts.distanceGlyph (layout.glyphs[0].face, layout.glyphs[0].glyph, 32, 24);
    REQUIRE (field.has_value ());
    // 12 pixels of margin on every side of the ink
    REQUIRE (field->width > 24);
    REQUIRE (field->height > 24);
    REQUIRE (field->values.size () == static_cast<size_t> (field->width) * field->height * 3);
    const auto median = [&field] (const int x, const int y) {
	const uint8_t* p = &field->values[(static_cast<size_t> (y) * field->width + x) * 3];
	return std::max (std::min (p[0], p[1]), std::min (std::max (p[0], p[1]), p[2]));
    };
    // far outside in the corner
    REQUIRE (median (0, 0) < 20);
    // a row a little below the top of the ink crosses the left stem of the H just after the margin
    const int y = 12 + 4;
    int crossing = -1;
    for (int x = 1; x < field->width; x++) {
	if (median (x - 1, y) < 128 && median (x, y) >= 128) {
	    crossing = x;
	    break;
	}
    }
    REQUIRE (crossing >= 11);
    REQUIRE (crossing <= 15);
    REQUIRE (field->left < 0.0f);

    // the layout size is untouched by making the field
    REQUIRE (layoutText (fonts, U"HHHH", LayoutOptions ()).rowWidths[0] == advanceBefore);
}

TEST_CASE ("Particle random numbers: Mersenne Twister, top 24 bits of a draw") {
    std::mt19937 engine (5489u);
    std::mt19937 reference (5489u);
    // the first draw of the standard seed
    const uint32_t first = reference ();
    REQUIRE (first == 3499211612u);
    const float unit = WallpaperEngine::Maths::randomUnit (engine);
    REQUIRE (unit == static_cast<float> (first >> 8) / 16777216.0f);
    REQUIRE (unit >= 0.0f);
    REQUIRE (unit < 1.0f);
    // a range is min + (max - min) * u, one draw each
    const uint32_t second = reference ();
    REQUIRE (
	WallpaperEngine::Maths::randomFloat (engine, 2.0f, 6.0f)
	== 2.0f + 4.0f * (static_cast<float> (second >> 8) / 16777216.0f)
    );
    // reversed bounds are not swapped: the value still lies between them
    const float reversed = WallpaperEngine::Maths::randomFloat (engine, 5.0f, 1.0f);
    REQUIRE (reversed <= 5.0f);
    REQUIRE (reversed >= 1.0f);
}

TEST_CASE ("Audio spectrum: transform sizes, band map and treble weight follow the engine") {
    using WallpaperEngine::Audio::SpectrumAnalyser;
    const SpectrumAnalyser cd (44100);
    REQUIRE (cd.size () == 1920);
    REQUIRE (cd.hop () == 1280);
    const SpectrumAnalyser dat (48000);
    REQUIRE (dat.size () == 2089);
    REQUIRE (dat.hop () == 1392);

    // the lowest bands get a bin each, then the bands widen by the fourth root of the place
    for (int bin = 1; bin <= 29; bin++) {
	REQUIRE (cd.bandOf (bin) == bin - 1);
    }
    REQUIRE (cd.bandOf (30) == 29);
    REQUIRE (cd.bandOf (31) == 29);
    REQUIRE (cd.bandOf (32) == 30);
    REQUIRE (cd.bandOf (36) == 30);
    REQUIRE (cd.bandOf (37) == 31);
    REQUIRE (cd.bandOf (99) == 40);
    REQUIRE (cd.bandOf (108) == 40);
    REQUIRE (cd.bandOf (600) == 62);
    REQUIRE (cd.bandOf (601) == 63);
    REQUIRE (cd.bandOf (639) == 63);

    REQUIRE (SpectrumAnalyser::tilt (1) == Catch::Approx (0.002f).margin (0.0005f));
    REQUIRE (SpectrumAnalyser::tilt (320) == Catch::Approx (0.5f).margin (0.005f));
    REQUIRE (SpectrumAnalyser::tilt (639) == Catch::Approx (1.0f).margin (0.001f));
}

TEST_CASE ("Audio spectrum: a tone lands in its band at the level the formula gives") {
    using WallpaperEngine::Audio::SpectrumAnalyser;
    for (const unsigned rate : { 44100u, 48000u }) {
	const SpectrumAnalyser analyser (rate);
	// a tone in the middle of bin 100: band 40
	const double frequency = 100.0 * rate / analyser.size ();
	std::vector<float> samples (analyser.hop ());
	for (size_t n = 0; n < samples.size (); n++) {
	    samples[n] = 0.5f * static_cast<float> (std::sin (2.0 * 3.14159265358979 * frequency * n / rate));
	}
	float bands[64];
	analyser.analyse (samples.data (), 1.0f, bands);

	const int loudest = static_cast<int> (std::max_element (bands, bands + 64) - bands);
	REQUIRE (loudest == 40);
	// amplitude 0.5 over `hop` samples gives 127 * 0.5 * hop / 2 at the bin, times the root
	// of the treble weight and the output scale
	const float expected = 127.0f * 0.5f * analyser.hop () / 2.0f * std::sqrt (SpectrumAnalyser::tilt (100))
	    * 0.001f * (640.0f / (analyser.size () * 0.5f));
	REQUIRE (bands[40] == Catch::Approx (expected).epsilon (0.02));
	// far from the tone there is next to nothing
	REQUIRE (bands[5] < expected * 0.02f);
	REQUIRE (bands[63] < expected * 0.02f);

	// silence is silence
	std::fill (samples.begin (), samples.end (), 0.0f);
	analyser.analyse (samples.data (), 1.0f, bands);
	REQUIRE (*std::max_element (bands, bands + 64) < 1e-6f);
    }
}

TEST_CASE ("Audio spectrum: speaker output is levelled to about 1 and smoothed, a microphone is not") {
    WallpaperEngine::Audio::SpectrumLevels levels;
    float raw[128] = {};
    // loud in the first group of the left channel, a tenth of that in the second
    raw[2] = 30.0f;
    raw[9] = 3.0f;
    const float dt = 1.0f / 30.0f;
    for (int frame = 0; frame < 30 * 60; frame++) {
	levels.step (raw, dt, false);
    }
    // the loud group follows its own peak; the quiet one is levelled by a third of the loudest
    REQUIRE (levels.bands64[2] == Catch::Approx (1.0f).margin (0.01f));
    REQUIRE (levels.bands64[9] == Catch::Approx (3.0f / (0.333f * 30.0f)).margin (0.01f));
    REQUIRE (levels.bands64[64 + 2] == Catch::Approx (0.0f).margin (0.001f));
    // the mean of both channels, and the merged arrays keep the louder of each pair
    REQUIRE (levels.bands64[128 + 2] == Catch::Approx (0.5f).margin (0.01f));
    REQUIRE (levels.bands32[1] == Catch::Approx (levels.bands64[2]));
    REQUIRE (levels.bands16[0] == Catch::Approx (levels.bands64[2]));
    REQUIRE (levels.bands16[2] == Catch::Approx (levels.bands64[9]));

    // a change is followed at a limited speed: at most dt * 40 per frame
    raw[2] = 0.0f;
    raw[9] = 0.0f;
    raw[20] = 30.0f;
    const float before = levels.bands64[2];
    levels.step (raw, dt, false);
    REQUIRE (before - levels.bands64[2] > 0.0f);
    REQUIRE (before - levels.bands64[2] <= dt * 40.0f + 1e-5f);

    // silence clears everything at once
    std::fill (std::begin (raw), std::end (raw), 0.0f);
    levels.step (raw, dt, false);
    REQUIRE (*std::max_element (levels.bands64.begin (), levels.bands64.end ()) == 0.0f);

    // a microphone's values pass as they are
    raw[5] = 12.0f;
    levels.step (raw, dt, true);
    REQUIRE (levels.bands64[5] == Catch::Approx (12.0f));
}

TEST_CASE ("A shape layer is a square as tall as the scene") {
    using WallpaperEngine::Data::Parsers::ObjectParser;
    REQUIRE (ObjectParser::shapeSide (2160) == 2160);
    REQUIRE (ObjectParser::shapeSide (256) == 256);
    // automatic and perspective scenes have no height when layers are read
    REQUIRE (ObjectParser::shapeSide (0) == 512);
}

TEST_CASE ("Particle 1-D noise is zero on whole numbers and follows the permutation's gradients") {
    using WallpaperEngine::Render::Utils::noise1;
    for (int i = -3; i < 300; i++) {
	REQUIRE (noise1 (static_cast<float> (i)) == Catch::Approx (0.0f).margin (1e-6));
    }
    // between 0 and 1: table entries 151 (0x97: gradient 7 + 1, sign bit clear) and 160 (0xa0: 0 + 1)
    const auto falloff = [] (const float x) { return std::pow (1.0f - x * x, 4.0f); };
    for (const float f : { 0.1f, 0.35f, 0.5f, 0.8f }) {
	const float expected = 0.395f * (8.0f * f * falloff (f) + 1.0f * (f - 1.0f) * falloff (f - 1.0f));
	REQUIRE (noise1 (f) == Catch::Approx (expected).epsilon (1e-5));
    }
    // bounded
    for (float t = -10.0f; t < 10.0f; t += 0.037f) {
	REQUIRE (std::abs (noise1 (t)) < 2.0f);
    }
}

TEST_CASE ("Fragment inputs a shader writes get a writable copy") {
    using WallpaperEngine::Render::Shaders::ShaderUnit;
    const std::string source = "varying vec2 v_TexCoord;\nvarying vec4 v_Color;\n"
			       "void main() {\n\tv_TexCoord = v_TexCoord.yx;\n\tv_TexCoord.y += 1.0;\n"
			       "\tif (v_Color.a <= 0.5 && v_Color.r == 1.0) discard;\n"
			       "\tgl_FragColor = texSample2D(g_Texture0, v_TexCoord) * v_Color;\n}\n";
    const std::string out = ShaderUnit::applyWritableFragmentInputs (source);

    // the input keeps its name, so it still links to the vertex shader
    REQUIRE (out.find ("varying vec2 v_TexCoord; vec2 v_TexCoord__rw;") != std::string::npos);
    REQUIRE (out.find ("void main() { v_TexCoord__rw = v_TexCoord;") != std::string::npos);
    REQUIRE (out.find ("v_TexCoord__rw = v_TexCoord__rw.yx;") != std::string::npos);
    REQUIRE (out.find ("v_TexCoord__rw.y += 1.0;") != std::string::npos);
    REQUIRE (out.find ("texSample2D(g_Texture0, v_TexCoord__rw)") != std::string::npos);
    // only read (compared, not assigned): left alone
    REQUIRE (out.find ("v_Color__rw") == std::string::npos);
    // nothing written: nothing changes
    const std::string untouched = "varying vec2 v_TexCoord;\nvoid main() { gl_FragColor = vec4(v_TexCoord, 0, 1); }\n";
    REQUIRE (ShaderUnit::applyWritableFragmentInputs (untouched) == untouched);
}

TEST_CASE ("Scenes are drawn at the size the screens show them") {
    using WallpaperEngine::Render::CWallpaper;
    const glm::ivec2 ultrawide { 7680, 2160 };
    const glm::ivec4 screen { 0, 0, 1920, 1080 };

    // cover: the middle half of the width fills the screen, so half a pixel per scene unit
    REQUIRE (CWallpaper::shownScale (ultrawide, screen, 0.25f, 0.75f, 1.0f, 0.0f) == Catch::Approx (0.5f));
    // fit: the whole width in 1920 pixels, bars above and below
    REQUIRE (CWallpaper::shownScale (ultrawide, screen, 0.0f, 1.0f, 1.5f, -0.5f) == Catch::Approx (0.25f));
    // stretch: sharp along the side that is squeezed least
    REQUIRE (CWallpaper::shownScale (ultrawide, screen, 0.0f, 1.0f, 1.0f, 0.0f) == Catch::Approx (0.5f));
    // a flipped picture shows the same amount
    REQUIRE (CWallpaper::shownScale (ultrawide, screen, 0.75f, 0.25f, 0.0f, 1.0f) == Catch::Approx (0.5f));
    // one screen of a span across two shows its slice
    REQUIRE (CWallpaper::shownScale ({ 3840, 1080 }, screen, 0.0f, 0.5f, 1.0f, 0.0f) == Catch::Approx (1.0f));
    // a small scene on a 4K screen is drawn bigger
    REQUIRE (
	CWallpaper::shownScale ({ 1920, 1080 }, { 0, 0, 3840, 2160 }, 0.0f, 1.0f, 1.0f, 0.0f) == Catch::Approx (2.0f)
    );
    // nothing shown (a hidden or zero-sized output) asks for nothing
    REQUIRE (CWallpaper::shownScale (ultrawide, { 0, 0, 0, 0 }, 0.0f, 1.0f, 1.0f, 0.0f) == 0.0f);
    REQUIRE (CWallpaper::shownScale (ultrawide, screen, 0.5f, 0.5f, 1.0f, 0.0f) == 0.0f);

    REQUIRE (CWallpaper::renderSizeFor (ultrawide, 0.5f, 16384) == glm::uvec2 (3840, 1080));
    REQUIRE (CWallpaper::renderSizeFor ({ 1920, 1080 }, 2.0f, 16384) == glm::uvec2 (3840, 2160));
    // what the GPU cannot hold is drawn as big as it can, in the scene's shape
    REQUIRE (CWallpaper::renderSizeFor ({ 1920, 1080 }, 4.0f, 4096) == glm::uvec2 (4096, 2304));
    // never smaller than the eighth-size glow targets can follow
    REQUIRE (CWallpaper::renderSizeFor ({ 1920, 1080 }, 0.001f, 16384) == glm::uvec2 (8, 8));
}

TEST_CASE ("A monitor counts as covered by tiled, maximised or fullscreen windows on a workspace it shows") {
    using WallpaperEngine::Render::Drivers::Detectors::HyprlandWindowDetector;
    const auto monitors = nlohmann::json::parse (R"([
	{ "name": "DP-1", "activeWorkspace": { "id": 1 }, "specialWorkspace": { "id": 0 } },
	{ "name": "DP-2", "activeWorkspace": { "id": 2 }, "specialWorkspace": { "id": -98 } },
	{ "name": "HDMI-A-1", "activeWorkspace": { "id": 3 }, "specialWorkspace": { "id": 0 } },
	{ "name": "HDMI-A-2", "activeWorkspace": { "id": 4 }, "specialWorkspace": { "id": 0 }, "disabled": true }
    ])");
    const auto window = [] (int workspace, bool floating, nlohmann::json fullscreen) {
	return nlohmann::json {
	    { "workspace", { { "id", workspace } } },
	    { "floating", floating },
	    { "fullscreen", fullscreen },
	    { "mapped", true },
	    { "hidden", false },
	};
    };

    // nothing open
    REQUIRE (HyprlandWindowDetector::coveredOutputs (monitors, nlohmann::json::array ()).empty ());
    // a tiled window on DP-1's workspace; one on a workspace no monitor shows does not count
    REQUIRE (
	HyprlandWindowDetector::coveredOutputs (
	    monitors, nlohmann::json::array ({ window (1, false, 0), window (7, false, 0) })
	)
	== std::set<std::string> { "DP-1" }
    );
    // floating windows leave the wallpaper playing unless maximised (1) or fullscreen (2, or true)
    REQUIRE (
	HyprlandWindowDetector::coveredOutputs (monitors, nlohmann::json::array ({ window (3, true, 0) })).empty ()
    );
    REQUIRE (
	HyprlandWindowDetector::coveredOutputs (monitors, nlohmann::json::array ({ window (3, true, 1) }))
	== std::set<std::string> { "HDMI-A-1" }
    );
    REQUIRE (
	HyprlandWindowDetector::coveredOutputs (monitors, nlohmann::json::array ({ window (3, true, true) }))
	== std::set<std::string> { "HDMI-A-1" }
    );
    // the special workspace shown over DP-2 counts for DP-2
    REQUIRE (
	HyprlandWindowDetector::coveredOutputs (monitors, nlohmann::json::array ({ window (-98, false, 0) }))
	== std::set<std::string> { "DP-2" }
    );
    // disabled monitors, hidden and unmapped windows do not count
    auto hidden = window (1, false, 0);
    hidden["hidden"] = true;
    auto unmapped = window (1, false, 0);
    unmapped["mapped"] = false;
    REQUIRE (HyprlandWindowDetector::coveredOutputs (monitors, { window (4, false, 0), hidden, unmapped }).empty ());
}

TEST_CASE ("Playback rules follow Wallpaper Engine's precedence") {
    using namespace WallpaperEngine::Application::PlaybackRules;
    Settings settings;
    Inputs inputs;
    inputs.screens = { "A", "B" };
    const std::set<std::string> both { "A", "B" };

    SECTION ("defaults: a maximised window pauses its screen only") {
	inputs.maximized = { "A" };
	const auto outcome = evaluate (settings, inputs);
	REQUIRE (outcome.paused == std::set<std::string> { "A" });
	REQUIRE_FALSE (outcome.mute);
	REQUIRE_FALSE (outcome.stop);
	REQUIRE_FALSE (outcome.pausesEverything (inputs.screens));
    }
    SECTION ("in span and duplicate layouts a covered screen pauses only when every screen is covered") {
	inputs.sharedLayout = true;
	inputs.maximized = { "A" };
	REQUIRE (evaluate (settings, inputs).paused.empty ());
	// a fullscreen window counts as maximised there
	inputs.fullscreen = { "B" };
	REQUIRE (evaluate (settings, inputs).paused == both);
    }
    SECTION ("in independent layouts a fullscreen window is not counted as maximised") {
	settings.maximized = Action::Stop;
	settings.fullscreen = Action::Run;
	inputs.fullscreen = { "A" };
	REQUIRE_FALSE (evaluate (settings, inputs).stop);
    }
    SECTION ("pauseall pauses every screen") {
	settings.maximized = Action::PauseAll;
	inputs.maximized = { "B" };
	REQUIRE (evaluate (settings, inputs).pausesEverything (inputs.screens));
    }
    SECTION ("focus ignores stop, and pause in shared layouts pauses everything") {
	inputs.focused = { "A" };
	settings.focus = Action::Stop;
	REQUIRE_FALSE (evaluate (settings, inputs).stop);
	settings.focus = Action::Pause;
	REQUIRE (evaluate (settings, inputs).paused == std::set<std::string> { "A" });
	inputs.sharedLayout = true;
	REQUIRE (evaluate (settings, inputs).paused == both);
    }
    SECTION ("other audio: mute, or pause everything; never stop") {
	inputs.audioPlaying = true;
	settings.audio = Action::Mute;
	REQUIRE (evaluate (settings, inputs).mute);
	settings.audio = Action::Pause;
	REQUIRE (evaluate (settings, inputs).paused == both);
	settings.audio = Action::Stop;
	REQUIRE_FALSE (evaluate (settings, inputs).stop);
    }
    SECTION ("battery: stop, or pause everything; mute is ignored") {
	inputs.onBattery = true;
	settings.onBattery = Action::Mute;
	REQUIRE_FALSE (evaluate (settings, inputs).mute);
	settings.onBattery = Action::Stop;
	REQUIRE (evaluate (settings, inputs).stop);
	settings.onBattery = Action::Pause;
	REQUIRE (evaluate (settings, inputs).paused == both);
    }
    SECTION ("application rules only add restrictions, on the program's own screens") {
	settings.maximized = Action::Run;
	inputs.maximized = { "A" };
	settings.appRules.push_back (*parseAppRule ("Game.EXE", "maximized", "pause", ""));
	settings.appRules.push_back (*parseAppRule ("obs", "running", "mute", ""));
	settings.appRules.push_back (*parseAppRule ("steam", "focused", "loadwallpaper", "/w/1"));
	inputs.apps["game"].maximized = { "B" };
	inputs.apps["obs"];
	const auto outcome = evaluate (settings, inputs);
	REQUIRE (outcome.paused == std::set<std::string> { "B" });
	REQUIRE (outcome.mute);
	REQUIRE_FALSE (outcome.load);
	inputs.apps["steam"].focused = { "A" };
	REQUIRE (evaluate (settings, inputs).load->file == "/w/1");
    }
    SECTION ("rules that cannot load anything are skipped") {
	REQUIRE_FALSE (parseAppRule ("x", "focused", "loadprofile", ""));
	REQUIRE_FALSE (parseAppRule ("", "focused", "pause", ""));
	REQUIRE (parseAppRule ("C:\\Games\\Foo.exe", "bogus", "pause", "")->executable == "foo");
	REQUIRE (parseAppRule ("x", "bogus", "pause", "")->condition == Condition::Running);
    }
}

TEST_CASE ("Battery power is a mains supply that is offline") {
    namespace SystemState = WallpaperEngine::Application::SystemState;
    const auto root = std::filesystem::temp_directory_path () / ("lwe-power-" + std::to_string (getpid ()));
    std::filesystem::remove_all (root);
    const auto supply = [&root] (const std::string& name, const std::string& type, const std::string& online) {
	std::filesystem::create_directories (root / name);
	std::ofstream (root / name / "type") << type << "\n";
	if (!online.empty ()) {
	    std::ofstream (root / name / "online") << online << "\n";
	}
    };

    // a desktop: no supplies at all
    std::filesystem::create_directories (root);
    REQUIRE_FALSE (SystemState::onBattery (root));
    supply ("BAT0", "Battery", "");
    supply ("AC", "Mains", "1");
    REQUIRE_FALSE (SystemState::onBattery (root));
    supply ("AC", "Mains", "0");
    REQUIRE (SystemState::onBattery (root));
    // a second charger that is plugged in
    supply ("ucsi-source-psy-USBC000:001", "Mains", "1");
    REQUIRE_FALSE (SystemState::onBattery (root));
    std::filesystem::remove_all (root);
}

TEST_CASE ("Hyprland's state gives focus, fullscreen, sleep and the lock screen") {
    using WallpaperEngine::Render::Drivers::Detectors::HyprlandWindowDetector;
    const auto monitors = nlohmann::json::parse (R"([
	{ "name": "DP-1", "activeWorkspace": { "id": 1 }, "specialWorkspace": { "id": 0 }, "dpmsStatus": true,
	  "solitaryBlockedBy": [ "CANDIDATE" ] },
	{ "name": "DP-2", "activeWorkspace": { "id": 2 }, "specialWorkspace": { "id": 0 }, "dpmsStatus": false }
    ])");
    const auto clients = nlohmann::json::parse (R"([
	{ "address": "0x1", "class": "firefox", "pid": 10, "workspace": { "id": 1 }, "floating": false,
	  "fullscreen": 2, "mapped": true, "hidden": false },
	{ "address": "0x2", "class": "mpv", "pid": 11, "workspace": { "id": 2 }, "floating": true,
	  "fullscreen": 0, "mapped": true, "hidden": false }
    ])");

    auto state = HyprlandWindowDetector::parse (monitors, clients, nlohmann::json::parse (R"({ "address": "0x1" })"));
    REQUIRE (state.focused == std::set<std::string> { "DP-1" });
    REQUIRE (state.fullscreen == std::set<std::string> { "DP-1" });
    REQUIRE (state.maximized == std::set<std::string> { "DP-1" });
    REQUIRE (state.asleep == std::set<std::string> { "DP-2" });
    REQUIRE_FALSE (state.locked);
    REQUIRE (state.windows.size () == 2);

    // a fullscreen window that is not focused does not count for the fullscreen rule
    state = HyprlandWindowDetector::parse (monitors, clients, nlohmann::json::object ());
    REQUIRE (state.focused.empty ());
    REQUIRE (state.fullscreen.empty ());

    auto locked = monitors;
    locked[1]["solitaryBlockedBy"] = nlohmann::json::array ({ "LOCK" });
    REQUIRE (HyprlandWindowDetector::parse (locked, clients, nlohmann::json::object ()).locked);
}

TEST_CASE ("Screens split into parts as in Wallpaper Engine's profile") {
    using WallpaperEngine::Render::ScreenLayout::splitScreen;
    const glm::ivec2 size { 3440, 1440 };

    REQUIRE (splitScreen ("DP-1", size, nlohmann::json::object ()).empty ());
    // out-of-range positions are ignored
    REQUIRE (splitScreen ("DP-1", size, { { "DP-1", { { "direction", 0 }, { "position", 1.0 } } } }).empty ());

    // side by side, then the right part one above the other
    const auto parts = splitScreen (
	"DP-1", size,
	{ { "DP-1", { { "direction", 0 }, { "position", 0.5 } } },
	  { "DP-1/R", { { "direction", 1 }, { "position", 0.25 } } } }
    );
    REQUIRE (parts.size () == 3);
    REQUIRE (parts.at ("DP-1/L") == glm::vec4 (0.0f, 0.0f, 0.5f, 1.0f));
    REQUIRE (parts.at ("DP-1/R/L") == glm::vec4 (0.5f, 0.0f, 0.5f, 360.0f / 1440.0f));
    REQUIRE (parts.at ("DP-1/R/R") == glm::vec4 (0.5f, 0.25f, 0.5f, 0.75f));
    // the cut falls on a whole pixel
    const auto third = splitScreen ("A", { 1000, 10 }, { { "A", { { "direction", 0 }, { "position", 0.3333 } } } });
    REQUIRE (third.at ("A/L").z == 333.0f / 1000.0f);
}
