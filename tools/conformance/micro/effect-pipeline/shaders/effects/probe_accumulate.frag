// Conformance probe effect: adds a fixed step to what the history target held last frame.
uniform sampler2D g_Texture1;

varying vec2 v_TexCoord;

void main() {
	gl_FragColor = vec4(texSample2D(g_Texture1, v_TexCoord).r + 0.02, 0.0, 0.0, 1.0);
}
