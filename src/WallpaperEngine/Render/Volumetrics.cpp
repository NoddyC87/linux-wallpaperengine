#include "Volumetrics.h"

#include <string>

#include <glm/gtc/type_ptr.hpp>

#include "WallpaperEngine/Logging/Log.h"

using namespace WallpaperEngine::Render;

namespace {
const char* VertexSource = R"(#version 330 core
out vec2 v_uv;
void main () {
    // one triangle over the whole picture
    v_uv = vec2 (float ((gl_VertexID << 1) & 2), float (gl_VertexID & 2));
    gl_Position = vec4 (v_uv * 2.0 - 1.0, 0.0, 1.0);
}
)";

const char* MarchSource = R"(#version 330 core
in vec2 v_uv;
out vec4 colour;

uniform sampler2D u_Depth;
uniform sampler2DShadow u_Shadow;
uniform sampler2D u_Cookie;
uniform mat4 u_InverseViewProjection;
// depth of the nearest and the farthest thing that can be seen, and whether stored depths
// (0 to 1) have to be stretched to -1 to 1
uniform vec3 u_DepthRange;
uniform int u_HasDepth;
uniform int u_Samples;
uniform int u_Spot;
uniform int u_HasShadow;
uniform int u_HasCookie;
uniform vec3 u_Origin;
uniform vec3 u_Forward;
uniform vec3 u_Colour;
// radius, cosine of the inner and of the outer half angle, intensity
uniform vec4 u_Light;
// density of the air, falloff exponent
uniform vec2 u_Air;
uniform mat4 u_Seen;
uniform vec4 u_PointProjection;
uniform vec4 u_Square;
uniform mat3 u_Faces[6];
uniform float u_Margin;

vec3 inScene (vec3 place) {
    vec4 point = u_InverseViewProjection * vec4 (place, 1.0);
    return point.xyz / point.w;
}

float noise (vec2 at) { return fract (sin (dot (at, vec2 (12.9898, 78.233))) * 43758.5453); }

// how much of a point light reaches a place: the shadow picture holds six views of the light
// in one square, two beside each other and three above each other
float pointLit (vec3 place) {
    vec3 away = place - u_Origin;
    vec3 size = abs (away);
    int face;
    if (size.x >= size.y && size.x >= size.z) {
	face = away.x >= 0.0 ? 0 : 1;
    } else if (size.y >= size.z) {
	face = away.y >= 0.0 ? 2 : 3;
    } else {
	face = away.z >= 0.0 ? 4 : 5;
    }
    vec3 seen = u_Faces[face] * away;
    float depth = u_PointProjection.x * seen.z + u_PointProjection.y;
    float w = u_PointProjection.z * seen.z + u_PointProjection.w;
    vec2 part = u_Square.zw * vec2 (0.5, 0.3333);
    vec2 uv = (seen.xy / w) * vec2 (u_Margin, -u_Margin) + 0.5;
    uv = uv * part + u_Square.xy + vec2 (float (face % 2), float (face / 2)) * part;
    return texture (u_Shadow, vec3 (uv, depth / w));
}

void main () {
    vec2 across = v_uv * 2.0 - 1.0;
    float limit = u_DepthRange.y;
    if (u_HasDepth == 1) {
	float stored = texture (u_Depth, v_uv).r;
	limit = u_DepthRange.z > 0.5 ? stored * 2.0 - 1.0 : stored;
    }
    vec3 start = inScene (vec3 (across, u_DepthRange.x));
    vec3 end = inScene (vec3 (across, limit));
    vec3 along = end - start;
    float length_ = length (along);
    colour = vec4 (0.0, 0.0, 0.0, 1.0);
    if (length_ < 1e-6) {
	return;
    }
    along /= length_;

    // the stretch of the line of sight inside the light's reach
    float reach = u_Light.x * 0.99;
    vec3 fromLight = start - u_Origin;
    float half_ = dot (fromLight, along);
    float inside = half_ * half_ - (dot (fromLight, fromLight) - reach * reach);
    if (inside <= 0.0) {
	return;
    }
    inside = sqrt (inside);
    float first = max (-half_ - inside, 0.0);
    float last = min (-half_ + inside, length_);
    if (last <= first) {
	return;
    }
    float stride = (last - first) / float (u_Samples);
    float shift = noise (gl_FragCoord.xy);

    vec3 gathered = vec3 (0.0);
    for (int i = 0; i < u_Samples; i++) {
	vec3 place = start + along * (first + (float (i) + shift) * stride);
	vec3 away = place - u_Origin;
	vec3 share = vec3 (pow (clamp (1.0 - length (away) / u_Light.x, 0.0, 1.0), u_Air.y));
	if (u_Spot == 1) {
	    vec4 seen = u_Seen * vec4 (place, 1.0);
	    vec3 view = seen.xyz / seen.w;
	    // a little wider than the light's view, as the shipped shader has it
	    vec2 uv = view.xy * vec2 (0.525, -0.525) + 0.5;
	    bool within = seen.w > 0.0 && all (greaterThanEqual (uv, vec2 (0.0))) && all (lessThanEqual (uv, vec2 (1.0)));
	    if (u_HasCookie == 1) {
		share *= within ? texture (u_Cookie, uv).rgb : vec3 (0.0);
	    } else {
		share *= smoothstep (u_Light.z, u_Light.y, dot (normalize (away), u_Forward));
	    }
	    if (u_HasShadow == 1 && within) {
		share *= texture (u_Shadow, vec3 (uv * u_Square.zw + u_Square.xy, view.z));
	    }
	} else if (u_HasShadow == 1) {
	    share *= pointLit (place);
	}
	gathered += share;
    }

    // a longer way through the light gathers more; a point light counts half
    float scale = u_Light.w * (last - first) / u_Light.x * (u_Spot == 1 ? 1.0 : 0.5);
    colour.rgb = u_Air.x * scale * (gathered / float (u_Samples)) * u_Colour * 0.1;
}
)";

const char* BlurSource = R"(#version 330 core
in vec2 v_uv;
out vec4 colour;
uniform sampler2D u_Picture;
// one pixel along the way to smooth; nothing for a plain copy
uniform vec2 u_Step;
void main () {
    colour = texture (u_Picture, v_uv) * 0.5 + texture (u_Picture, v_uv - u_Step) * 0.25
	+ texture (u_Picture, v_uv + u_Step) * 0.25;
}
)";

GLuint build (const char* fragment) {
    const auto compile = [] (const GLenum type, const char* source) {
	const GLuint shader = glCreateShader (type);
	glShaderSource (shader, 1, &source, nullptr);
	glCompileShader (shader);
	GLint ok = GL_FALSE;
	glGetShaderiv (shader, GL_COMPILE_STATUS, &ok);
	if (ok != GL_TRUE) {
	    char text[1024] = {};
	    glGetShaderInfoLog (shader, sizeof (text), nullptr, text);
	    sLog.error ("Volumetric light: a shader does not compile: ", text);
	}
	return shader;
    };
    const GLuint vertex = compile (GL_VERTEX_SHADER, VertexSource);
    const GLuint pixel = compile (GL_FRAGMENT_SHADER, fragment);
    const GLuint program = glCreateProgram ();
    glAttachShader (program, vertex);
    glAttachShader (program, pixel);
    glLinkProgram (program);
    glDeleteShader (vertex);
    glDeleteShader (pixel);
    return program;
}
} // namespace

Volumetrics::~Volumetrics () {
    this->release ();
    glDeleteProgram (this->m_march);
    glDeleteProgram (this->m_blur);
    glDeleteVertexArrays (1, &this->m_vao);
}

void Volumetrics::release () {
    glDeleteFramebuffers (2, this->m_lightFramebuffer);
    glDeleteTextures (2, this->m_lightTexture);
    glDeleteFramebuffers (1, &this->m_depthFramebuffer);
    glDeleteTextures (1, &this->m_depthTexture);
    this->m_lightFramebuffer[0] = this->m_lightFramebuffer[1] = GL_NONE;
    this->m_lightTexture[0] = this->m_lightTexture[1] = GL_NONE;
    this->m_depthFramebuffer = this->m_depthTexture = GL_NONE;
}

int Volumetrics::samples (const int quality, const bool detailed) {
    // lights with a shadow or a cookie need more steps to show their shape (the shipped shader's
    // counts for each quality)
    static const int Plain[4] = { 2, 3, 5, 8 };
    static const int Detailed[4] = { 12, 24, 32, 64 };
    const int level = glm::clamp (quality, 1, 4) - 1;
    return detailed ? Detailed[level] : Plain[level];
}

void Volumetrics::prepare (const Frame& frame) {
    if (this->m_march == GL_NONE) {
	this->m_march = build (MarchSource);
	this->m_blur = build (BlurSource);
	glGenVertexArrays (1, &this->m_vao);
    }
    const int reduce = reduction (frame.quality);
    if (this->m_width == frame.width && this->m_height == frame.height && this->m_reduction == reduce) {
	return;
    }
    this->release ();
    this->m_width = frame.width;
    this->m_height = frame.height;
    this->m_reduction = reduce;

    glGenFramebuffers (2, this->m_lightFramebuffer);
    glGenTextures (2, this->m_lightTexture);
    for (int i = 0; i < 2; i++) {
	glBindTexture (GL_TEXTURE_2D, this->m_lightTexture[i]);
	glTexImage2D (
	    GL_TEXTURE_2D, 0, GL_RGBA16F, std::max (frame.width / reduce, 1), std::max (frame.height / reduce, 1), 0,
	    GL_RGBA, GL_HALF_FLOAT, nullptr
	);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glBindFramebuffer (GL_FRAMEBUFFER, this->m_lightFramebuffer[i]);
	glFramebufferTexture2D (GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, this->m_lightTexture[i], 0);
    }

    glGenFramebuffers (1, &this->m_depthFramebuffer);
    glGenTextures (1, &this->m_depthTexture);
    glBindTexture (GL_TEXTURE_2D, this->m_depthTexture);
    glTexImage2D (
	GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT32F, frame.width, frame.height, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr
    );
    glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindFramebuffer (GL_FRAMEBUFFER, this->m_depthFramebuffer);
    glFramebufferTexture2D (GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, this->m_depthTexture, 0);
    glDrawBuffer (GL_NONE);
    glReadBuffer (GL_NONE);
    glBindTexture (GL_TEXTURE_2D, 0);
}

void Volumetrics::draw (const Frame& frame, const std::vector<LightVolume>& volumes) {
    if (volumes.empty () || frame.quality <= 0 || frame.width <= 0 || frame.height <= 0) {
	return;
    }
    this->prepare (frame);

    if (frame.hasDepth) {
	// the scene's depths, where they can be read
	glBindFramebuffer (GL_READ_FRAMEBUFFER, frame.framebuffer);
	glBindFramebuffer (GL_DRAW_FRAMEBUFFER, this->m_depthFramebuffer);
	glBlitFramebuffer (
	    0, 0, frame.width, frame.height, 0, 0, frame.width, frame.height, GL_DEPTH_BUFFER_BIT, GL_NEAREST
	);
    }

    const int lightWidth = std::max (frame.width / this->m_reduction, 1);
    const int lightHeight = std::max (frame.height / this->m_reduction, 1);
    glBindVertexArray (this->m_vao);
    glDisable (GL_DEPTH_TEST);
    glDisable (GL_CULL_FACE);
    glDisable (GL_SCISSOR_TEST);
    glDepthMask (GL_FALSE);
    glColorMask (GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

    // every light adds its glow to the small picture
    glBindFramebuffer (GL_FRAMEBUFFER, this->m_lightFramebuffer[0]);
    glViewport (0, 0, lightWidth, lightHeight);
    glClearColor (0.0f, 0.0f, 0.0f, 1.0f);
    glClear (GL_COLOR_BUFFER_BIT);
    glEnable (GL_BLEND);
    glBlendFunc (GL_ONE, GL_ONE);

    const GLuint march = this->m_march;
    glUseProgram (march);
    const auto at = [march] (const char* name) { return glGetUniformLocation (march, name); };
    glActiveTexture (GL_TEXTURE0);
    glBindTexture (GL_TEXTURE_2D, this->m_depthTexture);
    glActiveTexture (GL_TEXTURE1);
    glBindTexture (GL_TEXTURE_2D, frame.shadows);
    glActiveTexture (GL_TEXTURE2);
    glBindTexture (GL_TEXTURE_2D, frame.cookie);
    glUniform1i (at ("u_Depth"), 0);
    glUniform1i (at ("u_Shadow"), 1);
    glUniform1i (at ("u_Cookie"), 2);
    glUniformMatrix4fv (at ("u_InverseViewProjection"), 1, GL_FALSE, glm::value_ptr (frame.inverseViewProjection));
    if (frame.hasDepth && frame.reverseDepth) {
	glUniform3f (at ("u_DepthRange"), 1.0f, 0.0f, 0.0f);
    } else {
	glUniform3f (at ("u_DepthRange"), -1.0f, 1.0f, 1.0f);
    }
    glUniform1i (at ("u_HasDepth"), frame.hasDepth ? 1 : 0);
    glUniformMatrix3fv (at ("u_Faces"), 6, GL_FALSE, glm::value_ptr (LightBuffer::pointFaces ()[0]));
    glUniform1f (at ("u_Margin"), LightBuffer::pointMargin (frame.shadowQuality));

    for (const auto& volume : volumes) {
	const bool shadow = volume.shadow && frame.shadows != GL_NONE;
	const bool cookie = volume.cookie && frame.cookie != GL_NONE;
	glUniform1i (at ("u_Samples"), samples (frame.quality, shadow || cookie));
	glUniform1i (at ("u_Spot"), volume.spot ? 1 : 0);
	glUniform1i (at ("u_HasShadow"), shadow ? 1 : 0);
	glUniform1i (at ("u_HasCookie"), cookie ? 1 : 0);
	glUniform3fv (at ("u_Origin"), 1, glm::value_ptr (volume.origin));
	glUniform3fv (at ("u_Forward"), 1, glm::value_ptr (volume.forward));
	glUniform3fv (at ("u_Colour"), 1, glm::value_ptr (volume.colour));
	glUniform4f (at ("u_Light"), volume.radius, volume.innerCos, volume.outerCos, volume.intensity);
	glUniform2f (at ("u_Air"), volume.density, volume.exponent);
	glUniformMatrix4fv (at ("u_Seen"), 1, GL_FALSE, glm::value_ptr (volume.seen));
	glUniform4fv (at ("u_PointProjection"), 1, glm::value_ptr (volume.pointProjection));
	glUniform4fv (at ("u_Square"), 1, glm::value_ptr (volume.square));
	glDrawArrays (GL_TRIANGLES, 0, 3);
    }
    glBindTexture (GL_TEXTURE_2D, 0);
    glActiveTexture (GL_TEXTURE1);
    glBindTexture (GL_TEXTURE_2D, 0);
    glActiveTexture (GL_TEXTURE0);

    // smoothed across and down (the coarser settings), then added onto the scene
    glUseProgram (this->m_blur);
    glUniform1i (glGetUniformLocation (this->m_blur, "u_Picture"), 0);
    const GLint step = glGetUniformLocation (this->m_blur, "u_Step");
    int source = 0;
    if (frame.quality <= 2) {
	glDisable (GL_BLEND);
	glBindFramebuffer (GL_FRAMEBUFFER, this->m_lightFramebuffer[1]);
	glBindTexture (GL_TEXTURE_2D, this->m_lightTexture[0]);
	glUniform2f (step, 1.0f / static_cast<float> (lightWidth), 0.0f);
	glDrawArrays (GL_TRIANGLES, 0, 3);
	glBindFramebuffer (GL_FRAMEBUFFER, this->m_lightFramebuffer[0]);
	glBindTexture (GL_TEXTURE_2D, this->m_lightTexture[1]);
	glUniform2f (step, 0.0f, 1.0f / static_cast<float> (lightHeight));
	glDrawArrays (GL_TRIANGLES, 0, 3);
	glEnable (GL_BLEND);
    }
    glBindFramebuffer (GL_FRAMEBUFFER, frame.framebuffer);
    glViewport (0, 0, frame.width, frame.height);
    glBlendFuncSeparate (GL_ONE, GL_ONE, GL_ZERO, GL_ONE);
    glBindTexture (GL_TEXTURE_2D, this->m_lightTexture[source]);
    glUniform2f (step, 0.0f, 0.0f);
    glDrawArrays (GL_TRIANGLES, 0, 3);

    glBindTexture (GL_TEXTURE_2D, 0);
    glUseProgram (0);
}
