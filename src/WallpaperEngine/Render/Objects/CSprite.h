#pragma once

#include "WallpaperEngine/Render/Objects/CRenderable.h"

namespace WallpaperEngine::Render::Objects {
/**
 * A sprite layer: a picture at a point of a 3D scene that always faces the camera (a sun, a
 * flare). It is as strong as the share of it that nothing nearer hides: that share is measured
 * every frame by drawing its outline at the far end of the depth range and counting what passes.
 */
class CSprite final : public CRenderable {
public:
    CSprite (Wallpapers::CScene& scene, const SpriteLayer& sprite);
    ~CSprite () override;

    void setup () override;
    void render () override;

    [[nodiscard]] const float& getBrightness () const override { return this->m_one; }
    [[nodiscard]] const float& getUserAlpha () const override { return this->m_one; }
    [[nodiscard]] const float& getAlpha () const override { return this->m_alpha; }
    [[nodiscard]] const glm::vec3& getColor () const override { return this->m_white; }
    [[nodiscard]] const glm::vec4& getColor4 () const override { return this->m_white4; }
    [[nodiscard]] const glm::vec3& getCompositeColor () const override { return this->m_white; }

    /** Half the side of the square, in the layer's own units (the sprite shaders' own constant) */
    static constexpr float HalfSize = 0.25f;

private:
    /** The share of the sprite's square nothing nearer covers, 0 to 1 */
    [[nodiscard]] float measureVisible ();

    const SpriteLayer& m_sprite;
    std::shared_ptr<FBOProvider> m_passFBOProvider;
    Effects::CPass* m_pass = nullptr;
    GLuint m_vao = GL_NONE;
    GLuint m_vertices = GL_NONE;
    GLint m_previousVao = 0;
    GLuint m_probeProgram = GL_NONE;
    GLuint m_probeVao = GL_NONE;
    GLuint m_queries[2] = { GL_NONE, GL_NONE };

    glm::mat4 m_modelMatrix = glm::mat4 (1.0f);
    glm::mat4 m_viewProjection = glm::mat4 (1.0f);
    glm::mat4 m_mvp = glm::mat4 (1.0f);
    glm::mat4 m_mvpInverse = glm::mat4 (1.0f);

    float m_alpha = 1.0f;
    float m_one = 1.0f;
    glm::vec3 m_white = glm::vec3 (1.0f);
    glm::vec4 m_white4 = glm::vec4 (1.0f);
};
} // namespace WallpaperEngine::Render::Objects
