#pragma once

#include <GL/glew.h>
#include <GLFW/glfw3.h>
#include <optional>

#include "WallpaperEngine/Audio/AudioContext.h"

#include "WallpaperEngine/Render/CFBO.h"
#include "WallpaperEngine/Render/Helpers/ContextAware.h"
#include "WallpaperEngine/Render/RenderContext.h"

#include "WallpaperEngine/Data/Model/Wallpaper.h"
#include "WallpaperEngine/Media/MediaSource.h"

#include "DisplayOptions.h"
#include "FBOProvider.h"
#include "WallpaperState.h"

namespace WallpaperEngine::Application {
class WallpaperApplication;
}

namespace WallpaperEngine::WebBrowser {
class WebBrowserContext;
}

namespace WallpaperEngine::Render {
namespace Helpers {
    class ContextAware;
}

using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::Audio;
using namespace WallpaperEngine::Data::Model;
using namespace WallpaperEngine::FileSystem;

class CWallpaper : public Helpers::ContextAware, public FBOProvider, public TypeCaster {
    friend class WallpaperEngine::Application::WallpaperApplication;

public:
    /** Information for span-mode rendering: one wallpaper across multiple viewports */
    struct SpanInfo {
	/** Bounding box of the entire span group (x, y, width, height) in global desktop coordinates */
	glm::ivec4 totalBounds;
    };

    virtual ~CWallpaper () override;

    /**
     * Performs a render pass of the wallpaper
     */
    void render (
	const glm::ivec4& viewport, const bool vflip, const glm::ivec2& globalPosition = { 0, 0 },
	const glm::ivec2& logicalSize = { 0, 0 }, bool mirror = false
    );

    /**
     * Pause the renderer
     */
    virtual void setPause (bool newState);
    /** Playback speed for wallpapers with their own clock (videos); scenes follow g_Time */
    virtual void setPlaybackRate (float rate) { }
    /** Changes how the wallpaper is fitted to the screen */
    void setScaling (WallpaperState::TextureUVsScaling mode) { this->m_state.setTextureUVsStrategy (mode); }
    /** This wallpaper's display options (flip, colours, rate, alignment, colour filter) */
    [[nodiscard]] const DisplayOptions& getDisplay () const { return this->m_display; }
    void setDisplay (const DisplayOptions& display) { this->m_display = display; }
    /** Mouse parallax for this wallpaper (Wallpaper Engine's per-wallpaper `cameraparallax`) */
    [[nodiscard]] bool getParallax () const { return this->m_parallax; }
    void setParallax (bool parallax) { this->m_parallax = parallax; }
    /** Colour of the bars left when the wallpaper does not cover the screen */
    /** The colour lookup table chosen in the display options, loaded on first use (null: none) */
    [[nodiscard]] std::shared_ptr<const TextureProvider> getLut ();
    [[nodiscard]] virtual glm::vec3 getBarColour () const { return glm::vec3 (0.0f); }
    /** Volume (0-128) for wallpapers with their own sound output (videos); sound layers follow the mixer */
    virtual void setVolume (int volume) { }
    /** Playlists: a video plays once and reports its end instead of looping */
    virtual void setPlaysOnce (bool once) { }
    /** Whether a video reached its end since the last call */
    [[nodiscard]] virtual bool takeVideoEnded () { return false; }
    /** Starts a video again from the beginning */
    virtual void restartVideo () { }

    /**
     * @return Whether the wallpaper has content that can be captured by --screenshot
     */
    [[nodiscard]] virtual bool isReadyForScreenshot () const;
    /**
     * Whether a transition to this wallpaper may start, `waited` seconds after it was put in place:
     * once it shows something, or after three seconds at most (as in Wallpaper Engine)
     */
    [[nodiscard]] virtual bool readyForTransition (double waited) const {
	return waited >= 3.0 || this->isReadyForScreenshot ();
    }

    /**
     * @return The container to resolve files for this wallpaper
     */
    [[nodiscard]] const AssetLocator& getAssetLocator () const;

    /**
     * @return The current audio context for this wallpaper
     */
    AudioContext& getAudioContext () const;

    /**
     * @return The wallpaper state
     */
    [[nodiscard]] const WallpaperState& getState () const;

    /**
     * @return The scene's framebuffer
     */
    [[nodiscard]] virtual GLuint getWallpaperFramebuffer () const;
    /**
     * @return The scene's texture
     */
    [[nodiscard]] virtual GLuint getWallpaperTexture () const;
    /**
     * Searches the FBO list for the given FBO
     *
     * @param name
     * @return
     */
    [[nodiscard]] std::shared_ptr<const CFBO> findFBO (const std::string& name) const;

    /**
     * @return The main FBO of this wallpaper
     */
    [[nodiscard]] std::shared_ptr<const CFBO> getFBO () const;
    /**
     * Copies what has been drawn so far into a second buffer and returns it. A pass that reads
     * the frame (blend modes, composite effects, refraction) while drawing into it reads this
     * copy: reading and writing the same buffer at once is not allowed.
     */
    [[nodiscard]] std::shared_ptr<const CFBO> captureFrame ();

    /**
     * The scene is drawn at the size the screens show it (Wallpaper Engine's frame buffer is the
     * window's size), not at the scene's own size: a big scene on a small screen is drawn small,
     * a small one on a big screen big. Targets made at the frame buffer's size (or a part of it)
     * follow it here when it changes: screens added or changed, or a new fit mode.
     */
    void followSceneSize (const std::shared_ptr<const CFBO>& target, uint32_t divisor = 1);
    /**
     * How many pixels per scene unit a screen of `viewport` shows a scene of `scene` units with
     * these texture coordinates (the part of the scene it shows); 0 when nothing is shown
     */
    [[nodiscard]] static float
    shownScale (glm::ivec2 scene, const glm::ivec4& viewport, float ustart, float uend, float vstart, float vend);
    /**
     * The frame buffer for a scene of `scene` units drawn at `scale` pixels per unit: the scene's
     * shape, at most `limit` pixels along either side, at least 8
     */
    [[nodiscard]] static glm::uvec2 renderSizeFor (glm::ivec2 scene, float scale, int limit);
    /** `g_Screen` (frame buffer width, height and their ratio) and `g_TexelSize`, kept up to date */
    [[nodiscard]] const glm::vec3* getScreenUniform () const { return &this->m_screenUniform; }
    [[nodiscard]] const glm::vec2* getTexelSizeUniform () const { return &this->m_texelSizeUniform; }
    [[nodiscard]] const glm::vec2* getTexelSizeHalfUniform () const { return &this->m_texelSizeHalfUniform; }
    /** The size the scene is drawn at now, in pixels */
    [[nodiscard]] glm::uvec2 getRenderSize () const {
	// video and web wallpapers are drawn at their own size, which they learn once playing
	return this->drawsAtShownSize () && this->m_renderSize.x > 0 && this->m_renderSize.y > 0
	    ? this->m_renderSize
	    : glm::uvec2 (std::max (this->getWidth (), 1), std::max (this->getHeight (), 1));
    }

    /**
     * Updates the UVs coordinates if window/screen/vflip/projection has changed
     */
    void updateUVs (const glm::ivec4& viewport, const bool vflip);

    /**
     * Updates the destination framebuffer for this wallpaper
     *
     * @param framebuffer
     */
    void setDestinationFramebuffer (GLuint framebuffer);

    /**
     * Sets span info for this wallpaper, enabling span-mode rendering
     */
    void setSpanInfo (const SpanInfo& spanInfo);

    /**
     * @return The span info if set, or nullptr
     */
    [[nodiscard]] const SpanInfo* getSpanInfo () const;

    /**
     * @return The width of this wallpaper
     */
    [[nodiscard]] virtual int getWidth () const = 0;

    /**
     * @return The height of this wallpaper
     */
    [[nodiscard]] virtual int getHeight () const = 0;

    /**
     * Creates a new instance of CWallpaper based on the information provided by the read backgrounds
     *
     * @param wallpaper
     * @param context
     * @param audioContext
     * @param scalingMode
     *
     * @return
     */
    static std::unique_ptr<CWallpaper> fromWallpaper (
	const Wallpaper& wallpaper, RenderContext& context, AudioContext& audioContext,
	WebBrowser::WebBrowserContext* browserContext, const WallpaperState::TextureUVsScaling& scalingMode,
	const uint32_t& clampMode
    );

    /**
     * Parts of the scene cut off by fitting it to the output (left, top, right, bottom), in scene
     * units. Zero when the output has the scene's aspect ratio. Text anchors keep layers glued to
     * the visible edges with these (Wallpaper Engine shifts anchored layers by the same margins).
     */
    [[nodiscard]] glm::vec4 getVisibleMargins () const;

protected:
    CWallpaper (
	const Wallpaper& wallpaperData, RenderContext& context, AudioContext& audioContext,
	const WallpaperState::TextureUVsScaling& scalingMode, const uint32_t& clampMode
    );

    /**
     * Renders a frame of the wallpaper
     */
    virtual void renderFrame (const glm::ivec4& viewport) = 0;

    /**
     * Setups OpenGL's framebuffers for ping-pong and scene rendering
     */
    void setupFramebuffers ();

    /** Whether the wallpaper is drawn at the size it is shown (scenes) or at its own size (video, web) */
    [[nodiscard]] virtual bool drawsAtShownSize () const { return false; }

    const Wallpaper& m_wallpaperData;

    [[nodiscard]] const Wallpaper& getWallpaperData () const;

    /** The FBO used for scene output */
    std::shared_ptr<const CFBO> m_sceneFBO = nullptr;
    std::shared_ptr<CFBO> m_frameCopy = nullptr;

    GLuint m_vaoBuffer = GL_NONE;

private:
    /** The texture used for the scene output */
    GLuint m_texCoordBuffer = GL_NONE;
    GLuint m_positionBuffer = GL_NONE;
    GLuint m_shader = GL_NONE;
    // shader variables
    GLint g_Texture0 = GL_NONE;
    GLint g_Texture1 = GL_NONE;
    GLint g_Params = GL_NONE;
    GLint g_LutParams = GL_NONE;
    GLint g_ColourMode = GL_NONE;
    /** The colour lookup table in use and the name it was loaded for */
    std::shared_ptr<const TextureProvider> m_lut = nullptr;
    std::string m_lutName;
    GLint g_BarColor = GL_NONE;
    GLint g_BarMode = GL_NONE;
    GLint a_Position = GL_NONE;
    GLint a_TexCoord = GL_NONE;
    /** The framebuffer to draw the background to */
    GLuint m_destFramebuffer = GL_NONE;
    /** Setups OpenGL's shaders for this wallpaper backbuffer */
    void setupShaders ();
    /** List of FBOs registered for this wallpaper */
    std::map<std::string, std::shared_ptr<const CFBO>> m_fbos = {};
    /** Audio context that is using this wallpaper */
    AudioContext& m_audioContext;
    /** Current Wallpaper state */
    WallpaperState m_state;
    DisplayOptions m_display;
    bool m_parallax = true;
    /** Span info for multi-monitor spanning (optional) */
    std::optional<SpanInfo> m_spanInfo = std::nullopt;
    /** Frame counter to avoid redundant renderFrame calls when shared across viewports */
    uint32_t m_lastRenderedFrame = UINT32_MAX;

    /** Pixels per scene unit the screens showed this wallpaper at, the largest of this frame's screens */
    float m_shownScale = 0.0f;
    glm::uvec2 m_renderSize = { 0, 0 };
    glm::vec3 m_screenUniform = glm::vec3 (1.0f);
    glm::vec2 m_texelSizeUniform = glm::vec2 (1.0f);
    glm::vec2 m_texelSizeHalfUniform = glm::vec2 (0.5f);
    void setRenderSize (glm::uvec2 size);
    std::vector<std::pair<std::weak_ptr<const CFBO>, uint32_t>> m_sizeFollowers = {};
    /** Draws the scene at `scale` pixels per scene unit from now on (within what the GPU allows) */
    void applyRenderScale (float scale);
};
} // namespace WallpaperEngine::Render
