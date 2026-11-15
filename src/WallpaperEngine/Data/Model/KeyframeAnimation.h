#pragma once

#include <functional>
#include <string>
#include <unordered_set>
#include <vector>

#include <glm/glm.hpp>

namespace WallpaperEngine::Data::Model {
class DynamicValue;

/**
 * Wallpaper Engine timeline ("keyframe") animation of a value:
 *   {"value": 0.3, "animation": {"c0": [{"frame": 0, "value": 0.3, "back": {...}, "front": {...}}, ...],
 *                                "options": {"fps": 30, "length": 7200, "mode": "loop", "wraploop": true}}}
 * One channel per component (c0 = x, c1 = y, ...). Between two keys the value follows a cubic
 * Bezier curve whose inner control points are the keys' handles; without handles that is a
 * straight line.
 */
struct Keyframe {
    int frame = 0;
    float value = 0.0f;
    /** Hold the previous key's value until this key is reached */
    bool step = false;
    /** Handle towards the previous key, x in half-segments (usually negative), y in value units */
    glm::vec2 back = { 0.0f, 0.0f };
    /** Handle towards the next key */
    glm::vec2 front = { 0.0f, 0.0f };
    bool hasFront = false;
};

struct AnimationEvent {
    /** Seconds from the start of the animation */
    float time = 0.0f;
    std::string name;
};

struct KeyframeAnimation {
    enum class Mode { Loop, Mirror, Single };

    /** Where one user of the animation is in it */
    struct Playback {
	float position = 0.0f;
	/** Mirror mode, on the way back */
	bool reversing = false;
	bool paused = false;
	/** Single mode, reached the end */
	bool finished = false;
	/** Speed factor scripts set */
	float rate = 1.0f;
    };

    using EventSink = std::function<void (const std::string& name)>;

    std::vector<std::vector<Keyframe>> channels;
    float fps = 30.0f;
    /** Length in frames */
    int length = 0;
    Mode mode = Mode::Loop;
    /** The end of the loop runs back into the first key instead of holding the last one */
    bool wrapLoop = false;
    bool random = false;
    bool startPaused = false;
    std::string name;
    std::vector<AnimationEvent> events;

    /** Seconds; 0 when the options do not describe a playable animation */
    [[nodiscard]] float duration () const;

    /**
     * Call once after filling `channels`: drops keys beyond `length`, and with `wrapLoop`
     * closes the loop with a copy of the first key at `length`
     */
    void prepare ();

    /** Moves `playback` on by `dt` seconds, calling `sink` for every event passed on the way */
    void advance (Playback& playback, float dt, const EventSink& sink = {}) const;

    /** Value of every channel at a position in seconds (unused channels are 0) */
    [[nodiscard]] glm::vec4 valueAt (float position) const;

    /** Value of every channel `seconds` after the start, played from the beginning */
    [[nodiscard]] glm::vec4 evaluate (float seconds) const;

    /** The curve between two neighbouring keys at a whole frame, as Wallpaper Engine solves it */
    [[nodiscard]] static float solve (const Keyframe& from, const Keyframe& to, int frame);

private:
    [[nodiscard]] float atFrame (size_t channel, int frame) const;

    /** Value per whole frame for each channel, filled on first use */
    mutable std::vector<std::vector<float>> m_frames;
};

/**
 * Dynamic values with a timeline animation. The render loop calls tick () once per frame so
 * uniforms (which point straight at a value's storage) see the animated value.
 */
class AnimationRegistry {
public:
    static void add (DynamicValue* value);
    static void remove (DynamicValue* value);
    /** @param seconds scene time; each value moves on by the time since its own last tick */
    static void tick (float seconds);

    /** Called for every animation event passed (the script phase listens here) */
    static std::function<void (DynamicValue& value, const std::string& name)> onEvent;
    /** Also told about every animation event (each scene's scripts listen); returns the way to stop */
    static std::function<void ()> listen (std::function<void (DynamicValue& value, const std::string& name)> listener);
    static void fire (DynamicValue& value, const std::string& name);

private:
    static std::unordered_set<DynamicValue*>& values ();
};
} // namespace WallpaperEngine::Data::Model
