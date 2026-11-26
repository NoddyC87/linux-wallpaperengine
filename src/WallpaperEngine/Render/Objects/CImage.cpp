#include "CImage.h"

#include "WallpaperEngine/VideoPlayback/MPV/GLPlayer.h"

#include "CRenderable.h"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <optional>
#include <sstream>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtx/rotate_vector.hpp>
#undef GLM_ENABLE_EXPERIMENTAL

#include "WallpaperEngine/Data/Model/DynamicValue.h"
#include "WallpaperEngine/Data/Model/Material.h"
#include "WallpaperEngine/Data/Model/Object.h"
#include "WallpaperEngine/Data/Model/UserSetting.h"
#include "WallpaperEngine/Data/Parsers/MaterialParser.h"
#include "WallpaperEngine/Data/Utils/BinaryReader.h"
#include "WallpaperEngine/Data/Utils/MemoryStream.h"
#include "WallpaperEngine/Logging/Log.h"

using namespace WallpaperEngine;
using namespace WallpaperEngine::Render::Objects;
using namespace WallpaperEngine::Render::Objects::Effects;
using namespace WallpaperEngine::Data::Parsers;
using namespace WallpaperEngine::Data::Builders;
using namespace WallpaperEngine::Data::Utils;

namespace { }

CImage::ResolvedTransform CImage::resolveTransform (const Object& object) const {
    return resolveTransform (this->getScene (), object);
}

CImage::ResolvedTransform CImage::resolveTransform (const Wallpapers::CScene& scene, const Object& object) {
    // the position, axis lengths and in-plane rotation of the layer's world matrix
    const glm::mat4 world = scene.getWorldMatrix (object);
    return { glm::vec3 (world[3]),
	     glm::vec3 (
		 glm::length (glm::vec3 (world[0])), glm::length (glm::vec3 (world[1])),
		 glm::length (glm::vec3 (world[2]))
	     ),
	     std::atan2 (world[0].y, world[0].x) };
}

CImage::CImage (Wallpapers::CScene& scene, const Image& image) :
    CObject (scene, image), CRenderable (scene, image, *image.model->material), m_sceneSpacePosition (GL_NONE),
    m_copySpacePosition (GL_NONE), m_passSpacePosition (GL_NONE), m_texcoordCopy (GL_NONE), m_texcoordPass (GL_NONE),
    m_modelViewProjectionScreen (), m_modelViewProjectionPass (glm::mat4 (1.0)), m_modelViewProjectionCopy (),
    m_modelViewProjectionScreenInverse (), m_modelViewProjectionPassInverse (glm::inverse (m_modelViewProjectionPass)),
    m_modelViewProjectionCopyInverse (), m_modelMatrix (), m_viewProjectionMatrix (), m_image (image), m_pos (),
    m_initialized (false) {
    // register any properties in use on this object

    // get scene width and height to calculate positions
    auto scene_width = static_cast<float> (scene.getWidth ());
    auto scene_height = static_cast<float> (scene.getHeight ());

    const auto transform = this->resolveTransform (this->getImage ());
    glm::vec3 origin = transform.origin;
    glm::vec2 size = this->getSize ();
    glm::vec3 scale = transform.scale;

    this->detectTexture ();

    // detect texture (if any)
    if (this->m_texture == nullptr) {
	if (this->m_image.model->solidlayer && size.x == 0.0f && size.y == 0.0f) {
	    size.x = scene_width;
	    size.y = scene_height;
	}
	// if (this->m_image->isSolid ()) // layer receives cursor events:
	// https://docs.wallpaperengine.io/en/scene/scenescript/reference/event/cursor.html same applies to effects
	// TODO: create a dummy texture of correct size, fbo constructors should be enough, but this should be properly
	// handled
	this->m_texture = std::make_shared<CFBO> (
	    "", TextureFormat_ARGB8888, TextureFlags_NoFlags, 1, size.x, size.y, size.x, size.y
	);
    }

    // a project layer without a size of its own is as large as the scene
    if ((size.x == 0.0f || size.y == 0.0f) && this->getImage ().model->projectLayer) {
	size = { scene_width, scene_height };
    }

    // If the wallpaper doesn't specify a size, fall back to the texture or model dimensions
    // The model's width/height is the layer's authored size; the first texture can be something
    // else entirely (Deep Space's background lists a 480x270 flow mask first, and was drawn
    // quarter-size). Only fall back to the texture when the model gives no size.
    if ((size.x == 0.0f || size.y == 0.0f) && this->getImage ().model->width.has_value ()
	&& this->getImage ().model->height.has_value () && this->getImage ().model->width.value () > 0
	&& this->getImage ().model->height.value () > 0) {
	size.x = static_cast<float> (this->getImage ().model->width.value ());
	size.y = static_cast<float> (this->getImage ().model->height.value ());
    } else if ((size.x == 0.0f || size.y == 0.0f) && this->m_texture != nullptr) {
	size.x = static_cast<float> (this->m_texture->getRealWidth ());
	size.y = static_cast<float> (this->m_texture->getRealHeight ());
    }

    // fullscreen layers should use the whole projection's size
    // TODO: WHAT SHOULD AUTOSIZE DO?
    if (this->getImage ().model->fullscreen) {
	size = { scene_width, scene_height };
	origin = { scene_width / 2, scene_height / 2, 0 };

	// TODO: CHANGE ALIGNMENT TOO?
    }
    this->m_size = size;

    glm::vec2 scaledSize = size * glm::vec2 (scale);

    // calculate the center and shift from there
    this->m_pos.x = origin.x - (scaledSize.x / 2);
    this->m_pos.w = origin.y + (scaledSize.y / 2);
    this->m_pos.z = origin.x + (scaledSize.x / 2);
    this->m_pos.y = origin.y - (scaledSize.y / 2);

    if (this->getImage ().alignment.find ("top") != std::string::npos) {
	this->m_pos.y -= scaledSize.y / 2;
	this->m_pos.w -= scaledSize.y / 2;
    } else if (this->getImage ().alignment.find ("bottom") != std::string::npos) {
	this->m_pos.y += scaledSize.y / 2;
	this->m_pos.w += scaledSize.y / 2;
    }

    if (this->getImage ().alignment.find ("left") != std::string::npos) {
	this->m_pos.x += scaledSize.x / 2;
	this->m_pos.z += scaledSize.x / 2;
    } else if (this->getImage ().alignment.find ("right") != std::string::npos) {
	this->m_pos.x -= scaledSize.x / 2;
	this->m_pos.z -= scaledSize.x / 2;
    }

    // wallpaper engine
    this->m_pos.x -= scene_width / 2;
    this->m_pos.y = scene_height / 2 - this->m_pos.y;
    this->m_pos.z -= scene_width / 2;
    this->m_pos.w = scene_height / 2 - this->m_pos.w;

    // register both FBOs into the scene
    std::ostringstream nameA, nameB;

    // TODO: determine when _rt_imageLayerComposite and _rt_imageLayerAlbedo is used
    nameA << "_rt_imageLayerComposite_" << this->getImage ().id << "_a";
    nameB << "_rt_imageLayerComposite_" << this->getImage ().id << "_b";

    this->m_currentMainFBO = this->m_mainFBO = scene.create (
	nameA.str (), TextureFormat_ARGB8888, this->getLayerTextureFlags (), 1, { size.x, size.y }, { size.x, size.y }
    );
    this->m_currentSubFBO = this->m_subFBO = scene.create (
	nameB.str (), TextureFormat_ARGB8888, this->getLayerTextureFlags (), 1, { size.x, size.y }, { size.x, size.y }
    );

    if (scene.isHdr ()) {
	// the layer's own pictures hold colours brighter than white too
	this->m_mainFBO->makeFloat ();
	this->m_subFBO->makeFloat ();
    }

    // build a list of vertices, these might need some change later (or maybe invert the camera)
    // the quad in the layer's own space: centred on its origin, y up. The layer's world matrix
    // places it in the scene (updateScreenSpacePosition)
    const GLfloat halfWidth = size.x / 2.0f;
    const GLfloat halfHeight = size.y / 2.0f;
    GLfloat sceneSpacePosition[]
	= { -halfWidth, -halfHeight, 0.0f, -halfWidth, halfHeight, 0.0f, halfWidth, -halfHeight, 0.0f,
	    halfWidth,  -halfHeight, 0.0f, -halfWidth, halfHeight, 0.0f, halfWidth, halfHeight,  0.0f };

    float width = 1.0f;
    float height = 1.0f;

    if (this->getTexture ()->isAnimated ()) {
	// animated images use different coordinates as they're essentially a texture atlas
	width = static_cast<float> (this->getTexture ()->getRealWidth ())
	    / static_cast<float> (this->getTexture ()->getTextureWidth (0));
	height = static_cast<float> (this->getTexture ()->getRealHeight ())
	    / static_cast<float> (this->getTexture ()->getTextureHeight (0));
    }
    // calculate the correct texCoord limits for the texture based on the texture screen size and real size
    else if (
	this->getTexture () != nullptr
	&& (this->getTexture ()->getTextureWidth (0) != this->getTexture ()->getRealWidth ()
	    || this->getTexture ()->getTextureHeight (0) != this->getTexture ()->getRealHeight ())
    ) {
	// Account for padding in non-power-of-two textures: clamp UVs to the real content
	width = static_cast<float> (this->getTexture ()->getRealWidth ())
	    / static_cast<float> (this->getTexture ()->getTextureWidth (0));
	height = static_cast<float> (this->getTexture ()->getRealHeight ())
	    / static_cast<float> (this->getTexture ()->getTextureHeight (0));
    }

    // TODO: RECALCULATE THESE POSITIONS FOR PASSTHROUGH SO THEY TAKE THE RIGHT PART OF THE TEXTURE
    float x = 0.0f;
    float y = 0.0f;

    if (this->getTexture ()->isAnimated ()) {
	// animations should be copied completely
	x = 0.0f;
	y = 0.0f;
	width = 1.0f;
	height = 1.0f;
    }

    GLfloat realWidth = size.x;
    GLfloat realHeight = size.y;
    GLfloat realX = 0.0;
    GLfloat realY = 0.0;

    if (this->getImage ().model->passthrough) {
	// Passthrough shaders fill the destination FBO from texcoords and sample the scene using positions.
	// Keep the destination quad full-screen in local FBO space, but pass scene-space positions through.
	x = 0.0f;
	y = 0.0f;
	width = 1.0f;
	height = 1.0f;
	// the layer's own quad (see sceneSpacePosition), paired with the texture coordinates below
	realX = -size.x / 2.0f;
	realY = size.y / 2.0f;
	realWidth = size.x / 2.0f;
	realHeight = -size.y / 2.0f;

	if (this->getImage ().model->fullscreen) {
	    realX = -1.0;
	    realY = -1.0;
	    realWidth = 1.0;
	    realHeight = 1.0;
	}
    }

    this->applyQuadInset (x, y, width, height);
    GLfloat texcoordCopy[] = { x, height, x, y, width, height, width, height, x, y, width, y };

    GLfloat copySpacePosition[] = { realX,     realHeight, 0.0f, realX, realY, 0.0f, realWidth, realHeight, 0.0f,
				    realWidth, realHeight, 0.0f, realX, realY, 0.0f, realWidth, realY,      0.0f };

    GLfloat texcoordPass[] = { 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f };

    GLfloat passSpacePosition[]
	= { -1.0, 1.0, 0.0f, -1.0, -1.0, 0.0f, 1.0, 1.0, 0.0f, 1.0, 1.0, 0.0f, -1.0, -1.0, 0.0f, 1.0, -1.0, 0.0f };

    // bind vertex list to the openGL buffers
    glGenBuffers (1, &this->m_sceneSpacePosition);
    glBindBuffer (GL_ARRAY_BUFFER, this->m_sceneSpacePosition);
    glBufferData (GL_ARRAY_BUFFER, sizeof (sceneSpacePosition), sceneSpacePosition, GL_STATIC_DRAW);

    glGenBuffers (1, &this->m_copySpacePosition);
    glBindBuffer (GL_ARRAY_BUFFER, this->m_copySpacePosition);
    glBufferData (GL_ARRAY_BUFFER, sizeof (copySpacePosition), copySpacePosition, GL_STATIC_DRAW);

    // bind pass' vertex list to the openGL buffers
    glGenBuffers (1, &this->m_passSpacePosition);
    glBindBuffer (GL_ARRAY_BUFFER, this->m_passSpacePosition);
    glBufferData (GL_ARRAY_BUFFER, sizeof (passSpacePosition), passSpacePosition, GL_STATIC_DRAW);

    glGenBuffers (1, &this->m_texcoordCopy);
    glBindBuffer (GL_ARRAY_BUFFER, this->m_texcoordCopy);
    glBufferData (GL_ARRAY_BUFFER, sizeof (texcoordCopy), texcoordCopy, GL_STATIC_DRAW);

    glGenBuffers (1, &this->m_texcoordPass);
    glBindBuffer (GL_ARRAY_BUFFER, this->m_texcoordPass);
    glBufferData (GL_ARRAY_BUFFER, sizeof (texcoordPass), texcoordPass, GL_STATIC_DRAW);

    this->m_hasPuppetMesh = this->loadPuppetMesh (size);

    // compute the center of the image in scene space for rotation
    this->m_sceneCenter
	= glm::vec3 ((this->m_pos.x + this->m_pos.z) / 2.0f, (this->m_pos.y + this->m_pos.w) / 2.0f, 0.0f);

    this->m_modelViewProjectionScreen
	= this->getScene ().getCamera ().getProjection () * this->getScene ().getCamera ().getLookAt ();

    if (this->getImage ().model->passthrough) {
	this->m_modelViewProjectionCopy = this->m_modelViewProjectionScreen;
    } else {
	this->m_modelViewProjectionCopy = glm::ortho<float> (0.0, size.x, 0.0, size.y);
    }
    this->m_modelViewProjectionCopyInverse = glm::inverse (this->m_modelViewProjectionCopy);
    this->m_modelMatrix = glm::ortho<float> (0.0, size.x, 0.0, size.y);
    this->m_viewProjectionMatrix = glm::mat4 (1.0);

    // ensure the input texture is marked as used
    // this makes video playback start if it's not already
    this->m_texture->incrementUsageCount ();
}

CImage::~CImage () {
    this->m_texture->decrementUsageCount ();

    // delete passes first as they depend on the image's data
    for (auto* pass : this->m_passes) {
	delete pass;
    }

    this->m_passes.clear ();

    // free any gl resources
    glDeleteBuffers (1, &this->m_sceneSpacePosition);
    glDeleteBuffers (1, &this->m_copySpacePosition);
    glDeleteBuffers (1, &this->m_passSpacePosition);
    glDeleteBuffers (1, &this->m_texcoordCopy);
    glDeleteBuffers (1, &this->m_texcoordPass);
    if (this->m_puppetSpacePosition != GL_NONE) {
	glDeleteBuffers (1, &this->m_puppetSpacePosition);
    }
    if (this->m_puppetTexCoord != GL_NONE) {
	glDeleteBuffers (1, &this->m_puppetTexCoord);
    }
    if (this->m_puppetIndices != GL_NONE) {
	glDeleteBuffers (1, &this->m_puppetIndices);
    }
}

bool CImage::loadPuppetMesh (const glm::vec2& size) {
    if (!this->getImage ().model->puppet.has_value ()) {
	return false;
    }
    const std::string& file = *this->getImage ().model->puppet;

    try {
	const auto stream = this->getScene ().getScene ().project.assetLocator->read (file);
	const std::vector<uint8_t> data { std::istreambuf_iterator<char> (*stream), std::istreambuf_iterator<char> () };
	this->m_puppetModel = Data::Parsers::MdlParser::parse (data);
    } catch (const std::exception& ex) {
	sLog.error ("Could not load puppet mesh ", file, ": ", ex.what ());
	return false;
    }
    if (this->m_puppetModel.meshes.empty ()) {
	sLog.error ("The puppet ", file, " has no mesh that can be drawn");
	return false;
    }
    // a puppet is one mesh over the picture
    const auto& mesh = this->m_puppetModel.meshes.front ();
    int uvOffset = -1;
    for (const auto& attribute : Data::Parsers::MdlParser::layout (mesh.vertexFlags)) {
	if (std::string (attribute.name) == "a_TexCoord") {
	    uvOffset = attribute.offset;
	}
    }
    if (uvOffset < 0 || (mesh.vertexFlags & 0x1) == 0 || mesh.wideIndices) {
	sLog.error ("The puppet ", file, " has a mesh of a kind that is not drawn");
	return false;
    }

    const size_t vertexCount = mesh.vertexCount ();
    this->m_puppetRawPositions.resize (vertexCount * 3);
    for (size_t index = 0; index < vertexCount; index++) {
	const uint8_t* vertex = mesh.vertices.data () + index * mesh.stride;
	std::memcpy (this->m_puppetRawPositions.data () + index * 3, vertex, sizeof (GLfloat) * 3);
    }
    // where every vertex lies in the flat picture: what it shows of the layer's own picture
    this->m_puppetRestPositions = this->m_puppetRawPositions;

    // the animations the scene plays on it
    this->m_puppetRig = std::make_unique<PuppetRig> (this->m_puppetModel, this->getImage ().animationLayers);

    this->updatePuppetPositionBuffer (size);

    glGenBuffers (1, &this->m_puppetIndices);
    glBindBuffer (GL_ELEMENT_ARRAY_BUFFER, this->m_puppetIndices);
    glBufferData (
	GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr> (mesh.indices.size ()), mesh.indices.data (), GL_STATIC_DRAW
    );
    this->m_puppetIndexCount = static_cast<GLsizei> (mesh.indexCount ());

    sLog.out (
	"Loaded puppet ", file, ": version ", this->m_puppetModel.version, ", ", vertexCount, " vertices, ",
	this->m_puppetModel.bones.size (), " bones, ", this->m_puppetModel.animations.size (), " animations, ",
	this->m_puppetRig->layers ().size (), " animation layers"
    );
    return true;
}

void CImage::animatePuppet () {
    if (!this->m_hasPuppetMesh || this->m_puppetRig == nullptr || !this->m_puppetRig->animated ()
	|| this->m_puppetRig->idle ()) {
	return;
    }
    this->m_puppetRig->step (*this->getScene ().getFrametime ());
    this->m_puppetRawPositions
	= PuppetAnimator::skin (this->m_puppetModel.meshes.front (), this->m_puppetRig->skeleton ().palette);
    this->updatePuppetPositionBuffer (this->m_size);
}

void CImage::updatePuppetPositionBuffer (const glm::vec2& size) {
    if (this->m_puppetRawPositions.empty ()) {
	return;
    }

    // places in the layer, from its middle with y up, as the layer's quad in the scene
    std::vector<GLfloat> positions;
    positions.reserve (this->m_puppetRawPositions.size ());
    for (size_t index = 0; index + 2 < this->m_puppetRawPositions.size (); index += 3) {
	positions.push_back (this->m_puppetRawPositions[index]);
	positions.push_back (this->m_puppetRawPositions[index + 1]);
	// a puppet is flat: its depth only orders its parts in the editor, and would push them out of the picture
	positions.push_back (0.0f);
    }
    if (this->m_puppetSpacePosition == GL_NONE) {
	glGenBuffers (1, &this->m_puppetSpacePosition);
    }
    glBindBuffer (GL_ARRAY_BUFFER, this->m_puppetSpacePosition);
    glBufferData (GL_ARRAY_BUFFER, positions.size () * sizeof (GLfloat), positions.data (), GL_DYNAMIC_DRAW);

    if (size == this->m_puppetTexCoordSize && this->m_puppetTexCoord != GL_NONE) {
	return;
    }
    // what each vertex shows: the layer's own picture (the flat image after its effects) where
    // the vertex lies in the flat picture, as the layer's quad maps it
    std::vector<GLfloat> texcoords;
    texcoords.reserve (this->m_puppetRestPositions.size () / 3 * 2);
    for (size_t index = 0; index + 2 < this->m_puppetRestPositions.size (); index += 3) {
	texcoords.push_back (this->m_puppetRestPositions[index] / size.x + 0.5f);
	texcoords.push_back (0.5f - this->m_puppetRestPositions[index + 1] / size.y);
    }
    if (this->m_puppetTexCoord == GL_NONE) {
	glGenBuffers (1, &this->m_puppetTexCoord);
    }
    glBindBuffer (GL_ARRAY_BUFFER, this->m_puppetTexCoord);
    glBufferData (GL_ARRAY_BUFFER, texcoords.size () * sizeof (GLfloat), texcoords.data (), GL_STATIC_DRAW);
    this->m_puppetTexCoordSize = size;
}

void CImage::setupPuppetGeometryCallback (Effects::CPass* pass) const {
    pass->setGeometryCallback (
	[this, pass] () {
	    const GLint position = glGetAttribLocation (pass->getProgramID (), "a_Position");
	    const GLint texCoord = glGetAttribLocation (pass->getProgramID (), "a_TexCoord");

	    if (position >= 0) {
		glEnableVertexAttribArray (position);
		glBindBuffer (GL_ARRAY_BUFFER, this->m_puppetSpacePosition);
		glVertexAttribPointer (position, 3, GL_FLOAT, GL_FALSE, 0, nullptr);
	    }

	    if (texCoord >= 0) {
		glEnableVertexAttribArray (texCoord);
		glBindBuffer (GL_ARRAY_BUFFER, this->m_puppetTexCoord);
		glVertexAttribPointer (texCoord, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
	    }
	},
	[this] () {
	    // a puppet's mesh is flat and seen from one side only; which way its triangles turn
	    // depends on how it was made, so none are left out
	    glDisable (GL_CULL_FACE);
	    glBindBuffer (GL_ELEMENT_ARRAY_BUFFER, this->m_puppetIndices);
	    glDrawElements (GL_TRIANGLES, this->m_puppetIndexCount, GL_UNSIGNED_SHORT, nullptr);
	},
	[pass] () {
	    const GLint position = glGetAttribLocation (pass->getProgramID (), "a_Position");
	    const GLint texCoord = glGetAttribLocation (pass->getProgramID (), "a_TexCoord");

	    if (position >= 0) {
		glDisableVertexAttribArray (position);
	    }

	    if (texCoord >= 0) {
		glDisableVertexAttribArray (texCoord);
	    }
	}
    );
}

Effects::CPass* CImage::findPass (const ImageEffect* effect, const int index) const {
    for (const auto& entry : this->m_effectPasses) {
	if (entry.effect == effect && entry.index == index) {
	    return entry.pass;
	}
    }
    return nullptr;
}

std::vector<bool> CImage::effectVisibility () const {
    std::vector<bool> visible;
    visible.reserve (this->m_image.effects.size ());
    for (const auto& effect : this->m_image.effects) {
	visible.push_back (effect->visible->value->getBool ());
    }
    return visible;
}

void CImage::followSceneSize () const {
    this->getScene ().followSceneSize (this->m_mainFBO);
    this->getScene ().followSceneSize (this->m_subFBO);
}

void CImage::rebuildPasses () {
    for (auto* pass : this->m_passes) {
	delete pass;
    }
    this->m_passes.clear ();
    this->m_effectPasses.clear ();
    this->m_passFlips.clear ();
    this->m_swaps.clear ();
    this->m_filteredBinds.clear ();
    this->m_virtualPassess.clear ();
    this->m_currentMainFBO = this->m_mainFBO;
    this->m_currentSubFBO = this->m_subFBO;
    this->m_initialized = false;
    this->setup ();
}

void CImage::setup () {
    // do not double-init stuff, that's bad!
    if (this->m_initialized) {
	return;
    }

    // which effects are switched on decides the whole chain; render () rebuilds it when this changes
    this->m_effectVisibility = this->effectVisibility ();

    // TODO: CHECK ORDER OF THINGS, 2419444134'S ID 27 DEPENDS ON 104'S COMPOSITE_A WHEN OUR LAST RENDER IS ON
    // COMPOSITE_B
    // TODO: SUPPORT PASSTHROUGH (IT'S A SHADER)
    if (this->m_image.model->passthrough) {
	// passthrough images without effects are bad, do not draw them
	if (this->m_image.effects.empty ()) {
	    return;
	}

	// Some have attempted to declare effects with visible set to false.
	bool allEffectsInvisible = true;
	for (const auto& cur : this->m_image.effects) {
	    if (cur->visible->value->getBool ()) {
		allEffectsInvisible = false;
		break;
	    }
	}

	if (allEffectsInvisible) {
	    return;
	}
    }

    const auto& debug = this->getScene ().getContext ().getApp ().getContext ().settings.render.debug;

    // copy pass to the composite layer
    int ownIndex = 0;
    for (const auto& cur : this->getImage ().model->material->passes) {
	this->m_passes.push_back (
	    new CPass (*this, std::make_shared<FBOProvider> (this), *cur, std::nullopt, std::nullopt, std::nullopt)
	);
	this->m_effectPasses.push_back ({ nullptr, ownIndex++, this->m_passes.back () });
	this->m_passFlips.push_back (true);
    }

    // prepare the passes list
    if (!debug.baseOnly && !this->getImage ().effects.empty ()) {
	// generate the effects used by this material
	for (const auto& cur : this->m_image.effects) {
	    if (std::find (debug.skipEffects.begin (), debug.skipEffects.end (), static_cast<int> (cur->id))
		!= debug.skipEffects.end ()) {
		continue;
	    }

	    // do not add non-visible effects, this might need some adjustements tho as some effects might not be
	    // visible but affect the output of the image...
	    if (!cur->visible->value->getBool ()) {
		continue;
	    }

	    const auto fboProvider = std::make_shared<FBOProvider> (this);

	    // create the effect's targets, leaving out the ones whose conditions do not hold
	    for (const auto& fbo : cur->effect->fbos) {
		if (conditionsHold (fbo->conditions, cur->combos)) {
		    const auto made = fboProvider->create (*fbo, this->getLayerTextureFlags (), this->getSize ());
		    // targets "in the format of the screen" follow an HDR scene
		    if (this->getScene ().isHdr () && fbo->format.ends_with ("_backbuffer")) {
			made->makeFloat ();
		    }
		}
	    }

	    // Draw passes without a target write to the layer's own buffer. The result becomes the
	    // input of what follows after a pass marked "compose" and after the effect's last such
	    // pass; any others draw over the same buffer and still read the effect's input.
	    const EffectPass* lastOpenPass = nullptr;
	    for (const auto& pass : cur->effect->passes) {
		if (pass->material.has_value () && !pass->target.has_value ()
		    && conditionsHold (pass->conditions, cur->combos)) {
		    lastOpenPass = pass.get ();
		}
	    }

	    auto curEffect = cur->effect->passes.begin ();
	    auto endEffect = cur->effect->passes.end ();
	    auto curOverride = cur->passOverrides.begin ();
	    auto endOverride = cur->passOverrides.end ();
	    // counts the effect's steps that draw with a material: scripts name them by this
	    int materialIndex = 0;

	    for (; curEffect != endEffect; ++curEffect) {
		const EffectPass& effectPass = **curEffect;
		const bool applies = conditionsHold (effectPass.conditions, cur->combos);

		if (!effectPass.material.has_value ()) {
		    if (!applies) {
			continue;
		    }
		    if (!effectPass.command.has_value () || !effectPass.source.has_value ()
			|| !effectPass.target.has_value ()) {
			sLog.error ("Effect step without a material needs a command, a source and a target");
			continue;
		    }

		    if (effectPass.command == Command_Swap) {
			// exchange two targets once the passes so far have drawn: what was written
			// this frame is what the effect reads next frame
			const auto first = fboProvider->find (*effectPass.source);
			const auto second = fboProvider->find (*effectPass.target);
			if (first == nullptr || second == nullptr) {
			    sLog.error ("Effect swap names a target that does not exist");
			    continue;
			}
			this->m_swaps.push_back ({ this->m_passes.size (), first, second });
			continue;
		    }

		    auto virtualPass
			= std::make_unique<MaterialPass> (MaterialPass { .blending = BlendingMode_Normal,
									 .cullmode = CullingMode_Disable,
									 .depthtest = DepthtestMode_Disabled,
									 .depthwrite = DepthwriteMode_Disabled,
									 .shader = "commands/copy",
									 .textures = { { 0, *effectPass.source } },
									 .combos = {},
									 .constants = {} });

		    const auto& config = *this->m_virtualPassess.emplace_back (std::move (virtualPass));

		    // build a pass for a copy shader
		    this->m_passes.push_back (new CPass (
			*this, fboProvider, config, std::nullopt, std::nullopt, (*curEffect)->target.value ()
		    ));
		    this->m_passFlips.push_back (true);
		} else {
		    if (applies) {
			// bindings whose own conditions do not hold are left out
			const TextureMap* binds = &effectPass.binds;
			if (!effectPass.bindConditions.empty ()) {
			    auto& filtered = this->m_filteredBinds.emplace_back (effectPass.binds);
			    for (const auto& [slot, conditions] : effectPass.bindConditions) {
				if (!conditionsHold (conditions, cur->combos)) {
				    filtered.erase (slot);
				}
			    }
			    binds = &filtered;
			}

			for (auto& pass : effectPass.material.value ()->passes) {
			    const auto override = curOverride != endOverride
				? **curOverride
				: std::optional<std::reference_wrapper<const ImageEffectPassOverride>> (std::nullopt);
			    const auto target = (*curEffect)->target.has_value ()
				? *(*curEffect)->target
				: std::optional<std::reference_wrapper<std::string>> (std::nullopt);

			    this->m_passes.push_back (new CPass (*this, fboProvider, *pass, override, *binds, target));
			    this->m_effectPasses.push_back ({ cur.get (), materialIndex, this->m_passes.back () });
			    this->m_passFlips.push_back (
				effectPass.target.has_value () || effectPass.compose || &effectPass == lastOpenPass
			    );
			}
		    }

		    // the scene lists its per-pass settings by position, skipped passes included
		    if (curOverride != endOverride) {
			++curOverride;
		    }
		    ++materialIndex;
		}
	    }
	}
    }

    // blend modes 0 and 31 both mean "normal": no extra pass
    if (const int blendMode = this->m_image.colorBlendMode->value->getInt ();
	!debug.baseOnly && blendMode > 0 && blendMode != 31) {
	this->m_materials.colorBlending.material
	    = MaterialParser::load (this->getScene ().getScene ().project, "materials/util/effectpassthrough.json");
	this->m_materials.colorBlending.override = std::make_unique<ImageEffectPassOverride> (ImageEffectPassOverride {
            .id = -1,
            .combos = {
                {"BLENDMODE", this->m_image.colorBlendMode->value->getInt()},
            },
            .constants = {},
            .textures = {},
        });

	this->m_passes.push_back (new CPass (
	    *this, std::make_shared<FBOProvider> (this), **this->m_materials.colorBlending.material->passes.begin (),
	    *this->m_materials.colorBlending.override, std::nullopt, std::nullopt
	));
	this->m_passFlips.push_back (true);
	// the passes before this one have applied the layer's colour already
	this->m_passes.back ()->useNeutralColour ();
    }

    // A puppet's flat picture goes through the layer's effects in the layer's own picture, which
    // its mesh then puts into the scene: a puppet layer without effects gets a pass that does that
    if (this->m_hasPuppetMesh && this->m_passes.size () == 1 && !debug.baseOnly) {
	this->m_materials.colorBlending.material
	    = MaterialParser::load (this->getScene ().getScene ().project, "materials/util/effectpassthrough.json");
	this->m_materials.colorBlending.override = std::make_unique<ImageEffectPassOverride> (ImageEffectPassOverride {
	    .id = -1, .combos = {}, .constants = {}, .textures = {} });
	this->m_passes.push_back (new CPass (
	    *this, std::make_shared<FBOProvider> (this), **this->m_materials.colorBlending.material->passes.begin (),
	    *this->m_materials.colorBlending.override, std::nullopt, std::nullopt
	));
	this->m_passFlips.push_back (true);
	this->m_passes.back ()->useNeutralColour ();
    }

    // if there's more than one pass the blendmode has to be moved from the beginning to the end
    if (this->m_passes.size () > 1) {
	const auto first = this->m_passes.begin ();
	const auto last = this->m_passes.rbegin ();

	(*last)->setBlendingMode ((*first)->getBlendingMode ());
	(*first)->setBlendingMode (BlendingMode_Normal);
    }

    CRenderable::setup ();

    this->setupPasses ();
    this->m_initialized = true;
}

void CImage::setupPasses () {
    // do a pass on everything and setup proper inputs and values
    std::shared_ptr<const CFBO> drawTo = this->m_currentMainFBO;
    std::shared_ptr<const TextureProvider> asInput = this->getTexture ();
    GLuint texcoord = this->getTexCoordCopy ();

    auto cur = this->m_passes.begin ();
    auto end = this->m_passes.end ();
    bool first = true;
    bool inTargetEffectSequence = false;
    std::shared_ptr<const TextureProvider> effectInput = nullptr;

    for (; cur != end; ++cur) {
	// TODO: PROPERLY CHECK EFFECT'S VISIBILITY AND TAKE IT INTO ACCOUNT
	// TODO: THIS REQUIRES ON-THE-FLY EVALUATION OF EFFECTS VISIBILITY TO FIGURE OUT
	// TODO: WHICH ONE IS THE LAST + A FEW OTHER THINGS
	Effects::CPass* pass = *cur;
	std::shared_ptr<const CFBO> prevDrawTo = drawTo;
	bool writesToTarget = false;
	const bool isFirstPass = first;
	GLuint spacePosition = (isFirstPass) ? this->getCopySpacePosition () : this->getPassSpacePosition ();
	const glm::mat4* projection
	    = (isFirstPass) ? &this->m_modelViewProjectionCopy : &this->m_modelViewProjectionPass;
	const glm::mat4* inverseProjection
	    = (isFirstPass) ? &this->m_modelViewProjectionCopyInverse : &this->m_modelViewProjectionPassInverse;
	first = false;

	pass->setModelMatrix (&this->m_modelMatrix);
	pass->setViewProjectionMatrix (&this->m_viewProjectionMatrix);
	pass->setEffectMatrices (
	    {
		.model = &this->m_effectModel,
		.modelViewProjection = &this->m_effectProjection,
		.modelViewProjectionInverse = &this->m_effectProjectionInverse,
		.textureProjection = &this->m_effectProjection,
		.textureProjectionInverse = &this->m_effectProjectionInverse,
		.layerModel = &this->m_drawMatrix,
	    }
	);

	writesToTarget = this->configurePassTarget (pass, drawTo, asInput, effectInput, inTargetEffectSequence);
	// determine if it's the last element in the list as this is a screen-copy-like process
	// TODO: PROPERLY CHECK IF THIS IS ALL THAT'S NEEDED
	if (!writesToTarget && this->shouldRenderFinalPass (std::next (cur) == end)) {
	    // TODO: PROPERLY CHECK EFFECT'S VISIBILITY AND TAKE IT INTO ACCOUNT
	    spacePosition = this->getSceneSpacePosition ();
	    drawTo = this->getScene ().getFBO ();
	    projection = &this->m_modelViewProjectionScreen;
	    inverseProjection = &this->m_modelViewProjectionScreenInverse;
	    // drawing the layer's own quad: the unscaled matrices, the texture projection stays
	    pass->setEffectMatrices (
		{
		    .model = &this->m_drawMatrix,
		    .modelViewProjection = &this->m_modelViewProjectionScreen,
		    .modelViewProjectionInverse = &this->m_modelViewProjectionScreenInverse,
		    .textureProjection = &this->m_effectProjection,
		    .textureProjectionInverse = &this->m_effectProjectionInverse,
		    .layerModel = &this->m_drawMatrix,
		}
	    );
	    // a puppet: the layer's picture, effects and all, is put into the scene through its
	    // moving mesh
	    if (this->m_hasPuppetMesh) {
		this->setupPuppetGeometryCallback (pass);
	    }
	}

	pass->setDestination (drawTo);
	pass->setInput (asInput);
	pass->setPreviousInput (inTargetEffectSequence ? effectInput : nullptr);
	pass->setPosition (spacePosition);
	pass->setTexCoord (texcoord);
	pass->setModelViewProjectionMatrix (projection);
	pass->setModelViewProjectionMatrixInverse (inverseProjection);

	texcoord = this->getTexCoordPass ();

	if (writesToTarget) {
	    // A pass that wrote to one of the effect's targets does not change what the next pass
	    // reads by default: an unbound slot 0 is still the effect's input ("previous"). Effects
	    // name the targets they want to read in "bind".
	    drawTo = prevDrawTo;
	} else if (this->m_passFlips[static_cast<size_t> (cur - this->m_passes.begin ())]) {
	    drawTo = prevDrawTo;
	    this->pinpongFramebuffer (&drawTo, &asInput);
	    inTargetEffectSequence = false;
	    effectInput = nullptr;
	} else {
	    // drew over the layer's buffer without closing the effect: the next pass draws there
	    // too and reads the same input
	    drawTo = prevDrawTo;
	}
    }
}

bool CImage::shouldRenderFinalPass (bool isLastPass) const {
    // Decided once, when the passes are built: whether the layer is visible must not count here,
    // or a layer that starts hidden could never be shown (render () skips hidden layers anyway).
    if (!isLastPass) {
	return false;
    }

    const auto& debug = this->getScene ().getContext ().getApp ().getContext ().settings.render.debug;
    return !(debug.noSolidFinal && this->getImage ().model->solidlayer);
}

bool CImage::configurePassTarget (
    Effects::CPass* pass, std::shared_ptr<const CFBO>& drawTo, const std::shared_ptr<const TextureProvider>& asInput,
    std::shared_ptr<const TextureProvider>& effectInput, bool& inTargetEffectSequence
) {
    if (!pass->getTarget ().has_value ()) {
	return false;
    }

    const std::string target = pass->getTarget ().value ();
    std::shared_ptr<const CFBO> resolved = pass->getFBOProvider ()->find (target);
    if (resolved == nullptr) {
	resolved = this->getScene ().findFBO (target);
    }
    if (resolved == nullptr) {
	sLog.error (
	    "Pass target FBO '", target, "' could not be resolved for object ", pass->getRenderable ().getId (),
	    " shader=", pass->getPass ().shader
	);
	return false;
    }

    if (!inTargetEffectSequence) {
	effectInput = asInput;
	inTargetEffectSequence = true;
    }
    drawTo = resolved;
    return true;
}

void CImage::pinpongFramebuffer (std::shared_ptr<const CFBO>* drawTo, std::shared_ptr<const TextureProvider>* asInput) {
    // temporarily store FBOs used
    std::shared_ptr<const CFBO> currentMainFBO = this->m_currentMainFBO;
    std::shared_ptr<const CFBO> currentSubFBO = this->m_currentSubFBO;

    if (drawTo != nullptr) {
	*drawTo = currentSubFBO;
    }
    if (asInput != nullptr) {
	*asInput = currentMainFBO;
    }

    // swap the FBOs
    this->m_currentMainFBO = currentSubFBO;
    this->m_currentSubFBO = currentMainFBO;
}

void CImage::updateTexture () {
    const auto texture = this->getTexture ();
    if (texture == nullptr) {
	return;
    }
    if (auto* player = texture->videoPlayer ()) {
	// a video nothing has shown for 30 frames stops playing until it is shown again
	this->m_unseenFrames = this->isEffectivelyVisible () ? 0 : this->m_unseenFrames + 1;
	player->setSuspended (this->m_unseenFrames > 30);
	if (this->m_unseenFrames > 30) {
	    return;
	}
    }
    texture->update ();
}

void CImage::render () {
    // an effect was switched on or off (a user setting, an animation, a script): build the chain
    // again for the effects that are on now
    if (this->m_chainChanged || this->effectVisibility () != this->m_effectVisibility) {
	this->m_chainChanged = false;
	this->rebuildPasses ();
    }

    // do not try to render something that did not initialize successfully
    if (!this->m_initialized) {
	return;
    }
    if (this->isEffectivelyVisible ()) {
	this->animatePuppet ();
    }

    if (!this->isEffectivelyVisible ()) {
	return;
    }

    glColorMask (true, true, true, true);

    // Always update screen transform (handles rotation + parallax dynamically)
    this->updateScreenSpacePosition ();

#if !NDEBUG
    std::string str = "Image ";

    if (this->getScene ().getScene ().camera.bloom.enabled->value->getBool () && this->getId () == -1) {
	str += "bloom";
    } else {
	str += this->getImage ().name + " (" + std::to_string (this->getId ()) + ", "
	    + this->getImage ().model->material->filename + ")";
    }

    glPushDebugGroup (GL_DEBUG_SOURCE_APPLICATION, 0, -1, str.c_str ());
#endif /* DEBUG */

    auto cur = this->m_passes.begin ();

    auto swap = this->m_swaps.begin ();
    const auto runSwaps = [this, &swap] (const size_t passIndex) {
	for (; swap != this->m_swaps.end () && swap->beforePass <= passIndex; ++swap) {
	    std::const_pointer_cast<CFBO> (swap->first)->swapContents (*std::const_pointer_cast<CFBO> (swap->second));
	}
    };

    for (const auto end = this->m_passes.end (); cur != end; ++cur) {
	runSwaps (static_cast<size_t> (cur - this->m_passes.begin ()));

	// Alpha is written into the layer's own buffers and left alone in the scene, unless the
	// material says otherwise ("alphawriting")
	const bool intoScene = std::next (cur) == end;
	const auto alphaWriting = (*cur)->getAlphaWriting ();
	const bool writeAlpha
	    = alphaWriting == AlphaWritingMode_Enabled || (alphaWriting == AlphaWritingMode_Default && !intoScene);
	glColorMask (true, true, true, writeAlpha);

	(*cur)->render ();
    }
    runSwaps (this->m_passes.size ());

#if !NDEBUG
    glPopDebugGroup ();
#endif /* DEBUG */
}

const float& CImage::getBrightness () const { return this->m_image.brightness->value->getFloat (); }

const float& CImage::getUserAlpha () const { return this->m_image.alpha->value->getFloat (); }

const float& CImage::getAlpha () const { return this->m_image.alpha->value->getFloat (); }

const glm::vec3& CImage::getColor () const { return this->m_image.color->value->getVec3 (); }

const glm::vec4& CImage::getColor4 () const { return this->m_image.color->value->getVec4 (); }

const glm::vec3& CImage::getCompositeColor () const { return this->m_image.color->value->getVec3 (); }

void CImage::applyQuadInset (float& x, float& y, float& width, float& height) const {
    // Ordinary image layers sample 0.15 of a texel in from each edge, so filtering never pulls
    // in the neighbouring texel (or the padding of a texture that is larger than its picture)
    const auto& model = *this->getImage ().model;
    const auto texture = this->getTexture ();
    // (sprite sheets too: only fullscreen, nopadding, passthrough and solid layers go without)
    if (model.fullscreen || model.nopadding || model.passthrough || model.solidlayer || texture == nullptr
	|| texture->getTextureWidth (0) == 0 || texture->getTextureHeight (0) == 0) {
	return;
    }
    x = 0.15f / static_cast<float> (texture->getTextureWidth (0));
    y = 0.15f / static_cast<float> (texture->getTextureHeight (0));
    width -= x;
    height -= y;
}

uint32_t CImage::getLayerTextureFlags () const {
    // the layer's render targets take the sampling of its texture, plus the layer's own switches
    uint32_t flags = this->m_texture->getFlags ();
    if (this->getImage ().noInterpolation) {
	flags |= TextureFlags_NoInterpolation;
    }
    if (this->getImage ().clampUVs) {
	flags |= TextureFlags_ClampUVs;
    }
    return flags;
}

glm::vec2 CImage::resolveGeometrySize (float sceneWidth, float sceneHeight, glm::vec3& origin) const {
    glm::vec2 size = this->getSize ();

    // The model's width/height is the layer's authored size; the first texture can be something
    // else entirely (Deep Space's background lists a 480x270 flow mask first, and was drawn
    // quarter-size). Only fall back to the texture when the model gives no size.
    if ((size.x == 0.0f || size.y == 0.0f) && this->getImage ().model->width.has_value ()
	&& this->getImage ().model->height.has_value () && this->getImage ().model->width.value () > 0
	&& this->getImage ().model->height.value () > 0) {
	size.x = static_cast<float> (this->getImage ().model->width.value ());
	size.y = static_cast<float> (this->getImage ().model->height.value ());
    } else if ((size.x == 0.0f || size.y == 0.0f) && this->m_texture != nullptr) {
	size.x = static_cast<float> (this->m_texture->getRealWidth ());
	size.y = static_cast<float> (this->m_texture->getRealHeight ());
    }

    if (this->getImage ().model->fullscreen) {
	size = { sceneWidth, sceneHeight };
	origin = { sceneWidth / 2.0f, sceneHeight / 2.0f, 0.0f };
    }

    return size;
}

void CImage::updateScenePosition (
    const glm::vec3& origin, const glm::vec2& size, const glm::vec3& scale, float sceneWidth, float sceneHeight
) {
    const glm::vec2 scaledSize = size * glm::vec2 (scale);
    this->m_pos.x = origin.x - (scaledSize.x / 2.0f);
    this->m_pos.w = origin.y + (scaledSize.y / 2.0f);
    this->m_pos.z = origin.x + (scaledSize.x / 2.0f);
    this->m_pos.y = origin.y - (scaledSize.y / 2.0f);

    if (this->getImage ().alignment.find ("top") != std::string::npos) {
	this->m_pos.y -= scaledSize.y / 2.0f;
	this->m_pos.w -= scaledSize.y / 2.0f;
    } else if (this->getImage ().alignment.find ("bottom") != std::string::npos) {
	this->m_pos.y += scaledSize.y / 2.0f;
	this->m_pos.w += scaledSize.y / 2.0f;
    }

    if (this->getImage ().alignment.find ("left") != std::string::npos) {
	this->m_pos.x += scaledSize.x / 2.0f;
	this->m_pos.z += scaledSize.x / 2.0f;
    } else if (this->getImage ().alignment.find ("right") != std::string::npos) {
	this->m_pos.x -= scaledSize.x / 2.0f;
	this->m_pos.z -= scaledSize.x / 2.0f;
    }

    this->m_pos.x -= sceneWidth / 2.0f;
    this->m_pos.y = sceneHeight / 2.0f - this->m_pos.y;
    this->m_pos.z -= sceneWidth / 2.0f;
    this->m_pos.w = sceneHeight / 2.0f - this->m_pos.w;
}

void CImage::uploadGeometryBuffers (const glm::vec2& size) {
    // the quad in the layer's own space: centred on its origin, y up. The layer's world matrix
    // places it in the scene (updateScreenSpacePosition)
    const GLfloat halfWidth = size.x / 2.0f;
    const GLfloat halfHeight = size.y / 2.0f;
    GLfloat sceneSpacePosition[]
	= { -halfWidth, -halfHeight, 0.0f, -halfWidth, halfHeight, 0.0f, halfWidth, -halfHeight, 0.0f,
	    halfWidth,  -halfHeight, 0.0f, -halfWidth, halfHeight, 0.0f, halfWidth, halfHeight,  0.0f };

    float width = 1.0f;
    float height = 1.0f;
    if (this->getTexture () != nullptr && !this->getTexture ()->isAnimated ()
	&& (this->getTexture ()->getTextureWidth (0) != this->getTexture ()->getRealWidth ()
	    || this->getTexture ()->getTextureHeight (0) != this->getTexture ()->getRealHeight ())) {
	width = static_cast<float> (this->getTexture ()->getRealWidth ())
	    / static_cast<float> (this->getTexture ()->getTextureWidth (0));
	height = static_cast<float> (this->getTexture ()->getRealHeight ())
	    / static_cast<float> (this->getTexture ()->getTextureHeight (0));
    }

    float x = 0.0f;
    float y = 0.0f;
    GLfloat realWidth = size.x;
    GLfloat realHeight = size.y;
    GLfloat realX = 0.0f;
    GLfloat realY = 0.0f;

    if (this->getImage ().model->passthrough) {
	width = 1.0f;
	height = 1.0f;
	// the layer's own quad (see sceneSpacePosition), paired with the texture coordinates below
	realX = -size.x / 2.0f;
	realY = size.y / 2.0f;
	realWidth = size.x / 2.0f;
	realHeight = -size.y / 2.0f;

	if (this->getImage ().model->fullscreen) {
	    realX = -1.0f;
	    realY = -1.0f;
	    realWidth = 1.0f;
	    realHeight = 1.0f;
	}
    }

    this->applyQuadInset (x, y, width, height);
    GLfloat texcoordCopy[] = { x, height, x, y, width, height, width, height, x, y, width, y };
    GLfloat copySpacePosition[] = { realX,     realHeight, 0.0f, realX, realY, 0.0f, realWidth, realHeight, 0.0f,
				    realWidth, realHeight, 0.0f, realX, realY, 0.0f, realWidth, realY,      0.0f };

    glBindBuffer (GL_ARRAY_BUFFER, this->m_sceneSpacePosition);
    glBufferData (GL_ARRAY_BUFFER, sizeof (sceneSpacePosition), sceneSpacePosition, GL_DYNAMIC_DRAW);
    glBindBuffer (GL_ARRAY_BUFFER, this->m_copySpacePosition);
    glBufferData (GL_ARRAY_BUFFER, sizeof (copySpacePosition), copySpacePosition, GL_DYNAMIC_DRAW);
    glBindBuffer (GL_ARRAY_BUFFER, this->m_texcoordCopy);
    glBufferData (GL_ARRAY_BUFFER, sizeof (texcoordCopy), texcoordCopy, GL_DYNAMIC_DRAW);

    this->m_sceneCenter
	= glm::vec3 ((this->m_pos.x + this->m_pos.z) / 2.0f, (this->m_pos.y + this->m_pos.w) / 2.0f, 0.0f);
    this->m_modelViewProjectionCopy = this->getImage ().model->passthrough
	? this->m_modelViewProjectionScreen
	: glm::ortho<float> (0.0, size.x, 0.0, size.y);
    this->m_modelViewProjectionCopyInverse = glm::inverse (this->m_modelViewProjectionCopy);
    this->m_modelMatrix = glm::ortho<float> (0.0, size.x, 0.0, size.y);
}

CImage::ResolvedTransform CImage::updateGeometryBuffers () {
    auto sceneWidth = static_cast<float> (this->getScene ().getWidth ());
    auto sceneHeight = static_cast<float> (this->getScene ().getHeight ());
    const auto transform = this->resolveTransform (this->getImage ());
    glm::vec3 origin = transform.origin;
    const glm::vec3 scale = transform.scale;
    const glm::vec2 size = this->resolveGeometrySize (sceneWidth, sceneHeight, origin);
    const glm::vec2 previousSize = this->m_size;
    this->m_size = size;
    if (this->m_hasPuppetMesh && size != previousSize) {
	this->updatePuppetPositionBuffer (size);
    }

    this->updateScenePosition (origin, size, scale, sceneWidth, sceneHeight);
    this->uploadGeometryBuffers (size);
    return transform;
}

void CImage::updateScreenSpacePosition () {
    this->updateGeometryBuffers ();

    const auto sceneWidth = static_cast<float> (this->getScene ().getWidth ());
    const auto sceneHeight = static_cast<float> (this->getScene ().getHeight ());

    glm::mat4 world;
    if (this->getImage ().model->fullscreen) {
	// fullscreen layers cover the scene whatever their own transform says
	world = glm::translate (glm::mat4 (1.0f), glm::vec3 (sceneWidth / 2.0f, sceneHeight / 2.0f, 0.0f));
    } else {
	// "alignment" names the point of the layer that sits on its origin: the quad is moved the
	// other way, along the layer's own (scaled, rotated) axes
	glm::vec3 pivot (0.0f);
	const std::string& alignment = this->getImage ().alignment;
	if (alignment.find ("top") != std::string::npos) {
	    pivot.y = -this->m_size.y / 2.0f;
	} else if (alignment.find ("bottom") != std::string::npos) {
	    pivot.y = this->m_size.y / 2.0f;
	}
	if (alignment.find ("left") != std::string::npos) {
	    pivot.x = this->m_size.x / 2.0f;
	} else if (alignment.find ("right") != std::string::npos) {
	    pivot.x = -this->m_size.x / 2.0f;
	}
	pivot += glm::vec3 (this->getImage ().layerPivot, 0.0f);
	world = glm::translate (
	    glm::translate (glm::mat4 (1.0f), this->getImage ().sceneShift)
		* this->getScene ().getWorldMatrix (this->getImage ()),
	    pivot
	);
    }

    // "perspective" in a flat scene: a layer turned about x or y is seen with depth
    const glm::mat4 view = this->getImage ().perspective && !this->getScene ().isPerspective ()
	? this->getScene ().getCamera ().getFlatPerspective (this->getScene ().getScene ().perspectiveOverrideFov)
	: this->getScene ().getCamera ().getProjection () * this->getScene ().getCamera ().getLookAt ();
    this->m_drawMatrix = this->getScene ().getSceneToDraw (this->getImage ()) * world;
    const glm::mat4 mvp = view * this->m_drawMatrix;

    this->m_modelViewProjectionScreen = mvp;
    this->m_modelViewProjectionScreenInverse = glm::inverse (mvp);
    const glm::mat4 half = glm::scale (glm::mat4 (1.0f), glm::vec3 (this->m_size / 2.0f, 1.0f));
    this->m_effectModel = this->m_drawMatrix * half;
    this->m_effectProjection = mvp * half;
    this->m_effectProjectionInverse = glm::inverse (this->m_effectProjection);
    if (this->getImage ().model->passthrough) {
	// A passthrough layer samples the scene behind it. Its copy pass is given the layer's own
	// quad, so with the layer's matrix every texel reads the scene exactly where it will be
	// drawn, whatever the rotation or mirroring.
	this->m_modelViewProjectionCopy = this->getImage ().model->fullscreen
	    ? this->getScene ().getCamera ().getProjection () * this->getScene ().getCamera ().getLookAt ()
	    : this->m_modelViewProjectionScreen;
	this->m_modelViewProjectionCopyInverse = glm::inverse (this->m_modelViewProjectionCopy);
    }
}

const Image& CImage::getImage () const { return this->m_image; }

glm::vec2 CImage::getSize () const {
    if (this->m_size.x > 0.0f && this->m_size.y > 0.0f) {
	return this->m_size;
    }
    // the object's own size, then the model's, then the first texture's
    if (this->getImage ().size.x > 0.0f && this->getImage ().size.y > 0.0f) {
	return this->getImage ().size;
    }
    const auto& model = *this->getImage ().model;
    if (model.width.has_value () && model.height.has_value () && model.width.value () > 0
	&& model.height.value () > 0) {
	return { static_cast<float> (model.width.value ()), static_cast<float> (model.height.value ()) };
    }
    if (this->m_texture == nullptr) {
	return this->getImage ().size;
    }

    return { this->m_texture->getRealWidth (), this->m_texture->getRealHeight () };
}

GLuint CImage::getSceneSpacePosition () const { return this->m_sceneSpacePosition; }

GLuint CImage::getCopySpacePosition () const { return this->m_copySpacePosition; }

GLuint CImage::getPassSpacePosition () const { return this->m_passSpacePosition; }

GLuint CImage::getTexCoordCopy () const { return this->m_texcoordCopy; }

GLuint CImage::getTexCoordPass () const { return this->m_texcoordPass; }

bool CImage::isOwnVisible () const { return this->getImage ().visible->value->getBool (); }
