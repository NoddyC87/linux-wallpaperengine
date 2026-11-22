// Conformance probe: a model shaded by which way its faces look. Written for this project.
uniform mat4 g_ModelMatrix;
uniform mat4 g_ViewProjectionMatrix;

attribute vec3 a_Position;
attribute vec3 a_Normal;
attribute vec2 a_TexCoord;

varying vec3 v_Normal;
varying vec2 v_TexCoord;

void main() {
	gl_Position = mul(mul(vec4(a_Position, 1.0), g_ModelMatrix), g_ViewProjectionMatrix);
	v_Normal = a_Normal;
	v_TexCoord = a_TexCoord;
}
