// Conformance probe: a lit model. Written for this project.
// The scene's four lights with a linear falloff, a highlight towards the camera, and a checker
// from the texture coordinates.
uniform vec3 g_LightsPosition[4];
uniform vec4 g_LightsColorRadius[4];
uniform vec3 g_LightAmbientColor;
uniform vec3 g_EyePosition;
uniform vec3 g_Tint; // {"material":"tint","default":"1 1 1"}
uniform float g_Opacity; // {"material":"opacity","default":1}
#if FOG_DIST
uniform vec3 g_FogDistanceColor;
uniform vec4 g_FogDistanceParams;
#endif
#if FOG_HEIGHT
uniform vec3 g_FogHeightColor;
uniform vec4 g_FogHeightParams;
#endif

varying vec3 v_Normal;
varying vec3 v_World;
varying vec2 v_TexCoord;

void main() {
	vec3 normal = normalize(v_Normal);
	vec3 view = normalize(g_EyePosition - v_World);
	vec3 light = g_LightAmbientColor;
	for (int i = 0; i < 4; i++) {
		vec3 to = g_LightsPosition[i] - v_World;
		float distance = length(to);
		float reach = saturate(1.0 - distance / max(g_LightsColorRadius[i].w, 0.001));
		vec3 direction = to / max(distance, 0.001);
		float diffuse = saturate(dot(normal, direction));
		float highlight = pow(saturate(dot(normal, normalize(direction + view))), 24.0);
		light += g_LightsColorRadius[i].rgb * reach * (diffuse + highlight);
	}
	vec2 cell = floor(v_TexCoord * 4.0);
	float checker = mix(0.7, 1.0, mod(cell.x + cell.y, 2.0));
	vec3 colour = g_Tint * checker * light;
#if FOG_HEIGHT
	float high = saturate((v_World.y - g_FogHeightParams.x) / g_FogHeightParams.y);
	colour = mix(colour, g_FogHeightColor, g_FogHeightParams.z + g_FogHeightParams.w * high * high);
#endif
#if FOG_DIST
	float far = saturate((length(g_EyePosition - v_World) - g_FogDistanceParams.x) / g_FogDistanceParams.y);
	colour = mix(colour, g_FogDistanceColor, g_FogDistanceParams.z + g_FogDistanceParams.w * far * far);
#endif
	gl_FragColor = vec4(colour, g_Opacity);
}
