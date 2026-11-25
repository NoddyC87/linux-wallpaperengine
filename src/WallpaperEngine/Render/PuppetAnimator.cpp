#include "PuppetAnimator.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include <glm/gtc/matrix_transform.hpp>

using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::Data::Parsers;

glm::quat PuppetAnimator::fromAngles (const glm::vec3& angles) {
    return glm::angleAxis (angles.z, glm::vec3 (0, 0, 1)) * glm::angleAxis (angles.y, glm::vec3 (0, 1, 0))
	* glm::angleAxis (angles.x, glm::vec3 (1, 0, 0));
}

glm::vec3 PuppetAnimator::toAngles (const glm::quat& rotation) {
    // R = Rz * Ry * Rx: column-major m[column][row]
    const glm::mat3 m = glm::mat3_cast (rotation);
    const float y = std::asin (std::clamp (-m[0][2], -1.0f, 1.0f));
    if (std::abs (m[0][2]) < 0.9999f) {
	return { std::atan2 (m[1][2], m[2][2]), y, std::atan2 (m[0][1], m[0][0]) };
    }
    // straight up or down: the turn about z takes all of it
    return { 0.0f, y, std::atan2 (-m[1][0], m[1][1]) };
}

float PuppetAnimator::frameAt (const MdlAnimation& animation, const double time) {
    const auto last = static_cast<double> (animation.frames);
    if (last <= 0.0) {
	return 0.0f;
    }
    const double frame = std::max (time, 0.0) * animation.fps;
    if (animation.mode == "single") {
	return static_cast<float> (std::min (frame, last));
    }
    if (animation.mode == "mirror") {
	// there and back
	const double there = std::fmod (frame, last * 2.0);
	return static_cast<float> (there <= last ? there : last * 2.0 - there);
    }
    return static_cast<float> (std::fmod (frame, last));
}

PuppetAnimator::Pose PuppetAnimator::sample (const MdlTrack& track, const uint32_t frames, const float frame) {
    const auto read = [&track] (const uint32_t at) {
	Pose pose;
	const float* numbers = track.samples.data () + static_cast<size_t> (at) * 9;
	pose.position = { numbers[0], numbers[1], numbers[2] };
	pose.rotation = fromAngles ({ numbers[3], numbers[4], numbers[5] });
	pose.scale = { numbers[6], numbers[7], numbers[8] };
	return pose;
    };
    if (track.samples.size () < (static_cast<size_t> (frames) + 1) * 9) {
	return {};
    }
    const float clamped = std::clamp (frame, 0.0f, static_cast<float> (frames));
    const auto first = std::min (static_cast<uint32_t> (clamped), frames);
    const uint32_t second = std::min (first + 1, frames);
    const float between = clamped - static_cast<float> (first);
    const Pose a = read (first);
    if (between <= 0.0f || second == first) {
	return a;
    }
    const Pose b = read (second);
    return { glm::mix (a.position, b.position, between), glm::slerp (a.rotation, b.rotation, between),
	     glm::mix (a.scale, b.scale, between) };
}

PuppetAnimator::Pose PuppetAnimator::rest (const MdlBone& bone) { return decompose (bone.pose); }

PuppetAnimator::Pose PuppetAnimator::decompose (const glm::mat4& matrix) {
    Pose pose;
    pose.position = glm::vec3 (matrix[3]);
    glm::mat3 turn (matrix);
    for (int axis = 0; axis < 3; axis++) {
	const float length = glm::length (turn[axis]);
	pose.scale[axis] = length;
	if (length > 1e-9f) {
	    turn[axis] /= length;
	}
    }
    pose.rotation = glm::quat_cast (turn);
    return pose;
}

glm::mat4 PuppetAnimator::matrix (const Pose& pose) {
    return glm::scale (glm::translate (glm::mat4 (1.0f), pose.position) * glm::mat4_cast (pose.rotation), pose.scale);
}

std::vector<glm::mat4> PuppetAnimator::palette (const MdlFile& model, const std::vector<PuppetLayer>& layers) {
    return solve (model, layers).palette;
}

PuppetAnimator::Skeleton
PuppetAnimator::solve (const MdlFile& model, const std::vector<PuppetLayer>& layers, const std::vector<Pose>* base) {
    const size_t count = model.bones.size ();
    std::vector<Pose> resting (count);
    for (size_t i = 0; i < count; i++) {
	resting[i] = rest (model.bones[i]);
    }
    std::vector<Pose> poses = base != nullptr && base->size () == count ? *base : resting;

    for (const auto& layer : layers) {
	if (!layer.visible || layer.blend <= 0.0f) {
	    continue;
	}
	const auto found = std::ranges::find_if (model.animations, [&layer] (const MdlAnimation& animation) {
	    return animation.id == layer.animation;
	});
	if (found == model.animations.end () || found->tracks.size () != count) {
	    continue;
	}
	const float frame = frameAt (*found, layer.time);
	const float blend = std::min (layer.blend, 1.0f);
	for (size_t i = 0; i < count; i++) {
	    if ((found->tracks[i].flags & 1) != 0) {
		continue;
	    }
	    const Pose target = sample (found->tracks[i], found->frames, frame);
	    Pose& pose = poses[i];
	    if (layer.additive) {
		// what the animation changes from rest, on top of what is there
		pose.position += (target.position - resting[i].position) * blend;
		const glm::quat change = target.rotation * glm::inverse (resting[i].rotation);
		pose.rotation = glm::slerp (glm::quat (1.0f, 0.0f, 0.0f, 0.0f), change, blend) * pose.rotation;
		pose.scale *= glm::mix (
		    glm::vec3 (1.0f), target.scale / glm::max (resting[i].scale, glm::vec3 (1e-6f)), blend
		);
	    } else {
		pose.position = glm::mix (pose.position, target.position, blend);
		pose.rotation = glm::slerp (pose.rotation, target.rotation, blend);
		pose.scale = glm::mix (pose.scale, target.scale, blend);
	    }
	}
    }

    return compose (model, std::move (poses));
}

PuppetAnimator::Skeleton PuppetAnimator::compose (const MdlFile& model, std::vector<Pose> local) {
    // where every bone is, at rest and posed; a bone whose parent does not come before it hangs on nothing
    const size_t count = model.bones.size ();
    Skeleton out;
    std::vector<glm::mat4> atRest (count);
    out.world.resize (count);
    out.palette.resize (count);
    for (size_t i = 0; i < count && i < local.size (); i++) {
	const int parent = model.bones[i].parent;
	const bool hangs = parent >= 0 && static_cast<size_t> (parent) < i;
	atRest[i] = hangs ? atRest[parent] * model.bones[i].bind : model.bones[i].bind;
	out.world[i] = hangs ? out.world[parent] * matrix (local[i]) : matrix (local[i]);
	out.palette[i] = out.world[i] * glm::inverse (atRest[i]);
    }
    out.local = std::move (local);
    return out;
}

std::vector<float> PuppetAnimator::skin (const MdlMesh& mesh, const std::vector<glm::mat4>& palette) {
    const size_t count = mesh.vertexCount ();
    std::vector<float> out (count * 3);
    int indices = -1, weights = -1;
    for (const auto& attribute : MdlParser::layout (mesh.vertexFlags)) {
	if (std::strcmp (attribute.name, "a_BlendIndices") == 0) {
	    indices = attribute.offset;
	} else if (std::strcmp (attribute.name, "a_BlendWeights") == 0) {
	    weights = attribute.offset;
	}
    }
    for (size_t vertex = 0; vertex < count; vertex++) {
	const uint8_t* data = mesh.vertices.data () + vertex * mesh.stride;
	glm::vec3 position;
	std::memcpy (&position, data, sizeof (position));
	glm::vec3 moved = position;
	if (indices >= 0 && weights >= 0 && !palette.empty ()) {
	    uint32_t bone[4];
	    float weight[4];
	    std::memcpy (bone, data + indices, sizeof (bone));
	    std::memcpy (weight, data + weights, sizeof (weight));
	    glm::vec3 sum (0.0f);
	    float total = 0.0f;
	    for (int k = 0; k < 4; k++) {
		if (weight[k] <= 0.0f || bone[k] >= palette.size ()) {
		    continue;
		}
		sum += glm::vec3 (palette[bone[k]] * glm::vec4 (position, 1.0f)) * weight[k];
		total += weight[k];
	    }
	    if (total > 0.0f) {
		// what is left of a vertex's weights keeps it where it is
		moved = sum + position * std::max (1.0f - total, 0.0f);
	    }
	}
	std::memcpy (out.data () + vertex * 3, &moved, sizeof (moved));
    }
    return out;
}

std::vector<uint8_t> PuppetAnimator::skinVertices (const MdlMesh& mesh, const std::vector<glm::mat4>& palette) {
    std::vector<uint8_t> out = mesh.vertices;
    int position = -1, normal = -1, tangent = -1, indices = -1, weights = -1;
    for (const auto& attribute : MdlParser::layout (mesh.vertexFlags)) {
	const std::string name = attribute.name;
	if (name == "a_Position") {
	    position = attribute.offset;
	} else if (name == "a_Normal") {
	    normal = attribute.offset;
	} else if (name == "a_Tangent4") {
	    tangent = attribute.offset;
	} else if (name == "a_BlendIndices") {
	    indices = attribute.offset;
	} else if (name == "a_BlendWeights") {
	    weights = attribute.offset;
	}
    }
    if (position < 0 || indices < 0 || weights < 0 || palette.empty ()) {
	return out;
    }
    const size_t count = mesh.vertexCount ();
    for (size_t vertex = 0; vertex < count; vertex++) {
	uint8_t* data = out.data () + vertex * mesh.stride;
	uint32_t bone[4];
	float weight[4];
	std::memcpy (bone, data + indices, sizeof (bone));
	std::memcpy (weight, data + weights, sizeof (weight));
	glm::mat4 blended (0.0f);
	float total = 0.0f;
	for (int k = 0; k < 4; k++) {
	    if (weight[k] <= 0.0f || bone[k] >= palette.size ()) {
		continue;
	    }
	    blended += palette[bone[k]] * weight[k];
	    total += weight[k];
	}
	if (total <= 0.0f) {
	    continue;
	}
	// what is left of a vertex's weights keeps it where it is
	blended += glm::mat4 (1.0f) * std::max (1.0f - total, 0.0f);
	const auto move = [data, &blended] (const int offset, const float w) {
	    glm::vec3 value;
	    std::memcpy (&value, data + offset, sizeof (value));
	    value = glm::vec3 (blended * glm::vec4 (value, w));
	    if (w == 0.0f && glm::length (value) > 1e-12f) {
		value = glm::normalize (value);
	    }
	    std::memcpy (data + offset, &value, sizeof (value));
	};
	move (position, 1.0f);
	if (normal >= 0) {
	    move (normal, 0.0f);
	}
	if (tangent >= 0) {
	    move (tangent, 0.0f);
	}
    }
    return out;
}
