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
    size_t sectionEnd () {
	const auto end = this->value<uint32_t> ();
	return std::max (this->m_at, std::min<size_t> (end, this->m_data.size ()));
    }
    void seek (const size_t at) { this->m_at = std::min (at, this->m_data.size ()); }
    [[nodiscard]] size_t at () const { return this->m_at; }
    /** The same data cut off at `end`, read from where this reader is: a section read on its own */
    [[nodiscard]] Reader until (const size_t end) const {
	Reader out (this->m_data.first (std::min (end, this->m_data.size ())));
	out.seek (this->m_at);
	return out;
    }
    void skip (const size_t bytes) { this->seek (this->m_at + std::min (bytes, this->left ())); }

private:
    std::span<const uint8_t> m_data;
    size_t m_at = 0;
};

/** The numbers a skeleton section gives that the animations after it are laid out by */
struct SkeletonCounts {
    uint32_t records = 0;
    uint32_t constraints = 0;
};

/** "MDLS": the bones; what follows them (helpers, constraints, physics chains) is only counted */
SkeletonCounts readSkeleton (Reader& reader, const int version, MdlFile& file) {
    SkeletonCounts counts;
    const auto boneCount = reader.value<uint32_t> ();
    if (boneCount > 128) {
	return counts;
    }
    for (uint32_t i = 0; i < boneCount && reader.left () > 0; i++) {
	MdlBone bone;
	bone.name = reader.text ();
	bone.flags = reader.value<uint32_t> ();
	const auto parent = reader.value<uint32_t> ();
	bone.parent = parent < boneCount ? static_cast<int> (parent) : -1;
	const auto bytes = reader.value<uint32_t> ();
	if (bytes >= sizeof (glm::mat4) && bytes <= reader.left ()) {
	    Reader matrix = reader;
	    for (int column = 0; column < 4; column++) {
		for (int row = 0; row < 4; row++) {
		    bone.bind[column][row] = matrix.value<float> ();
		}
	    }
	}
	reader.skip (bytes);
	bone.pose = bone.bind;
	bone.constraints = reader.text ();
	file.bones.push_back (std::move (bone));
    }
    if (version >= 2) {
	counts.records = reader.value<uint16_t> ();
	for (uint32_t i = 0; i < counts.records && reader.left () > 0; i++) {
	    reader.text ();
	    reader.skip (8 + sizeof (glm::mat4));
	}
	if (reader.value<uint8_t> () != 0) {
	    // every bone's pose when nothing moves it, then one matrix per record
	    for (auto& bone : file.bones) {
		for (int column = 0; column < 4; column++) {
		    for (int row = 0; row < 4; row++) {
			bone.pose[column][row] = reader.value<float> ();
		    }
		}
	    }
	    reader.skip (sizeof (glm::mat4) * counts.records);
	}
	counts.constraints = reader.value<uint32_t> ();
	// curve entries per bone, lookup tables and chains: passed over
	for (uint32_t i = 0; i < counts.constraints && reader.left () > 0; i++) {
	    reader.skip (12);
	    const uint32_t flags = version > 3 ? reader.value<uint32_t> () : 0;
	    if ((flags & 2) != 0) {
		reader.skip (8);
	    }
	}
	const auto tables = reader.value<uint16_t> ();
	reader.skip (4u * tables);
	for (uint32_t i = 0; i < tables && reader.left () > 0; i++) {
	    reader.skip (16u * reader.value<uint16_t> ());
	}
	const auto chains = reader.value<uint16_t> ();
	for (uint32_t i = 0; i < chains && reader.left () > 0; i++) {
	    reader.skip (4);
	    reader.skip (4u * reader.value<uint32_t> ());
	    const auto links = reader.value<uint16_t> ();
	    for (uint32_t link = 0; link < links && reader.left () > 0; link++) {
		reader.skip (4);
		const auto parts = reader.value<uint16_t> ();
		for (uint32_t part = 0; part < parts && reader.left () > 0; part++) {
		    reader.skip (16);
		    reader.skip (4u * reader.value<uint16_t> ());
		}
	    }
	}
	// a box per bone: its size, then where it is
	if (reader.left () > 0 && reader.value<uint8_t> () != 0) {
	    for (auto& bone : file.bones) {
		for (int axis = 0; axis < 3; axis++) {
		    bone.hitBoxSize[axis] = reader.value<float> ();
		}
		for (int column = 0; column < 4; column++) {
		    for (int row = 0; row < 4; row++) {
			bone.hitBox[column][row] = reader.value<float> ();
		    }
		}
		// the editor's untouched default is a box half a unit wide
		bone.hasHitBox
		    = bone.hitBoxSize != glm::vec3 (0.5f) && bone.hitBoxSize.x > 0.0f && bone.hitBoxSize.y > 0.0f;
	    }
	}
    }
    return counts;
}

/** "MDLA": the animations */
void readAnimations (
    Reader& reader, const int version, const SkeletonCounts& skeleton, const uint32_t meshCount, MdlFile& file
) {
    const auto count = reader.value<uint32_t> ();
    for (uint32_t i = 0; i < count && reader.left () > 0; i++) {
	MdlAnimation animation;
	animation.id = reader.value<uint64_t> ();
	animation.name = reader.text ();
	animation.mode = reader.text ();
	animation.fps = reader.value<float> ();
	animation.frames = reader.value<uint32_t> ();
	animation.flags = reader.value<uint32_t> ();
	const auto tracks = reader.value<uint32_t> ();
	const size_t expected = (static_cast<size_t> (animation.frames) + 1) * 9 * sizeof (float);
	bool sound = tracks == file.bones.size ();
	for (uint32_t track = 0; track < tracks && reader.left () > 0; track++) {
	    MdlTrack entry;
	    entry.flags = reader.value<uint32_t> ();
	    const auto bytes = reader.blob ();
	    if (bytes.size () != expected) {
		sound = false;
		continue;
	    }
	    entry.samples.resize (bytes.size () / sizeof (float));
	    std::memcpy (entry.samples.data (), bytes.data (), bytes.size ());
	    animation.tracks.push_back (std::move (entry));
	}
	// what newer files add for helpers, constraints, morphs and the like is passed over
	const auto blobs = [&reader] (const uint32_t many, const bool flagged) {
	    for (uint32_t n = 0; n < many && reader.left () > 0; n++) {
		if (flagged) {
		    reader.value<uint32_t> ();
		}
		reader.blob ();
	    }
	};
	if (version >= 2) {
	    blobs (skeleton.records, true);
	    blobs (skeleton.constraints, true);
	}
	// one float a frame per bone: kept as the bone's curves (what they mean is settled by use)
	const auto curves = [&reader, &animation, tracks] (std::vector<float> MdlTrack::* into) {
	    const size_t wanted = (static_cast<size_t> (animation.frames) + 1) * sizeof (float);
	    for (uint32_t n = 0; n < tracks && reader.left () > 0; n++) {
		const auto bytes = reader.blob ();
		if (n < animation.tracks.size () && bytes.size () == wanted) {
		    auto& out = animation.tracks[n].*into;
		    out.resize (bytes.size () / sizeof (float));
		    std::memcpy (out.data (), bytes.data (), bytes.size ());
		}
	    }
	};
	if (version >= 3) {
	    blobs (reader.value<uint32_t> (), false);
	    if (reader.value<uint8_t> () != 0) {
		curves (&MdlTrack::curveA);
	    }
	}
	if (version >= 4 && reader.value<uint8_t> () != 0) {
	    for (uint32_t mesh = 0; mesh < meshCount && reader.left () > 0; mesh++) {
		if ((reader.value<uint32_t> () & 1) == 0) {
		    continue;
		}
		reader.value<uint32_t> ();
		const auto morphs = reader.value<uint16_t> ();
		for (uint32_t morph = 0; morph < morphs && reader.left () > 0; morph++) {
		    reader.value<uint16_t> ();
		    reader.blob ();
		}
	    }
	}
	if (version >= 5) {
	    reader.skip (24);
	}
	if (version >= 6 && reader.value<uint8_t> () != 0) {
	    curves (&MdlTrack::curveB);
	}
	const auto events = reader.value<uint32_t> ();
	for (uint32_t event = 0; event < events && reader.left () > 0; event++) {
	    const auto frame = reader.value<uint32_t> ();
	    animation.events.emplace_back (frame, reader.text ());
	}
	if (sound && animation.tracks.size () == file.bones.size () && animation.fps > 0.0f) {
	    file.animations.push_back (std::move (animation));
	}
    }
}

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
	SkeletonCounts skeleton;
	for (std::string section = reader.text (); !section.empty (); section = reader.text ()) {
	    file.sections.push_back (section);
	    const size_t end = reader.sectionEnd ();
	    const int sectionVersion = section.size () > 4 ? std::atoi (section.c_str () + 4) : 0;
	    Reader inside = reader.until (end);
	    if (section.compare (0, 4, "MDLS") == 0 && file.bones.empty ()) {
		skeleton = readSkeleton (inside, sectionVersion, file);
	    } else if (section.compare (0, 4, "MDLA") == 0 && file.animations.empty ()) {
		readAnimations (inside, sectionVersion, skeleton, meshCount, file);
	    }
	    reader.seek (end);
	}
    }
    return file;
}
