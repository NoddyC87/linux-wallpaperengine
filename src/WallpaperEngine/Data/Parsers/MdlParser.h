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

struct MdlFile {
    int version = 0;
    std::vector<MdlMesh> meshes;
    /** The tagged sections after the meshes (skeleton, animations, ...), by name; read in R7 */
    std::vector<std::string> sections;
    /** The box around the whole model, when a script that built the model gave one */
    bool hasBounds = false;
    glm::vec3 boundsMin = glm::vec3 (0.0f);
    glm::vec3 boundsMax = glm::vec3 (0.0f);
};

/**
 * Reads Wallpaper Engine's compiled models (`.mdl`, "MDLV" versions 4 to 23): the meshes.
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
