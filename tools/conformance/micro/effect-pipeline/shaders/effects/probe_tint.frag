// Conformance probe effect: a second effect on the same layer, switched on part-way through.
uniform sampler2D g_Texture0;

varying vec2 v_TexCoord;

void main() {
	vec3 colour = texSample2D(g_Texture0, v_TexCoord).rgb;
	gl_FragColor = vec4(colour.b, colour.r, colour.g, 1.0);
}
