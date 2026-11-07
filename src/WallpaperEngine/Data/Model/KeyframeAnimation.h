#pragma once

#include <unordered_set>
#include <vector>

#include <glm/glm.hpp>

namespace WallpaperEngine::Data::Model {
class DynamicValue;

/**
 * Wallpaper Engine timeline ("keyframe") animation of a value:
 *   {"value": 0.3, "animation": {"c0": [{"frame": 0, "value": 0.3, "back": {...}, "front": {...}}, ...],
 *                                "options": {"fps": 30, "length": 7200, "mode": "loop", "wraploop": true}}}
 * One channel per component (c0 = x, c1 = y, ...). Keyframes with Bezier handles are eased
 * (smoothstep); without handles they interpolate linearly.
 */
struct Keyframe {
    float frame = 0.0f;
    float value = 0.0f;
    bool eased = false;
};

struct KeyframeAnimation {
    enum class Mode { Loop, Mirror, Single };

    std::vector<std::vector<Keyframe>> channels;
    float fps = 30.0f;
    float length = 0.0f;
    Mode mode = Mode::Loop;
    bool wrapLoop = true;

    /** Value of every channel at the given time in seconds (unused channels are 0). */
    [[nodiscard]] glm::vec4 evaluate (float seconds) const;

private:
    [[nodiscard]] float evaluateChannel (const std::vector<Keyframe>& keys, float frame) const;
};

/**
 * Dynamic values with a timeline animation. The render loop calls tick () once per frame so
 * uniforms (which point straight at a value's storage) see the animated value.
 */
class AnimationRegistry {
public:
    static void add (DynamicValue* value);
    static void remove (DynamicValue* value);
    static void tick (float seconds);

private:
    static std::unordered_set<DynamicValue*>& values ();
};
} // namespace WallpaperEngine::Data::Model
