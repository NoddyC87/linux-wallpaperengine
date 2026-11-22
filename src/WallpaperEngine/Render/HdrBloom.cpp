#include "HdrBloom.h"

#include <algorithm>
#include <cmath>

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

const char* FragmentSource = R"(#version 330 core
in vec2 v_uv;
out vec4 colour;
uniform sampler2D u_Picture;
// one pixel of the picture that is read
uniform vec2 u_Texel;
// 0: a plain average, 1: what glows is taken out, 2: spread back up
uniform int u_Mode;
uniform vec4 u_Knee;
uniform vec3 u_Gain;
uniform float u_Scatter;

void main () {
    vec3 sum = texture (u_Picture, v_uv + u_Texel).rgb + texture (u_Picture, v_uv - u_Texel).rgb
	+ texture (u_Picture, v_uv + vec2 (u_Texel.x, -u_Texel.y)).rgb
	+ texture (u_Picture, v_uv + vec2 (-u_Texel.x, u_Texel.y)).rgb;
    sum *= 0.25;
    if (u_Mode == 1) {
	// nothing below the threshold, everything above it, a curve in between
	sum = max (sum, vec3 (0.0));
	float bright = max (sum.r, max (sum.g, sum.b));
	float soft = clamp (bright - u_Knee.y, 0.0, u_Knee.z);
	soft = soft * soft * u_Knee.w;
	sum *= max (soft, bright - u_Knee.x) / max (bright, 0.00001) * u_Gain;
    } else if (u_Mode == 2) {
	sum *= u_Scatter;
    }
    colour = vec4 (sum, 1.0);
}
)";

GLuint build () {
    const auto compile = [] (const GLenum type, const char* source) {
	const GLuint shader = glCreateShader (type);
	glShaderSource (shader, 1, &source, nullptr);
	glCompileShader (shader);
	GLint ok = GL_FALSE;
	glGetShaderiv (shader, GL_COMPILE_STATUS, &ok);
	if (ok != GL_TRUE) {
	    char text[1024] = {};
	    glGetShaderInfoLog (shader, sizeof (text), nullptr, text);
	    sLog.error ("HDR glow: a shader does not compile: ", text);
	}
	return shader;
    };
    const GLuint vertex = compile (GL_VERTEX_SHADER, VertexSource);
    const GLuint pixel = compile (GL_FRAGMENT_SHADER, FragmentSource);
    const GLuint program = glCreateProgram ();
    glAttachShader (program, vertex);
    glAttachShader (program, pixel);
    glLinkProgram (program);
    glDeleteShader (vertex);
    glDeleteShader (pixel);
    return program;
}
} // namespace

HdrBloom::~HdrBloom () {
    this->release ();
    glDeleteProgram (this->m_program);
    glDeleteVertexArrays (1, &this->m_vao);
}

void HdrBloom::release () {
    if (!this->m_framebuffers.empty ()) {
	glDeleteFramebuffers (static_cast<GLsizei> (this->m_framebuffers.size ()), this->m_framebuffers.data ());
	glDeleteTextures (static_cast<GLsizei> (this->m_textures.size ()), this->m_textures.data ());
    }
    this->m_framebuffers.clear ();
    this->m_textures.clear ();
}

int HdrBloom::levels (const int width, const int height, const int iterations) {
    int fit = 0;
    for (int size = std::min (width, height) / 2; size >= 1 && fit < 8; size /= 2) {
	fit++;
    }
    return std::max (std::min (fit, iterations), 1);
}

glm::vec4 HdrBloom::knee (const float threshold, const float feather) {
    const float soft = threshold * feather;
    return { threshold, threshold - soft, 2.0f * soft, 0.25f / (soft + 1e-5f) };
}

float HdrBloom::gain (const float strength, const float /*scatter*/, const int levels) {
    // Wallpaper Engine divides the strength by a number that grows with the halvings, plus one.
    // Which number is not decoded; the root of the count comes closest to pictures made on
    // Windows (a scene with eight halvings shows about a quarter of its strength).
    return strength / (std::sqrt (static_cast<float> (std::max (levels, 1))) + 1.0f);
}

void HdrBloom::prepare (const int width, const int height) {
    if (this->m_program == GL_NONE) {
	this->m_program = build ();
	glGenVertexArrays (1, &this->m_vao);
    }
    if (this->m_width == width && this->m_height == height) {
	return;
    }
    this->release ();
    this->m_width = width;
    this->m_height = height;
    const int count = levels (width, height, 8);
    this->m_framebuffers.resize (static_cast<size_t> (count));
    this->m_textures.resize (static_cast<size_t> (count));
    glGenFramebuffers (count, this->m_framebuffers.data ());
    glGenTextures (count, this->m_textures.data ());
    for (int i = 0; i < count; i++) {
	glBindTexture (GL_TEXTURE_2D, this->m_textures[i]);
	glTexImage2D (
	    GL_TEXTURE_2D, 0, GL_RGBA16F, std::max (width >> (i + 1), 1), std::max (height >> (i + 1), 1), 0, GL_RGBA,
	    GL_HALF_FLOAT, nullptr
	);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glBindFramebuffer (GL_FRAMEBUFFER, this->m_framebuffers[i]);
	glFramebufferTexture2D (GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, this->m_textures[i], 0);
    }
    glBindTexture (GL_TEXTURE_2D, 0);
}

void HdrBloom::draw (
    const GLuint picture, const GLuint framebuffer, const int width, const int height, const Settings& settings
) {
    if (width < 2 || height < 2 || settings.strength <= 0.0f) {
	return;
    }
    this->prepare (width, height);
    const int count
	= std::min (levels (width, height, settings.iterations), static_cast<int> (this->m_textures.size ()));

    glBindVertexArray (this->m_vao);
    glDisable (GL_DEPTH_TEST);
    glDisable (GL_CULL_FACE);
    glDisable (GL_SCISSOR_TEST);
    glDisable (GL_BLEND);
    glDepthMask (GL_FALSE);
    glColorMask (GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glUseProgram (this->m_program);
    const GLuint program = this->m_program;
    const auto at = [program] (const char* name) { return glGetUniformLocation (program, name); };
    glActiveTexture (GL_TEXTURE0);
    glUniform1i (at ("u_Picture"), 0);
    glUniform4fv (at ("u_Knee"), 1, glm::value_ptr (knee (settings.threshold, settings.feather)));
    const glm::vec3 strength = settings.tint * gain (settings.strength, settings.scatter, count);
    glUniform3fv (at ("u_Gain"), 1, glm::value_ptr (strength));
    glUniform1f (at ("u_Scatter"), settings.scatter);
    // a pixel of the picture `halvings` times halved
    const auto texel = [&] (const int halvings) {
	const auto scale = static_cast<float> (1 << halvings);
	glUniform2f (at ("u_Texel"), scale / static_cast<float> (width), scale / static_cast<float> (height));
    };
    const auto target = [&] (const int level) {
	glBindFramebuffer (GL_FRAMEBUFFER, this->m_framebuffers[level]);
	glViewport (0, 0, std::max (width >> (level + 1), 1), std::max (height >> (level + 1), 1));
    };

    // what glows, at half the size
    target (0);
    glBindTexture (GL_TEXTURE_2D, picture);
    glUniform1i (at ("u_Mode"), 1);
    texel (0);
    glDrawArrays (GL_TRIANGLES, 0, 3);
    // halved again and again
    glUniform1i (at ("u_Mode"), 0);
    for (int level = 1; level < count; level++) {
	target (level);
	glBindTexture (GL_TEXTURE_2D, this->m_textures[level - 1]);
	texel (level);
	glDrawArrays (GL_TRIANGLES, 0, 3);
    }
    // and each added into the one above it
    glEnable (GL_BLEND);
    glBlendFunc (GL_ONE, GL_ONE);
    glUniform1i (at ("u_Mode"), 2);
    for (int level = count - 1; level >= 1; level--) {
	target (level - 1);
	glBindTexture (GL_TEXTURE_2D, this->m_textures[level]);
	texel (level);
	glDrawArrays (GL_TRIANGLES, 0, 3);
    }
    // the glow onto the picture
    glBindFramebuffer (GL_FRAMEBUFFER, framebuffer);
    glViewport (0, 0, width, height);
    glBlendFuncSeparate (GL_ONE, GL_ONE, GL_ZERO, GL_ONE);
    glUniform1i (at ("u_Mode"), 0);
    glBindTexture (GL_TEXTURE_2D, this->m_textures[0]);
    texel (0);
    glDrawArrays (GL_TRIANGLES, 0, 3);

    glBindTexture (GL_TEXTURE_2D, 0);
    glUseProgram (0);
}
