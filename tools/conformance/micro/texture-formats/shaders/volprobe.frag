// Conformance probe: three slices of a volume texture side by side. Written for this project.
uniform sampler3D g_Texture0;

varying vec2 v_TexCoord;

void main() {
	float slice = floor(v_TexCoord.x * 3.0);
	vec3 at = vec3(frac(v_TexCoord.x * 3.0), v_TexCoord.y, (slice + 0.5) / 3.0);
	gl_FragColor = vec4(texSample3D(g_Texture0, at).rgb, 1.0);
}
