#pragma once

#include <vector>

#include <GL/glew.h>
#include <glm/glm.hpp>

#include "LightBuffer.h"

namespace WallpaperEngine::Render {
/**
 * Draws the glow of lights in the air they pass through ("castvolumetrics"): for every pixel
 * the light gathered along the line of sight, inside the light's reach and up to whatever the
 * scene shows there, with the light's shadows and cookie. It is worked out at a fraction of the
 * picture's size, smoothed, and added onto the picture.
 */
class Volumetrics {
public:
    Volumetrics () = default;
    ~Volumetrics ();
    Volumetrics (const Volumetrics&) = delete;
    Volumetrics& operator= (const Volumetrics&) = delete;

    struct Frame {
	/** Where the scene is drawn, and its size */
	GLuint framebuffer = GL_NONE;
	int width = 0;
	int height = 0;
	/** The scene has depths (a 3D scene): the glow stops at what is in the way */
	bool hasDepth = false;
	/** Its depths run from 1 (near) to 0 (far) */
	bool reverseDepth = false;
	/** From the picture back into the scene */
	glm::mat4 inverseViewProjection = glm::mat4 (1.0f);
	/** The shadow picture and the cookie; none when the scene has none */
	GLuint shadows = GL_NONE;
	GLuint cookie = GL_NONE;
	/** 1 (coarse) to 4 (fine) */
	int quality = 2;
	int shadowQuality = 0;
    };
    void draw (const Frame& frame, const std::vector<LightVolume>& volumes);

    /** How many steps are taken along a line of sight */
    [[nodiscard]] static int samples (int quality, bool detailed);
    /** How many times smaller than the picture the glow is worked out */
    [[nodiscard]] static int reduction (int quality) { return quality >= 3 ? 4 : 8; }

private:
    void prepare (const Frame& frame);
    void release ();

    GLuint m_march = GL_NONE;
    GLuint m_blur = GL_NONE;
    GLuint m_vao = GL_NONE;
    /** The glow, and a second picture to smooth it through */
    GLuint m_lightFramebuffer[2] = {};
    GLuint m_lightTexture[2] = {};
    /** A copy of the scene's depths that can be read */
    GLuint m_depthFramebuffer = GL_NONE;
    GLuint m_depthTexture = GL_NONE;
    int m_width = 0;
    int m_height = 0;
    int m_reduction = 0;
};
} // namespace WallpaperEngine::Render
