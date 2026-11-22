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
