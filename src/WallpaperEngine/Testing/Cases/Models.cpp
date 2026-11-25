#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstring>

#include <glm/gtc/epsilon.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <string>
#include <vector>

#include "WallpaperEngine/Data/Parsers/MdlParser.h"
#include "WallpaperEngine/Render/Camera.h"
#include "WallpaperEngine/Render/HdrBloom.h"
#include "WallpaperEngine/Render/LightBuffer.h"
#include "WallpaperEngine/Render/PuppetAnimator.h"
#include "WallpaperEngine/Render/PuppetRig.h"
#include "WallpaperEngine/Render/Volumetrics.h"

using namespace WallpaperEngine::Data::Parsers;
using Catch::Approx;

// REQUIRE throughout: the browser headers this file pulls in replace CHECK with a macro of their own

namespace {
/** Builds model files the way the compiler writes them */
struct Writer {
    std::vector<uint8_t> bytes;

    template <typename T> Writer& value (const T v) {
	const auto* raw = reinterpret_cast<const uint8_t*> (&v);
	this->bytes.insert (this->bytes.end (), raw, raw + sizeof (T));
	return *this;
    }
    Writer& text (const std::string& s) {
	this->bytes.insert (this->bytes.end (), s.begin (), s.end ());
	this->bytes.push_back (0);
	return *this;
    }
    Writer& blob (const std::vector<uint8_t>& data) {
	this->value<uint32_t> (static_cast<uint32_t> (data.size ()));
	this->bytes.insert (this->bytes.end (), data.begin (), data.end ());
	return *this;
    }
};

/** `count` vertices of position and texture coordinate (20 bytes each) */
std::vector<uint8_t> vertices (const int count) {
    std::vector<uint8_t> data (static_cast<size_t> (count) * 20);
    for (int i = 0; i < count; i++) {
	const float x = static_cast<float> (i);
	std::memcpy (data.data () + i * 20, &x, 4);
    }
    return data;
}

std::vector<uint8_t> indices (const std::vector<uint16_t>& list) {
    std::vector<uint8_t> data (list.size () * 2);
    std::memcpy (data.data (), list.data (), data.size ());
    return data;
}
} // namespace

TEST_CASE ("Model files: what a vertex holds follows from its flags") {
    REQUIRE (MdlParser::stride (0x9) == 20);
    REQUIRE (MdlParser::stride (0xb) == 32);
    REQUIRE (MdlParser::stride (0xf) == 48);
    REQUIRE (MdlParser::stride (0x27) == 56);
    // a skinned vertex: position, bone numbers, bone weights, texture coordinate
    REQUIRE (MdlParser::stride (0x01800009) == 52);

    const auto layout = MdlParser::layout (0x01800009);
    REQUIRE (layout.size () == 4);
    REQUIRE (std::string (layout[0].name) == "a_Position");
    REQUIRE (layout[0].offset == 0);
    REQUIRE (std::string (layout[1].name) == "a_BlendIndices");
    REQUIRE (layout[1].integer);
    REQUIRE (layout[1].offset == 12);
    REQUIRE (std::string (layout[2].name) == "a_BlendWeights");
    REQUIRE (layout[2].offset == 28);
    REQUIRE (std::string (layout[3].name) == "a_TexCoord");
    REQUIRE (layout[3].components == 2);
    REQUIRE (layout[3].offset == 44);

    // the wide texture coordinate of lightmapped models comes after normal and tangent
    const auto lightmapped = MdlParser::layout (0x27);
    REQUIRE (lightmapped.size () == 4);
    REQUIRE (std::string (lightmapped[3].name) == "a_TexCoordVec4");
    REQUIRE (lightmapped[3].offset == 40);
}

TEST_CASE ("Model files: version 4, one layout for the whole file and nothing after the meshes") {
    Writer file;
    file.text ("MDLV0004").value<uint32_t> (0x9).value<uint32_t> (2).value<uint32_t> (1);
    file.text ("materials/a.json").text ("materials/b.json").value<uint32_t> (0);
    file.blob (vertices (3)).blob (indices ({ 0, 1, 2 }));

    const MdlFile model = MdlParser::parse (file.bytes);
    REQUIRE (model.version == 4);
    REQUIRE (model.meshes.size () == 1);
    const auto& mesh = model.meshes[0];
    REQUIRE ((mesh.materials == std::vector<std::string> { "materials/a.json", "materials/b.json" }));
    REQUIRE (mesh.stride == 20);
    REQUIRE (mesh.vertexCount () == 3);
    REQUIRE (mesh.indexCount () == 3);
    REQUIRE_FALSE (mesh.wideIndices);
    // the file gives no bounds: they are worked out from the vertices
    REQUIRE (mesh.hasBounds);
    REQUIRE (model.sections.empty ());
}

TEST_CASE ("Model files: version 23, bounds and layout per mesh, sections skipped") {
    Writer file;
    file.text ("MDLV0023").value<uint32_t> (0).value<uint32_t> (1).value<uint32_t> (2);
    for (int mesh = 0; mesh < 2; mesh++) {
	file.text (mesh == 0 ? "materials/a.json" : "materials/b.json").value<uint32_t> (0);
	for (const float bound : { -1.0f, -2.0f, -3.0f, 1.0f, 2.0f, 3.0f }) {
	    file.value<float> (bound);
	}
	file.value<uint32_t> (0x9).blob (vertices (4)).blob (indices ({ 0, 1, 2, 0, 2, 3 }));
	file.value<uint8_t> (0).value<uint8_t> (0).value<uint32_t> (0);
    }
    // a section says where it ends, counted from the start of the file
    file.text ("MDLS0004");
    const size_t lengthAt = file.bytes.size ();
    file.value<uint32_t> (0).value<uint32_t> (0xdeadbeef).value<uint32_t> (0xdeadbeef);
    const auto end = static_cast<uint32_t> (file.bytes.size ());
    std::memcpy (file.bytes.data () + lengthAt, &end, 4);
    file.text ("MDLA0006").value<uint32_t> (static_cast<uint32_t> (file.bytes.size () + 4));
    file.text ("");

    const MdlFile model = MdlParser::parse (file.bytes);
    REQUIRE (model.version == 23);
    REQUIRE (model.meshes.size () == 2);
    REQUIRE (model.meshes[0].hasBounds);
    REQUIRE (model.meshes[0].boundsMin.y == Approx (-2.0f));
    REQUIRE (model.meshes[1].boundsMax.z == Approx (3.0f));
    REQUIRE (model.meshes[1].materials[0] == "materials/b.json");
    REQUIRE (model.meshes[1].indexCount () == 6);
    REQUIRE ((model.sections == std::vector<std::string> { "MDLS0004", "MDLA0006" }));
}

TEST_CASE ("Model files: wide indices") {
    Writer file;
    file.text ("MDLV0014").value<uint32_t> (0x9).value<uint32_t> (1).value<uint32_t> (1);
    file.text ("materials/a.json").value<uint32_t> (1);
    std::vector<uint8_t> wide (12);
    const uint32_t list[3] = { 2, 1, 0 };
    std::memcpy (wide.data (), list, 12);
    file.blob (vertices (3)).blob (wide).text ("");

    const MdlFile model = MdlParser::parse (file.bytes);
    REQUIRE (model.meshes.size () == 1);
    REQUIRE (model.meshes[0].wideIndices);
    REQUIRE (model.meshes[0].indexCount () == 3);
}

TEST_CASE ("Model files: bad data is dropped, never trusted") {
    // not a model at all
    REQUIRE (MdlParser::parse ({}).meshes.empty ());
    const std::vector<uint8_t> text { 'h', 'e', 'l', 'l', 'o', 0 };
    REQUIRE (MdlParser::parse (text).meshes.empty ());

    // an index past the last vertex
    Writer outside;
    outside.text ("MDLV0014").value<uint32_t> (0x9).value<uint32_t> (1).value<uint32_t> (1);
    outside.text ("materials/a.json").value<uint32_t> (0).blob (vertices (3)).blob (indices ({ 0, 1, 3 })).text ("");
    REQUIRE (MdlParser::parse (outside.bytes).meshes.empty ());

    // vertex data that is not a whole number of vertices
    Writer ragged;
    ragged.text ("MDLV0014").value<uint32_t> (0x9).value<uint32_t> (1).value<uint32_t> (1);
    ragged.text ("materials/a.json").value<uint32_t> (0);
    ragged.blob (std::vector<uint8_t> (50)).blob (indices ({ 0, 1, 2 })).text ("");
    REQUIRE (MdlParser::parse (ragged.bytes).meshes.empty ());

    // no layout
    Writer bare;
    bare.text ("MDLV0014").value<uint32_t> (0).value<uint32_t> (1).value<uint32_t> (1);
    bare.text ("materials/a.json").value<uint32_t> (0).blob (vertices (3)).blob (indices ({ 0, 1, 2 })).text ("");
    REQUIRE (MdlParser::parse (bare.bytes).meshes.empty ());

    // cut short anywhere: no crash, and never a mesh that reads past its data
    Writer whole;
    whole.text ("MDLV0014").value<uint32_t> (0x9).value<uint32_t> (1).value<uint32_t> (1000000);
    whole.text ("materials/a.json").value<uint32_t> (0).blob (vertices (3)).blob (indices ({ 0, 1, 2 })).text ("");
    for (size_t length = 0; length < whole.bytes.size (); length++) {
	const std::vector<uint8_t> cut (
	    whole.bytes.begin (), whole.bytes.begin () + static_cast<std::ptrdiff_t> (length)
	);
	const MdlFile model = MdlParser::parse (cut);
	for (const auto& mesh : model.meshes) {
	    REQUIRE (mesh.vertices.size () == 60);
	    REQUIRE (mesh.indices.size () == 6);
	}
    }
    // a mesh count far beyond the file ends with the file
    REQUIRE (MdlParser::parse (whole.bytes).meshes.size () == 1);
}

TEST_CASE ("3D camera: near things get depth 1 and far things depth 0") {
    const glm::mat4 projection = WallpaperEngine::Render::Camera::reversePerspective (90.0f, 2.0f, 0.5f, 100.0f);

    const glm::vec4 near = projection * glm::vec4 (0.0f, 0.0f, -0.5f, 1.0f);
    const glm::vec4 far = projection * glm::vec4 (0.0f, 0.0f, -100.0f, 1.0f);
    REQUIRE (near.z / near.w == Approx (1.0f));
    REQUIRE (far.z / far.w == Approx (0.0f).margin (1e-6));

    // 90 degrees top to bottom: a point one unit up, one unit away, is on the top edge; the
    // picture is twice as wide as high, so two units to the side is on the side edge
    const glm::vec4 corner = projection * glm::vec4 (2.0f, 1.0f, -1.0f, 1.0f);
    REQUIRE (corner.x / corner.w == Approx (1.0f));
    REQUIRE (corner.y / corner.w == Approx (1.0f));
}

TEST_CASE ("Camera paths: paths play in turn and start again") {
    using WallpaperEngine::Data::Model::CameraPath;
    using WallpaperEngine::Render::Camera;

    std::vector<CameraPath> paths (2);
    paths[0].duration = 4.0f;
    paths[0].keys = { { .time = 0.0f, .eye = { 0.0f, 0.0f, 0.0f } }, { .time = 4.0f, .eye = { 8.0f, 0.0f, 0.0f } } };
    paths[1].duration = 2.0f;
    paths[1].keys = { { .time = 0.0f, .eye = { 0.0f, 10.0f, 0.0f }, .zoom = 1.0f },
		      { .time = 1.0f, .eye = { 0.0f, 20.0f, 0.0f }, .zoom = 3.0f },
		      { .time = 2.0f, .eye = { 0.0f, 20.0f, 0.0f }, .zoom = 3.0f } };

    Camera::PathPlace place;
    REQUIRE (Camera::placeOnPaths (paths, 0.0f, place));
    REQUIRE (place.path == 0);
    REQUIRE (place.eye.x == Approx (0.0f));

    // half way in time is half way along; a quarter in is behind a steady pace (it eases out)
    REQUIRE (Camera::placeOnPaths (paths, 2.0f, place));
    REQUIRE (place.eye.x == Approx (4.0f));
    REQUIRE (Camera::placeOnPaths (paths, 1.0f, place));
    // 2u^3-3u^2+1 = 0.84375, u^3-2u^2+u = 0.140625, 3u^2-2u^3 = 0.15625, u^3-u^2 = -0.046875 at u = 0.25
    REQUIRE (place.eye.x == Approx (8.0f * 0.15625f + 4.0f * (0.140625f - 0.046875f)));
    REQUIRE (place.eye.x < 2.0f);

    // the second path, between its first two places, and holding its last
    REQUIRE (Camera::placeOnPaths (paths, 4.5f, place));
    REQUIRE (place.path == 1);
    REQUIRE (place.time == Approx (0.5f));
    REQUIRE (place.eye.y == Approx (15.0f));
    REQUIRE (place.zoom == Approx (2.0f));
    REQUIRE (Camera::placeOnPaths (paths, 5.5f, place));
    REQUIRE (place.eye.y == Approx (20.0f));

    // round again
    REQUIRE (Camera::placeOnPaths (paths, 6.0f + 2.0f, place));
    REQUIRE (place.path == 0);
    REQUIRE (place.eye.x == Approx (4.0f));
}

TEST_CASE ("Camera paths: the picture fades around a change of path, not when one path repeats") {
    using WallpaperEngine::Data::Model::CameraPath;
    using WallpaperEngine::Render::Camera;

    std::vector<CameraPath> paths (2);
    for (auto& path : paths) {
	path.duration = 10.0f;
	path.keys = { { .time = 0.0f }, { .time = 10.0f } };
    }
    Camera::PathPlace place;
    REQUIRE (Camera::placeOnPaths (paths, 0.0f, place));
    REQUIRE (place.fade == Approx (1.0f));
    REQUIRE (Camera::placeOnPaths (paths, Camera::FadeSeconds * 0.5f, place));
    REQUIRE (place.fade == Approx (0.5f));
    REQUIRE (Camera::placeOnPaths (paths, 5.0f, place));
    REQUIRE (place.fade == Approx (0.0f));
    REQUIRE (Camera::placeOnPaths (paths, 10.0f - Camera::FadeSeconds * 0.25f, place));
    REQUIRE (place.fade == Approx (0.75f));

    paths.pop_back ();
    REQUIRE (Camera::placeOnPaths (paths, 0.0f, place));
    REQUIRE (place.fade == Approx (0.0f));
}

TEST_CASE ("Camera paths: paths that take no time, and none at all") {
    using WallpaperEngine::Data::Model::CameraPath;
    using WallpaperEngine::Render::Camera;

    Camera::PathPlace place;
    REQUIRE_FALSE (Camera::placeOnPaths ({}, 3.0f, place));

    // one place and no duration (a camera that stands still): it is used at any time
    std::vector<CameraPath> still (1);
    still[0].keys = { { .time = 0.0f, .eye = { 1.0f, 2.0f, 3.0f } } };
    REQUIRE (Camera::placeOnPaths (still, 100.0f, place));
    REQUIRE (place.eye.z == Approx (3.0f));
    REQUIRE (place.fade == Approx (0.0f));

    // a path without places is passed over
    std::vector<CameraPath> mixed (2);
    mixed[0].duration = 5.0f;
    mixed[1].duration = 2.0f;
    mixed[1].keys = { { .time = 0.0f, .eye = { 7.0f, 0.0f, 0.0f } }, { .time = 2.0f, .eye = { 7.0f, 0.0f, 0.0f } } };
    REQUIRE (Camera::placeOnPaths (mixed, 1.0f, place));
    REQUIRE (place.path == 1);
    REQUIRE (place.eye.x == Approx (7.0f));
}

TEST_CASE ("Transparent sorting: blended layers come last, farthest first") {
    using WallpaperEngine::Render::Wallpapers::CScene;

    // the camera looks down -z: smaller z is farther away
    const glm::vec3 forward (0.0f, 0.0f, -1.0f);
    const std::vector<glm::vec3> origins
	= { { 0, 0, 1 }, { 0, 0, -5 }, { 0, 0, 2 }, { 0, 0, -9 }, { 0, 0, 0 }, { 0, 0, -9 } };
    //                      near pane       solid         near pane      far pane    solid       far pane (later)
    const std::vector<bool> blended = { true, false, true, true, false, true };

    const auto order = CScene::sortTransparent (origins, blended, forward);
    // solids in their own order, then panes from far to near; equal distances keep their order
    REQUIRE ((order == std::vector<size_t> { 1, 4, 3, 5, 0, 2 }));

    // nothing blended: nothing moves
    REQUIRE (
	(CScene::sortTransparent (origins, std::vector<bool> (6, false), forward)
	 == std::vector<size_t> { 0, 1, 2, 3, 4, 5 })
    );
}

TEST_CASE ("Models from numbers: values are stored in the order compiled models have them") {
    // every vertex as texture coordinate, colour, position
    const std::vector<float> numbers = {
	0.1f, 0.2f, 1, 0, 0, 1, -1, -2, -3, //
	0.3f, 0.4f, 0, 1, 0, 1, 4,  0,  0, //
	0.5f, 0.6f, 0, 0, 1, 1, 0,  5,  6,
    };
    MdlMesh mesh;
    mesh.materials = { "materials/kept.json" };
    REQUIRE (MdlParser::fromBuffers (numbers, {}, { "uv", "color", "position" }, mesh));
    REQUIRE (mesh.materials == std::vector<std::string> { "materials/kept.json" });
    REQUIRE (mesh.vertexFlags == (0x1u | 0x8u | 0x8000u));
    REQUIRE (mesh.stride == 36);
    REQUIRE (mesh.vertexCount () == 3);
    // without indices every three vertices are a triangle
    REQUIRE (mesh.indexCount () == 3);
    REQUIRE_FALSE (mesh.wideIndices);
    uint16_t last = 0;
    std::memcpy (&last, mesh.indices.data () + 4, 2);
    REQUIRE (last == 2);

    const auto layout = MdlParser::layout (mesh.vertexFlags);
    REQUIRE (layout.size () == 3);
    REQUIRE (std::string (layout[0].name) == "a_Position");
    REQUIRE (std::string (layout[1].name) == "a_TexCoord");
    REQUIRE (std::string (layout[2].name) == "a_Color");
    float second[9];
    std::memcpy (second, mesh.vertices.data () + 36, sizeof (second));
    REQUIRE (second[0] == 4.0f);
    REQUIRE (second[3] == Approx (0.3f));
    REQUIRE (second[6] == 1.0f);

    REQUIRE (mesh.hasBounds);
    REQUIRE (mesh.boundsMin == glm::vec3 (-1, -2, -3));
    REQUIRE (mesh.boundsMax == glm::vec3 (4, 5, 6));

    // with indices
    const std::vector<uint32_t> indices = { 2, 1, 0, 0, 1, 2 };
    REQUIRE (MdlParser::fromBuffers (numbers, indices, { "uv", "color", "position" }, mesh));
    REQUIRE (mesh.indexCount () == 6);
    std::memcpy (&last, mesh.indices.data (), 2);
    REQUIRE (last == 2);
}

TEST_CASE ("Models from numbers: what does not fit is refused and leaves the mesh alone") {
    MdlMesh mesh;
    mesh.stride = 99;
    const std::vector<float> triangle (9, 0.0f);
    const std::vector<uint32_t> past = { 0, 1, 3 };
    const std::vector<uint32_t> two = { 0, 1 };
    // numbers that are not whole vertices
    REQUIRE_FALSE (MdlParser::fromBuffers (std::vector<float> (10, 0.0f), {}, { "position" }, mesh));
    // no position, an unknown value, a value twice
    REQUIRE_FALSE (MdlParser::fromBuffers (triangle, {}, { "normal" }, mesh));
    REQUIRE_FALSE (MdlParser::fromBuffers (triangle, {}, { "position", "weight" }, mesh));
    REQUIRE_FALSE (MdlParser::fromBuffers (std::vector<float> (18, 0.0f), {}, { "position", "position" }, mesh));
    // an index past the last vertex, indices that are not whole triangles, vertices that are not
    REQUIRE_FALSE (MdlParser::fromBuffers (triangle, past, { "position" }, mesh));
    REQUIRE_FALSE (MdlParser::fromBuffers (triangle, two, { "position" }, mesh));
    REQUIRE_FALSE (MdlParser::fromBuffers (std::vector<float> (12, 0.0f), {}, { "position" }, mesh));
    REQUIRE_FALSE (MdlParser::fromBuffers ({}, {}, { "position" }, mesh));
    REQUIRE (mesh.stride == 99);
}

TEST_CASE ("Cursor in 3D: where a line of sight meets the box around a model") {
    using WallpaperEngine::Render::Camera;
    const glm::vec3 low (-1, -1, -1), high (1, 2, 1);
    float t = -1.0f;
    // straight at a face
    REQUIRE (Camera::rayHitsBox ({ 0, 0, 5 }, { 0, 0, -1 }, low, high, t));
    REQUIRE (t == Approx (4.0f));
    // at an angle: the first face met decides
    REQUIRE (Camera::rayHitsBox ({ 3, 0, 0 }, glm::normalize (glm::vec3 (-1, 0.5f, 0)), low, high, t));
    REQUIRE (t == Approx (2.0f * std::sqrt (1.25f)));
    // past it, away from it, and alongside it
    REQUIRE_FALSE (Camera::rayHitsBox ({ 0, 3, 5 }, { 0, 0, -1 }, low, high, t));
    REQUIRE_FALSE (Camera::rayHitsBox ({ 0, 0, 5 }, { 0, 0, 1 }, low, high, t));
    REQUIRE_FALSE (Camera::rayHitsBox ({ 2, 0, 5 }, { 0, 0, -1 }, low, high, t));
    // from inside: at once
    REQUIRE (Camera::rayHitsBox ({ 0, 0, 0 }, { 1, 0, 0 }, low, high, t));
    REQUIRE (t == 0.0f);
    // a flat box (a picture) and corners given the other way round
    REQUIRE (Camera::rayHitsBox ({ 0.5f, 0.5f, 2 }, { 0, 0, -1 }, { 1, 1, 0 }, { -1, -1, 0 }, t));
    REQUIRE (t == Approx (2.0f));
    REQUIRE_FALSE (Camera::rayHitsBox ({ 0.5f, 0.5f, 2 }, { 1, 0, 0 }, { 1, 1, 0 }, { -1, -1, 0 }, t));
}

TEST_CASE ("Model files: a mesh without bounds gets the box around its vertices") {
    std::vector<uint8_t> data (3 * 20);
    const float positions[3][3] = { { -1, 0, 2 }, { 3, -4, 0 }, { 0, 5, -6 } };
    for (int i = 0; i < 3; i++) {
	std::memcpy (data.data () + i * 20, positions[i], 12);
    }
    Writer file;
    file.text ("MDLV0004").value<uint32_t> (0x1 | 0x8).value<uint32_t> (1).value<uint32_t> (1);
    file.text ("materials/a.json").value<uint32_t> (0).blob (data).blob ({ 0, 0, 1, 0, 2, 0 });
    const MdlFile model = MdlParser::parse (file.bytes);
    REQUIRE (model.meshes.size () == 1);
    REQUIRE (model.meshes[0].hasBounds);
    REQUIRE (model.meshes[0].boundsMin == glm::vec3 (-1, -4, -6));
    REQUIRE (model.meshes[0].boundsMax == glm::vec3 (3, 5, 2));
}

TEST_CASE ("Lights: taken kind by kind, plain ones first, then shadows and cookies, then the nearest") {
    using namespace WallpaperEngine::Render;
    const auto at
	= [] (const LightInput::Kind kind, const float z, const bool shadow = false, const bool cookie = false) {
	      LightInput light;
	      light.kind = kind;
	      light.shadow = shadow;
	      light.cookie = cookie;
	      light.world = glm::translate (glm::mat4 (1.0f), glm::vec3 (0.0f, 0.0f, z));
	      return light;
	  };
    // the camera looks down -z: a light at z = -1 is nearer along its view than one at z = -5
    const std::vector<LightInput> lights = {
	at (LightInput::Directional, 0), // 0
	at (LightInput::Point, -5), // 1
	at (LightInput::Spot, -1), // 2
	at (LightInput::Point, -1), // 3
	at (LightInput::Point, -9, true), // 4: has a shadow, so after the plain ones
	at (LightInput::Spot, -3, true, true), // 5
	at (LightInput::Spot, -2, false, true), // 6
	at (LightInput::Tube, 0), // 7
	at (LightInput::Point, -1), // 8: as near as 3, listed later
    };
    REQUIRE (LightBuffer::order (lights, { 0, 0, -1 }) == std::vector<size_t> { 3, 8, 1, 4, 2, 6, 5, 7, 0 });
}

TEST_CASE ("Lights: what materials read of each kind, and lights past the count left out") {
    using namespace WallpaperEngine::Render;
    LightInput point;
    point.world = glm::translate (glm::mat4 (1.0f), glm::vec3 (1, 2, 3));
    point.colour = { 1.0f, 0.5f, 0.25f };
    point.intensity = 2.0f;
    point.radius = 7.0f;
    point.exponent = 3.0f;
    LightInput far = point;
    far.world = glm::translate (glm::mat4 (1.0f), glm::vec3 (0, 0, -50));

    LightInput spot = point;
    spot.kind = LightInput::Spot;
    // turned a quarter about x: its -z now points down
    spot.world = glm::rotate (point.world, glm::radians (-90.0f), glm::vec3 (1, 0, 0));
    spot.innerCone = 0.0f;
    spot.outerCone = 60.0f;

    LightInput tube = point;
    tube.kind = LightInput::Tube;
    tube.controlPoint = { 2, 0, 0 };

    LightInput sun = spot;
    sun.kind = LightInput::Directional;

    LightBuffer buffer;
    const LightCounts counts { 1, 1, 1, 2 };
    buffer.fill (counts, { far, point, spot, tube, sun }, {});

    // one place for two point lights: the one less far along the view (z = 3 against z = -50)
    REQUIRE (buffer.pointColor.size () == 1);
    REQUIRE (buffer.pointOrigin[0] == glm::vec4 (1, 2, 3, 3));
    REQUIRE (buffer.pointColor[0] == glm::vec4 (2.0f, 1.0f, 0.5f, 7.0f));

    REQUIRE (buffer.spotColor[0] == glm::vec4 (2.0f, 1.0f, 0.5f, 7.0f));
    REQUIRE (glm::vec3 (buffer.spotOrigin[0]) == glm::vec3 (1, 2, 3));
    REQUIRE (buffer.spotOrigin[0].w == Approx (1.0f));
    REQUIRE (buffer.spotDirection[0].x == Approx (0.0f).margin (1e-6));
    REQUIRE (buffer.spotDirection[0].y == Approx (-1.0f));
    REQUIRE (buffer.spotDirection[0].w == Approx (0.5f));
    REQUIRE (buffer.spotExponent[0].x == 3.0f);

    REQUIRE (buffer.tubeOriginA[0] == glm::vec4 (1, 2, 3, 3));
    REQUIRE (buffer.tubeOriginB[0] == glm::vec4 (3, 2, 3, 0));

    // a directional light is known by the way to it; a place without a light is dark, from above
    REQUIRE (buffer.directionalColor[0] == glm::vec4 (2.0f, 1.0f, 0.5f, 1.0f));
    REQUIRE (buffer.directionalDirection[0].y == Approx (1.0f));
    REQUIRE (buffer.directionalColor[1] == glm::vec4 (0.0f));
    REQUIRE (buffer.directionalDirection[1] == glm::vec4 (0, 1, 0, 0));
}

TEST_CASE ("Lights: the switches and shader text follow the scene's counts") {
    using namespace WallpaperEngine::Render;
    std::map<std::string, int> combos;
    LightBuffer::combos ({}, combos);
    REQUIRE (combos.empty ());
    LightBuffer::combos ({ 2, 0, 1, 0 }, combos);
    REQUIRE (combos.at ("LIGHTS_POINT") == 2);
    REQUIRE (combos.at ("LIGHTS_SPOT") == 0);
    REQUIRE (combos.at ("LIGHTS_TUBE") == 1);

    const std::string none = LightBuffer::shaderModule ({});
    REQUIRE (none.find ("vec3 PerformLighting_V1(") != std::string::npos);
    REQUIRE (none.find ("uniform") == std::string::npos);
    REQUIRE (none.find ("ComputePBR") == std::string::npos);

    const std::string some = LightBuffer::shaderModule ({ 2, 0, 1, 3 });
    REQUIRE (some.find ("uniform vec4 g_LPoint_Origin[2];") != std::string::npos);
    REQUIRE (some.find ("uniform vec4 g_LTube_OriginB[1];") != std::string::npos);
    REQUIRE (some.find ("uniform vec4 g_LDirectional_Direction[3];") != std::string::npos);
    REQUIRE (some.find ("g_LSpot") == std::string::npos);
    REQUIRE (some.find ("ComputePBRLightShadowInfinite(") != std::string::npos);
}

TEST_CASE ("Shadows: counts follow the quality, and the shadow picture has a square per view") {
    using namespace WallpaperEngine::Render;
    // without shadows: no shadow counts, and lights with shadow and cookie count as cookie lights
    const LightCounts off = LightCounts::make (2, 3, 0, 1, 1, 1, 2, 1, 1, 0);
    REQUIRE_FALSE (off.shadows ());
    REQUIRE (off.spotCookie == 3);
    REQUIRE (off.spotShadowCookie == 0);
    REQUIRE (off.projections () == 3);
    REQUIRE (off.tiles () == 0);
    REQUIRE (ShadowAtlas::make (off).tileSize == 0);

    const LightCounts on = LightCounts::make (2, 3, 0, 1, 1, 1, 1, 1, 1, 3);
    REQUIRE (on.shadows ());
    REQUIRE (on.projections () == 6);
    // two spot lights, three ranges of the directional light, one point light
    REQUIRE (on.tiles () == 6);
    const ShadowAtlas atlas = ShadowAtlas::make (on);
    REQUIRE (atlas.tileSize == 512);
    REQUIRE (atlas.columns == 3);
    REQUIRE (atlas.rows == 2);
    REQUIRE (atlas.pixels (4) == glm::vec4 (512, 512, 512, 512));
    REQUIRE (atlas.fractions (4).x == Approx (1.0f / 3.0f));
    REQUIRE (atlas.fractions (4).w == Approx (0.5f));
    REQUIRE (ShadowAtlas::make (LightCounts::make (1, 0, 0, 0, 0, 0, 0, 0, 1, 1)).tileSize == 256);
    REQUIRE (ShadowAtlas::make (LightCounts::make (1, 0, 0, 0, 0, 0, 0, 0, 1, 4)).tileSize == 1024);

    std::map<std::string, int> combos;
    LightBuffer::combos (on, combos);
    REQUIRE (combos.at ("LIGHTS_SHADOW_MAPPING") == 1);
    REQUIRE (combos.at ("LIGHTS_SHADOW_MAPPING_QUALITY") == 3);
    REQUIRE (combos.at ("LIGHTS_COOKIE") == 1);
    REQUIRE (combos.at ("LIGHTS_DIRECTIONAL_SHADOW") == 1);
    combos.clear ();
    LightBuffer::combos (LightCounts::make (1, 1, 0, 0, 0, 0, 0, 0, 0, 2), combos);
    REQUIRE_FALSE (combos.contains ("LIGHTS_SHADOW_MAPPING"));
    REQUIRE_FALSE (combos.contains ("LIGHTS_COOKIE"));
}

TEST_CASE ("Shadows: lights with a shadow or cookie have the first places, and each its view") {
    using namespace WallpaperEngine::Render;
    const auto make = [] (const LightInput::Kind kind, const float x, const bool shadow, const bool cookie) {
	LightInput light;
	light.kind = kind;
	light.shadow = shadow;
	light.cookie = cookie;
	light.world = glm::translate (glm::mat4 (1.0f), glm::vec3 (x, 0.0f, 0.0f));
	light.colour = glm::vec3 (1.0f);
	light.intensity = 1.0f;
	light.radius = 10.0f;
	return light;
    };
    // spot lights: one with shadow and cookie, one with a cookie, one with a shadow, one plain
    const LightCounts counts = LightCounts::make (2, 4, 0, 2, 1, 1, 1, 1, 1, 2);
    LightBuffer buffer;
    buffer.fill (
	counts,
	{
	    make (LightInput::Spot, 1, false, false),
	    make (LightInput::Spot, 2, true, false),
	    make (LightInput::Spot, 3, false, true),
	    make (LightInput::Spot, 4, true, true),
	    make (LightInput::Point, 5, false, false),
	    make (LightInput::Point, 6, true, false),
	    make (LightInput::Directional, 7, false, false),
	    make (LightInput::Directional, 8, true, false),
	},
	{}
    );
    // by their x: shadow and cookie, cookie, shadow, plain
    REQUIRE (buffer.spotOrigin[0].x == 4.0f);
    REQUIRE (buffer.spotOrigin[1].x == 3.0f);
    REQUIRE (buffer.spotOrigin[2].x == 2.0f);
    REQUIRE (buffer.spotOrigin[3].x == 1.0f);
    REQUIRE (buffer.pointOrigin[0].x == 6.0f);
    REQUIRE (buffer.pointOrigin[1].x == 5.0f);
    // the shadowed directional light first (a directional light is known by its direction only)
    REQUIRE (buffer.directionalColor[0].r == 1.0f);

    // views: three spot lights, then three ranges
    REQUIRE (buffer.shadowProjection.size () == 6);
    const ShadowAtlas atlas = ShadowAtlas::make (counts);
    // squares: spot with shadow and cookie, spot with shadow, three ranges, the point light
    REQUIRE (buffer.shadowProjectionTransform[0] == atlas.fractions (0));
    REQUIRE (buffer.shadowProjectionTransform[1] == glm::vec4 (0.0f));
    REQUIRE (buffer.shadowProjectionTransform[2] == atlas.fractions (1));
    REQUIRE (buffer.shadowProjectionTransform[3] == atlas.fractions (2));
    REQUIRE (buffer.shadowProjectionTransform[5] == atlas.fractions (4));
    REQUIRE (buffer.shadowPointProjectionTransform[0] == atlas.fractions (5));
    // drawn: two spot views, three ranges, six sides of the point light
    REQUIRE (buffer.views.size () == 11);

    // what lies straight ahead of a spot light is in the middle of its view, between near and far
    const glm::vec4 ahead = buffer.shadowProjection[2] * glm::vec4 (2.0f, 0.0f, -5.0f, 1.0f);
    REQUIRE (ahead.x / ahead.w == Approx (0.0f).margin (1e-5));
    REQUIRE (ahead.y / ahead.w == Approx (0.0f).margin (1e-5));
    REQUIRE (ahead.z / ahead.w > 0.0f);
    REQUIRE (ahead.z / ahead.w < 1.0f);
    // what is above it is in the upper half of the view; the shadow picture is drawn upside down
    const glm::vec4 above = buffer.shadowProjection[2] * glm::vec4 (2.0f, 1.0f, -5.0f, 1.0f);
    REQUIRE (above.y / above.w > 0.0f);

    // a spot light that asks for a shadow when no place with one is left is a plain light
    LightBuffer few;
    few.fill (
	LightCounts::make (0, 2, 0, 0, 1, 0, 0, 0, 0, 2),
	{ make (LightInput::Spot, 1, true, false), make (LightInput::Spot, 2, true, false) }, {}
    );
    REQUIRE (few.spotOrigin[0].x == 1.0f);
    REQUIRE (few.spotOrigin[1].x == 2.0f);
    REQUIRE (few.views.size () == 1);
}

TEST_CASE ("Shadows: the shader text reads each light's own view") {
    using namespace WallpaperEngine::Render;
    const std::string text = LightBuffer::shaderModule (LightCounts::make (1, 2, 0, 1, 1, 1, 0, 1, 1, 2));
    REQUIRE (text.find ("uniform mat4 g_LFeature_ShadowProjection[5];") != std::string::npos);
    REQUIRE (text.find ("uniform vec4 g_LFeature_ShadowPointProjectionTransform[1];") != std::string::npos);
    // spot light 0 has the cookie, spot light 1 the shadow
    REQUIRE (text.find ("texSample2D(COOKIE_SAMPLER, seen.xy)") != std::string::npos);
    REQUIRE (text.find ("PerformShadowMapping(seen, g_LFeature_ShadowProjectionTransform[1])") != std::string::npos);
    REQUIRE (text.find ("PerformShadowMapping(seen, g_LFeature_ShadowProjectionTransform[0])") == std::string::npos);
    // the directional light's three ranges come after the spot lights' views
    REQUIRE (
	text.find ("CalculateProjectedCoordsCascades(worldPos, g_LFeature_ShadowProjection[4])") != std::string::npos
    );
    REQUIRE (text.find ("PerformPointShadowMapping(") != std::string::npos);
}

TEST_CASE ("Volumetric light: the lights that show in the air, with their shadow and cookie") {
    using namespace WallpaperEngine::Render;
    LightInput spot;
    spot.kind = LightInput::Spot;
    spot.world = glm::translate (glm::mat4 (1.0f), glm::vec3 (1, 2, 3));
    spot.colour = { 1.0f, 0.5f, 0.25f };
    spot.intensity = 3.0f;
    spot.radius = 8.0f;
    spot.innerCone = 0.0f;
    spot.outerCone = 60.0f;
    spot.shadow = true;
    spot.volumetric = true;
    spot.density = 5.0f;
    spot.volumetricsExponent = 1.5f;

    LightInput point = spot;
    point.kind = LightInput::Point;
    point.shadow = false;

    LightInput quiet = point;
    quiet.volumetric = false;

    LightBuffer buffer;
    const LightCounts counts = LightCounts::make (2, 1, 0, 0, 1, 0, 0, 0, 0, 2);
    buffer.fill (counts, { quiet, point, spot }, {});
    // point lights come before spot lights
    REQUIRE (buffer.volumes.size () == 2);
    const LightVolume& glow = buffer.volumes[0];
    REQUIRE_FALSE (glow.spot);
    REQUIRE_FALSE (glow.shadow);
    REQUIRE (glow.origin == glm::vec3 (1, 2, 3));
    // the colour without the intensity: the pass that draws the glow weighs them itself
    REQUIRE (glow.colour == glm::vec3 (1.0f, 0.5f, 0.25f));
    REQUIRE (glow.intensity == 3.0f);
    REQUIRE (glow.density == 5.0f);
    REQUIRE (glow.exponent == 1.5f);

    const LightVolume& beam = buffer.volumes[1];
    REQUIRE (beam.spot);
    REQUIRE (beam.shadow);
    REQUIRE_FALSE (beam.cookie);
    REQUIRE (beam.forward.z == Approx (-1.0f));
    REQUIRE (beam.innerCos == Approx (1.0f));
    REQUIRE (beam.outerCos == Approx (0.5f));
    REQUIRE (beam.seen == buffer.shadowProjection[0]);
    REQUIRE (beam.square == ShadowAtlas::make (counts).fractions (0));

    // without shadows the same light still shows, unshadowed
    buffer.fill (LightCounts::make (2, 1, 0, 0, 1, 0, 0, 0, 0, 0), { spot }, {});
    REQUIRE (buffer.volumes.size () == 1);
    REQUIRE_FALSE (buffer.volumes[0].shadow);

    // finer settings take more steps and work on a larger picture
    REQUIRE (Volumetrics::samples (1, false) < Volumetrics::samples (4, false));
    REQUIRE (Volumetrics::samples (2, true) > Volumetrics::samples (2, false));
    REQUIRE (Volumetrics::samples (9, true) == Volumetrics::samples (4, true));
    REQUIRE (Volumetrics::reduction (2) == 8);
    REQUIRE (Volumetrics::reduction (3) == 4);
}

TEST_CASE ("HDR glow: how many halvings, where the glow sets in, and how strong it is") {
    using WallpaperEngine::Render::HdrBloom;
    // as many halvings as fit into the smaller side, eight at most, never more than asked for
    REQUIRE (HdrBloom::levels (1920, 1080, 8) == 8);
    REQUIRE (HdrBloom::levels (1920, 1080, 3) == 3);
    REQUIRE (HdrBloom::levels (64, 16, 8) == 4);
    REQUIRE (HdrBloom::levels (1920, 1080, 0) == 1);
    REQUIRE (HdrBloom::levels (2, 2, 8) == 1);

    // threshold 1 with a gentle start a tenth wide on either side
    const glm::vec4 knee = HdrBloom::knee (1.0f, 0.1f);
    REQUIRE (knee.x == 1.0f);
    REQUIRE (knee.y == Approx (0.9f));
    REQUIRE (knee.z == Approx (0.2f));
    REQUIRE (knee.w == Approx (0.25f / 0.10001f));
    // the curve meets the straight part where the start ends: at 1.1 both give 0.1
    const float soft = knee.z * knee.z * knee.w;
    REQUIRE (soft == Approx (1.1f - knee.x).epsilon (0.001));
    // no feather: a hard threshold, and nothing divides by zero
    REQUIRE (HdrBloom::knee (0.7f, 0.0f).z == 0.0f);
    REQUIRE (std::isfinite (HdrBloom::knee (0.7f, 0.0f).w));

    // the strength, less the more halvings add to the glow
    REQUIRE (HdrBloom::gain (2.0f, 1.6f, 1) == Approx (1.0f));
    REQUIRE (HdrBloom::gain (2.0f, 1.6f, 4) == Approx (2.0f / 3.0f));
    REQUIRE (HdrBloom::gain (3.0f, 1.0f, 9) == Approx (0.75f));
}

namespace {
/** A puppet file: one triangle hanging on two bones, the second of which turns a quarter in one animation */
struct PuppetExtras {
    /** The tip bone's settings */
    std::string tipSettings = "{\"a\":null}";
    /** A pose per bone after the bones (the tip turned a quarter) */
    bool pose = false;
    /** A hit box per bone */
    bool boxes = false;
};

std::vector<uint8_t> puppetFile (
    const char* skeletonTag, const char* animationTag, const int animationVersion, const PuppetExtras& extras = {}
) {
    Writer file;
    file.text ("MDLV0017").value<uint32_t> (0).value<uint32_t> (1).value<uint32_t> (1);
    file.text ("materials/a.json").value<uint32_t> (0);
    for (int i = 0; i < 6; i++) {
	file.value<float> (i < 3 ? -1.0f : 1.0f);
    }
    // place, bone numbers, weights, texture coordinate
    file.value<uint32_t> (0x1 | 0x800000 | 0x1000000 | 0x8);
    Writer vertices;
    const float places[3][3] = { { 0, 0, 0 }, { 0, 2, 0 }, { 1, 1, 0 } };
    const uint32_t bones[3][4] = { { 0, 0, 0, 0 }, { 1, 0, 0, 0 }, { 0, 1, 0, 0 } };
    const float weights[3][4] = { { 1, 0, 0, 0 }, { 1, 0, 0, 0 }, { 0.5f, 0.5f, 0, 0 } };
    for (int v = 0; v < 3; v++) {
	for (float n : places[v]) {
	    vertices.value<float> (n);
	}
	for (uint32_t n : bones[v]) {
	    vertices.value<uint32_t> (n);
	}
	for (float n : weights[v]) {
	    vertices.value<float> (n);
	}
	vertices.value<float> (0.5f).value<float> (0.5f);
    }
    file.blob (vertices.bytes).blob ({ 0, 0, 1, 0, 2, 0 });

    const auto section = [&file] (const char* tag, const Writer& body) {
	file.text (tag);
	// a section says where it ends, counted from the start of the file
	file.value<uint32_t> (static_cast<uint32_t> (file.bytes.size () + 4 + body.bytes.size ()));
	file.bytes.insert (file.bytes.end (), body.bytes.begin (), body.bytes.end ());
    };
    const auto matrix = [] (Writer& out, const float x, const float y) {
	const float m[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, x, y, 0, 1 };
	out.value<uint32_t> (64);
	for (float n : m) {
	    out.value<float> (n);
	}
    };
    Writer skeleton;
    skeleton.value<uint32_t> (2);
    skeleton.text ("root").value<uint32_t> (1).value<uint32_t> (0xffffffff);
    matrix (skeleton, 0, 0);
    skeleton.text ("");
    skeleton.text ("tip").value<uint32_t> (1).value<uint32_t> (0);
    matrix (skeleton, 0, 1);
    skeleton.text (extras.tipSettings.c_str ());
    skeleton.value<uint16_t> (0).value<uint8_t> (extras.pose ? 1 : 0);
    if (extras.pose) {
	// the root as it is, the tip turned a quarter about z
	const float poses[2][16] = { { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 },
				     { 0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 1, 0, 0, 1, 0, 1 } };
	for (const auto& pose : poses) {
	    for (float n : pose) {
		skeleton.value<float> (n);
	    }
	}
    }
    skeleton.value<uint32_t> (0).value<uint16_t> (0).value<uint16_t> (0).value<uint8_t> (extras.boxes ? 1 : 0);
    if (extras.boxes) {
	// boxes two wide and one high, around each bone's part of the triangle
	for (int bone = 0; bone < 2; bone++) {
	    skeleton.value<float> (2.0f).value<float> (1.0f).value<float> (1.0f);
	    const float box[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, bone == 0 ? 0.5f : 1.5f, 0, 1 };
	    for (float n : box) {
		skeleton.value<float> (n);
	    }
	}
    }
    skeleton.value<uint8_t> (0);
    section (skeletonTag, skeleton);

    Writer animations;
    animations.value<uint32_t> (1);
    animations.value<uint64_t> (77).text ("wave").text ("loop").value<float> (2.0f).value<uint32_t> (2);
    animations.value<uint32_t> (0).value<uint32_t> (2);
    for (int bone = 0; bone < 2; bone++) {
	animations.value<uint32_t> (0).value<uint32_t> (3 * 36);
	for (int frame = 0; frame < 3; frame++) {
	    // the tip turns from nothing to a quarter turn and back
	    const float turn = bone == 1 && frame == 1 ? 1.5707964f : 0.0f;
	    const float numbers[9] = { 0, bone == 1 ? 1.0f : 0.0f, 0, 0, 0, turn, 1, 1, 1 };
	    for (float n : numbers) {
		animations.value<float> (n);
	    }
	}
    }
    if (animationVersion >= 3) {
	animations.value<uint32_t> (0).value<uint8_t> (0);
    }
    if (animationVersion >= 4) {
	animations.value<uint8_t> (0);
    }
    animations.value<uint32_t> (1).value<uint32_t> (1).text ("step");
    section (animationTag, animations);
    file.bytes.push_back (0);
    return file.bytes;
}
} // namespace

TEST_CASE ("Puppet files: the skeleton and the animations") {
    for (const int version : { 2, 4 }) {
	const std::string tag = version == 2 ? "MDLA0002" : "MDLA0004";
	const MdlFile model = MdlParser::parse (puppetFile ("MDLS0002", tag.c_str (), version));
	REQUIRE (model.meshes.size () == 1);
	REQUIRE (model.sections == std::vector<std::string> { "MDLS0002", tag });
	REQUIRE (model.bones.size () == 2);
	REQUIRE (model.bones[0].name == "root");
	REQUIRE (model.bones[0].parent == -1);
	REQUIRE (model.bones[1].parent == 0);
	REQUIRE (model.bones[1].bind[3] == glm::vec4 (0, 1, 0, 1));
	REQUIRE (model.bones[1].constraints == "{\"a\":null}");
	REQUIRE (model.animations.size () == 1);
	const MdlAnimation& wave = model.animations[0];
	REQUIRE (wave.id == 77);
	REQUIRE (wave.name == "wave");
	REQUIRE (wave.mode == "loop");
	REQUIRE (wave.fps == 2.0f);
	REQUIRE (wave.frames == 2);
	REQUIRE (wave.tracks.size () == 2);
	REQUIRE (wave.tracks[1].samples.size () == 27);
	REQUIRE (wave.tracks[1].samples[9 + 5] == Approx (1.5707964f));
	REQUIRE (wave.events == std::vector<std::pair<uint32_t, std::string>> { { 1, "step" } });
    }
    // an animation whose tracks do not fit the skeleton is left out; the rest is kept
    auto broken = puppetFile ("MDLS0002", "MDLA0004", 4);
    const MdlFile whole = MdlParser::parse (broken);
    broken.resize (broken.size () - 60);
    const MdlFile cut = MdlParser::parse (broken);
    REQUIRE (cut.bones.size () == 2);
    REQUIRE (cut.meshes.size () == whole.meshes.size ());
}

TEST_CASE ("Puppets: frames over time, poses between frames, and the mesh moved by its bones") {
    using namespace WallpaperEngine::Render;
    MdlFile model = MdlParser::parse (puppetFile ("MDLS0002", "MDLA0004", 4));
    MdlAnimation& wave = model.animations[0];

    // two frames a second, two steps: one second a round
    REQUIRE (PuppetAnimator::frameAt (wave, 0.25) == Approx (0.5f));
    REQUIRE (PuppetAnimator::frameAt (wave, 1.25) == Approx (0.5f));
    wave.mode = "mirror";
    REQUIRE (PuppetAnimator::frameAt (wave, 1.25) == Approx (1.5f));
    wave.mode = "single";
    REQUIRE (PuppetAnimator::frameAt (wave, 5.0) == Approx (2.0f));
    wave.mode = "loop";

    // half way to the quarter turn
    const auto half = PuppetAnimator::sample (wave.tracks[1], wave.frames, 0.5f);
    REQUIRE (glm::angle (half.rotation) == Approx (0.7853982f));
    REQUIRE (half.position == glm::vec3 (0, 1, 0));

    // nothing playing: every bone leaves its vertices where they are
    const auto still = PuppetAnimator::palette (model, {});
    REQUIRE (still.size () == 2);
    REQUIRE (glm::vec3 (still[1] * glm::vec4 (0, 2, 0, 1)) == glm::vec3 (0, 2, 0));

    // at the quarter turn the tip's vertex (one above the tip's joint) swings to its left
    std::vector<PuppetLayer> layers = { { .animation = 77, .time = 0.5 } };
    auto palette = PuppetAnimator::palette (model, layers);
    const glm::vec3 swung = glm::vec3 (palette[1] * glm::vec4 (0, 2, 0, 1));
    REQUIRE (swung.x == Approx (-1.0f));
    REQUIRE (swung.y == Approx (1.0f));
    const auto places = PuppetAnimator::skin (model.meshes[0], palette);
    REQUIRE (places.size () == 9);
    // the first vertex hangs on the root, the second on the tip, the third half on each
    REQUIRE (places[0] == Approx (0.0f).margin (1e-5));
    REQUIRE (places[3] == Approx (-1.0f));
    REQUIRE (places[4] == Approx (1.0f));
    REQUIRE (places[6] == Approx (0.5f).margin (1e-5));
    REQUIRE (places[7] == Approx (1.5f));

    // half shown: half the turn; hidden or unknown: none
    layers[0].blend = 0.5f;
    palette = PuppetAnimator::palette (model, layers);
    REQUIRE (glm::vec3 (palette[1] * glm::vec4 (0, 2, 0, 1)).x == Approx (-std::sin (0.7853982f)));
    layers[0].visible = false;
    REQUIRE (glm::vec3 (PuppetAnimator::palette (model, layers)[1] * glm::vec4 (0, 2, 0, 1)) == glm::vec3 (0, 2, 0));
    layers[0] = { .animation = 5 };
    REQUIRE (glm::vec3 (PuppetAnimator::palette (model, layers)[1] * glm::vec4 (0, 2, 0, 1)) == glm::vec3 (0, 2, 0));

    // on top of another layer: the turn is added to what is there
    layers = { { .animation = 77, .time = 0.5 }, { .animation = 77, .additive = true, .time = 0.5 } };
    const glm::vec3 twice = glm::vec3 (PuppetAnimator::palette (model, layers)[1] * glm::vec4 (0, 2, 0, 1));
    REQUIRE (twice.x == Approx (0.0f).margin (1e-4));
    REQUIRE (twice.y == Approx (0.0f).margin (1e-4));
}

TEST_CASE ("Puppet layers: play, pause, events, ends and single plays") {
    using namespace WallpaperEngine::Render;
    MdlFile model = MdlParser::parse (puppetFile ("MDLS0002", "MDLA0004", 4));
    const std::vector<WallpaperEngine::Data::Model::ImageAnimationLayerUniquePtr> none;
    PuppetRig rig (model, none);
    REQUIRE (rig.idle () == false);
    REQUIRE (rig.findAnimation ("wave") == &model.animations[0]);
    REQUIRE (rig.findAnimation ("77") == &model.animations[0]);
    REQUIRE (rig.findAnimation ("none") == nullptr);
    REQUIRE (rig.bone ("tip") == 1);
    REQUIRE (rig.bone ("1") == 1);
    REQUIRE (rig.bone ("7") == -1);

    PuppetRig::Layer* layer = rig.create ({ .animation = 77, .name = "wave" });
    const int serial = layer->serial;
    REQUIRE (rig.duration (*layer) == Approx (1.0));

    // the event at frame 1 is passed once a round; the end once a round
    const auto count = [] (const std::vector<PuppetRig::Event>& events, PuppetRig::Event::Kind kind) {
	return std::ranges::count_if (events, [kind] (const PuppetRig::Event& e) { return e.kind == kind; });
    };
    rig.step (0.4);
    REQUIRE (rig.takeEvents ().empty ());
    rig.step (0.2);
    auto events = rig.takeEvents ();
    REQUIRE (count (events, PuppetRig::Event::Kind::Animation) == 1);
    REQUIRE (events[0].name == "step");
    REQUIRE (events[0].frame == 1.0);
    REQUIRE (events[0].layer == serial);
    rig.step (0.5);
    events = rig.takeEvents ();
    REQUIRE (count (events, PuppetRig::Event::Kind::Ended) == 1);
    REQUIRE (count (events, PuppetRig::Event::Kind::Animation) == 0);

    // paused: time stands still; a frame put on is kept
    rig.find (serial)->playing = false;
    rig.setFrame (*rig.find (serial), 1.0);
    rig.step (0.3);
    REQUIRE (rig.frame (*rig.find (serial)) == Approx (1.0));
    REQUIRE (rig.takeEvents ().empty ());
    // the tip at its quarter turn
    REQUIRE (glm::vec3 (rig.skeleton ().world[1] * glm::vec4 (0, 1, 0, 1)).x == Approx (-1.0f));

    // a single play goes before the layers that add, ends once and is gone
    rig.find (serial)->additive = true;
    const int single = rig.create ({ .animation = 77, .single = true, .autosort = true })->serial;
    REQUIRE (rig.layers ().front ().serial == single);
    rig.step (0.9);
    REQUIRE (rig.takeEvents ().size () == 1);
    rig.step (0.2);
    events = rig.takeEvents ();
    REQUIRE (count (events, PuppetRig::Event::Kind::Ended) == 1);
    REQUIRE (rig.find (single) == nullptr);
    REQUIRE (rig.layers ().size () == 1);
    REQUIRE (rig.destroy (serial));
    REQUIRE (rig.idle () == false);
    (void)rig.skeleton ();
    REQUIRE (rig.idle ());
}

TEST_CASE ("Puppet layers: fading in and out over the blend time") {
    using namespace WallpaperEngine::Render;
    MdlFile model = MdlParser::parse (puppetFile ("MDLS0002", "MDLA0004", 4));
    const std::vector<WallpaperEngine::Data::Model::ImageAnimationLayerUniquePtr> none;
    PuppetRig rig (model, none);
    PuppetRig::Layer* layer = rig.create ({ .animation = 77, .blend = 0.8f, .blendIn = true, .blendTime = 0.25f });
    layer->time = 0.125;
    REQUIRE (rig.weight (*layer) == Approx (0.4f));
    layer->time = 0.3;
    REQUIRE (rig.weight (*layer) == Approx (0.8f));
    // faded in once: the next round starts at full strength
    layer->time = 1.05;
    REQUIRE (rig.weight (*layer) == Approx (0.8f));

    // the fade takes at most half the animation
    layer->blendOut = true;
    layer->blendTime = 5.0f;
    layer->time = 0.75;
    REQUIRE (rig.weight (*layer) == Approx (0.4f));
}

TEST_CASE ("Puppet bones: poses set by scripts, angles and whole matrices") {
    using namespace WallpaperEngine::Render;
    const glm::vec3 angles (0.3f, -0.5f, 1.1f);
    REQUIRE (
	glm::all (glm::epsilonEqual (PuppetAnimator::toAngles (PuppetAnimator::fromAngles (angles)), angles, 1e-4f))
    );
    PuppetAnimator::Pose pose;
    pose.position = { 1, 2, 3 };
    pose.rotation = PuppetAnimator::fromAngles (angles);
    pose.scale = { 2, 2, 2 };
    const auto back = PuppetAnimator::decompose (PuppetAnimator::matrix (pose));
    REQUIRE (glm::all (glm::epsilonEqual (back.position, pose.position, 1e-4f)));
    REQUIRE (glm::all (glm::epsilonEqual (back.scale, pose.scale, 1e-4f)));
    REQUIRE (std::abs (glm::dot (back.rotation, pose.rotation)) == Approx (1.0f));

    MdlFile model = MdlParser::parse (puppetFile ("MDLS0002", "MDLA0004", 4));
    const std::vector<WallpaperEngine::Data::Model::ImageAnimationLayerUniquePtr> none;
    PuppetRig rig (model, none);
    // the tip turned a quarter about z: its end swings left
    PuppetAnimator::Pose turned = rig.skeleton ().local[1];
    turned.rotation = PuppetAnimator::fromAngles ({ 0, 0, 1.5707964f });
    rig.setLocalPose (1, turned);
    REQUIRE (glm::vec3 (rig.skeleton ().world[1] * glm::vec4 (0, 1, 0, 1)).x == Approx (-1.0f));
    // put back in the model where it was at rest
    rig.setWorldTransform (1, glm::translate (glm::mat4 (1.0f), glm::vec3 (0, 1, 0)));
    REQUIRE (glm::vec3 (rig.skeleton ().world[1] * glm::vec4 (0, 1, 0, 1)).x == Approx (0.0f).margin (1e-5));
    // the mesh follows, normals included when the mesh has them
    const auto moved = PuppetAnimator::skinVertices (model.meshes[0], rig.skeleton ().palette);
    REQUIRE (moved == model.meshes[0].vertices);
}

TEST_CASE ("Puppet files: the bones' own pose, hit boxes, and sections read on their own") {
    using namespace WallpaperEngine::Render;
    const MdlFile plain = MdlParser::parse (puppetFile ("MDLS0002", "MDLA0004", 4));
    REQUIRE (plain.bones[1].pose == plain.bones[1].bind);
    REQUIRE_FALSE (plain.bones[1].hasHitBox);
    // what follows the skeleton is read whatever the skeleton leaves unread
    REQUIRE (plain.animations.size () == 1);

    const MdlFile posed = MdlParser::parse (puppetFile ("MDLS0002", "MDLA0004", 4, { .pose = true, .boxes = true }));
    REQUIRE (posed.animations.size () == 1);
    REQUIRE (posed.bones[1].bind[3] == glm::vec4 (0, 1, 0, 1));
    REQUIRE (posed.bones[1].pose[0][1] == 1.0f);
    // the pose is what nothing playing shows, and what the mesh is moved from: the tip's vertex
    // one above its joint swings left
    const auto palette = PuppetAnimator::palette (posed, {});
    REQUIRE (glm::vec3 (palette[1] * glm::vec4 (0, 2, 0, 1)).x == Approx (-1.0f));

    REQUIRE (posed.bones[0].hasHitBox);
    REQUIRE (posed.bones[0].hitBoxSize == glm::vec3 (2, 1, 1));
    const std::vector<WallpaperEngine::Data::Model::ImageAnimationLayerUniquePtr> none;
    const MdlFile boxed = MdlParser::parse (puppetFile ("MDLS0002", "MDLA0004", 4, { .boxes = true }));
    PuppetRig rig (boxed, none);
    REQUIRE (rig.hitBone ({ 0.0f, 0.2f }) == 0);
    REQUIRE (rig.hitBone ({ 0.5f, 1.6f }) == 1);
    REQUIRE (rig.hitBone ({ 3.0f, 0.5f }) == -1);
    // the box goes with its bone
    PuppetAnimator::Pose turned = rig.skeleton ().local[1];
    turned.rotation = PuppetAnimator::fromAngles ({ 0, 0, 1.5707964f });
    rig.setLocalPose (1, turned);
    REQUIRE (rig.hitBone ({ -0.5f, 1.0f }) == 1);
    REQUIRE (rig.hitBone ({ 0.5f, 1.6f }) == -1);
}

TEST_CASE ("Bone physics: settings, swinging behind, settling, gravity and pushes") {
    using namespace WallpaperEngine::Render;
    REQUIRE_FALSE (BonePhysics::parse ("").has_value ());
    REQUIRE_FALSE (BonePhysics::parse ("{\"a\":null,\"tp\":\"10 0 0\"}").has_value ());
    // a bone swings only when it is a spring ("se") or stiff ("re") as well
    REQUIRE_FALSE (BonePhysics::parse ("{\"r\":true}").has_value ());
    const auto read = BonePhysics::parse (
	"{\"r\":true,\"se\":true,\"rs\":250,\"rf\":35,\"ri\":-5,\"ge\":true,\"gd\":\"0 -1 0\","
	"\"m\":20,\"tp\":\"156.9 0 0\",\"tm\":50,\"la\":true,\"lamin\":\"0 0 -1\",\"lamax\":\"0 0 0.5\"}"
    );
    REQUIRE (read.has_value ());
    REQUIRE (read->rotation);
    REQUIRE_FALSE (read->translation);
    REQUIRE (read->rotationStiffness == 250.0f);
    REQUIRE (read->mass == 20.0f);
    REQUIRE (read->tip.x == Approx (78.45f));
    REQUIRE (read->angleMax.z == 0.5f);

    const std::vector<WallpaperEngine::Data::Model::ImageAnimationLayerUniquePtr> none;
    const auto tipOf = [] (PuppetRig& rig) { return glm::vec3 (rig.skeleton ().world[1] * glm::vec4 (0, 1, 0, 1)); };

    // a swinging tip: at rest it stays where it is
    const std::string swing = "{\"r\":true,\"se\":true,\"rs\":60,\"rf\":20,\"tp\":\"0 1 0\"}";
    MdlFile model = MdlParser::parse (puppetFile ("MDLS0002", "MDLA0004", 4, { .tipSettings = swing }));
    PuppetRig still (model, none);
    REQUIRE (still.hasPhysics ());
    REQUIRE_FALSE (still.idle ());
    for (int frame = 0; frame < 30; frame++) {
	still.step (1.0 / 30.0);
    }
    REQUIRE (tipOf (still).x == Approx (0.0f).margin (1e-3));

    // pushed: it swings, and comes back
    still.impulse (1, { 5.0f, 0.0f, 0.0f }, glm::vec3 (0.0f));
    still.step (1.0 / 30.0);
    REQUIRE (tipOf (still).x > 0.05f);
    for (int frame = 0; frame < 300; frame++) {
	still.step (1.0 / 30.0);
    }
    REQUIRE (tipOf (still).x == Approx (0.0f).margin (1e-2));
    REQUIRE (glm::length (tipOf (still) - glm::vec3 (0, 1, 0)) < 1.5f);

    // gravity to the side, with a soft spring: it leans that way and stays there, within its limit
    const std::string hanging = "{\"r\":true,\"se\":true,\"rs\":1,\"rf\":50,\"ge\":true,\"gd\":\"1 0 0\","
				"\"tp\":\"0 1 0\",\"la\":true,\"lamin\":\"0 0 -0.5\",\"lamax\":\"0 0 0.5\"}";
    model = MdlParser::parse (puppetFile ("MDLS0002", "MDLA0004", 4, { .tipSettings = hanging }));
    PuppetRig leaning (model, none);
    for (int frame = 0; frame < 300; frame++) {
	leaning.step (1.0 / 30.0);
    }
    const glm::vec3 leant = tipOf (leaning) - glm::vec3 (0, 1, 0);
    // turned right (clockwise, a negative turn) by the limit at most
    REQUIRE (leant.x > 0.3f);
    REQUIRE (std::atan2 (leant.x, leant.y) == Approx (0.5f).margin (1e-3));
    leaning.resetPhysics (-1);
    leaning.step (1.0 / 30.0);
    REQUIRE (tipOf (leaning).x < leant.x);
}
