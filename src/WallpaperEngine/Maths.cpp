#include "Maths.h"

using namespace WallpaperEngine::Maths;

float WallpaperEngine::Maths::randomUnit (std::mt19937& rng) {
    // Wallpaper Engine's mapping: the top 24 bits of a draw, so 0 <= u < 1 in steps of 2^-24
    return static_cast<float> (rng () >> 8) * 5.9604645e-8f;
}

float WallpaperEngine::Maths::randomFloat (std::mt19937& rng, float min, float max) {
    return min + (max - min) * randomUnit (rng);
}

glm::vec3 WallpaperEngine::Maths::randomVec3 (std::mt19937& rng, const glm::vec3& min, const glm::vec3& max) {
    return glm::vec3 (
	randomFloat (rng, min.x, max.x), randomFloat (rng, min.y, max.y), randomFloat (rng, min.z, max.z)
    );
}

// Helper: Linear interpolation
float WallpaperEngine::Maths::lerp (float t, float a, float b) { return a + t * (b - a); }

// Helper: Fade value change over lifetime
float WallpaperEngine::Maths::fadeValue (float life, float startTime, float endTime, float startValue, float endValue) {
    if (life <= startTime) {
	return startValue;
    } else if (life >= endTime) {
	return endValue;
    } else {
	float t = (life - startTime) / (endTime - startTime);
	return lerp (t, startValue, endValue);
    }
}