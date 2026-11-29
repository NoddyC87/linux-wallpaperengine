#include "Playlist.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <langinfo.h>

namespace WallpaperEngine::Application::Playlist {
const char* modeName (const Mode mode) {
    switch (mode) {
	case Mode::Logon:
	    return "logon";
	case Mode::Daytime:
	    return "daytime";
	case Mode::DayOfWeek:
	    return "dayofweek";
	case Mode::Never:
	    return "never";
	default:
	    return "timer";
    }
}

namespace {
    int transitionId (const nlohmann::json& value) {
	if (value.is_boolean ()) {
	    return value.get<bool> () ? 0 : TransitionStill;
	}
	if (value.is_number ()) {
	    return value.get<int> ();
	}
	if (value.is_string ()) {
	    const auto text = value.get<std::string> ();
	    if (text == "none") {
		return TransitionNone;
	    }
	    if (text == "random") {
		return TransitionRandom;
	    }
	    // a plain atoi, as Windows parses it ("abc" is fade)
	    return std::atoi (text.c_str ()); // NOLINT(cert-err34-c)
	}
	return TransitionNone;
    }

    std::string propertyText (const nlohmann::json& value) {
	if (value.is_string ()) {
	    return value.get<std::string> ();
	}
	if (value.is_boolean ()) {
	    return value.get<bool> () ? "1" : "0";
	}
	if (value.is_object () && value.contains ("value")) {
	    return propertyText (value["value"]);
	}
	return value.dump ();
    }

    /** Daytime mode: missing ends are spread between their neighbours, and the last item ends the day */
    std::vector<float> daytimeThresholds (const std::vector<Item>& items) {
	std::vector<float> out (items.size (), 0.0f);
	for (size_t i = 0; i < items.size (); i++) {
	    out[i] = std::clamp (items[i].daytimeEnd, 0.0f, 1.0f);
	}
	out.back () = 1.0f;
	int anchor = -1;
	float anchorValue = 0.0f;
	for (int i = 0; i < static_cast<int> (out.size ()); i++) {
	    if (out[i] <= 0.0f) {
		continue;
	    }
	    for (int k = anchor + 1; k < i; k++) {
		out[k] = anchorValue + (out[i] - anchorValue) * static_cast<float> (k - anchor)
		    / static_cast<float> (i - anchor);
	    }
	    anchor = i;
	    anchorValue = out[i];
	}
	return out;
    }

    /** Dayofweek mode: the week split between the first seven items, later items taking the extra days */
    std::vector<float> weekThresholds (const size_t count) {
	const int used = static_cast<int> (std::min<size_t> (count, 7));
	const int share = 7 / used;
	const int extra = 7 % used;
	std::vector<float> out (count, 7.0f);
	int total = 0;
	for (int i = 0; i < used; i++) {
	    total += share + (i >= used - extra ? 1 : 0);
	    out[i] = static_cast<float> (total);
	}
	return out;
    }

    nlohmann::json itemJson (const Item& item) { return { { "file", item.file }, { "preset", item.preset } }; }

    Item itemFromJson (const nlohmann::json& json) {
	Item item;
	if (json.is_object ()) {
	    item.file = json.value ("file", "");
	    item.preset = json.value ("preset", "");
	}
	return item;
    }
} // namespace

Transition parseTransition (const nlohmann::json& settings) {
    Transition out;
    if (!settings.is_object ()) {
	return out;
    }
    if (const auto id = settings.find ("transition"); id != settings.end ()) {
	out.id = transitionId (*id);
    }
    if (const auto time = settings.find ("transitiontime"); time != settings.end () && time->is_number ()) {
	out.timeMs = std::max (0, time->get<int> ());
    }
    if (const auto pool = settings.find ("transitionpool"); pool != settings.end () && pool->is_array ()) {
	for (const auto& entry : *pool) {
	    const int id = transitionId (entry);
	    if (id >= 0 && id < TransitionCount) {
		out.pool.push_back (id);
	    }
	}
    }
    return out;
}

int chooseTransition (const Transition& transition, std::mt19937& rng) {
    if (transition.id != TransitionRandom) {
	return std::min (transition.id, TransitionCount - 1);
    }
    if (transition.pool.empty ()) {
	return std::uniform_int_distribution<int> (0, TransitionCount - 1) (rng);
    }
    return transition.pool[std::uniform_int_distribution<size_t> (0, transition.pool.size () - 1) (rng)];
}

std::optional<Definition>
parse (const nlohmann::json& playlist, const std::function<std::string (const std::string&)>& resolve) {
    if (!playlist.is_object ()) {
	return std::nullopt;
    }
    Definition out;
    out.name = playlist.value ("name", "");

    const auto settings = playlist.find ("settings");
    if (settings != playlist.end () && settings->is_object ()) {
	const auto delay = settings->find ("delay");
	out.settings.delayMinutes = delay != settings->end () && delay->is_number () ? delay->get<double> () : 0.0;
	out.settings.sorted = settings->value ("order", "") == "sorted";
	const std::string mode = settings->contains ("mode") && (*settings)["mode"].is_string ()
	    ? (*settings)["mode"].get<std::string> ()
	    : "";
	out.settings.mode = mode == "logon" ? Mode::Logon
	    : mode == "daytime"             ? Mode::Daytime
	    : mode == "dayofweek"           ? Mode::DayOfWeek
	    : mode == "never"               ? Mode::Never
					    : Mode::Timer;
	const auto flag = [&settings] (const char* key) {
	    const auto value = settings->find (key);
	    return value != settings->end () && value->is_boolean () && value->get<bool> ();
	};
	out.settings.videoSequence = flag ("videosequence");
	out.settings.updateOnPause = flag ("updateonpause");
	out.settings.beginFirst = out.settings.mode == Mode::Timer && flag ("beginfirst");
	out.settings.playIntro = out.settings.beginFirst && flag ("playintro");
	out.settings.transition = parseTransition (*settings);
    } else {
	// Windows keeps the value its settings start with when there is no settings object
	out.settings.delayMinutes = 60.0;
    }
    if (out.settings.mode != Mode::Timer) {
	out.settings.delayMinutes = 0.0;
    }

    if (const auto items = playlist.find ("items"); items != playlist.end () && items->is_array ()) {
	for (const auto& entry : *items) {
	    Item item;
	    if (entry.is_string ()) {
		item.file = entry.get<std::string> ();
	    } else if (entry.is_object () && entry.contains ("file") && entry["file"].is_string ()) {
		item.file = entry["file"].get<std::string> ();
		if (entry.contains ("daytimeend") && entry["daytimeend"].is_number ()) {
		    item.daytimeEnd = entry["daytimeend"].get<float> ();
		}
		item.preset = entry.value ("preset", "");
		if (entry.contains ("properties") && entry["properties"].is_object ()) {
		    for (const auto& [name, value] : entry["properties"].items ()) {
			item.properties[name] = propertyText (value);
		    }
		}
	    } else {
		continue;
	    }
	    if (resolve) {
		item.file = resolve (item.file);
	    }
	    if (!item.file.empty ()) {
		out.items.push_back (std::move (item));
	    }
	}
    }
    if (out.items.size () < 2) {
	return std::nullopt;
    }

    if (out.settings.mode == Mode::Daytime) {
	out.thresholds = daytimeThresholds (out.items);
    } else if (out.settings.mode == Mode::DayOfWeek) {
	out.thresholds = weekThresholds (out.items.size ());
    }
    return out;
}

Clock localClock () {
    const std::time_t now = std::time (nullptr);
    std::tm local {};
    localtime_r (&now, &local);
    // the locale's first day of the week (0 Sunday); Monday where the locale does not say
    int firstDay = 1;
#ifdef _NL_TIME_FIRST_WEEKDAY
    // glibc: 1 is the day _NL_TIME_WEEK_1STDAY names, which is a Sunday in every shipped locale
    const int first = static_cast<unsigned char> (*nl_langinfo (_NL_TIME_FIRST_WEEKDAY));
    if (first >= 1 && first <= 7) {
	firstDay = first - 1;
    }
#endif
    return { local.tm_hour * 60 + local.tm_min, (local.tm_wday - firstDay + 7) % 7 };
}

nlohmann::json toJson (const SavedState& state) {
    nlohmann::json pool = nlohmann::json::array ();
    for (const auto& item : state.pool) {
	pool.push_back (itemJson (item));
    }
    return { { "name", state.name },
	     { "index", state.index },
	     { "current", itemJson (state.current) },
	     { "pool", pool },
	     { "elapsed", state.elapsedSeconds } };
}

std::optional<SavedState> savedStateFromJson (const nlohmann::json& json) {
    if (!json.is_object ()) {
	return std::nullopt;
    }
    SavedState out;
    out.name = json.value ("name", "");
    out.index = json.contains ("index") && json["index"].is_number_integer () ? json["index"].get<int> () : 0;
    out.current = itemFromJson (json.value ("current", nlohmann::json::object ()));
    if (json.contains ("pool") && json["pool"].is_array ()) {
	for (const auto& entry : json["pool"]) {
	    out.pool.push_back (itemFromJson (entry));
	}
    }
    out.elapsedSeconds
	= json.contains ("elapsed") && json["elapsed"].is_number () ? std::max (0.0, json["elapsed"].get<double> ()) : 0.0;
    return out;
}

Runner::Runner (Definition definition, const uint32_t seed, const std::optional<SavedState>& saved,
		const double downtimeSeconds) :
    m_definition (std::move (definition)), m_rng (seed) {
    const auto& items = this->m_definition.items;
    const auto& settings = this->m_definition.settings;
    // the saved entries stand for this playlist's items, with their preset values
    const auto known = [&items] (const Item& entry) -> std::optional<Item> {
	const auto found = std::ranges::find_if (items, [&entry] (const Item& item) { return item.same (entry); });
	return found != items.end () ? std::optional<Item> (*found) : std::nullopt;
    };

    if (saved && saved->name == this->m_definition.name) {
	this->m_index = std::max (0, saved->index);
	for (const auto& entry : saved->pool) {
	    if (const auto item = known (entry)) {
		this->m_pool.push_back (*item);
	    }
	}
	this->m_resume = known (saved->current);
	// the time the program was closed counts
	this->m_elapsed = saved->elapsedSeconds + std::max (0.0, downtimeSeconds);
	if (this->timerRuns () && this->m_elapsed >= settings.delayMinutes * 60.0) {
	    // its turn ran out while closed: carry on with the next item (Windows wraps the time; how
	    // exactly is not known)
	    this->m_elapsed = std::fmod (this->m_elapsed, settings.delayMinutes * 60.0);
	    this->m_resume.reset ();
	}
	// a logon playlist moves on every time the program starts
	if (settings.mode == Mode::Logon) {
	    this->m_resume.reset ();
	}
    } else {
	this->m_index = std::uniform_int_distribution<int> (0, static_cast<int> (items.size ()) - 1) (this->m_rng);
    }
    if (settings.beginFirst) {
	this->m_resume.reset ();
	this->m_firstPending = true;
    }
}

bool Runner::timerRuns () const {
    return this->m_definition.settings.mode == Mode::Timer && this->m_definition.settings.delayMinutes >= 0.01;
}

std::optional<Item>
Runner::pick (const Reason reason, const Clock& clock, const std::function<bool (const std::string&)>& usable) {
    const auto& items = this->m_definition.items;
    const auto& settings = this->m_definition.settings;
    const auto ok = [&usable] (const Item& item) { return !usable || usable (item.file); };

    // the clock modes always show the item of the moment
    if (settings.mode == Mode::Daytime || settings.mode == Mode::DayOfWeek) {
	const float now = settings.mode == Mode::Daytime ? static_cast<float> (clock.minuteOfDay) / 1440.0f
							 : static_cast<float> (clock.dayOfWeek);
	size_t chosen = items.size () - 1;
	for (size_t i = 0; i < items.size () && i < this->m_definition.thresholds.size (); i++) {
	    if (now < this->m_definition.thresholds[i]) {
		chosen = i;
		break;
	    }
	}
	return ok (items[chosen]) ? std::optional<Item> (items[chosen]) : std::nullopt;
    }

    if (reason == Reason::Start) {
	if (this->m_firstPending) {
	    this->m_firstPending = false;
	    this->m_index = items.size () > 1 ? 1 : 0;
	    if (ok (items.front ())) {
		this->m_introPlaying = settings.playIntro;
		return items.front ();
	    }
	}
	if (this->m_resume) {
	    Item resume = *std::exchange (this->m_resume, std::nullopt);
	    if (ok (resume)) {
		this->m_resumed = true;
		return resume;
	    }
	}
    } else if (reason == Reason::Timer && (settings.mode == Mode::Logon || settings.mode == Mode::Never)) {
	// these never move on by themselves
	return std::nullopt;
    }

    this->m_introPlaying = false;
    return settings.sorted ? this->pickSorted (usable) : this->pickRandom (usable);
}

std::optional<Item> Runner::pickSorted (const std::function<bool (const std::string&)>& usable) {
    const auto& items = this->m_definition.items;
    const int count = static_cast<int> (items.size ());
    for (int attempt = 0; attempt < count; attempt++) {
	this->m_index %= count;
	// the intro is not part of the round
	if (this->m_definition.settings.playIntro && this->m_index == 0 && count > 1) {
	    this->m_index = 1;
	}
	const Item& item = items[this->m_index++];
	if (!usable || usable (item.file)) {
	    return item;
	}
    }
    return std::nullopt;
}

void Runner::refillPool () {
    const auto& items = this->m_definition.items;
    this->m_pool.clear ();
    for (size_t i = 0; i < items.size (); i++) {
	if (i == 0 && this->m_definition.settings.playIntro && items.size () > 1) {
	    continue;
	}
	this->m_pool.push_back (items[i]);
    }
    // a new round does not start with what is showing
    if (this->m_current && this->m_pool.size () > 1) {
	std::erase_if (this->m_pool, [this] (const Item& item) { return item.same (*this->m_current); });
    }
}

std::optional<Item> Runner::pickRandom (const std::function<bool (const std::string&)>& usable) {
    const auto& items = this->m_definition.items;
    // entries that left the playlist go
    std::erase_if (this->m_pool, [&items] (const Item& entry) {
	return std::ranges::none_of (items, [&entry] (const Item& item) { return item.same (entry); });
    });
    int refills = 0;
    while (true) {
	if (this->m_pool.empty ()) {
	    if (refills++ >= 2) {
		return std::nullopt;
	    }
	    this->refillPool ();
	    if (this->m_pool.empty ()) {
		return std::nullopt;
	    }
	}
	const size_t chosen
	    = std::uniform_int_distribution<size_t> (0, this->m_pool.size () - 1) (this->m_rng);
	Item item = this->m_pool[chosen];
	this->m_pool.erase (this->m_pool.begin () + static_cast<std::ptrdiff_t> (chosen));
	if (!usable || usable (item.file)) {
	    return item;
	}
    }
}

bool Runner::tick (const double seconds, const bool showingVideo) {
    this->m_elapsed += std::clamp (seconds, 0.0, 5.0);
    if (!this->timerRuns ()) {
	return false;
    }
    // a video that changes at its end waits for it
    if (showingVideo && this->videoPlaysOnce ()) {
	return false;
    }
    return this->m_elapsed / 60.0 >= this->m_definition.settings.delayMinutes;
}

bool Runner::videoEndedMovesOn () const { return this->videoPlaysOnce (); }

bool Runner::videoPlaysOnce () const {
    return (this->m_definition.settings.mode == Mode::Timer && this->m_definition.settings.videoSequence)
	|| this->m_introPlaying;
}

void Runner::shown (const Item& item) {
    if (!std::exchange (this->m_resumed, false)) {
	this->m_elapsed = 0.0;
    }
    this->m_current = item;
}

std::optional<double> Runner::remainingSeconds () const {
    if (!this->timerRuns ()) {
	return std::nullopt;
    }
    return std::max (0.0, this->m_definition.settings.delayMinutes * 60.0 - this->m_elapsed);
}

SavedState Runner::save () const {
    SavedState out;
    out.name = this->m_definition.name;
    out.index = this->m_index;
    if (this->m_current) {
	out.current = *this->m_current;
    }
    out.pool = this->m_pool;
    out.elapsedSeconds = this->m_elapsed;
    return out;
}
} // namespace WallpaperEngine::Application::Playlist
