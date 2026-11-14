#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include "WallpaperEngine/Application/Capabilities.h"
#include "WallpaperEngine/Application/Determinism.h"
#include "WallpaperEngine/Audio/Drivers/Recorders/PlaybackRecorder.h"
#include "WallpaperEngine/Render/Shaders/GLSLContext.h"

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
