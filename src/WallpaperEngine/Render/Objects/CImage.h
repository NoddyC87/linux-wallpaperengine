#pragma once

#include "WallpaperEngine/Render/PuppetRig.h"
#include <list>

#include "CRenderable.h"
#include "WallpaperEngine/Render/CObject.h"
#include "WallpaperEngine/Render/Objects/Effects/CPass.h"
#include "WallpaperEngine/Render/Wallpapers/CScene.h"

#include "WallpaperEngine/Render/Shaders/Shader.h"

#include "../TextureProvider.h"

#include <glm/vec3.hpp>
#include <vector>

using namespace WallpaperEngine;
using namespace WallpaperEngine::Render;
namespace WallpaperEngine::Render::Objects::Effects {
class CMaterial;
class CPass;
} // namespace WallpaperEngine::Render::Objects::Effects

namespace WallpaperEngine::Render::Objects {
class CImage final : public CRenderable {
    friend CObject;

public:
    /**
     * The layer's own targets follow the size the scene is drawn at instead of the layer's size:
     * for the scene-sized layer that draws the glow (bloom), which works on the frame itself
     */
    void followSceneSize () const;
    CImage (Wallpapers::CScene& scene, const Image& image);
    ~CImage () override;

    void setup () override;
    void render () override;
    /** The animations and skeleton of the layer's puppet; null when it has none */
    [[nodiscard]] PuppetRig* getPuppetRig () const { return this->m_puppetRig.get (); }
    /** Once per frame: refreshes the layer's texture; a video that nothing shows for a while is held */
    void updateTexture ();
    /**
     * The pass drawing a material right now: the layer's own (`effect` null) or the one of an
     * effect's `index`-th material step. Null while that step is not part of the chain.
     */
    [[nodiscard]] Effects::CPass* findPass (const ImageEffect* effect, int index) const;
    /** The scene data of the layer's passes changed: build the chain again before the next frame */
    void chainChanged () { this->m_chainChanged = true; }
    [[nodiscard]] bool isOwnVisible () const override;

    /** From the layer's own space (its quad is `getSize` wide and high about its middle) to where it is drawn */
    [[nodiscard]] const glm::mat4& getDrawMatrix () const { return this->m_drawMatrix; }
    [[nodiscard]] const Image& getImage () const;
    [[nodiscard]] glm::vec2 getSize () const;

    [[nodiscard]] GLuint getSceneSpacePosition () const;
    [[nodiscard]] GLuint getCopySpacePosition () const;
    [[nodiscard]] GLuint getPassSpacePosition () const;
    [[nodiscard]] GLuint getTexCoordCopy () const;
    [[nodiscard]] GLuint getTexCoordPass () const;

    [[nodiscard]] const float& getBrightness () const override;
    [[nodiscard]] const float& getUserAlpha () const override;
    [[nodiscard]] const float& getAlpha () const override;
    [[nodiscard]] const glm::vec3& getColor () const override;
    [[nodiscard]] const glm::vec4& getColor4 () const override;
    [[nodiscard]] const glm::vec3& getCompositeColor () const override;

    /**
     * Performs a ping-pong on the available framebuffers to be able to continue rendering things to them
     *
     * @param drawTo The framebuffer to use
     * @param asInput The last texture used as output (if needed)
     */
    void pinpongFramebuffer (std::shared_ptr<const CFBO>* drawTo, std::shared_ptr<const TextureProvider>* asInput);

protected:
    void setupPasses ();

    void updateScreenSpacePosition ();

public:
    struct ResolvedTransform {
	glm::vec3 origin;
	glm::vec3 scale;
	float angle;
    };

    /** World transform of any scene object: its own origin/scale/angle folded onto its parents'. */
    [[nodiscard]] static ResolvedTransform
    resolveTransform (const Wallpapers::CScene& scene, const WallpaperEngine::Data::Model::Object& object);

protected:
    [[nodiscard]] ResolvedTransform resolveTransform (const WallpaperEngine::Data::Model::Object& object) const;

private:
    bool loadPuppetMesh (const glm::vec2& size);
    void updatePuppetPositionBuffer (const glm::vec2& size);
    /** Moves the puppet's mesh with the animations playing on it; once a frame */
    void animatePuppet ();
    void setupPuppetGeometryCallback (Effects::CPass* pass) const;
    ResolvedTransform updateGeometryBuffers ();
    [[nodiscard]] glm::vec2 resolveGeometrySize (float sceneWidth, float sceneHeight, glm::vec3& origin) const;
    void updateScenePosition (
	const glm::vec3& origin, const glm::vec2& size, const glm::vec3& scale, float sceneWidth, float sceneHeight
    );
    void uploadGeometryBuffers (const glm::vec2& size);
    void applyQuadInset (float& x, float& y, float& width, float& height) const;
    [[nodiscard]] uint32_t getLayerTextureFlags () const;
    [[nodiscard]] bool shouldRenderFinalPass (bool isLastPass) const;
    bool configurePassTarget (
	Effects::CPass* pass, std::shared_ptr<const CFBO>& drawTo,
	const std::shared_ptr<const TextureProvider>& asInput, std::shared_ptr<const TextureProvider>& effectInput,
	bool& inTargetEffectSequence
    );

    GLuint m_sceneSpacePosition;
    GLuint m_copySpacePosition;
    GLuint m_passSpacePosition;
    GLuint m_texcoordCopy;
    GLuint m_texcoordPass;
    GLuint m_puppetSpacePosition = GL_NONE;
    GLuint m_puppetTexCoord = GL_NONE;
    GLuint m_puppetIndices = GL_NONE;
    GLsizei m_puppetIndexCount = 0;
    bool m_hasPuppetMesh = false;
    std::vector<GLfloat> m_puppetRawPositions = {};
    /** Where the vertices lie in the flat picture, and the layer size the texture coordinates were made for */
    std::vector<GLfloat> m_puppetRestPositions = {};
    glm::vec2 m_puppetTexCoordSize = glm::vec2 (0.0f);
    /** The puppet's model (mesh, skeleton, animations) and how far each animation layer has played */
    Data::Parsers::MdlFile m_puppetModel = {};
    std::unique_ptr<PuppetRig> m_puppetRig;

    glm::mat4 m_modelViewProjectionScreen = {};
    glm::mat4 m_modelViewProjectionPass = {};
    glm::mat4 m_modelViewProjectionCopy = {};
    glm::mat4 m_modelViewProjectionScreenInverse = {};
    /**
     * What the layer's effects are told about where the layer is (g_Effect* uniforms). Wallpaper
     * Engine scales the layer's matrices by half its size, so a -1 to 1 square stands for the
     * layer: shaders map the pointer into the layer with the inverse, and screen-space effects
     * (god rays, shine) find the screen from a pass's -1 to 1 quad. The pass that draws the layer
     * into the scene keeps the unscaled model and projection, as it draws the layer's own quad.
     */
    glm::mat4 m_effectModel = glm::mat4 (1.0f);
    glm::mat4 m_effectProjection = glm::mat4 (1.0f);
    glm::mat4 m_effectProjectionInverse = glm::mat4 (1.0f);
    glm::mat4 m_modelViewProjectionPassInverse = {};
    glm::mat4 m_modelViewProjectionCopyInverse = {};

    glm::mat4 m_modelMatrix = {};
    glm::mat4 m_viewProjectionMatrix = {};

    std::shared_ptr<const CFBO> m_mainFBO = nullptr;
    std::shared_ptr<const CFBO> m_subFBO = nullptr;
    std::shared_ptr<const CFBO> m_currentMainFBO = nullptr;
    std::shared_ptr<const CFBO> m_currentSubFBO = nullptr;

    const Image& m_image;

    std::vector<Effects::CPass*> m_passes = {};
    struct EffectPassEntry {
	/** Null for the layer's own material */
	const ImageEffect* effect;
	int index;
	Effects::CPass* pass;
    };
    std::vector<EffectPassEntry> m_effectPasses = {};
    bool m_chainChanged = false;
    /** Frames since the layer was last visible */
    int m_unseenFrames = 0;
    std::vector<MaterialPassUniquePtr> m_virtualPassess = {};
    /** Per pass: its result becomes the input of the next pass (see setup) */
    std::vector<bool> m_passFlips = {};
    /** Effect "swap" steps: exchange two targets before the pass with this index is drawn */
    struct TargetSwap {
	size_t beforePass;
	std::shared_ptr<const CFBO> first;
	std::shared_ptr<const CFBO> second;
    };
    std::vector<TargetSwap> m_swaps = {};
    /** Binding lists with the bindings left out whose conditions do not hold */
    std::list<TextureMap> m_filteredBinds = {};
    /** Which effects were switched on when the passes were built */
    std::vector<bool> m_effectVisibility = {};
    [[nodiscard]] std::vector<bool> effectVisibility () const;
    void rebuildPasses ();

    glm::vec4 m_pos = {};
    glm::vec3 m_sceneCenter = {};
    glm::vec2 m_size = {};

    bool m_initialized = false;

    struct {
	struct {
	    MaterialUniquePtr material;
	    ImageEffectPassOverrideUniquePtr override;
	} colorBlending;
    } m_materials;
    glm::mat4 m_drawMatrix = glm::mat4 (1.0f);
};
} // namespace WallpaperEngine::Render::Objects
