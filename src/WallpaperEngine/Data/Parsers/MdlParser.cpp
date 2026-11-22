#include "MdlParser.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>

using namespace WallpaperEngine::Data::Parsers;

namespace {
struct AttributeKind {
    uint32_t flag;
    int bytes;
    const char* name;
    bool integer = false;
};

/** In the order the values are stored inside a vertex */
constexpr AttributeKind Kinds[] = {
    { 0x00000001, 12, "a_Position" },       { 0x00010000, 16, "a_PositionVec4" },
    { 0x02000000, 12, "a_PositionC1" },     { 0x00000002, 12, "a_Normal" },
    { 0x00000004, 16, "a_Tangent4" },       { 0x00800000, 16, "a_BlendIndices", true },
    { 0x01000000, 16, "a_BlendWeights" },   { 0x00000008, 8, "a_TexCoord" },
    { 0x00000010, 12, "a_TexCoordVec3" },   { 0x00000020, 16, "a_TexCoordVec4" },
    { 0x00000040, 8, "a_TexCoordC1" },      { 0x00000080, 12, "a_TexCoordVec3C1" },
    { 0x00000100, 16, "a_TexCoordVec4C1" }, { 0x00000200, 8, "a_TexCoordC2" },
    { 0x00000400, 12, "a_TexCoordVec3C2" }, { 0x00000800, 16, "a_TexCoordVec4C2" },
    { 0x00001000, 8, "a_TexCoordC3" },      { 0x00002000, 12, "a_TexCoordVec3C3" },
    { 0x00004000, 16, "a_TexCoordVec4C3" }, { 0x00020000, 8, "a_TexCoordC4" },
    { 0x00040000, 12, "a_TexCoordVec3C4" }, { 0x00080000, 16, "a_TexCoordVec4C4" },
    { 0x00100000, 8, "a_TexCoordC5" },      { 0x00200000, 12, "a_TexCoordVec3C5" },
    { 0x00400000, 16, "a_TexCoordVec4C5" }, { 0x00008000, 16, "a_Color" },
};

/** Reads past the end give zero and do not move, as in Wallpaper Engine */
class Reader {
public:
    explicit Reader (const std::span<const uint8_t> data) : m_data (data) { }

    [[nodiscard]] size_t left () const { return this->m_data.size () - this->m_at; }

    template <typename T> T value () {
	T result {};
	if (this->left () < sizeof (T)) {
	    return result;
	}
	std::memcpy (&result, this->m_data.data () + this->m_at, sizeof (T));
	this->m_at += sizeof (T);
	return result;
    }

    std::string text () {
	const auto* begin = this->m_data.data () + this->m_at;
	const auto* end = static_cast<const uint8_t*> (std::memchr (begin, 0, this->left ()));
	if (end == nullptr) {
	    this->m_at = this->m_data.size ();
	    return {};
	}
	std::string result (reinterpret_cast<const char*> (begin), static_cast<size_t> (end - begin));
	this->m_at += result.size () + 1;
	return result;
    }

    /** A length and that many bytes; nothing when the length runs past the end */
    std::vector<uint8_t> blob () {
	const auto length = this->value<uint32_t> ();
	if (length > this->left ()) {
	    return {};
	}
	const auto* begin = this->m_data.data () + this->m_at;
	this->m_at += length;
	return { begin, begin + length };
    }

    /** A section's length is where it ends, counted from the start of the file */
    void skipSection () {
	const auto end = this->value<uint32_t> ();
	this->m_at = std::max (this->m_at, std::min<size_t> (end, this->m_data.size ()));
    }

private:
    std::span<const uint8_t> m_data;
    size_t m_at = 0;
};

bool usable (const MdlMesh& mesh) {
    if (mesh.stride == 0 || mesh.vertices.empty () || mesh.vertices.size () % mesh.stride != 0) {
	return false;
    }
    const size_t width = mesh.wideIndices ? 4 : 2;
    // (Wallpaper Engine draws a mesh without indices as plain triangles; no file is known to have one)
    if (mesh.indices.empty () || mesh.indices.size () % width != 0) {
	return false;
    }
    const size_t vertices = mesh.vertexCount ();
    for (size_t at = 0; at < mesh.indices.size (); at += width) {
	uint32_t index = 0;
	std::memcpy (&index, mesh.indices.data () + at, width);
	if (index >= vertices) {
	    return false;
	}
    }
    return true;
}
} // namespace

std::vector<MdlAttribute> MdlParser::layout (const uint32_t vertexFlags) {
    std::vector<MdlAttribute> result;
    int offset = 0;
    for (const auto& kind : Kinds) {
	if ((vertexFlags & kind.flag) == 0) {
	    continue;
	}
	result.push_back ({ kind.name, kind.bytes / 4, offset, kind.integer });
	offset += kind.bytes;
    }
    return result;
}

uint32_t MdlParser::stride (const uint32_t vertexFlags) {
    uint32_t result = 0;
    for (const auto& kind : Kinds) {
	if ((vertexFlags & kind.flag) != 0) {
	    result += kind.bytes;
	}
    }
    return result;
}

bool MdlParser::fromBuffers (
    const std::span<const float> vertices, const std::span<const uint32_t> indices,
    const std::vector<std::string>& format, MdlMesh& mesh
) {
    struct Named {
	const char* name;
	uint32_t flag;
	int floats;
    };
    // in the order compiled models store them
    constexpr Named Known[] = {
	{ "position", 0x1, 3 }, { "normal", 0x2, 3 },   { "tangentSigned", 0x4, 4 },
	{ "uv", 0x8, 2 },       { "color", 0x8000, 4 },
    };
    // where each value is in the numbers given, by its place in `Known`; -1 when it is not there
    int given[std::size (Known)] = { -1, -1, -1, -1, -1 };
    uint32_t flags = 0;
    int floats = 0;
    for (const auto& name : format) {
	size_t kind = 0;
	for (; kind < std::size (Known) && name != Known[kind].name; kind++) { }
	if (kind == std::size (Known) || (flags & Known[kind].flag) != 0) {
	    return false;
	}
	given[kind] = floats;
	flags |= Known[kind].flag;
	floats += Known[kind].floats;
    }
    if ((flags & 0x1) == 0 || vertices.empty () || vertices.size () % static_cast<size_t> (floats) != 0) {
	return false;
    }
    const size_t count = vertices.size () / static_cast<size_t> (floats);
    for (const uint32_t index : indices) {
	if (index >= count) {
	    return false;
	}
    }
    if (indices.size () % 3 != 0 || (indices.empty () && count % 3 != 0)) {
	return false;
    }

    MdlMesh built;
    built.materials = mesh.materials;
    built.flags = mesh.flags;
    built.vertexFlags = flags;
    built.stride = static_cast<uint32_t> (floats) * sizeof (float);
    built.vertices.resize (vertices.size () * sizeof (float));
    auto* out = reinterpret_cast<float*> (built.vertices.data ());
    built.boundsMin = glm::vec3 (vertices[given[0]], vertices[given[0] + 1], vertices[given[0] + 2]);
    built.boundsMax = built.boundsMin;
    for (size_t vertex = 0; vertex < count; vertex++) {
	const float* in = vertices.data () + vertex * static_cast<size_t> (floats);
	for (size_t kind = 0; kind < std::size (Known); kind++) {
	    if (given[kind] < 0) {
		continue;
	    }
	    std::memcpy (out, in + given[kind], sizeof (float) * static_cast<size_t> (Known[kind].floats));
	    out += Known[kind].floats;
	}
	const glm::vec3 position (in[given[0]], in[given[0] + 1], in[given[0] + 2]);
	built.boundsMin = glm::min (built.boundsMin, position);
	built.boundsMax = glm::max (built.boundsMax, position);
    }
    built.hasBounds = true;

    const size_t indexCount = indices.empty () ? count : indices.size ();
    built.wideIndices = count > 65536;
    built.indices.resize (indexCount * (built.wideIndices ? 4 : 2));
    for (size_t i = 0; i < indexCount; i++) {
	const uint32_t index = indices.empty () ? static_cast<uint32_t> (i) : indices[i];
	if (built.wideIndices) {
	    std::memcpy (built.indices.data () + i * 4, &index, 4);
	} else {
	    const auto narrow = static_cast<uint16_t> (index);
	    std::memcpy (built.indices.data () + i * 2, &narrow, 2);
	}
    }
    mesh = std::move (built);
    return true;
}

MdlFile MdlParser::parse (const std::span<const uint8_t> data) {
    MdlFile file;
    Reader reader (data);

    const std::string tag = reader.text ();
    if (tag.size () <= 4 || tag.compare (0, 4, "MDLV") != 0) {
	return file;
    }
    file.version = std::atoi (tag.c_str () + 4);

    const auto globalVertexFlags = reader.value<uint32_t> ();
    const auto skins = reader.value<uint32_t> ();
    const auto meshCount = reader.value<uint32_t> ();

    for (uint32_t i = 0; i < meshCount && reader.left () > 0; i++) {
	MdlMesh mesh;
	for (uint32_t skin = 0; skin < skins && reader.left () > 0; skin++) {
	    mesh.materials.push_back (reader.text ());
	}
	if (file.version >= 4) {
	    mesh.flags = reader.value<uint32_t> ();
	    if ((mesh.flags & 2) != 0) {
		reader.value<uint32_t> ();
	    }
	}
	if (file.version >= 0x11) {
	    for (int axis = 0; axis < 3; axis++) {
		mesh.boundsMin[axis] = reader.value<float> ();
	    }
	    for (int axis = 0; axis < 3; axis++) {
		mesh.boundsMax[axis] = reader.value<float> ();
	    }
	    mesh.hasBounds = true;
	}
	mesh.vertexFlags = file.version >= 0x0f ? reader.value<uint32_t> () : globalVertexFlags;
	mesh.stride = stride (mesh.vertexFlags);
	mesh.wideIndices = (mesh.flags & 1) != 0;
	mesh.vertices = reader.blob ();
	mesh.indices = reader.blob ();
	if (file.version >= 0x15) {
	    if (reader.value<uint8_t> () != 0) {
		reader.value<uint32_t> ();
		reader.blob ();
	    }
	    if (reader.value<uint8_t> () != 0) {
		reader.blob ();
	    }
	}
	if (file.version >= 0x17) {
	    const auto nodes = reader.value<uint32_t> ();
	    for (uint32_t node = 0; node < nodes && reader.left () > 0; node++) {
		reader.value<uint64_t> ();
		reader.text ();
		reader.value<uint32_t> ();
		for (int list = 0; list < 2; list++) {
		    const auto entries = reader.value<uint32_t> ();
		    for (uint32_t entry = 0; entry < entries && reader.left () > 0; entry++) {
			reader.value<uint32_t> ();
		    }
		}
	    }
	}
	if (usable (mesh)) {
	    if (!mesh.hasBounds && (mesh.vertexFlags & 0x1) != 0 && mesh.vertexCount () > 0) {
		// older files do not say how big a mesh is: the box around its vertices
		for (size_t vertex = 0; vertex < mesh.vertexCount (); vertex++) {
		    glm::vec3 position;
		    std::memcpy (&position, mesh.vertices.data () + vertex * mesh.stride, sizeof (position));
		    mesh.boundsMin = vertex == 0 ? position : glm::min (mesh.boundsMin, position);
		    mesh.boundsMax = vertex == 0 ? position : glm::max (mesh.boundsMax, position);
		}
		mesh.hasBounds = true;
	    }
	    file.meshes.push_back (std::move (mesh));
	}
    }

    if (file.version >= 13) {
	for (std::string section = reader.text (); !section.empty (); section = reader.text ()) {
	    file.sections.push_back (section);
	    reader.skipSection ();
	}
    }
    return file;
}
