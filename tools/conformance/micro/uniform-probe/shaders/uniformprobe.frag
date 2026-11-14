// Conformance probe: one horizontal band per built-in value, green when the value is what the
// scene expects and red when it is not. Written for this project.
uniform vec3 g_Screen;
uniform float g_Frametime;
uniform float g_Time;
uniform vec4 g_Texture0Resolution;
uniform vec4 g_Texture0Texel;
uniform float g_Texture0MipMapInfo;
uniform vec4 g_Texture5Resolution;
uniform vec4 g_Texture5Texel;
uniform float g_Texture5MipMapInfo;
uniform vec4 g_Texture9Resolution;
uniform vec4 g_PointerState;
uniform vec2 g_ParallaxPosition;
uniform vec2 g_TexelSize;
uniform vec2 g_TexelSizeHalf;
uniform vec4 g_RenderVar3;
uniform float g_Alpha;
uniform vec3 g_Color;

varying vec2 v_TexCoord;

float near(float a, float b) { return step(abs(a - b), 0.0005 + abs(b) * 0.0005); }
float near2(vec2 a, vec2 b) { return near(a.x, b.x) * near(a.y, b.y); }
float near4(vec4 a, vec4 b) { return near2(a.xy, b.xy) * near2(a.zw, b.zw); }

void main() {
	float band = floor(v_TexCoord.y * 12.0);
	float ok = 0.0;
	if (band < 1.0) ok = near(g_Screen.x, 1920.0) * near(g_Screen.y, 1080.0) * near(g_Screen.z, 1920.0 / 1080.0);
	else if (band < 2.0) ok = near(g_Frametime, 1.0 / 30.0);
	else if (band < 3.0) ok = step(0.0, g_Time);
	else if (band < 4.0) ok = near4(g_Texture0Resolution, vec4(1200.0, 600.0, 1200.0, 600.0));
	else if (band < 5.0) ok = near4(g_Texture0Texel, vec4(1.0 / 1200.0, 1.0 / 600.0, 1200.0, 600.0));
	else if (band < 6.0) ok = near(g_Texture0MipMapInfo, 1.0);
	else if (band < 7.0) ok = near4(g_Texture5Resolution, vec4(2.0, 2.0, 2.0, 2.0)) * near4(g_Texture9Resolution, vec4(2.0, 2.0, 2.0, 2.0));
	else if (band < 8.0) ok = near4(g_Texture5Texel, vec4(0.5, 0.5, 2.0, 2.0)) * near(g_Texture5MipMapInfo, 1.0);
	else if (band < 9.0) ok = near4(g_PointerState, vec4(0.0, 0.0, 0.0, 0.0)) * near4(g_RenderVar3, vec4(0.0, 0.0, 0.0, 0.0));
	else if (band < 10.0) ok = near2(g_ParallaxPosition, vec2(0.5, 0.5));
	else if (band < 11.0) ok = near2(g_TexelSize, vec2(1.0 / 1920.0, 1.0 / 1080.0)) * near2(g_TexelSizeHalf, vec2(0.5 / 1920.0, 0.5 / 1080.0));
	else ok = near(g_Alpha, 0.75) * near(g_Color.x, 0.25) * near(g_Color.z, 1.0);

	// a thin dark line between bands
	float line = step(0.06, fract(v_TexCoord.y * 12.0));
	gl_FragColor = vec4(mix(vec3(0.85, 0.1, 0.1), vec3(0.1, 0.8, 0.2), ok) * line, 1.0);
}
