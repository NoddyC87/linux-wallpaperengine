#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "WallpaperEngine/Data/Builders/ColorBuilder.h"
#include "WallpaperEngine/Data/Model/DynamicValue.h"
#include "WallpaperEngine/Data/Model/KeyframeAnimation.h"
#include "WallpaperEngine/Data/Model/Property.h"
#include "WallpaperEngine/Data/Parsers/DynamicValueParser.h"
#include "WallpaperEngine/Data/Parsers/PropertyParser.h"
#include "WallpaperEngine/Data/Parsers/UserSettingParser.h"

extern float g_Time;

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

namespace {
KeyframeAnimation twoKeys (const float fps, const int length) {
    KeyframeAnimation anim;
    anim.fps = fps;
    anim.length = length;
    anim.channels = { { Keyframe { .frame = 0, .value = 0 }, Keyframe { .frame = 10, .value = 1 } } };
    return anim;
}
} // namespace

TEST_CASE ("Keyframe animation interpolates, loops and mirrors") {
    auto anim = twoKeys (10.0f, 20);
    anim.prepare ();

    CHECK (anim.evaluate (0.0f).x == Approx (0.0f));
    CHECK (anim.evaluate (0.5f).x == Approx (0.5f).margin (0.002)); // frame 5: no handles is a straight line
    CHECK (anim.evaluate (0.25f).x == Approx (0.25f).margin (0.002)); // between whole frames too
    CHECK (anim.evaluate (1.5f).x == Approx (1.0f)); // past the last key, held
    CHECK (anim.evaluate (2.5f).x == Approx (0.5f).margin (0.002)); // frame 25 loops to 5

    anim.mode = KeyframeAnimation::Mode::Mirror;
    CHECK (
	anim.evaluate (3.5f).x == Approx (0.5f).margin (0.002)
    ); // 3.5 s of a 2 s animation: on the way back at 0.5 s
    CHECK (anim.evaluate (5.5f).x == Approx (1.0f)); // forwards again, at 1.5 s

    anim.mode = KeyframeAnimation::Mode::Single;
    CHECK (anim.evaluate (9.0f).x == Approx (1.0f)); // stops at the end
}

TEST_CASE ("Keyframe handles bend the curve; step keys hold") {
    // handles pulling both ends flat: an ease in and out, slower than a line at first
    auto eased = twoKeys (10.0f, 10);
    eased.channels[0][0].front = { 1.0f, 0.0f };
    eased.channels[0][0].hasFront = true;
    eased.channels[0][1].back = { -1.0f, 0.0f };
    eased.prepare ();
    CHECK (eased.evaluate (0.2f).x < 0.15f);
    CHECK (eased.evaluate (0.5f).x == Approx (0.5f).margin (0.01));
    CHECK (eased.evaluate (0.8f).x > 0.85f);

    // the solver itself: at the middle frame of a symmetric curve the parameter is one half
    const Keyframe from { .frame = 0, .value = 0, .front = { 1.0f, 0.5f }, .hasFront = true };
    const Keyframe to { .frame = 10, .value = 1, .back = { -1.0f, 0.5f } };
    // y control points are 0, 0.5, 1.5, 1: at s = 0.5 that is (0 + 3 * 0.5 + 3 * 1.5 + 1) / 8
    CHECK (KeyframeAnimation::solve (from, to, 5) == Approx (0.875f).margin (0.01));

    // "step" on the key being approached holds the value of the key before it
    auto stepped = twoKeys (10.0f, 10);
    stepped.channels[0][1].step = true;
    stepped.prepare ();
    CHECK (stepped.evaluate (0.9f).x == Approx (0.0f));
}

TEST_CASE ("Keyframe animation wraps from the last key into the first") {
    KeyframeAnimation anim;
    anim.fps = 1.0f;
    anim.length = 10;
    anim.wrapLoop = true;
    anim.channels = { { Keyframe { .frame = 0, .value = 0 }, Keyframe { .frame = 5, .value = 1 } } };
    anim.prepare ();
    CHECK (anim.evaluate (7.5f).x == Approx (0.5f).margin (0.002)); // halfway from frame 5 back to frame 10 (= 0)

    // without wraploop the last key is held to the end of the loop
    anim.wrapLoop = false;
    anim.channels = { { Keyframe { .frame = 0, .value = 0 }, Keyframe { .frame = 5, .value = 1 } } };
    anim.prepare ();
    CHECK (anim.evaluate (7.5f).x == Approx (1.0f));
}

TEST_CASE ("Animation events fire once as they are passed") {
    auto anim = twoKeys (10.0f, 20); // 2 seconds
    anim.events = { { .time = 0.5f, .name = "early" }, { .time = 1.9f, .name = "late" } };
    anim.prepare ();

    std::vector<std::string> fired;
    const auto sink = [&fired] (const std::string& name) { fired.push_back (name); };
    KeyframeAnimation::Playback playback;

    anim.advance (playback, 0.4f, sink);
    CHECK (fired.empty ());
    anim.advance (playback, 0.2f, sink); // 0.4 -> 0.6 passes "early"
    CHECK (fired == std::vector<std::string> { "early" });
    anim.advance (playback, 1.5f, sink); // 0.6 -> 2.1 passes "late" and wraps to 0.1
    CHECK (fired == std::vector<std::string> { "early", "late" });
    CHECK (playback.position == Approx (0.1f));

    // a paused animation does not move
    playback.paused = true;
    anim.advance (playback, 1.0f, sink);
    CHECK (playback.position == Approx (0.1f));
}

TEST_CASE ("Animated values are parsed and follow the registry tick") {
    const JSON data = JSON::parse (R"({"value": 0.3, "animation": {"c0": [
	{"frame": 0, "value": 0.0}, {"frame": 30, "value": 1.0}],
	"options": {"fps": 30, "length": 60, "mode": "loop", "wraploop": false}}})");
    const Properties properties;
    const float savedTime = g_Time;
    g_Time = 0.0f;
    auto value = DynamicValueParser::parse (data, properties, false);

    REQUIRE (value->hasAnimation ());
    CHECK (value->getFloat () == Approx (0.3f)); // static value until the first tick
    AnimationRegistry::tick (0.5f); // frame 15
    CHECK (value->getFloat () == Approx (0.5f).margin (0.002));
    AnimationRegistry::tick (1.0f); // frame 30
    CHECK (value->getFloat () == Approx (1.0f));
    g_Time = savedTime;
}

TEST_CASE ("Animations Wallpaper Engine would reject are not attached") {
    const Properties properties;
    // no fps
    auto value = DynamicValueParser::parse (
	JSON::parse (R"({"value": 1, "animation": {"c0": [{"frame": 0, "value": 0}], "options": {"length": 10}}})"),
	properties, false
    );
    CHECK_FALSE (value->hasAnimation ());

    // keys whose frame does not rise are dropped; "relative" adds the static vector to every key
    const JSON relative = JSON::parse (R"({"value": "10 20 30", "animation": {"relative": true,
	"c0": [{"frame": 0, "value": 1}, {"frame": 0, "value": 99}, {"frame": 10, "value": 2}],
	"c1": [{"frame": 0, "value": 1}], "c2": [{"frame": 0, "value": 1}],
	"options": {"fps": 10, "length": 10, "startpaused": true, "events": [{"name": "half", "frame": 5}]}}})");
    const auto animation = DynamicValueParser::parseAnimation (relative["animation"], relative["value"]);
    REQUIRE (animation != nullptr);
    REQUIRE (animation->channels[0].size () == 2);
    CHECK (animation->channels[0][0].value == Approx (11.0f));
    CHECK (animation->channels[1][0].value == Approx (21.0f));
    CHECK (animation->channels[2][0].value == Approx (31.0f));
    CHECK (animation->startPaused);
    CHECK_FALSE (animation->wrapLoop); // off unless asked for
    REQUIRE (animation->events.size () == 1);
    CHECK (animation->events[0].time == Approx (0.5f));
}

TEST_CASE ("A user binding needs a name; its condition and type are optional") {
    using WallpaperEngine::Data::Parsers::UserSettingParser;
    Properties properties;
    properties.emplace (
	"style", PropertyParser::parse (JSON::parse (R"({"type": "combo", "value": "2", "options": []})"), "style")
    );

    const auto conditional = UserSettingParser::parse (
	JSON::parse (R"({"user": {"name": "style", "condition": "2", "type": "usershortcut"}, "value": false})"),
	properties
    );
    REQUIRE (conditional->condition.has_value ());
    CHECK (conditional->condition->condition == "2");
    CHECK (conditional->condition->source == WallpaperEngine::Data::Model::ConditionInfo::Source::UserShortcut);
    CHECK (conditional->property != nullptr);

    // no condition: still bound to the property
    const auto plain
	= UserSettingParser::parse (JSON::parse (R"({"user": {"name": "style"}, "value": 1})"), properties);
    CHECK_FALSE (plain->condition.has_value ());
    CHECK (plain->property != nullptr);

    // no name: the binding is ignored and the static value stands
    const auto nameless
	= UserSettingParser::parse (JSON::parse (R"({"user": {"condition": "2"}, "value": 0.5})"), properties);
    CHECK (nameless->property == nullptr);
    CHECK (nameless->value->getFloat () == Approx (0.5f));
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
    const auto slider = PropertyParser::parse (
	JSON::parse (R"({"type": "slider", "value": "150", "min": 0, "max": 650})"), "showbottom"
    );
    REQUIRE (slider != nullptr);
    CHECK (slider->getFloat () == Approx (150.0f));
}
