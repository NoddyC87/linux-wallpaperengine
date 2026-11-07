#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "WallpaperEngine/Data/Builders/ColorBuilder.h"
#include "WallpaperEngine/Data/Model/DynamicValue.h"
#include "WallpaperEngine/Data/Model/KeyframeAnimation.h"
#include "WallpaperEngine/Data/Model/Property.h"
#include "WallpaperEngine/Data/Parsers/DynamicValueParser.h"
#include "WallpaperEngine/Data/Parsers/PropertyParser.h"

using Catch::Approx;
using WallpaperEngine::Data::Builders::ColorBuilder;
using WallpaperEngine::Data::JSON::JSON;
using WallpaperEngine::Data::Model::AnimationRegistry;
using WallpaperEngine::Data::Model::DynamicValue;
using WallpaperEngine::Data::Model::Keyframe;
using WallpaperEngine::Data::Model::KeyframeAnimation;
using WallpaperEngine::Data::Model::Properties;
using WallpaperEngine::Data::Parsers::DynamicValueParser;
using WallpaperEngine::Data::Parsers::PropertyParser;

TEST_CASE ("Keyframe animation interpolates, loops and mirrors") {
    KeyframeAnimation anim;
    anim.fps = 10.0f;
    anim.length = 20.0f;
    anim.wrapLoop = false;
    anim.channels = { { Keyframe { .frame = 0, .value = 0 }, Keyframe { .frame = 10, .value = 1 } } };

    CHECK (anim.evaluate (0.0f).x == Approx (0.0f));
    CHECK (anim.evaluate (0.5f).x == Approx (0.5f));  // frame 5, linear
    CHECK (anim.evaluate (1.5f).x == Approx (1.0f));  // past the last key, held
    CHECK (anim.evaluate (2.5f).x == Approx (0.5f));  // frame 25 loops to 5

    anim.mode = KeyframeAnimation::Mode::Mirror;
    CHECK (anim.evaluate (3.5f).x == Approx (0.5f));  // frame 35 -> mirrored 5

    anim.mode = KeyframeAnimation::Mode::Loop;
    anim.channels[0][0].eased = true;
    CHECK (anim.evaluate (0.25f).x == Approx (0.15625f)); // smoothstep(0.25)
}

TEST_CASE ("Keyframe animation wraps from the last key into the first") {
    KeyframeAnimation anim;
    anim.fps = 1.0f;
    anim.length = 10.0f;
    anim.wrapLoop = true;
    anim.channels = { { Keyframe { .frame = 0, .value = 0 }, Keyframe { .frame = 5, .value = 1 } } };
    CHECK (anim.evaluate (7.5f).x == Approx (0.5f)); // halfway from frame 5 back to frame 10 (= 0)
}

TEST_CASE ("Animated values are parsed and follow the registry tick") {
    const JSON data = JSON::parse (R"({"value": 0.3, "animation": {"c0": [
	{"frame": 0, "value": 0.0}, {"frame": 30, "value": 1.0}],
	"options": {"fps": 30, "length": 60, "mode": "loop", "wraploop": false}}})");
    const Properties properties;
    auto value = DynamicValueParser::parse (data, properties, false);

    REQUIRE (value->hasAnimation ());
    CHECK (value->getFloat () == Approx (0.3f)); // static value until the first tick
    AnimationRegistry::tick (0.5f);              // frame 15
    CHECK (value->getFloat () == Approx (0.5f));
    AnimationRegistry::tick (1.0f); // frame 30
    CHECK (value->getFloat () == Approx (1.0f));
}

TEST_CASE ("Only all-numeric space-separated strings are vectors") {
    const Properties properties;
    CHECK (DynamicValueParser::parse (JSON ("1 0.5 0"), properties, false)->getType () == DynamicValue::Vec3);
    const auto text = DynamicValueParser::parse (JSON ("{day}, {month} {date}"), properties, false);
    CHECK (text->getType () == DynamicValue::String);
    CHECK (text->getString () == "{day}, {month} {date}");
}

TEST_CASE ("Whole-number colours are 0-1 unless a component is above 1") {
    const auto white = ColorBuilder::parse ("1 1 1");
    CHECK (white.r == Approx (1.0f));
    CHECK (white.b == Approx (1.0f));
    const auto red = ColorBuilder::parse ("255 0 0");
    CHECK (red.r == Approx (1.0f));
    CHECK (red.g == Approx (0.0f));
    const auto grey = ColorBuilder::parse ("0.5 0.5 0.5");
    CHECK (grey.g == Approx (0.5f));
}

TEST_CASE ("Bool and slider properties accept values stored as strings") {
    const auto on = PropertyParser::parse (JSON::parse (R"({"type": "bool", "value": "true"})"), "logorings");
    REQUIRE (on != nullptr);
    CHECK (on->getBool ());
    const auto off = PropertyParser::parse (JSON::parse (R"({"type": "bool", "value": "0"})"), "x");
    CHECK_FALSE (off->getBool ());
    const auto slider
	= PropertyParser::parse (JSON::parse (R"({"type": "slider", "value": "150", "min": 0, "max": 650})"), "showbottom");
    REQUIRE (slider != nullptr);
    CHECK (slider->getFloat () == Approx (150.0f));
}
