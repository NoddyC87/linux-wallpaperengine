#pragma once

#include <optional>
#include <string>
#include <vector>

#include "WallpaperEngine/Data/Model/Object.h"
#include "WallpaperEngine/Render/PuppetAnimator.h"

namespace WallpaperEngine::Render {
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
    [[nodiscard]] bool idle () const { return this->m_layers.empty () && this->m_solved; }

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

private:
    void solve ();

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
