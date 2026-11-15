#include "CRenderable.h"

#include <cmath>

#include "WallpaperEngine/Application/Determinism.h"
#include "WallpaperEngine/Render/Drivers/VideoDriver.h"
#include "WallpaperEngine/Render/RenderContext.h"

#include "WallpaperEngine/Data/Model/Material.h"
#include "WallpaperEngine/Data/Model/Object.h"
#include "WallpaperEngine/Data/Parsers/MaterialParser.h"

using namespace WallpaperEngine;
using namespace WallpaperEngine::Render::Objects;
using namespace WallpaperEngine::Render::Objects::Effects;
using namespace WallpaperEngine::Data::Parsers;
using namespace WallpaperEngine::Data::Builders;

extern float g_Time;

CRenderable::CRenderable (Wallpapers::CScene& scene, const Object& object, const Material& material) :
    CObject (scene, object), Render::FBOProvider (&scene), m_material (material) { }

void CRenderable::detectTexture () {
    if (TextureMap* textures = &(*this->m_material.passes.begin ())->textures; !textures->empty ()) {
	std::string textureName = textures->begin ()->second;

	if (textureName.find ("_rt_") == 0 || textureName.find ("_alias_") == 0) {
	    this->m_texture = this->getScene ().findFBO (textureName);
	} else {
	    this->m_texture = this->getContext ().resolveTexture (textureName);
	}
    }
}

void CRenderable::setup () {
    CObject::setup ();

    // calculate full animation time (if any)
    this->m_animationTime = 0.0f;

    for (const auto& cur : this->getTexture ()->getFrames ()) {
	this->m_animationTime += cur->frametime;
    }
}

std::shared_ptr<const TextureProvider> CRenderable::getTexture () const { return this->m_texture; }

double CRenderable::getAnimationTime () const { return this->m_animationTime; }

double CRenderable::sharedTextureTime () const {
    return WallpaperEngine::Application::Determinism::get ().enabled
	? static_cast<double> (g_Time)
	: static_cast<double> (this->getContext ().getDriver ().getRenderTime ());
}

double CRenderable::textureTime () const {
    const double shared = this->sharedTextureTime ();
    TextureClock& clock = this->m_textureClock;
    if (!clock.own || this->m_animationTime <= 0.0) {
	return this->m_animationTime > 0.0 ? std::fmod (shared, this->m_animationTime) : 0.0;
    }
    if (clock.playing) {
	clock.time = std::fmod (clock.time + (shared - clock.last) * clock.rate, this->m_animationTime);
	if (clock.time < 0.0) {
	    clock.time += this->m_animationTime;
	}
    }
    clock.last = shared;
    return clock.time;
}

CRenderable::TextureClock& CRenderable::ownTextureClock () {
    if (!this->m_textureClock.own) {
	this->m_textureClock.time = this->textureTime ();
	this->m_textureClock.last = this->sharedTextureTime ();
	this->m_textureClock.own = true;
    }
    return this->m_textureClock;
}