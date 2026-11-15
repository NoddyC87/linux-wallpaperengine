#pragma once
#include "WallpaperEngine/Render/CObject.h"
#include "WallpaperEngine/Render/FBOProvider.h"
#include "WallpaperEngine/Render/Objects/Effects/CPass.h"
#include "WallpaperEngine/Render/Wallpapers/CScene.h"

#include "WallpaperEngine/Render/Shaders/Shader.h"

using namespace WallpaperEngine;
using namespace WallpaperEngine::Render;

namespace WallpaperEngine::Render::Objects {
class CRenderable : virtual public CObject, public FBOProvider {
    friend CObject;

public:
    CRenderable (Wallpapers::CScene& scene, const Object& object, const Material& material);

    [[nodiscard]] std::shared_ptr<const TextureProvider> getTexture () const;

    [[nodiscard]] double getAnimationTime () const;
    /**
     * Where the layer is in its animated texture. Layers follow one shared clock until a script
     * takes a layer's animation over (pauses it, changes its speed, sets a frame).
     */
    struct TextureClock {
	bool own = false;
	bool playing = true;
	double rate = 1.0;
	double time = 0.0;
	double last = 0.0;
    };
    /** The shared clock every animated texture follows */
    [[nodiscard]] double sharedTextureTime () const;
    /** The time to show the layer's animated texture at, in seconds from its start */
    [[nodiscard]] double textureTime () const;
    /** Gives the layer its own clock, starting where the shared one is */
    TextureClock& ownTextureClock ();
    /** Back to the shared clock */
    void joinTextureClock () { this->m_textureClock.own = false; }
    [[nodiscard]] const TextureClock& getTextureClock () const { return this->m_textureClock; }

    void setup () override;

    [[nodiscard]] virtual const float& getBrightness () const = 0;
    [[nodiscard]] virtual const float& getUserAlpha () const = 0;
    [[nodiscard]] virtual const float& getAlpha () const = 0;
    [[nodiscard]] virtual const glm::vec3& getColor () const = 0;
    [[nodiscard]] virtual const glm::vec4& getColor4 () const = 0;
    [[nodiscard]] virtual const glm::vec3& getCompositeColor () const = 0;

protected:
    void detectTexture ();

    double m_animationTime = 0.0;
    mutable TextureClock m_textureClock = {};

    std::shared_ptr<const TextureProvider> m_texture = nullptr;
    const Material& m_material;
};
}
