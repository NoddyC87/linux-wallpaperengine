#pragma once

#include "CRenderable.h"
#include "WallpaperEngine/Data/Model/Object.h"
#include "WallpaperEngine/Render/Objects/Effects/CPass.h"
#include "WallpaperEngine/Render/Wallpapers/CScene.h"

#include <functional>
#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>
#include <memory>
#include <random>
#include <vector>

using namespace WallpaperEngine;
using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::Data::Model;

namespace WallpaperEngine::Render::Objects {

constexpr uint32_t DEFAULT_MAX_PARTICLES = 1000;

/**
 * Runtime particle instance state
 */
struct ParticleInstance {
    // Position and movement
    glm::vec3 position { 0.0f };
    glm::vec3 velocity { 0.0f };
    glm::vec3 acceleration { 0.0f };

    // Rotation
    glm::vec3 rotation { 0.0f };
    glm::vec3 angularVelocity { 0.0f };
    glm::vec3 angularAcceleration { 0.0f };

    // Visual properties
    glm::vec3 color { 1.0f };
    float alpha { 1.0f };
    float size { 20.0f };
    float frame { 0.0f }; // Current animation frame

    // Lifetime
    float lifetime { 1.0f }; // Total lifetime in seconds
    float age { 0.0f }; // Current age in seconds

    // Oscillator state (per-particle random values)
    // base is updated by alphafade/sizechange operators so oscillation combines properly
    struct {
	float frequency { 0.0f };
	float scale { 1.0f };
	float phase { 0.0f };
	float base { 1.0f };
	bool initialized { false };
    } oscillateAlpha, oscillateSize;

    struct {
	glm::vec3 frequency { 0.0f };
	glm::vec3 scale { 1.0f };
	glm::vec3 phase { 0.0f };
	bool initialized { false };
    } oscillatePosition;

    // Initial values for resets/multipliers
    struct {
	glm::vec3 color { 1.0f };
	float alpha { 1.0f };
	float size { 20.0f };
	float lifetime { 1.0f };
    } initial;

    bool alive { false };
    /** One random number in [0, 1) drawn at spawn; the engine derives every per-particle variation from it */
    float random { 0.0f };
    /** Spawn counter value: slots are reused, this keeps the order particles were emitted in */
    uint64_t order { 0 };
    /** In a system started by events: which running event emitted the particle (-1: none) */
    int source { -1 };

    // Get normalized lifetime position (0.0 to 1.0)
    float getLifetimePos () const { return lifetime > 0.0f ? (age / lifetime) : 1.0f; }

    bool isAlive () const { return alive && age < lifetime; }
};

/**
 * Control point runtime data
 */
struct ControlPointData {
    glm::vec3 position { 0.0f };
    /** Where it was a frame ago */
    glm::vec3 previous { 0.0f };
    glm::vec3 offset { 0.0f };
    bool linkMouse { false };
    bool worldSpace { false };
};

/**
 * Particle emitter function
 */
using EmitterFunc = std::function<void (std::vector<ParticleInstance>&, uint32_t&, float)>;

/**
 * Particle initializer function
 */
using InitializerFunc = std::function<void (ParticleInstance&)>;

/**
 * Particle operator function
 */
using OperatorFunc = std::function<
    void (std::vector<ParticleInstance>&, uint32_t, const std::vector<ControlPointData>&, float, float)>;

class CParticle final : public CRenderable {
    friend CObject;

public:
    CParticle (Wallpapers::CScene& scene, const Particle& particle);
    ~CParticle ();

    void setup () override;
    void render () override;
    [[nodiscard]] bool isOwnVisible () const override;
    void update (float dt);

    /** What scripts do with the system: `play` resumes (or restarts after `stop`), `pause` only
     *  ends emission, `stop` also removes every particle, `emitParticles` adds some at once */
    void play ();
    void pause ();
    void stop ();
    [[nodiscard]] bool isPlaying () const;
    void emitParticles (uint32_t count);
    /** A control point's place as the layer gives it (`controlpoint0` to `controlpoint7`) */
    [[nodiscard]] glm::vec3 getControlPoint (int id) const;
    void setControlPoint (int id, const glm::vec3& offset);

    [[nodiscard]] const Particle& getParticle () const;

    [[nodiscard]] const float& getBrightness () const override;
    [[nodiscard]] const float& getUserAlpha () const override;
    [[nodiscard]] const float& getAlpha () const override;
    [[nodiscard]] const glm::vec3& getColor () const override;
    [[nodiscard]] const glm::vec4& getColor4 () const override;
    [[nodiscard]] const glm::vec3& getCompositeColor () const override;

protected:
    void setupEmitters ();
    void setupInitializers ();
    void setupOperators ();

    // Emitter creators
    EmitterFunc createEmitter (const ParticleEmitter& emitter);
    /** The first free slot, made ready for a new particle; null when the system is full */
    ParticleInstance* allocate ();
    // Child systems (see CParticle.cpp, "Child systems")
    void setupChildren ();
    /** Starts the children of the given kind for the particle in `slot`, if the odds allow */
    void startChildren (const std::string& type, uint32_t slot);
    /** On a child: begins emitting for one particle of the parent; false when its limit is reached */
    bool startEvent (uint32_t slot, const ParticleInstance& particle, bool follows);
    void renderChildren ();
    /** Sizes the particle pool and the vertex buffers for m_maxParticles */
    void allocatePool ();
    /** How many particles the emitter running now may still add */
    [[nodiscard]] uint32_t capacityLeft () const;
    /** The parent's particle an event was started for (its last values once it has died) */
    [[nodiscard]] const ParticleInstance* eventParticle (int source) const;

    /** Live particles in the order they were emitted */
    [[nodiscard]] std::vector<const ParticleInstance*> emissionOrder () const;

    // Initializer creators
    InitializerFunc createColorRandomInitializer (const ColorRandomInitializer& init);
    InitializerFunc createSizeRandomInitializer (const SizeRandomInitializer& init);
    InitializerFunc createAlphaRandomInitializer (const AlphaRandomInitializer& init);
    InitializerFunc createLifetimeRandomInitializer (const LifetimeRandomInitializer& init);
    InitializerFunc createVelocityRandomInitializer (const VelocityRandomInitializer& init);
    InitializerFunc createRotationRandomInitializer (const RotationRandomInitializer& init);
    InitializerFunc createAngularVelocityRandomInitializer (const AngularVelocityRandomInitializer& init);
    InitializerFunc createTurbulentVelocityRandomInitializer (const TurbulentVelocityRandomInitializer& init);
    InitializerFunc
    createMapSequenceAroundControlPointInitializer (const MapSequenceAroundControlPointInitializer& init);

    // Operators and JSON-driven initializers (CParticleOperators.cpp)
    OperatorFunc createOperator (const ParticleOperatorBase& op);
    /** Wraps an operator so its effect follows the blend-in / blend-out keys */
    OperatorFunc withEnvelope (OperatorFunc inner, const nlohmann::json& source);
    InitializerFunc createGenericInitializer (const ParticleInitializerBase& init);
    /** The audio response of an operator's `audioprocessing*` keys (1 when it has none) */
    [[nodiscard]] float audioFactor (const nlohmann::json& source) const;

    // Rendering
    void renderSprites ();
    void renderRope ();
    void setupPass ();
    void setupGeometryCallbacks ();
    void setupParticleUniforms ();
    void updateMatrices ();
    void updateParticleViewProjection ();
    void updateParticleRenderVars ();

private:
    const Particle& m_particle;

    std::vector<ParticleInstance> m_particles;
    /** One past the highest slot ever used; slots below it may be free (`alive` false) */
    uint32_t m_particleCount { 0 };
    uint32_t m_liveCount { 0 };
    bool m_emissionPaused { false };
    bool m_stopped { false };
    uint32_t m_forcedEmission { 0 };
    uint64_t m_spawnCounter { 0 };
    /**
     * The step forces use: the frame time, reduced when the previous frame was slower than 40 per
     * second so slow frames do not kick particles as hard
     */
    float m_dt2 { 0.0f };
    float m_previousDt { 1.0f / 30.0f };
    uint64_t m_frame { 0 };

    struct ChildSystem {
	const ParticleChild* definition = nullptr;
	std::unique_ptr<CParticle> system;
    };
    std::vector<ChildSystem> m_children;
    /** `ropetrail`: past positions per slot, newest first */
    std::vector<std::vector<glm::vec3>> m_trailHistory;
    float m_trailTimer { 0.0f };
    /** Slots filled and freed during the current step */
    std::vector<uint32_t> m_born;
    std::vector<uint32_t> m_died;

    // A system started by events of its parent's particles: one running event per particle, each
    // with its own emitters, all sharing this system's particles
    struct EventSource {
	std::vector<EmitterFunc> emitters;
	bool active { false };
	/** `eventfollow`: stays on the parent's particle and stops emitting when it dies */
	bool follows { false };
	bool emitting { true };
	uint32_t slot { 0 };
	uint64_t order { 0 };
	/** Where the event is, in the parent's simulation space */
	glm::vec3 offset { 0.0f };
	uint32_t live { 0 };
	uint32_t emitted { 0 };
	float age { 0.0f };
    };
    bool m_eventSystem { false };
    CParticle* m_eventParent { nullptr };
    std::vector<EventSource> m_sources;
    uint32_t m_maxSources { 0 };
    uint32_t m_perSourceCapacity { 0 };
    /** The event whose emitters are running (-1: none) */
    int m_currentSource { -1 };
    glm::vec3 m_eventOffset { 0.0f };
    uint32_t m_maxParticles { DEFAULT_MAX_PARTICLES };

    std::vector<EmitterFunc> m_emitters;
    std::vector<InitializerFunc> m_initializers;
    std::vector<OperatorFunc> m_operators;

    std::vector<ControlPointData> m_controlPoints;

    std::vector<float> m_vertices;
    std::vector<uint32_t> m_indices;

    double m_time { 0.0 };

    // CPass-based rendering
    Effects::CPass* m_pass { nullptr };
    std::unique_ptr<ImageEffectPassOverride> m_passOverride;
    std::shared_ptr<FBOProvider> m_passFBOProvider;
    TextureMap m_passBinds;
    GLsizei m_activeIndexCount { 0 };

    // REFRACT support: copy of scene FBO to avoid read-write conflict
    bool m_hasRefract { false };
    std::shared_ptr<CFBO> m_refractFBO;

    // OpenGL buffers
    GLuint m_vao { 0 };
    GLuint m_vbo { 0 };
    GLuint m_ebo { 0 };
    GLint m_prevVAO { 0 };

    // Particle-specific uniform data (stored here, pointed to by CPass)
    glm::mat4 m_modelMatrix { 1.0f };
    glm::mat4 m_modelMatrixInverse { 1.0f };
    glm::mat4 m_mvpMatrix { 1.0f };
    glm::mat4 m_mvpMatrixInverse { 1.0f };
    glm::mat4 m_viewProjectionMatrix { 1.0f };
    glm::vec3 m_orientationUp { 0.0f, 1.0f, 0.0f };
    glm::vec3 m_orientationRight { 1.0f, 0.0f, 0.0f };
    glm::vec3 m_orientationForward { 0.0f, 0.0f, 1.0f };
    glm::vec3 m_viewUp { 0.0f, 1.0f, 0.0f };
    glm::vec3 m_viewRight { 1.0f, 0.0f, 0.0f };
    glm::vec3 m_eyePosition { 0.0f, 0.0f, 1000.0f };
    glm::vec4 m_renderVar0 { 0.0f };
    glm::vec4 m_renderVar1 { 0.0f };

    // Spritesheet animation data
    int m_spritesheetCols { 0 };
    int m_spritesheetRows { 0 };
    int m_spritesheetFrames { 0 };
    float m_spritesheetDuration { 1.0f };

    // Material shader constants
    float m_overbright { 1.0f };
    float m_refractAmount { 0.05f }; // Default from shader annotation

    // Renderer configuration
    bool m_useTrailRenderer { false };
    float m_trailLength { 0.05f };
    float m_trailMaxLength { 10.0f };
    float m_trailMinLength { 0.0f };
    // Rope renderer (rope + ropetrail both use genericropeparticle shader)
    bool m_useRopeRenderer { false };
    int m_ropeSubdivision { 4 }; // Catmull-Rom subdivisions between points (smoothing)
    int m_ropeSegments { 4 }; // ropetrail: historical position snapshots per particle
    float m_ropeUVScale { 1.0f };
    bool m_ropeUVScrolling { false };
    bool m_ropeUVSmoothing { true }; // rope only
    bool m_uniformLifetimes { false }; // true when lifetime min==max (enables UV smoothing)

    // Per-vertex float counts for different renderer types
    static constexpr int SPRITE_FLOATS_PER_VERTEX = 17;
    static constexpr int ROPE_FLOATS_PER_VERTEX = 26;

    // Transformed origin (screen space to centered space conversion)
    glm::vec3 m_transformedOrigin { 0.0f };

    // Last known resolution for detecting changes
    float m_lastScreenWidth { 0.0f };
    float m_lastScreenHeight { 0.0f };

    // Random number generator
    /** The scene's shared generator */
    std::mt19937& m_rng;

    bool m_initialized { false };
};
} // namespace WallpaperEngine::Render::Objects
