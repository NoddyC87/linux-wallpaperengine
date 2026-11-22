#pragma once

#include <map>
#include <string>
#include <vector>

#include <glm/glm.hpp>

namespace WallpaperEngine::Render {
/**
 * How many lights of each kind a scene's materials are built for ("lightconfig" in the scene
 * file). Lights beyond these numbers are not seen by materials.
 */
struct LightCounts {
    int point = 0;
    int spot = 0;
    int tube = 0;
    int directional = 0;

    [[nodiscard]] bool any () const { return this->point + this->spot + this->tube + this->directional > 0; }
};

/** A light as the scene has it this frame */
struct LightInput {
    enum Kind { Point = 0, Spot = 1, Tube = 2, Directional = 3 };
    Kind kind = Point;
    bool shadow = false;
    bool cookie = false;
    /** Where the light is and how it is turned */
    glm::mat4 world = glm::mat4 (1.0f);
    glm::vec3 colour = glm::vec3 (0.0f);
    float intensity = 0.0f;
    float radius = 1.0f;
    float exponent = 2.0f;
    /** Spot lights: half angles in degrees between which the light fades out */
    float innerCone = 20.0f;
    float outerCone = 30.0f;
    /** Tube lights: the far end of the tube, in the light's own space */
    glm::vec3 controlPoint = glm::vec3 (2.0f, 0.0f, 0.0f);
};

/**
 * The lights of a scene as lit materials read them: one list per value and kind of light, each
 * as long as the scene's count for that kind.
 */
struct LightBuffer {
    std::vector<glm::vec4> pointColor, pointOrigin;
    std::vector<glm::vec4> spotColor, spotOrigin, spotDirection, spotExponent;
    std::vector<glm::vec4> tubeColor, tubeOriginA, tubeOriginB;
    std::vector<glm::vec4> directionalColor, directionalDirection;

    /** Makes every list as long as the counts say, all zero */
    void resize (const LightCounts& counts);
    /**
     * Fills the lists from the scene's visible lights. Lights are taken kind by kind; within a
     * kind those with a shadow or a cookie come first, then the nearest along `reference` (the
     * way the camera looks). Lights past a kind's count are left out; unused places are dark.
     */
    void fill (const LightCounts& counts, std::vector<LightInput> lights, const glm::vec3& reference);

    /** The order `fill` takes lights in: indices into `lights` */
    [[nodiscard]] static std::vector<size_t> order (const std::vector<LightInput>& lights, const glm::vec3& reference);
    /** The switches materials are compiled with for these counts (LIGHTS_POINT, ...) */
    static void combos (const LightCounts& counts, std::map<std::string, int>& combos);
    /**
     * The shader text materials ask for with "#require LightingV1": the lists above and the
     * function that adds up the light of every light, built on the functions of Wallpaper
     * Engine's own lighting header.
     */
    [[nodiscard]] static std::string shaderModule (const LightCounts& counts);
};
} // namespace WallpaperEngine::Render
