#pragma once

#include <cstdint>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "WallpaperEngine/Data/Parsers/MdlParser.h"

namespace WallpaperEngine::Render {
/** One animation playing on a puppet, as the scene's layer of it says */
struct PuppetLayer {
    /** Which animation of the model, by its id */
    uint64_t animation = 0;
    /** How much of it shows: 0 nothing, 1 all */
    float blend = 1.0f;
    /** Added on top of what plays below it, instead of taking its place */
    bool additive = false;
    bool visible = true;
    /** Seconds it has played (its rate is already counted in) */
    double time = 0.0;
};

/**
 * Poses a model's skeleton from the animations playing on it and moves a mesh's vertices with
 * the bones they hang on.
 */
class PuppetAnimator {
public:
    /** A bone's place, turn and size in its parent */
    struct Pose {
	glm::vec3 position = glm::vec3 (0.0f);
	glm::quat rotation = glm::quat (1.0f, 0.0f, 0.0f, 0.0f);
	glm::vec3 scale = glm::vec3 (1.0f);
    };

    /** The frame an animation is at after `time` seconds, counted from its first: fractions lie between frames */
    [[nodiscard]] static float frameAt (const Data::Parsers::MdlAnimation& animation, double time);
    /** What a bone does at a frame of an animation */
    [[nodiscard]] static Pose sample (const Data::Parsers::MdlTrack& track, uint32_t frames, float frame);
    /** A bone's pose when no animation moves it */
    [[nodiscard]] static Pose rest (const Data::Parsers::MdlBone& bone);
    [[nodiscard]] static glm::mat4 matrix (const Pose& pose);
    /** A matrix taken apart into place, turn and size (no shear) */
    [[nodiscard]] static Pose decompose (const glm::mat4& matrix);
    /** Turns about x, then y, then z, in radians, as a turn; and back */
    [[nodiscard]] static glm::quat fromAngles (const glm::vec3& angles);
    [[nodiscard]] static glm::vec3 toAngles (const glm::quat& rotation);

    /** The whole skeleton posed */
    struct Skeleton {
	/** Every bone's pose in its parent */
	std::vector<Pose> local;
	/** Every bone's place in the model */
	std::vector<glm::mat4> world;
	/** Every bone's move from rest, for skinning */
	std::vector<glm::mat4> palette;
    };
    /**
     * Poses the skeleton from the animations playing on it. Layers are taken in order, each over
     * the ones before; they start from `base` (one pose per bone) when given, else from rest.
     */
    /** Every bone's place in the model and its move for skinning, from the bones' poses */
    [[nodiscard]] static Skeleton compose (const Data::Parsers::MdlFile& model, std::vector<Pose> local);
    [[nodiscard]] static Skeleton solve (
	const Data::Parsers::MdlFile& model, const std::vector<PuppetLayer>& layers,
	const std::vector<Pose>* base = nullptr
    );
    /**
     * For every bone, how it moves what hangs on it: from where a vertex is at rest to where the
     * layers' animations put it. Layers are taken in order, each over the ones before.
     */
    [[nodiscard]] static std::vector<glm::mat4>
    palette (const Data::Parsers::MdlFile& model, const std::vector<PuppetLayer>& layers);
    /**
     * A mesh's vertex places moved by the bones (x y z per vertex). Meshes without bone numbers
     * and weights come back as they are.
     */
    [[nodiscard]] static std::vector<float>
    skin (const Data::Parsers::MdlMesh& mesh, const std::vector<glm::mat4>& palette);
    /**
     * A mesh's vertex data as stored, with places, normals and tangents moved by the bones;
     * meshes without bone numbers and weights come back as they are
     */
    [[nodiscard]] static std::vector<uint8_t>
    skinVertices (const Data::Parsers::MdlMesh& mesh, const std::vector<glm::mat4>& palette);
};
} // namespace WallpaperEngine::Render
