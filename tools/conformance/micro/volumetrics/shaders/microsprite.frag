// Conformance probe: a disc as strong as the layer's alpha. Written for this project.
uniform float g_Alpha;

varying vec2 v_TexCoord;

void main() {
	float disc = step(length(v_TexCoord - 0.5), 0.5);
	gl_FragColor = vec4(1.0, 0.85, 0.3, disc * g_Alpha);
}
