#pragma once

#include <glm/vec4.hpp>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "Types.h"

namespace WallpaperEngine::Data::Model {
enum PassCommandType { Command_Copy = 0, Command_Swap = 1 };

/**
 * One requirement of a "conditions" list: an option of the effect instance compared with a
 * number. An option the instance does not set counts as 0.
 */
struct EffectCondition {
    enum class Operator { Equal, GreaterOrEqual, Greater, LessOrEqual, Less };

    std::string combo;
    Operator op = Operator::Equal;
    int value = 0;
};

using EffectConditions = std::vector<EffectCondition>;

/** True when every condition holds for the given options */
[[nodiscard]] bool conditionsHold (const EffectConditions& conditions, const ComboMap& combos);

struct FBO {
    std::string name;
    /** Format name as written: rgba8888, rg1616f, r16f, r8, rgba_backbuffer, rgb_backbuffer... */
    std::string format;
    /** The layer's size is divided by this */
    float scale;
    /** Not shared with other effects that name a target the same way */
    bool unique;
    /** Fixed size instead of the layer's (each optional) */
    std::optional<int> width = std::nullopt;
    std::optional<int> height = std::nullopt;
    /** Longest side in pixels, the other side following the aspect ratio */
    std::optional<int> fit = std::nullopt;
    /** Colour the target starts with (and returns to when an effect function clears it) */
    std::optional<glm::vec4> clear = std::nullopt;
    /** Sampling outside 0-1 repeats instead of clamping */
    bool repeat = false;
    /** The target only exists when these hold */
    EffectConditions conditions = {};
};

struct EffectPass {
    /** The material to use for this effect's pass */
    std::optional<MaterialUniquePtr> material;
    /** Texture bindings for this effect's pass */
    TextureMap binds;
    /** The command this material executes (if specified) */
    std::optional<PassCommandType> command;
    /** The source this material renders from (if specified) */
    std::optional<std::string> source;
    /** The target this material renders to (if specified) */
    std::optional<std::string> target;
    /** The pass is left out unless these hold */
    EffectConditions conditions = {};
    /** Conditions of single bindings, by texture slot */
    std::map<int, EffectConditions> bindConditions = {};
    /** The result of this pass becomes the input of the passes after it */
    bool compose = false;
};

struct Effect {
    /** Effect's name for the UI */
    std::string name;
    /** Effect's description for the UI */
    std::string description;
    /** Effect's group for the UI */
    std::string group;
    /** Effect's preview project */
    std::string preview;
    /** Effect's dependencies */
    std::vector<std::string> dependencies;
    /** The different passes for this effect */
    std::vector<EffectPassUniquePtr> passes;
    /** The fbos declared by this effect */
    std::vector<FBOUniquePtr> fbos;
};
} // namespace WallpaperEngine::Data::Model