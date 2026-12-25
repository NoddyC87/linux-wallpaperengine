#include "EngineProperties.h"

#include <algorithm>
#include <set>
#include <stdexcept>

namespace WallpaperEngine::Application::EngineProperties {
namespace {
    bool truthy (const std::string& value) { return value == "1" || value == "true" || value == "True"; }

    std::optional<float> number (const std::string& value) {
	try {
	    size_t used = 0;
	    const float out = std::stof (value, &used);
	    return used > 0 ? std::optional (out) : std::nullopt;
	} catch (const std::exception&) {
	    return std::nullopt;
	}
    }
} // namespace

bool isEngineKey (const std::string& name) {
    static const std::set<std::string> keys = {
	"alignment",  "alignmentposition",
	"alignmentx", "alignmenty",
	"alignmentz", "alignmentfliph",
	"rate",       "volume",
	"wec_e",      "wec_brs",
	"wec_con",    "wec_sa",
	"wec_hue",    "wcc_v",
	"wcc_amt",    "cameraparallax",
	"wpebars",
    };
    return keys.contains (name);
}

bool apply (const std::string& name, const std::string& value, Values& values) {
    using Scaling = Render::WallpaperState::TextureUVsScaling;
    auto& display = values.display;
    const auto set = [&value] (float& target) {
	if (const auto parsed = number (value)) {
	    target = *parsed;
	}
    };

    if (name == "alignment") {
	// the engine's fit modes: 0 cover, 1 fit, 2 stretch, 3 free, 4 zoom
	if (const auto mode = number (value)) {
	    switch (static_cast<int> (*mode)) {
		case 1:
		    values.scaling = Scaling::ZoomFitUVs;
		    break;
		case 2:
		    values.scaling = Scaling::StretchUVs;
		    break;
		case 3:
		    values.scaling = Scaling::FreeUVs;
		    break;
		case 4:
		    values.scaling = Scaling::LensUVs;
		    break;
		default:
		    values.scaling = Scaling::ZoomFillUVs;
		    break;
	    }
	}
    } else if (name == "alignmentposition") {
	set (display.alignPosition);
    } else if (name == "alignmentx") {
	set (display.alignX);
    } else if (name == "alignmenty") {
	set (display.alignY);
    } else if (name == "alignmentz") {
	// the zoom in percent; a small number is taken as a factor (how Windows stores it is not known)
	if (const auto zoom = number (value)) {
	    display.alignZoom = *zoom <= 10.0f ? *zoom * 100.0f : *zoom;
	}
    } else if (name == "alignmentfliph") {
	display.flip = truthy (value);
    } else if (name == "rate") {
	set (display.rate);
    } else if (name == "volume") {
	if (const auto volume = number (value)) {
	    values.volume = std::clamp (*volume / 100.0f, 0.0f, 1.0f);
	}
    } else if (name == "wec_e") {
	display.colourEnabled = truthy (value);
    } else if (name == "wec_brs") {
	set (display.brightness);
    } else if (name == "wec_con") {
	set (display.contrast);
    } else if (name == "wec_sa") {
	set (display.saturation);
    } else if (name == "wec_hue") {
	set (display.hue);
    } else if (name == "wcc_v") {
	display.lut = value == "None" || value == "none" ? "" : value;
    } else if (name == "wcc_amt") {
	set (display.lutAmount);
    } else if (name == "wpebars") {
	if (const auto mode = number (value)) {
	    display.bars = std::clamp (static_cast<int> (*mode), 0, 3);
	}
    } else if (name == "cameraparallax") {
	values.parallax = truthy (value);
    } else {
	return false;
    }
    return true;
}
} // namespace WallpaperEngine::Application::EngineProperties
