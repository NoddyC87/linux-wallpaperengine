#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "WallpaperEngine/Data/Model/DynamicValue.h"
#include "WallpaperEngine/Data/Model/UserSetting.h"
#include "WallpaperEngine/Scripting/ScriptEngine.h"
#include "WallpaperEngine/Scripting/ScriptStorage.h"
#include "WallpaperEngine/Scripting/ScriptValue.h"
#include "WallpaperEngine/WebBrowser/UserDirectory.h"

using namespace WallpaperEngine::Scripting;
using Catch::Approx;
using WallpaperEngine::Data::Model::DynamicValue;

namespace {
constexpr auto Initial = DynamicValue::UpdateSource::Initialization;

/** Wallpaper Engine's assets folder: the script base classes are its own files */
std::optional<std::filesystem::path> assetsFolder () {
    std::vector<std::filesystem::path> candidates;
    if (const char* given = std::getenv ("WPE_ASSETS"); given != nullptr) {
	candidates.emplace_back (given);
    }
    if (const char* home = std::getenv ("HOME"); home != nullptr) {
	candidates.push_back (
	    std::filesystem::path (home) / ".local/share/Steam/steamapps/common/wallpaper_engine/assets"
	);
	candidates.push_back (std::filesystem::path (home) / ".steam/steam/steamapps/common/wallpaper_engine/assets");
    }
    for (const auto& candidate : candidates) {
	if (std::filesystem::exists (candidate / "scripts/jsclasses/baseclasses.js")) {
	    return candidate;
	}
    }
    return std::nullopt;
}

struct Fixture {
    double runtime = 0.0;
    std::unique_ptr<ScriptEngine> engine;
    /** What scripts did to the models they build, one line each */
    std::vector<std::string> models;

    explicit Fixture (const std::filesystem::path& assets) {
	ScriptHost host;
	host.read = [assets] (const std::string& path) -> std::optional<std::string> {
	    std::ifstream stream (assets / path);
	    if (!stream) {
		return std::nullopt;
	    }
	    std::ostringstream text;
	    text << stream.rdbuf ();
	    return text.str ();
	};
	host.environment = [this] (const std::string& name) -> ScriptValue {
	    if (name == "runtime") {
		return this->runtime;
	    }
	    if (name == "frametime") {
		return 0.5;
	    }
	    if (name == "screenResolution") {
		return glm::vec2 (1080.0f, 1920.0f);
	    }
	    if (name == "canvasSize") {
		return glm::vec2 (1920.0f, 1080.0f);
	    }
	    return std::monostate ();
	};
	host.userProperties = [] () -> std::optional<std::string> {
	    return R"({"speed":{"type":"slider","value":2.5},"tint":{"type":"color","value":"1 0.5 0"}})";
	};
	host.modelData = [this] (const ModelDataChange& change) -> std::string {
	    static const char* kinds[] = { "shape", "apply", "replace", "remove", "bounds", "commit", "destroy" };
	    std::ostringstream line;
	    line << kinds[static_cast<int> (change.kind)] << ' ' << change.model << ' ' << change.shape;
	    if (change.hasVertices) {
		line << " v" << change.vertices.size () << '=' << change.vertices.back ();
	    }
	    if (change.hasIndices) {
		line << " i" << change.indices.size ();
		if (!change.indices.empty ()) {
		    line << '=' << change.indices.back ();
		}
	    }
	    for (const auto& name : change.format) {
		line << ' ' << name;
	    }
	    if (change.hasMaterial) {
		line << " m=" << change.material;
	    }
	    line << (change.dynamicVertices ? " dv" : "") << (change.dynamicIndices ? " di" : "");
	    if (change.kind == ModelDataChange::Kind::Bounds) {
		line << ' ' << change.boundsMin.x << ".." << change.boundsMax.z;
	    }
	    this->models.push_back (line.str ());
	    // a shape of one number is refused
	    return change.hasVertices && change.vertices.size () == 1 ? "refused" : "";
	};
	this->engine = std::make_unique<ScriptEngine> (std::move (host));
	this->engine->keepMessages (true);
	// the scene itself is always the first object
	auto scene = std::make_unique<ScriptTarget> ("scene");
	scene->label = "test";
	scene->method ("getLayer", [] (const std::vector<ScriptValue>& arguments) -> ScriptValue {
	    return ScriptObjectRef { static_cast<int> (toNumber (arguments.at (0))) };
	});
	this->engine->addTarget (std::move (scene));
    }

    /** One frame of half a second */
    void frame () {
	this->runtime += 0.5;
	this->engine->tick ();
    }
};
} // namespace

TEST_CASE ("Script values are stored as the kind of value the property holds") {
    DynamicValue number (1.0f);
    assignDynamic (number, std::string ("2.5"), DynamicValue::Float);
    CHECK (number.getFloat () == Approx (2.5f));
    assignDynamic (number, std::monostate (), DynamicValue::Float);
    CHECK (number.getFloat () == Approx (2.5f));

    DynamicValue text (std::string ("a"));
    assignDynamic (text, 12.0, DynamicValue::String);
    CHECK (text.getString () == "12");
    assignDynamic (text, 0.5, DynamicValue::String);
    CHECK (text.getString () == "0.5");

    DynamicValue flag (true);
    assignDynamic (flag, 0.0, DynamicValue::Boolean);
    CHECK_FALSE (flag.getBool ());

    // a colour keeps its alpha when a script gives three numbers
    DynamicValue colour (glm::vec4 (0.1f, 0.2f, 0.3f, 0.8f));
    assignDynamic (colour, glm::vec3 (1.0f, 0.5f, 0.25f), DynamicValue::Vec4);
    CHECK (colour.getVec4 ().g == Approx (0.5f));
    CHECK (colour.getVec4 ().a == Approx (0.8f));
    CHECK (std::get<glm::vec3> (fromDynamic (colour, 1.0f, 3)).b == Approx (0.25f));

    // angles are kept in radians and shown in degrees
    DynamicValue angles (glm::vec3 (0.0f, 0.0f, 3.14159265f));
    const float degrees = 180.0f / 3.14159265f;
    CHECK (std::get<glm::vec3> (fromDynamic (angles, degrees)).z == Approx (180.0f));
    assignDynamic (angles, glm::vec3 (90.0f, 0.0f, 0.0f), DynamicValue::Vec3, degrees);
    CHECK (angles.getVec3 ().x == Approx (1.5707963f));

    // a number for a vector fills it
    DynamicValue scale (glm::vec3 (1.0f));
    assignDynamic (scale, 2.0, DynamicValue::Vec3);
    CHECK (scale.getVec3 ().z == Approx (2.0f));
}

TEST_CASE ("Script storage is kept per wallpaper, by location, and merged between screens") {
    const auto file = std::filesystem::temp_directory_path () / "lwe-script-storage-test.json";
    std::filesystem::remove (file);
    {
	ScriptStorage left (file, "left");
	left.set ("score", "12", "global");
	left.set ("mine", R"("L")", "screen");
	CHECK (left.get ("score", "global").value () == "12");
	CHECK_FALSE (left.get ("score", "screen").has_value ());

	ScriptStorage right (file, "right");
	right.set ("mine", R"("R")", "screen");
	right.set ("other", "true", "global");
	right.flush ();
	left.flush ();
    }
    {
	ScriptStorage left (file, "left");
	CHECK (left.get ("score", "global").value () == "12");
	CHECK (left.get ("other", "global").value () == "true");
	CHECK (left.get ("mine", "screen").value () == R"("L")");
	CHECK (left.remove ("score", "global"));
	CHECK_FALSE (left.remove ("score", "global"));
	left.clear ("screen");
    }
    {
	ScriptStorage right (file, "right");
	CHECK_FALSE (right.get ("score", "global").has_value ());
	CHECK (right.get ("mine", "screen").value () == R"("R")");
    }
    std::filesystem::remove (file);
}

TEST_CASE ("Scene scripts: modules, base classes, properties and events") {
    const auto assets = assetsFolder ();
    if (!assets.has_value ()) {
	SKIP ("Wallpaper Engine's assets are not installed");
    }
    Fixture fixture (*assets);
    auto& engine = *fixture.engine;

    DynamicValue origin (glm::vec3 (10.0f, 20.0f, 0.0f));
    origin.setScriptSource (R"JS('use strict';
import * as WEMath from 'WEMath';
export let seen = [];
export function init(value) {
	shared.started = (shared.started || 0) + 1;
	return value.add(new Vec3(100, 0, 0));
}
export function update(value) {
	value.x += WEMath.mix(0, 2, 0.5);
	thisLayer.alpha = thisLayer.alpha / 2;
	return value;
}
export function destroy() { shared.ended = true; }
)JS");
    DynamicValue alpha (1.0f);
    DynamicValue text (std::string ("?"));
    text.setScriptSource (R"JS(
export var scriptProperties = createScriptProperties()
	.addCheckbox({ name: 'loud', label: 'Loud', value: false })
	.addText({ name: 'word', label: 'Word', value: 'hi' })
	.addSlider({ name: 'times', label: 'Times', value: 1, min: 0, max: 9, integer: true })
	.finish();
export function update(value) {
	let out = scriptProperties.word.repeat(scriptProperties.times);
	return scriptProperties.loud ? out.toUpperCase() : out;
}
)JS");
    {
	// the scene's values for the script's properties, as scene files hold them
	std::map<std::string, WallpaperEngine::Data::Model::UserSettingUniquePtr> properties;
	const auto add = [&] (const char* name, DynamicValue value) {
	    auto setting = std::make_unique<WallpaperEngine::Data::Model::UserSetting> ();
	    setting->value = std::make_unique<DynamicValue> (value);
	    properties[name] = std::move (setting);
	};
	add ("loud", DynamicValue (true));
	add ("word", DynamicValue (7.0f));
	add ("times", DynamicValue (2.0f));
	text.setProperties (std::move (properties));
    }

    auto layer = std::make_unique<ScriptTarget> ("layer");
    layer->label = "first";
    layer->value ("origin", origin).value ("alpha", alpha).value ("text", text, ScriptTarget::As::Text);
    const int handle = engine.addTarget (std::move (layer));

    engine.start ();
    REQUIRE (engine.scriptCount () == 2);
    CHECK (engine.takeMessages ().empty ());
    // `init` gave the value back changed
    CHECK (origin.getVec3 ().x == Approx (110.0f));

    fixture.frame ();
    CHECK (origin.getVec3 ().x == Approx (111.0f));
    CHECK (alpha.getFloat () == Approx (0.5f));
    // a text given as a number reaches the script as text; the checkbox and the slider apply
    CHECK (text.getString () == "77");

    // a property of the script changes while the scene runs
    text.getProperties ().at ("times")->value->update (3.0f, DynamicValue::UpdateSource::User);
    fixture.frame ();
    CHECK (text.getString () == "777");

    // the same object every time, and `thisScene` leads to it
    CHECK (
	std::get<bool> (engine.evaluate (
	    "thisScene.getLayer(" + std::to_string (handle) + ") === thisScene.getLayer(" + std::to_string (handle)
	    + ")"
	))
    );
    CHECK (std::get<double> (engine.evaluate ("shared.started")) == Approx (1.0));
    CHECK (std::get<std::string> (engine.evaluate ("new Vec3(1, 2, 3).multiply(2).toString()")) == "2 4 6");

    CHECK (engine.handles (ScriptEngine::Event::Destroy, handle));
    CHECK_FALSE (engine.handles (ScriptEngine::Event::CursorClick));
    engine.removeTarget (handle);
    CHECK (engine.scriptCount () == 0);
    CHECK (std::get<bool> (engine.evaluate ("shared.ended === true")));
    CHECK (engine.takeMessages ().empty ());
}

TEST_CASE ("Scene scripts: engine values, timers, storage and failures") {
    const auto assets = assetsFolder ();
    if (!assets.has_value ()) {
	SKIP ("Wallpaper Engine's assets are not installed");
    }
    Fixture fixture (*assets);
    auto& engine = *fixture.engine;

    DynamicValue visible (true);
    visible.setScriptSource (R"JS(
let fired = 0, ticks = 0;
const stop = engine.setInterval(() => { ticks++; }, 400);
engine.setTimeout(() => { fired++; }, 900);
const buffers = engine.registerAudioBuffers(engine.AUDIO_RESOLUTION_32);
localStorage.set('n', { a: [1, 2] });
export function update(value) {
	shared.state = [fired, ticks, engine.runtime, engine.frametime, engine.isPortrait(),
		engine.canvasSize.x, engine.userProperties.speed, engine.userProperties.tint.y,
		buffers.average.length, localStorage.get('n').a[1], localStorage.get('gone'),
		thisObject === thisLayer].join('|');
	if (ticks === 3) { stop(); }
	return value;
}
export function cursorClick(event) { shared.clicked = event.worldPosition.x + event.name; }
)JS");
    DynamicValue broken (1.0f);
    broken.setScriptSource ("export function update(value) { return nothing.here; }");
    DynamicValue unparsable (1.0f);
    unparsable.setScriptSource ("export function update(value) { return value +; }");

    auto layer = std::make_unique<ScriptTarget> ("layer");
    layer->label = "second";
    layer->value ("visible", visible, ScriptTarget::As::Flag).value ("alpha", broken).value ("scale", unparsable);
    const int handle = engine.addTarget (std::move (layer));
    engine.start ();

    // the script that cannot be read is reported once and left out
    auto messages = engine.takeMessages ();
    REQUIRE (messages.size () == 1);
    CHECK (messages[0].find ("scale (load)") != std::string::npos);
    CHECK (engine.scriptCount () == 2);

    fixture.frame ();
    CHECK (std::get<std::string> (engine.evaluate ("shared.state")) == "0|1|0.5|0.5|true|1920|2.5|0.5|32|2||true");
    fixture.frame ();
    CHECK (std::get<std::string> (engine.evaluate ("shared.state")).starts_with ("1|2|1|"));
    for (int i = 0; i < 4; i++) {
	fixture.frame ();
    }
    // the interval was stopped after its third run
    CHECK (std::get<std::string> (engine.evaluate ("shared.state")).starts_with ("1|3|3|"));
    CHECK (visible.getBool ());

    // a failing script is reported a few times, then left alone; the others keep running
    messages = engine.takeMessages ();
    CHECK (messages.size () == 3);
    CHECK (messages[0].find ("layer 'second', alpha (update): ReferenceError") != std::string::npos);
    CHECK (broken.getFloat () == Approx (1.0f));

    engine.dispatch (
	ScriptEngine::Event::CursorClick,
	{ makeRecord ({ { "worldPosition", glm::vec3 (4.0f, 5.0f, 0.0f) }, { "name", std::string ("!") } }) }, handle
    );
    CHECK (std::get<std::string> (engine.evaluate ("shared.clicked")) == "4!");
}

TEST_CASE ("Scene scripts: dates and numbers are written the way a locale does") {
    const auto assets = assetsFolder ();
    if (!assets.has_value ()) {
	SKIP ("Wallpaper Engine's assets are not installed");
    }
    Fixture fixture (*assets);
    auto& engine = *fixture.engine;
    const auto text = [&] (const std::string& source) { return toText (engine.evaluate (source)); };
    const std::string when = "new Date(Date.UTC(2026, 10, 15, 13, 5, 9))";

    CHECK (text (when + ".toLocaleTimeString('en-US', { timeZone: 'UTC' })") == "1:05:09 PM");
    CHECK (
	text (
	    when
	    + ".toLocaleTimeString('en-US', { timeZone: 'UTC', hour: '2-digit', minute: '2-digit', hour12: false })"
	)
	== "13:05"
    );
    CHECK (text (when + ".toLocaleDateString('en-US', { timeZone: 'UTC' })") == "11/15/2026");
    CHECK (
	text (
	    when
	    + ".toLocaleDateString('en-US', { timeZone: 'UTC', weekday: 'long', year: 'numeric', month: 'long', day: "
	      "'numeric' })"
	)
	== "Sunday, November 15, 2026"
    );
    CHECK (
	text (when + ".toLocaleDateString('en-US', { timeZone: 'UTC', month: 'short', day: 'numeric' })") == "Nov 15"
    );
    CHECK (text (when + ".toLocaleDateString('en-US', { timeZone: 'UTC', weekday: 'short' })") == "Sun");
    CHECK (text (when + ".toLocaleString('en-US', { timeZone: 'UTC' })") == "11/15/2026, 1:05:09 PM");
    // other zones by name
    CHECK (text (when + ".toLocaleTimeString('en-US', { timeZone: 'Asia/Tokyo', hour12: false })") == "22:05:09");
    CHECK (text ("Intl.DateTimeFormat('en-US', { timeZone: 'UTC', hour: 'numeric' }).format(" + when + ")") == "1 PM");
    CHECK (
	text (
	    "new Intl.DateTimeFormat('en-US', { timeZone: 'UTC', month: 'long' }).formatToParts(" + when + ")[0].value"
	)
	== "November"
    );
    CHECK (text ("(1234567.891).toLocaleString('en-US')") == "1,234,567.891");
    CHECK (text ("(5).toLocaleString('en-US', { minimumIntegerDigits: 2 })") == "05");
    CHECK (text ("(0.256).toLocaleString('en-US', { style: 'percent' })") == "26%");
    CHECK (text ("new Intl.NumberFormat('en-US', { maximumFractionDigits: 1 }).format(3.14159)") == "3.1");
    CHECK (engine.takeMessages ().empty ());
}

TEST_CASE ("Scene scripts: objects with members not known ahead, matrices, objects made while running") {
    const auto assets = assetsFolder ();
    if (!assets.has_value ()) {
	SKIP ("Wallpaper Engine's assets are not installed");
    }
    Fixture fixture (*assets);
    auto& engine = *fixture.engine;

    // a material: whatever values its shader takes
    std::map<std::string, ScriptValue> values = { { "glow", 0.5 } };
    auto material = std::make_unique<ScriptTarget> ("material");
    material->property ("fixed", [] () -> ScriptValue { return std::string ("listed"); });
    material->dynamicGet = [&values] (const std::string& name) -> ScriptValue {
	const auto it = values.find (name);
	return it != values.end () ? it->second : ScriptValue (std::monostate ());
    };
    material->dynamicSet = [&values] (const std::string& name, const ScriptValue& value) { values[name] = value; };
    material->method ("matrix", [] (const std::vector<ScriptValue>& arguments) -> ScriptValue {
	// what comes in goes back moved by 1, 2, 3
	glm::mat4 given = std::get<glm::mat4> (arguments.at (0));
	given[3] += glm::vec4 (1.0f, 2.0f, 3.0f, 0.0f);
	return given;
    });
    const int handle = engine.addTarget (std::move (material));
    const std::string object = "thisScene.getLayer(" + std::to_string (handle) + ")";

    DynamicValue alpha (1.0f);
    engine.start ();
    CHECK (
	toText (engine.evaluate (object + ".fixed + ' ' + " + object + ".glow + ' ' + " + object + ".other"))
	== "listed 0.5 undefined"
    );
    CHECK (toText (engine.evaluate ("('glow' in " + object + ") + ' ' + ('other' in " + object + ")")) == "true false");
    engine.evaluate (object + ".tint = new Vec3(1, 2, 3); " + object + ".glow = 2;");
    CHECK (std::get<glm::vec3> (values.at ("tint")).z == Approx (3.0f));
    CHECK (std::get<double> (values.at ("glow")) == Approx (2.0));
    // Mat4 goes in and comes back as Mat4
    CHECK (
	toText (engine.evaluate (
	    "var moved = " + object
	    + ".matrix(new Mat4().translate(new Vec3(10, 20, 30)));"
	      "(moved instanceof Mat4) + ' ' + moved.translation()"
	))
	== "true 11 22 33"
    );

    // an object added while scripts run starts its scripts at once
    alpha.setScriptSource ("export function init(value) { shared.late = 'started'; return 0.25; }");
    auto late = std::make_unique<ScriptTarget> ("layer");
    late->label = "late";
    late->value ("alpha", alpha);
    CHECK (engine.peekHandle () == handle + 1);
    engine.addTarget (std::move (late));
    CHECK (toText (engine.evaluate ("shared.late")) == "started");
    CHECK (alpha.getFloat () == Approx (0.25f));
    CHECK (engine.takeMessages ().empty ());
}

TEST_CASE ("Scene scripts: user properties and settings are told at start and on change") {
    const auto assets = assetsFolder ();
    if (!assets.has_value ()) {
	SKIP ("Wallpaper Engine's assets are not installed");
    }
    // the fixture's host with the two start-up sources added
    double runtime = 0.0;
    ScriptHost host;
    host.read = [assets] (const std::string& path) -> std::optional<std::string> {
	std::ifstream stream (*assets / path);
	if (!stream) {
	    return std::nullopt;
	}
	std::ostringstream text;
	text << stream.rdbuf ();
	return text.str ();
    };
    host.environment = [&runtime] (const std::string& name) -> ScriptValue {
	return name == "runtime" ? ScriptValue (runtime) : ScriptValue (std::monostate ());
    };
    host.allUserProperties = [] () {
	return std::string (R"({"speed":{"type":"slider","value":2},"tint":{"type":"color","value":"1 0.5 0"}})");
    };
    host.generalSettings = [] () { return std::string (R"({"language":"en-us"})"); };
    ScriptEngine engine (std::move (host));
    engine.keepMessages (true);
    engine.addTarget (std::make_unique<ScriptTarget> ("scene"));

    DynamicValue alpha (1.0f);
    alpha.setScriptSource (R"JS(
shared.calls = [];
export function init(value) { shared.calls.push('init'); return value; }
export function applyUserProperties(changed) {
	shared.calls.push('properties ' + Object.keys(changed).sort().join('+') + ' '
		+ (changed.tint instanceof Vec3) + ' ' + changed.speed);
}
export function applyGeneralSettings(changed) { shared.calls.push('settings ' + changed.language); }
export function cursorClick(event) { shared.calls.push('click ' + event.worldPosition.x); }
)JS");
    DynamicValue other (1.0f);
    other.setScriptSource ("export function cursorClick(event) { shared.calls.push('other click'); }");
    DynamicValue sceneValue (1.0f);
    sceneValue.setScriptSource ("export function cursorClick(event) { shared.calls.push('scene click'); }");

    auto first = std::make_unique<ScriptTarget> ("layer");
    first->label = "first";
    first->value ("alpha", alpha);
    const int handle = engine.addTarget (std::move (first));
    auto second = std::make_unique<ScriptTarget> ("layer");
    second->label = "second";
    second->value ("alpha", other);
    engine.addTarget (std::move (second));
    engine.getTarget (ScriptEngine::SceneHandle)->value ("setting", sceneValue);
    engine.start ();

    const auto calls = [&] () { return toText (engine.evaluate ("shared.calls.splice(0).join(' | ')")); };
    CHECK (calls () == "init | properties speed+tint true 2 | settings en-us");

    engine.dispatchUserProperties (R"({"speed":{"type":"slider","value":7}})");
    CHECK (calls () == "properties speed false 7");

    // a layer's event reaches its own scripts and, when asked, the scene's; not another layer's
    const std::vector<ScriptValue> event = { makeRecord ({ { "worldPosition", glm::vec3 (3.0f, 0.0f, 0.0f) } }) };
    engine.dispatch (ScriptEngine::Event::CursorClick, event, handle, true);
    CHECK (calls () == "scene click | click 3");
    engine.dispatch (ScriptEngine::Event::CursorClick, event, handle);
    CHECK (calls () == "click 3");
    CHECK (engine.takeMessages ().empty ());
}

TEST_CASE ("Scene scripts: a function handed to the renderer is called later, as the script that gave it") {
    const auto assets = assetsFolder ();
    if (!assets.has_value ()) {
	SKIP ("Wallpaper Engine's assets are not installed");
    }
    Fixture fixture (*assets);
    auto& engine = *fixture.engine;

    std::vector<int> kept;
    DynamicValue alpha (1.0f);
    alpha.setScriptSource (R"JS(
export function init(value) {
	thisLayer.whenDone((count, word) => { shared.done = thisLayer.name + ' ' + count + ' ' + word; });
	return value;
}
)JS");
    auto layer = std::make_unique<ScriptTarget> ("layer");
    layer->label = "caller";
    layer->value ("alpha", alpha);
    layer->property ("name", [] () -> ScriptValue { return std::string ("caller"); });
    layer->method ("whenDone", [&kept] (const std::vector<ScriptValue>& arguments) -> ScriptValue {
	kept.push_back (std::get<ScriptCallback> (arguments.at (0)).id);
	return std::monostate ();
    });
    engine.addTarget (std::move (layer));
    engine.start ();
    REQUIRE (kept.size () == 1);

    engine.invokeCallback (kept[0], { 3.0, std::string ("times") });
    CHECK (toText (engine.evaluate ("shared.done")) == "caller 3 times");
    // one that is not known is ignored
    engine.invokeCallback (9999);
    CHECK (engine.takeMessages ().empty ());
}

TEST_CASE ("Scene scripts: models a script builds reach the renderer as numbers") {
    const auto assets = assetsFolder ();
    if (!assets.has_value ()) {
	SKIP ("Wallpaper Engine's assets are not installed");
    }
    Fixture fixture (*assets);
    auto& engine = *fixture.engine;
    engine.start ();

    engine.evaluate (R"JS(
const material = engine.registerAsset('materials/a.json', true);
shared.model = thisScene.createModelData({
	shapes: [
		{ vertexBuffer: new Float32Array([1, 2, 3, 4, 5, 6]), vertexFormat: [IModelData.POSITION, IModelData.NORMAL],
		  indexBuffer: new Uint16Array([0, 0, 65535]), material: material, isVertexBufferDynamic: true },
		{ vertexBuffer: [7, 8, 9], vertexFormat: [IModelData.POSITION], indexBuffer: new Uint32Array([70000]),
		  material: 'materials/b.json', isIndexBufferDynamic: true }
	],
	boundingBoxMins: new Vec3(-1, -2, -3), boundingBoxMaxs: new Vec3(4, 5, 6)
});
)JS");
    REQUIRE (
	fixture.models
	== std::vector<std::string> {
	    "shape $modeldata/1 0 v6=6 i3=65535 position normal m=materials/a.json dv",
	    "shape $modeldata/1 1 v3=9 i1=70000 position m=materials/b.json di",
	    "bounds $modeldata/1 0 -1..6",
	    "commit $modeldata/1 0",
	}
    );
    // in a layer's description the model is its name
    REQUIRE (toText (engine.evaluate ("JSON.stringify({ model: shared.model })")) == R"({"model":"$modeldata/1"})");
    REQUIRE (toText (engine.evaluate ("String(shared.model instanceof IModelData)")) == "true");

    // new numbers for the first shape only: nothing else is sent, and nothing is committed
    fixture.models.clear ();
    engine.evaluate ("shared.model.applyData({ vertexBuffer: new Float32Array([9, 8, 7]) })");
    REQUIRE (fixture.models == std::vector<std::string> { "apply $modeldata/1 0 v3=7" });

    // replaced: a shape left alone, one taken away, one that loses its indices
    fixture.models.clear ();
    engine.evaluate (
	"shared.model.replaceData([undefined, null, { vertexBuffer: new Float32Array([1, 2]), indexBuffer: null }])"
    );
    REQUIRE (
	fixture.models
	== std::vector<std::string> {
	    "remove $modeldata/1 1",
	    "replace $modeldata/1 2 v2=2 i0",
	    "commit $modeldata/1 0",
	}
    );

    // what the renderer refuses is an error in the script
    REQUIRE (
	toText (engine.evaluate (
	    "(() => { try { thisScene.createModelData({ vertexBuffer: new Float32Array(1) }); return 'made'; }"
	    " catch (error) { return error.message; } })()"
	))
	== "refused"
    );

    fixture.models.clear ();
    engine.evaluate ("thisScene.destroyModelData(shared.model); thisScene.destroyModelData({});");
    REQUIRE (fixture.models == std::vector<std::string> { "destroy $modeldata/1 0" });
}

TEST_CASE ("Web wallpapers: the files of a user's folder and their addresses") {
    using namespace WallpaperEngine::WebBrowser;
    const auto folder = std::filesystem::temp_directory_path () / "lwe-user-folder-test";
    std::filesystem::remove_all (folder);
    std::filesystem::create_directories (folder / "inside");
    for (const char* name : { "b picture.png", "a.jpg" }) {
	std::ofstream (folder / name) << "x";
    }
    std::filesystem::create_symlink (folder / "a.jpg", folder / "link.jpg");

    // plain files by name: not the folder inside, not the link
    const auto files = userDirectoryFiles (folder.string ());
    REQUIRE (files.size () == 2);
    CHECK (files[0] == "a.jpg");
    CHECK (files[1] == "b picture.png");
    CHECK (userDirectoryFiles ((folder / "missing").string ()).empty ());
    CHECK (userDirectoryFiles ("").empty ());

    CHECK (
	userFileUrl ("wp://w123-1", "my pictures", "b picture.png")
	== "wp://w123-1/__lwe/user/my%20pictures/b%20picture.png"
    );
    CHECK (decodeUrlPart ("my%20pictures%2Fx%zz") == "my pictures/x%zz");
    CHECK (decodeUrlPart (encodeUrlPart ("ä ö/ü?&=")) == "ä ö/ü?&=");
    std::filesystem::remove_all (folder);
}
