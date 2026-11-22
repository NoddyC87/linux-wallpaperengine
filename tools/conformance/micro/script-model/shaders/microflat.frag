// Conformance probe: a model shaded by which way its faces look. Written for this project.
uniform vec3 g_Tint; // {"material":"tint","default":"1 1 1"}

varying vec3 v_Normal;
varying vec2 v_TexCoord;

void main() {
	float shade = 0.55 + 0.45 * dot(normalize(v_Normal), normalize(vec3(0.5, 0.3, 0.8)));
	vec2 cell = floor(v_TexCoord * 4.0);
	float checker = mix(0.75, 1.0, mod(cell.x + cell.y, 2.0));
	gl_FragColor = vec4(g_Tint * shade * checker, 1.0);
}
