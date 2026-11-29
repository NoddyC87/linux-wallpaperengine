#include "Transition.h"

#include <cmath>
#include <fstream>
#include <memory>
#include <ranges>
#include <sstream>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/mat4x4.hpp>
#include <stb_image.h>

#include "SPIRV/GlslangToSpv.h"
#include "glslang/Include/ResourceLimits.h"
#include "glslang/Public/ShaderLang.h"
#include "spirv_glsl.hpp"

#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/Render/Shaders/GLSLContext.h"

// the limits the scene shaders compile with (GLSLContext.cpp)
extern TBuiltInResource BuiltInResource;

namespace WallpaperEngine::Render {
namespace {
    using Polygon = std::vector<glm::vec2>;

    /** The part of a polygon on the side of a line where dot(p, normal) <= limit */
    Polygon clip (const Polygon& polygon, const glm::vec2& normal, const float limit) {
	Polygon out;
	for (size_t i = 0; i < polygon.size (); i++) {
	    const glm::vec2& a = polygon[i];
	    const glm::vec2& b = polygon[(i + 1) % polygon.size ()];
	    const float da = glm::dot (a, normal) - limit;
	    const float db = glm::dot (b, normal) - limit;
	    if (da <= 0.0f) {
		out.push_back (a);
	    }
	    if ((da < 0.0f && db > 0.0f) || (da > 0.0f && db < 0.0f)) {
		out.push_back (a + (b - a) * (da / (da - db)));
	    }
	}
	return out;
    }

    glm::vec2 centroid (const Polygon& polygon) {
	float area = 0.0f;
	glm::vec2 sum (0.0f);
	for (size_t i = 0; i < polygon.size (); i++) {
	    const glm::vec2& a = polygon[i];
	    const glm::vec2& b = polygon[(i + 1) % polygon.size ()];
	    const float cross = a.x * b.y - b.x * a.y;
	    area += cross;
	    sum += (a + b) * cross;
	}
	if (std::abs (area) < 1e-9f) {
	    glm::vec2 mean (0.0f);
	    for (const auto& p : polygon) {
		mean += p;
	    }
	    return mean / static_cast<float> (polygon.size ());
	}
	return sum / (3.0f * area);
    }

    std::string readFile (const std::filesystem::path& path) {
	std::ifstream stream (path);
	std::stringstream buffer;
	buffer << stream.rdbuf ();
	return buffer.str ();
    }

    /** The uniform buffer as the shader's cbuffer lays it out (160 bytes) */
    struct Uniforms {
	float progress;
	float hash;
	float hash2;
	float random;
	float aspectRatio;
	float width;
	float height;
	float padding;
	glm::mat4 viewProjection;
	glm::mat4 viewProjectionInverse;
    };
    static_assert (sizeof (Uniforms) == 160);

    constexpr int GlassShatter = 23;
} // namespace

std::vector<ShardVertex> glassShards (std::mt19937& rng, const float aspect) {
    std::uniform_real_distribution<float> unit (0.0f, 1.0f);
    const int count = 35 + static_cast<int> (unit (rng) * 11.0f);
    std::vector<glm::vec2> sites;
    sites.reserve (count);
    for (int i = 0; i < count; i++) {
	sites.emplace_back ((unit (rng) * 2.0f - 1.0f) * aspect, unit (rng) * 2.0f - 1.0f);
    }

    const Polygon screen = { { -aspect, -1.0f }, { aspect, -1.0f }, { aspect, 1.0f }, { -aspect, 1.0f } };
    const auto vertex = [aspect] (const glm::vec2& p, const float layer, const glm::vec3& center) {
	return ShardVertex { { p.x, p.y, layer },
			     { p.x / aspect * 0.5f + 0.5f, 0.5f - p.y * 0.5f },
			     center,
			     { 0.0f, 0.0f, -1.0f } };
    };

    std::vector<ShardVertex> out;
    for (size_t i = 0; i < sites.size (); i++) {
	Polygon cell = screen;
	for (size_t j = 0; j < sites.size () && cell.size () >= 3; j++) {
	    if (i == j) {
		continue;
	    }
	    // the points nearer to site i than to site j
	    const glm::vec2 normal = sites[j] - sites[i];
	    cell = clip (cell, normal, (glm::dot (sites[j], sites[j]) - glm::dot (sites[i], sites[i])) * 0.5f);
	}
	if (cell.size () < 3) {
	    continue;
	}
	const float layer = -0.003f * static_cast<float> (std::uniform_int_distribution<int> (0, 2) (rng));
	const glm::vec2 middle = centroid (cell);
	const glm::vec3 center (middle, layer);
	for (size_t k = 0; k < cell.size (); k++) {
	    out.push_back (vertex (middle, layer, center));
	    out.push_back (vertex (cell[k], layer, center));
	    out.push_back (vertex (cell[(k + 1) % cell.size ()], layer, center));
	}
    }
    return out;
}

TransitionRenderer::TransitionRenderer (std::filesystem::path assets) : m_assets (std::move (assets)) {
    glGenBuffers (1, &this->m_uniforms);
    glBindBuffer (GL_UNIFORM_BUFFER, this->m_uniforms);
    glBufferData (GL_UNIFORM_BUFFER, sizeof (Uniforms), nullptr, GL_DYNAMIC_DRAW);
    glBindBuffer (GL_UNIFORM_BUFFER, 0);

    // one point, which the geometry stage turns into the screen (or the bricks)
    const float point[] = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f };
    glGenVertexArrays (1, &this->m_point);
    glGenBuffers (1, &this->m_pointBuffer);
    glBindVertexArray (this->m_point);
    glBindBuffer (GL_ARRAY_BUFFER, this->m_pointBuffer);
    glBufferData (GL_ARRAY_BUFFER, sizeof (point), point, GL_STATIC_DRAW);
    glEnableVertexAttribArray (0);
    glVertexAttribPointer (0, 3, GL_FLOAT, GL_FALSE, 5 * sizeof (float), nullptr);
    glEnableVertexAttribArray (1);
    glVertexAttribPointer (1, 2, GL_FLOAT, GL_FALSE, 5 * sizeof (float), reinterpret_cast<void*> (3 * sizeof (float)));
    glBindVertexArray (0);
    glBindBuffer (GL_ARRAY_BUFFER, 0);

    for (const auto [sampler, wrap] : { std::pair { &this->m_clamp, GL_CLAMP_TO_EDGE }, { &this->m_wrap, GL_REPEAT } }) {
	glGenSamplers (1, sampler);
	glSamplerParameteri (*sampler, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
	glSamplerParameteri (*sampler, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glSamplerParameteri (*sampler, GL_TEXTURE_WRAP_S, wrap);
	glSamplerParameteri (*sampler, GL_TEXTURE_WRAP_T, wrap);
    }
    this->m_noise = this->loadTexture ("noise.png");
    this->m_clouds = this->loadTexture ("clouds_256.png");
}

TransitionRenderer::~TransitionRenderer () {
    for (const auto& program : this->m_programs | std::views::values) {
	if (program.program != 0) {
	    glDeleteProgram (program.program);
	}
    }
    glDeleteBuffers (1, &this->m_uniforms);
    glDeleteBuffers (1, &this->m_pointBuffer);
    glDeleteVertexArrays (1, &this->m_point);
    glDeleteSamplers (1, &this->m_clamp);
    glDeleteSamplers (1, &this->m_wrap);
    for (const GLuint texture : { this->m_noise, this->m_clouds }) {
	if (texture != 0) {
	    glDeleteTextures (1, &texture);
	}
    }
}

GLuint TransitionRenderer::loadTexture (const std::string& name) const {
    const auto path = this->m_assets / "materials" / "util" / name;
    int width = 0;
    int height = 0;
    int channels = 0;
    unsigned char* pixels = stbi_load (path.c_str (), &width, &height, &channels, 4);
    if (pixels == nullptr) {
	sLog.error ("Transitions: cannot read ", path.string ());
	return 0;
    }
    GLuint texture = 0;
    glGenTextures (1, &texture);
    glBindTexture (GL_TEXTURE_2D, texture);
    glTexImage2D (GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    glGenerateMipmap (GL_TEXTURE_2D);
    glBindTexture (GL_TEXTURE_2D, 0);
    stbi_image_free (pixels);
    return texture;
}

TransitionRenderer::Program TransitionRenderer::compile (const int effect) const {
    Program out;
    out.failed = true;
    const auto base = this->m_assets / "shaders" / "HLSL" / "dx11playlisttransition";
    const std::string vertex = readFile (base.string () + ".vert");
    const std::string fragment = readFile (base.string () + ".frag");
    // glass shatter draws its pieces itself; every other effect expands a point in the geometry stage
    const std::string geometry = effect == GlassShatter ? "" : readFile (base.string () + ".geom");
    if (vertex.empty () || fragment.empty () || (effect != GlassShatter && geometry.empty ())) {
	sLog.error ("Transitions: the shader is missing from ", base.parent_path ().string ());
	return out;
    }

    (void) Shaders::GLSLContext::get (); // glslang is set up there
    const std::string preamble = "#define FADEEFFECT " + std::to_string (effect) + "\n";
    struct Stage {
	EShLanguage language;
	const std::string* source;
	GLenum type;
    };
    const Stage stages[] = {
	{ EShLangVertex, &vertex, GL_VERTEX_SHADER },
	{ EShLangGeometry, &geometry, GL_GEOMETRY_SHADER },
	{ EShLangFragment, &fragment, GL_FRAGMENT_SHADER },
    };
    std::vector<std::unique_ptr<glslang::TShader>> shaders;
    glslang::TProgram linked;
    const auto messages = static_cast<EShMessages> (EShMsgSpvRules | EShMsgReadHlsl);
    for (const auto& stage : stages) {
	if (stage.source->empty ()) {
	    continue;
	}
	auto& shader = *shaders.emplace_back (std::make_unique<glslang::TShader> (stage.language));
	const char* source = stage.source->c_str ();
	shader.setStrings (&source, 1);
	shader.setPreamble (preamble.c_str ());
	shader.setEntryPoint ("main");
	shader.setEnvInput (glslang::EShSourceHlsl, stage.language, glslang::EShClientOpenGL, 100);
	shader.setEnvClient (glslang::EShClientOpenGL, glslang::EShTargetOpenGL_450);
	shader.setEnvTarget (glslang::EShTargetSpv, glslang::EShTargetSpv_1_0);
	shader.setAutoMapLocations (true);
	shader.setAutoMapBindings (true);
	if (!shader.parse (&BuiltInResource, 100, false, messages)) {
	    sLog.error ("Transition ", effect, ": ", shader.getInfoLog ());
	    return out;
	}
	linked.addShader (&shader);
    }
    if (!linked.link (messages)) {
	sLog.error ("Transition ", effect, ": ", linked.getInfoLog ());
	return out;
    }

    // the same texture and sampler pair always gets the same unit
    std::map<std::pair<std::string, std::string>, Binding> units;
    std::vector<GLuint> objects;
    const auto cleanup = [&objects] () {
	for (const GLuint object : objects) {
	    glDeleteShader (object);
	}
    };
    for (const auto& stage : stages) {
	if (stage.source->empty ()) {
	    continue;
	}
	std::vector<uint32_t> spirv;
	glslang::GlslangToSpv (*linked.getIntermediate (stage.language), spirv);
	spirv_cross::CompilerGLSL compiler (std::move (spirv));
	spirv_cross::CompilerGLSL::Options options;
	options.version = 430;
	options.es = false;
	compiler.set_common_options (options);

	compiler.build_combined_image_samplers ();
	for (const auto& combined : compiler.get_combined_image_samplers ()) {
	    const std::string image = compiler.get_name (combined.image_id);
	    const std::string sampler = compiler.get_name (combined.sampler_id);
	    auto [it, added] = units.try_emplace ({ image, sampler });
	    if (added) {
		it->second.unit = static_cast<GLuint> (units.size () - 1);
		it->second.image = image.find ("Noise") != std::string::npos ? 1
		    : image.find ("Clouds") != std::string::npos           ? 2
									   : 0;
		it->second.wrap = sampler.find ("Wrap") != std::string::npos;
	    }
	    compiler.set_name (combined.combined_id, "lwe_" + image + "_" + sampler);
	    compiler.set_decoration (combined.combined_id, spv::DecorationBinding, it->second.unit);
	}
	const auto resources = compiler.get_shader_resources ();
	for (const auto& buffer : resources.uniform_buffers) {
	    compiler.unset_decoration (buffer.id, spv::DecorationDescriptorSet);
	    compiler.set_decoration (buffer.id, spv::DecorationBinding, 0);
	}
	if (stage.language == EShLangVertex) {
	    // the vertex attributes by name, whatever order glslang gave them
	    for (const auto& input : resources.stage_inputs) {
		const std::string name = compiler.get_name (input.id);
		const int location = name.find ("a_Position") != std::string::npos ? 0
		    : name.find ("a_TexCoord") != std::string::npos                ? 1
		    : name.find ("a_Center") != std::string::npos                  ? 2
										   : 3;
		compiler.set_decoration (input.id, spv::DecorationLocation, location);
	    }
	}

	const std::string glsl = compiler.compile ();
	const GLuint object = glCreateShader (stage.type);
	objects.push_back (object);
	const char* text = glsl.c_str ();
	glShaderSource (object, 1, &text, nullptr);
	glCompileShader (object);
	GLint ok = GL_FALSE;
	glGetShaderiv (object, GL_COMPILE_STATUS, &ok);
	if (ok != GL_TRUE) {
	    char log[2048];
	    glGetShaderInfoLog (object, sizeof (log), nullptr, log);
	    sLog.error ("Transition ", effect, ": ", log);
	    cleanup ();
	    return out;
	}
    }

    const GLuint program = glCreateProgram ();
    for (const GLuint object : objects) {
	glAttachShader (program, object);
    }
    glLinkProgram (program);
    cleanup ();
    GLint ok = GL_FALSE;
    glGetProgramiv (program, GL_LINK_STATUS, &ok);
    if (ok != GL_TRUE) {
	char log[2048];
	glGetProgramInfoLog (program, sizeof (log), nullptr, log);
	sLog.error ("Transition ", effect, ": ", log);
	glDeleteProgram (program);
	return out;
    }
    out.program = program;
    out.failed = false;
    out.geometry = !geometry.empty ();
    for (const auto& binding : units | std::views::values) {
	out.bindings.push_back (binding);
    }
    return out;
}

bool TransitionRenderer::prepare (const int effect) {
    if (effect < 0 || effect > 26) {
	return false;
    }
    auto found = this->m_programs.find (effect);
    if (found == this->m_programs.end ()) {
	found = this->m_programs.emplace (effect, this->compile (effect)).first;
    }
    return !found->second.failed;
}

void TransitionRenderer::draw (const int effect, const Frame& frame) {
    if (!this->prepare (effect) || frame.texture == 0) {
	return;
    }
    const Program& program = this->m_programs.at (effect);

    const float aspect = frame.size.y > 0 ? static_cast<float> (frame.size.x) / static_cast<float> (frame.size.y) : 1.0f;
    Uniforms uniforms {};
    uniforms.progress = frame.progress;
    uniforms.hash = frame.hash;
    uniforms.hash2 = frame.hash2;
    uniforms.random = std::uniform_real_distribution<float> (0.0f, 1.0f) (this->m_rng);
    uniforms.aspectRatio = aspect;
    uniforms.width = static_cast<float> (frame.size.x);
    uniforms.height = static_cast<float> (frame.size.y);
    // glass shatter's camera looks at the screen-sized pieces from the front (Windows' camera is not
    // known); the shader multiplies row vectors, so the matrices go in transposed
    const float distance = 1.0f / std::tan (glm::radians (30.0f));
    const glm::mat4 viewProjection = glm::perspectiveLH_NO (glm::radians (60.0f), aspect, 0.1f, 100.0f)
	* glm::lookAtLH (glm::vec3 (0.0f, 0.0f, -distance), glm::vec3 (0.0f), glm::vec3 (0.0f, 1.0f, 0.0f));
    uniforms.viewProjection = glm::transpose (viewProjection);
    uniforms.viewProjectionInverse = glm::transpose (glm::inverse (viewProjection));
    glBindBuffer (GL_UNIFORM_BUFFER, this->m_uniforms);
    glBufferSubData (GL_UNIFORM_BUFFER, 0, sizeof (Uniforms), &uniforms);
    glBindBuffer (GL_UNIFORM_BUFFER, 0);
    glBindBufferBase (GL_UNIFORM_BUFFER, 0, this->m_uniforms);

    for (const auto& binding : program.bindings) {
	const GLuint texture = binding.image == 1 ? this->m_noise : binding.image == 2 ? this->m_clouds : frame.texture;
	glActiveTexture (GL_TEXTURE0 + binding.unit);
	glBindTexture (GL_TEXTURE_2D, texture);
	glBindSampler (binding.unit, binding.wrap ? this->m_wrap : this->m_clamp);
    }

    glDisable (GL_DEPTH_TEST);
    glDisable (GL_CULL_FACE);
    glDisable (GL_SCISSOR_TEST);
    glDepthMask (GL_FALSE);
    glColorMask (GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glEnable (GL_BLEND);
    // the shader gives the old frame with its alpha already applied
    glBlendFuncSeparate (GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
    const bool clipControl = frame.flip && (GLEW_VERSION_4_5 || GLEW_ARB_clip_control);
    if (clipControl) {
	glClipControl (GL_UPPER_LEFT, GL_NEGATIVE_ONE_TO_ONE);
    }

    glUseProgram (program.program);
    if (effect == GlassShatter) {
	glBindVertexArray (frame.shards);
	glDrawArrays (GL_TRIANGLES, 0, frame.shardVertices);
    } else {
	glBindVertexArray (this->m_point);
	glDrawArrays (GL_POINTS, 0, 1);
    }
    glBindVertexArray (0);
    glUseProgram (0);

    if (clipControl) {
	glClipControl (GL_LOWER_LEFT, GL_NEGATIVE_ONE_TO_ONE);
    }
    glDisable (GL_BLEND);
    glDepthMask (GL_TRUE);
    for (const auto& binding : program.bindings) {
	glBindSampler (binding.unit, 0);
    }
    glActiveTexture (GL_TEXTURE0);
}
} // namespace WallpaperEngine::Render
