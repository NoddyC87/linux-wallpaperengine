#pragma once

#include <GL/glew.h>
#include <GLFW/glfw3.h>
#include <glm/vec4.hpp>

#include "TextureProvider.h"

namespace WallpaperEngine::Render {
using namespace WallpaperEngine::Data::Assets;
/**
 * Represents current wallpaper state
 */
class WallpaperState {
public:
    // Scaling modes. Defines how UVs coordinates are calculated.
    enum class TextureUVsScaling : uint8_t {
	DefaultUVs,
	ZoomFitUVs,
	ZoomFillUVs,
	StretchUVs,
	/** One scene unit per screen pixel, placed by the alignment position */
	FreeUVs,
	/** Like free, magnified by the alignment zoom */
	LensUVs,
    };

    /** Alignment as fractions: 0.5 is centred, zoom 1 is unmagnified */
    struct Alignment {
	float position = 0.5f;
	float x = 0.5f;
	float y = 0.5f;
	float zoom = 1.0f;

	bool operator== (const Alignment&) const = default;
    };

    /** How much of the scene is cut from each edge, in scene units; negative values add bars */
    struct Trims {
	float left = 0.0f;
	float right = 0.0f;
	float bottom = 0.0f;
	float top = 0.0f;
    };

    /**
     * Wallpaper Engine's fit rule: which part of a width x height scene a viewport shows
     * (modes: cover = ZoomFillUVs, fit = ZoomFitUVs, stretch, free, lens)
     */
    [[nodiscard]] static Trims fitTrims (
	TextureUVsScaling mode, float width, float height, float viewportWidth, float viewportHeight,
	const Alignment& alignment
    );

    void setAlignment (const Alignment& alignment) { this->m_pendingAlignment = alignment; }
    /** True when the UVs can leave 0-1, so the bars must be filled */
    [[nodiscard]] bool hasBars () const { return this->m_textureUVsMode != TextureUVsScaling::DefaultUVs; }

    WallpaperState (const TextureUVsScaling& textureUVsMode, const uint32_t& clampMode);

    /**
     * Checks if any of the given values has changed
     * @param viewport
     * @param vflip
     * @param projectionWidth
     * @param projectionHeight
     * @return
     */
    [[nodiscard]] bool hasChanged (
	const glm::ivec4& viewport, const bool& vflip, const int& projectionWidth, const int& projectionHeight
    ) const;

    /**
     * Resets UVs to 0/1 values.
     */
    void resetUVs ();

    /**
     * Updates UVs coordinates for current viewport and projection
     *
     * @param projectionWidth
     * @param projectionHeight
     */
    void updateUs (const int& projectionWidth, const int& projectionHeight);

    /**
     * Updates Vs coordinates for current viewport and projection
     *
     * @param projectionWidth
     * @param projectionHeight
     */
    void updateVs (const int& projectionWidth, const int& projectionHeight);

    /**
     * @return Texture UV coordinates for current viewport and projection
     */
    [[nodiscard]] auto getTextureUVs () const { return m_UVs; };

    /**
     * Updates UVs coordinates for current viewport and projection
     */
    template <WallpaperState::TextureUVsScaling> void updateTextureUVs ();

    // Updates state with provided values
    void updateState (
	const glm::ivec4& viewport, const bool& vflip, const int& projectionWidth, const int& projectionHeight
    );

    /**
     * @return The texture scaling mode
     */
    [[nodiscard]] TextureUVsScaling getTextureUVsScaling () const;

    /**
     * @return The texture clamping mode.
     */
    [[nodiscard]] uint32_t getClampingMode () const;

    /**
     * Sets the texture scaling mode
     *
     * @param strategy
     */
    void setTextureUVsStrategy (TextureUVsScaling strategy);

    /**
     * @return The width of viewport
     */
    [[nodiscard]] int getViewportWidth () const;

    /**
     * @return The height of viewport
     */
    [[nodiscard]] int getViewportHeight () const;

    /**
     * @return The width of the projection
     */
    [[nodiscard]] int getProjectionWidth () const;

    /**
     * @return The height of the projection
     */
    [[nodiscard]] int getProjectionHeight () const;

private:
    // Cached UVs value for texture coordinates. No need to recalculate if viewport and projection haven't changed.
    struct {
	float ustart;
	float uend;
	float vstart;
	float vend;
    } m_UVs {};

    // Viewport for which UVs were calculated
    struct {
	int width;
	int height;
    } m_viewport {};

    // Wallpaper dimensions
    struct {
	int width;
	int height;
    } m_projection {};

    // Are Vs coordinates fliped
    bool m_vflip = false;

    /** Alignment the UVs were calculated for, and the one asked for */
    Alignment m_alignment {};
    Alignment m_pendingAlignment {};
    TextureUVsScaling m_computedMode = TextureUVsScaling::DefaultUVs;

    /** UVs for the modes that follow fitTrims */
    void applyFit ();

    // Texture scaling mode
    TextureUVsScaling m_textureUVsMode = TextureUVsScaling::DefaultUVs;
    uint32_t m_clampingMode = TextureFlags_NoFlags;
};
} // namespace WallpaperEngine::Render