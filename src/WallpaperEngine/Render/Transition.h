#pragma once

#include <filesystem>
#include <map>
#include <random>
#include <string>
#include <utility>
#include <vector>

#include <GL/glew.h>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

namespace WallpaperEngine::Render {
/** One corner of a glass shatter piece, as the transition shader reads it */
struct ShardVertex {
    glm::vec3 position;
    glm::vec2 texcoord;
    /** The middle of the piece the corner belongs to */
    glm::vec3 center;
    glm::vec3 normal;
};

/**
 * Glass shatter's pieces: the Voronoi cells of 35 to 46 random points over the screen, each a fan
 * of triangles. x runs from -aspect to aspect and y from -1 to 1; texture coordinates have v = 0 at
 * the top, as in Direct3D. Each piece sits on one of three layers just behind the screen.
 */
[[nodiscard]] std::vector<ShardVertex> glassShards (std::mt19937& rng, float aspect);

/**
 * Draws Wallpaper Engine's playlist transitions with the shader it ships
 * (`shaders/HLSL/dx11playlisttransition`), compiled from its Direct3D source for each effect on first
 * use. The shader draws the old wallpaper's last frame over the new one, revealing it as `progress`
 * goes from 0 to 1.
 */
class TransitionRenderer {
public:
    explicit TransitionRenderer (std::filesystem::path assets);
    ~TransitionRenderer ();
    TransitionRenderer (const TransitionRenderer&) = delete;
    TransitionRenderer& operator= (const TransitionRenderer&) = delete;

    /** What one frame of a transition draws */
    struct Frame {
	/** The old frame, rows from the top, with mipmaps */
	GLuint texture = 0;
	/** The area drawn into, in pixels */
	glm::ivec2 size {};
	float progress = 0.0f;
	/** Random values chosen when the transition started */
	float hash = 0.0f;
	float hash2 = 0.0f;
	/** Glass shatter's pieces */
	GLuint shards = 0;
	GLsizei shardVertices = 0;
	/** The output shows its framebuffer upside down */
	bool flip = false;
    };

    /** Whether an effect (0..26) can be drawn: it is compiled on the first call */
    [[nodiscard]] bool prepare (int effect);
    /** Draws into the bound framebuffer, in the current viewport */
    void draw (int effect, const Frame& frame);

private:
    struct Binding {
	GLuint unit;
	/** 0 the old frame, 1 noise, 2 clouds */
	int image;
	bool wrap;
    };
    struct Program {
	GLuint program = 0;
	bool failed = false;
	bool geometry = false;
	std::vector<Binding> bindings;
    };

    [[nodiscard]] Program compile (int effect) const;
    [[nodiscard]] GLuint loadTexture (const std::string& name) const;

    std::filesystem::path m_assets;
    std::map<int, Program> m_programs;
    GLuint m_uniforms = 0;
    GLuint m_point = 0;
    GLuint m_pointBuffer = 0;
    GLuint m_clamp = 0;
    GLuint m_wrap = 0;
    GLuint m_noise = 0;
    GLuint m_clouds = 0;
    std::mt19937 m_rng { std::random_device {}() };
};
} // namespace WallpaperEngine::Render
