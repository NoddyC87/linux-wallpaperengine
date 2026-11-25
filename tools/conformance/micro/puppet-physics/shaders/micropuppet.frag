// Conformance probe: stripes along a puppet's mesh. Written for this project.
uniform vec3 g_Tint; // {"material":"tint","default":"1 1 1"}

varying vec2 v_TexCoord;

void main() {
	float stripe = mix(0.6, 1.0, mod(floor(v_TexCoord.y * 8.0) + floor(v_TexCoord.x * 2.0), 2.0));
	gl_FragColor = vec4(g_Tint * stripe, 1.0);
}
