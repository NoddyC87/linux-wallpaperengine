#pragma once

#include <memory>
#include <vector>

#include "WallpaperEngine/Render/Objects/CRenderable.h"

namespace WallpaperEngine::Render::Objects {
/**
 * A 3D model layer: the meshes of a compiled model, each drawn with its own material.
 * Skeletons and animations are not played yet: a model with them is drawn in its rest pose.
 */
class CModel final : public CRenderable {
public:
    CModel (Wallpapers::CScene& scene, const ModelLayer& model);
    ~CModel () override;

    void setup () override;
    void render () override;

    [[nodiscard]] const ModelLayer& getModel () const { return this->m_model; }
    /** The first material of the model that could be read; null when none could */
    [[nodiscard]] static const Material* firstMaterial (const ModelLayer& model);

    [[nodiscard]] const float& getBrightness () const override { return this->m_one; }
    [[nodiscard]] const float& getUserAlpha () const override { return this->m_one; }
    [[nodiscard]] const float& getAlpha () const override { return this->m_one; }
    [[nodiscard]] const glm::vec3& getColor () const override { return this->m_white; }
    [[nodiscard]] const glm::vec4& getColor4 () const override { return this->m_white4; }
    [[nodiscard]] const glm::vec3& getCompositeColor () const override { return this->m_white; }

private:
    /** One pass of one mesh's material, with the mesh's values wired to that pass's shader */
    struct Draw {
	Effects::CPass* pass = nullptr;
	GLuint vao = GL_NONE;
	GLint previousVao = 0;
    };
    struct Part {
	GLuint vertices = GL_NONE;
	GLuint indices = GL_NONE;
	GLsizei indexCount = 0;
	GLenum indexType = GL_UNSIGNED_SHORT;
	std::vector<std::unique_ptr<Draw>> draws;
    };

    const ModelLayer& m_model;
    std::shared_ptr<FBOProvider> m_passFBOProvider;
    std::vector<Part> m_parts;

    glm::mat4 m_modelMatrix = glm::mat4 (1.0f);
    glm::mat4 m_viewProjection = glm::mat4 (1.0f);
    glm::mat4 m_mvp = glm::mat4 (1.0f);
    glm::mat4 m_mvpInverse = glm::mat4 (1.0f);

    float m_one = 1.0f;
    glm::vec3 m_white = glm::vec3 (1.0f);
    glm::vec4 m_white4 = glm::vec4 (1.0f);
};
} // namespace WallpaperEngine::Render::Objects
