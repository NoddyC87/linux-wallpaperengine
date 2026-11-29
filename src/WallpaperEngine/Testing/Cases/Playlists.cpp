#include <catch2/catch_test_macros.hpp>
#include <set>

#include <nlohmann/json.hpp>

#include "WallpaperEngine/Application/Playlist.h"
#include "WallpaperEngine/Render/Transition.h"

#include <cmath>
#include <tuple>

using namespace WallpaperEngine::Application::Playlist;
using nlohmann::json;

namespace {
json playlistJson (const json& settings, int count) {
    json items = json::array ();
    for (int i = 0; i < count; i++) {
	items.push_back ("item" + std::to_string (i));
    }
    return { { "name", "test" }, { "settings", settings }, { "items", items } };
}

const std::function<bool (const std::string&)> all = nullptr;
} // namespace

TEST_CASE ("Playlist settings parse as on Windows") {
    // a missing delay never changes; order is random unless "sorted"; unknown modes are timer
    auto parsed = parse (playlistJson ({ { "mode", "whatever" } }, 2));
    REQUIRE (parsed);
    REQUIRE (parsed->settings.delayMinutes == 0.0);
    REQUIRE_FALSE (parsed->settings.sorted);
    REQUIRE (parsed->settings.mode == Mode::Timer);

    // without a settings object the starting value of 60 minutes stays
    json bare = playlistJson ({}, 2);
    bare.erase ("settings");
    REQUIRE (parse (bare)->settings.delayMinutes == 60.0);

    // the other modes have no delay; beginfirst only in timer mode, playintro only with beginfirst
    parsed = parse (playlistJson ({ { "mode", "never" }, { "delay", 5 }, { "beginfirst", true } }, 2));
    REQUIRE (parsed->settings.mode == Mode::Never);
    REQUIRE (parsed->settings.delayMinutes == 0.0);
    REQUIRE_FALSE (parsed->settings.beginFirst);
    parsed = parse (playlistJson ({ { "delay", 1.5 }, { "order", "sorted" }, { "playintro", true } }, 2));
    REQUIRE (parsed->settings.delayMinutes == 1.5);
    REQUIRE (parsed->settings.sorted);
    REQUIRE_FALSE (parsed->settings.playIntro);

    // fewer than two items is not a playlist; object items keep their preset and values
    REQUIRE_FALSE (parse (playlistJson ({}, 1)));
    parsed = parse (
	{ { "items",
	    { "a",
	      { { "file", "b" }, { "preset", "Night" }, { "properties", { { "speed", 2 }, { "on", true } } } },
	      42 } } }
    );
    REQUIRE (parsed->items.size () == 2);
    REQUIRE (parsed->items[1].preset == "Night");
    REQUIRE (parsed->items[1].properties.at ("speed") == "2");
    REQUIRE (parsed->items[1].properties.at ("on") == "1");

    // the resolver can drop items
    REQUIRE_FALSE (parse (playlistJson ({}, 2), [] (const std::string& file) {
	return file == "item0" ? file : std::string ();
    }));
}

TEST_CASE ("Transition settings parse as on Windows") {
    REQUIRE (parseTransition (json::object ()).id == TransitionNone);
    REQUIRE (parseTransition ({ { "transition", true } }).id == 0);
    REQUIRE (parseTransition ({ { "transition", false } }).id == TransitionStill);
    REQUIRE (parseTransition ({ { "transition", "none" } }).id == TransitionNone);
    REQUIRE (parseTransition ({ { "transition", "23" } }).id == 23);
    REQUIRE (parseTransition ({ { "transition", "-2" } }).id == TransitionStill);
    // a time that is not a number is 500 ms
    REQUIRE (parseTransition ({ { "transitiontime", "fast" } }).timeMs == 500);
    REQUIRE (parseTransition ({ { "transitiontime", 1500 } }).timeMs == 1500);

    const auto random = parseTransition ({ { "transition", "random" }, { "transitionpool", { "5", "23", "99" } } });
    REQUIRE (random.id == TransitionRandom);
    REQUIRE (random.pool == std::vector<int> { 5, 23 });
    std::mt19937 rng (1);
    for (int i = 0; i < 20; i++) {
	const int chosen = chooseTransition (random, rng);
	REQUIRE ((chosen == 5 || chosen == 23));
    }
    const auto anyOf = parseTransition ({ { "transition", "random" } });
    for (int i = 0; i < 50; i++) {
	const int chosen = chooseTransition (anyOf, rng);
	REQUIRE ((chosen >= 0 && chosen < TransitionCount));
    }
}

TEST_CASE ("Daytime and day-of-week playlists divide the day and the week") {
    // missing ends are spread between their neighbours; the last item always ends the day
    json day = { { "settings", { { "mode", "daytime" } } },
		 { "items",
		   { { { "file", "a" } },
		     { { "file", "b" }, { "daytimeend", 0.5 } },
		     { { "file", "c" } },
		     { { "file", "d" }, { "daytimeend", 0.2 } } } } };
    auto parsed = parse (day);
    REQUIRE (parsed->thresholds == std::vector<float> { 0.25f, 0.5f, 0.75f, 1.0f });
    Runner daytime (*parsed, 1);
    REQUIRE (daytime.pick (Reason::Start, { 5 * 60, 0 }, all)->file == "a");
    REQUIRE (daytime.pick (Reason::Next, { 12 * 60, 0 }, all)->file == "c");
    REQUIRE (daytime.pick (Reason::Timer, { 23 * 60 + 59, 0 }, all)->file == "d");

    // three items share the week 2, 2, 3; an eighth item never plays
    parsed = parse (playlistJson ({ { "mode", "dayofweek" } }, 3));
    REQUIRE (parsed->thresholds == std::vector<float> { 2.0f, 4.0f, 7.0f });
    parsed = parse (playlistJson ({ { "mode", "dayofweek" } }, 8));
    REQUIRE (parsed->thresholds[6] == 7.0f);
    Runner week (*parse (playlistJson ({ { "mode", "dayofweek" } }, 3)), 1);
    REQUIRE (week.pick (Reason::Start, { 0, 0 }, all)->file == "item0");
    REQUIRE (week.pick (Reason::Start, { 0, 3 }, all)->file == "item1");
    REQUIRE (week.pick (Reason::Start, { 0, 6 }, all)->file == "item2");
}

TEST_CASE ("Sorted playlists go round in order, random ones without repeats") {
    Runner sorted (*parse (playlistJson ({ { "order", "sorted" }, { "beginfirst", true } }, 3)), 7);
    std::vector<std::string> seen;
    for (const auto reason : { Reason::Start, Reason::Next, Reason::Next, Reason::Next }) {
	const auto item = sorted.pick (reason, {}, all);
	sorted.shown (*item);
	seen.push_back (item->file);
    }
    REQUIRE (seen == std::vector<std::string> { "item0", "item1", "item2", "item0" });

    // unusable items are skipped
    Runner skipping (*parse (playlistJson ({ { "order", "sorted" }, { "beginfirst", true } }, 3)), 7);
    REQUIRE (skipping.pick (Reason::Start, {}, [] (const std::string& f) { return f != "item0"; })->file == "item1");

    // a round of a random playlist shows every item once, and the next round does not start with
    // the one showing
    Runner random (*parse (playlistJson ({}, 5)), 3);
    std::optional<Item> last;
    for (int round = 0; round < 10; round++) {
	std::set<std::string> roundItems;
	for (int i = 0; i < 5; i++) {
	    const auto item = random.pick (round == 0 && i == 0 ? Reason::Start : Reason::Next, {}, all);
	    REQUIRE (item);
	    if (i == 0 && last) {
		REQUIRE (item->file != last->file);
	    }
	    random.shown (*item);
	    roundItems.insert (item->file);
	    last = item;
	}
	if (round == 0) {
	    REQUIRE (roundItems.size () == 5);
	}
    }
}

TEST_CASE ("The intro plays at startup only") {
    Runner intro (*parse (playlistJson ({ { "beginfirst", true }, { "playintro", true }, { "delay", 1 } }, 4)), 5);
    const auto first = intro.pick (Reason::Start, {}, all);
    REQUIRE (first->file == "item0");
    intro.shown (*first);
    // a video intro moves on when it ends, not by the timer
    REQUIRE (intro.videoPlaysOnce ());
    REQUIRE_FALSE (intro.tick (5.0, true));
    REQUIRE (intro.videoEndedMovesOn ());
    for (int i = 0; i < 20; i++) {
	const auto item = intro.pick (Reason::Next, {}, all);
	REQUIRE (item->file != "item0");
	intro.shown (*item);
    }
    REQUIRE_FALSE (intro.videoPlaysOnce ());
}

TEST_CASE ("The playlist timer counts as on Windows") {
    Runner timer (*parse (playlistJson ({ { "delay", 0.25 } }, 2)), 1);
    timer.shown (*timer.pick (Reason::Start, {}, all));
    // at most five seconds count per tick
    REQUIRE_FALSE (timer.tick (600.0, false));
    REQUIRE (timer.elapsedSeconds () == 5.0);
    for (int i = 0; i < 1; i++) {
	REQUIRE_FALSE (timer.tick (4.0, false));
    }
    bool due = false;
    for (int i = 0; i < 2 && !due; i++) {
	due = timer.tick (3.0, false);
    }
    REQUIRE (due);

    // logon and never playlists do not move on by themselves
    Runner never (*parse (playlistJson ({ { "mode", "never" } }, 2)), 1);
    never.shown (*never.pick (Reason::Start, {}, all));
    REQUIRE_FALSE (never.tick (5.0, false));
    REQUIRE_FALSE (never.pick (Reason::Timer, {}, all));
    REQUIRE (never.pick (Reason::Next, {}, all));

    // videosequence: a video waits for its end
    Runner videos (*parse (playlistJson ({ { "delay", 0.01 }, { "videosequence", true } }, 2)), 1);
    REQUIRE_FALSE (videos.tick (5.0, true));
    REQUIRE (videos.tick (5.0, false));
    REQUIRE (videos.videoEndedMovesOn ());
}

TEST_CASE ("Playlist state carries over between runs") {
    const auto definition = *parse (playlistJson ({ { "delay", 10 }, { "order", "sorted" } }, 4));
    Runner first (definition, 1);
    const auto item = first.pick (Reason::Start, {}, all);
    first.shown (*item);
    REQUIRE_FALSE (first.tick (4.0, false));
    const auto saved = savedStateFromJson (toJson (first.save ()));
    REQUIRE (saved);
    REQUIRE (saved->current.file == item->file);

    // the same wallpaper comes back, and the time closed counts
    Runner again (definition, 2, saved, 60.0);
    REQUIRE (again.pick (Reason::Start, {}, all)->file == item->file);
    REQUIRE (again.elapsedSeconds () == 64.0);

    // when its turn ran out while closed, the next one shows
    Runner later (definition, 2, saved, 3600.0);
    REQUIRE (later.pick (Reason::Start, {}, all)->file != item->file);
    REQUIRE (later.elapsedSeconds () < 600.0);

    // the state of another playlist is not used
    auto other = *saved;
    other.name = "another";
    Runner fresh (definition, 2, other, 0.0);
    REQUIRE (fresh.elapsedSeconds () == 0.0);

    // a logon playlist moves on at every start
    const auto logon = *parse (playlistJson ({ { "mode", "logon" }, { "order", "sorted" } }, 3));
    Runner session (logon, 1);
    const auto shown = session.pick (Reason::Start, {}, all);
    session.shown (*shown);
    Runner nextSession (logon, 1, session.save (), 10.0);
    REQUIRE (nextSession.pick (Reason::Start, {}, all)->file != shown->file);
}

TEST_CASE ("Glass shatter pieces cover the screen") {
    std::mt19937 rng (11);
    for (const float aspect : { 1.0f, 16.0f / 9.0f, 21.0f / 9.0f }) {
	const auto shards = WallpaperEngine::Render::glassShards (rng, aspect);
	REQUIRE (shards.size () % 3 == 0);
	float area = 0.0f;
	std::set<std::tuple<float, float, float>> centers;
	for (size_t i = 0; i < shards.size (); i += 3) {
	    const auto& a = shards[i].position;
	    const auto& b = shards[i + 1].position;
	    const auto& c = shards[i + 2].position;
	    area += std::abs ((b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y)) * 0.5f;
	    centers.insert ({ shards[i].center.x, shards[i].center.y, shards[i].center.z });
	    for (int k = 0; k < 3; k++) {
		const auto& v = shards[i + k];
		// texture coordinates follow the screen, v from the top
		REQUIRE (std::abs (v.texcoord.x - (v.position.x / aspect * 0.5f + 0.5f)) < 1e-5f);
		REQUIRE (std::abs (v.texcoord.y - (0.5f - v.position.y * 0.5f)) < 1e-5f);
		REQUIRE (
		    (v.position.z == 0.0f || std::abs (v.position.z + 0.003f) < 1e-6f
		     || std::abs (v.position.z + 0.006f) < 1e-6f)
		);
	    }
	}
	// the pieces tile the screen exactly
	REQUIRE (std::abs (area - 4.0f * aspect) < 1e-3f * aspect);
	REQUIRE (centers.size () >= 35);
	REQUIRE (centers.size () <= 46);
    }
}
