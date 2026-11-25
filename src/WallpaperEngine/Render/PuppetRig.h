#pragma once

#include <optional>
#include <string>
#include <vector>

#include "WallpaperEngine/Data/Model/Object.h"
#include "WallpaperEngine/Render/PuppetAnimator.h"

namespace WallpaperEngine::Render {
/**
 * How a bone moves on its own, from the settings the puppet editor stores with it. The setting
 * names are Wallpaper Engine's; what each number does here is inferred (no sample with a capture).
 */
struct BonePhysics {
    /** The bone swings about its joint ("r") and its joint gives way ("t") */
    bool rotation = false;
    bool translation = false;
    float rotationStiffness = 0.0f; // rs
    float rotationFriction = 0.0f; // rf (0-100)
    float rotationInertia = 0.0f; // ri (-100-100)
    float translationStiffness = 0.0f; // ts
    float translationFriction = 0.0f; // tf (0-100)
    float translationInertia = 0.0f; // ti (-100-100)
    bool gravity = false; // ge
    glm::vec3 gravityDirection = glm::vec3 (0.0f, -1.0f, 0.0f); // gd
    float mass = 100.0f; // m
    /** The bone's end in its own space, where the swing is felt */
    glm::vec3 tip = glm::vec3 (100.0f, 0.0f, 0.0f); // tp, scaled by tm / 100
    bool limitAngles = false; // la
    glm::vec3 angleMin = glm::vec3 (0.0f); // lamin (radians)
    glm::vec3 angleMax = glm::vec3 (0.0f); // lamax
    bool limitTranslation = false; // lt
    float translationMax = 100.0f; // ltmax
    glm::bvec3 translationAxes = glm::bvec3 (true); // tax, tay, taz

    /** The settings of a bone; nothing when the bone does not move on its own */
    [[nodiscard]] static std::optional<BonePhysics> parse (const std::string& json);
};

/**
 * The animation layers playing on one puppet or animated model, and what scripts did to its
 * bones. Stepped once a frame; afterwards it holds the posed skeleton and what happened during
 * the step (animation events passed, layers that reached their end).
 */
class PuppetRig {
public:
    /** One animation layer: made by the scene (its values follow the scene's settings) or by a script */
    struct Layer {
	/** Stays the same for as long as the layer lives: scripts hold layers by it */
	int serial = 0;
	std::string name;
	bool additive = false;
	bool blendIn = false;
	bool blendOut = false;
	/** Seconds a fade in or out takes; at most half the animation */
	float blendTime = 0.5f;
	bool playing = true;
	/** Removed once it reaches its end (playSingleAnimation) */
	bool single = false;
	/** Seconds into the animation, its rate counted in */
	double time = 0.0;

	[[nodiscard]] uint64_t animation () const;
	[[nodiscard]] float rate () const;
	[[nodiscard]] float blend () const;
	[[nodiscard]] bool visible () const;
	void setAnimation (uint64_t animation);
	void setRate (float rate);
	void setBlend (float blend);
	void setVisible (bool visible);

	/** The scene's settings behind a layer the scene made; null for script-made ones */
	const Data::Model::ImageAnimationLayer* source = nullptr;

    private:
	friend class PuppetRig;
	uint64_t m_animation = 0;
	float m_rate = 1.0f;
	float m_blend = 1.0f;
	bool m_visible = true;
	/** Whether the step has seen it yet: events on its first frame are passed on its first step */
	bool m_started = false;
    };

    /** Something scripts are told about after a step */
    struct Event {
	enum class Kind { Animation, Ended };
	Kind kind = Kind::Animation;
	int layer = 0;
	std::string name;
	double frame = 0.0;
    };

    /** How a layer is made by a script: `createAnimationLayer` and `playSingleAnimation` */
    struct Config {
	uint64_t animation = 0;
	std::string name;
	float rate = 1.0f;
	float blend = 1.0f;
	bool visible = true;
	bool additive = false;
	bool blendIn = false;
	bool blendOut = false;
	float blendTime = 0.5f;
	bool single = false;
	/** Before the trailing additive layers instead of at the end */
	bool autosort = false;
	/** Where in the list, when no autosort; the end when not given */
	std::optional<size_t> index;
    };

    PuppetRig (
	const Data::Parsers::MdlFile& model, const std::vector<Data::Model::ImageAnimationLayerUniquePtr>& layers
    );

    [[nodiscard]] const Data::Parsers::MdlFile& model () const { return this->m_model; }
    /** Whether there is anything to move */
    [[nodiscard]] bool animated () const { return !this->m_model.bones.empty (); }
    /** Nothing plays and nothing changed since the skeleton was last posed: the mesh can stay as it is */
    [[nodiscard]] bool idle () const { return this->m_layers.empty () && this->m_solved && this->m_physics.empty (); }

    /** Plays the layers on by `seconds`, poses the skeleton and notes the events passed */
    void step (double seconds);
    [[nodiscard]] const PuppetAnimator::Skeleton& skeleton ();
    /** What happened in the steps since the last call */
    [[nodiscard]] std::vector<Event> takeEvents ();

    [[nodiscard]] std::vector<Layer>& layers () { return this->m_layers; }
    [[nodiscard]] Layer* find (int serial);
    /** A layer by its name, or failing that its animation's name; null when none has it */
    [[nodiscard]] Layer* findNamed (const std::string& name);
    [[nodiscard]] Layer* create (const Config& config);
    bool destroy (int serial);
    /** An animation of the model by its name or its id written as a number; null when none */
    [[nodiscard]] const Data::Parsers::MdlAnimation* findAnimation (const std::string& nameOrId) const;
    [[nodiscard]] const Data::Parsers::MdlAnimation* animationOf (const Layer& layer) const;

    /** Seconds a layer's animation lasts from its first frame to its last */
    [[nodiscard]] double duration (const Layer& layer) const;
    /** The frame a layer is at */
    [[nodiscard]] double frame (const Layer& layer) const;
    void setFrame (Layer& layer, double frame);
    /** How much of a layer shows now: its blend, faded in and out */
    [[nodiscard]] float weight (Layer& layer) const;

    /** A bone by its name or number written as text; -1 when there is none */
    [[nodiscard]] int bone (const std::string& nameOrIndex) const;
    /** Gives a bone its own pose in its parent: kept, and animations that move the bone play over it */
    void setLocalPose (int bone, const PuppetAnimator::Pose& pose);
    /** Puts a bone at a place in the model by giving it the pose in its parent that does that */
    void setWorldTransform (int bone, const glm::mat4& transform);

    /** Whether any bone moves on its own */
    [[nodiscard]] bool hasPhysics () const { return !this->m_physics.empty (); }
    /** A push to a bone's swing (its end, in model units a second) and its joint; -1: every bone */
    void impulse (int bone, const glm::vec3& push, const glm::vec3& turn);
    /** Bones that move on their own start again from where the animations put them; -1: every bone */
    void resetPhysics (int bone);
    /** The bone whose hit box holds a point of the model; -1 for none */
    [[nodiscard]] int hitBone (const glm::vec2& point);

private:
    void solve ();
    /** Moves the bones that move on their own by `seconds`, over the pose the animations gave */
    void simulate (double seconds);

    /** What a bone that moves on its own is doing */
    struct Motion {
	int bone = 0;
	BonePhysics settings;
	bool started = false;
	/** Its end, where it is and how fast it goes (model units) */
	glm::vec3 tip = glm::vec3 (0.0f);
	glm::vec3 tipSpeed = glm::vec3 (0.0f);
	/** How far its joint is pushed from where the animations put it, and how fast it goes */
	glm::vec3 shift = glm::vec3 (0.0f);
	glm::vec3 shiftSpeed = glm::vec3 (0.0f);
	/** Where the animations put its joint the last two steps */
	glm::vec3 joint = glm::vec3 (0.0f);
	glm::vec3 jointSpeed = glm::vec3 (0.0f);
    };
    std::vector<Motion> m_physics;

    const Data::Parsers::MdlFile& m_model;
    std::vector<Layer> m_layers;
    /** The poses layers start from: rest, changed by scripts */
    std::vector<PuppetAnimator::Pose> m_base;
    PuppetAnimator::Skeleton m_skeleton;
    bool m_solved = false;
    std::vector<Event> m_events;
    int m_nextSerial = 1;
};
} // namespace WallpaperEngine::Render
