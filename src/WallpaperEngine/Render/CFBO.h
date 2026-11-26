#pragma once

#include <string>

#include "TextureProvider.h"

using namespace WallpaperEngine::Render;

namespace WallpaperEngine::Render {
class CFBO final : public TextureProvider {
public:
    CFBO (
	std::string name, const TextureFormat format, const uint32_t flags, const float scale, uint32_t realWidth,
	uint32_t realHeight, uint32_t textureWidth, uint32_t textureHeight
    );
    ~CFBO () override;

    [[nodiscard]] const std::string& getName () const;
    [[nodiscard]] const float& getScale () const;
    [[nodiscard]] TextureFormat getFormat () const override;
    [[nodiscard]] uint32_t getFlags () const override;
    [[nodiscard]] GLuint getFramebuffer () const;
    [[nodiscard]] GLuint getDepthbuffer () const;
    [[nodiscard]] GLuint getTextureID (uint32_t imageIndex) const override;
    [[nodiscard]] uint32_t getTextureWidth (uint32_t imageIndex) const override;
    [[nodiscard]] uint32_t getTextureHeight (uint32_t imageIndex) const override;
    [[nodiscard]] uint32_t getRealWidth () const override;
    [[nodiscard]] uint32_t getRealHeight () const override;
    [[nodiscard]] const std::vector<FrameSharedPtr>& getFrames () const override;
    [[nodiscard]] const glm::vec4* getResolution () const override;
    [[nodiscard]] bool isAnimated () const override;
    [[nodiscard]] uint32_t getSpritesheetCols () const override;
    [[nodiscard]] uint32_t getSpritesheetRows () const override;
    [[nodiscard]] uint32_t getSpritesheetFrames () const override;
    [[nodiscard]] float getSpritesheetDuration () const override;

    /**
     * Gives the target a depth buffer (3D scenes draw into one); once is enough. With more than
     * one sample per pixel, drawing goes to a multisampled buffer that is brought into the
     * target's texture whenever the texture is asked for.
     */
    void addDepth (int samples = 1) const;
    /**
     * Turns the target into a picture of depths that shaders compare against (a shadow map):
     * nothing but depth is drawn into it, and reading it says whether a depth is nearer than
     * what is stored. Its framebuffer is drawn into directly.
     */
    void makeDepthPicture () const;
    /**
     * Gives the target smaller copies of itself, for shaders that read it blurred; they are
     * made anew by `updateMipmaps` after the target was drawn into
     */
    void enableMipmaps () const;
    void updateMipmaps () const;
    [[nodiscard]] uint32_t getMipmapCount () const override { return this->m_mipmaps; }
    /**
     * Lets the target hold colours brighter than white (HDR scenes): 16-bit floats per channel.
     * What it held is lost. Before `addDepth`, which follows it.
     */
    void makeFloat () const;
    /** The framebuffer to read finished pixels from */
    [[nodiscard]] GLuint getReadFramebuffer () const;
    /** Fills the target with one colour */
    void clear (const glm::vec4& colour) const;
    /**
     * Exchanges what two targets hold (their images and framebuffers), keeping their names: the
     * "swap" step of effects that carry a result over to the next frame
     */
    void swapContents (CFBO& other);
    /**
     * Gives the target a new size, keeping its name, format, sampling, depth buffer, samples and
     * smaller copies; whoever holds it keeps using it. What it held is lost (it starts clear).
     */
    void resize (uint32_t width, uint32_t height) const;

    void incrementUsageCount () const override;
    void decrementUsageCount () const override;
    void update () const override;
    bool isReady () const override;

private:
    GLuint m_framebuffer = GL_NONE;
    mutable GLuint m_depthbuffer = GL_NONE;
    /** Multisampled drawing: its framebuffer and colour buffer, and whether the texture is behind */
    mutable GLuint m_sampledFramebuffer = GL_NONE;
    mutable GLuint m_sampledColour = GL_NONE;
    mutable bool m_sampledAhead = false;
    mutable uint32_t m_mipmaps = 1;
    /** Samples of the depth buffer and multisampled colour, when there are any */
    mutable int m_samples = 1;
    mutable bool m_depthPicture = false;
    void resolve () const;
    GLuint m_texture = GL_NONE;
    mutable glm::vec4 m_resolution = {};
    float m_scale = 0;
    std::string m_name = "";
    mutable TextureFormat m_format = TextureFormat_UNKNOWN;
    uint32_t m_flags = TextureFlags_NoFlags;
    /** Placeholder for frames, FBOs only have ONE */
    std::vector<FrameSharedPtr> m_frames = {};
};
} // namespace WallpaperEngine::Render
