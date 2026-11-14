// Conformance probe effect: fills its target with one colour.
uniform vec3 u_Fill; // {"material":"fill","default":"0 0 1"}

varying vec2 v_TexCoord;

void main() {
	gl_FragColor = vec4(u_Fill, 1.0);
}
