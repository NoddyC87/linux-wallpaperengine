#pragma once

#include <map>

#include <random>

#include "WallpaperEngine/Render/Camera.h"
#include "WallpaperEngine/Render/HdrBloom.h"
#include "WallpaperEngine/Render/LightBuffer.h"
#include "WallpaperEngine/Render/Volumetrics.h"

#include "WallpaperEngine/Render/CWallpaper.h"
#include "WallpaperEngine/Scripting/SceneBindings.h"

namespace WallpaperEngine::Render {
class Camera;
class CObject;
}

namespace WallpaperEngine::Render::Wallpapers {
using namespace WallpaperEngine::Data::Model;

class CScene final : public CWallpaper {
public:
    CScene (
	const Wallpaper& wallpaper, RenderContext& context, AudioContext& audioContext,
	const WallpaperState::TextureUVsScaling& scalingMode, const uint32_t& clampMode
    );

    ~CScene () override;

    [[nodiscard]] Scripting::ScriptEngine& getScriptEngine () const;
    [[nodiscard]] Scripting::SceneBindings& getScriptBindings () const { return *this->m_scripts; }
    /** The pointer as a 0-1 fraction of the scene, y up */
    [[nodiscard]] glm::vec2 getPointerScene () const { return this->m_pointerScene; }
    /** Whether the left button is held */
    [[nodiscard]] bool isPointerDown () const { return this->m_pointerDown; }
    /** Pixels of the screen (or window) the scene is shown on; the whole output before the first frame */
    [[nodiscard]] glm::vec2 getScreenSize () const;
    /** The name of that screen; empty before the first frame */
    [[nodiscard]] const std::string& getScreenName () const { return this->m_screenName; }
    [[nodiscard]] Camera& getCamera () const;
    /** A 3D scene: layers are placed in space and seen through a perspective camera */
    [[nodiscard]] bool isPerspective () const { return this->m_perspective; }
    /** 3D scenes give near things depth 1 and far things 0 when the graphics driver allows */
    [[nodiscard]] bool usesReverseDepth () const { return this->m_reverseDepth; }
    /** The four lights older shaders know: positions in the scene (g_LightsPosition) */
    [[nodiscard]] const glm::vec3* getLightPositions () const { return this->m_lightPositions; }
    /** Their colours times their intensities, and their radii (g_LightsColorRadius) */
    [[nodiscard]] const glm::vec4* getLightColours () const { return this->m_lightColours; }
    /** The lights newer materials read, and how many of each kind those materials are built for */
    [[nodiscard]] const LightBuffer& getLightBuffer () const { return this->m_lightBuffer; }
    [[nodiscard]] const LightCounts& getLightCounts () const { return this->m_lightCounts; }
    /** The picture spot lights with a cookie shine through; null when no light has one */
    [[nodiscard]] const std::shared_ptr<const TextureProvider>& getLightCookie () const { return this->m_lightCookie; }
    /**
     * The picture mirroring surfaces read: the scene as it was a frame ago, with smaller copies
     * for rough surfaces. Made when first asked for; scenes without such surfaces never pay for it.
     */
    [[nodiscard]] std::shared_ptr<const CFBO> getReflectionPicture ();
    /** An HDR scene: colours may be brighter than white until the glow has been taken from them */
    [[nodiscard]] bool isHdr () const { return this->m_hdr; }
    /** Fog by distance and by height: colour, and start, length, density at start, density change */
    [[nodiscard]] const glm::vec3* getFogDistanceColour () const { return &this->m_fogDistanceColour; }
    [[nodiscard]] const glm::vec4* getFogDistanceParams () const { return &this->m_fogDistanceParams; }
    [[nodiscard]] const glm::vec3* getFogHeightColour () const { return &this->m_fogHeightColour; }
    [[nodiscard]] const glm::vec4* getFogHeightParams () const { return &this->m_fogHeightParams; }
    /** The order to draw layers in this frame */
    [[nodiscard]] std::vector<CObject*> drawOrder () const;
    /**
     * With transparent sorting, the layers that are drawn after the others: `opaque` keep their
     * order, `blended` are sorted farthest first by where their origin lies along `forward`.
     * `blended[i]` says whether `origins[i]` belongs to a blended layer; the result lists indices.
     */
    [[nodiscard]] static std::vector<size_t>
    sortTransparent (const std::vector<glm::vec3>& origins, const std::vector<bool>& blended, const glm::vec3& forward);

    [[nodiscard]] const Scene& getScene () const;

    [[nodiscard]] int getWidth () const override;
    [[nodiscard]] glm::vec3 getBarColour () const override;
    [[nodiscard]] int getHeight () const override;

    // Time accessors used by dynamic text layers (CText + ScriptEngine).
    // Read from the application-wide g_Time/g_TimeLast globals that other
    // renderers already consume via extern (e.g. CParticle).
    [[nodiscard]] float getTime () const;
    [[nodiscard]] float getDeltaTime () const;
    [[nodiscard]] float getFps () const;

    const glm::vec2* getMousePosition () const;
    const glm::vec2* getMousePositionLast () const;
    const glm::vec2* getMousePositionNormalized () const;
    /**
     * The random generator every particle system of the scene draws from: one Mersenne Twister
     * with its standard seed, as in Wallpaper Engine, so a scene starts the same way every time
     */
    [[nodiscard]] std::mt19937& getParticleRandom () { return this->m_particleRandom; }
    /**
     * How far camera parallax moves a layer this frame, in scene units with y up. Every layer in
     * a parent chain moves with the chain's root: by the distance from the root's origin to the
     * smoothed parallax position, times the scene's amount and the root's parallax depth.
     */
    [[nodiscard]] glm::vec2 getParallaxOffset (const WallpaperEngine::Data::Model::Object& object) const;
    /**
     * A layer's own transform in its parent's space: scale, then rotation (about x, then y, then
     * z; radians), then translation. Scene units, y up.
     */
    [[nodiscard]] static glm::mat4
    localMatrix (const glm::vec3& origin, const glm::vec3& scale, const glm::vec3& angles);
    /** Origin, scale and angles of any kind of layer, as stored */
    static void localTransform (
	const WallpaperEngine::Data::Model::Object& object, glm::vec3& origin, glm::vec3& scale, glm::vec3& angles
    );
    /** A layer's transform in the scene: its own, applied inside each of its parents' in turn */
    [[nodiscard]] glm::mat4 getWorldMatrix (const WallpaperEngine::Data::Model::Object& object) const;
    /**
     * From scene space (origin bottom left, y up) to the space layers are drawn in (origin at
     * the centre of the scene, y down), including this frame's parallax shift for the layer
     */
    [[nodiscard]] glm::mat4 getSceneToDraw (const WallpaperEngine::Data::Model::Object& object) const;
    /** Seconds the last frame took, kept between 0.0001 and 0.25 (g_Frametime) */
    [[nodiscard]] const float* getFrametime () const { return &this->m_frametime; }
    /** The smoothed parallax position as a 0-1 fraction of the scene (g_ParallaxPosition) */
    [[nodiscard]] const glm::vec2* getParallaxPosition () const;

    /**
     * One step of the smoothed parallax position, in scene units with y up
     * @param pointer pointer position, 0-1 with y up
     */
    [[nodiscard]] static glm::vec2 stepParallaxPosition (
	glm::vec2 previous, glm::vec2 pointer, glm::vec2 sceneSize, float mouseInfluence, float delay, float dt
    );

    [[nodiscard]] const std::vector<CObject*>& getObjectsByRenderOrder () const;
    [[nodiscard]] const CObject* getObject (int id) const;

    /**
     * Adds a layer while the scene runs, from a description like the ones in a scene file. It is
     * drawn last (before the bloom) until it is moved. Null when it cannot be made.
     */
    const WallpaperEngine::Data::Model::Object* addLayer (const std::string& description);
    /** Removes a layer and what draws it; children stay and lose their parent's transform */
    bool removeLayer (int id);
    /** Moves a layer to a place in the list of layers, and in the draw order with it */
    bool moveLayer (int id, size_t index);

protected:
    void renderFrame (const glm::ivec4& viewport) override;
    [[nodiscard]] bool drawsAtShownSize () const override { return true; }
    void updateMouse (const glm::ivec4& viewport);

    friend class CWallpaper;

private:
    Render::CObject* createObject (const Object& object);
    Render::CObject* dispatchObjectType (const Object& object);
    void addObjectToRenderOrder (const Object& object);
    void updateLights ();
    void updateFog ();
    /** Hands the camera to the last visible camera layer, if there is one */
    void followCameraLayer ();
    /** Darkens the finished picture (camera paths fade out and in around a change of path) */
    void drawFade (float amount);

    std::unique_ptr<Scripting::SceneBindings> m_scripts;
    glm::vec2 m_screenSize = { 0.0f, 0.0f };
    bool m_pointerDown = false;
    std::string m_screenName;
    std::unique_ptr<Camera> m_camera;
    bool m_perspective = false;
    bool m_reverseDepth = false;
    glm::vec3 m_lightPositions[4] = {};
    glm::vec4 m_lightColours[4] = {};
    LightCounts m_lightCounts = {};
    LightBuffer m_lightBuffer = {};
    glm::vec3 m_fogDistanceColour = {};
    glm::vec4 m_fogDistanceParams = {};
    glm::vec3 m_fogHeightColour = {};
    glm::vec4 m_fogHeightParams = {};
    GLuint m_fadeProgram = GL_NONE;
    GLuint m_fadeVao = GL_NONE;
    /** Draws what casts shadows into the shadow picture, from every view the lights need */
    void drawShadows ();
    GLuint m_shadowProgram = GL_NONE;
    GLint m_shadowMatrix = -1;
    GLuint m_shadowQuadVao = GL_NONE;
    GLuint m_shadowQuadBuffer = GL_NONE;
    ShadowAtlas m_shadowAtlas = {};
    /** What is drawn after the layers and before post-processing: the glow of lights, the copy for reflections */
    void afterLayers ();
    Volumetrics m_volumetrics;
    bool m_hdr = false;
    HdrBloom m_hdrBloom;
    std::shared_ptr<const CFBO> m_reflection = nullptr;
    std::shared_ptr<const TextureProvider> m_lightCookie = nullptr;
    ObjectUniquePtr m_bloomObjectData;
    CObject* m_bloomObject = nullptr;
    std::map<int, CObject*> m_objects = {};
    std::vector<CObject*> m_objectsByRenderOrder = {};
    std::vector<DynamicValue*> m_scriptedValues = {};
    glm::vec2 m_mousePosition = {};
    glm::vec2 m_mousePositionLast = {};
    glm::vec2 m_mousePositionNormalized = {};
    /** Smoothed parallax position in scene units (y up); starts at the centre of the scene */
    glm::vec2 m_parallaxPosition = {};
    float m_frametime = 1.0f / 30.0f;
    /** Where each camera layer is on its own paths */
    struct CameraLayerPlayback {
	int path = -1;
	Data::Model::KeyframeAnimation::Playback playback = {};
    };
    std::map<int, CameraLayerPlayback> m_cameraLayerPlayback = {};
    std::mt19937 m_cameraRng;
    /** Pointer as a 0-1 fraction of the scene with y up, whatever way the output is flipped */
    glm::vec2 m_pointerScene = { 0.5f, 0.5f };
    glm::vec2 m_parallaxPositionNormalized = { 0.5f, 0.5f };
    std::shared_ptr<const CFBO> _rt_4FrameBuffer = nullptr;
    std::shared_ptr<const CFBO> _rt_8FrameBuffer = nullptr;
    std::shared_ptr<const CFBO> _rt_Bloom = nullptr;
    std::shared_ptr<const CFBO> _rt_shadowAtlas = nullptr;
    std::mt19937 m_particleRandom { 5489u };
};
} // namespace WallpaperEngine::Render::Wallpaper
