#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <random>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

/**
 * Wallpaper Engine's playlists: the JSON shape, the five modes, the two orders and the state kept
 * between runs. The rules follow the Windows program; where it was not possible to tell exactly
 * what it does, the choice made here is noted.
 */
namespace WallpaperEngine::Application::Playlist {
/** When a playlist changes wallpaper by itself */
enum class Mode { Logon = 0, Timer = 1, Daytime = 2, DayOfWeek = 3, Never = 4 };

[[nodiscard]] const char* modeName (Mode mode);

/** Transition ids besides 0..26 */
constexpr int TransitionNone = -1;
/** "None (reduce flicker)": no animation, the old picture stays until the new wallpaper is ready */
constexpr int TransitionStill = -2;
constexpr int TransitionRandom = -3;
constexpr int TransitionCount = 27;

/** A playlist's or the wallpaper browser's transition settings */
struct Transition {
    int id = TransitionNone;
    /** Duration in milliseconds */
    int timeMs = 500;
    /** Ids a random transition picks from; empty is all of them */
    std::vector<int> pool;
};

/**
 * Parses `transition`, `transitiontime` and `transitionpool` from a settings object: `true` is
 * fade (0), `false` is -2, "none" -1, "random" -3, any other string a number; a time that is not a
 * number is 500 ms.
 */
[[nodiscard]] Transition parseTransition (const nlohmann::json& settings);

/** The transition to play now: none (-1), still (-2) or 0..26, picking from the pool when random */
[[nodiscard]] int chooseTransition (const Transition& transition, std::mt19937& rng);

struct Item {
    /** The wallpaper: a folder, a project.json or a web address */
    std::string file;
    /** Daytime mode: where this item's part of the day ends, 0..1 */
    float daytimeEnd = 0.0f;
    /** Name of the saved property preset the item plays with */
    std::string preset;
    /** That preset's values, filled in by whoever wrote the playlist */
    std::map<std::string, std::string> properties;

    /** Items are the same wallpaper when file and preset match */
    [[nodiscard]] bool same (const Item& other) const { return file == other.file && preset == other.preset; }
};

struct Settings {
    /** Minutes between changes in timer mode; 0 (the value when the key is missing) never changes */
    double delayMinutes = 0.0;
    /** "sorted"; anything else is random */
    bool sorted = false;
    Mode mode = Mode::Timer;
    /** Timer mode: a video wallpaper changes when it ends instead of by the timer */
    bool videoSequence = false;
    /** The timer runs while the wallpaper is paused */
    bool updateOnPause = false;
    /** Timer mode: always start with the first item */
    bool beginFirst = false;
    /** With beginFirst: the first item plays at startup only */
    bool playIntro = false;
    Transition transition;
};

struct Definition {
    std::string name;
    Settings settings;
    std::vector<Item> items;
    /**
     * Where each item's turn ends: fractions of the day in daytime mode, days of the week in
     * dayofweek mode (an item past the seventh never plays); empty in the other modes
     */
    std::vector<float> thresholds;
};

/**
 * Parses a playlist: `{ "name", "settings": {...}, "items": [ "<file>" | { "file", "daytimeend",
 * "preset", "properties" } ] }`. `properties` is ours: the preset's values as strings.
 *
 * @param resolve Turns an item's file into the one to use; an empty result drops the item
 * @return Nothing when fewer than two items remain: that is not a playlist
 */
[[nodiscard]] std::optional<Definition> parse (
    const nlohmann::json& playlist, const std::function<std::string (const std::string&)>& resolve = nullptr
);

/** The local time as the modes read it */
struct Clock {
    /** Minutes since midnight */
    int minuteOfDay = 0;
    /** Days since the locale's first day of the week, 0..6 */
    int dayOfWeek = 0;
};

[[nodiscard]] Clock localClock ();

/** Why an item is being chosen */
enum class Reason {
    /** The playlist was just set up: at startup, or opened */
    Start,
    /** The timer ran out (and, in daytime and dayofweek modes, the regular check) */
    Timer,
    /** A video wallpaper ended */
    VideoEnded,
    /** "Next wallpaper" */
    Next,
};

/** What is kept between runs for one playlist */
struct SavedState {
    std::string name;
    int index = 0;
    Item current;
    std::vector<Item> pool;
    double elapsedSeconds = 0.0;
};

[[nodiscard]] nlohmann::json toJson (const SavedState& state);
[[nodiscard]] std::optional<SavedState> savedStateFromJson (const nlohmann::json& json);

/** One playlist playing on one screen */
class Runner {
public:
    /**
     * @param saved The state of the last run; it is used only when it belongs to a playlist of the
     *              same name
     * @param downtimeSeconds How long the program was closed since that state was written; it counts
     *                        towards the timer
     */
    Runner (Definition definition, uint32_t seed, const std::optional<SavedState>& saved = std::nullopt,
	    double downtimeSeconds = 0.0);

    /**
     * Chooses the item to show.
     *
     * @param usable Whether an item's file can be shown; unusable items are skipped
     * @return The item, or nothing when the mode keeps what is showing (this may return the item
     *         that is already showing: the caller compares)
     */
    [[nodiscard]] std::optional<Item>
    pick (Reason reason, const Clock& clock, const std::function<bool (const std::string&)>& usable);

    /**
     * Lets time pass while the playlist plays.
     *
     * @param seconds Time since the last call; at most five seconds count, as on Windows
     * @param showingVideo The current wallpaper is a video
     * @return Whether the timer says it is time for the next item
     */
    [[nodiscard]] bool tick (double seconds, bool showingVideo);

    /** A video wallpaper ended: whether that moves the playlist on */
    [[nodiscard]] bool videoEndedMovesOn () const;

    /** Whether a video wallpaper should play once (and report its end) instead of looping */
    [[nodiscard]] bool videoPlaysOnce () const;

    /** The item is now showing; the timer starts again unless it is the item resumed from the last run */
    void shown (const Item& item);

    /** Starts the timer again, as opening a playlist does */
    void resetTimer () { this->m_elapsed = 0.0; }

    [[nodiscard]] SavedState save () const;
    [[nodiscard]] const Definition& definition () const { return this->m_definition; }
    [[nodiscard]] const std::optional<Item>& current () const { return this->m_current; }
    [[nodiscard]] double elapsedSeconds () const { return this->m_elapsed; }
    [[nodiscard]] int index () const { return this->m_index; }

    /** Seconds until the timer moves on, or nothing when it does not run */
    [[nodiscard]] std::optional<double> remainingSeconds () const;

private:
    [[nodiscard]] bool timerRuns () const;
    [[nodiscard]] std::optional<Item> pickSorted (const std::function<bool (const std::string&)>& usable);
    [[nodiscard]] std::optional<Item> pickRandom (const std::function<bool (const std::string&)>& usable);
    void refillPool ();

    Definition m_definition;
    std::mt19937 m_rng;
    int m_index = 0;
    std::vector<Item> m_pool;
    std::optional<Item> m_current;
    /** An item from the last run to show again at startup */
    std::optional<Item> m_resume;
    /** The last pick resumed the item of the last run, whose time goes on */
    bool m_resumed = false;
    double m_elapsed = 0.0;
    /** Start with item 0 (beginfirst) */
    bool m_firstPending = false;
    /** The intro (item 0 with playintro) is playing */
    bool m_introPlaying = false;
};
} // namespace WallpaperEngine::Application::Playlist
