#include "LightBuffer.h"

#include <algorithm>
#include <cmath>
#include <sstream>

using namespace WallpaperEngine::Render;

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
	if (flags (a) != flags (b)) {
	    return flags (a) > flags (b);
	}
	return keys[a] < keys[b];
    });
    return order;
}

void LightBuffer::fill (const LightCounts& counts, std::vector<LightInput> lights, const glm::vec3& reference) {
    this->resize (counts);
    // a place without a light shines from above with no colour
    for (auto& direction : this->directionalDirection) {
	direction = glm::vec4 (0.0f, 1.0f, 0.0f, 0.0f);
    }

    size_t point = 0, spot = 0, tube = 0, directional = 0;
    for (const size_t index : order (lights, reference)) {
	const LightInput& light = lights[index];
	const glm::vec3 position (light.world[3]);
	const glm::vec3 colour = light.colour * light.intensity;
	// lights shine down their own -z
	const glm::vec3 axis = glm::vec3 (light.world[2]);
	const glm::vec3 forward = glm::length (axis) > 1e-9f ? -glm::normalize (axis) : glm::vec3 (0.0f, 0.0f, -1.0f);

	switch (light.kind) {
	    case LightInput::Point:
		if (point < this->pointColor.size ()) {
		    this->pointColor[point] = glm::vec4 (colour, light.radius);
		    this->pointOrigin[point] = glm::vec4 (position, light.exponent);
		    point++;
		}
		break;
	    case LightInput::Spot:
		if (spot < this->spotColor.size ()) {
		    this->spotColor[spot] = glm::vec4 (colour, light.radius);
		    this->spotOrigin[spot] = glm::vec4 (position, std::cos (glm::radians (light.innerCone)));
		    this->spotDirection[spot] = glm::vec4 (forward, std::cos (glm::radians (light.outerCone)));
		    this->spotExponent[spot] = glm::vec4 (light.exponent, 0.0f, 0.0f, 0.0f);
		    spot++;
		}
		break;
	    case LightInput::Tube:
		if (tube < this->tubeColor.size ()) {
		    this->tubeColor[tube] = glm::vec4 (colour, light.radius);
		    this->tubeOriginA[tube] = glm::vec4 (position, light.exponent);
		    this->tubeOriginB[tube]
			= glm::vec4 (glm::vec3 (light.world * glm::vec4 (light.controlPoint, 1.0f)), 0.0f);
		    tube++;
		}
		break;
	    case LightInput::Directional:
		if (directional < this->directionalColor.size ()) {
		    this->directionalColor[directional] = glm::vec4 (colour, 1.0f);
		    // towards the light
		    this->directionalDirection[directional] = glm::vec4 (-forward, 0.0f);
		    directional++;
		}
		break;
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
}

std::string LightBuffer::shaderModule (const LightCounts& counts) {
    std::ostringstream out;
    const auto list = [&out] (const char* name, const int count) {
	if (count > 0) {
	    out << "uniform vec4 " << name << "[" << count << "];\n";
	}
    };
    out << "// begin of generated module LightingV1\n";
    list ("g_LPoint_Color", counts.point);
    list ("g_LPoint_Origin", counts.point);
    list ("g_LSpot_Color", counts.spot);
    list ("g_LSpot_Origin", counts.spot);
    list ("g_LSpot_Direction", counts.spot);
    list ("g_LSpot_Exponent", counts.spot);
    list ("g_LTube_Color", counts.tube);
    list ("g_LTube_OriginA", counts.tube);
    list ("g_LTube_OriginB", counts.tube);
    list ("g_LDirectional_Color", counts.directional);
    list ("g_LDirectional_Direction", counts.directional);

    // every light adds its share through the lighting header's functions: lights with a place
    // (the vector from the surface to the light, colour, radius, falloff exponent) and lights
    // that shine from one direction everywhere
    const char* tail = ", specularTint, ambient, roughness, metallic, 1.0);\n";
    out << "vec3 PerformLighting_V1(vec3 worldPos, vec3 color, vec3 normal, vec3 viewVector, vec3 specularTint, "
	   "vec3 ambient, float roughness, float metallic)\n{\n\tvec3 light = vec3(0.0);\n";
    if (counts.point > 0) {
	out << "\tfor (int i = 0; i < " << counts.point << "; i++) {\n"
	    << "\t\tvec3 toLight = g_LPoint_Origin[i].xyz - worldPos;\n"
	    << "\t\tlight += ComputePBRLightShadow(normal, toLight, viewVector, color, g_LPoint_Color[i].rgb, "
	       "g_LPoint_Color[i].w, g_LPoint_Origin[i].w"
	    << tail << "\t}\n";
    }
    if (counts.spot > 0) {
	// full strength inside the inner cone, none outside the outer one
	out << "\tfor (int i = 0; i < " << counts.spot << "; i++) {\n"
	    << "\t\tvec3 toLight = g_LSpot_Origin[i].xyz - worldPos;\n"
	    << "\t\tfloat cone = -dot(normalize(toLight), g_LSpot_Direction[i].xyz);\n"
	    << "\t\tcone = smoothstep(g_LSpot_Direction[i].w, g_LSpot_Origin[i].w, cone);\n"
	    << "\t\tlight += ComputePBRLightShadow(normal, toLight, viewVector, color, g_LSpot_Color[i].rgb * cone, "
	       "g_LSpot_Color[i].w, g_LSpot_Exponent[i].x"
	    << tail << "\t}\n";
    }
    if (counts.tube > 0) {
	// lit from the nearest point of the tube
	out << "\tfor (int i = 0; i < " << counts.tube << "; i++) {\n"
	    << "\t\tvec3 toLight = PointSegmentDelta(worldPos, g_LTube_OriginA[i].xyz, g_LTube_OriginB[i].xyz);\n"
	    << "\t\tlight += ComputePBRLightShadow(normal, toLight, viewVector, color, g_LTube_Color[i].rgb, "
	       "g_LTube_Color[i].w, g_LTube_OriginA[i].w"
	    << tail << "\t}\n";
    }
    if (counts.directional > 0) {
	out << "\tfor (int i = 0; i < " << counts.directional << "; i++) {\n"
	    << "\t\tlight += ComputePBRLightShadowInfinite(normal, g_LDirectional_Direction[i].xyz, viewVector, color, "
	       "g_LDirectional_Color[i].rgb"
	    << tail << "\t}\n";
    }
    out << "\treturn light;\n}\n// end of generated module LightingV1\n";
    return out.str ();
}
