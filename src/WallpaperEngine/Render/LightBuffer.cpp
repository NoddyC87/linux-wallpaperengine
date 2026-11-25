#include "LightBuffer.h"

#include <algorithm>
#include <cmath>
#include <sstream>

#include <glm/gtc/matrix_transform.hpp>

using namespace WallpaperEngine::Render;

namespace {
/**
 * Views are worked out with depth from 0 (near) to 1 (far) and the picture's top up, which is
 * what materials look shadows up with. They are drawn upside down, so that the first row of the
 * shadow picture is the view's top, and with the depth OpenGL expects (-1 to 1).
 */
glm::mat4 forDrawing (const glm::mat4& view, const float scaleX = 1.0f, const float scaleY = 1.0f) {
    glm::mat4 fix (1.0f);
    fix[0][0] = scaleX;
    fix[1][1] = -scaleY;
    fix[2][2] = 2.0f;
    fix[3][2] = -1.0f;
    return fix * view;
}

glm::vec3 axis (const glm::mat4& world, const int column, const glm::vec3& fallback) {
    const glm::vec3 value (world[column]);
    return glm::length (value) > 1e-9f ? glm::normalize (value) : fallback;
}

/** Which way a point light's six views look: the turn from the scene into each view */
const glm::mat3 PointFaces[6] = {
    // towards +x, -x, +y, -y, +z, -z; as columns
    glm::mat3 (0, 0, -1, 0, 1, 0, 1, 0, 0),  glm::mat3 (0, 0, 1, 0, 1, 0, -1, 0, 0),
    glm::mat3 (1, 0, 0, 0, 0, -1, 0, 1, 0),  glm::mat3 (1, 0, 0, 0, 0, 1, 0, -1, 0),
    glm::mat3 (-1, 0, 0, 0, 1, 0, 0, 0, -1), glm::mat3 (1.0f),
};
} // namespace

LightCounts LightCounts::make (
    const int point, const int spot, const int tube, const int directional, const int spotShadow, const int spotCookie,
    const int spotShadowCookie, const int directionalShadow, const int pointShadow, const int shadowQuality
) {
    LightCounts counts { point, spot, tube, directional };
    counts.shadowQuality = std::clamp (shadowQuality, 0, 4);
    if (counts.shadowQuality == 0) {
	counts.spotCookie = spotCookie | spotShadowCookie;
	return counts;
    }
    counts.spotShadow = spotShadow;
    counts.spotCookie = spotCookie;
    counts.spotShadowCookie = spotShadowCookie;
    counts.directionalShadow = directionalShadow;
    counts.pointShadow = pointShadow;
    return counts;
}

ShadowAtlas ShadowAtlas::make (const LightCounts& counts) {
    ShadowAtlas atlas;
    const int tiles = counts.tiles ();
    if (tiles == 0) {
	return atlas;
    }
    atlas.tileSize = counts.shadowQuality >= 4 ? 1024 : counts.shadowQuality == 3 ? 512 : 256;
    atlas.columns = static_cast<int> (std::ceil (std::sqrt (static_cast<float> (tiles))));
    atlas.rows = (tiles + atlas.columns - 1) / atlas.columns;
    return atlas;
}

glm::vec4 ShadowAtlas::pixels (const int tile) const {
    if (this->columns == 0) {
	return glm::vec4 (0.0f);
    }
    const auto size = static_cast<float> (this->tileSize);
    return { static_cast<float> (tile % this->columns) * size, static_cast<float> (tile / this->columns) * size, size,
	     size };
}

glm::vec4 ShadowAtlas::fractions (const int tile) const {
    if (this->columns == 0) {
	return glm::vec4 (0.0f);
    }
    const glm::vec4 box = this->pixels (tile);
    const auto width = static_cast<float> (this->width ());
    const auto height = static_cast<float> (this->height ());
    return { box.x / width, box.y / height, box.z / width, box.w / height };
}

const glm::mat3* LightBuffer::pointFaces () { return PointFaces; }

float LightBuffer::pointMargin (const int shadowQuality) {
    // the views overlap a little at their edges, less the finer the picture is
    return shadowQuality >= 4 ? 0.49f : shadowQuality == 3 ? 0.48f : 0.47f;
}

void LightBuffer::resize (const LightCounts& counts) {
    for (auto* list : { &this->pointColor, &this->pointOrigin }) {
	list->assign (static_cast<size_t> (counts.point), glm::vec4 (0.0f));
    }
    for (auto* list : { &this->spotColor, &this->spotOrigin, &this->spotDirection, &this->spotExponent }) {
	list->assign (static_cast<size_t> (counts.spot), glm::vec4 (0.0f));
    }
    for (auto* list : { &this->tubeColor, &this->tubeOriginA, &this->tubeOriginB }) {
	list->assign (static_cast<size_t> (counts.tube), glm::vec4 (0.0f));
    }
    for (auto* list : { &this->directionalColor, &this->directionalDirection }) {
	list->assign (static_cast<size_t> (counts.directional), glm::vec4 (0.0f));
    }
    this->shadowProjection.assign (static_cast<size_t> (counts.projections ()), glm::mat4 (0.0f));
    this->shadowProjectionTransform.assign (static_cast<size_t> (counts.projections ()), glm::vec4 (0.0f));
    this->shadowPointProjection.assign (static_cast<size_t> (counts.pointShadow), glm::vec4 (0.0f));
    this->shadowPointProjectionTransform.assign (static_cast<size_t> (counts.pointShadow), glm::vec4 (0.0f));
    this->views.clear ();
    this->volumes.clear ();
}

std::vector<size_t> LightBuffer::order (const std::vector<LightInput>& lights, const glm::vec3& reference) {
    std::vector<size_t> order (lights.size ());
    std::vector<float> keys (lights.size ());
    for (size_t i = 0; i < lights.size (); i++) {
	order[i] = i;
	keys[i] = glm::dot (glm::vec3 (lights[i].world[3]), reference);
    }
    const auto flags = [&lights] (const size_t i) { return (lights[i].shadow ? 1 : 0) | (lights[i].cookie ? 2 : 0); };
    // stable, so that equal lights keep the order the scene lists them in
    std::ranges::stable_sort (order, [&] (const size_t a, const size_t b) {
	if (lights[a].kind != lights[b].kind) {
	    return lights[a].kind < lights[b].kind;
	}
	// plain lights first, then shadowed, cookie, both: over a kind's cap the shadowed and cookie
	// lights are the ones left out, as in Wallpaper Engine
	if (flags (a) != flags (b)) {
	    return flags (a) < flags (b);
	}
	return keys[a] < keys[b];
    });
    return order;
}

void LightBuffer::fill (const LightCounts& counts, std::vector<LightInput> lights, const LightView& view) {
    this->resize (counts);
    // a place without a light shines from above with no colour
    for (auto& direction : this->directionalDirection) {
	direction = glm::vec4 (0.0f, 1.0f, 0.0f, 0.0f);
    }
    const ShadowAtlas atlas = ShadowAtlas::make (counts);
    const bool shadows = counts.shadowQuality > 0;

    // Places in the lists. Spot lights: with shadow and cookie, with cookie, with shadow, the
    // rest; a spot light's place among the first three groups is also its view's place.
    const int spotStart[4] = { counts.spotShadowCookie + counts.spotCookie + counts.spotShadow,
			       counts.spotShadowCookie + counts.spotCookie, counts.spotShadowCookie, 0 };
    const int spotEnd[4] = { counts.spot, spotStart[0], spotStart[1], spotStart[2] };
    int spotNext[4] = { spotStart[0], spotStart[1], spotStart[2], spotStart[3] };
    int pointNext[2] = { counts.pointShadow, 0 };
    int directionalNext[2] = { counts.directionalShadow, 0 };
    int tube = 0;
    // Squares of the shadow picture: spot lights with shadow and cookie, spot lights with a
    // shadow, the ranges of directional lights, point lights.
    const int spotShadowTile = counts.spotShadowCookie - spotStart[1];
    const int cascadeTile = counts.spotShadowCookie + counts.spotShadow;
    const int pointTile = cascadeTile + 3 * counts.directionalShadow;

    for (const size_t index : order (lights, view.forward)) {
	const LightInput& light = lights[index];
	const glm::vec3 position (light.world[3]);
	const glm::vec3 colour = light.colour * light.intensity;
	// lights shine down their own -z, with their own y up
	const glm::vec3 forward = -axis (light.world, 2, glm::vec3 (0.0f, 0.0f, 1.0f));
	glm::vec3 up = axis (light.world, 1, glm::vec3 (0.0f, 1.0f, 0.0f));
	if (std::abs (glm::dot (up, forward)) > 0.999f) {
	    up = axis (light.world, 0, glm::vec3 (1.0f, 0.0f, 0.0f));
	}
	// shadow views: from the light's size (at least 0.05) or, in a flat scene, 1; out to its
	// radius, as Wallpaper Engine sets them
	const float nearest = view.flat ? 1.0f : std::max (0.05f, light.sourceSize);
	const float reach = std::max (light.radius, nearest + 0.01f);

	switch (light.kind) {
	    case LightInput::Point:
		{
		    int group = shadows && light.shadow && pointNext[1] < counts.pointShadow ? 1 : 0;
		    if (group == 0 && pointNext[0] >= counts.point) {
			break;
		    }
		    const int place = pointNext[group]++;
		    this->pointColor[place] = glm::vec4 (colour, light.radius);
		    this->pointOrigin[place] = glm::vec4 (position, light.exponent);
		    LightVolume* volume = nullptr;
		    if (light.volumetric) {
			volume = &this->volumes.emplace_back ();
			volume->origin = position;
			volume->colour = light.colour;
			volume->intensity = light.intensity;
			volume->radius = std::max (light.radius, 1e-3f);
			volume->density = light.density;
			volume->exponent = light.volumetricsExponent;
		    }
		    if (group == 1) {
			// six views a quarter turn wide, two beside each other and three above each other
			const glm::mat4 lens = glm::perspectiveRH_ZO (glm::radians (90.0f), 1.0f, nearest, reach);
			const glm::vec4 box = atlas.pixels (pointTile + place);
			const float margin = pointMargin (counts.shadowQuality) * 2.0f;
			this->shadowPointProjection[place] = { lens[2][2], lens[3][2], lens[2][3], lens[3][3] };
			this->shadowPointProjectionTransform[place] = atlas.fractions (pointTile + place);
			if (volume != nullptr) {
			    volume->shadow = true;
			    volume->pointProjection = this->shadowPointProjection[place];
			    volume->square = this->shadowPointProjectionTransform[place];
			}
			for (int face = 0; face < 6; face++) {
			    const glm::mat4 turn
				= glm::mat4 (PointFaces[face]) * glm::translate (glm::mat4 (1.0f), -position);
			    this->views.push_back (
				{
				    .render = forDrawing (lens * turn, margin, margin),
				    .viewport = { box.x + static_cast<float> (face % 2) * box.z * 0.5f,
						  box.y + static_cast<float> (face / 2) * box.w * 0.3333f, box.z * 0.5f,
						  box.w * 0.3333f },
				}
			    );
			}
		    }
		    break;
		}
	    case LightInput::Spot:
		{
		    // the group the light asks for, then the next one that has room
		    int group = (shadows && light.shadow ? 1 : 0) | (light.cookie ? 2 : 0);
		    const int fallbacks[4][4]
			= { { 0, -1, -1, -1 }, { 1, 0, -1, -1 }, { 2, 0, -1, -1 }, { 3, 2, 1, 0 } };
		    int chosen = -1;
		    for (const int candidate : fallbacks[group]) {
			if (candidate >= 0 && spotNext[candidate] < spotEnd[candidate]) {
			    chosen = candidate;
			    break;
			}
		    }
		    if (chosen < 0) {
			break;
		    }
		    group = chosen;
		    const int place = spotNext[group]++;
		    this->spotColor[place] = glm::vec4 (colour, light.radius);
		    this->spotOrigin[place] = glm::vec4 (position, std::cos (glm::radians (light.innerCone)));
		    this->spotDirection[place] = glm::vec4 (forward, std::cos (glm::radians (light.outerCone)));
		    this->spotExponent[place] = glm::vec4 (light.exponent, 0.0f, 0.0f, 0.0f);
		    LightVolume* volume = nullptr;
		    if (light.volumetric) {
			volume = &this->volumes.emplace_back ();
			volume->spot = true;
			volume->origin = position;
			volume->forward = forward;
			volume->colour = light.colour;
			volume->intensity = light.intensity;
			volume->radius = std::max (light.radius, 1e-3f);
			volume->innerCos = this->spotOrigin[place].w;
			volume->outerCos = this->spotDirection[place].w;
			volume->density = light.density;
			volume->exponent = light.volumetricsExponent;
		    }
		    if (group != 0) {
			// what the light sees: as wide as its outer cone
			const float angle = glm::radians (glm::clamp (light.outerCone * 2.0f, 1.0f, 170.0f));
			const glm::mat4 seen = glm::perspectiveRH_ZO (angle, 1.0f, nearest, reach)
			    * glm::lookAt (position, position + forward, up);
			this->shadowProjection[place] = seen;
			if (volume != nullptr) {
			    volume->seen = seen;
			    volume->cookie = group >= 2;
			    volume->shadow = group != 2;
			}
			if (group != 2) {
			    const int tile = group == 3 ? place : spotShadowTile + place;
			    this->shadowProjectionTransform[place] = atlas.fractions (tile);
			    if (volume != nullptr) {
				volume->square = atlas.fractions (tile);
			    }
			    this->views.push_back ({ .render = forDrawing (seen), .viewport = atlas.pixels (tile) });
			}
		    }
		    break;
		}
	    case LightInput::Tube:
		if (tube < counts.tube) {
		    this->tubeColor[tube] = glm::vec4 (colour, light.radius);
		    this->tubeOriginA[tube] = glm::vec4 (position, light.exponent);
		    this->tubeOriginB[tube]
			= glm::vec4 (glm::vec3 (light.world * glm::vec4 (light.controlPoint, 1.0f)), 0.0f);
		    tube++;
		}
		break;
	    case LightInput::Directional:
		{
		    const int group = shadows && light.shadow && directionalNext[1] < counts.directionalShadow ? 1 : 0;
		    if (group == 0 && directionalNext[0] >= counts.directional) {
			break;
		    }
		    const int place = directionalNext[group]++;
		    this->directionalColor[place] = glm::vec4 (colour, 1.0f);
		    // towards the light
		    this->directionalDirection[place] = glm::vec4 (-forward, 0.0f);
		    if (group == 1) {
			// three boxes around what the camera looks at, each wider than the one before
			const float deep = std::max (light.cascades.y * 4.0f, 1e-3f);
			const float depths[3] = { deep, deep, std::max (light.cascades.z * 1.5f, deep) };
			for (int range = 0; range < 3; range++) {
			    const float wide = std::max (light.cascades[range], 1e-3f);
			    const glm::vec3 middle
				= view.flat ? glm::vec3 (0.0f) : view.eye + view.forward * (wide * 0.5f);
			    const glm::mat4 seen
				= glm::orthoRH_ZO (
				      -wide * 0.5f, wide * 0.5f, -wide * 0.5f, wide * 0.5f, 0.0f, depths[range]
				  )
				* glm::lookAt (middle - forward * (depths[range] * 0.5f), middle, up);
			    const int slot = spotStart[0] + place * 3 + range;
			    const int tile = cascadeTile + place * 3 + range;
			    this->shadowProjection[slot] = seen;
			    this->shadowProjectionTransform[slot] = atlas.fractions (tile);
			    this->views.push_back ({ .render = forDrawing (seen), .viewport = atlas.pixels (tile) });
			}
		    }
		    break;
		}
	}
    }
}

void LightBuffer::combos (const LightCounts& counts, std::map<std::string, int>& combos) {
    if (!counts.any ()) {
	return;
    }
    combos.insert_or_assign ("LIGHTS_POINT", counts.point);
    combos.insert_or_assign ("LIGHTS_SPOT", counts.spot);
    combos.insert_or_assign ("LIGHTS_TUBE", counts.tube);
    combos.insert_or_assign ("LIGHTS_DIRECTIONAL", counts.directional);
    combos.insert_or_assign ("LIGHTS_SPOT_SHADOW", counts.spotShadow);
    combos.insert_or_assign ("LIGHTS_SPOT_COOKIE", counts.spotCookie);
    combos.insert_or_assign ("LIGHTS_SPOT_SHADOW_COOKIE", counts.spotShadowCookie);
    combos.insert_or_assign ("LIGHTS_DIRECTIONAL_SHADOW", counts.directionalShadow);
    combos.insert_or_assign ("LIGHTS_POINT_SHADOW", counts.pointShadow);
    if (counts.shadows ()) {
	combos.insert_or_assign ("LIGHTS_SHADOW_MAPPING", 1);
	combos.insert_or_assign ("LIGHTS_SHADOW_MAPPING_QUALITY", counts.shadowQuality);
    }
    if (counts.spotCookie + counts.spotShadowCookie > 0) {
	combos.insert_or_assign ("LIGHTS_COOKIE", 1);
    }
}

std::string LightBuffer::shaderModule (const LightCounts& counts) {
    std::ostringstream out;
    const auto list = [&out] (const char* type, const char* name, const int count) {
	if (count > 0) {
	    out << "uniform " << type << " " << name << "[" << count << "];\n";
	}
    };
    out << "// begin of generated module LightingV1\n";
    list ("vec4", "g_LPoint_Color", counts.point);
    list ("vec4", "g_LPoint_Origin", counts.point);
    list ("vec4", "g_LSpot_Color", counts.spot);
    list ("vec4", "g_LSpot_Origin", counts.spot);
    list ("vec4", "g_LSpot_Direction", counts.spot);
    list ("vec4", "g_LSpot_Exponent", counts.spot);
    list ("vec4", "g_LTube_Color", counts.tube);
    list ("vec4", "g_LTube_OriginA", counts.tube);
    list ("vec4", "g_LTube_OriginB", counts.tube);
    list ("vec4", "g_LDirectional_Color", counts.directional);
    list ("vec4", "g_LDirectional_Direction", counts.directional);
    list ("mat4", "g_LFeature_ShadowProjection", counts.projections ());
    list ("vec4", "g_LFeature_ShadowProjectionTransform", counts.projections ());
    list ("vec4", "g_LFeature_ShadowPointProjection", counts.pointShadow);
    list ("vec4", "g_LFeature_ShadowPointProjectionTransform", counts.pointShadow);

    // Every light adds its share through the lighting header's functions: lights with a place
    // (the vector from the surface to the light, colour, radius, falloff exponent) and lights
    // that shine from one direction everywhere. `share` is how much of the light arrives: 1, or
    // what the shadow picture says. A material that cannot read the shadow picture or the
    // cookie (it names no sampler for it) is lit as if there were none.
    const char* tail = ", specularTint, ambient, roughness, metallic, share);\n";
    out << "vec3 PerformLighting_V1(vec3 worldPos, vec3 color, vec3 normal, vec3 viewVector, vec3 specularTint, "
	   "vec3 ambient, float roughness, float metallic)\n{\n\tvec3 light = vec3(0.0);\n";

    for (int i = 0; i < counts.point; i++) {
	out << "\t{\n\t\tvec3 toLight = g_LPoint_Origin[" << i << "].xyz - worldPos;\n\t\tfloat share = 1.0;\n";
	if (i < counts.pointShadow) {
	    out << "#ifdef SHADOW_ATLAS_SAMPLER\n"
		<< "\t\tshare = PerformPointShadowMapping(CalculateProjectedCoordsPoint(worldPos, g_LPoint_Origin[" << i
		<< "].xyz, g_LFeature_ShadowPointProjection[" << i << "], g_LFeature_ShadowPointProjectionTransform["
		<< i << "]));\n#endif\n";
	}
	out << "\t\tlight += ComputePBRLightShadow(normal, toLight, viewVector, color, g_LPoint_Color[" << i
	    << "].rgb, g_LPoint_Color[" << i << "].w, g_LPoint_Origin[" << i << "].w" << tail << "\t}\n";
    }

    const int withCookie = counts.spotShadowCookie + counts.spotCookie;
    const int withView = withCookie + counts.spotShadow;
    for (int i = 0; i < counts.spot; i++) {
	const bool cookie = i < withCookie;
	const bool shadow = i < counts.spotShadowCookie || (i >= withCookie && i < withView);
	// full strength inside the inner cone, none outside the outer one
	out << "\t{\n\t\tvec3 toLight = g_LSpot_Origin[" << i << "].xyz - worldPos;\n\t\tfloat share = 1.0;\n"
	    << "\t\tfloat cone = -dot(normalize(toLight), g_LSpot_Direction[" << i << "].xyz);\n"
	    << "\t\tvec3 shine = vec3(smoothstep(g_LSpot_Direction[" << i << "].w, g_LSpot_Origin[" << i
	    << "].w, cone));\n";
	if (cookie || shadow) {
	    out << "\t\tvec3 seen = CalculateProjectedCoords(worldPos, g_LFeature_ShadowProjection[" << i << "]);\n";
	}
	if (cookie) {
	    // the picture takes the cone's place; nothing shines past its edges
	    out << "#ifdef COOKIE_SAMPLER\n"
		<< "\t\tshine = texSample2D(COOKIE_SAMPLER, seen.xy).rgb * step(max(abs(seen.x - 0.5), "
		   "abs(seen.y - 0.5)), 0.5);\n#endif\n";
	}
	if (shadow) {
	    out << "#ifdef SHADOW_ATLAS_SAMPLER\n"
		<< "\t\tshare = PerformShadowMapping(seen, g_LFeature_ShadowProjectionTransform[" << i
		<< "]);\n#endif\n";
	}
	out << "\t\tlight += ComputePBRLightShadow(normal, toLight, viewVector, color, g_LSpot_Color[" << i
	    << "].rgb * shine, g_LSpot_Color[" << i << "].w, g_LSpot_Exponent[" << i << "].x" << tail << "\t}\n";
    }

    for (int i = 0; i < counts.tube; i++) {
	// lit from the nearest point of the tube
	out << "\t{\n\t\tvec3 toLight = PointSegmentDelta(worldPos, g_LTube_OriginA[" << i << "].xyz, g_LTube_OriginB["
	    << i << "].xyz);\n\t\tfloat share = 1.0;\n"
	    << "\t\tlight += ComputePBRLightShadow(normal, toLight, viewVector, color, g_LTube_Color[" << i
	    << "].rgb, g_LTube_Color[" << i << "].w, g_LTube_OriginA[" << i << "].w" << tail << "\t}\n";
    }

    for (int i = 0; i < counts.directional; i++) {
	out << "\t{\n\t\tfloat share = 1.0;\n";
	if (i < counts.directionalShadow) {
	    // the narrowest range the point lies in; outside all three there is no shadow
	    const int first = withView + i * 3;
	    out << "#ifdef SHADOW_ATLAS_SAMPLER\n";
	    for (int range = 0; range < 3; range++) {
		out << "\t\tvec4 range" << range << " = CalculateProjectedCoordsCascades(worldPos, "
		    << "g_LFeature_ShadowProjection[" << first + range << "]);\n";
	    }
	    out << "\t\tvec3 where = mix(mix(range0.xyz, range1.xyz, range0.w), range2.xyz, range1.w * range0.w);\n"
		<< "\t\tvec4 square = mix(mix(g_LFeature_ShadowProjectionTransform[" << first
		<< "], g_LFeature_ShadowProjectionTransform[" << first + 1
		<< "], range0.w), g_LFeature_ShadowProjectionTransform[" << first + 2 << "], range1.w * range0.w);\n"
		<< "\t\tshare = max(range0.w * range1.w * range2.w, PerformShadowMapping(where, square));\n#endif\n";
	}
	out << "\t\tlight += ComputePBRLightShadowInfinite(normal, g_LDirectional_Direction[" << i
	    << "].xyz, viewVector, color, g_LDirectional_Color[" << i << "].rgb" << tail << "\t}\n";
    }
    out << "\treturn light;\n}\n// end of generated module LightingV1\n";
    return out.str ();
}
