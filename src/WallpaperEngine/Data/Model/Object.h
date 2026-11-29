#pragma once

#include "KeyframeAnimation.h"

#include <set>

#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <glm/glm.hpp>
#include <nlohmann/json.hpp>

#include "DynamicValue.h"
#include "Effect.h"
#include "Material.h"
#include "Model.h"
#include "Types.h"
#include "UserSetting.h"
#include "WallpaperEngine/Data/Parsers/MdlParser.h"
#include "WallpaperEngine/Data/Utils/TypeCaster.h"
#include <memory>

namespace WallpaperEngine::Data::Model {
using namespace WallpaperEngine::Data::Utils;

struct ObjectData {
    int id;
    std::string name;
    std::vector<int> dependencies;
    std::optional<int> parent;
    /** The point of origin of the object */
    UserSettingUniquePtr origin;
    /** Transform fields for generic scene/group objects. Typed objects keep their own transform fields. */
    UserSettingUniquePtr groupScale;
    UserSettingUniquePtr groupAngles;
    UserSettingUniquePtr groupVisible;

    /** Position in the draw order when the scene uses "customsortorder" */
    int sortOrder = 0;
    /** The layer takes cursor events */
    bool solid = true;
    /** Cursor events stop at this layer */
    bool disablePropagation = false;
    /** Drawn in reflections (3D scenes) */
    bool reflected = true;
    bool castShadow = false;
    /** Source for RGB hardware output */
    bool ledSource = false;
    bool instanced = false;
    bool lockTransforms = false;
    /** The layer as the scene file describes it (JSON); scripts ask for it to copy layers */
    std::shared_ptr<const std::string> source = nullptr;
    /** What the layer is when nothing draws it yet: "model", "light", "camera", "sprite", "shape" or "" (a group) */
    std::string placeholderKind = {};
};

/**
 * Base class for all objects, represents a single object in the scene
 *
 * @see Image
 * @see Sound
 * @see Particle
 * @see Text
 * @see Light
 */
class Object : public TypeCaster, public ObjectData {
public:
    explicit Object (ObjectData data) noexcept : TypeCaster (), ObjectData (std::move (data)) { };
    ~Object () override = default;
};

/**
 * Overrides effect's passes configuration
 *
 * @see ImageEffect
 * @see EffectPass
 */
struct ImageEffectPassOverride {
    int id;
    ComboMap combos;
    ShaderConstantMap constants;
    TextureMap textures;
    TextureMap usertextures;
    /** Slots of `usertextures` whose picture is cut to the layer's aspect ratio ("keepaspect") */
    std::set<int> userTextureKeepAspect = {};
    std::optional<std::string> shaderOverride; // Overrides MaterialPass::shader when set
};

/**
 * Override information for an specific effect
 *
 * @see ImageEffect
 * @see Effect
 * @see EffectPass
 * @see ImageEffectPass
 */
struct ImageEffect {
    /** Not sure what it's used for */
    int id;
    /** Effect's name for the editor */
    std::string name;
    /** If this effect is visible or not */
    UserSettingUniquePtr visible;
    /** Pass overrides to apply to the effect's passes */
    std::vector<ImageEffectPassOverrideUniquePtr> passOverrides;
    /** The effect definition */
    EffectUniquePtr effect;
    /** The instance's options: what "conditions" in the effect are checked against */
    ComboMap combos = {};
};

/**
 * Animation layers for the puppet warp
 */
struct ImageAnimationLayer {
    int id;
    UserSettingUniquePtr rate;
    UserSettingUniquePtr visible;
    UserSettingUniquePtr blend;
    UserSettingUniquePtr animation;
    /** Added on top of the layers before it, instead of taking their place */
    bool additive = false;
    std::string name;
    /** Fades in from its start and out towards its end, over `blendTime` seconds */
    bool blendIn = false;
    bool blendOut = false;
    float blendTime = 0.5f;
};

struct ImageData {
    /** The scale of the image */
    UserSettingUniquePtr scale;
    /** The rotation of the image */
    UserSettingUniquePtr angles;
    /** If the image is visible or not */
    UserSettingUniquePtr visible;
    /** The alpha of the image */
    UserSettingUniquePtr alpha;
    /** The color of the image */
    UserSettingUniquePtr color;
    // TODO: WRITE A COUPLE OF ENUMS FOR THIS
    /** The alignment of the image */
    std::string alignment;
    /** The size of the image in pixels */
    glm::vec2 size;
    /**
     * Set by the owner of a generated layer (a text layer draws through one): extra pivot in the
     * layer's own space and extra shift in scene space, both y up.
     */
    mutable glm::vec2 layerPivot = glm::vec2 (0.0f);
    mutable glm::vec3 sceneShift = glm::vec3 (0.0f);
    /** Parallax depth used for parallax scrolling */
    UserSettingUniquePtr parallaxDepth;
    /** The color blending mode for this image */
    UserSettingUniquePtr colorBlendMode;
    /** The brightness of the image */
    UserSettingUniquePtr brightness;
    /** The material in use for this image */
    ModelUniquePtr model;
    /** The effects applied to this image after the material is rendered */
    std::vector<ImageEffectUniquePtr> effects;
    /** The animation layers used in the puppet warp */
    std::vector<ImageAnimationLayerUniquePtr> animationLayers;
    /** Sample the layer's own render targets without filtering */
    bool noInterpolation = false;
    /** Clamp instead of repeating when the layer's render targets are sampled outside 0-1 */
    bool clampUVs = false;
    /** Parsed for later phases */
    bool perspective = false;
    bool copyBackground = false;
};

class Image : public Object, public ImageData {
public:
    explicit Image (ObjectData data, ImageData imageData) noexcept :
	Object (std::move (data)), ImageData (std::move (imageData)) { };
    ~Image () override = default;
};

struct SoundData {
    /** Playback mode, loop, */
    // TODO: WRITE AN ENUM FOR THIS
    std::optional<std::string> playbackmode;
    std::vector<std::string> sounds;
    /** Plays only when a script starts it */
    bool startSilent = false;
    /** How loud, 0 to 1; the gain is its square */
    UserSettingUniquePtr volume = nullptr;
    /** "random": seconds between one sound ending and the next starting, drawn between these */
    float minTime = 0.0f;
    float maxTime = 0.0f;
};

class Sound : public Object, public SoundData {
public:
    explicit Sound (ObjectData data, SoundData soundData) noexcept :
	Object (std::move (data)), SoundData (std::move (soundData)) { };
    ~Sound () override = default;
};

/**
 * Particle control points for forces and positions
 */
struct ParticleControlPoint {
    int id;
    uint32_t flags;
    glm::vec3 offset;
    bool lockToPointer;
};

/**
 * Particle emitter configuration
 */
struct ParticleEmitter {
    int id;
    std::string name;
    glm::vec3 directions;
    glm::vec3 distanceMin;
    glm::vec3 distanceMax;
    glm::vec3 origin;
    glm::ivec3 sign;
    uint32_t instantaneous;
    float speedMin;
    float speedMax;
    float rate;
    int controlPoint;
    uint32_t flags;
    float cone;
    float delay;
    float duration;
    glm::vec2 audioProcessingBounds;
    int audioProcessingExponent;
    int audioProcessingFrequencyStart;
    int audioProcessingFrequencyEnd;
    int audioProcessingMode;
    float minPeriodicDelay;
    float maxPeriodicDelay;
    float minPeriodicDuration;
    float maxPeriodicDuration;
    /** At most this many particles per emitting period (0: no limit) */
    uint32_t maxToEmitPerPeriod = 0;
};

/**
 * Particle initializer base and implementations
 */
class ParticleInitializerBase : public TypeCaster {
public:
    virtual ~ParticleInitializerBase () = default;
    /** The initializer as written: its name and the keys the typed classes do not carry */
    nlohmann::json source;
};

/** An initializer read straight from its JSON */
class GenericParticleInitializer : public ParticleInitializerBase { };

class ColorRandomInitializer : public ParticleInitializerBase {
public:
    ColorRandomInitializer (UserSettingUniquePtr min, UserSettingUniquePtr max, UserSettingUniquePtr exponent) :
	min (std::move (min)), max (std::move (max)), exponent (std::move (exponent)) { }
    UserSettingUniquePtr min;
    UserSettingUniquePtr max;
    /** The random draw is raised to this power: 1 spreads evenly, higher leans towards min */
    UserSettingUniquePtr exponent;
};

class SizeRandomInitializer : public ParticleInitializerBase {
public:
    SizeRandomInitializer (UserSettingUniquePtr min, UserSettingUniquePtr max, UserSettingUniquePtr exponent) :
	min (std::move (min)), max (std::move (max)), exponent (std::move (exponent)) { }
    UserSettingUniquePtr min;
    UserSettingUniquePtr max;
    UserSettingUniquePtr exponent;
};

class AlphaRandomInitializer : public ParticleInitializerBase {
public:
    AlphaRandomInitializer (UserSettingUniquePtr min, UserSettingUniquePtr max, UserSettingUniquePtr exponent) :
	min (std::move (min)), max (std::move (max)), exponent (std::move (exponent)) { }
    UserSettingUniquePtr min;
    UserSettingUniquePtr max;
    /** The random draw is raised to this power: 1 spreads evenly, higher leans towards min */
    UserSettingUniquePtr exponent;
};

class LifetimeRandomInitializer : public ParticleInitializerBase {
public:
    LifetimeRandomInitializer (UserSettingUniquePtr min, UserSettingUniquePtr max, UserSettingUniquePtr exponent) :
	min (std::move (min)), max (std::move (max)), exponent (std::move (exponent)) { }
    UserSettingUniquePtr min;
    UserSettingUniquePtr max;
    /** The random draw is raised to this power: 1 spreads evenly, higher leans towards min */
    UserSettingUniquePtr exponent;
};

class VelocityRandomInitializer : public ParticleInitializerBase {
public:
    VelocityRandomInitializer (UserSettingUniquePtr min, UserSettingUniquePtr max, UserSettingUniquePtr exponent) :
	min (std::move (min)), max (std::move (max)), exponent (std::move (exponent)) { }
    UserSettingUniquePtr min;
    UserSettingUniquePtr max;
    /** The random draw is raised to this power: 1 spreads evenly, higher leans towards min */
    UserSettingUniquePtr exponent;
};

class RotationRandomInitializer : public ParticleInitializerBase {
public:
    RotationRandomInitializer (UserSettingUniquePtr min, UserSettingUniquePtr max, UserSettingUniquePtr exponent) :
	min (std::move (min)), max (std::move (max)), exponent (std::move (exponent)) { }
    UserSettingUniquePtr min;
    UserSettingUniquePtr max;
    /** The random draw is raised to this power: 1 spreads evenly, higher leans towards min */
    UserSettingUniquePtr exponent;
};

class AngularVelocityRandomInitializer : public ParticleInitializerBase {
public:
    AngularVelocityRandomInitializer (
	UserSettingUniquePtr min, UserSettingUniquePtr max, UserSettingUniquePtr exponent
    ) : min (std::move (min)), max (std::move (max)), exponent (std::move (exponent)) { }
    UserSettingUniquePtr min;
    UserSettingUniquePtr max;
    UserSettingUniquePtr exponent;
};

class TurbulentVelocityRandomInitializer : public ParticleInitializerBase {
public:
    TurbulentVelocityRandomInitializer (
	UserSettingUniquePtr speedMin, UserSettingUniquePtr speedMax, UserSettingUniquePtr scale,
	UserSettingUniquePtr offset, UserSettingUniquePtr forward, UserSettingUniquePtr timeScale,
	UserSettingUniquePtr phaseMin, UserSettingUniquePtr phaseMax, UserSettingUniquePtr right
    ) :
	speedMin (std::move (speedMin)), speedMax (std::move (speedMax)), scale (std::move (scale)),
	offset (std::move (offset)), forward (std::move (forward)), timeScale (std::move (timeScale)),
	phaseMin (std::move (phaseMin)), phaseMax (std::move (phaseMax)), right (std::move (right)) { }
    UserSettingUniquePtr speedMin;
    UserSettingUniquePtr speedMax;
    UserSettingUniquePtr scale;
    UserSettingUniquePtr offset;
    UserSettingUniquePtr forward;
    UserSettingUniquePtr timeScale;
    UserSettingUniquePtr phaseMin;
    UserSettingUniquePtr phaseMax;
    UserSettingUniquePtr right;
};

class MapSequenceAroundControlPointInitializer : public ParticleInitializerBase {
public:
    MapSequenceAroundControlPointInitializer (
	UserSettingUniquePtr controlPoint, UserSettingUniquePtr count, UserSettingUniquePtr speedMin,
	UserSettingUniquePtr speedMax
    ) :
	controlPoint (std::move (controlPoint)), count (std::move (count)), speedMin (std::move (speedMin)),
	speedMax (std::move (speedMax)) { }
    UserSettingUniquePtr controlPoint;
    UserSettingUniquePtr count;
    UserSettingUniquePtr speedMin;
    UserSettingUniquePtr speedMax;
};

using ParticleInitializerUniquePtr = std::unique_ptr<ParticleInitializerBase>;

/**
 * Particle operator base and implementations
 */
class ParticleOperatorBase : public TypeCaster {
public:
    virtual ~ParticleOperatorBase () = default;
    /** The operator as written: its name and the keys the typed classes do not carry */
    nlohmann::json source;
};

/** An operator read straight from its JSON */
class GenericParticleOperator : public ParticleOperatorBase { };

class MovementOperator : public ParticleOperatorBase {
public:
    MovementOperator (UserSettingUniquePtr drag, UserSettingUniquePtr gravity) :
	drag (std::move (drag)), gravity (std::move (gravity)) { }
    UserSettingUniquePtr drag;
    UserSettingUniquePtr gravity;
};

class AngularMovementOperator : public ParticleOperatorBase {
public:
    AngularMovementOperator (UserSettingUniquePtr drag, UserSettingUniquePtr force) :
	drag (std::move (drag)), force (std::move (force)) { }
    UserSettingUniquePtr drag;
    UserSettingUniquePtr force;
};

class AlphaFadeOperator : public ParticleOperatorBase {
public:
    AlphaFadeOperator (UserSettingUniquePtr fadeInTime, UserSettingUniquePtr fadeOutTime) :
	fadeInTime (std::move (fadeInTime)), fadeOutTime (std::move (fadeOutTime)) { }
    UserSettingUniquePtr fadeInTime;
    UserSettingUniquePtr fadeOutTime;
};

class SizeChangeOperator : public ParticleOperatorBase {
public:
    SizeChangeOperator (
	UserSettingUniquePtr startTime, UserSettingUniquePtr endTime, UserSettingUniquePtr startValue,
	UserSettingUniquePtr endValue
    ) :
	startTime (std::move (startTime)), endTime (std::move (endTime)), startValue (std::move (startValue)),
	endValue (std::move (endValue)) { }
    UserSettingUniquePtr startTime;
    UserSettingUniquePtr endTime;
    UserSettingUniquePtr startValue;
    UserSettingUniquePtr endValue;
};

class AlphaChangeOperator : public ParticleOperatorBase {
public:
    AlphaChangeOperator (
	UserSettingUniquePtr startTime, UserSettingUniquePtr endTime, UserSettingUniquePtr startValue,
	UserSettingUniquePtr endValue
    ) :
	startTime (std::move (startTime)), endTime (std::move (endTime)), startValue (std::move (startValue)),
	endValue (std::move (endValue)) { }
    UserSettingUniquePtr startTime;
    UserSettingUniquePtr endTime;
    UserSettingUniquePtr startValue;
    UserSettingUniquePtr endValue;
};

class ColorChangeOperator : public ParticleOperatorBase {
public:
    ColorChangeOperator (
	UserSettingUniquePtr startTime, UserSettingUniquePtr endTime, UserSettingUniquePtr startValue,
	UserSettingUniquePtr endValue
    ) :
	startTime (std::move (startTime)), endTime (std::move (endTime)), startValue (std::move (startValue)),
	endValue (std::move (endValue)) { }
    UserSettingUniquePtr startTime;
    UserSettingUniquePtr endTime;
    UserSettingUniquePtr startValue;
    UserSettingUniquePtr endValue;
};

class TurbulenceOperator : public ParticleOperatorBase {
public:
    TurbulenceOperator (
	UserSettingUniquePtr scale, UserSettingUniquePtr speedMin, UserSettingUniquePtr speedMax,
	UserSettingUniquePtr timeScale, UserSettingUniquePtr mask, UserSettingUniquePtr phaseMin,
	UserSettingUniquePtr phaseMax, UserSettingUniquePtr audioProcessingMode,
	UserSettingUniquePtr audioProcessingBounds, UserSettingUniquePtr audioProcessingExponent,
	UserSettingUniquePtr audioProcessingFrequencyStart, UserSettingUniquePtr audioProcessingFrequencyEnd
    ) :
	scale (std::move (scale)), speedMin (std::move (speedMin)), speedMax (std::move (speedMax)),
	timeScale (std::move (timeScale)), mask (std::move (mask)), phaseMin (std::move (phaseMin)),
	phaseMax (std::move (phaseMax)), audioProcessingMode (std::move (audioProcessingMode)),
	audioProcessingBounds (std::move (audioProcessingBounds)),
	audioProcessingExponent (std::move (audioProcessingExponent)),
	audioProcessingFrequencyStart (std::move (audioProcessingFrequencyStart)),
	audioProcessingFrequencyEnd (std::move (audioProcessingFrequencyEnd)) { }
    UserSettingUniquePtr scale;
    UserSettingUniquePtr speedMin;
    UserSettingUniquePtr speedMax;
    UserSettingUniquePtr timeScale;
    UserSettingUniquePtr mask;
    UserSettingUniquePtr phaseMin;
    UserSettingUniquePtr phaseMax;
    UserSettingUniquePtr audioProcessingMode;
    UserSettingUniquePtr audioProcessingBounds;
    UserSettingUniquePtr audioProcessingExponent;
    UserSettingUniquePtr audioProcessingFrequencyStart;
    UserSettingUniquePtr audioProcessingFrequencyEnd;
};

class VortexOperator : public ParticleOperatorBase {
public:
    VortexOperator (
	int controlPoint, int flags, UserSettingUniquePtr axis, UserSettingUniquePtr offset,
	UserSettingUniquePtr distanceInner, UserSettingUniquePtr distanceOuter, UserSettingUniquePtr speedInner,
	UserSettingUniquePtr speedOuter, UserSettingUniquePtr centerForce, UserSettingUniquePtr ringRadius,
	UserSettingUniquePtr ringWidth, UserSettingUniquePtr ringPullDistance, UserSettingUniquePtr ringPullForce,
	UserSettingUniquePtr audioProcessingMode, UserSettingUniquePtr audioProcessingBounds
    ) :
	controlPoint (controlPoint), flags (flags), axis (std::move (axis)), offset (std::move (offset)),
	distanceInner (std::move (distanceInner)), distanceOuter (std::move (distanceOuter)),
	speedInner (std::move (speedInner)), speedOuter (std::move (speedOuter)), centerForce (std::move (centerForce)),
	ringRadius (std::move (ringRadius)), ringWidth (std::move (ringWidth)),
	ringPullDistance (std::move (ringPullDistance)), ringPullForce (std::move (ringPullForce)),
	audioProcessingMode (std::move (audioProcessingMode)),
	audioProcessingBounds (std::move (audioProcessingBounds)) { }
    int controlPoint;
    int flags; // 1 = infinite axis, 2 = maintain distance to center, 4 = ring shape
    UserSettingUniquePtr axis;
    UserSettingUniquePtr offset;
    UserSettingUniquePtr distanceInner; // Standard vortex inner radius
    UserSettingUniquePtr distanceOuter; // Standard vortex outer radius
    UserSettingUniquePtr speedInner;
    UserSettingUniquePtr speedOuter;
    UserSettingUniquePtr centerForce; // Strength to pull particles toward center
    UserSettingUniquePtr ringRadius; // Ring mode: radius of the ring
    UserSettingUniquePtr ringWidth; // Ring mode: width of the ring
    UserSettingUniquePtr ringPullDistance; // Ring mode: distance at which ring attracts particles
    UserSettingUniquePtr ringPullForce; // Ring mode: strength of ring attraction
    UserSettingUniquePtr audioProcessingMode;
    UserSettingUniquePtr audioProcessingBounds;
};

class ControlPointAttractOperator : public ParticleOperatorBase {
public:
    ControlPointAttractOperator (
	int controlPoint, UserSettingUniquePtr origin, UserSettingUniquePtr scale, UserSettingUniquePtr threshold
    ) :
	controlPoint (controlPoint), origin (std::move (origin)), scale (std::move (scale)),
	threshold (std::move (threshold)) { }
    int controlPoint;
    UserSettingUniquePtr origin;
    UserSettingUniquePtr scale;
    UserSettingUniquePtr threshold;
};

class OscillateAlphaOperator : public ParticleOperatorBase {
public:
    OscillateAlphaOperator (
	UserSettingUniquePtr frequencyMin, UserSettingUniquePtr frequencyMax, UserSettingUniquePtr scaleMin,
	UserSettingUniquePtr scaleMax, UserSettingUniquePtr phaseMin, UserSettingUniquePtr phaseMax
    ) :
	frequencyMin (std::move (frequencyMin)), frequencyMax (std::move (frequencyMax)),
	scaleMin (std::move (scaleMin)), scaleMax (std::move (scaleMax)), phaseMin (std::move (phaseMin)),
	phaseMax (std::move (phaseMax)) { }
    UserSettingUniquePtr frequencyMin;
    UserSettingUniquePtr frequencyMax;
    UserSettingUniquePtr scaleMin;
    UserSettingUniquePtr scaleMax;
    UserSettingUniquePtr phaseMin;
    UserSettingUniquePtr phaseMax;
};

class OscillateSizeOperator : public ParticleOperatorBase {
public:
    OscillateSizeOperator (
	UserSettingUniquePtr frequencyMin, UserSettingUniquePtr frequencyMax, UserSettingUniquePtr scaleMin,
	UserSettingUniquePtr scaleMax, UserSettingUniquePtr phaseMin, UserSettingUniquePtr phaseMax
    ) :
	frequencyMin (std::move (frequencyMin)), frequencyMax (std::move (frequencyMax)),
	scaleMin (std::move (scaleMin)), scaleMax (std::move (scaleMax)), phaseMin (std::move (phaseMin)),
	phaseMax (std::move (phaseMax)) { }
    UserSettingUniquePtr frequencyMin;
    UserSettingUniquePtr frequencyMax;
    UserSettingUniquePtr scaleMin;
    UserSettingUniquePtr scaleMax;
    UserSettingUniquePtr phaseMin;
    UserSettingUniquePtr phaseMax;
};

class OscillatePositionOperator : public ParticleOperatorBase {
public:
    OscillatePositionOperator (
	UserSettingUniquePtr frequencyMin, UserSettingUniquePtr frequencyMax, UserSettingUniquePtr scaleMin,
	UserSettingUniquePtr scaleMax, UserSettingUniquePtr phaseMin, UserSettingUniquePtr phaseMax,
	UserSettingUniquePtr mask
    ) :
	frequencyMin (std::move (frequencyMin)), frequencyMax (std::move (frequencyMax)),
	scaleMin (std::move (scaleMin)), scaleMax (std::move (scaleMax)), phaseMin (std::move (phaseMin)),
	phaseMax (std::move (phaseMax)), mask (std::move (mask)) { }
    UserSettingUniquePtr frequencyMin;
    UserSettingUniquePtr frequencyMax;
    UserSettingUniquePtr scaleMin;
    UserSettingUniquePtr scaleMax;
    UserSettingUniquePtr phaseMin;
    UserSettingUniquePtr phaseMax;
    UserSettingUniquePtr mask;
};

using ParticleOperatorUniquePtr = std::unique_ptr<ParticleOperatorBase>;

/**
 * Particle renderer configuration
 */
struct ParticleRenderer {
    std::string name;
    float length;
    float maxLength;
    float minLength;
    float subdivision;
    float segments; // ropetrail: number of history segments per particle
    float uvScale;
    bool uvScrolling;
    bool uvSmoothing; // rope only: reduces flickering when lifetimes are identical
    bool fadeAlpha; // ropetrail: fade alpha along trail
    bool fadeSize; // ropetrail: fade size along trail
};

/**
 * Child particle system
 */
struct ParticleChild {
    std::string type;
    std::string name;
    int maxCount;
    int controlPointStartIndex;
    float probability;
    glm::vec3 angles;
    glm::vec3 origin;
    glm::vec3 scale;
    std::string particleFile;
    /** The child system as a layer of its own, hanging off the parent's (null when it cannot be loaded) */
    std::shared_ptr<class Particle> definition;
};

/**
 * Instance override values
 */
struct ParticleInstanceOverride {
    UserSettingUniquePtr enabled;
    UserSettingUniquePtr alpha;
    UserSettingUniquePtr size;
    UserSettingUniquePtr lifetime;
    UserSettingUniquePtr rate;
    UserSettingUniquePtr speed;
    UserSettingUniquePtr count;
    UserSettingUniquePtr color; // Replaces particle color
    UserSettingUniquePtr colorn; // Multiplies particle color
    /** Control point positions set by the layer (`controlpoint0` to `controlpoint7`) */
    std::map<int, glm::vec3> controlPoints;
};

struct ParticleData {
    /** Position and transformation */
    UserSettingUniquePtr scale;
    UserSettingUniquePtr angles;
    UserSettingUniquePtr visible;

    /** Parallax depth */
    UserSettingUniquePtr parallaxDepth;

    /** Reference to particle definition file */
    std::string particleFile;

    /** Particle system configuration */
    std::string animationMode;
    float sequenceMultiplier;
    uint32_t maxCount;
    /** Seconds the system is run on before it is first shown */
    float startTime;
    uint32_t flags;
    /** Settings left out take pixel-sized defaults (orthographic scenes) rather than unit-sized ones */
    bool pixelScale = true;

    /** Material for rendering */
    ModelUniquePtr material;

    /** Emitters, initializers, operators, renderers */
    std::vector<ParticleEmitter> emitters;
    std::vector<ParticleInitializerUniquePtr> initializers;
    std::vector<ParticleOperatorUniquePtr> operators;
    std::vector<ParticleRenderer> renderers;
    std::vector<ParticleControlPoint> controlPoints;
    std::vector<ParticleChild> children;

    /** Instance override */
    ParticleInstanceOverride instanceOverride;
};

class Particle : public Object, public ParticleData {
public:
    explicit Particle (ObjectData data, ParticleData particleData) noexcept :
	Object (std::move (data)), ParticleData (std::move (particleData)) { };
    ~Particle () override = default;
};

/**
 * Text object data. Script-driven text keeps the script source; the script
 * engine replaces the value at run time.
 */
struct TextData {
    /** Initial text content to render (for scripted text, this is the `value` placeholder) */
    UserSettingUniquePtr text;
    /** Font reference from scene (e.g. "fonts/VCR_OSD_MONO.ttf" or "systemfont_arial") */
    std::string font;
    /** Font size in points, optionally bound to a user setting or script */
    UserSettingUniquePtr pointSize;
    /** Bounding box size */
    glm::vec2 size;
    /** Scale (x, y, z) */
    UserSettingUniquePtr scale;
    /** Text color as linear-space RGB */
    UserSettingUniquePtr color;
    /** Alpha multiplier */
    UserSettingUniquePtr alpha;
    /** Whether the text is visible */
    UserSettingUniquePtr visible;
    /** Horizontal alignment: "left", "center", "right" */
    std::string alignment;
    /** Vertical alignment: "top", "center", "bottom" */
    std::string verticalalign;
    /** Padding inside the bounding box (x, y). WE writes this either as a "x y" string or as a
     *  bare scalar meaning both axes; JsonExtensions::get<vec> accepts both forms. */
    glm::vec2 padding;
    /** Which point of the bounding box sits at the origin ("center", "topright", "left", ...) */
    std::string anchor;
    /**
     * Text with effects draws its glyphs into its own render target (named targetName, targetSize
     * pixels) and is composited by this image layer, which runs the text's effect chain
     * (Wallpaper Engine renders text layers through effects the same way). Null without effects.
     */
    std::unique_ptr<class Image> effectLayer;
    std::string targetName;
    glm::ivec2 targetSize = { 0, 0 };
    /**
     * Wallpaper Engine's text styles; every one can be bound to a user property. Sizes are in
     * text pixels (the size the text is laid out at, before the layer's scale).
     */
    struct Style {
	/** Draw through distance fields even without outline, blur or shadow */
	bool msdf = false;
	UserSettingUniquePtr outline;
	UserSettingUniquePtr outlineThickness;
	UserSettingUniquePtr outlineColor;
	UserSettingUniquePtr blur;
	UserSettingUniquePtr blurSize;
	UserSettingUniquePtr dropShadow;
	UserSettingUniquePtr shadowSize;
	UserSettingUniquePtr shadowOpacity;
	UserSettingUniquePtr shadowColor;
	UserSettingUniquePtr shadowOffset;
	UserSettingUniquePtr background;
	UserSettingUniquePtr backgroundColor;
	UserSettingUniquePtr backgroundBrightness;
    } style = {};
    /** How strongly camera parallax moves the layer (x, y) */
    UserSettingUniquePtr parallaxDepth = nullptr;
    /** Rotation about x, y and z in radians */
    UserSettingUniquePtr angles = nullptr;
    /** Extra advance after every glyph (x) and extra line height (y), in text pixels */
    glm::vec2 spacing = glm::vec2 (0.0f);
    /** Rows wider than this are wrapped when `limitWidth` is set */
    float maxWidth = 500.0f;
    /** At most this many rows are kept when `limitRows` is set */
    int maxRows = 1;
    bool limitWidth = false;
    bool limitRows = false;
    bool limitUseEllipsis = false;
    bool blockAlign = false;
};

class Text : public Object, public TextData {
public:
    explicit Text (ObjectData data, TextData textData) noexcept :
	Object (std::move (data)), TextData (std::move (textData)) { };
    ~Text () override = default;
};

/** A 3D model placed in the scene */
struct ModelLayerData {
    /** The compiled model file */
    std::string filename;
    /** Which of the model's material sets is used */
    int skin = 0;
    Parsers::MdlFile mesh;
    /** One per mesh of `mesh`, for the chosen skin; null when the material cannot be read */
    std::vector<MaterialUniquePtr> materials;
    /** In a flat scene: drawn with depth, so that turning it shows it from the side */
    bool perspective = false;
    /** Whether an animation may move the whole model (kept for scripts: no root motion is played yet) */
    bool rootMotion = true;
    /** The animations playing on the model, as the scene starts them */
    std::vector<ImageAnimationLayerUniquePtr> animationLayers;
};

class ModelLayer : public Object, public ModelLayerData {
public:
    explicit ModelLayer (ObjectData data, ModelLayerData modelData) noexcept :
	Object (std::move (data)), ModelLayerData (std::move (modelData)) { }
    ~ModelLayer () override = default;
};

/** A light of a 3D scene */
struct LightData {
    /** "point" (the kind older scenes have), "lpoint", "lspot", "ltube" or "ldirectional" */
    std::string kind;
    UserSettingUniquePtr color;
    UserSettingUniquePtr intensity;
    UserSettingUniquePtr radius;
    UserSettingUniquePtr exponent;
    UserSettingUniquePtr innerCone;
    UserSettingUniquePtr outerCone;
    /** Tube lights: the far end of the tube, in the light's own space */
    UserSettingUniquePtr controlPoint;
    /** The light shines through a picture: the texture's name */
    bool useCookie = false;
    std::string cookie = "cookie/flashlight1";
    /** The light shows in the air it passes through */
    bool castVolumetrics = false;
    /** How thick that air is, and how fast the glow falls off */
    UserSettingUniquePtr density;
    UserSettingUniquePtr volumetricsExponent;
    /** Directional lights: how wide an area each of the three shadow maps covers */
    float cascadeDistance[3] = { 3.0f, 10.0f, 100.0f };
    float lightSourceSize = 0.0f;
    /** Which of the four lights older shaders know this one is */
    int slot = 0;
};

class Light : public Object, public LightData {
public:
    explicit Light (ObjectData data, LightData lightData) noexcept :
	Object (std::move (data)), LightData (std::move (lightData)) { }
    ~Light () override = default;
};

/** A camera placed in the scene: the last visible one is what the scene is seen through */
/**
 * One of a camera layer's own paths (its `path` file): animated eye, centre and up (three channels each),
 * zoom and fov (one channel), all with the path's animation options. A missing track keeps the layer's
 * own value.
 */
struct CameraLayerPath {
    std::shared_ptr<KeyframeAnimation> eye;
    std::shared_ptr<KeyframeAnimation> center;
    std::shared_ptr<KeyframeAnimation> up;
    std::shared_ptr<KeyframeAnimation> zoom;
    std::shared_ptr<KeyframeAnimation> fov;
    /** The track that sets the path's timing (all share the options) */
    [[nodiscard]] const KeyframeAnimation* timing () const {
	for (const auto* track : { eye.get (), center.get (), up.get (), zoom.get (), fov.get () }) {
	    if (track != nullptr) {
		return track;
	    }
	}
	return nullptr;
    }
};

struct CameraLayerData {
    /** Angle of view in degrees (3D scenes) */
    UserSettingUniquePtr fov;
    /** Magnification (2D scenes) */
    UserSettingUniquePtr zoom;
    /** How the layer's own paths follow each other: "random" (Wallpaper Engine's first value) or "sequential" */
    std::string queueMode = "random";
    /** The layer's own paths, played one after another while it is the active camera */
    std::vector<CameraLayerPath> paths = {};
};

class CameraLayer : public Object, public CameraLayerData {
public:
    explicit CameraLayer (ObjectData data, CameraLayerData cameraData) noexcept :
	Object (std::move (data)), CameraLayerData (std::move (cameraData)) { }
    ~CameraLayer () override = default;
};

/** A picture that always faces the camera and shows only while its place is not hidden (a sun) */
struct SpriteLayerData {
    MaterialUniquePtr material;
};

class SpriteLayer : public Object, public SpriteLayerData {
public:
    explicit SpriteLayer (ObjectData data, SpriteLayerData spriteData) noexcept :
	Object (std::move (data)), SpriteLayerData (std::move (spriteData)) { }
    ~SpriteLayer () override = default;
};
} // namespace WallpaperEngine::Data::Model
