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
    [[nodiscard]] float getWidth () const;
    [[nodiscard]] float getHeight () const;
    [[nodiscard]] float getFov () const;
    [[nodiscard]] float getNearZ () const;
    [[nodiscard]] float getFarZ () const;

private:
    float m_width;
    float m_height;
    bool m_isOrthogonal = false;
    glm::mat4 m_projection = {};
    /** The projection without zoom */
    glm::mat4 m_baseProjection = {};
    glm::mat4 m_lookat = {};
    glm::vec2 m_pan = { 0.0f, 0.0f };
    const SceneData::Camera& m_camera;
    Wallpapers::CScene& m_scene;
};
} // namespace WallpaperEngine::Render
