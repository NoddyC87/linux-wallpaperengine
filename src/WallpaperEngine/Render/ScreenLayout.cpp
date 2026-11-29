#include "ScreenLayout.h"

namespace WallpaperEngine::Render::ScreenLayout {
namespace {
    // a part in whole pixels: x, y, width, height
    void split (
	const std::string& name, const glm::ivec4& rect, const nlohmann::json& splits, const glm::ivec2& size,
	std::map<std::string, glm::vec4>& out, const int depth
    ) {
	const auto entry = splits.find (name);
	const bool splitHere = depth < 16 && entry != splits.end () && entry->is_object ()
	    && entry->contains ("position") && (*entry)["position"].is_number ();
	const float position = splitHere ? (*entry)["position"].get<float> () : 0.0f;

	if (!splitHere || position <= 0.0f || position >= 1.0f) {
	    // the screen itself is never a part of its own
	    if (depth > 0) {
		out[name] = glm::vec4 (rect) / glm::vec4 (size.x, size.y, size.x, size.y);
	    }
	    return;
	}

	const bool vertical = entry->contains ("direction") && (*entry)["direction"].is_number_integer ()
	    && (*entry)["direction"].get<int> () == 1;
	glm::ivec4 first = rect;
	glm::ivec4 second = rect;
	if (vertical) {
	    const int cut = static_cast<int> (position * static_cast<float> (rect.w));
	    first.w = cut;
	    second.y = rect.y + cut;
	    second.w = rect.w - cut;
	} else {
	    const int cut = static_cast<int> (position * static_cast<float> (rect.z));
	    first.z = cut;
	    second.x = rect.x + cut;
	    second.z = rect.z - cut;
	}
	split (name + "/L", first, splits, size, out, depth + 1);
	split (name + "/R", second, splits, size, out, depth + 1);
    }
} // namespace

std::map<std::string, glm::vec4>
splitScreen (const std::string& screen, const glm::ivec2& size, const nlohmann::json& splits) {
    std::map<std::string, glm::vec4> parts;
    if (!splits.is_object () || size.x <= 0 || size.y <= 0) {
	return parts;
    }
    split (screen, { 0, 0, size.x, size.y }, splits, size, parts, 0);
    return parts;
}
} // namespace WallpaperEngine::Render::ScreenLayout
