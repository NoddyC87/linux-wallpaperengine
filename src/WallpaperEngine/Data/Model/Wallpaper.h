#pragma once

#include <memory>

#include <glm/glm.hpp>
#include <utility>

#include "Object.h"
#include "Types.h"
#include "WallpaperEngine/Data/Utils/TypeCaster.h"

namespace WallpaperEngine::Data::Model {
using namespace WallpaperEngine::Data::Utils;

struct WallpaperData {
    std::string filename;
    Project& project;
};

class Wallpaper : public TypeCaster, public WallpaperData {
public:
    explicit Wallpaper (WallpaperData data) noexcept : TypeCaster (), WallpaperData (std::move (data)) { };
    ~Wallpaper () override = default;
};

class Video final : public Wallpaper {
public:
    explicit Video (WallpaperData data) noexcept : Wallpaper (std::move (data)) { }

    ~Video () override = default;
};

class Web final : public Wallpaper {
public:
    explicit Web (WallpaperData data) noexcept : Wallpaper (std::move (data)) { }

    ~Web () override = default;
};

/** One place of the camera on a path */
struct CameraKey {
    float time = 0.0f;
    glm::vec3 eye = glm::vec3 (0.0f);
    glm::vec3 center = glm::vec3 (0.0f, 0.0f, -1.0f);
    glm::vec3 up = glm::vec3 (0.0f, 1.0f, 0.0f);
    float zoom = 1.0f;
};

/** A move of the camera; the paths of a scene play one after the other, for ever */
struct CameraPath {
    float duration = 0.0f;
    std::vector<CameraKey> keys;
};

struct SceneData {
    struct {
	UserSettingUniquePtr ambient;
	UserSettingUniquePtr skylight;
	UserSettingUniquePtr clear;
	/** When false the frame is not cleared, so layers leave trails */
	UserSettingUniquePtr clearEnabled;
    } colors;
    /**
     * Camera configuration
     */
    struct Camera {
	/** Enable fade effect */
	UserSettingUniquePtr fade;
	/** Used by the software to allow the users to preview the background or not? */
	bool preview;

	/**
	 * Bloom effect configuration
	 */
	struct {
	    /** If bloom is enabled or not */
	    UserSettingUniquePtr enabled;
	    /** Bloom's strength to pass onto the shader */
	    UserSettingUniquePtr strength;
	    /** Bloom's threshold to pass onto the shader */
	    UserSettingUniquePtr threshold;
	    /**
	     * HDR scenes: how strong the glow is, how bright a pixel must be to glow, how gently
	     * the glow sets in below that (a fraction of the threshold), how far it spreads, and
	     * over how many halvings of the picture
	     */
	    UserSettingUniquePtr hdrStrength;
	    UserSettingUniquePtr hdrThreshold;
	    UserSettingUniquePtr hdrFeather;
	    UserSettingUniquePtr hdrScatter;
	    int hdrIterations = 8;
	    /** Colour the bloom is multiplied by */
	    UserSettingUniquePtr tint;
	} bloom;
	/**
	 * Parallax effect configuration
	 */
	struct {
	    UserSettingUniquePtr enabled;
	    UserSettingUniquePtr amount;
	    UserSettingUniquePtr delay;
	    UserSettingUniquePtr mouseInfluence;
	} parallax;

	/**
	 * Shake effect configuration
	 */
	struct {
	    UserSettingUniquePtr enabled;
	    UserSettingUniquePtr amplitude;
	    UserSettingUniquePtr roughness;
	    UserSettingUniquePtr speed;
	} shake;

	/** Magnification about the centre of the scene (orthographic scenes) */
	UserSettingUniquePtr zoom;

	/**
	 * Position configuration
	 */
	struct {
	    glm::vec3 center;
	    glm::vec3 eye;
	    glm::vec3 up;
	} configuration;

	/** The camera follows these when there are any, and `configuration` is not used */
	std::vector<CameraPath> paths;

	/**
	 * Projection information
	 */
	struct {
	    int width;
	    int height;
	    bool isAuto;
	    /** A 3D scene: no fixed size, drawn with a perspective camera */
	    bool perspective;
	    UserSettingUniquePtr nearz;
	    UserSettingUniquePtr farz;
	    UserSettingUniquePtr fov;
	} projection;
    } camera;

    /** Forces particle systems read; parsed here, not used by the renderer yet */
    struct {
	UserSettingUniquePtr gravityDirection;
	UserSettingUniquePtr gravityStrength;
	UserSettingUniquePtr windEnabled;
	UserSettingUniquePtr windDirection;
	UserSettingUniquePtr windStrength;
    } environment;

    /** Fog by distance from the camera and by height; the shaders that have fog apply it */
    struct Fog {
	UserSettingUniquePtr enabled;
	UserSettingUniquePtr color;
	UserSettingUniquePtr start;
	UserSettingUniquePtr end;
	UserSettingUniquePtr startDensity;
	UserSettingUniquePtr endDensity;
    };
    Fog fogDistance;
    Fog fogHeight;
    /**
     * How many lights of each kind materials are built for ("lightconfig"); the last five say how
     * many of them have shadows or a cookie (a picture the light shines through)
     */
    struct LightConfig {
	int point = 0;
	int spot = 0;
	int tube = 0;
	int directional = 0;
	int spotShadow = 0;
	int spotCookie = 0;
	int spotShadowCookie = 0;
	int directionalShadow = 0;
	int pointShadow = 0;
    };
    LightConfig lightConfig;
    /** 3D scenes: blended layers are drawn after the others, farthest first */
    bool transparentSorting = false;
    /** The angle of view while a 2D scene is shown in perspective (not used yet) */
    float perspectiveOverrideFov = 0.0f;

    /** Draw layers by their "sortorder" instead of the order they are listed in */
    bool customSortOrder = false;
    /** An HDR scene: colours may be brighter than white until the glow has been taken from them */
    bool hdr = false;
    /** Seconds between redraws (not honoured yet) */
    float refreshDelay = 0.0f;
    bool spritesheetRefreshSync = false;
    /** Materials to load before the first frame */
    std::vector<std::string> precache;

    ObjectList objects;
};

class Scene final : public Wallpaper, public SceneData {
public:
    explicit Scene (WallpaperData data, SceneData sceneData) noexcept :
	Wallpaper (std::move (data)), SceneData (std::move (sceneData)) { }

    ~Scene () override = default;
};
} // namespace WallpaperEngine::Data::Model
