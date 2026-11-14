#pragma once

#include "WallpaperEngine/Data/JSON.h"
#include "WallpaperEngine/Data/Model/KeyframeAnimation.h"
#include "WallpaperEngine/Data/Model/Types.h"

#include <memory>

namespace WallpaperEngine::Data::Parsers {
using json = WallpaperEngine::Data::JSON::JSON;
using namespace WallpaperEngine::Data::Model;

class DynamicValueParser {
public:
    static Model::DynamicValueUniquePtr parse (const json& data, const Properties& properties, bool expectColor);
    /**
     * Reads the "animation" object of a value. Returns nullptr when Wallpaper Engine would
     * reject it (no "options", missing or non-positive "length" / "fps", no keys).
     * @param staticValue the sibling "value", used by "relative" animations
     */
    static std::shared_ptr<Model::KeyframeAnimation> parseAnimation (const json& anim, const json& staticValue);
};
}