#include "CPass.h"
#include <algorithm>
#include <sstream>
#include <utility>

#include "WallpaperEngine/Render/Helpers/ContextAware.h"

#include "WallpaperEngine/Data/Model/Effect.h"
#include "WallpaperEngine/Data/Model/Material.h"
#include "WallpaperEngine/Data/Model/Property.h"

#include "WallpaperEngine/Render/CFBO.h"
#include "WallpaperEngine/Render/Objects/CImage.h"

#include "WallpaperEngine/Render/Shaders/Variables/ShaderVariable.h"
#include "WallpaperEngine/Render/Shaders/Variables/ShaderVariableFloat.h"
#include "WallpaperEngine/Render/Shaders/Variables/ShaderVariableInteger.h"
#include "WallpaperEngine/Render/Shaders/Variables/ShaderVariableVector2.h"
#include "WallpaperEngine/Render/Shaders/Variables/ShaderVariableVector3.h"
#include "WallpaperEngine/Render/Shaders/Variables/ShaderVariableVector4.h"

#include "WallpaperEngine/Logging/Log.h"

using namespace WallpaperEngine;
using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::Render::Objects;

using namespace WallpaperEngine::Render::Shaders::Variables;
using namespace WallpaperEngine::Render::Objects::Effects;

#include "WallpaperEngine/Application/Determinism.h"

extern float g_Time;
extern float g_Daytime;

const TextureMap DEFAULT_BINDS = {};
const ImageEffectPassOverride DEFAULT_OVERRIDE = {};

namespace {
std::string textureSizeLabel (const std::shared_ptr<const TextureProvider>& texture) {
    if (texture == nullptr) {
	return "<null>";
    }

    return std::to_string (texture->getRealWidth ()) + "x" + std::to_string (texture->getRealHeight ());
}
}

CPass::CPass (
    CRenderable& renderable, std::shared_ptr<const FBOProvider> fboProvider, const MaterialPass& pass,
    std::optional<std::reference_wrapper<const ImageEffectPassOverride>> override,
    std::optional<std::reference_wrapper<const TextureMap>> binds,
    std::optional<std::reference_wrapper<std::string>> target
) :
    Helpers::ContextAware (renderable), m_renderable (renderable), m_fboProvider (std::move (fboProvider)),
    m_pass (pass), m_binds (binds.has_value () ? binds.value ().get () : DEFAULT_BINDS),
    m_override (override.has_value () ? override.value ().get () : DEFAULT_OVERRIDE), m_target (target),
    m_blendingmode (pass.blending), m_vao (GL_NONE) {
    this->setupShaders ();
    glGenVertexArrays (1, &m_vao);
}

CPass::~CPass () {
    for (const auto& video : this->m_userVideos) {
	video->decrementUsageCount ();
    }
    glDeleteVertexArrays (1, &m_vao);
    this->m_vao = GL_NONE;

    // destroy shader programs
    if (!glIsProgram (this->m_programID)) {
	return; // program already invalid or deleted
    }

    GLint shaderCount = 0;
    glGetProgramiv (this->m_programID, GL_ATTACHED_SHADERS, &shaderCount);

    if (shaderCount > 0) {
	std::vector<GLuint> attachedShaders (shaderCount);
	glGetAttachedShaders (this->m_programID, shaderCount, nullptr, attachedShaders.data ());

	for (GLuint s : attachedShaders) {
	    if (glIsShader (s)) {
		glDeleteShader (s);
	    }
	}
    }

    glDeleteProgram (this->m_programID);
    this->m_programID = 0;
}

std::shared_ptr<const TextureProvider> CPass::resolveTexture (
    std::shared_ptr<const TextureProvider> expected, int index, std::shared_ptr<const TextureProvider> previous
) {
    if (expected == nullptr) {
	if (const auto it = this->m_fbos.find (index); it != this->m_fbos.end ()) {
	    expected = it->second;
	}
    }

    // first check in the binds and replace it if necessary
    const auto it = this->m_binds.find (index);

    if (it == this->m_binds.end ()) {
	return expected;
    }

    // a bind named "previous" is just another way of telling it to use whatever texture there was already
    if (it->second == "previous") {
	return this->m_previousInput ?: (previous ?: expected);
    }

    // the bind actually has a name, search the FBO in the effect and return it
    return this->resolveFBO (it->second);
}

std::shared_ptr<const CFBO> CPass::resolveFBO (const std::string& name) const {
    auto fbo = this->m_fboProvider->find (name);

    if (fbo == nullptr) {
	sLog.exception ("Tried to resolve and FBO without any luck: ", name);
    }

    return fbo;
}

bool CPass::userTextureEmpty (const std::string& name) const {
    const auto& properties = this->m_renderable.getScene ().getScene ().project.properties;
    const auto property = properties.find (name);
    return property != properties.end () && property->second != nullptr && property->second->getString ().empty ();
}

std::shared_ptr<const TextureProvider>
CPass::resolveUserTexture (const std::string& name, const bool keepAspect) const {
    const auto& properties = this->m_renderable.getScene ().getScene ().project.properties;
    const auto property = properties.find (name);
    if (property == properties.end () || property->second == nullptr) {
	return this->resolveNamedTexture (name);
    }
    const std::string file = property->second->getString ();
    if (file.empty ()) {
	return nullptr;
    }
    float aspect = 0.0f;
    if (keepAspect) {
	if (const auto* image = dynamic_cast<const CImage*> (&this->m_renderable)) {
	    const glm::vec2 size = image->getSize ();
	    aspect = size.y > 0.0f ? size.x / size.y : 0.0f;
	}
    }
    return this->getContext ().resolveUserFile (file, aspect);
}

std::shared_ptr<const TextureProvider> CPass::resolveNamedTexture (const std::string& name) const {
    if (name == "_alias_lightCookie") {
	// the picture the scene's spot lights shine through, when a light has one
	if (const auto& cookie = this->m_renderable.getScene ().getLightCookie (); cookie != nullptr) {
	    return cookie;
	}
    }
    if (name == "_rt_MipMappedFrameBuffer") {
	return this->m_renderable.getScene ().getReflectionPicture ();
    }
    if (name.find ("_rt_") == 0 || name.find ("_alias_") == 0) {
	return this->resolveFBO (name);
    }
    return this->getContext ().resolveTexture (name);
}

void CPass::setupRenderFramebuffer () const {
    // set the framebuffer we're drawing to
    glBindFramebuffer (GL_FRAMEBUFFER, this->m_drawTo->getFramebuffer ());

    // set proper viewport based on what we're drawing to
    glViewport (0, 0, this->m_drawTo->getRealWidth (), this->m_drawTo->getRealHeight ());

    // set texture blending
    glDisable (GL_SAMPLE_ALPHA_TO_COVERAGE);
    switch (this->getBlendingMode ()) {
	case BlendingMode_Translucent:
	    glEnable (GL_BLEND);
	    glBlendFuncSeparate (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	    break;
	case BlendingMode_Additive:
	    glEnable (GL_BLEND);
	    glBlendFuncSeparate (GL_SRC_ALPHA, GL_ONE, GL_SRC_ALPHA, GL_ONE);
	    break;
	case BlendingMode_Normal:
	    glEnable (GL_BLEND);
	    glBlendFuncSeparate (GL_ONE, GL_ZERO, GL_ONE, GL_ZERO);
	    break;
	case BlendingMode_AlphaToCoverage:
	    // only has an effect on multisampled targets; otherwise it is "normal"
	    glDisable (GL_BLEND);
	    glEnable (GL_SAMPLE_ALPHA_TO_COVERAGE);
	    break;
	default:
	    glDisable (GL_BLEND);
	    break;
    }

    // Drawing into a 3D scene (the only target with depth): the states a material does not name
    // are on, nearer wins, and blended passes never write depth. Elsewhere they are off.
    const bool spatial = this->m_drawTo->getDepthbuffer () != GL_NONE;
    const bool reverseDepth = this->m_renderable.getScene ().usesReverseDepth ();

    if (this->m_pass.depthtest == DepthtestMode_Enabled
	|| (spatial && this->m_pass.depthtest == DepthtestMode_Unknown)) {
	glEnable (GL_DEPTH_TEST);
	glDepthFunc (!spatial ? GL_LEQUAL : reverseDepth ? GL_GREATER : GL_LESS);
    } else {
	glDisable (GL_DEPTH_TEST);
    }

    const bool solid = spatial || this->m_mesh;
    if (this->m_pass.cullmode == CullingMode_Normal || (solid && this->m_pass.cullmode == CullingMode_Unknown)) {
	glEnable (GL_CULL_FACE);
    } else {
	glDisable (GL_CULL_FACE);
    }
    // the picture of a 3D scene is drawn upside down into its target, which turns triangles round;
    // so are the meshes of models in a flat scene
    glFrontFace (solid ? GL_CW : GL_CCW);

    const bool blended
	= this->getBlendingMode () == BlendingMode_Translucent || this->getBlendingMode () == BlendingMode_Additive;
    if (spatial) {
	glDepthMask (this->m_pass.depthwrite != DepthwriteMode_Disabled && !blended);
    } else {
	glDepthMask (this->m_pass.depthwrite == DepthwriteMode_Enabled);
    }
}

void CPass::setupRenderTexture () {
    // use the shader we have registered
    glUseProgram (this->m_programID);

    this->m_frameCopy = nullptr;

    // slots nothing is bound to report a 2 x 2 texture, as Wallpaper Engine does
    for (int slot = 0; slot < TEXTURE_SLOTS; slot++) {
	this->m_slotResolution[slot] = glm::vec4 (2.0f);
	this->m_slotTexel[slot] = { 0.5f, 0.5f, 2.0f, 2.0f };
	this->m_slotMipMapInfo[slot] = 1.0f;
	this->m_slotRotation[slot] = glm::vec4 (0.0f);
	this->m_slotTranslation[slot] = glm::vec2 (0.0f);
    }

    auto texture0 = this->resolveTexture0 ();
    const auto animation = this->resolveTextureAnimationState (texture0);

    this->bindTextureUnit (0, texture0, animation.currentTexture);
    this->bindTextureOverrides (animation.currentTexture, texture0);

    if (texture0 != nullptr) {
	this->m_texture0Resolution = *texture0->getResolution ();
    }

    this->updateDerivedUniforms ();
}

void CPass::updateDerivedUniforms () {
    if (this->m_modelMatrix != nullptr) {
	const glm::mat4& model = *this->m_modelMatrix;
	this->m_modelMatrixInverse = glm::inverse (model);
	// the model's three axes, each brought to unit length
	for (int axis = 0; axis < 3; axis++) {
	    const glm::vec3 column (model[axis]);
	    const float length = glm::length (column);
	    this->m_normalModelMatrix[axis] = length > 0.0f ? column / length : column;
	}
    }

    const bool pressed = this->getContext ().getInputContext ().getMouseInput ().leftClick ()
	== WallpaperEngine::Input::MouseClickStatus::Clicked;
    this->m_pointerState = { pressed ? 1.0f : 0.0f, pressed ? 1.0f : 0.0f, pressed ? 1.0f : 0.0f, 0.0f };
}

std::shared_ptr<const TextureProvider> CPass::resolveTexture0 () {
    auto texture0 = this->resolveTexture (this->m_input, 0, this->m_input);
    const auto it = this->m_textures.find (0);

    if (it == this->m_textures.end ()) {
	return texture0;
    }

    auto& chain = it->second;

    do {
	texture0 = chain->texture;

	if (texture0 == nullptr) {
	    if (this->m_previousInput != nullptr && this->m_previousInput->isReady ()) {
		return this->m_previousInput;
	    }

	    if (this->m_input != nullptr && this->m_input->isReady ()) {
		return this->m_input;
	    }
	} else if (texture0->isReady ()) {
	    return texture0;
	}

	chain = chain->next;
    } while (chain != nullptr);

    // got to the end of the chain, use previous input or current input if available
    if (this->m_previousInput != nullptr && this->m_previousInput->isReady ()) {
	return this->m_previousInput;
    }

    // last resort, doesn't matter if the input is ready or not
    return this->m_input;
}

CPass::TextureAnimationState
CPass::resolveTextureAnimationState (const std::shared_ptr<const TextureProvider>& texture) const {
    TextureAnimationState state;

    if (texture == nullptr || !texture->isAnimated ()) {
	return state;
    }

    double currentRenderTime = this->m_renderable.textureTime ();

    for (const auto& frameCur : texture->getFrames ()) {
	currentRenderTime -= frameCur->frametime;

	if (currentRenderTime > 0.0f) {
	    continue;
	}

	state.currentTexture = frameCur->frameNumber;
	state.translation.x = frameCur->x / texture->getTextureWidth (state.currentTexture);
	state.translation.y = frameCur->y / texture->getTextureHeight (state.currentTexture);

	state.rotation.x = frameCur->width1 / static_cast<float> (texture->getTextureWidth (state.currentTexture));
	state.rotation.y = frameCur->width2 / static_cast<float> (texture->getTextureWidth (state.currentTexture));
	state.rotation.z = frameCur->height2 / static_cast<float> (texture->getTextureHeight (state.currentTexture));
	state.rotation.w = frameCur->height1 / static_cast<float> (texture->getTextureHeight (state.currentTexture));
	break;
    }

    return state;
}

void CPass::bindTextureUnit (int index, const std::shared_ptr<const TextureProvider>& requested, uint32_t frame) {
    if (requested == nullptr) {
	return;
    }

    // A pass that reads the buffer it is drawing into gets a copy of that buffer as it stands
    // now (one copy per draw, shared by all the slots that ask). Shaders declare slots their
    // combos may compile out (genericimage4's slot 4 is the scene, read only for blend modes,
    // clipping and reflections): those are never read, so they get no copy. The copy is the
    // whole scene, which for a big scene drawn by many layers is most of the frame's work.
    std::shared_ptr<const TextureProvider> texture = requested;
    if (index < TEXTURE_SLOTS && this->m_slotSampled[index] && this->m_drawTo != nullptr
	&& requested.get () == this->m_drawTo.get ()
	&& this->m_drawTo.get () == this->m_renderable.getScene ().getFBO ().get ()) {
	if (this->m_frameCopy == nullptr) {
	    this->m_frameCopy = this->m_renderable.getScene ().captureFrame ();
	}
	texture = this->m_frameCopy;
    }

    // every slot plays its own animation; slot 0's frame is chosen by the caller
    TextureAnimationState animation = this->resolveTextureAnimationState (texture);
    if (index != 0) {
	frame = animation.currentTexture;
    }

    glActiveTexture (GL_TEXTURE0 + index);
    glBindTexture (texture->getTarget (), texture->getTextureID (frame));

    if (index >= 0 && index < TEXTURE_SLOTS) {
	const glm::vec4& resolution = *texture->getResolution ();
	this->m_slotResolution[index] = resolution;
	this->m_slotTexel[index] = { resolution.x > 0.0f ? 1.0f / resolution.x : 0.0f,
				     resolution.y > 0.0f ? 1.0f / resolution.y : 0.0f, resolution.x, resolution.y };
	this->m_slotMipMapInfo[index] = static_cast<float> (texture->getMipmapCount ());
	if (index == 0) {
	    this->m_textureReductionScale = texture->getReductionScale ();
	}
	this->m_slotRotation[index] = animation.rotation;
	this->m_slotTranslation[index] = animation.translation;
    }
}

void CPass::bindTextureOverrides (uint32_t currentTexture, std::shared_ptr<const TextureProvider>& texture0) {
    for (auto [index, chain] : this->m_textures) {
	// find the expected texture
	auto expectedTexture = chain->texture;

	do {
	    if (expectedTexture == nullptr) {
		if (this->m_previousInput != nullptr && this->m_previousInput->isReady ()) {
		    expectedTexture = this->m_previousInput;
		    break;
		}

		if (this->m_input != nullptr && this->m_input->isReady ()) {
		    expectedTexture = this->m_input;
		    break;
		}
	    } else if (expectedTexture->isReady ()) {
		break;
	    }

	    chain = chain->next;
	    expectedTexture = chain == nullptr ? nullptr : chain->texture;
	} while (chain != nullptr);

	if (expectedTexture == nullptr && this->m_previousInput != nullptr && this->m_previousInput->isReady ()) {
	    expectedTexture = this->m_previousInput;
	}

	if (expectedTexture == nullptr) {
	    expectedTexture = this->m_input;
	}

	this->bindTextureUnit (index, expectedTexture, index == 0 ? currentTexture : 0);

	if (index == 0) {
	    texture0 = expectedTexture;
	}
    }
}

void CPass::setupRenderReferenceUniforms () {
    // add reference uniforms
    for (const auto& value : this->m_referenceUniforms | std::views::values) {
	if (*value->value == nullptr) {
	    continue;
	}
	switch (value->type) {
	    case Double:
		glUniform1d (value->id, *static_cast<const double*> (*value->value));
		break;
	    case Float:
		glUniform1f (value->id, *static_cast<const float*> (*value->value));
		break;
	    case Integer:
		glUniform1i (value->id, *static_cast<const int*> (*value->value));
		break;
	    case Vector4:
		glUniform4fv (value->id, 1, glm::value_ptr (*static_cast<const glm::vec4*> (*value->value)));
		break;
	    case Vector3:
		glUniform3fv (value->id, 1, glm::value_ptr (*static_cast<const glm::vec3*> (*value->value)));
		break;
	    case Vector2:
		glUniform2fv (value->id, 1, glm::value_ptr (*static_cast<const glm::vec2*> (*value->value)));
		break;
	    case Matrix4:
		glUniformMatrix4fv (
		    value->id, 1, GL_FALSE, glm::value_ptr (*static_cast<const glm::mat4*> (*value->value))
		);
		break;
	    case Matrix3:
		glUniformMatrix3fv (
		    value->id, 1, GL_FALSE, glm::value_ptr (*static_cast<const glm::mat3*> (*value->value))
		);
		break;
	}
    }
}

void CPass::setupRenderUniforms () {
    // add uniforms
    for (const auto& value : this->m_uniforms | std::views::values) {
	switch (value->type) {
	    case Double:
		glUniform1dv (value->id, value->count, static_cast<const double*> (value->value));
		break;
	    case Float:
		glUniform1fv (value->id, value->count, static_cast<const float*> (value->value));
		break;
	    case Integer:
		glUniform1iv (value->id, value->count, static_cast<const int*> (value->value));
		break;
	    case Vector4:
		glUniform4fv (value->id, value->count, glm::value_ptr (*static_cast<const glm::vec4*> (value->value)));
		break;
	    case Vector3:
		glUniform3fv (value->id, value->count, glm::value_ptr (*static_cast<const glm::vec3*> (value->value)));
		break;
	    case Vector2:
		glUniform2fv (value->id, 1, glm::value_ptr (*static_cast<const glm::vec2*> (value->value)));
		break;
	    case Matrix4:
		glUniformMatrix4fv (
		    value->id, value->count, GL_FALSE, glm::value_ptr (*static_cast<const glm::mat4*> (value->value))
		);
		break;
	    case Matrix3:
		glUniformMatrix3fv (
		    value->id, 1, GL_FALSE, glm::value_ptr (*static_cast<const glm::mat3*> (value->value))
		);
		break;
	}
    }
}

void CPass::setupRenderAttributes () const {
    if (this->m_setupAttribsCallback) {
	this->m_setupAttribsCallback ();
	return;
    }

    for (const auto& cur : this->m_attribs) {
	glEnableVertexAttribArray (cur->id);
	glBindBuffer (GL_ARRAY_BUFFER, *cur->value);
	glVertexAttribPointer (cur->id, cur->elements, cur->type, GL_FALSE, 0, nullptr);

#if !NDEBUG
	glObjectLabel (
	    GL_BUFFER, *cur->value, -1,
	    ("Image " + std::to_string (this->m_renderable.getId ()) + " Pass " + this->m_pass.shader + " " + cur->name)
		.c_str ()
	);
#endif /* DEBUG */
    }
}

void CPass::renderGeometry () const {
    if (this->m_drawGeometryCallback) {
	this->m_drawGeometryCallback ();
	return;
    }

    // start actual rendering now
    glBindBuffer (GL_ARRAY_BUFFER, this->a_Position);
    glDrawArrays (GL_TRIANGLES, 0, 6);
}

void CPass::cleanupRenderSetup () {
    if (this->m_cleanupAttribsCallback) {
	this->m_cleanupAttribsCallback ();
    } else {
	// disable vertex attribs array
	for (const auto& cur : this->m_attribs) {
	    glDisableVertexAttribArray (cur->id);
	}
    }

    // unbind all the used textures
    glActiveTexture (GL_TEXTURE0);
    glBindTexture (GL_TEXTURE_2D, 0);

    // continue on the map from the second texture
    for (const auto& index : this->m_textures | std::views::keys) {
	glActiveTexture (GL_TEXTURE0 + index);
	glBindTexture (GL_TEXTURE_2D, 0);
	glBindTexture (GL_TEXTURE_3D, 0);
    }
}

void CPass::render () {
    // video files bound as user textures get their next frame
    for (const auto& video : this->m_userVideos) {
	video->update ();
    }
    // set the VAO for now
    glBindVertexArray (this->m_vao);

    const auto& debug = this->getContext ().getApp ().getContext ().settings.render.debug;
    if (debug.passLog) {
	sLog.out (
	    "Render pass object=", this->m_renderable.getId (), " shader=", this->m_pass.shader,
	    " target=", this->m_target.has_value () ? this->m_target.value ().get () : std::string ("<screen/local>"),
	    " drawTo=", this->m_drawTo ? this->m_drawTo->getName () : std::string ("<null>"),
	    " drawSize=", textureSizeLabel (this->m_drawTo), " inputSize=", textureSizeLabel (this->m_input)
	);
	for (const auto* uniformName : { "g_TintColor", "g_CompositeColor", "g_BlendAlpha", "g_CompositeAlpha" }) {
	    const auto uniform = this->m_uniforms.find (uniformName);
	    if (uniform == this->m_uniforms.end ()) {
		continue;
	    }

	    switch (uniform->second->type) {
		case Vector3:
		    {
			const auto* v = static_cast<const glm::vec3*> (uniform->second->value);
			sLog.out ("  uniform ", uniformName, "=", v->x, " ", v->y, " ", v->z);
			break;
		    }
		case Float:
		    {
			const auto* v = static_cast<const float*> (uniform->second->value);
			sLog.out ("  uniform ", uniformName, "=", *v);
			break;
		    }
		default:
		    break;
	    }
	}
    }

    if (this->m_drawTo == nullptr) {
	sLog.error ("Skipping render pass for object ", this->m_renderable.getId (), ": no destination FBO set");
	return;
    }

    if (this->m_input == nullptr) {
	sLog.error ("Skipping render pass for object ", this->m_renderable.getId (), ": no input texture set");
	return;
    }

    this->setupRenderFramebuffer ();
    this->setupRenderTexture ();
    this->setupRenderUniforms ();
    this->setupRenderReferenceUniforms ();
    this->setupRenderAttributes ();
    this->renderGeometry ();
    this->cleanupRenderSetup ();
}

std::shared_ptr<const FBOProvider> CPass::getFBOProvider () const { return this->m_fboProvider; }

const CRenderable& CPass::getRenderable () const { return this->m_renderable; }

void CPass::useNeutralColour () {
    this->addUniform ("g_Color", glm::vec3 (1.0f));
    this->addUniform ("g_Color4", glm::vec4 (1.0f));
    this->addUniform ("g_Brightness", 1.0f);
    this->addUniform ("g_Alpha", 1.0f);
    this->addUniform ("g_UserAlpha", 1.0f);
}

void CPass::setDestination (std::shared_ptr<const CFBO> drawTo) { this->m_drawTo = std::move (drawTo); }

void CPass::setInput (std::shared_ptr<const TextureProvider> input) { this->m_input = std::move (input); }

void CPass::setPreviousInput (std::shared_ptr<const TextureProvider> input) {
    this->m_previousInput = std::move (input);
}

namespace {
const glm::mat4 kIdentity (1.0f);
} // namespace

void CPass::setModelViewProjectionMatrix (const glm::mat4* projection) {
    this->m_modelViewProjectionMatrix = projection;
    if (!this->m_ownEffectMatrices) {
	this->m_effectModelViewProjectionMatrix = projection;
    }
}

void CPass::setModelViewProjectionMatrixInverse (const glm::mat4* projection) {
    this->m_modelViewProjectionMatrixInverse = projection;
    if (!this->m_ownEffectMatrices) {
	this->m_effectModelViewProjectionMatrixInverse = projection;
    }
}

void CPass::setModelMatrix (const glm::mat4* model) {
    this->m_modelMatrix = model;
    if (!this->m_ownEffectMatrices) {
	this->m_effectModelMatrix = model;
	this->m_layerModelMatrix = model;
    }
}

void CPass::setEffectMatrices (const EffectMatrices& matrices) {
    this->m_ownEffectMatrices = true;
    this->m_effectModelMatrix = matrices.model;
    this->m_effectModelViewProjectionMatrix = matrices.modelViewProjection;
    this->m_effectModelViewProjectionMatrixInverse = matrices.modelViewProjectionInverse;
    this->m_effectTextureProjectionMatrix = matrices.textureProjection;
    this->m_effectTextureProjectionMatrixInverse = matrices.textureProjectionInverse;
    this->m_layerModelMatrix = matrices.layerModel;
}

void CPass::setViewProjectionMatrix (const glm::mat4* viewProjection) { this->m_viewProjectionMatrix = viewProjection; }

void CPass::setBlendingMode (BlendingMode blendingmode) { this->m_blendingmode = blendingmode; }

BlendingMode CPass::getBlendingMode () const { return this->m_blendingmode; }

void CPass::setTexCoord (GLuint texcoord) { this->a_TexCoord = texcoord; }

void CPass::setPosition (GLuint position) { this->a_Position = position; }

const MaterialPass& CPass::getPass () const { return this->m_pass; }

std::optional<std::reference_wrapper<std::string>> CPass::getTarget () const { return this->m_target; }

Render::Shaders::Shader* CPass::getShader () const { return this->m_shader; }

GLuint CPass::getProgramID () const { return this->m_programID; }

void CPass::setGeometryCallback (
    GeometryCallback setupAttribs, GeometryCallback drawGeometry, GeometryCallback cleanupAttribs
) {
    this->m_setupAttribsCallback = std::move (setupAttribs);
    this->m_drawGeometryCallback = std::move (drawGeometry);
    this->m_cleanupAttribsCallback = std::move (cleanupAttribs);
}

GLuint CPass::compileShader (const char* shader, GLuint type) {
    // reserve shaders in OpenGL
    const GLuint shaderID = glCreateShader (type);

    glShaderSource (shaderID, 1, &shader, nullptr);
    glCompileShader (shaderID);

    GLint result = GL_FALSE;
    int infoLogLength = 0;

    // ensure the vertex shader was correctly compiled
    glGetShaderiv (shaderID, GL_COMPILE_STATUS, &result);
    glGetShaderiv (shaderID, GL_INFO_LOG_LENGTH, &infoLogLength);

    if (infoLogLength > 0) {
	const auto logBuffer = new char[infoLogLength + 1];
	// ensure logBuffer ends with a \0
	memset (logBuffer, 0, infoLogLength + 1);
	// get information about the error
	glGetShaderInfoLog (shaderID, infoLogLength, nullptr, logBuffer);
	// throw an exception about the issue
	std::stringstream buffer;
	buffer << logBuffer << std::endl << "Compiled source code:" << std::endl << shader;
	// free the buffer
	delete[] logBuffer;

	if (result == GL_FALSE) {
	    // shader compilation failed completely, throw an exception
	    sLog.exception (buffer.str ());
	} else {
	    // some warning was emitted, log the error and keep chuging along
	    sLog.error (buffer.str ());
	}
    }

    return shaderID;
}

void CPass::setupShaders () {
    // ensure the constants are defined
    const auto texture0 = this->m_renderable.getTexture ();

    // copy the combos from the pass
    this->m_combos.insert (this->m_pass.combos.begin (), this->m_pass.combos.end ());

    // the scene's fog, for shaders that have fog and materials that have not switched it off
    if (const auto fog = this->m_pass.combos.find ("FOG"); fog == this->m_pass.combos.end () || fog->second != 0) {
	const auto& sceneData = this->m_renderable.getScene ().getScene ();
	if (sceneData.fogDistance.enabled->value->getBool ()) {
	    this->m_combos.insert_or_assign ("FOG_DIST", 1);
	}
	if (sceneData.fogHeight.enabled->value->getBool ()) {
	    this->m_combos.insert_or_assign ("FOG_HEIGHT", 1);
	}
    }

    // HDR scenes: materials may give colours brighter than white
    if (this->m_renderable.getScene ().isHdr ()) {
	this->m_combos.insert_or_assign ("HDR", 1);
    }
    // how many lights of each kind the scene's lit materials read
    LightBuffer::combos (this->m_renderable.getScene ().getLightCounts (), this->m_combos);

    // TODO: REVIEW THE SHADER TEXTURES HERE, THE ONES PASSED ON TO THE SHADER SHOULD NOT BE IN THE LIST
    // TODO: USED TO BUILD THE TEXTURES LATER
    // use the combos copied from the pass so it includes the texture format
    const std::string& shaderName
	= this->m_override.shaderOverride.has_value () ? this->m_override.shaderOverride.value () : this->m_pass.shader;

    TextureMap passTextures = this->m_pass.textures;
    for (const auto& [index, texture] : this->m_pass.usertextures) {
	// a scenetexture property with nothing chosen leaves the material's own texture in the slot
	if (!this->userTextureEmpty (texture)) {
	    passTextures.insert_or_assign (index, texture);
	}
    }

    // TEX<slot>FORMAT: shaders decode some formats differently (two-channel normal maps, one-channel
    // masks, compressed normals). Wallpaper Engine's format numbers are ours, 0 to 12; anything
    // else, render targets and slots filled by the shader's own defaults read as plain RGBA.
    const auto formatCombo = [this] (const int slot, const TextureFormat format) {
	if (format >= TextureFormat_ARGB8888 && format <= TextureFormat_BC7) {
	    this->m_combos.insert_or_assign ("TEX" + std::to_string (slot) + "FORMAT", static_cast<int> (format));
	}
    };
    if (texture0 != nullptr) {
	formatCombo (0, texture0->getFormat ());
    }
    TextureMap namedTextures = passTextures;
    for (const auto& [index, texture] : this->m_override.textures) {
	namedTextures.insert_or_assign (index, texture);
    }
    for (const auto& [index, name] : namedTextures) {
	if (index == 0 || name.empty () || name.find ("_rt_") == 0 || name.find ("_alias_") == 0) {
	    continue;
	}
	try {
	    if (const auto texture = this->resolveNamedTexture (name); texture != nullptr) {
		formatCombo (index, texture->getFormat ());
	    }
	} catch (const std::exception&) {
	    // a missing texture is reported where the slot is filled
	}
    }

    this->m_shader = new Render::Shaders::Shader (
	this->m_renderable.getAssetLocator (), shaderName, this->m_combos, this->m_override.combos, passTextures,
	this->m_override.textures, this->m_override.constants
    );

    const auto [vertex, fragment]
	= Shaders::GLSLContext::get ().toGlsl (this->m_shader->vertex (), this->m_shader->fragment ());

    // compile the shaders
    const GLuint vertexShaderID = compileShader (vertex.c_str (), GL_VERTEX_SHADER);
    const GLuint fragmentShaderID = compileShader (fragment.c_str (), GL_FRAGMENT_SHADER);
    // create the final program
    this->m_programID = glCreateProgram ();
    // link the shaders together
    glAttachShader (this->m_programID, vertexShaderID);
    glAttachShader (this->m_programID, fragmentShaderID);
    glLinkProgram (this->m_programID);
    // check that the shader was properly linked
    GLint result = GL_FALSE;
    int infoLogLength = 0;

    glGetProgramiv (this->m_programID, GL_LINK_STATUS, &result);
    glGetProgramiv (this->m_programID, GL_INFO_LOG_LENGTH, &infoLogLength);

    if (infoLogLength > 0) {
	const auto logBuffer = new char[infoLogLength + 1];
	// ensure logBuffer ends with a \0
	memset (logBuffer, 0, infoLogLength + 1);
	// get information about the error
	glGetProgramInfoLog (this->m_programID, infoLogLength, nullptr, logBuffer);
	// throw an exception about the issue
	const std::string message = logBuffer;
	// free the buffer
	delete[] logBuffer;
	if (result == GL_FALSE) {
	    // shader compilation failed completely, throw an exception
	    sLog.exception (message);
	} else {
	    // some warning was emitted, log the error and keep chuging along
	    sLog.error (message);
	}
    }

#if !NDEBUG
    glObjectLabel (GL_PROGRAM, this->m_programID, -1, shaderName.c_str ());
    glObjectLabel (GL_SHADER, vertexShaderID, -1, (shaderName + ".vert").c_str ());
    glObjectLabel (GL_SHADER, fragmentShaderID, -1, (shaderName + ".frag").c_str ());
#endif /* DEBUG */

    // after being liked shaders can be dettached and deleted
    glDetachShader (this->m_programID, vertexShaderID);
    glDetachShader (this->m_programID, fragmentShaderID);

    glDeleteShader (vertexShaderID);
    glDeleteShader (fragmentShaderID);

    for (int slot = 0; slot < TEXTURE_SLOTS; slot++) {
	this->m_slotSampled[slot]
	    = glGetUniformLocation (this->m_programID, ("g_Texture" + std::to_string (slot)).c_str ()) != -1;
    }

    // first setup the default values, these will be overwritten by future values
    this->setupShaderVariables ();
    // setup uniforms
    this->setupUniforms ();
    // setup attributes too
    this->setupAttributes ();
    // get information from the program, like uniforms, etc
    // support three textures for now
}

void CPass::setupAttributes () {
    this->addAttribute ("a_TexCoord", GL_FLOAT, 2, &this->a_TexCoord);
    this->addAttribute ("a_Position", GL_FLOAT, 3, &this->a_Position);
}

void CPass::setupTextureUniforms () {
    // first set default textures extracted from the shader
    // vertex shader doesn't seem to have texture info
    // but for now just set first vertex's textures
    // and then try with fragment's and override any existing
    for (const auto& [index, textureName] : this->m_shader->getVertex ().getTextures ()) {
	try {
	    auto texture = this->resolveNamedTexture (textureName);

	    // create chain entry
	    this->m_textures[index] = std::make_shared<TextureChainEntry> (TextureChainEntry {
		.texture = texture,
		.next = nullptr,
	    });
	} catch (std::runtime_error& ex) {
	    sLog.error ("Cannot resolve texture ", textureName, " for fragment shader ", ex.what ());
	}
    }

    for (const auto& [index, textureName] : this->m_shader->getFragment ().getTextures ()) {
	try {
	    auto texture = this->resolveNamedTexture (textureName);

	    const auto it = this->m_textures.find (index);
	    const auto chain = std::make_shared<TextureChainEntry> (TextureChainEntry {
		.texture = texture,
		.next = it != this->m_textures.end () ? it->second : nullptr,
	    });

	    this->m_textures[index] = chain;
	} catch (std::runtime_error& ex) {
	    sLog.error ("Cannot resolve texture ", textureName, " for fragment shader ", ex.what ());
	}
    }

    for (const auto& [index, textureName] : this->m_pass.textures) {
	try {
	    auto texture = this->resolveNamedTexture (textureName);

	    const auto it = this->m_textures.find (index);
	    const auto chain = std::make_shared<TextureChainEntry> (TextureChainEntry {
		.texture = texture,
		.next = it != this->m_textures.end () ? it->second : nullptr,
	    });

	    this->m_textures[index] = chain;
	} catch (std::runtime_error& ex) {
	    sLog.error ("Cannot resolve texture ", textureName, " for pass ", ex.what ());
	}
    }

    for (const auto& [index, textureName] : this->m_pass.usertextures) {
	try {
	    auto texture = this->resolveUserTexture (textureName, this->m_pass.userTextureKeepAspect.contains (index));
	    if (texture == nullptr) {
		continue;
	    }
	    // a video starts playing once something uses it
	    if (texture->videoPlayer () != nullptr
		&& std::ranges::find (this->m_userVideos, texture) == this->m_userVideos.end ()) {
		texture->incrementUsageCount ();
		this->m_userVideos.push_back (texture);
	    }

	    const auto it = this->m_textures.find (index);
	    const auto chain = std::make_shared<TextureChainEntry> (TextureChainEntry {
		.texture = texture,
		.next = it != this->m_textures.end () ? it->second : nullptr,
	    });

	    this->m_textures[index] = chain;
	} catch (std::runtime_error& ex) {
	    sLog.error ("Cannot resolve user texture ", textureName, " for pass ", ex.what ());
	}
    }

    // override any texture
    for (const auto& [index, textureName] : this->m_override.textures) {
	try {
	    auto texture = this->resolveNamedTexture (textureName);

	    const auto it = this->m_textures.find (index);
	    const auto chain = std::make_shared<TextureChainEntry> (TextureChainEntry {
		.texture = texture,
		.next = it != this->m_textures.end () ? it->second : nullptr,
	    });

	    this->m_textures[index] = chain;
	} catch (std::runtime_error& ex) {
	    sLog.error ("Cannot resolve texture ", textureName, " for override ", ex.what ());
	}
    }

    for (const auto& [index, textureName] : this->m_override.usertextures) {
	try {
	    auto texture
		= this->resolveUserTexture (textureName, this->m_override.userTextureKeepAspect.contains (index));
	    if (texture == nullptr) {
		continue;
	    }

	    const auto it = this->m_textures.find (index);
	    const auto chain = std::make_shared<TextureChainEntry> (TextureChainEntry {
		.texture = texture,
		.next = it != this->m_textures.end () ? it->second : nullptr,
	    });

	    this->m_textures[index] = chain;
	} catch (std::runtime_error& ex) {
	    sLog.error ("Cannot resolve user texture ", textureName, " for override ", ex.what ());
	}
    }

    // binds are set last as they're the most important to be set
    for (const auto& [index, bind] : this->m_binds) {
	const auto texture = bind == "previous" ? nullptr : this->resolveFBO (bind);
	const auto it = this->m_textures.find (index);
	const auto chain = std::make_shared<TextureChainEntry> (TextureChainEntry {
	    .texture = texture,
	    .next = it != this->m_textures.end () ? it->second : nullptr,
	});

	this->m_textures[index] = chain;
    }

    // resolve the main texture
    std::shared_ptr<const TextureProvider> texture = this->resolveTexture (this->m_renderable.getTexture (), 0);
    // register all the texture uniforms with correct values
    // ten slots, each with its sampler and its information uniforms; the information is filled in
    // for every draw from whatever is bound to the slot at that moment
    for (int slot = 0; slot < TEXTURE_SLOTS; slot++) {
	const std::string prefix = "g_Texture" + std::to_string (slot);
	this->addUniform (prefix, slot);
	this->addUniform (prefix + "Resolution", &this->m_slotResolution[slot]);
	this->addUniform (prefix + "Texel", &this->m_slotTexel[slot]);
	this->addUniform (prefix + "MipMapInfo", &this->m_slotMipMapInfo[slot]);
	this->addUniform (prefix + "Rotation", &this->m_slotRotation[slot]);
	this->addUniform (prefix + "Translation", &this->m_slotTranslation[slot]);
    }
    this->addUniform ("g_TextureReductionScale", &this->m_textureReductionScale);
    if (texture != nullptr) {
	this->m_texture0Resolution = *texture->getResolution ();
    }
}

void CPass::setupUniforms () {
    this->setupTextureUniforms ();

    const auto& renderable = this->m_renderable;
    const auto& scene = this->m_renderable.getScene ();
    const auto& sceneData = this->m_renderable.getScene ().getScene ();
    const auto& recorder = this->m_renderable.getScene ().getAudioContext ().getRecorder ();

    // lighting variables
    this->addUniform ("g_LightAmbientColor", sceneData.colors.ambient->value->getVec3 ());
    this->addUniform ("g_LightSkylightColor", sceneData.colors.skylight->value->getVec3 ());
    // register variables like brightness and alpha with some default value
    // by address, not by value: these follow the layer's settings while it is running (a user
    // property, an animation or a script can change them at any time)
    this->addUniform ("g_Brightness", &renderable.getBrightness ());
    this->addUniform ("g_UserAlpha", &renderable.getUserAlpha ());
    this->addUniform ("g_Alpha", &renderable.getAlpha ());
    this->addUniform ("g_Color", &renderable.getColor ());
    this->addUniform ("g_Color4", &renderable.getColor4 ());
    if (!this->m_uniforms.contains ("g_CompositeColor")) {
	this->addUniform ("g_CompositeColor", &renderable.getCompositeColor ());
    }
    // add some external variables
    this->addUniform ("g_Time", &g_Time);
    this->addUniform ("g_Daytime", &g_Daytime);
    // add model-view-projection matrix
    this->addUniform ("g_ModelViewProjectionMatrixInverse", &this->m_modelViewProjectionMatrixInverse);
    this->addUniform ("g_ModelViewProjectionMatrix", &this->m_modelViewProjectionMatrix);
    this->addUniform ("g_EffectModelViewProjectionMatrix", &this->m_effectModelViewProjectionMatrix);
    this->addUniform ("g_ModelMatrix", &this->m_modelMatrix);
    this->addUniform ("g_EffectModelMatrix", &this->m_effectModelMatrix);
    this->addUniform ("g_NormalModelMatrix", &this->m_normalModelMatrix);
    this->addUniform ("g_ModelMatrixInverse", &this->m_modelMatrixInverse);
    this->addUniform ("g_LayerModelMatrix", &this->m_layerModelMatrix);
    this->addUniform ("g_EffectModelViewProjectionMatrixInverse", &this->m_effectModelViewProjectionMatrixInverse);
    // a flat scene is looked at straight on; particle systems replace these with their own
    // 2D scenes are seen from in front; 3D scenes from wherever their camera is this frame
    this->addUniform ("g_EyePosition", scene.getCamera ().getEyePosition ());
    this->addUniform ("g_ViewForward", scene.getCamera ().getViewForward ());
    this->addUniform ("g_ViewRight", scene.getCamera ().getViewRight ());
    this->addUniform ("g_ViewUp", scene.getCamera ().getViewUp ());
    this->addUniformArray ("g_LightsPosition", scene.getLightPositions (), 4);
    {
	// the lists of the newer lights: as long as the scene's counts, at fixed places
	const LightBuffer& lights = scene.getLightBuffer ();
	const std::pair<const char*, const std::vector<glm::vec4>*> lists[] = {
	    { "g_LPoint_Color", &lights.pointColor },
	    { "g_LPoint_Origin", &lights.pointOrigin },
	    { "g_LSpot_Color", &lights.spotColor },
	    { "g_LSpot_Origin", &lights.spotOrigin },
	    { "g_LSpot_Direction", &lights.spotDirection },
	    { "g_LSpot_Exponent", &lights.spotExponent },
	    { "g_LTube_Color", &lights.tubeColor },
	    { "g_LTube_OriginA", &lights.tubeOriginA },
	    { "g_LTube_OriginB", &lights.tubeOriginB },
	    { "g_LDirectional_Color", &lights.directionalColor },
	    { "g_LDirectional_Direction", &lights.directionalDirection },
	};
	for (const auto& [name, list] : lists) {
	    if (!list->empty ()) {
		this->addUniformArray (name, list->data (), static_cast<int> (list->size ()));
	    }
	}
	const std::pair<const char*, const std::vector<glm::vec4>*> shadowLists[] = {
	    { "g_LFeature_ShadowProjectionTransform", &lights.shadowProjectionTransform },
	    { "g_LFeature_ShadowPointProjection", &lights.shadowPointProjection },
	    { "g_LFeature_ShadowPointProjectionTransform", &lights.shadowPointProjectionTransform },
	};
	for (const auto& [name, list] : shadowLists) {
	    if (!list->empty ()) {
		this->addUniformArray (name, list->data (), static_cast<int> (list->size ()));
	    }
	}
	if (!lights.shadowProjection.empty ()) {
	    this->addUniform (
		"g_LFeature_ShadowProjection", UniformType::Matrix4, lights.shadowProjection.data (),
		static_cast<int> (lights.shadowProjection.size ())
	    );
	}
    }
    this->addUniformArray ("g_LightsColorRadius", scene.getLightColours (), 4);
    this->addUniform ("g_FogDistanceColor", scene.getFogDistanceColour ());
    this->addUniform ("g_FogDistanceParams", scene.getFogDistanceParams ());
    this->addUniform ("g_FogHeightColor", scene.getFogHeightColour ());
    this->addUniform ("g_FogHeightParams", scene.getFogHeightParams ());
    this->addUniform ("g_OrientationForward", glm::vec3 (0.0f, 0.0f, 1.0f));
    this->addUniform ("g_OrientationRight", glm::vec3 (1.0f, 0.0f, 0.0f));
    this->addUniform ("g_OrientationUp", glm::vec3 (0.0f, 1.0f, 0.0f));
    this->addUniform ("g_Frametime", scene.getFrametime ());
    // the frame buffer's size, which is the size the screens show the scene (as on Windows,
    // where the frame buffer is the window's size)
    this->addUniform ("g_Screen", scene.getScreenUniform ());
    this->addUniform ("g_PointerState", &this->m_pointerState);
    this->addUniform ("g_ParallaxPosition", scene.getParallaxPosition ());
    for (const char* name : { "g_RenderVar0", "g_RenderVar1", "g_RenderVar2", "g_RenderVar3", "g_RenderVar4" }) {
	this->addUniform (name, glm::vec4 (0.0f));
    }
    this->addUniform ("g_ViewProjectionMatrix", &this->m_viewProjectionMatrix);
    this->addUniform ("g_PointerPosition", scene.getMousePosition ());
    this->addUniform ("g_PointerPositionLast", scene.getMousePositionLast ());
    if (this->m_effectTextureProjectionMatrix == nullptr) {
	this->m_effectTextureProjectionMatrix = &kIdentity;
	this->m_effectTextureProjectionMatrixInverse = &kIdentity;
    }
    this->addUniform ("g_EffectTextureProjectionMatrix", &this->m_effectTextureProjectionMatrix);
    this->addUniform ("g_EffectTextureProjectionMatrixInverse", &this->m_effectTextureProjectionMatrixInverse);
    this->addUniform ("g_TexelSize", scene.getTexelSizeUniform ());
    this->addUniform ("g_TexelSizeHalf", scene.getTexelSizeHalfUniform ());
    this->addUniform ("g_AudioSpectrum16Left", recorder.audio16Left, 16);
    this->addUniform ("g_AudioSpectrum16Right", recorder.audio16Right, 16);
    this->addUniform ("g_AudioSpectrum32Left", recorder.audio32Left, 32);
    this->addUniform ("g_AudioSpectrum32Right", recorder.audio32Right, 32);
    this->addUniform ("g_AudioSpectrum64Left", recorder.audio64Left, 64);
    this->addUniform ("g_AudioSpectrum64Right", recorder.audio64Right, 64);
}

void CPass::addAttribute (const std::string& name, GLint type, GLint elements, const GLuint* value) {
    const GLint id = glGetAttribLocation (this->m_programID, name.c_str ());

    if (id == -1) {
	return;
    }

    this->m_attribs.emplace_back (new AttribEntry (id, name, type, elements, value));
}

template <typename T> void CPass::addUniform (const std::string& name, UniformType type, T value) {
    GLint id = glGetUniformLocation (this->m_programID, name.c_str ());

    // parameter not found, can be ignored
    if (id == -1) {
	return;
    }

    // free the uniform that's already registered if it's there already
    const auto it = this->m_uniforms.find (name);

    if (it != this->m_uniforms.end ()) {
	delete it->second;
    }

    // build a copy of the value and allocate it somewhere
    T* newValue = new T (value);

    // uniform found, add it to the list
    this->m_uniforms.insert_or_assign (name, new UniformEntry (id, name, type, newValue, 1));
}

template <typename T> void CPass::addUniform (const std::string& name, UniformType type, T* value, int count) {
    // this version is used to reference to system variables so things like g_Time works fine
    GLint id = glGetUniformLocation (this->m_programID, name.c_str ());

    // parameter not found, can be ignored
    if (id == -1) {
	return;
    }

    // free the uniform that's already registered if it's there already

    if (const auto it = this->m_uniforms.find (name); it != this->m_uniforms.end ()) {
	delete it->second;
    }

    // uniform found, add it to the list
    this->m_uniforms.insert_or_assign (name, new UniformEntry (id, name, type, value, count));
}

template <typename T> void CPass::addUniform (const std::string& name, UniformType type, T** value) {
    // this version is used to reference to system variables so things like g_Time works fine
    const GLint id = glGetUniformLocation (this->m_programID, name.c_str ());

    // parameter not found, can be ignored
    if (id == -1) {
	return;
    }

    // free the uniform that's already registered if it's there already

    if (const auto it = this->m_uniforms.find (name); it != this->m_uniforms.end ()) {
	delete it->second;
    }

    // uniform found, add it to the list
    this->m_referenceUniforms.insert_or_assign (
	name, new ReferenceUniformEntry (id, name, type, reinterpret_cast<const void**> (value))
    );
}

void CPass::setupShaderVariables () {
    for (const auto& cur : this->m_shader->getVertex ().getParameters ()) {
	if (!this->m_uniforms.contains (cur->getName ())) {
	    this->addUniform (cur);
	}
    }

    for (const auto& cur : this->m_shader->getFragment ().getParameters ()) {
	if (!this->m_uniforms.contains (cur->getName ())) {
	    this->addUniform (cur);
	}
    }

    // apply material pass constants (e.g. constantshadervalues from the material JSON)
    for (const auto& [name, value] : this->m_pass.constants) {
	const auto [vertex, fragment] = this->m_shader->findParameter (name);

	if (vertex == nullptr && fragment == nullptr) {
	    continue;
	}

	ShaderVariable* var = vertex == nullptr ? fragment : vertex;
	this->addUniform (var, value->value.get ());
    }

    // apply override constants (highest priority, overrides both defaults and pass constants)
    for (const auto& [name, value] : this->m_override.constants) {
	const auto [vertex, fragment] = this->m_shader->findParameter (name);

	if (vertex == nullptr && fragment == nullptr) {
	    continue;
	}

	ShaderVariable* var = vertex == nullptr ? fragment : vertex;
	this->addUniform (var, value->value.get ());
    }
}

// define some basic methods for the template
void CPass::addUniform (ShaderVariable* value) {
    // no need to re-implement this, call the version that takes a CDynamicValue as second parameter
    // and that handles casting and everything
    this->addUniform (value, value);
}

void CPass::addUniform (const ShaderVariable* value, const DynamicValue* setting) {
    if (value->is<ShaderVariableFloat> ()) {
	this->addUniform (value->getName (), &setting->getFloat ());
    } else if (value->is<ShaderVariableInteger> ()) {
	this->addUniform (value->getName (), &setting->getInt ());
    } else if (value->is<ShaderVariableVector2> ()) {
	this->addUniform (value->getName (), &setting->getVec2 ());
    } else if (value->is<ShaderVariableVector3> ()) {
	this->addUniform (value->getName (), &setting->getVec3 ());
    } else if (value->is<ShaderVariableVector4> ()) {
	this->addUniform (value->getName (), &setting->getVec4 ());
    } else {
	sLog.error ("Cannot convert setting dynamic value  to ", value->getName (), ". Using default value");
    }
}

void CPass::addUniform (const std::string& name, int value) { this->addUniform (name, UniformType::Integer, value); }

void CPass::addUniform (const std::string& name, const int* value, int count) {
    this->addUniform (name, UniformType::Integer, value, count);
}

void CPass::addUniform (const std::string& name, const int** value) {
    this->addUniform (name, UniformType::Integer, value);
}

void CPass::addUniform (const std::string& name, double value) { this->addUniform (name, UniformType::Double, value); }

void CPass::addUniform (const std::string& name, const double* value, int count) {
    this->addUniform (name, UniformType::Double, value, count);
}

void CPass::addUniform (const std::string& name, const double** value) {
    this->addUniform (name, UniformType::Double, value);
}

void CPass::addUniform (const std::string& name, float value) { this->addUniform (name, UniformType::Float, value); }

void CPass::addUniform (const std::string& name, const float* value, int count) {
    this->addUniform (name, UniformType::Float, value, count);
}

void CPass::addUniform (const std::string& name, const float** value) {
    this->addUniform (name, UniformType::Float, value);
}

void CPass::addUniform (const std::string& name, glm::vec2 value) {
    this->addUniform (name, UniformType::Vector2, value);
}

void CPass::addUniform (const std::string& name, const glm::vec2* value) {
    this->addUniform (name, UniformType::Vector2, value, 1);
}

void CPass::addUniform (const std::string& name, const glm::vec2** value) {
    this->addUniform (name, UniformType::Vector2, value, 1);
}

void CPass::addUniform (const std::string& name, glm::vec3 value) {
    this->addUniform (name, UniformType::Vector3, value);
}

void CPass::addUniform (const std::string& name, const glm::vec3* value) {
    this->addUniform (name, UniformType::Vector3, value, 1);
}

void CPass::addUniformArray (const std::string& name, const glm::vec3* value, const int count) {
    this->addUniform (name, UniformType::Vector3, value, count);
}

void CPass::addUniformArray (const std::string& name, const glm::vec4* value, const int count) {
    this->addUniform (name, UniformType::Vector4, value, count);
}

void CPass::addUniform (const std::string& name, const glm::vec3** value) {
    this->addUniform (name, UniformType::Vector3, value);
}

void CPass::addUniform (const std::string& name, const glm::vec4 value) {
    this->addUniform (name, UniformType::Vector4, value);
}

void CPass::addUniform (const std::string& name, const glm::vec4* value) {
    this->addUniform (name, UniformType::Vector4, value, 1);
}

void CPass::addUniform (const std::string& name, const glm::vec4** value) {
    this->addUniform (name, UniformType::Vector4, value);
}

void CPass::addUniform (const std::string& name, const glm::mat3& value) {
    this->addUniform (name, UniformType::Matrix3, value);
}

void CPass::addUniform (const std::string& name, const glm::mat3* value) {
    this->addUniform (name, UniformType::Matrix3, value, 1);
}

void CPass::addUniform (const std::string& name, const glm::mat3** value) {
    this->addUniform (name, UniformType::Matrix3, value);
}

void CPass::addUniform (const std::string& name, const glm::mat4 value) {
    this->addUniform (name, UniformType::Matrix4, value);
}

void CPass::addUniform (const std::string& name, const glm::mat4* value) {
    this->addUniform (name, UniformType::Matrix4, value, 1);
}

void CPass::addUniform (const std::string& name, const glm::mat4** value) {
    this->addUniform (name, UniformType::Matrix4, value);
}
