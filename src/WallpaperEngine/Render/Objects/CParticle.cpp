#include "CParticle.h"

#include "WallpaperEngine/Data/Model/Property.h"
#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/Maths.h"
#include "WallpaperEngine/Render/Utils/NoiseUtils.h"

#include <GL/glew.h>
#include <algorithm>
#include <cmath>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <random>
#include <sstream>

#include "WallpaperEngine/Application/Determinism.h"

extern float g_Time;

using namespace WallpaperEngine::Render::Objects;
using namespace WallpaperEngine::Render::Utils;
using namespace WallpaperEngine::Data::Model;

CParticle::CParticle (Wallpapers::CScene& scene, const Particle& particle) :
    CObject (scene, particle), CRenderable (scene, particle, *particle.material->material), m_particle (particle),
    m_rng (scene.getParticleRandom ()) {

    this->detectTexture ();
    // Read renderer configuration early to determine rendering mode
    if (!m_particle.renderers.empty ()) {
	const auto& renderer = m_particle.renderers[0];
	if (renderer.name == "rope" || renderer.name == "ropetrail") {
	    // Both rope and ropetrail use genericropeparticle shader
	    m_useRopeRenderer = true;
	    m_ropeSubdivision = std::max (0, static_cast<int> (renderer.subdivision));
	    m_ropeUVScale = renderer.uvScale;
	    m_ropeUVScrolling = renderer.uvScrolling;
	    m_ropeUVSmoothing = renderer.uvSmoothing;

	    if (renderer.name == "ropetrail") {
		m_useTrailRenderer = true;
		m_trailLength = renderer.length;
		m_ropeSegments = std::max (2, static_cast<int> (renderer.segments));
	    }
	} else if (renderer.name == "spritetrail") {
	    // spritetrail uses genericparticle with TRAILRENDERER combo
	    m_useTrailRenderer = true;
	    m_trailLength = renderer.length;
	    m_trailMaxLength = renderer.maxLength;
	    m_trailMinLength = renderer.minLength;
	}
    }

    // Apply count instance override to particle pool size
    float countMultiplier = particle.instanceOverride.count->value->getFloat ();
    uint32_t adjustedMaxCount = static_cast<uint32_t> (particle.maxCount * countMultiplier);

    // Use wallpaper's specified count, or default if maxCount is 0
    m_maxParticles = (adjustedMaxCount > 0) ? adjustedMaxCount : DEFAULT_MAX_PARTICLES;

    this->allocatePool ();
}

void CParticle::allocatePool () {
    m_particles.resize (m_maxParticles);

    // Calculate buffer sizes based on renderer type
    if (m_useRopeRenderer) {
	// Rope: connects N particles with (N-1) segments, each subdivided into sub-segments
	const int subdivision = std::max (1, m_ropeSubdivision);
	const int maxSubSegments = std::max (1, static_cast<int> (m_maxParticles - 1)) * subdivision;
	m_vertices.resize (maxSubSegments * 4 * ROPE_FLOATS_PER_VERTEX);
	m_indices.resize (maxSubSegments * 6);
    } else {
	// Trail particles: (N+1) * 2 vertices for ribbon strip, N * 6 indices for N quads
	// Normal particles: 4 vertices, 6 indices
	const int verticesPerParticle = 4;
	const int indicesPerParticle = 6;

	m_vertices.resize (m_maxParticles * verticesPerParticle * SPRITE_FLOATS_PER_VERTEX);
	m_indices.resize (m_maxParticles * indicesPerParticle);
    }
}

CParticle::~CParticle () {
    delete m_pass;

    if (m_vao != 0) {
	glDeleteVertexArrays (1, &m_vao);
    }
    if (m_vbo != 0) {
	glDeleteBuffers (1, &m_vbo);
    }
    if (m_ebo != 0) {
	glDeleteBuffers (1, &m_ebo);
    }

    m_vertices.clear ();
    m_indices.clear ();
}

void CParticle::setup () {
    if (m_initialized) {
	return;
    }

    // Convert origin from screen space to centered space
    // Projection uses ortho(-width/2, width/2, -height/2, height/2)
    // but particle origins are in screen space where (0,0) is top-left
    m_lastScreenWidth = getScene ().getCamera ().getWidth ();
    m_lastScreenHeight = getScene ().getCamera ().getHeight ();

    // where the layer sits in the draw space (centred, y down), parents included
    glm::vec3 origin = glm::vec3 (getScene ().getWorldMatrix (m_particle)[3]);
    origin.x -= m_lastScreenWidth / 2.0f;
    origin.y = m_lastScreenHeight / 2.0f - origin.y;
    m_transformedOrigin = origin;

    // Load particle material constants
    if (m_particle.material && m_particle.material->material && !m_particle.material->material->passes.empty ()) {
	auto& firstPass = *m_particle.material->material->passes.begin ();

	// Read overbright constant (brightness multiplier for additive particles)
	auto overbrightIt = firstPass->constants.find ("ui_editor_properties_overbright");
	if (overbrightIt != firstPass->constants.end ()) {
	    m_overbright = overbrightIt->second->value->getFloat ();
	}
    }

    // Texture is resolved by CRenderable base class; read spritesheet data.
    // TextureParser computes spritesheet grid from TEXS frame data (animated textures)
    // or .tex-json metadata (static textures). For GIF-style animated textures (separate
    // GL texture per frame), the parser returns 0 cols/rows since a 1x1 grid can't hold
    // all frames — so no SPRITESHEET mode is needed (frame switching happens via texture ID).
    if (const auto texture = getTexture ()) {
	m_spritesheetCols = static_cast<int> (texture->getSpritesheetCols ());
	m_spritesheetRows = static_cast<int> (texture->getSpritesheetRows ());
	m_spritesheetFrames = static_cast<int> (texture->getSpritesheetFrames ());
	m_spritesheetDuration = texture->getSpritesheetDuration ();
    }

    setupEmitters ();
    setupInitializers ();
    setupOperators ();
    setupPass ();

    // Setup control points (max 8)
    m_controlPoints.resize (8);
    for (const auto& cp : m_particle.controlPoints) {
	if (cp.id >= 0 && cp.id < 8) {
	    m_controlPoints[cp.id].offset = cp.offset;
	    // follows the pointer: flag 1, or the `locktopointer` key
	    m_controlPoints[cp.id].linkMouse = (cp.flags & 1) != 0 || cp.lockToPointer;
	    m_controlPoints[cp.id].worldSpace = (cp.flags & 2) != 0;
	}
    }
    // the layer can place the control points itself
    for (const auto& [id, offset] : m_particle.instanceOverride.controlPoints) {
	if (id >= 0 && id < 8) {
	    m_controlPoints[id].offset = offset;
	}
    }
    for (auto& cp : m_controlPoints) {
	// pointer-linked control points get their position in update()
	if (!cp.linkMouse) {
	    if (cp.worldSpace) {
		// World space: offset is in screen-centered coords, convert to particle local space
		cp.position = cp.offset - m_transformedOrigin;
	    } else {
		// Local space: relative to the particle system, y up as written (the simulation's y is down)
		cp.position = glm::vec3 (cp.offset.x, -cp.offset.y, cp.offset.z);
	    }
	}
	cp.previous = cp.position;
    }

    this->setupChildren ();

    m_initialized = true;
}

void CParticle::render () {
    if (!m_initialized || !this->isEffectivelyVisible ()) {
	return;
    }

    // Initialize time on first render to avoid huge dt spike
    if (m_time == 0.0) {
	m_time = g_Time;
	// `starttime`: the system starts as if it had already run that long. The engine's step for
	// this is not known; a thirtieth of a second (its default frame time) is used.
	if (m_particle.startTime > 0) {
	    const float step = 1.0f / 30.0f;
	    const int steps = static_cast<int> (std::min (static_cast<float> (m_particle.startTime), 120.0f) / step);
	    for (int i = 0; i < steps; i++) {
		update (step);
	    }
	}
	if (m_useRopeRenderer) {
	    renderRope ();
	} else {
	    renderSprites ();
	}
	return;
    }

    // Update particles
    float dt = g_Time - static_cast<float> (m_time);
    m_time = g_Time;

    if (dt > 0.0f) {
	// Cap dt to prevent simulation instability
	// Also provides more consistent behavior across different FPS
	dt = std::min (dt, 0.1f);
	update (dt);
    }

    // Render particles
    if (m_particleCount > 0 && m_particle.material) {
	if (m_useRopeRenderer) {
	    renderRope ();
	} else {
	    renderSprites ();
	}
    }
    this->renderChildren ();
}

// ---- Child systems ---------------------------------------------------------------------------
//
// A particle system can carry others: `static` children simply run alongside it; the event
// kinds are started per particle, each with a probability and a limit on how many run at once.
// `eventspawn` starts where a particle is born, `eventdeath` where one dies, `eventfollow` stays
// on a particle for its life and stops emitting when it dies. A finished system is kept and used
// again for a later event.

void CParticle::setupChildren () {
    for (const auto& child : m_particle.children) {
	if (child.definition == nullptr || child.definition->material == nullptr) {
	    continue;
	}
	// One system per child, whatever the number of events it serves: the event kinds emit at
	// every running event's place and share the system's particles and its one draw.
	auto system = std::make_unique<CParticle> (this->getScene (), *child.definition);
	if (child.type != "static") {
	    system->m_eventSystem = true;
	    system->m_eventParent = this;
	    system->m_perSourceCapacity = system->m_maxParticles;
	    system->m_maxSources = static_cast<uint32_t> (std::clamp (child.maxCount, 1, 512));
	    system->m_maxParticles = static_cast<uint32_t> (
		std::min<uint64_t> (uint64_t (system->m_maxParticles) * system->m_maxSources, 20000)
	    );
	    system->allocatePool ();
	}
	system->setup ();
	m_children.push_back ({ &child, std::move (system) });
    }
}

void CParticle::startChildren (const std::string& type, const uint32_t slot) {
    for (auto& child : m_children) {
	const ParticleChild& definition = *child.definition;
	if (definition.type != type) {
	    continue;
	}
	// one draw per event and child, as the engine does
	if (WallpaperEngine::Maths::randomUnit (m_rng) > definition.probability) {
	    continue;
	}
	child.system->startEvent (slot, m_particles[slot], type == "eventfollow");
    }
}

bool CParticle::startEvent (const uint32_t slot, const ParticleInstance& particle, const bool follows) {
    // a free place among the running events, up to the child's limit
    int index = -1;
    for (size_t i = 0; i < m_sources.size (); i++) {
	if (!m_sources[i].active) {
	    index = static_cast<int> (i);
	    break;
	}
    }
    if (index < 0) {
	if (m_sources.size () >= m_maxSources) {
	    return false;
	}
	m_sources.emplace_back ();
	index = static_cast<int> (m_sources.size ()) - 1;
    }
    EventSource& source = m_sources[index];
    source = EventSource {};
    source.active = true;
    source.follows = follows;
    source.slot = slot;
    source.order = particle.order;
    source.offset = particle.position;
    for (const auto& emitter : m_particle.emitters) {
	if (emitter.name == "boxrandom" || emitter.name == "sphererandom") {
	    source.emitters.push_back (this->createEmitter (emitter));
	}
    }
    return true;
}

void CParticle::renderChildren () {
    for (auto& child : m_children) {
	child.system->render ();
    }
}

uint32_t CParticle::capacityLeft () const {
    const uint32_t pool = m_maxParticles > m_liveCount ? m_maxParticles - m_liveCount : 0;
    if (m_currentSource < 0) {
	return pool;
    }
    const uint32_t live = m_sources[m_currentSource].live;
    return std::min (pool, m_perSourceCapacity > live ? m_perSourceCapacity - live : 0);
}

const ParticleInstance* CParticle::eventParticle (const int source) const {
    if (m_eventParent == nullptr || source < 0 || source >= static_cast<int> (m_sources.size ())) {
	return nullptr;
    }
    const EventSource& event = m_sources[source];
    if (event.slot >= m_eventParent->m_particles.size ()) {
	return nullptr;
    }
    // the slot keeps the particle's last values after it died, until another particle takes it
    const ParticleInstance& particle = m_eventParent->m_particles[event.slot];
    return particle.order == event.order ? &particle : nullptr;
}

void CParticle::update (float dt) {
    // Detect resolution changes and recalculate transformed origin
    float screenWidth = static_cast<float> (getScene ().getWidth ());
    float screenHeight = static_cast<float> (getScene ().getHeight ());

    if (screenWidth != m_lastScreenWidth || screenHeight != m_lastScreenHeight) {
	// Resolution changed - recalculate transformed origin
	glm::vec3 origin = glm::vec3 (getScene ().getWorldMatrix (m_particle)[3]);
	origin.x -= screenWidth / 2.0f;
	origin.y = screenHeight / 2.0f - origin.y;
	m_transformedOrigin = origin;

	// Update world-space control points that aren't mouse-linked
	for (size_t i = 0; i < m_controlPoints.size (); i++) {
	    auto& cp = m_controlPoints[i];
	    if (!cp.linkMouse && cp.worldSpace) {
		// Recalculate position from offset using new transformed origin
		cp.position = cp.offset - m_transformedOrigin;
	    }
	}

	m_lastScreenWidth = screenWidth;
	m_lastScreenHeight = screenHeight;
    }

    // Update control points with mouse position
    const glm::vec2* mousePos = getScene ().getMousePositionNormalized ();
    if (mousePos) {

	for (auto& cp : m_controlPoints) {
	    if (cp.linkMouse) {
		// Convert mouse position from normalized [0,1] to centered screen space
		glm::vec3 position;
		position.x = (mousePos->x * screenWidth) - (screenWidth / 2.0f);
		position.y = (screenHeight / 2.0f) - (mousePos->y * screenHeight);
		position.z = 0.0f;

		// Apply control point offset
		position += cp.offset;

		// Convert to particle local space to prevent double transformation by model matrix
		// Both world-space and local-space CPs are handled the same way now
		cp.position = position - m_transformedOrigin;
	    }
	}
    }

    // The engine's order: age every particle and free the slots of those past their lifetime
    // (slots are reused, never moved), then emit, then run the operators on everything alive,
    // the new particles included.
    for (uint32_t i = 0; i < m_particleCount; i++) {
	auto& p = m_particles[i];
	if (!p.alive) {
	    continue;
	}
	p.age += dt;
	if (p.lifetime < p.age) {
	    p.alive = false;
	    m_liveCount--;
	    m_died.push_back (i);
	    if (p.source >= 0 && p.source < static_cast<int> (m_sources.size ())) {
		m_sources[p.source].live--;
	    }
	}
    }
    // children that start where a particle died, before its slot can be taken again
    for (const uint32_t slot : m_died) {
	this->startChildren ("eventdeath", slot);
    }
    m_died.clear ();

    if (m_eventSystem) {
	// one set of emitters per running event, each emitting where its event is
	for (int index = 0; index < static_cast<int> (m_sources.size ()); index++) {
	    EventSource& source = m_sources[index];
	    if (!source.active) {
		continue;
	    }
	    const ParticleInstance* particle = this->eventParticle (index);
	    if (source.follows) {
		if (particle != nullptr && particle->alive) {
		    source.offset = particle->position;
		} else {
		    source.emitting = false;
		}
	    }
	    source.age += dt;
	    if (source.emitting) {
		m_currentSource = index;
		m_eventOffset = source.offset;
		for (auto& emitter : source.emitters) {
		    emitter (m_particles, m_particleCount, dt);
		}
	    }
	    // done: nothing left alive and nothing more to come
	    if (source.live == 0 && (source.follows ? !source.emitting : (source.emitted > 0 || source.age > 1.0f))) {
		source.active = false;
		source.emitters.clear ();
	    }
	}
	m_currentSource = -1;
	m_eventOffset = glm::vec3 (0.0f);
    } else {
	for (auto& emitter : m_emitters) {
	    emitter (m_particles, m_particleCount, dt);
	}
    }

    // Size, colour and opacity start each frame from the particle's initial values and every
    // operator multiplies what is there, so several operators on one value combine.
    for (uint32_t i = 0; i < m_particleCount; i++) {
	auto& p = m_particles[i];
	if (p.alive) {
	    p.size = p.initial.size;
	    p.color = p.initial.color;
	    p.alpha = p.initial.alpha;
	}
    }

    m_dt2 = dt * std::pow (std::min (0.025f / m_previousDt, 1.0f), 0.7f);
    for (auto& op : m_operators) {
	op (m_particles, m_particleCount, m_controlPoints, static_cast<float> (m_time), dt);
    }

    for (auto& cp : m_controlPoints) {
	cp.previous = cp.position;
    }
    m_previousDt = dt;
    m_frame++;

    // `ropetrail`: every particle remembers where it was, one position per interval
    if (m_useRopeRenderer && m_useTrailRenderer) {
	const size_t segments = static_cast<size_t> (std::max (m_ropeSegments, 2));
	if (m_trailHistory.size () < m_particles.size ()) {
	    m_trailHistory.resize (m_particles.size ());
	}
	for (const uint32_t slot : m_born) {
	    m_trailHistory[slot].clear ();
	}
	m_trailTimer -= dt;
	if (m_trailTimer <= 0.0f) {
	    m_trailTimer = std::max (m_trailLength, 0.001f) / static_cast<float> (segments);
	    for (uint32_t i = 0; i < m_particleCount; i++) {
		if (!m_particles[i].alive) {
		    continue;
		}
		auto& history = m_trailHistory[i];
		history.insert (history.begin (), m_particles[i].position);
		if (history.size () > segments) {
		    history.resize (segments);
		}
	    }
	}
    }

    // children that start with a particle, placed where the operators left it
    for (const uint32_t slot : m_born) {
	this->startChildren ("eventspawn", slot);
	this->startChildren ("eventfollow", slot);
    }
    m_born.clear ();

    // Update animation frames
    for (uint32_t i = 0; i < m_particleCount; i++) {
	auto& p = m_particles[i];

	if (m_spritesheetFrames > 0) {
	    // The engine hands the shader the particle's life (times `sequencemultiplier`, wrapping)
	    // as the place in the animation; `randomframe` uses the particle's random number, which
	    // fixes one frame for its whole life.
	    const auto frames = static_cast<float> (m_spritesheetFrames);
	    if (m_particle.animationMode == "randomframe") {
		p.frame = std::min (std::floor (p.random * frames), frames - 1.0f);
	    } else {
		const float multiplier = m_particle.sequenceMultiplier > 0.0f ? m_particle.sequenceMultiplier : 1.0f;
		const float place = p.getLifetimePos () * multiplier;
		p.frame = (place - std::floor (place)) * frames;
	    }
	}
    }
}

const Particle& CParticle::getParticle () const { return m_particle; }

const float& CParticle::getBrightness () const { return m_overbright; }

const float& CParticle::getUserAlpha () const { return m_particle.instanceOverride.alpha->value->getFloat (); }

const float& CParticle::getAlpha () const { return m_particle.instanceOverride.alpha->value->getFloat (); }

const glm::vec3& CParticle::getColor () const {
    static const glm::vec3 defaultColor (1.0f);
    if (m_particle.instanceOverride.color && m_particle.instanceOverride.color->value) {
	return m_particle.instanceOverride.color->value->getVec3 ();
    }
    return defaultColor;
}

const glm::vec4& CParticle::getColor4 () const {
    static const glm::vec4 defaultColor (1.0f);
    if (m_particle.instanceOverride.color && m_particle.instanceOverride.color->value) {
	return m_particle.instanceOverride.color->value->getVec4 ();
    }
    return defaultColor;
}

const glm::vec3& CParticle::getCompositeColor () const { return getColor (); }

// ========== SCRIPT CONTROL ==========

void CParticle::play () {
    if (m_stopped) {
	// from the start: bursts and delays run again
	m_emitters.clear ();
	this->setupEmitters ();
	m_stopped = false;
    }
    m_emissionPaused = false;
    for (auto& child : m_children) {
	if (child.system != nullptr) {
	    child.system->play ();
	}
    }
}

void CParticle::pause () {
    m_emissionPaused = true;
    for (auto& child : m_children) {
	if (child.system != nullptr) {
	    child.system->pause ();
	}
    }
}

void CParticle::stop () {
    m_emissionPaused = true;
    m_stopped = true;
    for (uint32_t i = 0; i < m_particleCount; i++) {
	m_particles[i].alive = false;
    }
    m_liveCount = 0;
    m_died.clear ();
    m_born.clear ();
    for (auto& source : m_sources) {
	source.active = false;
	source.live = 0;
	source.emitters.clear ();
    }
    for (auto& history : m_trailHistory) {
	history.clear ();
    }
    for (auto& child : m_children) {
	if (child.system != nullptr) {
	    child.system->stop ();
	}
    }
}

bool CParticle::isPlaying () const {
    if (!m_emissionPaused || m_liveCount > 0) {
	return true;
    }
    return std::ranges::any_of (m_children, [] (const ChildSystem& child) {
	return child.system != nullptr && child.system->isPlaying ();
    });
}

void CParticle::emitParticles (const uint32_t count) { m_forcedEmission += count; }

glm::vec3 CParticle::getControlPoint (const int id) const {
    return id >= 0 && id < static_cast<int> (m_controlPoints.size ()) ? m_controlPoints[id].offset : glm::vec3 (0.0f);
}

void CParticle::setControlPoint (const int id, const glm::vec3& offset) {
    if (id < 0 || id >= static_cast<int> (m_controlPoints.size ())) {
	return;
    }
    auto& cp = m_controlPoints[id];
    cp.offset = offset;
    // pointer-linked control points get their position in update()
    if (!cp.linkMouse) {
	cp.position = cp.worldSpace ? cp.offset - m_transformedOrigin : glm::vec3 (offset.x, -offset.y, offset.z);
    }
}

// ========== EMITTERS ==========

void CParticle::setupEmitters () {
    for (const auto& emitter : m_particle.emitters) {
	EmitterFunc func;

	if (emitter.name == "boxrandom" || emitter.name == "sphererandom" || emitter.name == "layerimage") {
	    func = createEmitter (emitter);
	} else {
	    sLog.out ("Unknown emitter type: ", emitter.name);
	    continue;
	}

	if (func) {
	    m_emitters.push_back (std::move (func));
	}
    }
}

ParticleInstance* CParticle::allocate () {
    if (m_liveCount >= m_maxParticles) {
	return nullptr;
    }
    for (uint32_t i = 0; i < m_particles.size (); i++) {
	if (m_particles[i].alive) {
	    continue;
	}
	auto& p = m_particles[i];
	p = ParticleInstance {};
	p.color = glm::vec3 (1.0f) * m_particle.instanceOverride.colorn->value->getVec3 ();
	p.alpha = 1.0f * m_particle.instanceOverride.alpha->value->getFloat ();
	// the engine's starting size, which `sizerandom` multiplies
	p.size = 0.5f * m_particle.instanceOverride.size->value->getFloat ();
	p.lifetime = 1.0f * m_particle.instanceOverride.lifetime->value->getFloat ();
	p.age = 0.0f;
	p.alive = true;
	p.frame = -1.0f;
	p.order = m_spawnCounter++;
	p.initial.color = p.color;
	p.initial.alpha = p.alpha;
	p.initial.size = p.size;
	p.initial.lifetime = p.lifetime;
	m_particleCount = std::max (m_particleCount, i + 1);
	m_liveCount++;
	m_born.push_back (i);
	p.source = m_currentSource;
	if (m_currentSource >= 0) {
	    m_sources[m_currentSource].live++;
	    m_sources[m_currentSource].emitted++;
	}
	return &p;
    }
    return nullptr;
}

std::vector<const ParticleInstance*> CParticle::emissionOrder () const {
    std::vector<const ParticleInstance*> order;
    order.reserve (m_liveCount);
    for (uint32_t i = 0; i < m_particleCount; i++) {
	if (m_particles[i].alive) {
	    order.push_back (&m_particles[i]);
	}
    }
    std::ranges::sort (order, [] (const ParticleInstance* a, const ParticleInstance* b) {
	return a->order < b->order;
    });
    return order;
}

/**
 * Emission as the engine does it.
 *
 * Count per frame: the rate adds to an accumulator and whole particles are taken from it; a burst
 * (`instantaneous`) is emitted at once and charged to the same accumulator. Flag 2 allows at most
 * one rate particle per frame. Flag 4 alternates emitting periods and pauses of random length,
 * each period starting with the burst and optionally capped by `maxtoemitperperiod`. Nothing is
 * emitted beyond the free capacity.
 *
 * Shape, in the layer's own space (y up): `sphererandom` picks a point of a ball (optionally a
 * cone of it around x), squashes it by `directions` and maps its length onto distancemin to
 * distancemax; `boxrandom` picks a point of a box between the two distances per axis. Particles
 * start moving away from the centre at a speed between speedmin and speedmax.
 */
EmitterFunc CParticle::createEmitter (const ParticleEmitter& emitter) {
    const bool box = emitter.name == "boxrandom";
    // `layerimage` emits across an image layer named in the layer's dependencies
    const bool fromLayer = emitter.name == "layerimage";
    const Data::Model::Object* sourceLayer = nullptr;
    glm::vec2 sourceSize (0.0f);
    if (fromLayer) {
	for (const int id : m_particle.dependencies) {
	    const auto* object = this->getScene ().getObject (id);
	    if (object != nullptr && object->getObject ().is<Image> ()) {
		sourceLayer = &object->getObject ();
		sourceSize = object->getObject ().as<Image> ()->size;
		break;
	    }
	}
	if (sourceLayer == nullptr) {
	    sLog.out ("Particle emitter layerimage: no image layer in the dependencies of ", m_particle.name);
	}
    }

    // the simulation runs with y down
    glm::vec3 origin = emitter.origin;
    origin.y = -origin.y;

    int controlPointIndex = emitter.controlPoint;
    if (controlPointIndex == -1 && !m_particle.controlPoints.empty ()) {
	const auto& cp0 = m_particle.controlPoints[0];
	if ((cp0.flags & 1) != 0) {
	    controlPointIndex = 0;
	}
    }

    const bool onePerFrame = (emitter.flags & 2) != 0;
    const bool periods = (emitter.flags & 4) != 0;
    // -cos (pi * cone): -1 is the whole ball, 0 half of it, 1 only the axis
    const float coneStart = -std::cos (glm::pi<float> () * emitter.cone);

    struct State {
	float accumulator = 0.0f;
	float delay = 0.0f;
	float elapsed = 0.0f;
	/** Positive while emitting, negative while pausing (flag 4) */
	float phase = 0.0f;
	uint32_t queued = 0;
	uint32_t emittedThisPeriod = 0;
    };
    State state;
    state.delay = emitter.delay;
    state.queued = periods ? 0 : emitter.instantaneous;

    return [this, emitter, box, fromLayer, sourceLayer, sourceSize, origin, controlPointIndex, onePerFrame, periods,
	    coneStart, state] (std::vector<ParticleInstance>&, uint32_t&, const float dt) mutable {
	// what a script asked for at once, whatever the emitter is doing (the first emitter takes it)
	const uint32_t forced = std::exchange (m_forcedEmission, 0u);
	const bool paused = m_emissionPaused;
	if (this->capacityLeft () == 0 || (paused && forced == 0)) {
	    return;
	}
	const bool waiting = state.delay > 0.0f;
	if (waiting && !paused) {
	    state.delay -= dt;
	}
	if (waiting && forced == 0) {
	    return;
	}

	uint32_t count = 0;
	if (!paused && !waiting) {

	    float rate = emitter.rate * m_particle.instanceOverride.rate->value->getFloat ();
	    if (emitter.audioProcessingMode != 0) {
		rate *= this->getScene ().getAudioContext ().getRecorder ().response (
		    emitter.audioProcessingMode, emitter.audioProcessingBounds.x, emitter.audioProcessingBounds.y,
		    static_cast<float> (emitter.audioProcessingExponent), emitter.audioProcessingFrequencyStart,
		    emitter.audioProcessingFrequencyEnd
		);
	    }
	    if (emitter.duration > 0.0f) {
		state.elapsed += dt;
		if (state.elapsed >= emitter.duration) {
		    rate = 0.0f;
		}
	    }

	    if (periods) {
		if (state.phase > 0.0f) {
		    state.phase -= dt;
		    if (state.phase < 0.0f) {
			state.phase = -WallpaperEngine::Maths::randomFloat (
			    m_rng, emitter.minPeriodicDelay, emitter.maxPeriodicDelay
			);
		    }
		} else {
		    state.phase += dt;
		    if (state.phase >= 0.0f) {
			state.queued = emitter.instantaneous;
			state.emittedThisPeriod = 0;
			state.phase = WallpaperEngine::Maths::randomFloat (
			    m_rng, emitter.minPeriodicDuration, emitter.maxPeriodicDuration
			);
		    }
		}
		if (state.phase <= 0.0f) {
		    rate = 0.0f;
		}
	    }

	    const float accumulated = rate * dt + state.accumulator;
	    const uint32_t queued = state.queued;
	    state.queued = 0;
	    count = queued;
	    if (accumulated < 1.0f || emitter.rate <= 0.0f) {
		state.accumulator = accumulated - static_cast<float> (queued);
	    } else {
		const float whole = std::floor (accumulated);
		state.accumulator = accumulated - (whole + static_cast<float> (queued));
		auto fromRate = static_cast<uint32_t> (whole);
		if (onePerFrame) {
		    fromRate = std::min (fromRate, 1u);
		}
		if (periods && emitter.maxToEmitPerPeriod != 0) {
		    const uint32_t left = emitter.maxToEmitPerPeriod > state.emittedThisPeriod
			? emitter.maxToEmitPerPeriod - state.emittedThisPeriod
			: 0;
		    fromRate = std::min (fromRate, left);
		    state.emittedThisPeriod += fromRate;
		}
		count += fromRate;
	    }
	}
	count += forced;
	count = std::min (count, this->capacityLeft ());

	const auto unit = [this] () { return WallpaperEngine::Maths::randomUnit (m_rng); };
	// a draw that is never exactly 0
	const auto open = [this] () { return WallpaperEngine::Maths::randomFloat (m_rng, 1e-5f, 1.0f); };
	const auto anyDirection = [&open, &emitter] () {
	    return glm::vec3 (2.0f * open () - 1.0f, 2.0f * open () - 1.0f, 2.0f * open () - 1.0f) * emitter.directions;
	};

	for (uint32_t i = 0; i < count; i++) {
	    glm::vec3 offset;
	    glm::vec3 direction;
	    float speed;

	    if (fromLayer) {
		if (sourceLayer == nullptr) {
		    return;
		}
		// A point of the image layer's rectangle, brought into this system's space. The
		// engine also weighs by the picture's content; here every point is as likely.
		const glm::vec4 local ((unit () - 0.5f) * sourceSize.x, (unit () - 0.5f) * sourceSize.y, 0.0f, 1.0f);
		const glm::vec3 world = glm::vec3 (this->getScene ().getWorldMatrix (*sourceLayer) * local);
		const glm::vec3 own = glm::vec3 (this->getScene ().getWorldMatrix (m_particle)[3]);
		offset = world - own;
		direction = anyDirection ();
		speed = emitter.speedMin + (emitter.speedMax - emitter.speedMin) * unit ();
	    } else if (box) {
		const glm::vec3 point = anyDirection ();
		for (int axis = 0; axis < 3; axis++) {
		    const float side = point[axis] < 0.0f ? -1.0f : 1.0f;
		    offset[axis] = side
			* (emitter.distanceMin[axis]
			   + std::abs (point[axis]) * (emitter.distanceMax[axis] - emitter.distanceMin[axis]));
		}
		direction = offset;
		if (glm::dot (direction, direction) < 1e-4f) {
		    direction = anyDirection ();
		}
		speed = emitter.speedMin + (emitter.speedMax - emitter.speedMin) * open ();
	    } else {
		const float angle = glm::two_pi<float> () * open ();
		const float along = unit () * (1.0f - coneStart) + coneStart;
		const float radius = std::cbrt (open ());
		const float ring = std::sqrt (std::max (1.0f - along * along, 0.0f));
		glm::vec3 point
		    = glm::vec3 (radius * along, radius * ring * std::sin (angle), radius * ring * std::cos (angle))
		    * emitter.directions;
		const float length = glm::length (point);
		glm::vec3 unitPoint = length > 0.0f ? point / length : glm::vec3 (0.0f);
		for (int axis = 0; axis < 3; axis++) {
		    // `sign` keeps a side: the point is mirrored onto it
		    if ((emitter.sign[axis] > 0 && unitPoint[axis] < 0.0f)
			|| (emitter.sign[axis] < 0 && unitPoint[axis] > 0.0f)) {
			unitPoint[axis] = -unitPoint[axis];
		    }
		}
		offset = (emitter.distanceMin.x + (emitter.distanceMax.x - emitter.distanceMin.x) * length) * unitPoint;
		direction = offset;
		if (glm::dot (direction, direction) < 1e-4f) {
		    direction = anyDirection ();
		}
		speed = emitter.speedMin + (emitter.speedMax - emitter.speedMin) * unit ();
	    }

	    ParticleInstance* p = this->allocate ();
	    if (p == nullptr) {
		return;
	    }

	    // a system started by an event emits where the event is; what it has emitted stays behind
	    glm::vec3 spawnOrigin = origin + m_eventOffset;
	    if (controlPointIndex >= 0 && controlPointIndex < static_cast<int> (m_controlPoints.size ())) {
		spawnOrigin += m_controlPoints[controlPointIndex].position;
	    }
	    offset.y = -offset.y;
	    direction.y = -direction.y;
	    p->position = spawnOrigin + offset;
	    const float directionLength = glm::length (direction);
	    p->velocity = directionLength > 0.0f ? direction / directionLength * speed : glm::vec3 (0.0f);

	    p->random = unit ();
	    for (auto& init : m_initializers) {
		init (*p);
	    }
	    // what the operators start from every frame
	    p->initial.color = p->color;
	    p->initial.alpha = p->alpha;
	    p->initial.size = p->size;
	    p->initial.lifetime = p->lifetime;
	}
    };
}

void CParticle::setupInitializers () {
    for (const auto& initializer : m_particle.initializers) {
	if (!initializer) {
	    continue;
	}

	InitializerFunc func;

	if (initializer->is<ColorRandomInitializer> ()) {
	    func = createColorRandomInitializer (*initializer->as<ColorRandomInitializer> ());
	} else if (initializer->is<SizeRandomInitializer> ()) {
	    func = createSizeRandomInitializer (*initializer->as<SizeRandomInitializer> ());
	} else if (initializer->is<AlphaRandomInitializer> ()) {
	    func = createAlphaRandomInitializer (*initializer->as<AlphaRandomInitializer> ());
	} else if (initializer->is<LifetimeRandomInitializer> ()) {
	    const auto& lifeInit = *initializer->as<LifetimeRandomInitializer> ();
	    m_uniformLifetimes = (lifeInit.min->value->getFloat () == lifeInit.max->value->getFloat ());
	    func = createLifetimeRandomInitializer (lifeInit);
	} else if (initializer->is<VelocityRandomInitializer> ()) {
	    func = createVelocityRandomInitializer (*initializer->as<VelocityRandomInitializer> ());
	} else if (initializer->is<RotationRandomInitializer> ()) {
	    func = createRotationRandomInitializer (*initializer->as<RotationRandomInitializer> ());
	} else if (initializer->is<AngularVelocityRandomInitializer> ()) {
	    func = createAngularVelocityRandomInitializer (*initializer->as<AngularVelocityRandomInitializer> ());
	} else if (initializer->is<TurbulentVelocityRandomInitializer> ()) {
	    func = createTurbulentVelocityRandomInitializer (*initializer->as<TurbulentVelocityRandomInitializer> ());
	} else if (initializer->is<MapSequenceAroundControlPointInitializer> ()) {
	    func = createMapSequenceAroundControlPointInitializer (
		*initializer->as<MapSequenceAroundControlPointInitializer> ()
	    );
	} else {
	    if (!initializer->is<GenericParticleInitializer> ()) {
		sLog.out ("Unknown initializer type");
	    }
	}

	if (!func && initializer->is<GenericParticleInitializer> ()) {
	    func = createGenericInitializer (*initializer);
	}

	if (func) {
	    m_initializers.push_back (std::move (func));
	}
    }
}

namespace {
/** A draw raised to a power, as the engine's random initializers make it: 1 spreads evenly */
float biased (std::mt19937& rng, const float exponent) {
    const float u = WallpaperEngine::Maths::randomUnit (rng);
    return exponent == 1.0f ? u : std::pow (u, exponent);
}

glm::vec3 flipY (const glm::vec3& v) { return { v.x, -v.y, v.z }; }

/** Two unit vectors at right angles to `axis` and to each other: angle 0 lies along the first */
void around (const glm::vec3& axis, glm::vec3& first, glm::vec3& second) {
    const glm::vec3 helper = std::abs (axis.x) < 0.9f ? glm::vec3 (1.0f, 0.0f, 0.0f) : glm::vec3 (0.0f, 1.0f, 0.0f);
    first = glm::normalize (helper - axis * glm::dot (helper, axis));
    second = glm::cross (axis, first);
}
} // namespace

InitializerFunc CParticle::createColorRandomInitializer (const ColorRandomInitializer& init) {
    DynamicValue* minValue = init.min->value.get ();
    DynamicValue* maxValue = init.max->value.get ();
    DynamicValue* exponentValue = init.exponent->value.get ();

    return [this, minValue, maxValue, exponentValue] (ParticleInstance& p) {
	// one draw for the three channels: a colour on the line between the two
	const float u = biased (m_rng, exponentValue->getFloat ());
	p.color *= glm::mix (minValue->getVec3 (), maxValue->getVec3 (), u);
	p.initial.color = p.color;
    };
}

InitializerFunc CParticle::createSizeRandomInitializer (const SizeRandomInitializer& init) {
    DynamicValue* minValue = init.min->value.get ();
    DynamicValue* maxValue = init.max->value.get ();
    DynamicValue* exponentValue = init.exponent->value.get ();

    return [this, minValue, maxValue, exponentValue] (ParticleInstance& p) {
	// multiplies the starting size (half, times the size setting)
	const float u = biased (m_rng, exponentValue->getFloat ());
	p.size *= glm::mix (minValue->getFloat (), maxValue->getFloat (), u);
	p.initial.size = p.size;
    };
}

InitializerFunc CParticle::createAlphaRandomInitializer (const AlphaRandomInitializer& init) {
    DynamicValue* minValue = init.min->value.get ();
    DynamicValue* maxValue = init.max->value.get ();
    DynamicValue* exponentValue = init.exponent->value.get ();

    return [this, minValue, maxValue, exponentValue] (ParticleInstance& p) {
	const float u = biased (m_rng, exponentValue->getFloat ());
	p.alpha *= glm::mix (minValue->getFloat (), maxValue->getFloat (), u);
	p.initial.alpha = p.alpha;
    };
}

InitializerFunc CParticle::createLifetimeRandomInitializer (const LifetimeRandomInitializer& init) {
    DynamicValue* minValue = init.min->value.get ();
    DynamicValue* maxValue = init.max->value.get ();
    DynamicValue* exponentValue = init.exponent->value.get ();
    DynamicValue* lifetimeOverride = m_particle.instanceOverride.lifetime->value.get ();

    return [this, minValue, maxValue, exponentValue, lifetimeOverride] (ParticleInstance& p) {
	const float u = biased (m_rng, exponentValue->getFloat ());
	p.lifetime = std::max (glm::mix (minValue->getFloat (), maxValue->getFloat (), u), 0.001f)
	    * lifetimeOverride->getFloat ();
	p.initial.lifetime = p.lifetime;
    };
}

InitializerFunc CParticle::createVelocityRandomInitializer (const VelocityRandomInitializer& init) {
    DynamicValue* minValue = init.min->value.get ();
    DynamicValue* maxValue = init.max->value.get ();
    DynamicValue* exponentValue = init.exponent->value.get ();
    DynamicValue* speedOverride = m_particle.instanceOverride.speed->value.get ();

    return [this, minValue, maxValue, exponentValue, speedOverride] (ParticleInstance& p) {
	// the engine draws z first, then y, then x
	const glm::vec3 min = minValue->getVec3 ();
	const glm::vec3 max = maxValue->getVec3 ();
	const float exponent = exponentValue->getFloat ();
	glm::vec3 vel;
	vel.z = glm::mix (min.z, max.z, biased (m_rng, exponent));
	vel.y = glm::mix (min.y, max.y, biased (m_rng, exponent));
	vel.x = glm::mix (min.x, max.x, biased (m_rng, exponent));
	p.velocity += flipY (vel * speedOverride->getFloat ());
    };
}

InitializerFunc CParticle::createRotationRandomInitializer (const RotationRandomInitializer& init) {
    DynamicValue* minValue = init.min->value.get ();
    DynamicValue* maxValue = init.max->value.get ();
    DynamicValue* exponentValue = init.exponent->value.get ();

    return [this, minValue, maxValue, exponentValue] (ParticleInstance& p) {
	// added to the rotation, x then y then z
	const glm::vec3 min = minValue->getVec3 ();
	const glm::vec3 max = maxValue->getVec3 ();
	const float exponent = exponentValue->getFloat ();
	for (int k = 0; k < 3; k++) {
	    p.rotation[k] += glm::mix (min[k], max[k], biased (m_rng, exponent));
	}
    };
}

InitializerFunc CParticle::createAngularVelocityRandomInitializer (const AngularVelocityRandomInitializer& init) {
    DynamicValue* minValue = init.min->value.get ();
    DynamicValue* maxValue = init.max->value.get ();
    DynamicValue* exponentValue = init.exponent->value.get ();
    DynamicValue* speedOverride = m_particle.instanceOverride.speed->value.get ();

    return [this, minValue, maxValue, exponentValue, speedOverride] (ParticleInstance& p) {
	const glm::vec3 min = minValue->getVec3 ();
	const glm::vec3 max = maxValue->getVec3 ();
	const float exponent = exponentValue->getFloat ();
	glm::vec3 result;
	for (int k = 0; k < 3; k++) {
	    result[k] = glm::mix (min[k], max[k], biased (m_rng, exponent));
	}
	p.angularVelocity += result * speedOverride->getFloat ();
    };
}

/**
 * A velocity along `forward`, swung about `right` by an angle that follows 1-D noise over the
 * system's running time: particles emitted close together in time leave in similar directions,
 * which makes a wavering stream. The phase spread (scaled by the audio response when one is set)
 * decides how far apart in the noise two particles born at once can be.
 */
InitializerFunc CParticle::createTurbulentVelocityRandomInitializer (const TurbulentVelocityRandomInitializer& init) {
    DynamicValue* speedMin = init.speedMin->value.get ();
    DynamicValue* speedMax = init.speedMax->value.get ();
    DynamicValue* offsetVal = init.offset->value.get ();
    DynamicValue* scaleVal = init.scale->value.get ();
    DynamicValue* forwardVal = init.forward->value.get ();
    DynamicValue* timeScaleVal = init.timeScale->value.get ();
    DynamicValue* phaseMinVal = init.phaseMin->value.get ();
    DynamicValue* phaseMaxVal = init.phaseMax->value.get ();
    DynamicValue* rightVal = init.right->value.get ();
    DynamicValue* speedOverride = m_particle.instanceOverride.speed->value.get ();
    const nlohmann::json* source = &init.source;

    return [this, speedMin, speedMax, offsetVal, scaleVal, forwardVal, timeScaleVal, phaseMinVal, phaseMaxVal, rightVal,
	    speedOverride, source] (ParticleInstance& p) {
	float phaseRange = phaseMaxVal->getFloat () - phaseMinVal->getFloat ();
	phaseRange *= this->audioFactor (*source);
	const float u1 = WallpaperEngine::Maths::randomUnit (m_rng);
	const float t
	    = (u1 * phaseRange + phaseMinVal->getFloat () + static_cast<float> (m_time)) * timeScaleVal->getFloat ();
	const float angle = noise1 (t) * glm::pi<float> () * scaleVal->getFloat () + offsetVal->getFloat ();

	glm::vec3 right = rightVal->getVec3 ();
	right = glm::length (right) > 0.0001f ? glm::normalize (right) : glm::vec3 (0.0f, 0.0f, 1.0f);
	const glm::vec3 direction = glm::mat3 (glm::rotate (glm::mat4 (1.0f), angle, right)) * forwardVal->getVec3 ();

	const float speed
	    = glm::mix (speedMin->getFloat (), speedMax->getFloat (), WallpaperEngine::Maths::randomUnit (m_rng));
	p.velocity += flipY (direction * speed * speedOverride->getFloat ());
    };
}

/**
 * Places each particle around a control point at the next angle of a sequence, keeping its
 * distance from the point and along the axis, and gives it a speed out from the axis, around it
 * and along it. The sequence steps by 1/count per particle over `bounds` (in turns) and repeats
 * or runs back and forth (`limitbehavior`).
 */
InitializerFunc
CParticle::createMapSequenceAroundControlPointInitializer (const MapSequenceAroundControlPointInitializer& init) {
    DynamicValue* controlPointValue = init.controlPoint->value.get ();
    DynamicValue* countValue = init.count->value.get ();
    DynamicValue* speedMinValue = init.speedMin->value.get ();
    DynamicValue* speedMaxValue = init.speedMax->value.get ();
    DynamicValue* speedOverride = m_particle.instanceOverride.speed->value.get ();

    glm::vec2 bounds (0.0f, 1.0f);
    glm::vec3 axis (0.0f, 0.0f, 1.0f);
    bool mirror = false;
    try {
	if (const auto it = init.source.find ("bounds"); it != init.source.end () && it->is_string ()) {
	    std::istringstream text (it->get<std::string> ());
	    text >> bounds.x >> bounds.y;
	}
	if (const auto it = init.source.find ("axis"); it != init.source.end () && it->is_string ()) {
	    std::istringstream text (it->get<std::string> ());
	    text >> axis.x >> axis.y >> axis.z;
	}
	if (const auto it = init.source.find ("limitbehavior"); it != init.source.end () && it->is_string ()) {
	    mirror = it->get<std::string> () != "repeat";
	}
    } catch (...) { }
    axis = glm::length (axis) > 0.0001f ? glm::normalize (axis) : glm::vec3 (0.0f, 0.0f, 1.0f);
    glm::vec3 first, second;
    around (axis, first, second);

    float phase = 0.0f;
    float step = 0.0f;
    bool started = false;

    return [=, this] (ParticleInstance& p) mutable {
	const int count = std::max (1, static_cast<int> (countValue->getFloat ()));
	if (!started) {
	    step = 1.0f / static_cast<float> (count);
	    started = true;
	}
	const int index = static_cast<int> (controlPointValue->getFloat ());
	glm::vec3 centre (0.0f);
	if (index >= 0 && index < static_cast<int> (m_controlPoints.size ())) {
	    centre = flipY (m_controlPoints[index].position);
	}

	// in the engine's own space (y up)
	const glm::vec3 position = flipY (p.position) - centre;
	const float along = glm::dot (position, axis);
	const float radius = glm::length (position - along * axis);
	const float theta = (phase * (bounds.y - bounds.x) + bounds.x) * glm::two_pi<float> ();
	const glm::vec3 outward = std::cos (theta) * first + std::sin (theta) * second;
	const glm::vec3 sideways = -std::sin (theta) * first + std::cos (theta) * second;
	p.position = flipY (centre + along * axis + radius * outward);

	// speeds: x around the axis, y out from it, z along it (drawn z, x, y)
	const glm::vec3 low = speedMinValue->getVec3 ();
	const glm::vec3 high = speedMaxValue->getVec3 ();
	const float u1 = WallpaperEngine::Maths::randomUnit (m_rng);
	const float u2 = WallpaperEngine::Maths::randomUnit (m_rng);
	const float u3 = WallpaperEngine::Maths::randomUnit (m_rng);
	const glm::vec3 velocity = outward * glm::mix (low.y, high.y, u3) + sideways * glm::mix (low.x, high.x, u2)
	    + axis * glm::mix (low.z, high.z, u1);
	p.velocity += flipY (velocity * speedOverride->getFloat ());

	phase += step;
	if (!mirror) {
	    if (phase > 1.0f) {
		phase = std::fmod (phase, 1.0f);
	    }
	} else if (phase > 1.0f) {
	    step = -step;
	    phase = 1.0f - (phase - 1.0f);
	} else if (phase < 0.0f) {
	    step = -step;
	    phase = -phase;
	}
    };
}

// ========== OPERATORS ==========

void CParticle::setupPass () {
    if (!m_particle.material || !m_particle.material->material || m_particle.material->material->passes.empty ()) {
	sLog.error ("No valid material for particle ", m_particle.name);
	return;
    }

    const auto& firstPass = **m_particle.material->material->passes.begin ();

    // Build override with particle-specific combos
    m_passOverride = std::make_unique<ImageEffectPassOverride> ();
    m_passOverride->combos["THICKFORMAT"] = 1;
    if (m_useRopeRenderer) {
	m_passOverride->shaderOverride = "genericropeparticle";
    }
    if (m_spritesheetFrames > 0) {
	m_passOverride->combos["SPRITESHEET"] = 1;
	// frames blend into each other unless every particle keeps one frame
	if (m_particle.animationMode != "randomframe" && (m_particle.flags & 2) == 0) {
	    m_passOverride->combos["SPRITESHEETBLEND"] = 1;
	}
    }
    if (m_useTrailRenderer) {
	m_passOverride->combos["TRAILRENDERER"] = 1;
    }

    // Force texture 0 to use the input (particle texture) rather than the shader's
    // default "util/white" annotation, which would override it in setupRenderTexture()
    m_passBinds = { { 0, "previous" } };

    // Check if material uses REFRACT combo
    auto refractIt = firstPass.combos.find ("REFRACT");
    m_hasRefract = refractIt != firstPass.combos.end () && refractIt->second != 0;

    // Create the FBO provider for CPass
    m_passFBOProvider = std::make_shared<FBOProvider> (this);

    // For REFRACT: create a copy FBO that shadows _rt_FullFrameBuffer.
    // The REFRACT shader reads g_Texture3 (= _rt_FullFrameBuffer) while we render TO the scene FBO.
    // Reading from the same FBO being rendered to is undefined behavior in OpenGL, causing
    // black reads on NVIDIA. By placing a copy FBO with the same name in our FBOProvider,
    // CPass resolves g_Texture3 to the copy instead. We blit the scene content before each render.
    if (m_hasRefract) {
	auto sceneFBO = getScene ().getFBO ();
	float w = static_cast<float> (sceneFBO->getRealWidth ());
	float h = static_cast<float> (sceneFBO->getRealHeight ());
	m_refractFBO = m_passFBOProvider->create (
	    "_rt_FullFrameBuffer", TextureFormat_ARGB8888, TextureFlags_ClampUVs, 1.0f, { w, h }, { w, h }
	);
	getScene ().followSceneSize (m_refractFBO);
    }

    // Create CPass with the WP particle shader
    m_pass = new Effects::CPass (*this, m_passFBOProvider, firstPass, *m_passOverride, m_passBinds, std::nullopt);

    // Set destination to scene FBO and input to particle texture
    m_pass->setDestination (getScene ().getFBO ());
    m_pass->setInput (getTexture ());

    // Set matrix pointers - CPass will dereference these each frame
    m_pass->setModelViewProjectionMatrix (&m_mvpMatrix);
    m_pass->setModelViewProjectionMatrixInverse (&m_mvpMatrixInverse);
    m_pass->setModelMatrix (&m_modelMatrix);
    m_pass->setViewProjectionMatrix (&m_viewProjectionMatrix);

    // Create OpenGL buffers
    GLint prevVAO = 0;
    glGetIntegerv (GL_VERTEX_ARRAY_BINDING, &prevVAO);

    glGenVertexArrays (1, &m_vao);
    glGenBuffers (1, &m_vbo);
    glGenBuffers (1, &m_ebo);

    glBindVertexArray (m_vao);
    glBindBuffer (GL_ARRAY_BUFFER, m_vbo);
    glBindBuffer (GL_ELEMENT_ARRAY_BUFFER, m_ebo);

    const GLuint program = m_pass->getProgramID ();

    if (m_useRopeRenderer) {
	// Rope vertex layout: 7 attributes, 26 floats/vertex, stride=104 bytes
	// a_PositionVec4(4) + a_TexCoordVec4(4) + a_TexCoordVec4C1(4) + a_TexCoordVec4C2(4)
	// + a_TexCoordVec4C3(4) + a_TexCoordC4(2) + a_Color(4) = 26
	const GLsizei stride = sizeof (float) * ROPE_FLOATS_PER_VERTEX;

	const GLint loc0 = glGetAttribLocation (program, "a_PositionVec4");
	const GLint loc1 = glGetAttribLocation (program, "a_TexCoordVec4");
	const GLint loc2 = glGetAttribLocation (program, "a_TexCoordVec4C1");
	const GLint loc3 = glGetAttribLocation (program, "a_TexCoordVec4C2");
	const GLint loc4 = glGetAttribLocation (program, "a_TexCoordVec4C3");
	const GLint loc5 = glGetAttribLocation (program, "a_TexCoordC4");
	const GLint loc6 = glGetAttribLocation (program, "a_Color");

	if (loc0 >= 0) {
	    glEnableVertexAttribArray (loc0);
	    glVertexAttribPointer (loc0, 4, GL_FLOAT, GL_FALSE, stride, (void*)(sizeof (float) * 0));
	}
	if (loc1 >= 0) {
	    glEnableVertexAttribArray (loc1);
	    glVertexAttribPointer (loc1, 4, GL_FLOAT, GL_FALSE, stride, (void*)(sizeof (float) * 4));
	}
	if (loc2 >= 0) {
	    glEnableVertexAttribArray (loc2);
	    glVertexAttribPointer (loc2, 4, GL_FLOAT, GL_FALSE, stride, (void*)(sizeof (float) * 8));
	}
	if (loc3 >= 0) {
	    glEnableVertexAttribArray (loc3);
	    glVertexAttribPointer (loc3, 4, GL_FLOAT, GL_FALSE, stride, (void*)(sizeof (float) * 12));
	}
	if (loc4 >= 0) {
	    glEnableVertexAttribArray (loc4);
	    glVertexAttribPointer (loc4, 4, GL_FLOAT, GL_FALSE, stride, (void*)(sizeof (float) * 16));
	}
	if (loc5 >= 0) {
	    glEnableVertexAttribArray (loc5);
	    glVertexAttribPointer (loc5, 2, GL_FLOAT, GL_FALSE, stride, (void*)(sizeof (float) * 20));
	}
	if (loc6 >= 0) {
	    glEnableVertexAttribArray (loc6);
	    glVertexAttribPointer (loc6, 4, GL_FLOAT, GL_FALSE, stride, (void*)(sizeof (float) * 22));
	}
    } else {
	// Sprite vertex layout: 5 attributes, 17 floats/vertex, stride=68 bytes
	// a_Position(3) + a_TexCoordVec4(4) + a_Color(4) + a_TexCoordVec4C1(4) + a_TexCoordC2(2) = 17
	const GLsizei stride = sizeof (float) * SPRITE_FLOATS_PER_VERTEX;

	const GLint loc0 = glGetAttribLocation (program, "a_Position");
	const GLint loc1 = glGetAttribLocation (program, "a_TexCoordVec4");
	const GLint loc2 = glGetAttribLocation (program, "a_Color");
	const GLint loc3 = glGetAttribLocation (program, "a_TexCoordVec4C1");
	const GLint loc4 = glGetAttribLocation (program, "a_TexCoordC2");

	if (loc0 >= 0) {
	    glEnableVertexAttribArray (loc0);
	    glVertexAttribPointer (loc0, 3, GL_FLOAT, GL_FALSE, stride, (void*)(sizeof (float) * 0));
	}
	if (loc1 >= 0) {
	    glEnableVertexAttribArray (loc1);
	    glVertexAttribPointer (loc1, 4, GL_FLOAT, GL_FALSE, stride, (void*)(sizeof (float) * 3));
	}
	if (loc2 >= 0) {
	    glEnableVertexAttribArray (loc2);
	    glVertexAttribPointer (loc2, 4, GL_FLOAT, GL_FALSE, stride, (void*)(sizeof (float) * 7));
	}
	if (loc3 >= 0) {
	    glEnableVertexAttribArray (loc3);
	    glVertexAttribPointer (loc3, 4, GL_FLOAT, GL_FALSE, stride, (void*)(sizeof (float) * 11));
	}
	if (loc4 >= 0) {
	    glEnableVertexAttribArray (loc4);
	    glVertexAttribPointer (loc4, 2, GL_FLOAT, GL_FALSE, stride, (void*)(sizeof (float) * 15));
	}
    }

    glBindVertexArray (prevVAO);

    setupGeometryCallbacks ();
    setupParticleUniforms ();
}

void CParticle::setupGeometryCallbacks () {
    m_pass->setGeometryCallback (
	// Setup attribs: save current VAO, bind particle VAO
	[this] () {
	    glGetIntegerv (GL_VERTEX_ARRAY_BINDING, &m_prevVAO);
	    glBindVertexArray (m_vao);
	},
	// Draw geometry: indexed rendering
	[this] () { glDrawElements (GL_TRIANGLES, m_activeIndexCount, GL_UNSIGNED_INT, nullptr); },
	// Cleanup: restore previous VAO
	[this] () { glBindVertexArray (m_prevVAO); }
    );
}

void CParticle::setupParticleUniforms () {
    // Add particle-specific uniforms from common_particles.h that CPass doesn't provide
    // These are pointer-based: CPass reads the current value each frame
    m_pass->addUniform ("g_ModelMatrixInverse", &m_modelMatrixInverse);
    m_pass->addUniform ("g_OrientationUp", &m_orientationUp);
    m_pass->addUniform ("g_OrientationRight", &m_orientationRight);
    m_pass->addUniform ("g_OrientationForward", &m_orientationForward);
    m_pass->addUniform ("g_ViewUp", &m_viewUp);
    m_pass->addUniform ("g_ViewRight", &m_viewRight);
    m_pass->addUniform ("g_EyePosition", &m_eyePosition);
    m_pass->addUniform ("g_RenderVar0", &m_renderVar0);
    m_pass->addUniform ("g_RenderVar1", &m_renderVar1);

    // REFRACT: set g_RefractAmount (shader default 0.05, may not be applied by CPass's parameter system)
    if (m_hasRefract) {
	m_pass->addUniform ("g_RefractAmount", &m_refractAmount);
    }
}

void CParticle::updateMatrices () {
    // The layer's world matrix (its own transform inside its parents') taken into the draw space.
    // Particles are simulated with y down, hence the flip on their side of the matrix.
    m_modelMatrix = getScene ().getSceneToDraw (m_particle) * getScene ().getWorldMatrix (m_particle);
    m_modelMatrix = glm::scale (m_modelMatrix, glm::vec3 (1.0f, -1.0f, 1.0f));
    m_modelMatrixInverse = glm::inverse (m_modelMatrix);

    this->updateParticleViewProjection ();
    m_mvpMatrix = m_viewProjectionMatrix * m_modelMatrix;
    m_mvpMatrixInverse = glm::inverse (m_mvpMatrix);

    m_orientationUp = glm::vec3 (0.0f, 1.0f, 0.0f);
    m_orientationRight = glm::vec3 (1.0f, 0.0f, 0.0f);
    m_orientationForward = glm::vec3 (0.0f, 0.0f, 1.0f);
    m_viewUp = glm::vec3 (0.0f, 1.0f, 0.0f);
    m_viewRight = glm::vec3 (1.0f, 0.0f, 0.0f);

    if (getScene ().isPerspective () && (m_particle.flags & 4) == 0) {
	// in a 3D scene sprites face the camera wherever it is: its axes, in the layer's own space
	const auto& camera = getScene ().getCamera ();
	const glm::mat3 toLocal (m_modelMatrixInverse);
	m_orientationRight = glm::normalize (toLocal * *camera.getViewRight ());
	m_orientationUp = glm::normalize (toLocal * *camera.getViewUp ());
	m_orientationForward = glm::normalize (toLocal * -*camera.getViewForward ());
	m_viewRight = *camera.getViewRight ();
	m_viewUp = *camera.getViewUp ();
	m_eyePosition = *camera.getEyePosition ();
    }

    this->updateParticleRenderVars ();
}

void CParticle::updateParticleViewProjection () {
    if ((m_particle.flags & 4) != 0) {
	// Perspective particles use a dedicated perspective projection
	float width = getScene ().getCamera ().getWidth ();
	float height = getScene ().getCamera ().getHeight ();
	float aspect = width / height;
	float fov = glm::radians (getScene ().getCamera ().getFov ());
	float nearz = getScene ().getCamera ().getNearZ ();
	float farz = getScene ().getCamera ().getFarZ ();

	glm::mat4 perspectiveProj = glm::perspective (fov, aspect, nearz, farz);
	glm::mat4 perspectiveView
	    = glm::lookAt (glm::vec3 (0.0f, 0.0f, 1000.0f), glm::vec3 (0.0f, 0.0f, 0.0f), glm::vec3 (0.0f, 1.0f, 0.0f));

	m_viewProjectionMatrix = perspectiveProj * perspectiveView;
	m_eyePosition = glm::vec3 (0.0f, 0.0f, 1000.0f);
    } else {
	// Orthographic projection from scene camera
	m_viewProjectionMatrix = getScene ().getCamera ().getProjection () * getScene ().getCamera ().getLookAt ();
	// For 2D/orthographic scenes the camera eye is at (0,0,0). The shader's
	// ComputeParticleTrailTangents uses cross(eyeDirection, velocity) to
	// compute the trail ribbon width. With eye at z=0 and particles at z=0,
	// eyeDirection is purely in XY — the cross product yields a Z-only vector
	// that is invisible under orthographic projection. Place the eye at z=1000
	// so the cross product produces a visible XY perpendicular direction.
	m_eyePosition = glm::vec3 (0.0f, 0.0f, 1000.0f);
    }
}

void CParticle::updateParticleRenderVars () {
    m_renderVar0 = glm::vec4 (m_trailLength, m_trailMaxLength, m_trailMinLength, 0.0f);

    if (m_spritesheetFrames > 0 && m_spritesheetCols > 0 && m_spritesheetRows > 0) {
	float frameWidth = 1.0f / static_cast<float> (m_spritesheetCols);
	float frameHeight = 1.0f / static_cast<float> (m_spritesheetRows);
	float textureRatio = 1.0f;
	if (const auto texture = getTexture ()) {
	    // Use atlas dimensions (from resolution vec4) for textureRatio, NOT getRealWidth/Height
	    // which returns per-frame dimensions for animated textures. The shader needs the
	    // per-frame pixel aspect ratio: (atlasH * frameHeight) / (atlasW * frameWidth).
	    const glm::vec4* res = texture->getResolution ();
	    float w = res->x; // atlas/GL texture width
	    float h = res->y; // atlas/GL texture height
	    if (w > 0.0f) {
		textureRatio = (h * frameHeight) / (w * frameWidth);
	    }
	}
	m_renderVar1 = glm::vec4 (frameWidth, frameHeight, static_cast<float> (m_spritesheetFrames), textureRatio);
    } else {
	// No spritesheet - texture ratio is height/width
	float textureRatio = 1.0f;
	if (const auto texture = getTexture ()) {
	    float w = static_cast<float> (texture->getRealWidth ());
	    float h = static_cast<float> (texture->getRealHeight ());
	    if (w > 0.0f) {
		textureRatio = h / w;
	    }
	}
	m_renderVar1 = glm::vec4 (0.0f, 0.0f, 0.0f, textureRatio);
    }
}

void CParticle::renderSprites () {
    if (m_particleCount == 0 || m_pass == nullptr) {
	return;
    }

    // Count alive particles
    uint32_t aliveCount = 0;
    for (uint32_t i = 0; i < m_particleCount; i++) {
	if (m_particles[i].alive) {
	    aliveCount++;
	}
    }

    if (aliveCount == 0) {
	return;
    }

    // Build vertex data in WP shader layout:
    // a_Position(3) + a_TexCoordVec4(uv.x, uv.y, rotZ, size)(4) + a_Color(4)
    //   + a_TexCoordVec4C1(vel.x, vel.y, vel.z, lifetime)(4) + a_TexCoordC2(rotX, rotY)(2) = 17 floats
    uint32_t vertexIndex = 0;
    uint32_t indexOffset = 0;

    for (uint32_t i = 0; i < m_particleCount; i++) {
	const auto& p = m_particles[i];
	if (!p.alive) {
	    continue;
	}

	// Skip particles with invalid values
	if (!std::isfinite (p.position.x) || !std::isfinite (p.position.y) || !std::isfinite (p.position.z)
	    || !std::isfinite (p.size) || p.size <= 0.0f || p.size > 10000.0f) {
	    continue;
	}

	// Compute the lifetime value for the WP shader's ComputeSpriteFrame.
	// The shader computes: floor(frac(lifetime) * numFrames) to get current frame,
	// and frac(lifetime * numFrames) for the blend factor between frames.
	// We encode the CPU-computed p.frame (which accounts for sequenceMultiplier
	// and animation mode) into the lifetime value the shader expects.
	float lifetime = p.getLifetimePos ();

	if (m_spritesheetFrames > 0 && p.frame >= 0.0f) {
	    if (m_particle.animationMode == "randomframe") {
		// Center within the frame to avoid floating-point edge cases
		lifetime = (p.frame + 0.5f) / static_cast<float> (m_spritesheetFrames);
	    } else {
		// Encode frame index + fractional blend: shader reconstructs via
		// floor(lifetime * numFrames) = current frame,
		// frac(lifetime * numFrames) = blend toward next frame
		lifetime = p.frame / static_cast<float> (m_spritesheetFrames);
	    }
	}

	auto addVertex = [&] (float u, float v) {
	    const uint32_t base = vertexIndex * SPRITE_FLOATS_PER_VERTEX;
	    // a_Position (vec3)
	    m_vertices[base + 0] = p.position.x;
	    m_vertices[base + 1] = p.position.y;
	    m_vertices[base + 2] = p.position.z;
	    // a_TexCoordVec4 (vec4: uv.x, uv.y, rotZ, size)
	    m_vertices[base + 3] = u;
	    m_vertices[base + 4] = v;
	    m_vertices[base + 5] = p.rotation.z;
	    m_vertices[base + 6] = p.size;
	    // a_Color (vec4: r, g, b, a)
	    m_vertices[base + 7] = p.color.r;
	    m_vertices[base + 8] = p.color.g;
	    m_vertices[base + 9] = p.color.b;
	    m_vertices[base + 10] = p.alpha;
	    // a_TexCoordVec4C1 (vec4: vel.x, vel.y, vel.z, lifetime)
	    m_vertices[base + 11] = p.velocity.x;
	    m_vertices[base + 12] = p.velocity.y;
	    m_vertices[base + 13] = p.velocity.z;
	    m_vertices[base + 14] = lifetime;
	    // a_TexCoordC2 (vec2: rotX, rotY)
	    m_vertices[base + 15] = p.rotation.x;
	    m_vertices[base + 16] = p.rotation.y;
	    vertexIndex++;
	};

	// 4 vertices for quad corners
	uint32_t baseVertex = vertexIndex;
	addVertex (0.0f, 1.0f); // 0: Bottom-left
	addVertex (1.0f, 1.0f); // 1: Bottom-right
	addVertex (1.0f, 0.0f); // 2: Top-right
	addVertex (0.0f, 0.0f); // 3: Top-left

	// 6 indices forming 2 triangles
	m_indices[indexOffset++] = baseVertex + 0;
	m_indices[indexOffset++] = baseVertex + 1;
	m_indices[indexOffset++] = baseVertex + 2;
	m_indices[indexOffset++] = baseVertex + 2;
	m_indices[indexOffset++] = baseVertex + 3;
	m_indices[indexOffset++] = baseVertex + 0;
    }

    m_activeIndexCount = static_cast<GLsizei> (indexOffset);
    if (m_activeIndexCount == 0) {
	return;
    }

#if !NDEBUG
    std::string str = "Particles ";
    str += this->getParticle ().name + " (" + std::to_string (this->getId ()) + ", " + this->getParticle ().particleFile
	+ ")";
    glPushDebugGroup (GL_DEBUG_SOURCE_APPLICATION, 0, -1, str.c_str ());
#endif

    // Upload vertex and index data
    glBindBuffer (GL_ARRAY_BUFFER, m_vbo);
    glBufferData (
	GL_ARRAY_BUFFER, static_cast<GLsizeiptr> (vertexIndex * SPRITE_FLOATS_PER_VERTEX * sizeof (float)),
	m_vertices.data (), GL_DYNAMIC_DRAW
    );

    glBindBuffer (GL_ELEMENT_ARRAY_BUFFER, m_ebo);
    glBufferData (
	GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr> (indexOffset * sizeof (uint32_t)), m_indices.data (),
	GL_DYNAMIC_DRAW
    );

    // Update matrices and uniform data
    updateMatrices ();

    // For REFRACT: blit current scene content into the copy FBO before rendering.
    // This gives the shader a snapshot of what's behind the particles for refraction,
    // without a feedback loop (rendering to scene FBO while reading from copy FBO).
    if (m_hasRefract && m_refractFBO) {
	auto sceneFBO = getScene ().getFBO ();
	GLint w = static_cast<GLint> (sceneFBO->getRealWidth ());
	GLint h = static_cast<GLint> (sceneFBO->getRealHeight ());
	glBindFramebuffer (GL_READ_FRAMEBUFFER, sceneFBO->getFramebuffer ());
	glBindFramebuffer (GL_DRAW_FRAMEBUFFER, m_refractFBO->getFramebuffer ());
	glBlitFramebuffer (0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    }

    // The shader's ComputeParticleTrailTangents produces a right vector with a Z component
    // (from cross(eyeDirection, velocity) where eyeDirection has XY offset from model transform).
    // For 2D/ortho particles at z≈0, the ortho near plane sits at ndc.z=-1 — any Z offset from
    // the right vector pushes vertices past the near plane, causing half the quad to be clipped.
    // GL_DEPTH_CLAMP prevents near/far clipping by clamping depth instead.
    glEnable (GL_DEPTH_CLAMP);

    // CPass::render() handles: FBO binding, texture setup, uniforms, blending, draw call, cleanup
    m_pass->render ();

    glDisable (GL_DEPTH_CLAMP);

#if !NDEBUG
    glPopDebugGroup ();
#endif
}

void CParticle::renderRope () {
    if (m_liveCount == 0 || m_pass == nullptr) {
	return;
    }

    struct RopePoint {
	glm::vec3 position;
	float size;
	glm::vec3 color;
	float alpha;
    };
    // `rope` joins the particles in the order they were emitted (slots are reused, so not in
    // slot order); `ropetrail` draws a trail behind every particle from its past positions.
    std::vector<std::vector<RopePoint>> chains;
    if (m_useTrailRenderer) {
	const auto& renderer = m_particle.renderers[0];
	for (uint32_t i = 0; i < m_particleCount; i++) {
	    const auto& p = m_particles[i];
	    if (!p.alive || i >= m_trailHistory.size () || m_trailHistory[i].empty ()) {
		continue;
	    }
	    const auto& history = m_trailHistory[i];
	    std::vector<RopePoint> points;
	    points.push_back ({ p.position, p.size, p.color, p.alpha });
	    const auto last = static_cast<float> (history.size ());
	    for (size_t k = 0; k < history.size (); k++) {
		// towards the tail the trail can thin out and fade
		const float fade = 1.0f - static_cast<float> (k + 1) / last;
		// a point on top of the one before it would make a segment without a direction
		if (glm::distance (history[k], points.back ().position) < 1e-3f) {
		    continue;
		}
		points.push_back (
		    { history[k], renderer.fadeSize ? p.size * fade : p.size, p.color,
		      renderer.fadeAlpha ? p.alpha * fade : p.alpha }
		);
	    }
	    chains.push_back (std::move (points));
	}
    } else {
	std::vector<RopePoint> points;
	for (const ParticleInstance* p : this->emissionOrder ()) {
	    if (!points.empty () && glm::distance (p->position, points.back ().position) < 1e-3f) {
		continue;
	    }
	    points.push_back ({ p->position, p->size, p->color, p->alpha });
	}
	chains.push_back (std::move (points));
    }

    // Build vertex data with Catmull-Rom spline subdivision.
    // Each segment between consecutive particles is subdivided into m_ropeSubdivision
    // sub-segments for smooth curves instead of harsh corners at particle positions.
    //
    // Rope vertex layout (26 floats per vertex, THICKFORMAT):
    // [0-3]   a_PositionVec4:   startPos.xyz, sizeStart
    // [4-7]   a_TexCoordVec4:   endPos.xyz, trailLength
    // [8-11]  a_TexCoordVec4C1: CP0.xyz, trailPosition
    // [12-15] a_TexCoordVec4C2: CP1.xyz, sizeEnd
    // [16-19] a_TexCoordVec4C3: colorEnd.rgba
    // [20-21] a_TexCoordC4:     uvs.xy
    // [22-25] a_Color:          colorStart.rgba

    uint32_t vertexIndex = 0;
    uint32_t indexOffset = 0;
    for (const auto& points : chains) {
	const auto aliveCount = static_cast<uint32_t> (points.size ());
	if (aliveCount < 2) {
	    continue;
	}
	std::vector<const RopePoint*> chain;
	chain.reserve (points.size ());
	for (const auto& point : points) {
	    chain.push_back (&point);
	}
	// room for this chain
	{
	    const size_t quads = static_cast<size_t> (aliveCount - 1) * std::max (1, m_ropeSubdivision);
	    const size_t vertices = (static_cast<size_t> (vertexIndex) + quads * 4) * ROPE_FLOATS_PER_VERTEX;
	    if (m_vertices.size () < vertices) {
		m_vertices.resize (vertices);
	    }
	    if (m_indices.size () < indexOffset + quads * 6) {
		m_indices.resize (indexOffset + quads * 6);
	    }
	}

	const uint32_t numSegments = aliveCount - 1;
	const int subdivision = std::max (1, m_ropeSubdivision);

	// Catmull-Rom spline evaluation
	auto catmullRom = [] (const glm::vec3& p0, const glm::vec3& p1, const glm::vec3& p2, const glm::vec3& p3,
			      float t) -> glm::vec3 {
	    float t2 = t * t, t3 = t2 * t;
	    return 0.5f
		* ((2.0f * p1) + (-p0 + p2) * t + (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t2
		   + (-p0 + 3.0f * p1 - 3.0f * p2 + p3) * t3);
	};

	// First pass: evaluate spline to get all interpolated points
	const uint32_t totalPoints = numSegments * subdivision + 1;
	// Store position, size, color (rgba) per point = 3 + 1 + 4 = 8 floats
	std::vector<glm::vec3> splinePositions (totalPoints);
	std::vector<float> splineSizes (totalPoints);
	std::vector<glm::vec4> splineColors (totalPoints); // rgba

	for (uint32_t i = 0; i < numSegments; i++) {
	    const auto& p1 = (*chain[i]);
	    const auto& p2 = (*chain[i + 1]);
	    const auto& p0 = (i > 0) ? (*chain[i - 1]) : p1;
	    const auto& p3 = (i + 2 < aliveCount) ? (*chain[i + 2]) : p2;

	    for (int k = 0; k < subdivision; k++) {
		float t = static_cast<float> (k) / static_cast<float> (subdivision);
		uint32_t idx = i * subdivision + k;

		splinePositions[idx] = catmullRom (p0.position, p1.position, p2.position, p3.position, t);
		splineSizes[idx] = glm::mix (p1.size, p2.size, t);
		splineColors[idx] = glm::mix (glm::vec4 (p1.color, p1.alpha), glm::vec4 (p2.color, p2.alpha), t);
	    }
	}
	// Last point is the final particle
	{
	    const auto& pLast = (*chain[aliveCount - 1]);
	    splinePositions[totalPoints - 1] = pLast.position;
	    splineSizes[totalPoints - 1] = pLast.size;
	    splineColors[totalPoints - 1] = glm::vec4 (pLast.color, pLast.alpha);
	}

	// Second pass: build quads from consecutive spline points.
	// The shader computes UV.v from trailPosition / (trailLength - 1), consuming
	// 1/(trailLength-1) of UV space per quad. Express trailLength and trailPosition
	// in sub-segment units so each sub-segment quad gets the correct UV slice.
	// UV scale divides the effective length, making UVs exceed [0,1] → texture repeats.
	const uint32_t totalSubSegments = totalPoints - 1;
	const float uvScale = (m_ropeUVScale > 0.0f) ? m_ropeUVScale : 1.0f;
	const float trailLength = static_cast<float> (totalSubSegments) / uvScale + 1.0f;
	const float usableLength = trailLength - 1.0f;

	// UV smoothing: distribute UV proportional to arc length instead of uniform index.
	// Per wiki: only when all particle lifetimes match and scrolling is disabled.
	const bool useSmoothing = m_ropeUVSmoothing && m_uniformLifetimes && !m_ropeUVScrolling;
	std::vector<float> cumulativeArcLength;
	float totalArcLength = 0.0f;

	if (useSmoothing) {
	    cumulativeArcLength.resize (totalPoints, 0.0f);
	    for (uint32_t i = 1; i < totalPoints; i++) {
		totalArcLength += glm::distance (splinePositions[i], splinePositions[i - 1]);
		cumulativeArcLength[i] = totalArcLength;
	    }
	}

	// UV scrolling: shift UV along the rope over time (1 UV cycle per second)
	float scrollOffset = 0.0f;
	if (m_ropeUVScrolling && usableLength > 0.0f) {
	    scrollOffset = std::fmod (static_cast<float> (g_Time), 10000.0f) * usableLength;
	}

	for (uint32_t s = 0; s < totalSubSegments; s++) {
	    const glm::vec3& posStart = splinePositions[s];
	    const glm::vec3& posEnd = splinePositions[s + 1];
	    float sizeStart = splineSizes[s];
	    float sizeEnd = splineSizes[s + 1];
	    const glm::vec4& colorStart = splineColors[s];
	    const glm::vec4& colorEnd = splineColors[s + 1];

	    // Neighboring points for shader tangent computation (CP0/CP1)
	    const glm::vec3& posPrev = (s > 0) ? splinePositions[s - 1] : posStart;
	    const glm::vec3& posAfter = (s + 2 < totalPoints) ? splinePositions[s + 2] : posEnd;

	    // Compute trailPosition for UV mapping
	    float trailPosition;
	    if (useSmoothing && totalArcLength > 0.0f) {
		// Arc-length parameterization: map cumulative distance to sub-segment space
		trailPosition = cumulativeArcLength[s] / totalArcLength * static_cast<float> (totalSubSegments);
	    } else {
		trailPosition = static_cast<float> (s);
	    }
	    trailPosition += scrollOffset;

	    auto addRopeVertex = [&] (float uvX, float uvY) {
		const uint32_t base = vertexIndex * ROPE_FLOATS_PER_VERTEX;

		// a_PositionVec4: startPos.xyz, sizeStart
		m_vertices[base + 0] = posStart.x;
		m_vertices[base + 1] = posStart.y;
		m_vertices[base + 2] = posStart.z;
		m_vertices[base + 3] = sizeStart;

		// a_TexCoordVec4: endPos.xyz, trailLength
		m_vertices[base + 4] = posEnd.x;
		m_vertices[base + 5] = posEnd.y;
		m_vertices[base + 6] = posEnd.z;
		m_vertices[base + 7] = trailLength;

		// a_TexCoordVec4C1: CP0.xyz (neighbor before start), trailPosition
		m_vertices[base + 8] = posPrev.x;
		m_vertices[base + 9] = posPrev.y;
		m_vertices[base + 10] = posPrev.z;
		m_vertices[base + 11] = trailPosition;

		// a_TexCoordVec4C2: CP1.xyz (neighbor after end), sizeEnd
		m_vertices[base + 12] = posAfter.x;
		m_vertices[base + 13] = posAfter.y;
		m_vertices[base + 14] = posAfter.z;
		m_vertices[base + 15] = sizeEnd;

		// a_TexCoordVec4C3: colorEnd.rgba
		m_vertices[base + 16] = colorEnd.r;
		m_vertices[base + 17] = colorEnd.g;
		m_vertices[base + 18] = colorEnd.b;
		m_vertices[base + 19] = colorEnd.a;

		// a_TexCoordC4: uvs.xy
		m_vertices[base + 20] = uvX;
		m_vertices[base + 21] = uvY;

		// a_Color: colorStart.rgba
		m_vertices[base + 22] = colorStart.r;
		m_vertices[base + 23] = colorStart.g;
		m_vertices[base + 24] = colorStart.b;
		m_vertices[base + 25] = colorStart.a;

		vertexIndex++;
	    };

	    // Quad: 4 vertices (left/right at start/end of segment)
	    uint32_t baseVertex = vertexIndex;
	    addRopeVertex (0.0f, 0.0f); // left at start
	    addRopeVertex (1.0f, 0.0f); // right at start
	    addRopeVertex (1.0f, 1.0f); // right at end
	    addRopeVertex (0.0f, 1.0f); // left at end

	    // 2 triangles
	    m_indices[indexOffset++] = baseVertex + 0;
	    m_indices[indexOffset++] = baseVertex + 1;
	    m_indices[indexOffset++] = baseVertex + 2;
	    m_indices[indexOffset++] = baseVertex + 2;
	    m_indices[indexOffset++] = baseVertex + 3;
	    m_indices[indexOffset++] = baseVertex + 0;
	}
    }

    m_activeIndexCount = static_cast<GLsizei> (indexOffset);
    if (m_activeIndexCount == 0) {
	return;
    }

#if !NDEBUG
    std::string str = "Rope particles ";
    str += this->getParticle ().name + " (" + std::to_string (this->getId ()) + ", " + this->getParticle ().particleFile
	+ ")";
    glPushDebugGroup (GL_DEBUG_SOURCE_APPLICATION, 0, -1, str.c_str ());
#endif

    // Upload vertex and index data
    glBindBuffer (GL_ARRAY_BUFFER, m_vbo);
    glBufferData (
	GL_ARRAY_BUFFER, static_cast<GLsizeiptr> (vertexIndex * ROPE_FLOATS_PER_VERTEX * sizeof (float)),
	m_vertices.data (), GL_DYNAMIC_DRAW
    );

    glBindBuffer (GL_ELEMENT_ARRAY_BUFFER, m_ebo);
    glBufferData (
	GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr> (indexOffset * sizeof (uint32_t)), m_indices.data (),
	GL_DYNAMIC_DRAW
    );

    // Update matrices and uniform data
    updateMatrices ();

    // For REFRACT: blit current scene content into the copy FBO before rendering
    if (m_hasRefract && m_refractFBO) {
	auto sceneFBO = getScene ().getFBO ();
	GLint w = static_cast<GLint> (sceneFBO->getRealWidth ());
	GLint h = static_cast<GLint> (sceneFBO->getRealHeight ());
	glBindFramebuffer (GL_READ_FRAMEBUFFER, sceneFBO->getFramebuffer ());
	glBindFramebuffer (GL_DRAW_FRAMEBUFFER, m_refractFBO->getFramebuffer ());
	glBlitFramebuffer (0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    }

    glEnable (GL_DEPTH_CLAMP);
    m_pass->render ();
    glDisable (GL_DEPTH_CLAMP);

#if !NDEBUG
    glPopDebugGroup ();
#endif
}

bool CParticle::isOwnVisible () const { return m_particle.visible->value->getBool (); }
