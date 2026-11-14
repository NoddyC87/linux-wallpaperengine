// Conformance probe effect: four bands. From the top: the frame counter kept in the history
// target (a grey that rises with every frame), the colour left in the small target (green when
// only the passes whose conditions hold drew into it), green when that target has the size
// "fit" asks for, and the layer itself.
uniform sampler2D g_Texture0;
uniform sampler2D g_Texture1;
uniform sampler2D g_Texture2;
uniform vec4 g_Texture2Resolution;

varying vec2 v_TexCoord;

float near(float a, float b) { return step(abs(a - b), 0.01); }

void main() {
	float band = floor(v_TexCoord.y * 4.0);
	vec3 colour;
	if (band < 1.0) {
		colour = CAST3(texSample2D(g_Texture1, v_TexCoord).r);
	} else if (band < 2.0) {
		colour = texSample2D(g_Texture2, v_TexCoord).rgb;
	} else if (band < 3.0) {
		colour = mix(vec3(0.85, 0.1, 0.1), vec3(0.1, 0.8, 0.2), near(g_Texture2Resolution.x, 64.0) * near(g_Texture2Resolution.y, 32.0));
	} else {
		colour = texSample2D(g_Texture0, v_TexCoord).rgb;
	}
	gl_FragColor = vec4(colour, 1.0);
}
