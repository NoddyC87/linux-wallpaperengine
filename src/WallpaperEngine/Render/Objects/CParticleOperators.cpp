// Particle operators and the initializers read straight from JSON, following the rules decoded
// from Wallpaper Engine. The simulation keeps positions with y down (see CParticle.cpp); the
// engine's formulas are written for y up, so vectors pass through `mirror` on the way in and out
// wherever the direction of y matters.

#include "CParticle.h"

#include <algorithm>
#include <cmath>
#include <sstream>

#include <glm/gtc/constants.hpp>

#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/Maths.h"
#include "WallpaperEngine/Render/Utils/NoiseUtils.h"

using namespace WallpaperEngine::Render::Objects;
using json = nlohmann::json;

namespace {
glm::vec3 mirror (const glm::vec3& v) { return { v.x, -v.y, v.z }; }

/** A key's plain value: `{"value": x}` wrappers (user bindings) give their value */
const json* plain (const json& source, const char* key) {
    const auto found = source.find (key);
    if (found == source.end ()) {
	return nullptr;
    }
    if (found->is_object () && found->contains ("value")) {
	return &(*found)["value"];
    }
    return &*found;
}

float number (const json& source, const char* key, const float fallback) {
    const json* value = plain (source, key);
    if (value == nullptr) {
	return fallback;
    }
    if (value->is_number ()) {
	return value->get<float> ();
    }
    if (value->is_boolean ()) {
	return value->get<bool> () ? 1.0f : 0.0f;
    }
    if (value->is_string ()) {
	std::istringstream stream (value->get<std::string> ());
	float parsed = fallback;
	stream >> parsed;
	return parsed;
    }
    return fallback;
}

int integer (const json& source, const char* key, const int fallback) {
    return static_cast<int> (std::lround (number (source, key, static_cast<float> (fallback))));
}

std::string text (const json& source, const char* key, const std::string& fallback) {
    const json* value = plain (source, key);
    return value != nullptr && value->is_string () ? value->get<std::string> () : fallback;
}

/** "x y z", a single number for all three, or an array */
glm::vec3 vector (const json& source, const char* key, const glm::vec3& fallback) {
    const json* value = plain (source, key);
    if (value == nullptr) {
	return fallback;
    }
    if (value->is_number ()) {
	return glm::vec3 (value->get<float> ());
    }
    if (value->is_string ()) {
	std::istringstream stream (value->get<std::string> ());
	glm::vec3 parsed = fallback;
	if (stream >> parsed.x) {
	    if (!(stream >> parsed.y)) {
		parsed.y = parsed.z = parsed.x;
	    } else if (!(stream >> parsed.z)) {
		parsed.z = 0.0f;
	    }
	}
	return parsed;
    }
    if (value->is_array () && value->size () >= 3) {
	return { (*value)[0].get<float> (), (*value)[1].get<float> (), (*value)[2].get<float> () };
    }
    return fallback;
}

float clamp01 (const float value) { return std::clamp (value, 0.0f, 1.0f); }

float lifeFraction (const ParticleInstance& p) { return p.lifetime > 0.0f ? p.age / p.lifetime : 1.0f; }

const ControlPointData* controlPoint (const std::vector<ControlPointData>& points, const int index) {
    return index >= 0 && index < static_cast<int> (points.size ()) ? &points[index] : nullptr;
}

/** hue 0-1 (wrapping), saturation, value to RGB */
glm::vec3 hsvToRgb (const glm::vec3& hsv) {
    const auto channel = [&hsv] (const float shift) {
	const float t = hsv.x + shift;
	const float k = clamp01 (std::abs ((t - std::floor (t)) * 6.0f - 3.0f) - 1.0f);
	return hsv.z * (1.0f + hsv.y * (k - 1.0f));
    };
    return { channel (0.0f), channel (2.0f / 3.0f), channel (1.0f / 3.0f) };
}

/** A name from a list (as the JSON writes it) or its number */
int choice (const json& source, const char* key, const std::vector<const char*>& names, const int fallback) {
    const json* value = plain (source, key);
    if (value == nullptr) {
	return fallback;
    }
    if (value->is_number ()) {
	return value->get<int> ();
    }
    if (value->is_string ()) {
	const std::string name = value->get<std::string> ();
	for (size_t i = 0; i < names.size (); i++) {
	    if (name == names[i]) {
		return static_cast<int> (i);
	    }
	}
    }
    return fallback;
}

// ---- remapvalue / remapinitialvalue -------------------------------------------------------

const std::vector<const char*> kRemapValues = {
    "lifetimefraction",
    "maxlifetime",
    "size",
    "opacity",
    "speed",
    "rotation",
    "angularspeed",
    "distancetocontrolpoint",
    "positionbetweentwocontrolpoints",
    "runtime",
    "timeofday",
    "particlesystemtime",
    "layertime",
    "color",
    "position",
    "velocity",
    "controlpoint",
    "deltatocontrolpoint",
    "directiontocontrolpoint",
    "layerorigin",
};

struct Remap {
    int operation = 1;
    int input = 0;
    int output = 2;
    int inputComponent = 0;
    int outputComponent = 0;
    int transform = 0;
    int flags = 1;
    glm::vec3 inputMin { 0.0f };
    glm::vec3 inputMax { 1.0f };
    glm::vec3 outputMin { 0.0f };
    glm::vec3 outputMax { 1.0f };
    int inputPoint0 = 0;
    int inputPoint1 = 1;
    float transformScale = 2.0f;
    int octaves = 3;

    explicit Remap (const json& source, const int defaultInput) {
	operation = choice (source, "operation", { "remap", "multiply", "add", "subtract" }, 1);
	input = choice (source, "input", kRemapValues, defaultInput);
	output = choice (source, "output", kRemapValues, 2);
	const std::vector<const char*> components = { "all", "x", "y", "z", "sum", "average", "max", "min" };
	inputComponent = choice (source, "inputcomponent", components, 0);
	outputComponent = choice (source, "outputcomponent", components, 0);
	transform = choice (
	    source, "transformfunction", { "none", "sine", "square", "saw", "triangle", "simplexnoise", "fbmnoise" }, 0
	);
	flags = integer (source, "flags", 1);
	inputMin = vector (source, "inputrangemin", glm::vec3 (0.0f));
	inputMax = vector (source, "inputrangemax", glm::vec3 (1.0f));
	outputMin = vector (source, "outputrangemin", glm::vec3 (0.0f));
	outputMax = vector (source, "outputrangemax", glm::vec3 (1.0f));
	inputPoint0 = integer (source, "inputcontrolpoint0", 0);
	inputPoint1 = integer (source, "inputcontrolpoint1", 1);
	transformScale = number (source, "transforminputscale", 2.0f);
	octaves = integer (source, "transformoctaves", 3);
    }

    [[nodiscard]] float shape (const float v, const float seed) const {
	const float u = v * transformScale;
	switch (transform) {
	    case 1:
		return 0.5f * std::sin (u * glm::pi<float> () - glm::half_pi<float> ()) + 0.5f;
	    case 2:
		return (u - std::floor (u)) > 0.5f ? 1.0f : 0.0f;
	    case 3:
		return u - std::floor (u);
	    case 4:
		{
		    const float f = std::abs (u) - std::floor (std::abs (u));
		    return 1.0f - std::abs (2.0f * f - 1.0f);
		}
	    case 5:
		// the engine's seeded 2-D noise is not decoded: its 3-D noise with the seed as a coordinate
		return 0.5f * WallpaperEngine::Render::Utils::simplexNoise3 (u, 0.0f, seed * 289.0f) + 0.5f;
	    case 6:
		{
		    float total = 0.0f;
		    float weight = 0.0f;
		    float amplitude = 1.0f;
		    float frequency = 1.0f;
		    for (int octave = 0; octave < std::max (octaves, 1); octave++) {
			total += amplitude
			    * WallpaperEngine::Render::Utils::simplexNoise3 (u * frequency, 0.0f, seed * 289.0f);
			weight += amplitude;
			amplitude *= 0.5f;
			frequency *= 2.0f;
		    }
		    return 0.5f * total / weight + 0.5f;
		}
	    default:
		return v;
	}
    }

    static void combine (const int operation, float& target, const float value) {
	switch (operation) {
	    case 0:
		target = value;
		break;
	    case 1:
		target *= value;
		break;
	    case 2:
		target += value;
		break;
	    case 3:
		target -= value;
		break;
	    default:
		break;
	}
    }

    /**
     * One particle through the pipeline: read the input, pick a component, map the input range to
     * 0-1, shape it, map onto the output range and apply. `initial` writes the starting values
     * (the initializer), otherwise the current ones (the operator).
     */
    void apply (
	ParticleInstance& p, const std::vector<ControlPointData>& points, const float time, const bool initial
    ) const {
	const ControlPointData* a = controlPoint (points, inputPoint0);
	const ControlPointData* b = controlPoint (points, inputPoint1);
	const glm::vec3 position = mirror (p.position);
	const glm::vec3 pointA = a != nullptr ? mirror (a->position) : glm::vec3 (0.0f);
	const glm::vec3 pointB = b != nullptr ? mirror (b->position) : glm::vec3 (0.0f);

	glm::vec3 value (0.0f);
	bool isVector = input > 12;
	switch (input) {
	    case 0:
		value = glm::vec3 (initial ? 0.0f : lifeFraction (p));
		break;
	    case 1:
		value = glm::vec3 (p.lifetime);
		break;
	    case 2:
		value = glm::vec3 (p.size);
		break;
	    case 3:
		value = glm::vec3 (p.alpha);
		break;
	    case 4:
		value = glm::vec3 (glm::length (p.velocity));
		break;
	    case 5:
		value = glm::vec3 (p.rotation.z);
		break;
	    case 6:
		value = glm::vec3 (p.angularVelocity.z);
		break;
	    case 7:
		value = glm::vec3 (glm::length (position - pointA));
		break;
	    case 8:
		{
		    const glm::vec3 span = pointB - pointA;
		    const float length2 = glm::dot (span, span);
		    value = glm::vec3 (length2 > 0.0f ? glm::dot (position - pointA, span) / length2 : 0.0f);
		    break;
		}
	    case 9:
	    case 11:
	    case 12:
		value = glm::vec3 (time);
		break;
	    case 13:
		value = p.color;
		break;
	    case 14:
		value = position;
		break;
	    case 15:
		value = mirror (p.velocity);
		break;
	    case 16:
		value = pointA;
		break;
	    case 17:
		value = pointA - position;
		break;
	    case 18:
		{
		    const glm::vec3 delta = pointA - position;
		    const float length = glm::length (delta);
		    value = length > 0.0f ? delta / length : glm::vec3 (0.0f);
		    break;
		}
	    default:
		isVector = false;
		break;
	}
	if (isVector) {
	    switch (inputComponent) {
		case 1:
		    value = glm::vec3 (value.x);
		    break;
		case 2:
		    value = glm::vec3 (value.y);
		    break;
		case 3:
		    value = glm::vec3 (value.z);
		    break;
		case 4:
		    value = glm::vec3 (value.x + value.y + value.z);
		    break;
		case 5:
		    value = glm::vec3 ((value.x + value.y + value.z) * 0.33333334f);
		    break;
		case 6:
		    value = glm::vec3 (std::max (value.x, std::max (value.y, value.z)));
		    break;
		case 7:
		    value = glm::vec3 (std::min (value.x, std::min (value.y, value.z)));
		    break;
		default:
		    break;
	    }
	}

	for (int k = 0; k < 3; k++) {
	    const float range = inputMax[k] - inputMin[k];
	    float v = range != 0.0f ? (value[k] - inputMin[k]) / range : 0.0f;
	    if (flags & 1) {
		v = clamp01 (v);
	    }
	    v = this->shape (v, p.random + static_cast<float> (k));
	    v = v * (outputMax[k] - outputMin[k]) + outputMin[k];
	    if (flags & 2) {
		v = clamp01 (v);
	    }
	    value[k] = v;
	}

	const auto each = [this, &value] (glm::vec3& target) {
	    for (int k = 0; k < 3; k++) {
		if (outputComponent == 0 || outputComponent == k + 1) {
		    combine (operation, target[k], value[k]);
		}
	    }
	};
	switch (output) {
	    case 1:
		combine (operation, p.lifetime, value.x);
		p.lifetime = std::max (p.lifetime, 0.001f);
		break;
	    case 2:
		combine (operation, p.size, value.x);
		break;
	    case 3:
		combine (operation, p.alpha, value.x);
		break;
	    case 4:
		{
		    const float speed = glm::length (p.velocity);
		    if (speed > 0.0f) {
			float changed = speed;
			combine (operation, changed, value.x);
			p.velocity *= changed / speed;
		    }
		    break;
		}
	    case 5:
		combine (operation, p.rotation.z, value.x);
		break;
	    case 6:
		combine (operation, p.angularVelocity.z, value.x);
		break;
	    case 7:
		{
		    const glm::vec3 delta = position - pointA;
		    const float distance = glm::length (delta);
		    if (distance > 0.0f) {
			float changed = distance;
			combine (operation, changed, value.x);
			p.position = mirror (pointA + delta / distance * changed);
		    }
		    break;
		}
	    case 13:
		each (p.color);
		break;
	    case 14:
		{
		    glm::vec3 changed = position;
		    each (changed);
		    p.position = mirror (changed);
		    break;
		}
	    case 15:
		{
		    glm::vec3 changed = mirror (p.velocity);
		    each (changed);
		    p.velocity = mirror (changed);
		    break;
		}
	    case 17:
		{
		    glm::vec3 delta = pointA - position;
		    each (delta);
		    p.position = mirror (pointA - delta);
		    break;
		}
	    default:
		break;
	}
    }
};

const std::vector<const char*> kInheritValues = {
    "setcolor",           "multiplycolor",      "setopacity",
    "multiplyopacity",    "setcoloropacity",    "multiplycoloropacity",
    "setvelocity",        "addvelocity",        "setsize",
    "multiplysize",       "setrotation",        "addrotation",
    "setangularvelocity", "addangularvelocity",
};

/** One value of the parent's particle set on, multiplied into or added to the child's */
void inherit (ParticleInstance& p, const ParticleInstance& parent, const int input) {
    switch (input) {
	case 0:
	    p.color = parent.color;
	    break;
	case 1:
	    p.color *= parent.color;
	    break;
	case 2:
	    p.alpha = parent.alpha;
	    break;
	case 3:
	    p.alpha *= parent.alpha;
	    break;
	case 4:
	    p.color = parent.color;
	    p.alpha = parent.alpha;
	    break;
	case 5:
	    p.color *= parent.color;
	    p.alpha *= parent.alpha;
	    break;
	case 6:
	    p.velocity = parent.velocity;
	    break;
	case 7:
	    p.velocity += parent.velocity;
	    break;
	case 8:
	    p.size = parent.size;
	    break;
	case 9:
	    p.size *= parent.size;
	    break;
	case 10:
	    p.rotation = parent.rotation;
	    break;
	case 11:
	    p.rotation += parent.rotation;
	    break;
	case 12:
	    p.angularVelocity = parent.angularVelocity;
	    break;
	case 13:
	    p.angularVelocity += parent.angularVelocity;
	    break;
	default:
	    break;
    }
}

/** Collision response shared by the collision operators; `normal` points away from the surface */
void collide (
    ParticleInstance& p, const glm::vec3& normal, const float depth, const int behaviour, const float bounce
) {
    p.position += normal * depth;
    const float along = glm::dot (p.velocity, normal);
    switch (behaviour) {
	case 0:
	    p.velocity -= (1.0f + bounce) * along * normal;
	    break;
	case 1:
	    p.velocity -= along * normal;
	    break;
	case 2:
	    p.velocity = glm::vec3 (0.0f);
	    break;
	default:
	    // gone at the next step
	    p.age = p.lifetime;
	    break;
    }
}
} // namespace

float CParticle::audioFactor (const nlohmann::json& source) const {
    const int mode = integer (source, "audioprocessingmode", 0);
    if (mode == 0) {
	return 1.0f;
    }
    const glm::vec3 bounds = vector (source, "audioprocessingbounds", glm::vec3 (0.8f, 1.0f, 0.0f));
    return this->getScene ().getAudioContext ().getRecorder ().response (
	mode, bounds.x, bounds.y, number (source, "audioprocessingexponent", 2.0f),
	integer (source, "audioprocessingfrequencystart", 0), integer (source, "audioprocessingfrequencyend", 1)
    );
}

void CParticle::setupOperators () {
    for (const auto& op : m_particle.operators) {
	if (!op) {
	    continue;
	}
	OperatorFunc func = this->createOperator (*op);
	if (func) {
	    m_operators.push_back (this->withEnvelope (std::move (func), op->source));
	}
    }
}

/**
 * The blend envelope (`blendinstart`, `blendinend`, `blendoutstart`, `blendoutend`, in fractions
 * of the particle's life): the operator's effect is weighted by a ramp in and a ramp out. Only
 * the operators that have one in the engine get it.
 */
OperatorFunc CParticle::withEnvelope (OperatorFunc inner, const nlohmann::json& source) {
    static const std::vector<std::string> enveloped = {
	"angularmovement",
	"oscillateposition",
	"oscillatealpha",
	"oscillatesize",
	"controlpointattract",
	"maintaindistancetocontrolpoint",
	"maintaindistancebetweencontrolpoints",
	"reducemovementnearcontrolpoint",
	"turbulence",
	"vortex_v2",
	"capvelocity",
	"remapvalue",
	"inheritvaluefromevent",
    };
    if (std::ranges::find (enveloped, text (source, "name", "")) == enveloped.end ()) {
	return inner;
    }
    const float inEnd = number (source, "blendinend", 0.0f);
    const float outStart = number (source, "blendoutstart", 1.0f);
    const float inStart = std::min (number (source, "blendinstart", 0.0f), inEnd - 1e-4f);
    const float outEnd = std::max (number (source, "blendoutend", 1.0f), outStart + 1e-4f);
    const bool active = (inEnd > 0.01f || outStart < 0.99f)
	&& (outStart - inEnd > 0.01f || inEnd - inStart > 0.01f || outEnd - outStart > 0.01f);
    if (!active) {
	return inner;
    }

    return [inner = std::move (inner), inStart, inEnd, outStart, outEnd, before = std::vector<ParticleInstance> ()] (
	       std::vector<ParticleInstance>& particles, const uint32_t count,
	       const std::vector<ControlPointData>& points, const float time, const float dt
	   ) mutable {
	before.assign (particles.begin (), particles.begin () + count);
	inner (particles, count, points, time, dt);
	for (uint32_t i = 0; i < count; i++) {
	    auto& p = particles[i];
	    if (!p.alive) {
		continue;
	    }
	    const ParticleInstance& old = before[i];
	    const float t = lifeFraction (old);
	    const float w = clamp01 ((outEnd - t) / (outEnd - outStart)) * clamp01 ((t - inStart) / (inEnd - inStart));
	    p.position = glm::mix (old.position, p.position, w);
	    p.velocity = glm::mix (old.velocity, p.velocity, w);
	    p.rotation = glm::mix (old.rotation, p.rotation, w);
	    p.angularVelocity = glm::mix (old.angularVelocity, p.angularVelocity, w);
	    p.color = glm::mix (old.color, p.color, w);
	    p.alpha = glm::mix (old.alpha, p.alpha, w);
	    p.size = glm::mix (old.size, p.size, w);
	}
    };
}

OperatorFunc CParticle::createOperator (const ParticleOperatorBase& op) {
    const json& source = op.source;
    const std::string name = text (source, "name", "");
    DynamicValue* speedOverride = m_particle.instanceOverride.speed->value.get ();
    // Wallpaper Engine's defaults for settings left out: pixel-sized in orthographic scenes
    const bool pixel = m_particle.pixelScale;
    const auto px = [pixel] (const float pixels, const float units) { return pixel ? pixels : units; };

    using Particles = std::vector<ParticleInstance>;
    using Points = std::vector<ControlPointData>;

    if (op.is<MovementOperator> ()) {
	const auto& typed = *op.as<MovementOperator> ();
	DynamicValue* dragValue = typed.drag->value.get ();
	DynamicValue* gravityValue = typed.gravity->value.get ();
	// velocity gains gravity, loses drag (by the smoothed step) and then moves the particle
	return [this, dragValue, gravityValue,
		speedOverride] (Particles& particles, const uint32_t count, const Points&, float, const float dt) {
	    const glm::vec3 gravity = mirror (gravityValue->getVec3 ()) * dt * speedOverride->getFloat ();
	    const float decay = 1.0f - std::min (m_dt2 * dragValue->getFloat (), 0.9999999f);
	    for (uint32_t i = 0; i < count; i++) {
		auto& p = particles[i];
		if (!p.alive) {
		    continue;
		}
		const glm::vec3 velocity = p.velocity + gravity;
		p.position += velocity * dt;
		p.velocity = velocity * decay;
	    }
	};
    }

    if (op.is<AngularMovementOperator> ()) {
	const auto& typed = *op.as<AngularMovementOperator> ();
	DynamicValue* dragValue = typed.drag->value.get ();
	DynamicValue* forceValue = typed.force->value.get ();
	return [this, dragValue, forceValue,
		speedOverride] (Particles& particles, const uint32_t count, const Points&, float, const float dt) {
	    const glm::vec3 force = forceValue->getVec3 () * dt * speedOverride->getFloat ();
	    const float decay = 1.0f - std::min (m_dt2 * dragValue->getFloat (), 0.9999999f);
	    for (uint32_t i = 0; i < count; i++) {
		auto& p = particles[i];
		if (!p.alive) {
		    continue;
		}
		const glm::vec3 spin = p.angularVelocity + force;
		p.rotation += spin * dt;
		p.angularVelocity = spin * decay;
		for (int axis = 0; axis < 3; axis++) {
		    p.rotation[axis] = std::remainder (p.rotation[axis], glm::two_pi<float> ());
		}
	    }
	};
    }

    if (op.is<AlphaFadeOperator> ()) {
	const auto& typed = *op.as<AlphaFadeOperator> ();
	DynamicValue* fadeInValue = typed.fadeInTime->value.get ();
	DynamicValue* fadeOutValue = typed.fadeOutTime->value.get ();
	// fades in until `fadeintime` and out from `fadeouttime` on (both fractions of the life)
	return [fadeInValue, fadeOutValue] (Particles& particles, const uint32_t count, const Points&, float, float) {
	    const float fadeIn = fadeInValue->getFloat ();
	    const float fadeOut = fadeOutValue->getFloat ();
	    for (uint32_t i = 0; i < count; i++) {
		auto& p = particles[i];
		if (!p.alive) {
		    continue;
		}
		const float life = lifeFraction (p);
		if (life <= fadeIn) {
		    p.alpha *= WallpaperEngine::Maths::fadeValue (life, 0.0f, fadeIn, 0.0f, 1.0f);
		} else if (life > fadeOut) {
		    p.alpha *= 1.0f - WallpaperEngine::Maths::fadeValue (life, fadeOut, 1.0f, 0.0f, 1.0f);
		}
	    }
	};
    }

    // sizechange, alphachange, colorchange: the value is multiplied by a ramp over part of the life
    const auto ramp = [] (const float life, const float start, const float end) {
	return end != start ? clamp01 ((life - start) / (end - start)) : (life >= end ? 1.0f : 0.0f);
    };
    if (op.is<SizeChangeOperator> () || op.is<AlphaChangeOperator> ()) {
	const bool size = op.is<SizeChangeOperator> ();
	DynamicValue* startTime = size ? op.as<SizeChangeOperator> ()->startTime->value.get ()
				       : op.as<AlphaChangeOperator> ()->startTime->value.get ();
	DynamicValue* endTime = size ? op.as<SizeChangeOperator> ()->endTime->value.get ()
				     : op.as<AlphaChangeOperator> ()->endTime->value.get ();
	DynamicValue* startValue = size ? op.as<SizeChangeOperator> ()->startValue->value.get ()
					: op.as<AlphaChangeOperator> ()->startValue->value.get ();
	DynamicValue* endValue = size ? op.as<SizeChangeOperator> ()->endValue->value.get ()
				      : op.as<AlphaChangeOperator> ()->endValue->value.get ();
	return [size, startTime, endTime, startValue, endValue,
		ramp] (Particles& particles, const uint32_t count, const Points&, float, float) {
	    const float from = startValue->getFloat ();
	    const float to = endValue->getFloat ();
	    for (uint32_t i = 0; i < count; i++) {
		auto& p = particles[i];
		if (!p.alive) {
		    continue;
		}
		const float factor
		    = from + ramp (lifeFraction (p), startTime->getFloat (), endTime->getFloat ()) * (to - from);
		(size ? p.size : p.alpha) *= factor;
	    }
	};
    }
    if (op.is<ColorChangeOperator> ()) {
	const auto& typed = *op.as<ColorChangeOperator> ();
	DynamicValue* startTime = typed.startTime->value.get ();
	DynamicValue* endTime = typed.endTime->value.get ();
	DynamicValue* startValue = typed.startValue->value.get ();
	DynamicValue* endValue = typed.endValue->value.get ();
	return [startTime, endTime, startValue, endValue,
		ramp] (Particles& particles, const uint32_t count, const Points&, float, float) {
	    const glm::vec3 from = startValue->getVec3 ();
	    const glm::vec3 to = endValue->getVec3 ();
	    for (uint32_t i = 0; i < count; i++) {
		auto& p = particles[i];
		if (!p.alive) {
		    continue;
		}
		p.color *= from + ramp (lifeFraction (p), startTime->getFloat (), endTime->getFloat ()) * (to - from);
	    }
	};
    }

    // oscillators: frequency, phase and strength all come from the particle's one random value
    if (op.is<OscillateAlphaOperator> () || op.is<OscillateSizeOperator> ()) {
	const bool size = op.is<OscillateSizeOperator> ();
	const float frequencyMin = number (source, "frequencymin", 1.0f);
	const float frequencyMax = number (source, "frequencymax", 10.0f);
	const float phaseMin = number (source, "phasemin", 0.0f);
	const float phaseMax = number (source, "phasemax", glm::two_pi<float> ());
	const float scaleMin = number (source, "scalemin", size ? 0.8f : 0.0f);
	const float scaleMax = number (source, "scalemax", size ? 1.2f : 1.0f);
	return [=] (Particles& particles, const uint32_t count, const Points&, float, float) {
	    for (uint32_t i = 0; i < count; i++) {
		auto& p = particles[i];
		if (!p.alive) {
		    continue;
		}
		const float r = p.random;
		const float frequency = frequencyMin + r * (frequencyMax - frequencyMin);
		const float phase = phaseMin + r * (phaseMax - phaseMin);
		const float factor
		    = scaleMin + 0.5f * r * (scaleMax - scaleMin) * (1.0f + std::sin ((p.age + phase) * frequency));
		(size ? p.size : p.alpha) *= factor;
	    }
	};
    }
    if (op.is<OscillatePositionOperator> ()) {
	const float frequencyMin = number (source, "frequencymin", 1.0f);
	const float frequencyMax = number (source, "frequencymax", 5.0f);
	const float phaseMin = number (source, "phasemin", 0.0f);
	const float phaseMax = number (source, "phasemax", glm::two_pi<float> ());
	const float scaleMin = number (source, "scalemin", 0.0f);
	const float scaleMax = number (source, "scalemax", px (10.0f, 0.5f));
	const glm::vec3 mask = vector (source, "mask", glm::vec3 (1.0f, 1.0f, 0.0f));
	// the particle is moved by how much a sine changed this frame, so it sways around its path
	return [=] (Particles& particles, const uint32_t count, const Points&, float, const float dt) {
	    for (uint32_t i = 0; i < count; i++) {
		auto& p = particles[i];
		if (!p.alive) {
		    continue;
		}
		const float r = p.random;
		const float frequency = frequencyMin + r * (frequencyMax - frequencyMin);
		const float at = p.age + phaseMin + r * (phaseMax - phaseMin);
		const float scale = scaleMin + r * (scaleMax - scaleMin);
		const float shifted = at + glm::two_pi<float> () * r;
		const float d1 = std::sin (at * frequency) - std::sin ((at - dt) * frequency);
		const float d2 = std::sin (shifted * frequency) - std::sin ((shifted - dt) * frequency);
		p.position += mirror (glm::vec3 (mask.x * scale * d1, mask.y * scale * d2, mask.z * scale * d1));
	    }
	};
    }

    if (op.is<ControlPointAttractOperator> ()) {
	const auto& typed = *op.as<ControlPointAttractOperator> ();
	const int index = typed.controlPoint;
	DynamicValue* scaleValue = typed.scale->value.get ();
	DynamicValue* thresholdValue = typed.threshold->value.get ();
	const int flags = integer (source, "flags", 2);
	const float deleteThreshold = number (source, "deletethreshold", px (15.0f, 0.5f));
	// pulls towards the control point, harder the closer the particle is, inside `threshold`
	return [this, index, scaleValue, thresholdValue, flags,
		deleteThreshold] (Particles& particles, const uint32_t count, const Points& points, float, float) {
	    const ControlPointData* point = controlPoint (points, index);
	    const float threshold = thresholdValue->getFloat ();
	    if (point == nullptr || threshold <= 0.0f) {
		return;
	    }
	    const float scale = scaleValue->getFloat () * m_dt2;
	    for (uint32_t i = 0; i < count; i++) {
		auto& p = particles[i];
		if (!p.alive) {
		    continue;
		}
		const glm::vec3 delta = p.position - point->position;
		const float distance = glm::length (delta);
		if (distance > 0.0f && distance < threshold) {
		    float pull = (1.0f - distance / threshold) * scale;
		    if (flags & 2) {
			// never past the control point in one step
			pull = std::min (pull, distance);
		    }
		    p.velocity -= delta / distance * pull;
		}
		if ((flags & 1) && distance <= deleteThreshold) {
		    p.age = p.lifetime;
		}
	    }
	};
    }

    if (op.is<TurbulenceOperator> ()) {
	const auto& typed = *op.as<TurbulenceOperator> ();
	DynamicValue* scaleValue = typed.scale->value.get ();
	DynamicValue* speedMinValue = typed.speedMin->value.get ();
	DynamicValue* speedMaxValue = typed.speedMax->value.get ();
	DynamicValue* timeScaleValue = typed.timeScale->value.get ();
	DynamicValue* maskValue = typed.mask->value.get ();
	DynamicValue* phaseMinValue = typed.phaseMin->value.get ();
	DynamicValue* phaseMaxValue = typed.phaseMax->value.get ();
	// a velocity kick from a noise field that drifts with time; each axis reads the field with
	// its coordinates rotated one place
	return [this, source, scaleValue, speedMinValue, speedMaxValue, timeScaleValue, maskValue, phaseMinValue,
		phaseMaxValue,
		speedOverride] (Particles& particles, const uint32_t count, const Points&, const float time, float) {
	    const float audio = this->audioFactor (source);
	    const float speedMin = speedMinValue->getFloat () * audio;
	    const float speedRange = (speedMaxValue->getFloat () - speedMinValue->getFloat ()) * audio;
	    const float phaseRange = phaseMaxValue->getFloat () - phaseMinValue->getFloat ();
	    const float drift = time * timeScaleValue->getFloat ();
	    const float scale = scaleValue->getFloat ();
	    const glm::vec3 mask = maskValue->getVec3 ();
	    const float step = m_dt2 * speedOverride->getFloat ();
	    for (uint32_t i = 0; i < count; i++) {
		auto& p = particles[i];
		if (!p.alive) {
		    continue;
		}
		const float r = p.random;
		const glm::vec3 c = (mirror (p.position) + glm::vec3 (r * phaseRange + drift)) * scale;
		glm::vec3 noise (0.0f);
		if (mask.x != 0.0f) {
		    noise.x = Utils::simplexNoise3 (c.x, c.y, c.z);
		}
		if (mask.y != 0.0f) {
		    noise.y = Utils::simplexNoise3 (c.z, c.x, c.y);
		}
		if (mask.z != 0.0f) {
		    noise.z = Utils::simplexNoise3 (c.y, c.z, c.x);
		}
		p.velocity += mirror (noise * mask * step * (speedMin + r * speedRange));
	    }
	};
    }

    if (op.is<VortexOperator> ()) {
	const auto& typed = *op.as<VortexOperator> ();
	const bool second = name == "vortex_v2";
	const int index = typed.controlPoint;
	const int flags = typed.flags;
	DynamicValue* axisValue = typed.axis->value.get ();
	DynamicValue* offsetValue = typed.offset->value.get ();
	DynamicValue* distanceInnerValue = typed.distanceInner->value.get ();
	DynamicValue* distanceOuterValue = typed.distanceOuter->value.get ();
	DynamicValue* speedInnerValue = typed.speedInner->value.get ();
	DynamicValue* speedOuterValue = typed.speedOuter->value.get ();
	DynamicValue* centerForceValue = typed.centerForce->value.get ();
	DynamicValue* ringRadiusValue = typed.ringRadius->value.get ();
	DynamicValue* ringWidthValue = typed.ringWidth->value.get ();
	DynamicValue* ringPullDistanceValue = typed.ringPullDistance->value.get ();
	DynamicValue* ringPullForceValue = typed.ringPullForce->value.get ();
	// swirls particles around an axis through the control point; the speed goes from the inner to
	// the outer value across the two distances. vortex_v2 can also hold the orbit radius and pull
	// particles onto a ring.
	return [=, this] (Particles& particles, const uint32_t count, const Points& points, float, const float dt) {
	    const ControlPointData* point = controlPoint (points, index);
	    glm::vec3 centre = point != nullptr ? mirror (point->position) : glm::vec3 (0.0f);
	    if (!second) {
		centre += offsetValue->getVec3 ();
	    }
	    glm::vec3 axis = axisValue->getVec3 ();
	    axis = glm::length (axis) > 0.0f ? glm::normalize (axis) : glm::vec3 (0.0f, 0.0f, 1.0f);
	    const bool removeAxial = (flags & 1) != 0;
	    const bool ring = second && (flags & 4) != 0;
	    const float centerForce = second && (flags & 2) != 0 ? centerForceValue->getFloat () : 0.0f;
	    const float inner = distanceInnerValue->getFloat ();
	    const float outer = distanceOuterValue->getFloat ();
	    const float speedInner = speedInnerValue->getFloat ();
	    const float speedOuter = speedOuterValue->getFloat ();
	    const float ringRadius = ringRadiusValue->getFloat ();
	    const float ringWidth = ringWidthValue->getFloat ();
	    const float ringPullDistance = ringPullDistanceValue->getFloat ();
	    const float ringPullForce = ringPullForceValue->getFloat ();
	    const float step = m_dt2 * this->audioFactor (source) * speedOverride->getFloat ();

	    for (uint32_t i = 0; i < count; i++) {
		auto& p = particles[i];
		if (!p.alive) {
		    continue;
		}
		const glm::vec3 position = mirror (p.position);
		glm::vec3 velocity = mirror (p.velocity);
		const glm::vec3 delta = position - centre;
		const float axial = removeAxial ? glm::dot (delta, axis) : 0.0f;
		const glm::vec3 radial = delta - axial * axis;
		const float distance = glm::length (radial);
		if (distance <= 1e-6f) {
		    continue;
		}
		const glm::vec3 outward = radial / distance;

		float t;
		if (ring) {
		    t = ringPullDistance != 0.0f
			? clamp01 ((std::abs (ringRadius - distance) - ringWidth) / ringPullDistance)
			: 0.0f;
		} else {
		    t = outer != inner ? clamp01 ((distance - inner) / (outer - inner))
				       : (distance >= outer ? 1.0f : 0.0f);
		}
		const float speed = step * (speedInner + t * (speedOuter - speedInner));

		if (second && dt > 0.0f) {
		    // where the particle would be after this step, and what brings it back to its radius
		    const glm::vec3 next = (position + velocity * dt - centre) - axial * axis;
		    const float nextDistance = glm::length (next);
		    if (nextDistance > 1e-6f) {
			float k = (distance / nextDistance - 1.0f) * centerForce / dt;
			if (ring && t != 0.0f) {
			    k += (ringRadius - distance < 0.0f ? -1.0f : 1.0f) * (1.0f - t) * ringPullForce * dt;
			}
			velocity += next * k;
		    }
		}
		velocity += glm::cross (outward, axis) * speed;
		p.velocity = mirror (velocity);
	    }
	};
    }

    // ---- operators read straight from JSON ----

    if (name == "capvelocity") {
	const float maxSpeed = number (source, "maxspeed", px (100.0f, 1.0f));
	return [maxSpeed] (Particles& particles, const uint32_t count, const Points&, float, float) {
	    for (uint32_t i = 0; i < count; i++) {
		auto& p = particles[i];
		const float speed = glm::length (p.velocity);
		if (p.alive && speed > maxSpeed && speed > 0.0f) {
		    p.velocity *= maxSpeed / speed;
		}
	    }
	};
    }

    if (name == "reducemovementnearcontrolpoint") {
	const int index = integer (source, "controlpoint", 0);
	const float inner = number (source, "distanceinner", px (100.0f, 0.5f));
	const float outer = number (source, "distanceouter", px (350.0f, 1.0f));
	const float reductionInner = number (source, "reductioninner", 100.0f);
	const float reductionOuter = number (source, "reductionouter", 0.0f);
	return [=] (Particles& particles, const uint32_t count, const Points& points, float, float) {
	    const ControlPointData* point = controlPoint (points, index);
	    if (point == nullptr) {
		return;
	    }
	    for (uint32_t i = 0; i < count; i++) {
		auto& p = particles[i];
		if (!p.alive) {
		    continue;
		}
		const float distance = glm::length (p.position - point->position);
		const float u = outer != inner ? clamp01 ((distance - inner) / (outer - inner)) : 1.0f;
		p.velocity *= 1.0f - clamp01 (reductionInner + u * (reductionOuter - reductionInner));
	    }
	};
    }

    if (name == "maintaindistancetocontrolpoint") {
	const int index = integer (source, "controlpoint", 0);
	const float wanted = number (source, "distance", px (200.0f, 1.0f));
	const float variable = number (source, "variablestrength", 0.0f);
	// carried along with the control point and kept on a sphere around it
	return [=] (Particles& particles, const uint32_t count, const Points& points, float, const float dt) {
	    const ControlPointData* point = controlPoint (points, index);
	    if (point == nullptr) {
		return;
	    }
	    const float strength = variable == 0.0f ? 1.0f : clamp01 (variable * dt);
	    const glm::vec3 moved = point->position - point->previous;
	    for (uint32_t i = 0; i < count; i++) {
		auto& p = particles[i];
		if (!p.alive) {
		    continue;
		}
		const glm::vec3 carried = p.position + moved;
		const glm::vec3 radial = carried - point->position;
		const float length = glm::length (radial);
		if (length > 0.0f) {
		    p.position = carried + radial * (wanted / length - 1.0f) * strength;
		}
	    }
	};
    }

    if (name == "maintaindistancebetweencontrolpoints") {
	const int start = integer (source, "controlpointstart", 0);
	const int end = integer (source, "controlpointend", 1);
	// particles keep their place along the stretch between two control points as these move
	return [=] (Particles& particles, const uint32_t count, const Points& points, float, float) {
	    const ControlPointData* a = controlPoint (points, start);
	    const ControlPointData* b = controlPoint (points, end);
	    if (a == nullptr || b == nullptr) {
		return;
	    }
	    const glm::vec3 now = b->position - a->position;
	    const glm::vec3 before = b->previous - a->previous;
	    const float lengthNow = glm::length (now);
	    const float lengthBefore = glm::length (before);
	    if (lengthNow * lengthNow <= 1.42e-14f || lengthBefore * lengthBefore <= 1.42e-14f) {
		return;
	    }
	    const glm::vec3 directionNow = now / lengthNow;
	    const glm::vec3 directionBefore = before / lengthBefore;
	    const glm::vec3 moved = a->position - a->previous;
	    for (uint32_t i = 0; i < count; i++) {
		auto& p = particles[i];
		if (!p.alive) {
		    continue;
		}
		const float along = glm::dot (p.position - a->previous, directionBefore);
		const float t = clamp01 (along / lengthBefore);
		p.position += moved + t * lengthNow * directionNow - along * directionBefore;
	    }
	};
    }

    if (name == "boids") {
	const float separationThreshold = number (source, "separationthreshold", px (20.0f, 0.02f));
	const float neighborThreshold = number (source, "neighborthreshold", px (50.0f, 0.2f));
	const float maxSpeed = number (source, "maxspeed", px (500.0f, 1.0f));
	const float separationFactor = number (source, "separationfactor", 15.0f);
	const float alignmentFactor = number (source, "alignmentfactor", 1.0f);
	const float cohesionFactor = number (source, "cohesionfactor", 2.0f);
	const int flags = integer (source, "flags", 1);
	// flocking; with many particles only a share of them is updated each frame, against a share
	// of the others, and the result is scaled up to match
	return [=, this] (Particles& particles, const uint32_t count, const Points&, float, float) {
	    const uint32_t stride = count / 200 + 1;
	    const float weight = static_cast<float> (stride) * m_dt2;
	    for (uint32_t i = static_cast<uint32_t> (m_frame % stride); i < count; i += stride) {
		auto& p = particles[i];
		if (!p.alive) {
		    continue;
		}
		glm::vec3 separation (0.0f);
		glm::vec3 velocities (0.0f);
		glm::vec3 positions (0.0f);
		int close = 0;
		int neighbours = 0;
		for (uint32_t j = static_cast<uint32_t> ((m_frame + i) % stride); j < count; j += stride) {
		    const auto& other = particles[j];
		    if (!other.alive) {
			continue;
		    }
		    const glm::vec3 delta = p.position - other.position;
		    const float distance = glm::length (delta);
		    if (distance > 0.0f && distance < separationThreshold) {
			close++;
			separation += delta * (separationThreshold / distance - 1.0f);
		    }
		    if (distance < neighborThreshold) {
			neighbours++;
			velocities += other.velocity;
			positions += other.position;
		    }
		}
		glm::vec3 change (0.0f);
		if (close > 0) {
		    change += separation * (weight * separationFactor / static_cast<float> (close));
		}
		if (neighbours > 0) {
		    const auto n = static_cast<float> (neighbours);
		    change += (velocities / n - p.velocity) * (weight * alignmentFactor);
		    change += (positions / n - p.position) * (weight * cohesionFactor);
		}
		const float before = glm::dot (p.velocity, p.velocity);
		glm::vec3 velocity = p.velocity + change;
		const float after = glm::dot (velocity, velocity);
		if ((flags & 1) && after > std::max (before, maxSpeed * maxSpeed)) {
		    velocity *= maxSpeed / std::sqrt (after);
		}
		p.velocity = velocity;
	    }
	};
    }

    if (name == "collisionplane" || name == "collisionsphere" || name == "collisionbounds") {
	const int behaviour = choice (source, "collisionbehavior", { "bounce", "slide", "stop", "delete" }, 0);
	const float bounce = number (source, "bouncefactor", 0.5f);
	const int index = integer (source, "controlpoint", 0);
	if (name == "collisionplane") {
	    glm::vec3 normal = vector (source, "plane", glm::vec3 (0.0f, 1.0f, 0.0f));
	    normal = glm::length (normal) > 0.0f ? glm::normalize (normal) : glm::vec3 (0.0f, 1.0f, 0.0f);
	    const float offset = number (source, "distance", px (-150.0f, 0.0f));
	    return [=] (Particles& particles, const uint32_t count, const Points& points, float, float) {
		const ControlPointData* point = controlPoint (points, index);
		const glm::vec3 simNormal = mirror (normal);
		const float shift = point != nullptr ? glm::dot (point->position, simNormal) : 0.0f;
		for (uint32_t i = 0; i < count; i++) {
		    auto& p = particles[i];
		    if (!p.alive) {
			continue;
		    }
		    const float height = glm::dot (p.position, simNormal) - shift;
		    if (height < offset) {
			collide (p, simNormal, offset - height, behaviour, bounce);
		    }
		}
	    };
	}
	if (name == "collisionsphere") {
	    const glm::vec3 origin
		= mirror (vector (source, "origin", pixel ? glm::vec3 (0.0f, -200.0f, 0.0f) : glm::vec3 (0.0f)));
	    const float radius = number (source, "radius", px (50.0f, 1.0f));
	    // particles are kept out of the sphere
	    return [=] (Particles& particles, const uint32_t count, const Points& points, float, float) {
		const ControlPointData* point = controlPoint (points, index);
		const glm::vec3 centre = origin + (point != nullptr ? point->position : glm::vec3 (0.0f));
		for (uint32_t i = 0; i < count; i++) {
		    auto& p = particles[i];
		    if (!p.alive) {
			continue;
		    }
		    const glm::vec3 delta = p.position - centre;
		    const float distance = glm::length (delta);
		    if (distance > 0.0f && distance < radius) {
			collide (p, delta / distance, radius - distance, behaviour, bounce);
		    }
		}
	    };
	}
	// the edges of the scene
	return [this, behaviour, bounce] (Particles& particles, const uint32_t count, const Points&, float, float) {
	    const glm::vec2 half (
		static_cast<float> (this->getScene ().getWidth ()) * 0.5f,
		static_cast<float> (this->getScene ().getHeight ()) * 0.5f
	    );
	    for (uint32_t i = 0; i < count; i++) {
		auto& p = particles[i];
		if (!p.alive) {
		    continue;
		}
		const glm::vec3 world = m_transformedOrigin + p.position;
		for (int axis = 0; axis < 2; axis++) {
		    glm::vec3 normal (0.0f);
		    if (world[axis] < -half[axis]) {
			normal[axis] = 1.0f;
			collide (p, normal, -half[axis] - world[axis], behaviour, bounce);
		    } else if (world[axis] > half[axis]) {
			normal[axis] = -1.0f;
			collide (p, normal, world[axis] - half[axis], behaviour, bounce);
		    }
		}
	    }
	};
    }

    if (name == "remapvalue") {
	const Remap remap (source, 0);
	return [remap] (Particles& particles, const uint32_t count, const Points& points, const float time, float) {
	    for (uint32_t i = 0; i < count; i++) {
		if (particles[i].alive) {
		    remap.apply (particles[i], points, time, false);
		}
	    }
	};
    }

    if (name == "inheritvaluefromevent") {
	const int input = choice (source, "input", kInheritValues, 0);
	// every particle takes a value of the parent's particle this system was started for
	return [this, input] (Particles& particles, const uint32_t count, const Points&, float, float) {
	    for (uint32_t i = 0; i < count; i++) {
		auto& p = particles[i];
		if (!p.alive) {
		    continue;
		}
		if (const ParticleInstance* parent = this->eventParticle (p.source); parent != nullptr) {
		    inherit (p, *parent, input);
		}
	    }
	};
    }

    if (name == "collisionbox") {
	// does nothing in Wallpaper Engine either
	return nullptr;
    }

    sLog.out ("Particle operator not implemented: ", name);
    return nullptr;
}

InitializerFunc CParticle::createGenericInitializer (const ParticleInitializerBase& init) {
    const json& source = init.source;
    const std::string name = text (source, "name", "");
    const auto unit = [this] () { return WallpaperEngine::Maths::randomUnit (m_rng); };

    if (name == "hsvcolorrandom") {
	const float hueMin = number (source, "huemin", 0.0f);
	const float hueMax = number (source, "huemax", 1.0f);
	const int steps = std::max (integer (source, "huesteps", 6), 0);
	const float saturationMin = number (source, "saturationmin", 0.5f);
	const float saturationMax = number (source, "saturationmax", 1.0f);
	const float valueMin = number (source, "valuemin", 0.5f);
	const float valueMax = number (source, "valuemax", 1.0f);
	// the hue comes in steps between its bounds
	return [=] (ParticleInstance& p) {
	    const int step = std::clamp (static_cast<int> (unit () * static_cast<float> (steps + 1)), 0, steps);
	    const float hue = hueMin
		+ (steps > 0 ? static_cast<float> (step) / static_cast<float> (steps) : 0.0f) * (hueMax - hueMin);
	    const float saturation = saturationMin + unit () * (saturationMax - saturationMin);
	    const float value = valueMin + unit () * (valueMax - valueMin);
	    p.color *= hsvToRgb ({ hue, saturation, value });
	};
    }

    if (name == "colorlist") {
	std::vector<glm::vec3> colours;
	if (const auto list = source.find ("colors"); list != source.end () && list->is_array ()) {
	    for (const auto& entry : *list) {
		json wrapped = { { "c", entry } };
		colours.push_back (vector (wrapped, "c", glm::vec3 (1.0f)));
	    }
	}
	if (colours.empty ()) {
	    colours.emplace_back (1.0f);
	}
	const glm::vec3 noise (
	    number (source, "huenoise", 0.0f), number (source, "saturationnoise", 0.0f),
	    number (source, "valuenoise", 0.0f)
	);
	// one colour of the list, each of its three numbers varied by the noise amounts
	return [=, this] (ParticleInstance& p) {
	    const size_t index
		= std::min (static_cast<size_t> (unit () * static_cast<float> (colours.size ())), colours.size () - 1);
	    glm::vec3 hsv = colours[index];
	    for (int k = 0; k < 3; k++) {
		const float low = std::max (hsv[k] - noise[k], 0.0f);
		const float high = std::min (hsv[k] + noise[k], 1.0f);
		hsv[k] = low + (high - low) * unit ();
	    }
	    p.color *= hsvToRgb (hsv);
	};
    }

    if (name == "inheritcontrolpointvelocity") {
	const int index = integer (source, "controlpoint", 0);
	const float min = number (source, "min", 0.1f);
	const float max = number (source, "max", 0.2f);
	return [=, this] (ParticleInstance& p) {
	    const ControlPointData* point = controlPoint (m_controlPoints, index);
	    const float share = min + unit () * (max - min);
	    if (point != nullptr && m_previousDt > 0.0f) {
		p.velocity += (point->position - point->previous) / m_previousDt * share;
	    }
	};
    }

    if (name == "mapsequencebetweencontrolpoints") {
	const int count = std::max (integer (source, "count", 32), 1);
	const glm::vec3 bounds = vector (source, "bounds", glm::vec3 (0.0f, 1.0f, 0.0f));
	const bool mirrorAtEnds = text (source, "limitbehavior", "repeat") == "mirror";
	const int start = integer (source, "controlpointstart", 0);
	const int end = integer (source, "controlpointend", 1);
	const int flags = integer (source, "flags", 0);
	const float arcAmount = number (source, "arcamount", 0.3f);
	const glm::vec3 arcDirection = mirror (vector (source, "arcdirection", glm::vec3 (0.0f, 1.0f, 0.0f)));
	const float sizeReduction = number (source, "sizereductionamount", 0.9f);
	// particles are laid out one after another along the stretch between two control points
	return [=, this, u = 0.0f, step = 1.0f / static_cast<float> (count)] (ParticleInstance& p) mutable {
	    const ControlPointData* a = controlPoint (m_controlPoints, start);
	    const ControlPointData* b = controlPoint (m_controlPoints, end);
	    if (a != nullptr && b != nullptr) {
		const glm::vec3 span = b->position - a->position;
		const float length = std::max (glm::length (span), 1e-30f);
		const glm::vec3 direction = span / length;
		glm::vec3 across = p.position - glm::dot (p.position, direction) * direction;
		const float along = bounds.x + u * (bounds.y - bounds.x);
		const float bulge = 1.0f - std::pow (std::abs (2.0f * u - 1.0f), 2.0f);
		if (flags & 1) {
		    across *= bulge;
		}
		if (flags & 2) {
		    p.velocity *= bulge;
		}
		if (flags & 4) {
		    p.size *= (1.0f - sizeReduction) + sizeReduction * bulge;
		}
		p.position = across + along * length * direction + a->position;
		if (flags & 8) {
		    p.position += arcDirection * (bulge * length * arcAmount);
		}
	    }
	    u += step;
	    if (u > 1.0f) {
		if (mirrorAtEnds) {
		    step = -step;
		    u = 1.0f - (u - 1.0f);
		} else {
		    u = 0.0f;
		}
	    } else if (u < 0.0f) {
		step = -step;
		u = -u;
	    }
	};
    }

    if (name == "inheritinitialvaluefromevent") {
	const int input = choice (source, "input", kInheritValues, 0);
	return [this, input] (ParticleInstance& p) {
	    if (const ParticleInstance* parent = this->eventParticle (p.source); parent != nullptr) {
		inherit (p, *parent, input);
	    }
	};
    }

    if (name == "remapinitialvalue") {
	const Remap remap (source, 1);
	return [this, remap] (ParticleInstance& p) {
	    remap.apply (p, m_controlPoints, static_cast<float> (m_time), true);
	};
    }

    sLog.out ("Particle initializer not implemented: ", name);
    return nullptr;
}
