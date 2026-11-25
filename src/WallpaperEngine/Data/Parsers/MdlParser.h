#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include <glm/glm.hpp>

namespace WallpaperEngine::Data::Parsers {
/** One value every vertex of a mesh carries, and where it is inside a vertex */
struct MdlAttribute {
    /** The name shaders know it by (`a_Position`, `a_Normal`, ...) */
    const char* name;
    /** Floats, or for `a_BlendIndices` unsigned integers */
    int components;
    int offset;
    bool integer;
};

struct MdlMesh {
    /** The material file of every skin; a model layer picks one with "skin" */
    std::vector<std::string> materials;
    uint32_t flags = 0;
    /** Which values a vertex carries (see `MdlParser::layout`) */
    uint32_t vertexFlags = 0;
    /** Bytes per vertex */
    uint32_t stride = 0;
    std::vector<uint8_t> vertices;
    /** Triangle list; 16-bit unless `wideIndices` */
    std::vector<uint8_t> indices;
    bool wideIndices = false;
    bool hasBounds = false;
    glm::vec3 boundsMin = glm::vec3 (0.0f);
    glm::vec3 boundsMax = glm::vec3 (0.0f);

    [[nodiscard]] size_t vertexCount () const { return this->stride > 0 ? this->vertices.size () / this->stride : 0; }
    [[nodiscard]] size_t indexCount () const { return this->indices.size () / (this->wideIndices ? 4 : 2); }
};

/** A bone of a model's skeleton */
struct MdlBone {
    std::string name;
    uint32_t flags = 0;
    /** The bone it hangs on; -1 for a bone that hangs on nothing */
    int parent = -1;
    /** Where the bone is in its parent in the mesh as stored: the vertices hang on it from here */
    glm::mat4 bind = glm::mat4 (1.0f);
    /**
     * Where the bone is in its parent when no animation moves it, and what animations that add
     * are measured from. The same as `bind` unless the file gives its own (puppets whose parts
     * are stored apart, as on a sheet, and put together by their bones)
     */
    glm::mat4 pose = glm::mat4 (1.0f);
    /** How the bone may move (limits, physics), as JSON; often empty */
    std::string constraints;
    /** A box that moves with the bone, for telling scripts which part the pointer is on */
    bool hasHitBox = false;
    /** Its whole width, height and depth */
    glm::vec3 hitBoxSize = glm::vec3 (0.0f);
    /** Where it is in the model as stored (its middle and its turn) */
    glm::mat4 hitBox = glm::mat4 (1.0f);
};

/** What one bone does over an animation: a place, a turn and a size for every frame */
struct MdlTrack {
    /** Bit 0: the animation leaves the bone alone */
    uint32_t flags = 0;
    /** Nine numbers per frame: place x y z, turn about x y z (radians), size x y z */
    std::vector<float> samples;
    /** One number per frame, in files from animation version 3 and 6 on; empty when absent */
    std::vector<float> curveA;
    std::vector<float> curveB;
};

struct MdlAnimation {
    uint64_t id = 0;
    std::string name;
    /** "loop", "mirror" (there and back) or "single" */
    std::string mode;
    float fps = 0.0f;
    /** Steps from the first frame to the last: tracks hold one more frame than this */
    uint32_t frames = 0;
    uint32_t flags = 0;
    /** One per bone */
    std::vector<MdlTrack> tracks;
    /** Frames at which scripts are told something, with what they are told */
    std::vector<std::pair<uint32_t, std::string>> events;
};

struct MdlFile {
    int version = 0;
    std::vector<MdlMesh> meshes;
    /** The tagged sections after the meshes (skeleton, animations, ...), by name */
    std::vector<std::string> sections;
    /** The skeleton ("MDLS"); a bone's parent comes before it in well-formed files */
    std::vector<MdlBone> bones;
    /** The animations ("MDLA"); only those whose tracks fit the skeleton and their length */
    std::vector<MdlAnimation> animations;
    /** The box around the whole model, when a script that built the model gave one */
    bool hasBounds = false;
    glm::vec3 boundsMin = glm::vec3 (0.0f);
    glm::vec3 boundsMax = glm::vec3 (0.0f);
};

/**
 * Reads Wallpaper Engine's compiled models (`.mdl`, "MDLV" versions 4 to 23): the meshes, the
 * skeleton and the animations.
 * Never throws on bad data: what cannot be read is zero or missing, and meshes that make no
 * sense (no stride, vertex data that is not a whole number of vertices, indices past the last
 * vertex) are dropped.
 */
class MdlParser {
public:
    [[nodiscard]] static MdlFile parse (std::span<const uint8_t> data);
    /** The values of a vertex with these flags, in the order they are stored */
    [[nodiscard]] static std::vector<MdlAttribute> layout (uint32_t vertexFlags);
    [[nodiscard]] static uint32_t stride (uint32_t vertexFlags);
    /**
     * A mesh from plain numbers, as scripts hand them over. `format` names what every vertex
     * carries, in the order the numbers come: "position" (3 numbers), "normal" (3), "uv" (2),
     * "tangentSigned" (4) and "color" (4). The mesh keeps them in the order compiled models do.
     * Without `indices` every three vertices are a triangle. The bounds are worked out from the
     * positions. False (and `mesh` untouched) when the numbers do not fit the format, the format
     * names something unknown or twice, has no position, or an index is past the last vertex.
     */
    [[nodiscard]] static bool fromBuffers (
	std::span<const float> vertices, std::span<const uint32_t> indices, const std::vector<std::string>& format,
	MdlMesh& mesh
    );
};
} // namespace WallpaperEngine::Data::Parsers
