// Conformance probe: one band per source-level rule, green when the rule holds. Written for this
// project.

// [COMBO] {"material":"whole number option","combo":"PROBE_INT","type":"options","default":3}
// [COMBO] {"material":"fractional default","combo":"PROBE_FLOAT","type":"options","default":2.7}
// [COMBO] {"material":"text default","combo":"PROBE_TEXT","type":"options","default":"4"}

#include "rulesprobe_first.h"
#include "rulesprobe_second.h"

uniform float u_Later; // {"material":"later","default":0.25}
uniform vec4 u_Short; // {"material":"short","default":"0.5 0.25"}
uniform float u_NoDefault; // {"material":"nodefault"}
uniform vec3 u_Scalar; // {"material":"scalar","default":0.5}

varying vec2 v_TexCoord;

#define LOCAL_COUNT 2
uniform float u_Array[LOCAL_COUNT]; // {"material":"array","default":0}

float near(float a, float b) { return step(abs(a - b), 0.001); }

void main() {
	float band = floor(v_TexCoord.y * 10.0);
	float ok = 0.0;

	if (band < 1.0) {
		// an identifier nobody defined counts as 0
#if PROBE_NEVER_DEFINED
		ok = 0.0;
#else
		ok = 1.0;
#endif
	} else if (band < 2.0) {
		// defined() and arithmetic on an option
#if defined(PROBE_INT) && PROBE_INT * 2 == 6 && !defined(PROBE_NEVER_DEFINED)
		ok = 1.0;
#endif
	} else if (band < 3.0) {
		// a fractional default is cut to a whole number, a text default is read as a number
#if PROBE_FLOAT == 2 && PROBE_TEXT == 4
		ok = 1.0;
#endif
	} else if (band < 4.0) {
		// the engine's shader version is known
#if SHADERVERSION >= 60
		ok = 1.0;
#endif
	} else if (band < 5.0) {
		// this dialect is GLSL here, not HLSL
#if GLSL && !HLSL
		ok = 1.0;
#endif
	} else if (band < 6.0) {
		// an include may use a uniform declared after it; each file is included once
		ok = near(probeLater(), 0.25) * probeOnce();
	} else if (band < 7.0) {
		// a vector default with too few numbers: the rest are 0
		ok = near(u_Short.x, 0.5) * near(u_Short.y, 0.25) * near(u_Short.z, 0.0) * near(u_Short.w, 0.0);
	} else if (band < 8.0) {
		// no default at all is 0; one number for a vector fills every component
		ok = near(u_NoDefault, 0.0) * near(u_Scalar.x, 0.5) * near(u_Scalar.z, 0.5);
	} else if (band < 9.0) {
		// dialect helpers
		ok = near(CASTF(CASTI(2.9)), 2.0) * near(frac(1.25), 0.25) * near(lerp(0.0, 2.0, 0.5), 1.0) * near(saturate(3.0), 1.0);
	} else {
		// an array sized by a name defined in the shader text
		ok = near(u_Array[1], 0.0);
	}

	float line = step(0.06, fract(v_TexCoord.y * 10.0));
	gl_FragColor = vec4(mix(vec3(0.85, 0.1, 0.1), vec3(0.1, 0.8, 0.2), ok) * line, 1.0);
}
