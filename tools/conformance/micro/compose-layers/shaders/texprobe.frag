// Conformance probe: shows the texture's colour channels as they are. Written for this project.
uniform sampler2D g_Texture0;

varying vec2 v_TexCoord;

void main() {
	gl_FragColor = vec4(texSample2D(g_Texture0, v_TexCoord).rgb, 1.0);
}
