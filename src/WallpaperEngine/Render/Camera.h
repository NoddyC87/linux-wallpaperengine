#pragma once

#include "WallpaperEngine/Render/Wallpapers/CScene.h"
#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include "WallpaperEngine/Data/Model/Wallpaper.h"

namespace WallpaperEngine::Render::Wallpapers {
class CScene;
}

namespace WallpaperEngine::Render {
using namespace WallpaperEngine::Data::Model;

class Camera {
public:
    Camera (Wallpapers::CScene& scene, const SceneData::Camera& camera);
    ~Camera ();

    void setOrthogonalProjection (const float width, const float height);
    /**
     * A 3D scene's camera, for a picture `width` by `height` pixels.
     * @param reverseDepth near things get depth 1 and far things 0, as Wallpaper Engine draws
     */
    void setPerspectiveProjection (float width, float height, bool reverseDepth);
    /**
     * Wallpaper Engine's perspective projection (near is depth 1, far is depth 0), for a camera
     * looking down -z. `fov` is the vertical angle in degrees.
     */
    [[nodiscard]] static glm::mat4 reversePerspective (float fov, float aspect, float nearz, float farz);
    /** Applies the scene's zoom and camera shake for this frame; `time` is scene time in seconds */
    void update (float time);
    /** Moves the view of an orthographic scene: scene units, y up (scripts move the camera) */
    void setPan (const glm::vec2& pan) { this->m_pan = pan; }

    /**
     * Camera shake as Wallpaper Engine computes it: the offset of the camera, in scene units
     * with y up, for a scene `sceneHeight` units tall (orthographic scenes only move in x and y)
     */
    [[nodiscard]] static glm::vec2
    shakeOffset (float time, float speed, float amplitude, float roughness, float sceneHeight);

    /** Where a camera is on its paths at some time */
    struct PathPlace {
	glm::vec3 eye = glm::vec3 (0.0f);
	glm::vec3 center = glm::vec3 (0.0f, 0.0f, -1.0f);
	glm::vec3 up = glm::vec3 (0.0f, 1.0f, 0.0f);
	float zoom = 1.0f;
	/** Which path, and seconds into it */
	size_t path = 0;
	float time = 0.0f;
	/** How far the picture is faded to black around a change of path: 0 not at all, 1 black */
	float fade = 0.0f;
    };
    /**
     * Paths play one after the other and start again after the last. Between two timed places
     * the camera eases out of the first and into the second. False when there is no path.
     */
    [[nodiscard]] static bool placeOnPaths (const std::vector<CameraPath>& paths, float time, PathPlace& place);
    /** How long the picture takes to fade in at the start of a path and out at its end */
    static constexpr float FadeSeconds = 1.0f;

    /** A camera layer takes the camera over this frame; `fov` in degrees */
    void follow (const glm::vec3& eye, const glm::vec3& center, const glm::vec3& up, float fov, float zoom);
    /** Back to the scene's own camera */
    void release () { this->m_following = false; }
    /** How far the picture is faded to black this frame (camera paths with "camerafade") */
    [[nodiscard]] float getFade () const { return this->m_fade; }
    /** The angle of view of a 3D scene this frame, in degrees */
    [[nodiscard]] float getCurrentFov () const { return this->m_currentFov; }

    /**
     * The line of sight through a point of the picture (`pointer`: 0-1 across and up it), for a
     * 3D scene: where it starts and which way it goes (length 1)
     */
    void pointerRay (const glm::vec2& pointer, glm::vec3& origin, glm::vec3& direction) const;
    /**
     * Where a line (`origin` + t * `direction`) first meets a box: false when it misses it or the
     * box is behind the start. `t` is 0 when the line starts inside the box.
     */
    [[nodiscard]] static bool rayHitsBox (
	const glm::vec3& origin, const glm::vec3& direction, const glm::vec3& boxMin, const glm::vec3& boxMax, float& t
    );
    /**
     * For layers of a flat scene that are drawn with depth ("perspective"): the scene's view with
     * things nearer than the scene's plane (z above 0) growing and farther ones shrinking, as
     * seen with a vertical angle of view of `fov` degrees. The plane itself is where it always is.
     */
    [[nodiscard]] glm::mat4 getFlatPerspective (float fov) const;

    [[nodiscard]] const glm::vec3& getCenter () const;
    [[nodiscard]] const glm::vec3& getEye () const;
    [[nodiscard]] const glm::vec3& getUp () const;
    [[nodiscard]] const glm::mat4& getProjection () const;
    [[nodiscard]] const glm::mat4& getLookAt () const;
    [[nodiscard]] Wallpapers::CScene& getScene () const;
    [[nodiscard]] bool isOrthogonal () const;
    /** Where the camera is, for shaders (g_EyePosition) */
    [[nodiscard]] const glm::vec3* getEyePosition () const { return &this->m_eyePosition; }
    [[nodiscard]] const glm::vec3* getViewRight () const { return &this->m_viewRight; }
    [[nodiscard]] const glm::vec3* getViewUp () const { return &this->m_viewUp; }
    [[nodiscard]] const glm::vec3* getViewForward () const { return &this->m_viewForward; }
    [[nodiscard]] const glm::mat4* getViewProjection () const { return &this->m_viewProjection; }
    [[nodiscard]] float getWidth () const;
    [[nodiscard]] float getHeight () const;
    [[nodiscard]] float getFov () const;
    [[nodiscard]] float getNearZ () const;
    [[nodiscard]] float getFarZ () const;

private:
    float m_width;
    float m_height;
    bool m_isOrthogonal = false;
    bool m_reverseDepth = false;
    bool m_following = false;
    PathPlace m_followed = {};
    float m_followedFov = 50.0f;
    float m_fade = 0.0f;
    float m_currentFov = 50.0f;
    glm::vec3 m_eyePosition = { 0.0f, 0.0f, 2000.0f };
    glm::vec3 m_viewRight = { 1.0f, 0.0f, 0.0f };
    glm::vec3 m_viewUp = { 0.0f, 1.0f, 0.0f };
    glm::vec3 m_viewForward = { 0.0f, 0.0f, -1.0f };
    glm::mat4 m_viewProjection = glm::mat4 (1.0f);
    glm::mat4 m_projection = {};
    /** The projection without zoom */
    glm::mat4 m_baseProjection = {};
    glm::mat4 m_lookat = {};
    glm::vec2 m_pan = { 0.0f, 0.0f };
    const SceneData::Camera& m_camera;
    Wallpapers::CScene& m_scene;
};
} // namespace WallpaperEngine::Render
