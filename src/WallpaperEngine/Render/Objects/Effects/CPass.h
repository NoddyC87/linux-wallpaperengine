#pragma once

#include <functional>
#include <glm/gtc/type_ptr.hpp>
#include <utility>

#include "../../TextureProvider.h"
#include "WallpaperEngine/Data/Model/Material.h"
#include "WallpaperEngine/Render/CFBO.h"
#include "WallpaperEngine/Render/FBOProvider.h"
#include "WallpaperEngine/Render/Helpers/ContextAware.h"
#include "WallpaperEngine/Render/Shaders/Shader.h"
#include "WallpaperEngine/Render/Shaders/Variables/ShaderVariable.h"

namespace WallpaperEngine::Render::Objects {
class CRenderable;
}

namespace WallpaperEngine::Render::Objects::Effects {
using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::Render::Shaders::Variables;
using namespace WallpaperEngine::Data::Model;

class CPass final : public Helpers::ContextAware {
public:
    CPass (
	CRenderable& renderable, std::shared_ptr<const FBOProvider> fboProvider, const MaterialPass& pass,
	std::optional<std::reference_wrapper<const ImageEffectPassOverride>> override,
	std::optional<std::reference_wrapper<const TextureMap>> binds,
	std::optional<std::reference_wrapper<std::string>> target
    );
    ~CPass ();

    void render ();
    /**
     * For a pass that redraws a layer already drawn with its colour (the blend-mode pass): the
     * layer's colour, brightness and opacity are not applied a second time
     */
    void useNeutralColour ();

    void setDestination (std::shared_ptr<const CFBO> drawTo);
    void setInput (std::shared_ptr<const TextureProvider> input);
    void setPreviousInput (std::shared_ptr<const TextureProvider> input);
    void setTexCoord (GLuint texcoord);
    void setPosition (GLuint position);
    void setModelViewProjectionMatrix (const glm::mat4* projection);
    void setModelViewProjectionMatrixInverse (const glm::mat4* projection);
    /**
     * The pass draws a model's mesh: its triangles have a front and a back wherever it is drawn,
     * and the back is left out unless the material says otherwise
     */
    void setMesh (bool mesh) { this->m_mesh = mesh; }
    void setModelMatrix (const glm::mat4* model);
    void setViewProjectionMatrix (const glm::mat4* viewProjection);
    /** What an image layer's effects are told about the layer (see CImage::EffectMatrices) */
    struct EffectMatrices {
	const glm::mat4* model;
	const glm::mat4* modelViewProjection;
	const glm::mat4* modelViewProjectionInverse;
	const glm::mat4* textureProjection;
	const glm::mat4* textureProjectionInverse;
	const glm::mat4* layerModel;
    };
    /**
     * Gives the pass the layer's own matrices for the g_Effect* and g_LayerModelMatrix uniforms.
     * Passes never given them use the pass's own model and projection, and identity for the
     * texture projection.
     */
    void setEffectMatrices (const EffectMatrices& matrices);
    void setBlendingMode (BlendingMode blendingmode);
    [[nodiscard]] AlphaWritingMode getAlphaWriting () const { return this->m_pass.alphaWriting; }
    [[nodiscard]] BlendingMode getBlendingMode () const;
    [[nodiscard]] std::shared_ptr<const CFBO> resolveFBO (const std::string& name) const;
    /** A texture by the name a shader or material gives: a render target, the light cookie, or a file */
    [[nodiscard]] std::shared_ptr<const TextureProvider> resolveNamedTexture (const std::string& name) const;
    /**
     * A user texture's picture. Its name is a user property (Wallpaper Engine's scenetexture): the file
     * the user chose, cut to the layer's aspect ratio with keepaspect. Nothing when the property is empty
     * (the material's own texture stays); otherwise the name is a texture of its own ($mediaThumbnail...).
     */
    [[nodiscard]] std::shared_ptr<const TextureProvider>
    resolveUserTexture (const std::string& name, bool keepAspect) const;
    /** Whether a user texture is a user property with nothing chosen (the slot keeps its own texture) */
    [[nodiscard]] bool userTextureEmpty (const std::string& name) const;

    [[nodiscard]] std::shared_ptr<const FBOProvider> getFBOProvider () const;
    [[nodiscard]] const CRenderable& getRenderable () const;
    [[nodiscard]] const MaterialPass& getPass () const;
    [[nodiscard]] std::optional<std::reference_wrapper<std::string>> getTarget () const;
    [[nodiscard]] Render::Shaders::Shader* getShader () const;
    [[nodiscard]] GLuint getProgramID () const;

    // Custom geometry rendering support (for particles, etc.)
    using GeometryCallback = std::function<void ()>;
    void
    setGeometryCallback (GeometryCallback setupAttribs, GeometryCallback drawGeometry, GeometryCallback cleanupAttribs);

    // Public uniform setters for external callers (pointer-based, updated per-frame)
    void addUniform (const std::string& name, const float* value, int count = 1);
    void addUniform (const std::string& name, const glm::vec3* value);
    void addUniform (const std::string& name, const glm::vec4* value);
    void addUniform (const std::string& name, const glm::mat4* value);
    /** Arrays of vectors, read every frame */
    void addUniformArray (const std::string& name, const glm::vec3* value, int count);
    void addUniformArray (const std::string& name, const glm::vec4* value, int count);

private:
    /** Video files bound as user textures: kept playing while this pass exists, a frame each render */
    std::vector<std::shared_ptr<const TextureProvider>> m_userVideos {};

    struct TextureChainEntry {
	std::shared_ptr<const TextureProvider> texture;
	std::shared_ptr<TextureChainEntry> next;
    };

    enum UniformType {
	Float = 0,
	Matrix3 = 1,
	Matrix4 = 2,
	Integer = 3,
	Vector2 = 4,
	Vector3 = 5,
	Vector4 = 6,
	Double = 7
    };

    class UniformEntry {
    public:
	UniformEntry (const GLint id, std::string name, UniformType type, const void* value, int count) :
	    id (id), name (std::move (name)), type (type), value (value), count (count) { }

	const GLint id;
	std::string name;
	UniformType type;
	const void* value;
	int count;
    };

    class ReferenceUniformEntry {
    public:
	ReferenceUniformEntry (const GLint id, std::string name, UniformType type, const void** value) :
	    id (id), name (std::move (name)), type (type), value (value) { }

	const GLint id;
	std::string name;
	UniformType type;
	const void** value;
    };

    class AttribEntry {
    public:
	AttribEntry (const GLint id, std::string name, GLint type, GLint elements, const GLuint* value) :
	    id (id), name (std::move (name)), type (type), elements (elements), value (value) { }

	const GLint id;
	std::string name;
	GLint type;
	GLint elements;
	const GLuint* value;
    };

    struct TextureAnimationState {
	uint32_t currentTexture = 0;
	glm::vec2 translation = { 0.0f, 0.0f };
	glm::vec4 rotation = { 0.0f, 0.0f, 0.0f, 0.0f };
    };

    static GLuint compileShader (const char* shader, GLuint type);
    void setupShaders ();
    void setupShaderVariables ();
    void setupUniforms ();
    void setupTextureUniforms ();
    void setupAttributes ();
    void addAttribute (const std::string& name, GLint type, GLint elements, const GLuint* value);
    void addUniform (ShaderVariable* value);
    void addUniform (const ShaderVariable* value, const DynamicValue* setting);
    void addUniform (const std::string& name, int value);
    void addUniform (const std::string& name, double value);
    void addUniform (const std::string& name, float value);
    void addUniform (const std::string& name, glm::vec2 value);
    void addUniform (const std::string& name, glm::vec3 value);
    void addUniform (const std::string& name, glm::vec4 value);
    void addUniform (const std::string& name, const glm::mat3& value);
    void addUniform (const std::string& name, glm::mat4 value);
    void addUniform (const std::string& name, const int* value, int count = 1);
    void addUniform (const std::string& name, const double* value, int count = 1);
    void addUniform (const std::string& name, const glm::vec2* value);
    void addUniform (const std::string& name, const glm::mat3* value);
    void addUniform (const std::string& name, const int** value);
    void addUniform (const std::string& name, const double** value);
    void addUniform (const std::string& name, const float** value);
    void addUniform (const std::string& name, const glm::vec2** value);
    void addUniform (const std::string& name, const glm::vec3** value);
    void addUniform (const std::string& name, const glm::vec4** value);
    void addUniform (const std::string& name, const glm::mat3** value);
    void addUniform (const std::string& name, const glm::mat4** value);
    template <typename T> void addUniform (const std::string& name, UniformType type, T value);
    template <typename T> void addUniform (const std::string& name, UniformType type, T* value, int count = 1);
    template <typename T> void addUniform (const std::string& name, UniformType type, T** value);

    void setupRenderFramebuffer () const;
    void setupRenderTexture ();
    [[nodiscard]] std::shared_ptr<const TextureProvider> resolveTexture0 ();
    [[nodiscard]] TextureAnimationState
    resolveTextureAnimationState (const std::shared_ptr<const TextureProvider>& texture) const;
    void bindTextureUnit (int index, const std::shared_ptr<const TextureProvider>& requested, uint32_t frame);
    /** Values that follow the model matrix and the pointer, refreshed for every draw */
    void updateDerivedUniforms ();
    void bindTextureOverrides (uint32_t currentTexture, std::shared_ptr<const TextureProvider>& texture0);
    void setupRenderUniforms ();
    void setupRenderReferenceUniforms ();
    void setupRenderAttributes () const;
    void renderGeometry () const;
    void cleanupRenderSetup ();

    std::shared_ptr<const TextureProvider> resolveTexture (
	std::shared_ptr<const TextureProvider> expected, int index,
	std::shared_ptr<const TextureProvider> previous = nullptr
    );

    CRenderable& m_renderable;
    std::shared_ptr<const FBOProvider> m_fboProvider;
    const MaterialPass& m_pass;
    const TextureMap& m_binds;
    const ImageEffectPassOverride& m_override;
    std::optional<std::reference_wrapper<std::string>> m_target;
    std::map<int, std::shared_ptr<const CFBO>> m_fbos = {};
    std::map<std::string, int> m_combos = {};
    std::vector<AttribEntry*> m_attribs = {};
    std::map<std::string, UniformEntry*> m_uniforms = {};
    std::map<std::string, ReferenceUniformEntry*> m_referenceUniforms = {};
    BlendingMode m_blendingmode = BlendingMode_Normal;
    const glm::mat4* m_modelViewProjectionMatrix;
    const glm::mat4* m_modelViewProjectionMatrixInverse;
    bool m_mesh = false;
    const glm::mat4* m_modelMatrix;
    const glm::mat4* m_viewProjectionMatrix;
    /** The layer's matrices for effects; follow the pass's own until setEffectMatrices */
    bool m_ownEffectMatrices = false;
    const glm::mat4* m_effectModelMatrix = nullptr;
    const glm::mat4* m_effectModelViewProjectionMatrix = nullptr;
    const glm::mat4* m_effectModelViewProjectionMatrixInverse = nullptr;
    const glm::mat4* m_effectTextureProjectionMatrix = nullptr;
    const glm::mat4* m_effectTextureProjectionMatrixInverse = nullptr;
    const glm::mat4* m_layerModelMatrix = nullptr;

    /**
     * Contains the final map of textures to be used
     */
    std::map<int, std::shared_ptr<TextureChainEntry>> m_textures = {};

    Render::Shaders::Shader* m_shader = nullptr;

    std::shared_ptr<const CFBO> m_drawTo = nullptr;
    std::shared_ptr<const TextureProvider> m_input = nullptr;
    std::shared_ptr<const TextureProvider> m_previousInput = nullptr;
    glm::vec4 m_texture0Resolution = {};
    /** This draw's copy of the frame, when the pass reads the buffer it draws into */
    std::shared_ptr<const TextureProvider> m_frameCopy = nullptr;

    /** Wallpaper Engine has ten texture slots; each has its own information uniforms */
    static constexpr int TEXTURE_SLOTS = 10;
    /** Whether the linked shader samples each slot: a slot the combos compiled out is never read */
    bool m_slotSampled[TEXTURE_SLOTS] = {};
    /** g_TextureNResolution: texture width and height, then the size of the picture inside it */
    glm::vec4 m_slotResolution[TEXTURE_SLOTS] = {};
    /** g_TextureNTexel: 1 / width, 1 / height, width, height */
    glm::vec4 m_slotTexel[TEXTURE_SLOTS] = {};
    /** g_TextureNMipMapInfo: number of mip levels */
    float m_slotMipMapInfo[TEXTURE_SLOTS] = {};
    /** g_TextureNRotation / g_TextureNTranslation: where the current animation frame is in the texture */
    glm::vec4 m_slotRotation[TEXTURE_SLOTS] = {};
    glm::vec2 m_slotTranslation[TEXTURE_SLOTS] = {};

    /** g_TextureReductionScale: 2 when slot 0 was loaded at half resolution */
    float m_textureReductionScale = 1.0f;
    glm::mat4 m_modelMatrixInverse = glm::mat4 (1.0f);
    glm::mat3 m_normalModelMatrix = glm::mat3 (1.0f);
    /** g_PointerState: x and y are 1 while the button is held, z too unless the press was consumed */
    glm::vec4 m_pointerState = {};

    GLuint m_programID;

    // shader variables used temporary
    GLuint a_TexCoord;
    GLuint a_Position;
    GLuint m_vao;

    // Custom geometry callbacks (for particles, etc.)
    GeometryCallback m_setupAttribsCallback;
    GeometryCallback m_drawGeometryCallback;
    GeometryCallback m_cleanupAttribsCallback;
};
} // namespace WallpaperEngine::Render::Objects::Effects
