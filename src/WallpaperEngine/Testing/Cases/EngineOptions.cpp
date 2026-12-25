#include <catch2/catch_test_macros.hpp>

#include "WallpaperEngine/Application/EngineProperties.h"
#include "WallpaperEngine/Application/UserShortcut.h"

using namespace WallpaperEngine::Application;
using Scaling = WallpaperEngine::Render::WallpaperState::TextureUVsScaling;

TEST_CASE ("Wallpaper Engine's own options become a wallpaper's display settings") {
    EngineProperties::Values values;
    REQUIRE_FALSE (EngineProperties::apply ("speed", "2", values));
    REQUIRE_FALSE (EngineProperties::isEngineKey ("speed"));

    // the engine's fit modes
    for (const auto& [value, mode] :
	 std::initializer_list<std::pair<const char*, Scaling>> { { "0", Scaling::ZoomFillUVs },
								  { "1", Scaling::ZoomFitUVs },
								  { "2", Scaling::StretchUVs },
								  { "3", Scaling::FreeUVs },
								  { "4", Scaling::LensUVs } }) {
	REQUIRE (EngineProperties::apply ("alignment", value, values));
	REQUIRE (values.scaling == mode);
    }
    REQUIRE (EngineProperties::apply ("alignmentposition", "20", values));
    REQUIRE (values.display.alignPosition == 20.0f);
    REQUIRE (EngineProperties::apply ("alignmentfliph", "true", values));
    REQUIRE (values.display.flip);
    REQUIRE (EngineProperties::apply ("rate", "150", values));
    REQUIRE (values.display.rate == 150.0f);

    // colours count only with "show colour options" on
    REQUIRE (EngineProperties::apply ("wec_brs", "80", values));
    REQUIRE_FALSE (values.display.colourNeutral ());
    REQUIRE (EngineProperties::apply ("wec_e", "0", values));
    REQUIRE (values.display.colourNeutral ());
    REQUIRE (values.display.colourParams ().x == 1.0f);

    REQUIRE (EngineProperties::apply ("wcc_v", "lutx32_amber", values));
    REQUIRE (values.display.lut == "lutx32_amber");
    REQUIRE (EngineProperties::apply ("wcc_v", "None", values));
    REQUIRE (values.display.lut.empty ());

    REQUIRE_FALSE (values.volume.has_value ());
    REQUIRE (EngineProperties::apply ("volume", "40", values));
    REQUIRE (values.volume == 0.4f);
    REQUIRE (EngineProperties::apply ("cameraparallax", "false", values));
    REQUIRE_FALSE (values.parallax);
    // the bands around a wallpaper that does not cover the screen (this fork's own key)
    REQUIRE (values.display.bars == 0);
    REQUIRE (EngineProperties::apply ("wpebars", "1", values));
    REQUIRE (values.display.bars == 1);
    REQUIRE (EngineProperties::apply ("wpebars", "9", values));
    REQUIRE (values.display.bars == 3);
    // a value that is not a number changes nothing
    REQUIRE (EngineProperties::apply ("rate", "fast", values));
    REQUIRE (values.display.rate == 150.0f);
}

TEST_CASE ("User shortcuts parse as Wallpaper Engine stores them") {
    const auto file = UserShortcut::parse ("file:abc123:/usr/bin/foot|-e htop");
    REQUIRE (file);
    REQUIRE (file->type == "file");
    REQUIRE (file->machine == "abc123");
    REQUIRE (file->path == "/usr/bin/foot");
    REQUIRE (file->arguments == "-e htop");
    // only files take arguments; web addresses get a scheme
    REQUIRE (UserShortcut::parse ("cmd:abc123:echo a|b")->path == "echo a|b");
    REQUIRE (UserShortcut::parse ("web:abc123:example.org")->path == "https://example.org");
    REQUIRE (UserShortcut::parse ("web:abc123:http://example.org")->path == "http://example.org");
    REQUIRE_FALSE (UserShortcut::parse (""));
    REQUIRE_FALSE (UserShortcut::parse ("none:abc123:"));
    REQUIRE_FALSE (UserShortcut::parse ("rm -rf"));

    // six hex digits, the same for the same machine
    const auto hash = UserShortcut::hashOf ("0123456789abcdef");
    REQUIRE (hash.size () == 6);
    REQUIRE (hash == UserShortcut::hashOf ("0123456789abcdef"));
    REQUIRE (hash != UserShortcut::hashOf ("fedcba9876543210"));
    REQUIRE (UserShortcut::hashOf ("") == "1c9dc5");
    // another computer's shortcut does not run
    REQUIRE_FALSE (UserShortcut::run ({ "cmd", "zzzzzz", "true", "" }));
}
