#pragma once

#include <algorithm>
#include <cmath>
#include <glm/glm.hpp>
#include <string>

namespace WallpaperEngine::Render {
/**
 * Wallpaper Engine's per-wallpaper display options: flip, the colour options (brightness,
 * contrast, saturation, hue; 0-100 with 50 = unchanged, as its presets store them in wec_*) and
 * the playback rate in percent. Applied when the finished wallpaper is drawn to the screen, so
 * they work the same for scenes, videos and web wallpapers.
 */
struct DisplayOptions {
    bool flip = false;
    float brightness = 50.0f;
    float contrast = 50.0f;
    float saturation = 50.0f;
    float hue = 50.0f;
    float rate = 100.0f;
    /**
     * Where the wallpaper sits when it does not fill the screen exactly, 0-100 as Wallpaper
     * Engine stores them: `alignPosition` picks the part kept by cover and fit (50 = centred),
     * `alignX` / `alignY` place the free and zoom modes, `alignZoom` is the zoom mode's
     * magnification in percent.
     */
    float alignPosition = 50.0f;
    float alignX = 50.0f;
    float alignY = 50.0f;
    float alignZoom = 100.0f;
    /**
     * What fills the bands a wallpaper leaves when it does not cover the screen (fit, and free or
     * zoom when the wallpaper is smaller than the screen): 0 the scene's clear colour (what
     * Wallpaper Engine does), 1 black, 2 the wallpaper's edge pixels repeated outwards, 3 a blurred
     * colour taken from the edge. Not one of Wallpaper Engine's options: stored as `wpebars`.
     */
    int bars = 0;
    /**
     * Colour lookup table filter: the name of a table in `materials/lut` (empty: none) and how
     * much of it is mixed in, in percent.
     */
    std::string lut;
    float lutAmount = 100.0f;
    /** Wallpaper Engine's "show colour options" switch (`wec_e`): off leaves the colours as they are */
    bool colourEnabled = true;

    [[nodiscard]] bool colourNeutral () const {
	return !colourEnabled || (brightness == 50.0f && contrast == 50.0f && saturation == 50.0f && hue == 50.0f);
    }

    /**
     * The colour options as the engine's colour correction shader takes them:
     * x = brightness, y = contrast, z = saturation (1 = unchanged), w = hue offset in turns.
     */
    [[nodiscard]] glm::vec4 colourParams () const {
	if (!colourEnabled) {
	    return { 1.0f, 1.0f, 1.0f, 0.0f };
	}
	return {
	    glm::clamp (brightness, 0.0f, 100.0f) / 50.0f,
	    glm::clamp (contrast, 0.0f, 100.0f) / 50.0f,
	    glm::clamp (saturation, 0.0f, 100.0f) / 50.0f,
	    (glm::clamp (hue, 0.0f, 100.0f) - 50.0f) / 100.0f,
	};
    }

    [[nodiscard]] static glm::vec3 rgbToHsv (const glm::vec3& rgb) {
	const float high = std::max (rgb.r, std::max (rgb.g, rgb.b));
	const float low = std::min (rgb.r, std::min (rgb.g, rgb.b));
	const float chroma = high - low;
	float h = 0.0f;
	if (chroma > 1e-10f) {
	    if (high == rgb.r) {
		h = (rgb.g - rgb.b) / chroma;
	    } else if (high == rgb.g) {
		h = 2.0f + (rgb.b - rgb.r) / chroma;
	    } else {
		h = 4.0f + (rgb.r - rgb.g) / chroma;
	    }
	    h /= 6.0f;
	    h -= std::floor (h);
	}
	return { h, chroma / (high + 1e-10f), high };
    }

    [[nodiscard]] static glm::vec3 hsvToRgb (const glm::vec3& hsv) {
	const auto channel = [&hsv] (const float shift) {
	    const float t = hsv.x + shift;
	    const float k = glm::clamp (std::abs ((t - std::floor (t)) * 6.0f - 3.0f) - 1.0f, 0.0f, 1.0f);
	    return hsv.z * (1.0f + hsv.y * (k - 1.0f));
	};
	return { channel (0.0f), channel (2.0f / 3.0f), channel (1.0f / 3.0f) };
    }

    /**
     * The colour options applied to one colour, as the shader does it: contrast is a mix with mid
     * grey, then value is scaled by the brightness, saturation by the saturation and the hue is
     * shifted, all in HSV. Not clamped.
     */
    [[nodiscard]] glm::vec3 applyColour (glm::vec3 rgb) const {
	if (this->colourNeutral ()) {
	    return rgb;
	}
	const glm::vec4 params = this->colourParams ();
	rgb = glm::mix (glm::vec3 (0.5f), rgb, params.y);
	glm::vec3 hsv = rgbToHsv (rgb);
	hsv.z *= params.x;
	hsv.y *= params.z;
	hsv.x += params.w;
	return hsvToRgb (hsv);
    }
};

/**
 * Reads a volume of RGB floats (x fastest, then y, then z) at `coordinate` (0-1 on each axis)
 * the way a clamped, linearly filtered texture is read.
 */
[[nodiscard]] inline glm::vec3 sampleVolume (const float* data, const glm::ivec3& size, const glm::vec3& coordinate) {
    const glm::vec3 position
	= glm::clamp (coordinate * glm::vec3 (size) - 0.5f, glm::vec3 (0.0f), glm::vec3 (size) - 1.0f);
    const glm::ivec3 low (glm::floor (position));
    const glm::ivec3 high = glm::min (low + 1, size - 1);
    const glm::vec3 t = position - glm::vec3 (low);
    const auto texel = [data, &size] (const int x, const int y, const int z) {
	const float* p = data + (static_cast<size_t> (z) * size.y + y) * size.x * 3 + static_cast<size_t> (x) * 3;
	return glm::vec3 (p[0], p[1], p[2]);
    };
    const auto row
	= [&] (const int y, const int z) { return glm::mix (texel (low.x, y, z), texel (high.x, y, z), t.x); };
    const auto slice = [&] (const int z) { return glm::mix (row (low.y, z), row (high.y, z), t.y); };
    return glm::mix (slice (low.z), slice (high.z), t.z);
}
} // namespace WallpaperEngine::Render
