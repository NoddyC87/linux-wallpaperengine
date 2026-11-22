// Conformance probe: a lit model. Written for this project.
uniform mat4 g_ModelMatrix;
uniform mat4 g_ViewProjectionMatrix;

attribute vec3 a_Position;
attribute vec3 a_Normal;
attribute vec2 a_TexCoord;

varying vec3 v_Normal;
varying vec3 v_World;
varying vec2 v_TexCoord;

void main() {
	vec4 world = mul(vec4(a_Position, 1.0), g_ModelMatrix);
	gl_Position = mul(world, g_ViewProjectionMatrix);
	v_Normal = mul(a_Normal, CAST3X3(g_ModelMatrix));
	v_World = world.xyz;
	v_TexCoord = a_TexCoord;
}
