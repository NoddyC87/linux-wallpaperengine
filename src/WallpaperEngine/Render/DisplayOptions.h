#pragma once

#include <cmath>
#include <glm/glm.hpp>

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

    [[nodiscard]] bool colourNeutral () const {
	return brightness == 50.0f && contrast == 50.0f && saturation == 50.0f && hue == 50.0f;
    }

    /** rgb' = matrix * rgb + offset: hue rotation, then saturation, brightness and contrast */
    void colourTransform (glm::mat3& matrix, glm::vec3& offset) const {
	const float b = glm::clamp (brightness, 0.0f, 100.0f) / 50.0f;
	const float c = glm::clamp (contrast, 0.0f, 100.0f) / 50.0f;
	const float s = glm::clamp (saturation, 0.0f, 100.0f) / 50.0f;
	const float angle = (glm::clamp (hue, 0.0f, 100.0f) - 50.0f) / 50.0f * 3.14159265f;

	// rotate around the grey axis (1,1,1)
	const float cosA = std::cos (angle);
	const float sinA = std::sin (angle);
	const float third = 1.0f / 3.0f;
	const float root = std::sqrt (third);
	const float d = cosA + (1.0f - cosA) * third;
	const float p = third * (1.0f - cosA) + root * sinA;
	const float m = third * (1.0f - cosA) - root * sinA;
	// glm matrices are column-major: mat3 (col0, col1, col2)
	const glm::mat3 hueMatrix (glm::vec3 (d, p, m), glm::vec3 (m, d, p), glm::vec3 (p, m, d));

	// mix towards the luma: every output channel gets (1 - s) * luma + s * channel
	const glm::vec3 luma (0.299f, 0.587f, 0.114f);
	glm::mat3 saturationMatrix (s);
	for (int column = 0; column < 3; column++) {
	    saturationMatrix[column] += glm::vec3 ((1.0f - s) * luma[column]);
	}

	matrix = (c * b) * saturationMatrix * hueMatrix;
	offset = glm::vec3 (0.5f * (1.0f - c));
    }
};
} // namespace WallpaperEngine::Render
