#pragma once

#include <vector>

#include <GL/glew.h>
#include <glm/glm.hpp>

namespace WallpaperEngine::Render {
/**
 * The glow of HDR scenes: what is brighter than a threshold is taken out of the picture at half
 * its size, halved again and again, and the halvings are added back up into each other, so that
 * the glow is both tight around bright things and wide. The result is added onto the picture.
 */
class HdrBloom {
public:
    HdrBloom () = default;
    ~HdrBloom ();
    HdrBloom (const HdrBloom&) = delete;
    HdrBloom& operator= (const HdrBloom&) = delete;

    struct Settings {
	float strength = 2.0f;
	float threshold = 1.0f;
	/** How gently the glow sets in below the threshold, as a fraction of it */
	float feather = 0.1f;
	/** How much each halving adds to the one above it */
	float scatter = 1.619f;
	int iterations = 8;
	glm::vec3 tint = glm::vec3 (1.0f);
    };
    /**
     * @param picture the scene so far, as a texture
     * @param framebuffer where the scene is drawn: the glow is added there
     */
    void draw (GLuint picture, GLuint framebuffer, int width, int height, const Settings& settings);

    /** How many halvings are used: as many as fit into the picture (eight at most) and are asked for; one at least */
    [[nodiscard]] static int levels (int width, int height, int iterations);
    /**
     * The numbers the threshold is applied with: the threshold, where the gentle start begins,
     * how wide it is, and its curve
     */
    [[nodiscard]] static glm::vec4 knee (float threshold, float feather);
    /** What the glow is multiplied by: the strength, less the more halvings add to it */
    [[nodiscard]] static float gain (float strength, float scatter, int levels);

private:
    void prepare (int width, int height);
    void release ();

    GLuint m_program = GL_NONE;
    GLuint m_vao = GL_NONE;
    std::vector<GLuint> m_framebuffers;
    std::vector<GLuint> m_textures;
    int m_width = 0;
    int m_height = 0;
};
} // namespace WallpaperEngine::Render
