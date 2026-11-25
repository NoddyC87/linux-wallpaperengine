#pragma once

#include <memory>
#include <vector>

#include "WallpaperEngine/Render/Objects/CRenderable.h"
#include "WallpaperEngine/Render/PuppetRig.h"

namespace WallpaperEngine::Render::Objects {
/**
 * A 3D model layer: the meshes of a compiled model, each drawn with its own material.
 * A model with a skeleton plays its animation layers; its meshes are moved by the bones on the
 * processor before they are drawn.
 */
class CModel final : public CRenderable {
public:
    CModel (Wallpapers::CScene& scene, const ModelLayer& model);
    ~CModel () override;

    void setup () override;
    void render () override;

    [[nodiscard]] const ModelLayer& getModel () const { return this->m_model; }
    /** The model's animations and skeleton; null when it has no bones */
    [[nodiscard]] PuppetRig* getRig () const { return this->m_rig.get (); }
    /** The layer's meshes or materials were replaced: everything that draws them is made again */
    void rebuild ();
    /** Lets go of everything that draws the model (before its meshes or materials are replaced) */
    void release ();
    /**
     * The numbers of one mesh changed and nothing else: they are sent to the graphics card.
     * A mesh that grew, or whose layout changed, needs `rebuild`.
     */
    void meshChanged (size_t mesh, bool vertices, bool indices);
    /**
     * Draws the model's shape only, for a shadow picture: with the program in use, whose value
     * 0 is the place of a vertex, and whose matrix at `matrixLocation` takes it to the view
     */
    void drawDepth (GLint matrixLocation, const glm::mat4& viewProjection);
    /** The pass of the model's materials in the order they are drawn (mesh by mesh); null past the last */
    [[nodiscard]] Effects::CPass* findPass (int index) const;
    /** The box around the model in the layer's own space; false when the model has none */
    [[nodiscard]] static bool bounds (const ModelLayer& model, glm::vec3& boxMin, glm::vec3& boxMax);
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
	GLsizei indexCount = 0;
	GLenum indexType = GL_UNSIGNED_SHORT;
    };
    struct Part {
	/** Which mesh of the model */
	size_t mesh = 0;
	size_t vertexBytes = 0;
	size_t indexBytes = 0;
	GLuint vertices = GL_NONE;
	GLuint indices = GL_NONE;
	/** The mesh with nothing but its places wired, for shadow pictures */
	GLuint depthVao = GL_NONE;
	GLsizei indexCount = 0;
	GLenum indexType = GL_UNSIGNED_SHORT;
	std::vector<std::unique_ptr<Draw>> draws;
    };

    void build ();
    /** Plays the model's animations on by a frame and moves its meshes with its bones */
    void animate ();

    const ModelLayer& m_model;
    std::shared_ptr<FBOProvider> m_passFBOProvider;
    std::vector<Part> m_parts;
    std::unique_ptr<PuppetRig> m_rig;

    glm::mat4 m_modelMatrix = glm::mat4 (1.0f);
    glm::mat4 m_viewProjection = glm::mat4 (1.0f);
    glm::mat4 m_mvp = glm::mat4 (1.0f);
    glm::mat4 m_mvpInverse = glm::mat4 (1.0f);

    float m_one = 1.0f;
    glm::vec3 m_white = glm::vec3 (1.0f);
    glm::vec4 m_white4 = glm::vec4 (1.0f);
};
} // namespace WallpaperEngine::Render::Objects
