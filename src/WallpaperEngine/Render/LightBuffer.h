#pragma once

#include <map>
#include <string>
#include <vector>

#include <glm/glm.hpp>

namespace WallpaperEngine::Render {
/**
 * How many lights of each kind a scene's materials are built for ("lightconfig" in the scene
 * file), and how many of them have a shadow or a cookie (a picture the light shines through).
 * Lights beyond these numbers are not seen by materials.
 */
struct LightCounts {
    int point = 0;
    int spot = 0;
    int tube = 0;
    int directional = 0;
    /** Of the spot lights: with a shadow, with a cookie, with both */
    int spotShadow = 0;
    int spotCookie = 0;
    int spotShadowCookie = 0;
    int directionalShadow = 0;
    int pointShadow = 0;
    /** 0: no shadows are drawn; 1 to 4: how fine they are */
    int shadowQuality = 0;

    [[nodiscard]] bool any () const { return this->point + this->spot + this->tube + this->directional > 0; }
    [[nodiscard]] bool shadows () const {
	return this->spotShadow + this->spotShadowCookie + this->directionalShadow + this->pointShadow > 0;
    }
    /** Views that spot lights with a shadow or cookie and the three ranges of directional shadows need */
    [[nodiscard]] int projections () const {
	return this->spotShadowCookie + this->spotCookie + this->spotShadow + 3 * this->directionalShadow;
    }
    /** Squares of the shadow picture: one per shadowed spot light, range and point light */
    [[nodiscard]] int tiles () const {
	return this->spotShadowCookie + this->spotShadow + 3 * this->directionalShadow + this->pointShadow;
    }
    /**
     * The counts as the scene file gives them, for a shadow quality. Without shadows the shadow
     * counts are none and spot lights with shadow and cookie count as lights with a cookie.
     */
    [[nodiscard]] static LightCounts make (
	int point, int spot, int tube, int directional, int spotShadow, int spotCookie, int spotShadowCookie,
	int directionalShadow, int pointShadow, int shadowQuality
    );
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
    /** Directional lights: how wide an area each of the three shadow ranges covers */
    glm::vec3 cascades = glm::vec3 (3.0f, 10.0f, 100.0f);
    /** The light shows in the air it passes through: how thick the air is and how fast the glow falls off */
    bool volumetric = false;
    float density = 2.0f;
    float volumetricsExponent = 1.0f;
    /** `lightsourcesize`: the nearest a shadow is seen from, when larger than 0.05 */
    float sourceSize = 0.0f;
};

/** A point or spot light that shows in the air, as the pass that draws the glow needs it */
struct LightVolume {
    bool spot = false;
    glm::vec3 origin = glm::vec3 (0.0f);
    glm::vec3 forward = glm::vec3 (0.0f, 0.0f, -1.0f);
    glm::vec3 colour = glm::vec3 (0.0f);
    float intensity = 0.0f;
    float radius = 1.0f;
    /** Cosines of the spot light's inner and outer half angles */
    float innerCos = 1.0f;
    float outerCos = 0.0f;
    float density = 2.0f;
    float exponent = 1.0f;
    /** The light has a shadow: its view (spot) or depth numbers (point), and its square of the shadow picture */
    bool shadow = false;
    /** A spot light that shines through the scene's cookie; `seen` is its view then too */
    bool cookie = false;
    glm::mat4 seen = glm::mat4 (0.0f);
    glm::vec4 pointProjection = glm::vec4 (0.0f);
    glm::vec4 square = glm::vec4 (0.0f);
};

/** Where the scene is seen from, for sorting lights and placing directional shadows */
struct LightView {
    glm::vec3 eye = glm::vec3 (0.0f);
    glm::vec3 forward = glm::vec3 (0.0f, 0.0f, -1.0f);
    /** A flat scene: directional shadows stay around the middle of the scene (the origin) */
    bool flat = false;
};

/** The shadow picture: equal squares side by side */
struct ShadowAtlas {
    int tileSize = 0;
    int columns = 0;
    int rows = 0;

    [[nodiscard]] static ShadowAtlas make (const LightCounts& counts);
    [[nodiscard]] int width () const { return this->tileSize * this->columns; }
    [[nodiscard]] int height () const { return this->tileSize * this->rows; }
    /** A square's corner and size in pixels: x, y, size, size */
    [[nodiscard]] glm::vec4 pixels (int tile) const;
    /** The same as fractions of the whole picture */
    [[nodiscard]] glm::vec4 fractions (int tile) const;
};

/** One view the shadow picture is drawn from */
struct ShadowView {
    /** From the scene to the view, ready to draw with */
    glm::mat4 render = glm::mat4 (1.0f);
    /** The part of the picture it fills, in pixels: x, y, width, height */
    glm::vec4 viewport = glm::vec4 (0.0f);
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
    /** From the scene to what a spot light or a directional shadow range sees, and its square */
    std::vector<glm::mat4> shadowProjection;
    std::vector<glm::vec4> shadowProjectionTransform;
    /** Point lights with a shadow: how depth is worked out, and the light's square */
    std::vector<glm::vec4> shadowPointProjection, shadowPointProjectionTransform;
    /** The views to draw into the shadow picture this frame */
    std::vector<ShadowView> views;
    /** The lights that show in the air this frame */
    std::vector<LightVolume> volumes;
    /** How a point light's six shadow views are turned (towards +x, -x, +y, -y, +z, -z) */
    [[nodiscard]] static const glm::mat3* pointFaces ();

    /** Makes every list as long as the counts say, all zero */
    void resize (const LightCounts& counts);
    /**
     * Fills the lists from the scene's visible lights. Lights are taken kind by kind; within a
     * kind those with a shadow or a cookie come first, then the least far along the view. Lights
     * past a kind's count are left out; unused places are dark. Within a list lights with a
     * shadow or cookie have the first places: point and directional lights with a shadow first;
     * spot lights with shadow and cookie, then cookie, then shadow, then the rest.
     */
    void fill (const LightCounts& counts, std::vector<LightInput> lights, const LightView& view);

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
    /** How far the six views of a point light's shadow are drawn into their parts of the square */
    [[nodiscard]] static float pointMargin (int shadowQuality);
};
} // namespace WallpaperEngine::Render
