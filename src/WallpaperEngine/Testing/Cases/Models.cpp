#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstring>
#include <string>
#include <vector>

#include "WallpaperEngine/Data/Parsers/MdlParser.h"
#include "WallpaperEngine/Render/Camera.h"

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
    REQUIRE_FALSE (mesh.hasBounds);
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
