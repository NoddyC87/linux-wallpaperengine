#include "WallpaperEngine/Render/Objects/CImage.h"
#include "WallpaperEngine/Render/Objects/CModel.h"
#include "WallpaperEngine/Render/Objects/CParticle.h"
#include "WallpaperEngine/Render/Objects/CSound.h"
#include "WallpaperEngine/Render/Objects/CSprite.h"
#include "WallpaperEngine/Render/Objects/CText.h"

#include "WallpaperEngine/Render/WallpaperState.h"

#include "CScene.h"
#include "WallpaperEngine/Logging/Log.h"

#include "WallpaperEngine/Data/Model/Wallpaper.h"
#include "WallpaperEngine/Data/Parsers/ObjectParser.h"

#include <ranges>

#include "WallpaperEngine/Application/Determinism.h"

extern float g_Time;
extern float g_TimeLast;

using namespace WallpaperEngine;
using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::Data::Model;
using namespace WallpaperEngine::Data::Parsers;
using namespace WallpaperEngine::Render::Wallpapers;

namespace {
/** The size an image layer will have: its own "size", else its model's, else its first texture's */
glm::vec2 imageLayerSize (const Image& image, RenderContext& context) {
    if (image.size.x > 0.0f && image.size.y > 0.0f) {
	return image.size;
    }
    const auto& model = *image.model;
    if (model.width.has_value () && model.height.has_value () && model.width.value () > 0
	&& model.height.value () > 0) {
	return { model.width.value (), model.height.value () };
    }
    for (const auto& pass : model.material->passes) {
	for (const auto& texture : pass->textures | std::views::values) {
	    if (texture.empty ()) {
		continue;
	    }
	    try {
		const auto provider = context.resolveTexture (texture);
		return { provider->getRealWidth (), provider->getRealHeight () };
	    } catch (const std::exception&) {
		return { 0.0f, 0.0f };
	    }
	}
    }
    return { 0.0f, 0.0f };
}
} // namespace

CScene::CScene (
    const Wallpaper& wallpaper, RenderContext& context, AudioContext& audioContext,
    const WallpaperState::TextureUVsScaling& scalingMode, const uint32_t& clampMode
) : CWallpaper (wallpaper, context, audioContext, scalingMode, clampMode) {
    // caller should check this, if not a std::bad_cast is good to throw
    auto scene = wallpaper.as<Scene> ();
    // camera layers' random path order: repeatable in test renders
    this->m_cameraRng.seed (
	WallpaperEngine::Application::Determinism::get ().enabled
	    ? WallpaperEngine::Application::Determinism::get ().seedFor (0xCA3E7A)
	    : std::random_device {}()
    );

    // setup scripting engine
    this->m_scripts = std::make_unique<Scripting::SceneBindings> (*this);
    // setup the scene camera
    this->m_camera = std::make_unique<Camera> (*this, scene->camera);

    float width = scene->camera.projection.width;
    float height = scene->camera.projection.height;

    // "auto": the scene takes the size of its first image layer, and that layer is moved to the
    // centre of the scene
    if (scene->camera.projection.isAuto) {
	width = 0.0f;
	height = 0.0f;
	for (const auto& object : scene->objects) {
	    if (!object->is<Image> ()) {
		continue;
	    }
	    const glm::vec2 size = imageLayerSize (*object->as<Image> (), context);
	    if (size.x > 0.0f && size.y > 0.0f) {
		width = size.x;
		height = size.y;
		object->origin->value->update (
		    glm::vec3 (width / 2.0f, height / 2.0f, 0.0f), DynamicValue::UpdateSource::User
		);
	    }
	    break;
	}
	if (width <= 0.0f || height <= 0.0f) {
	    width = this->getContext ().getOutput ().getFullWidth ();
	    height = this->getContext ().getOutput ().getFullHeight ();
	    sLog.debug ("Auto projection: falling back to screen resolution ", width, "x", height);
	}
    }

    this->m_perspective = scene->camera.projection.perspective;
    if (this->m_perspective) {
	// a 3D scene has no size of its own: it is drawn at the size of the screen
	width = this->getContext ().getOutput ().getFullWidth ();
	height = this->getContext ().getOutput ().getFullHeight ();
	// depth as Wallpaper Engine has it needs a clip space from 0 to 1 (OpenGL 4.5)
	this->m_reverseDepth = GLEW_VERSION_4_5 || GLEW_ARB_clip_control;
	this->m_camera->setPerspectiveProjection (width, height, this->m_reverseDepth);
    } else {
	this->m_camera->setOrthogonalProjection (width, height);
    }

    this->m_parallaxPosition = { width / 2.0f, height / 2.0f };

    // setup framebuffers here as they're required for the scene setup
    this->setupFramebuffers ();
    // an HDR scene keeps colours brighter than white until its glow has been taken from them
    this->m_hdr = scene->hdr;
    if (this->m_hdr) {
	this->m_sceneFBO->makeFloat ();
    }
    if (this->m_perspective) {
	this->m_sceneFBO->addDepth (this->getContext ().getApp ().getContext ().settings.render.msaa);
    }

    // the lights newer materials are built for, and how many of them have shadows and cookies
    {
	const auto& config = scene->lightConfig;
	this->m_lightCounts = LightCounts::make (
	    config.point, config.spot, config.tube, config.directional, config.spotShadow, config.spotCookie,
	    config.spotShadowCookie, config.directionalShadow, config.pointShadow,
	    this->getContext ().getApp ().getContext ().settings.render.shadows
	);
	this->m_lightBuffer.resize (this->m_lightCounts);
	this->m_shadowAtlas = ShadowAtlas::make (this->m_lightCounts);
	if (this->m_lightCounts.spotCookie + this->m_lightCounts.spotShadowCookie > 0) {
	    // one picture for all lights that have one: the last such light's
	    for (const auto& object : scene->objects) {
		if (!object->is<Light> () || !object->as<Light> ()->useCookie) {
		    continue;
		}
		try {
		    this->m_lightCookie = this->getContext ().resolveTexture (object->as<Light> ()->cookie);
		} catch (const std::exception& error) {
		    sLog.error ("Cannot read the light cookie ", object->as<Light> ()->cookie, ": ", error.what ());
		}
	    }
	}
    }

    // the four lights older shaders know: a light takes the first free place, a fifth the first
    {
	int taken = 0;
	for (const auto& object : scene->objects) {
	    if (!object->is<Light> ()) {
		continue;
	    }
	    int slot = 0;
	    while (slot < 4 && (taken & (1 << slot)) != 0) {
		slot++;
	    }
	    slot = slot < 4 ? slot : 0;
	    taken |= 1 << slot;
	    const_cast<Light*> (object->as<Light> ())->slot = slot;
	}
    }

    const uint32_t sceneWidth = this->m_camera->getWidth ();
    const uint32_t sceneHeight = this->m_camera->getHeight ();

    if (this->m_shadowAtlas.tileSize > 0) {
	// a picture of depths, one square per view of a light that casts shadows
	const glm::vec2 size (this->m_shadowAtlas.width (), this->m_shadowAtlas.height ());
	this->_rt_shadowAtlas
	    = this->create ("_rt_shadowAtlas", TextureFormat_ARGB8888, TextureFlags_ClampUVs, 1.0, size, size);
	this->_rt_shadowAtlas->makeDepthPicture ();
    } else {
	this->_rt_shadowAtlas = this->create (
	    "_rt_shadowAtlas", TextureFormat_ARGB8888, TextureFlags_ClampUVs, 1.0, { sceneWidth, sceneHeight },
	    { sceneWidth, sceneHeight }
	);
    }
    if (this->m_shadowAtlas.tileSize == 0) {
	// only a stand-in for shaders that declare it: no bigger than the frame buffer
	this->followSceneSize (this->_rt_shadowAtlas);
    }
    this->alias ("_alias_lightCookie", "_rt_shadowAtlas");

    // Wallpaper Engine stops at 2048 layers
    if (scene->objects.size () > 2048) {
	sLog.error ("The scene has ", scene->objects.size (), " layers; only the first 2048 are used");
    }

    // create all objects based off their dependencies
    for (const auto& object : scene->objects | std::views::take (2048)) {
	this->createObject (*object);
    }

    // copy over objects by render order
    for (const auto& object : scene->objects | std::views::take (2048)) {
	this->addObjectToRenderOrder (*object);
    }

    // with "customsortorder" the layers' own "sortorder" decides, the list order breaking ties
    if (scene->customSortOrder) {
	std::ranges::stable_sort (this->m_objectsByRenderOrder, [] (const CObject* a, const CObject* b) {
	    return a->getObject ().sortOrder < b->getObject ().sortOrder;
	});
    }

    // create extra framebuffers for the bloom effect
    this->_rt_4FrameBuffer = this->create (
	"_rt_4FrameBuffer", TextureFormat_ARGB8888, TextureFlags_ClampUVs, 1.0, { sceneWidth / 4, sceneHeight / 4 },
	{ sceneWidth / 4, sceneHeight / 4 }
    );
    this->_rt_8FrameBuffer = this->create (
	"_rt_8FrameBuffer", TextureFormat_ARGB8888, TextureFlags_ClampUVs, 1.0, { sceneWidth / 8, sceneHeight / 8 },
	{ sceneWidth / 8, sceneHeight / 8 }
    );
    this->_rt_Bloom = this->create (
	"_rt_Bloom", TextureFormat_ARGB8888, TextureFlags_ClampUVs, 1.0, { sceneWidth / 8, sceneHeight / 8 },
	{ sceneWidth / 8, sceneHeight / 8 }
    );
    // the glow's targets are fractions of the frame buffer, which is the size the screens show
    this->followSceneSize (this->_rt_4FrameBuffer, 4);
    this->followSceneSize (this->_rt_8FrameBuffer, 8);
    this->followSceneSize (this->_rt_Bloom, 8);

    //
    // Had to get a little creative with the effects to achieve the same bloom effect without any custom code
    // this custom image loads some effect files from the virtual container to achieve the same bloom effect
    // this approach requires of two extra draw calls due to the way the effect works in official WPE
    // (it renders directly to the screen, whereas here we never do that from a scene)
    //

    const auto bloomOrigin = glm::vec3 { sceneWidth / 2, sceneHeight / 2, 0.0f };
    const auto bloomSize = glm::vec2 { sceneWidth, sceneHeight };

    const glm::vec3& tint = this->getScene ().camera.bloom.tint->value->getVec3 ();
    const std::string bloomTint
	= std::to_string (tint.r) + " " + std::to_string (tint.g) + " " + std::to_string (tint.b);

    const JSON bloom
	= { { "image", "models/wpenginelinux.json" },
	    { "name", "bloomimagewpenginelinux" },
	    { "visible", true },
	    { "scale", "1.0 1.0 1.0" },
	    { "angles", "0.0 0.0 0.0" },
	    { "origin",
	      std::to_string (bloomOrigin.x) + " " + std::to_string (bloomOrigin.y) + " "
		  + std::to_string (bloomOrigin.z) },
	    { "size", std::to_string (bloomSize.x) + " " + std::to_string (bloomSize.y) },
	    { "id", -1 },
	    { "effects",
	      JSON::array (
		  { { { "file", "effects/wpenginelinux/bloomeffect.json" },
		      { "id", 15242000 },
		      { "name", "" },
		      { "passes",
			JSON::array (
			    { { { "constantshadervalues",
				  { { "bloomtint", bloomTint },
				    { "bloomstrength", this->getScene ().camera.bloom.strength->value->getFloat () },
				    { "bloomthreshold",
				      this->getScene ().camera.bloom.threshold->value->getFloat () } } } },
			      { { "constantshadervalues",
				  { { "bloomtint", bloomTint },
				    { "bloomstrength", this->getScene ().camera.bloom.strength->value->getFloat () },
				    { "bloomthreshold",
				      this->getScene ().camera.bloom.threshold->value->getFloat () } } } },
			      { { "constantshadervalues",
				  { { "bloomtint", bloomTint },
				    { "bloomstrength", this->getScene ().camera.bloom.strength->value->getFloat () },
				    { "bloomthreshold",
				      this->getScene ().camera.bloom.threshold->value->getFloat () } } } } }
			) } } }
	      ) } };

    // create image for bloom passes
    // HDR scenes have a glow of their own (HdrBloom), drawn after the layers
    if (scene->camera.bloom.enabled->value->getBool () && !this->m_hdr) {
	this->m_bloomObjectData = ObjectParser::parse (bloom, scene->project);
	this->m_bloomObject = this->createObject (*this->m_bloomObjectData);
	if (this->m_bloomObject != nullptr && this->m_bloomObject->is<Objects::CImage> ()) {
	    this->m_bloomObject->as<Objects::CImage> ()->followSceneSize ();
	}

	this->m_objectsByRenderOrder.push_back (this->m_bloomObject);
    }

    // every layer exists: tell scripts about them and start the scene's scripts
    this->m_scripts->bind ();
}

CScene::~CScene () {
    // scripts end first: their `destroy` may still use the layers
    this->m_scripts.reset ();

    // bloom object is in the objects list, so no need to explicitly delete it
    this->m_bloomObject = nullptr;

    for (const auto& val : this->m_objects | std::views::values) {
	delete val;
    }

    this->m_objectsByRenderOrder.clear ();
    this->m_objects.clear ();
}

Render::CObject* CScene::createObject (const Object& object) {
    Render::CObject* renderObject = nullptr;

    // ensure the item is not loaded already
    if (const auto current = this->m_objects.find (object.id); current != this->m_objects.end ()) {
	return current->second;
    }

    // check dependencies too!
    for (const auto& cur : object.dependencies) {
	// self-dependency is a possibility...
	if (cur == object.id) {
	    continue;
	}

	const auto dep
	    = std::ranges::find_if (this->getScene ().objects, [&cur] (const auto& o) { return o->id == cur; });

	if (dep != this->getScene ().objects.end ()) {
	    this->createObject (**dep);
	}
    }

    // check if the item has any parent and also create it first
    if (object.parent.has_value ()) {
	int parentId = object.parent.value ();

	const auto dep = std::ranges::find_if (this->getScene ().objects, [&parentId] (const auto& o) {
	    return o->id == parentId;
	});

	if (dep == this->getScene ().objects.end ()) {
	    sLog.exception ("Cannot find parent ", parentId, " for object ", object.id);
	}

	this->createObject (**dep);
    }

    renderObject = this->dispatchObjectType (object);

    if (renderObject != nullptr) {
	this->m_objects.emplace (renderObject->getId (), renderObject);
    }

    return renderObject;
}

const Object* CScene::addLayer (const std::string& description) {
    // the scene data is ours to change
    auto& scene = const_cast<Scene&> (this->getScene ());
    ObjectUniquePtr parsed;
    try {
	JSON json = JSON::parse (description);
	if (!json.is_object ()) {
	    return nullptr;
	}
	// ids must stay unique: a copied description brings its original's
	int id = 1;
	for (const auto& object : scene.objects) {
	    id = std::max (id, object->id + 1);
	}
	json["id"] = id;
	parsed = ObjectParser::parse (json, scene.project);
    } catch (const std::exception& error) {
	sLog.error ("Cannot create a layer: ", error.what ());
	return nullptr;
    }
    if (parsed == nullptr) {
	return nullptr;
    }

    const Object* object = scene.objects.emplace_back (std::move (parsed)).get ();
    CObject* created = nullptr;
    try {
	created = this->createObject (*object);
    } catch (const std::exception& error) {
	sLog.error ("Cannot create a layer: ", error.what ());
    }
    if (created == nullptr) {
	scene.objects.pop_back ();
	return nullptr;
    }
    // the bloom stays the last thing drawn
    const auto end = this->m_bloomObject != nullptr
	? std::ranges::find (this->m_objectsByRenderOrder, this->m_bloomObject)
	: this->m_objectsByRenderOrder.end ();
    this->m_objectsByRenderOrder.insert (end, created);
    return object;
}

bool CScene::removeLayer (const int id) {
    auto& scene = const_cast<Scene&> (this->getScene ());
    const auto found = this->m_objects.find (id);
    if (found == this->m_objects.end () || found->second == this->m_bloomObject) {
	return false;
    }
    std::erase (this->m_objectsByRenderOrder, found->second);
    delete found->second;
    this->m_objects.erase (found);
    std::erase_if (scene.objects, [id] (const ObjectUniquePtr& object) { return object->id == id; });
    return true;
}

bool CScene::moveLayer (const int id, size_t index) {
    auto& objects = const_cast<Scene&> (this->getScene ()).objects;
    const auto from = std::ranges::find_if (objects, [id] (const ObjectUniquePtr& object) { return object->id == id; });
    const auto drawn = this->m_objects.find (id);
    if (from == objects.end () || drawn == this->m_objects.end ()) {
	return false;
    }
    ObjectUniquePtr moving = std::move (*from);
    objects.erase (from);
    index = std::min (index, objects.size ());
    objects.insert (objects.begin () + static_cast<std::ptrdiff_t> (index), std::move (moving));

    // in the draw order: right before the next layer of the list that is drawn
    std::erase (this->m_objectsByRenderOrder, drawn->second);
    auto place = this->m_bloomObject != nullptr ? std::ranges::find (this->m_objectsByRenderOrder, this->m_bloomObject)
						: this->m_objectsByRenderOrder.end ();
    for (size_t next = index + 1; next < objects.size (); next++) {
	const auto following = this->m_objects.find (objects[next]->id);
	if (following == this->m_objects.end ()) {
	    continue;
	}
	const auto at = std::ranges::find (this->m_objectsByRenderOrder, following->second);
	if (at != this->m_objectsByRenderOrder.end ()) {
	    place = at;
	    break;
	}
    }
    this->m_objectsByRenderOrder.insert (place, drawn->second);
    return true;
}

Render::CObject* CScene::dispatchObjectType (const Object& object) {
    Render::CObject* renderObject = nullptr;

    if (object.is<Image> ()) {
	renderObject = new Objects::CImage (*this, *object.as<Image> ());
    } else if (object.is<Sound> ()) {
	renderObject = new Objects::CSound (*this, *object.as<Sound> ());
    } else if (object.is<Text> ()) {
	renderObject = new Objects::CText (*this, *object.as<Text> ());
    } else if (object.is<Particle> ()) {
	const auto& particleData = *object.as<Particle> ();

	if (this->getContext ().getApp ().getContext ().settings.general.disableParticles == true) {
	    sLog.debug ("Ignoring particle system (disabled in settings): ", particleData.name);
	    return nullptr;
	}

	if (particleData.material == nullptr || particleData.material->material == nullptr) {
	    sLog.error ("Ignoring particle system without a material: ", particleData.name);
	    return nullptr;
	}

	renderObject = new Objects::CParticle (*this, particleData);
    } else if (object.is<SpriteLayer> ()) {
	renderObject = new Objects::CSprite (*this, *object.as<SpriteLayer> ());
    } else if (object.is<ModelLayer> () && Objects::CModel::firstMaterial (*object.as<ModelLayer> ()) != nullptr) {
	renderObject = new Objects::CModel (*this, *object.as<ModelLayer> ());
    } else {
	// groups, lights and the kinds of layer nothing draws yet: they still place their children
	renderObject = new CObject (*this, object);
    }

    try {
	renderObject->setup ();
    } catch (const std::exception& e) {
	sLog.error ("Failed to setup object ", object.id, ": ", e.what ());
	delete renderObject;
	renderObject = nullptr;
    }

    return renderObject;
}

void CScene::addObjectToRenderOrder (const Object& object) {
    const auto obj = this->m_objects.find (object.id);

    // ignores not created objects like particle systems
    if (obj == this->m_objects.end ()) {
	return;
    }

    // take into account any dependency first
    for (const auto& dep : object.dependencies) {
	// self-dependency is possible
	if (dep == object.id) {
	    continue;
	}

	// add the dependency to the list if it's created
	auto depIt = std::ranges::find_if (this->getScene ().objects, [&dep] (const auto& o) { return o->id == dep; });

	if (depIt != this->getScene ().objects.end ()) {
	    this->addObjectToRenderOrder (**depIt);
	} else {
	    sLog.error ("Cannot find dependency ", dep, " for object ", object.id);
	}
    }

    // ensure we're added only once to the render list
    const auto renderIt = std::ranges::find_if (this->m_objectsByRenderOrder, [&object] (const auto& o) {
	return o->getId () == object.id;
    });

    if (renderIt == this->m_objectsByRenderOrder.end ()) {
	this->m_objectsByRenderOrder.emplace_back (obj->second);
    }
}

Scripting::ScriptEngine& CScene::getScriptEngine () const { return this->m_scripts->engine (); }

glm::vec2 CScene::getScreenSize () const {
    if (this->m_screenSize.x > 0.0f && this->m_screenSize.y > 0.0f) {
	return this->m_screenSize;
    }
    const auto& output = this->getContext ().getOutput ();
    return { output.getFullWidth (), output.getFullHeight () };
}
Camera& CScene::getCamera () const { return *this->m_camera; }

void CScene::renderFrame (const glm::ivec4& viewport) {
    // ensure the virtual mouse position is up to date
    this->updateMouse (viewport);
    this->m_screenSize = { viewport.z, viewport.w };

    this->m_frametime = glm::clamp (g_Time - g_TimeLast, 0.0001f, 0.25f);

    // camera layers and paths, zoom and camera shake
    this->followCameraLayer ();
    this->m_camera->update (g_Time);
    this->updateLights ();
    this->updateFog ();

    // update the parallax position if required
    if (this->getScene ().camera.parallax.enabled->value->getBool ()
	&& !this->getContext ().getApp ().getContext ().settings.mouse.disableparallax && this->getParallax ()) {
	const glm::vec2 sceneSize = { this->m_camera->getWidth (), this->m_camera->getHeight () };
	this->m_parallaxPosition = stepParallaxPosition (
	    this->m_parallaxPosition, this->m_pointerScene, sceneSize,
	    this->getScene ().camera.parallax.mouseInfluence->value->getFloat (),
	    this->getScene ().camera.parallax.delay->value->getFloat (),
	    glm::clamp (g_Time - g_TimeLast, 0.0001f, 0.25f)
	);
	this->m_parallaxPositionNormalized = glm::clamp (this->m_parallaxPosition / sceneSize, 0.0f, 1.0f);
    }

    // run a tick in the javascript logic
    this->m_scripts->tick ();

    // update main textures for images
    for (const auto& cur : this->m_objectsByRenderOrder) {
	if (!cur->is<Objects::CImage> ()) {
	    continue;
	}

	auto* image = cur->as<Objects::CImage> ();

#if !NDEBUG
	const std::string message = "Updating texture " + image->getImage ().model->filename;

	glPushDebugGroup (GL_DEBUG_SOURCE_APPLICATION, 0, -1, message.c_str ());
#endif

	image->updateTexture ();

#if !NDEBUG
	glPopDebugGroup ();
#endif
    }

    // what the lights see, for the shadows of this frame
    this->drawShadows ();

    // bind the vertex array
    glBindVertexArray (this->m_vaoBuffer);
    // use the scene's framebuffer by default
    glBindFramebuffer (GL_FRAMEBUFFER, this->m_sceneFBO->getFramebuffer ());
    // ensure we render over the whole framebuffer
    glViewport (0, 0, this->m_sceneFBO->getRealWidth (), this->m_sceneFBO->getRealHeight ());

    // the clear colour can be bound to a user property, so it is read every frame; with
    // "clearenabled" off the previous frame stays and layers leave trails
    if (this->m_perspective) {
	// the far end of the depth range is what an empty scene holds
	if (this->m_reverseDepth) {
	    glClipControl (GL_LOWER_LEFT, GL_ZERO_TO_ONE);
	}
	glClearDepth (this->m_reverseDepth ? 0.0 : 1.0);
	glDepthMask (GL_TRUE);
    }
    if (this->getScene ().colors.clearEnabled->value->getBool ()) {
	const glm::vec3 clearColor = this->getScene ().colors.clear->value->getVec3 ();
	glClearColor (clearColor.r, clearColor.g, clearColor.b, 1.0f);
	glClear (GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    } else {
	glClear (GL_DEPTH_BUFFER_BIT);
    }

    bool finished = false;
    for (const auto& cur : this->drawOrder ()) {
	const auto& debug = this->getContext ().getApp ().getContext ().settings.render.debug;
	if (cur == this->m_bloomObject && !finished) {
	    this->afterLayers ();
	    finished = true;
	}
	if (debug.objectFilter.has_value () && cur->getId () != debug.objectFilter.value ()) {
	    continue;
	}
	if (std::ranges::find (debug.skipObjects, cur->getId ()) != debug.skipObjects.end ()) {
	    continue;
	}

	// the bloom is post-processing: it can be switched off at any time
	if (cur == this->m_bloomObject && !this->getContext ().getApp ().getContext ().settings.render.postProcessing) {
	    continue;
	}

	cur->render ();
    }
    if (!finished) {
	this->afterLayers ();
    }
    if (this->m_hdr && this->getScene ().camera.bloom.enabled->value->getBool ()
	&& this->getContext ().getApp ().getContext ().settings.render.postProcessing) {
	const auto& bloom = this->getScene ().camera.bloom;
	this->m_hdrBloom.draw (
	    this->m_sceneFBO->getTextureID (0), this->m_sceneFBO->getFramebuffer (),
	    static_cast<int> (this->m_sceneFBO->getRealWidth ()), static_cast<int> (this->m_sceneFBO->getRealHeight ()),
	    { .strength = bloom.hdrStrength->value->getFloat (),
	      .threshold = bloom.hdrThreshold->value->getFloat (),
	      .feather = bloom.hdrFeather->value->getFloat (),
	      .scatter = bloom.hdrScatter->value->getFloat (),
	      .iterations = bloom.hdrIterations,
	      .tint = bloom.tint->value->getVec3 () }
	);
	glBindVertexArray (this->m_vaoBuffer);
    }

    if (const float fade = this->m_camera->getFade (); fade > 0.0f) {
	this->drawFade (fade);
    }

    if (this->m_perspective) {
	// what follows (other wallpapers, the picture on screen) expects the usual state
	if (this->m_reverseDepth) {
	    glClipControl (GL_LOWER_LEFT, GL_NEGATIVE_ONE_TO_ONE);
	}
	glClearDepth (1.0);
	glDepthFunc (GL_LEQUAL);
	glFrontFace (GL_CCW);
	glDisable (GL_DEPTH_TEST);
	glDisable (GL_CULL_FACE);
	glDepthMask (GL_FALSE);
    }
}

std::vector<size_t> CScene::sortTransparent (
    const std::vector<glm::vec3>& origins, const std::vector<bool>& blended, const glm::vec3& forward
) {
    std::vector<size_t> order;
    std::vector<size_t> late;
    for (size_t i = 0; i < origins.size (); i++) {
	(i < blended.size () && blended[i] ? late : order).push_back (i);
    }
    std::ranges::stable_sort (late, [&] (const size_t a, const size_t b) {
	return glm::dot (origins[a], forward) > glm::dot (origins[b], forward);
    });
    order.insert (order.end (), late.begin (), late.end ());
    return order;
}

std::vector<CObject*> CScene::drawOrder () const {
    // only 3D scenes sort; the bloom, last in the list, stays last
    if (!this->m_perspective || !this->getScene ().transparentSorting) {
	return this->m_objectsByRenderOrder;
    }
    std::vector<CObject*> layers;
    std::vector<glm::vec3> origins;
    std::vector<bool> blended;
    for (CObject* object : this->m_objectsByRenderOrder) {
	if (object == this->m_bloomObject) {
	    continue;
	}
	const Object& data = object->getObject ();
	// blended: particle systems, and layers whose material mixes with what is behind it
	bool mixes = data.is<Particle> ();
	const Material* material = nullptr;
	if (data.is<Image> ()) {
	    material = data.as<Image> ()->model->material.get ();
	} else if (data.is<ModelLayer> ()) {
	    material = Objects::CModel::firstMaterial (*data.as<ModelLayer> ());
	} else if (data.is<SpriteLayer> ()) {
	    material = data.as<SpriteLayer> ()->material.get ();
	}
	if (material != nullptr && !material->passes.empty ()) {
	    const BlendingMode mode = material->passes.front ()->blending;
	    mixes = mode == BlendingMode_Translucent || mode == BlendingMode_Additive;
	}
	layers.push_back (object);
	// the layer's own origin, not its place in the scene, as Wallpaper Engine sorts
	origins.push_back (data.origin->value->getVec3 ());
	blended.push_back (mixes);
    }
    std::vector<CObject*> result;
    for (const size_t index : sortTransparent (origins, blended, *this->m_camera->getViewForward ())) {
	result.push_back (layers[index]);
    }
    if (this->m_bloomObject != nullptr) {
	result.push_back (this->m_bloomObject);
    }
    return result;
}

void CScene::followCameraLayer () {
    this->m_camera->release ();
    // the last camera layer of the list that is visible
    const auto& objects = this->getScene ().objects;
    for (auto it = objects.rbegin (); it != objects.rend (); ++it) {
	if (!(*it)->is<CameraLayer> ()) {
	    continue;
	}
	const auto* layer = (*it)->as<CameraLayer> ();
	const CObject* drawn = this->getObject (layer->id);
	if (drawn == nullptr || !drawn->isEffectivelyVisible ()) {
	    continue;
	}
	// it looks down its own -z, with its own y up
	const glm::mat4 world = this->getWorldMatrix (*layer);
	glm::vec3 eye (world[3]);
	glm::vec3 center = eye - glm::normalize (glm::vec3 (world[2]));
	glm::vec3 up = glm::normalize (glm::vec3 (world[1]));
	float fov = layer->fov->value->getFloat ();
	float zoom = layer->zoom->value->getFloat ();

	// its own paths: eye, centre, up, zoom and fov follow the current one; when a path that plays
	// once ends, the next comes by the layer's queue mode
	if (!layer->paths.empty ()) {
	    auto& state = this->m_cameraLayerPlayback[layer->id];
	    const int count = static_cast<int> (layer->paths.size ());
	    const auto pick = [this, layer, count] (const int current) {
		if (count == 1) {
		    return 0;
		}
		if (layer->queueMode == "sequential") {
		    return (current + 1) % count;
		}
		// random, not the same path twice in a row
		int next = std::uniform_int_distribution<int> (0, count - 2) (this->m_cameraRng);
		return next >= current && current >= 0 ? next + 1 : next;
	    };
	    if (state.path < 0 || state.path >= count) {
		state.path = layer->queueMode == "sequential" ? 0 : pick (-1);
		state.playback = {};
	    }
	    const auto& path = layer->paths[state.path];
	    if (const auto* timing = path.timing ()) {
		timing->advance (state.playback, this->m_frametime);
		if (state.playback.finished) {
		    state.path = pick (state.path);
		    state.playback = {};
		}
	    }
	    const auto& current = layer->paths[state.path];
	    const float at = state.playback.position;
	    // the path places the layer; its parents (if any) still move it
	    glm::mat4 parent (1.0f);
	    if (layer->parent.has_value ()) {
		for (const auto& candidate : objects) {
		    if (candidate->id == *layer->parent) {
			parent = this->getWorldMatrix (*candidate);
			break;
		    }
		}
	    }
	    if (current.eye != nullptr) {
		eye = glm::vec3 (parent * glm::vec4 (glm::vec3 (current.eye->valueAt (at)), 1.0f));
	    }
	    if (current.center != nullptr) {
		center = glm::vec3 (parent * glm::vec4 (glm::vec3 (current.center->valueAt (at)), 1.0f));
	    }
	    if (current.up != nullptr) {
		const glm::vec3 pathUp = glm::vec3 (parent * glm::vec4 (glm::vec3 (current.up->valueAt (at)), 0.0f));
		if (glm::length (pathUp) > 1e-6f) {
		    up = glm::normalize (pathUp);
		}
	    }
	    if (current.zoom != nullptr) {
		zoom = current.zoom->valueAt (at).x;
	    }
	    if (current.fov != nullptr) {
		fov = current.fov->valueAt (at).x;
	    }
	}
	this->m_camera->follow (eye, center, up, glm::clamp (fov, 0.1f, 179.9f), zoom);
	return;
    }
}

void CScene::updateFog () {
    const auto fill = [] (const SceneData::Fog& fog, glm::vec3& colour, glm::vec4& params) {
	colour = fog.color->value->getVec3 ();
	const float start = fog.start->value->getFloat ();
	const float startDensity = fog.startDensity->value->getFloat ();
	params = { start, fog.end->value->getFloat () - start, startDensity,
		   fog.endDensity->value->getFloat () - startDensity };
    };
    fill (this->getScene ().fogDistance, this->m_fogDistanceColour, this->m_fogDistanceParams);
    fill (this->getScene ().fogHeight, this->m_fogHeightColour, this->m_fogHeightParams);
}

void CScene::drawFade (const float amount) {
    if (this->m_fadeProgram == GL_NONE) {
	// one triangle over the whole picture, in one colour
	const char* vertex = "#version 330 core\n"
			     "void main () {\n"
			     "    vec2 corner = vec2 (float ((gl_VertexID << 1) & 2), float (gl_VertexID & 2));\n"
			     "    gl_Position = vec4 (corner * 2.0 - 1.0, 0.5, 1.0);\n"
			     "}\n";
	const char* fragment = "#version 330 core\n"
			       "uniform float u_Amount;\n"
			       "out vec4 colour;\n"
			       "void main () { colour = vec4 (0.0, 0.0, 0.0, u_Amount); }\n";
	const auto compile = [] (const GLenum type, const char* source) {
	    const GLuint shader = glCreateShader (type);
	    glShaderSource (shader, 1, &source, nullptr);
	    glCompileShader (shader);
	    return shader;
	};
	const GLuint vertexShader = compile (GL_VERTEX_SHADER, vertex);
	const GLuint fragmentShader = compile (GL_FRAGMENT_SHADER, fragment);
	this->m_fadeProgram = glCreateProgram ();
	glAttachShader (this->m_fadeProgram, vertexShader);
	glAttachShader (this->m_fadeProgram, fragmentShader);
	glLinkProgram (this->m_fadeProgram);
	glDeleteShader (vertexShader);
	glDeleteShader (fragmentShader);
	glGenVertexArrays (1, &this->m_fadeVao);
    }

    glBindFramebuffer (GL_FRAMEBUFFER, this->m_sceneFBO->getFramebuffer ());
    glViewport (0, 0, this->m_sceneFBO->getRealWidth (), this->m_sceneFBO->getRealHeight ());
    glDisable (GL_DEPTH_TEST);
    glDisable (GL_CULL_FACE);
    glDepthMask (GL_FALSE);
    glEnable (GL_BLEND);
    glBlendFuncSeparate (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
    glUseProgram (this->m_fadeProgram);
    glUniform1f (glGetUniformLocation (this->m_fadeProgram, "u_Amount"), glm::clamp (amount, 0.0f, 1.0f));
    glBindVertexArray (this->m_fadeVao);
    glDrawArrays (GL_TRIANGLES, 0, 3);
    glBindVertexArray (this->m_vaoBuffer);
    glUseProgram (0);
}

std::shared_ptr<const CFBO> CScene::getReflectionPicture () {
    if (this->m_reflection == nullptr) {
	const glm::vec2 size (this->m_sceneFBO->getRealWidth (), this->m_sceneFBO->getRealHeight ());
	this->m_reflection
	    = this->create ("_rt_MipMappedFrameBuffer", TextureFormat_ARGB8888, TextureFlags_ClampUVs, 1.0, size, size);
	this->m_reflection->enableMipmaps ();
	this->followSceneSize (this->m_reflection);
    }
    return this->m_reflection;
}

void CScene::afterLayers () {
    const auto& settings = this->getContext ().getApp ().getContext ().settings.render;
    const auto width = static_cast<GLint> (this->m_sceneFBO->getRealWidth ());
    const auto height = static_cast<GLint> (this->m_sceneFBO->getRealHeight ());

    if (settings.volumetrics > 0 && !this->m_lightBuffer.volumes.empty ()) {
	this->m_volumetrics.draw (
	    { .framebuffer = this->m_sceneFBO->getFramebuffer (),
	      .width = width,
	      .height = height,
	      .hasDepth = this->m_perspective,
	      .reverseDepth = this->m_reverseDepth,
	      .inverseViewProjection = glm::inverse (*this->m_camera->getViewProjection ()),
	      .shadows = this->m_shadowAtlas.tileSize > 0 ? this->_rt_shadowAtlas->getTextureID (0) : GL_NONE,
	      .cookie = this->m_lightCookie != nullptr ? this->m_lightCookie->getTextureID (0) : GL_NONE,
	      .quality = settings.volumetrics,
	      .shadowQuality = this->m_lightCounts.shadowQuality },
	    this->m_lightBuffer.volumes
	);
	glBindVertexArray (this->m_vaoBuffer);
    }

    if (this->m_reflection != nullptr && settings.reflection) {
	// what mirroring surfaces show in the next frame
	glBindFramebuffer (GL_READ_FRAMEBUFFER, this->m_sceneFBO->getReadFramebuffer ());
	glBindFramebuffer (GL_DRAW_FRAMEBUFFER, this->m_reflection->getFramebuffer ());
	glBlitFramebuffer (0, 0, width, height, 0, 0, width, height, GL_COLOR_BUFFER_BIT, GL_NEAREST);
	this->m_reflection->updateMipmaps ();
    }
    glBindFramebuffer (GL_FRAMEBUFFER, this->m_sceneFBO->getFramebuffer ());
    glViewport (0, 0, width, height);
}

void CScene::drawShadows () {
    if (this->m_shadowAtlas.tileSize == 0) {
	return;
    }
    if (this->m_shadowProgram == GL_NONE) {
	// nothing but where things are
	const char* vertex = "#version 330 core\n"
			     "layout (location = 0) in vec3 a_Position;\n"
			     "uniform mat4 u_Matrix;\n"
			     "void main () { gl_Position = u_Matrix * vec4 (a_Position, 1.0); }\n";
	const char* fragment = "#version 330 core\nvoid main () { }\n";
	const auto compile = [] (const GLenum type, const char* source) {
	    const GLuint shader = glCreateShader (type);
	    glShaderSource (shader, 1, &source, nullptr);
	    glCompileShader (shader);
	    return shader;
	};
	const GLuint vertexShader = compile (GL_VERTEX_SHADER, vertex);
	const GLuint fragmentShader = compile (GL_FRAGMENT_SHADER, fragment);
	this->m_shadowProgram = glCreateProgram ();
	glAttachShader (this->m_shadowProgram, vertexShader);
	glAttachShader (this->m_shadowProgram, fragmentShader);
	glLinkProgram (this->m_shadowProgram);
	glDeleteShader (vertexShader);
	glDeleteShader (fragmentShader);
	this->m_shadowMatrix = glGetUniformLocation (this->m_shadowProgram, "u_Matrix");

	// a square one unit wide, for image layers
	const GLfloat corners[] = { -0.5f, -0.5f, 0.0f, 0.5f, -0.5f, 0.0f, 0.5f,  0.5f, 0.0f,
				    -0.5f, -0.5f, 0.0f, 0.5f, 0.5f,  0.0f, -0.5f, 0.5f, 0.0f };
	glGenVertexArrays (1, &this->m_shadowQuadVao);
	glBindVertexArray (this->m_shadowQuadVao);
	glGenBuffers (1, &this->m_shadowQuadBuffer);
	glBindBuffer (GL_ARRAY_BUFFER, this->m_shadowQuadBuffer);
	glBufferData (GL_ARRAY_BUFFER, sizeof (corners), corners, GL_STATIC_DRAW);
	glEnableVertexAttribArray (0);
	glVertexAttribPointer (0, 3, GL_FLOAT, GL_FALSE, 0, nullptr);
	glBindBuffer (GL_ARRAY_BUFFER, 0);
    }

    glBindFramebuffer (GL_FRAMEBUFFER, this->_rt_shadowAtlas->getFramebuffer ());
    if (this->m_reverseDepth) {
	// the views are worked out for the usual range of depths
	glClipControl (GL_LOWER_LEFT, GL_NEGATIVE_ONE_TO_ONE);
    }
    glViewport (0, 0, this->m_shadowAtlas.width (), this->m_shadowAtlas.height ());
    glDisable (GL_SCISSOR_TEST);
    glDisable (GL_BLEND);
    glDisable (GL_CULL_FACE);
    glEnable (GL_DEPTH_TEST);
    glDepthFunc (GL_LESS);
    glDepthMask (GL_TRUE);
    glClearDepth (1.0);
    glClear (GL_DEPTH_BUFFER_BIT);
    // a little behind the surface, so that a surface does not shadow itself
    glEnable (GL_POLYGON_OFFSET_FILL);
    glPolygonOffset (3.0f, 12.0f);
    glUseProgram (this->m_shadowProgram);

    const auto casters = this->drawOrder ();
    for (const auto& view : this->m_lightBuffer.views) {
	glViewportIndexedf (0, view.viewport.x, view.viewport.y, view.viewport.z, view.viewport.w);
	for (CObject* object : casters) {
	    if (!object->getObject ().castShadow || !object->isEffectivelyVisible ()) {
		continue;
	    }
	    if (object->is<Objects::CModel> ()) {
		object->as<Objects::CModel> ()->drawDepth (this->m_shadowMatrix, view.render);
	    } else if (object->is<Objects::CImage> ()) {
		const auto* image = object->as<Objects::CImage> ();
		const glm::mat4 matrix = view.render * image->getDrawMatrix ()
		    * glm::scale (glm::mat4 (1.0f), glm::vec3 (image->getSize (), 1.0f));
		glUniformMatrix4fv (this->m_shadowMatrix, 1, GL_FALSE, &matrix[0][0]);
		glBindVertexArray (this->m_shadowQuadVao);
		glDrawArrays (GL_TRIANGLES, 0, 6);
	    }
	}
    }

    glDisable (GL_POLYGON_OFFSET_FILL);
    glDisable (GL_DEPTH_TEST);
    glUseProgram (0);
    glBindVertexArray (this->m_vaoBuffer);
}

void CScene::updateLights () {
    if (this->m_lightCounts.any ()) {
	std::vector<LightInput> lights;
	for (const auto& object : this->getScene ().objects) {
	    if (!object->is<Light> ()) {
		continue;
	    }
	    const auto* light = object->as<Light> ();
	    const CObject* drawn = this->getObject (light->id);
	    LightInput input;
	    if (light->kind == "lpoint") {
		input.kind = LightInput::Point;
	    } else if (light->kind == "lspot") {
		input.kind = LightInput::Spot;
	    } else if (light->kind == "ltube") {
		input.kind = LightInput::Tube;
	    } else if (light->kind == "ldirectional") {
		input.kind = LightInput::Directional;
	    } else {
		// the older kind of light is only known to older materials
		continue;
	    }
	    if (drawn == nullptr || !drawn->isEffectivelyVisible ()) {
		continue;
	    }
	    input.world = this->getSceneToDraw (*light) * this->getWorldMatrix (*light);
	    input.colour = light->color->value->getVec3 ();
	    input.intensity = light->intensity->value->getFloat ();
	    input.radius = light->radius->value->getFloat ();
	    input.exponent = light->exponent->value->getFloat ();
	    input.innerCone = light->innerCone->value->getFloat ();
	    input.outerCone = light->outerCone->value->getFloat ();
	    input.controlPoint = light->controlPoint->value->getVec3 ();
	    input.shadow = light->castShadow;
	    input.cookie = light->useCookie && this->m_lightCookie != nullptr;
	    input.cascades = { light->cascadeDistance[0], light->cascadeDistance[1], light->cascadeDistance[2] };
	    input.volumetric = light->castVolumetrics;
	    input.density = light->density->value->getFloat ();
	    input.volumetricsExponent = light->volumetricsExponent->value->getFloat ();
	    input.sourceSize = light->lightSourceSize;
	    lights.push_back (input);
	}
	this->m_lightBuffer.fill (
	    this->m_lightCounts, std::move (lights),
	    { .eye = *this->m_camera->getEyePosition (),
	      .forward = *this->m_camera->getViewForward (),
	      .flat = !this->m_perspective }
	);
    }

    for (int slot = 0; slot < 4; slot++) {
	this->m_lightPositions[slot] = glm::vec3 (0.0f);
	this->m_lightColours[slot] = glm::vec4 (0.0f);
    }
    for (const auto& object : this->getScene ().objects) {
	if (!object->is<Light> ()) {
	    continue;
	}
	const auto* light = object->as<Light> ();
	const CObject* drawn = this->getObject (light->id);
	if (light->slot < 0 || light->slot > 3) {
	    continue;
	}
	// in the space layers are drawn in, which is the scene's own space in 3D scenes; written
	// for every light holding the place, as Wallpaper Engine does
	this->m_lightPositions[light->slot]
	    = glm::vec3 (this->getSceneToDraw (*light) * this->getWorldMatrix (*light)[3]);
	// only the older kind ("point") lights older materials; any other light, or a hidden one,
	// leaves the place dark with a radius of 1
	if (light->kind == "point" && drawn != nullptr && drawn->isEffectivelyVisible ()) {
	    this->m_lightColours[light->slot] = glm::vec4 (
		light->color->value->getVec3 () * light->intensity->value->getFloat (),
		light->radius->value->getFloat ()
	    );
	} else {
	    this->m_lightColours[light->slot] = glm::vec4 (0.0f, 0.0f, 0.0f, 1.0f);
	}
    }
}

void CScene::updateMouse (const glm::ivec4& viewport) {
    // update virtual mouse position first
    glm::dvec2 position = this->getContext ().getInputContext ().getMouseInput ().position ();
    this->m_pointerDown = this->getContext ().getInputContext ().getMouseInput ().leftClick ()
	== WallpaperEngine::Input::MouseClickStatus::Clicked;
    if (const auto& determinism = WallpaperEngine::Application::Determinism::get (); determinism.pointerX >= 0.0) {
	position = { viewport.x + determinism.pointerX * viewport.z, viewport.y + determinism.pointerY * viewport.w };
    }
    if (double x = 0.0, y = 0.0;
	WallpaperEngine::Application::Determinism::get ().pointerAt (g_Time, x, y, this->m_pointerDown)) {
	// a test render's scripted pointer
	position = { viewport.x + x * viewport.z, viewport.y + y * viewport.w };
    }

    // rollover the position to the last
    this->m_mousePositionLast = this->m_mousePosition;

    // calculate the current position of the mouse in viewport space [0, 1]
    double mouseX = glm::clamp ((position.x - viewport.x) / viewport.z, 0.0, 1.0);
    // Normalize Y coordinate (OpenGL convention: 0=bottom, 1=top)
    // Particle code expects this convention: 0=bottom results in negative Y (down), 1=top results in positive Y (up)
    double normalizedMouseY = glm::clamp ((position.y - viewport.y) / viewport.w, 0.0, 1.0);

    // Account for UV cropping when using fill/fit scaling modes
    // The scene may be rendered larger than viewport and cropped via UVs
    const auto uvs = this->getState ().getTextureUVs ();

    // Map mouse position from viewport space to scene UV space
    // UVs define what portion of the scene texture is visible
    this->m_mousePositionNormalized.x = uvs.ustart + mouseX * (uvs.uend - uvs.ustart);
    this->m_mousePositionNormalized.y = uvs.vstart + normalizedMouseY * (uvs.vend - uvs.vstart);

    // Invert previous normalization of Y to match what the shader expects
    double mouseY = 1.0 - normalizedMouseY;

    this->m_mousePosition.x = this->m_mousePositionNormalized.x;
    {
	// the visible part of the scene runs from the lower to the higher v, bottom to top
	const float low = std::min (uvs.vstart, uvs.vend);
	const float high = std::max (uvs.vstart, uvs.vend);
	this->m_pointerScene = { this->m_mousePositionNormalized.x, low + static_cast<float> (mouseY) * (high - low) };
    }
    this->m_mousePosition.y = uvs.vstart + mouseY * (uvs.vend - uvs.vstart);
}

const Scene& CScene::getScene () const { return *this->getWallpaperData ().as<Scene> (); }

glm::vec3 CScene::getBarColour () const { return this->getScene ().colors.clear->value->getVec3 (); }

int CScene::getWidth () const { return this->m_camera->getWidth (); }

int CScene::getHeight () const { return this->m_camera->getHeight (); }

float CScene::getTime () const { return g_Time; }

float CScene::getDeltaTime () const { return g_Time - g_TimeLast; }

float CScene::getFps () const {
    const float dt = g_Time - g_TimeLast;
    // Guard against the first frame (where g_TimeLast is 0 so dt == g_Time)
    // and division by zero on the very first call.
    if (dt <= 1e-6f) {
	return 60.0f;
    }
    return 1.0f / dt;
}

const glm::vec2* CScene::getMousePosition () const { return &this->m_mousePosition; }

const glm::vec2* CScene::getMousePositionLast () const { return &this->m_mousePositionLast; }

const glm::vec2* CScene::getMousePositionNormalized () const { return &this->m_mousePositionNormalized; }

const glm::vec2* CScene::getParallaxPosition () const { return &this->m_parallaxPositionNormalized; }

glm::vec2 CScene::stepParallaxPosition (
    const glm::vec2 previous, const glm::vec2 pointer, const glm::vec2 sceneSize, const float mouseInfluence,
    const float delay, const float dt
) {
    const glm::vec2 clamped = glm::clamp (pointer, 0.0f, 1.0f);
    // with no mouse influence the target is the centre of the scene
    const glm::vec2 target = sceneSize * 0.5f * (1.0f - mouseInfluence) + sceneSize * clamped * mouseInfluence;
    if (delay <= 0.0f) {
	return target;
    }
    // "delay" is not a time: it sets how much of the remaining distance is covered per second
    const float step = std::min (1.0f, (1.0f - delay / 3.0f) * 10.0f * dt);
    return previous + (target - previous) * step;
}

glm::mat4 CScene::localMatrix (const glm::vec3& origin, const glm::vec3& scale, const glm::vec3& angles) {
    glm::mat4 matrix = glm::translate (glm::mat4 (1.0f), origin);
    matrix = glm::rotate (matrix, angles.z, glm::vec3 (0.0f, 0.0f, 1.0f));
    matrix = glm::rotate (matrix, angles.y, glm::vec3 (0.0f, 1.0f, 0.0f));
    matrix = glm::rotate (matrix, angles.x, glm::vec3 (1.0f, 0.0f, 0.0f));
    return glm::scale (matrix, scale);
}

void CScene::localTransform (const Object& object, glm::vec3& origin, glm::vec3& scale, glm::vec3& angles) {
    origin = object.origin->value->getVec3 ();
    if (object.is<Image> ()) {
	scale = object.as<Image> ()->scale->value->getVec3 ();
	angles = object.as<Image> ()->angles->value->getVec3 ();
    } else if (object.is<Particle> ()) {
	scale = object.as<Particle> ()->scale->value->getVec3 ();
	angles = object.as<Particle> ()->angles->value->getVec3 ();
    } else if (object.is<Text> ()) {
	scale = object.as<Text> ()->scale->value->getVec3 ();
	angles = object.as<Text> ()->angles->value->getVec3 ();
    } else if (object.groupScale != nullptr && object.groupAngles != nullptr) {
	scale = object.groupScale->value->getVec3 ();
	angles = object.groupAngles->value->getVec3 ();
    } else {
	scale = glm::vec3 (1.0f);
	angles = glm::vec3 (0.0f);
    }
}

glm::mat4 CScene::getWorldMatrix (const Object& object) const {
    // leaf first; bounded so a cycle in the parent ids cannot hang the renderer
    constexpr int maxDepth = 32;
    const Object* chain[maxDepth];
    int count = 0;
    for (const Object* current = &object; current != nullptr && count < maxDepth;) {
	chain[count++] = current;
	if (!current->parent.has_value ()) {
	    break;
	}
	const auto* parent = this->getObject (current->parent.value ());
	current = parent != nullptr ? &parent->getObject () : nullptr;
    }

    glm::mat4 world (1.0f);
    for (int i = count - 1; i >= 0; i--) {
	glm::vec3 origin, scale, angles;
	localTransform (*chain[i], origin, scale, angles);
	world = world * localMatrix (origin, scale, angles);
    }
    return world;
}

glm::mat4 CScene::getSceneToDraw (const Object& object) const {
    if (this->m_perspective) {
	// layers of a 3D scene are drawn where they are
	return glm::mat4 (1.0f);
    }
    const glm::vec2 parallax = this->getParallaxOffset (object);
    glm::mat4 matrix = glm::translate (
	glm::mat4 (1.0f),
	glm::vec3 (
	    parallax.x - this->m_camera->getWidth () / 2.0f, this->m_camera->getHeight () / 2.0f - parallax.y, 0.0f
	)
    );
    return glm::scale (matrix, glm::vec3 (1.0f, -1.0f, 1.0f));
}

glm::vec2 CScene::getParallaxOffset (const Object& object) const {
    if (!this->getScene ().camera.parallax.enabled->value->getBool ()
	|| this->getContext ().getApp ().getContext ().settings.mouse.disableparallax || !this->getParallax ()) {
	return { 0.0f, 0.0f };
    }

    // the whole chain moves with its root
    const Object* root = &object;
    for (int depth = 0; depth < 32 && root->parent.has_value (); depth++) {
	const auto* parent = this->getObject (root->parent.value ());
	if (parent == nullptr) {
	    break;
	}
	root = &parent->getObject ();
    }

    glm::vec2 parallaxDepth = { 1.0f, 1.0f };
    if (root->is<Image> ()) {
	parallaxDepth = root->as<Image> ()->parallaxDepth->value->getVec2 ();
    } else if (root->is<Particle> ()) {
	parallaxDepth = root->as<Particle> ()->parallaxDepth->value->getVec2 ();
    } else if (root->is<Text> ()) {
	parallaxDepth = root->as<Text> ()->parallaxDepth->value->getVec2 ();
    }

    const glm::vec3 origin = root->origin->value->getVec3 ();
    const float amount = this->getScene ().camera.parallax.amount->value->getFloat ();
    return (glm::vec2 (origin) - this->m_parallaxPosition) * amount * parallaxDepth;
}

const std::vector<CObject*>& CScene::getObjectsByRenderOrder () const { return this->m_objectsByRenderOrder; }

const CObject* CScene::getObject (int id) const {
    const auto object = this->m_objects.find (id);
    return object == this->m_objects.end () ? nullptr : object->second;
}
