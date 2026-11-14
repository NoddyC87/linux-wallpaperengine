#include "WallpaperState.h"
#include "TextureProvider.h"
#include "WallpaperEngine/Logging/Log.h"
#include <algorithm>
#include <cmath>

using namespace WallpaperEngine::Render;

WallpaperState::WallpaperState (const TextureUVsScaling& textureUVsMode, const uint32_t& clampMode) :
    m_textureUVsMode (textureUVsMode), m_clampingMode (clampMode) { }

bool WallpaperState::hasChanged (
    const glm::ivec4& viewport, const bool& vflip, const int& projectionWidth, const int& projectionHeight
) const {
    return this->m_viewport.width != viewport.z || this->m_viewport.height != viewport.w
	|| this->m_projection.width != projectionWidth || this->m_projection.height != projectionHeight
	|| this->m_vflip != vflip || !(this->m_alignment == this->m_pendingAlignment)
	|| this->m_computedMode != this->m_textureUVsMode;
}

WallpaperState::Trims WallpaperState::fitTrims (
    const TextureUVsScaling mode, const float W, const float H, const float VW, const float VH,
    const Alignment& alignment
) {
    Trims trims;
    const float q = alignment.position;

    switch (mode) {
	case TextureUVsScaling::ZoomFitUVs:
	    // the whole scene is visible; bars (negative trims) fill the rest of the screen
	    if (VW / VH > W / H) {
		const float d = 0.5f * (W - H * VW / VH);
		trims.left = 2.0f * q * d;
		trims.right = 2.0f * (1.0f - q) * d;
	    } else {
		const float d = 0.5f * (H - W * VH / VW);
		trims.bottom = 2.0f * (1.0f - q) * d;
		trims.top = 2.0f * q * d;
	    }
	    break;
	case TextureUVsScaling::StretchUVs:
	    break;
	case TextureUVsScaling::FreeUVs:
	    // a window of exactly the viewport's size in scene units
	    trims.left = alignment.x * (W - VW);
	    trims.right = (1.0f - alignment.x) * (W - VW);
	    trims.top = alignment.y * (H - VH);
	    trims.bottom = (1.0f - alignment.y) * (H - VH);
	    break;
	case TextureUVsScaling::LensUVs:
	    {
		const float left = W - alignment.x * (VW + W);
		const float right = W - (1.0f - alignment.x) * (VW + W);
		const float top = H - alignment.y * (VH + H);
		const float bottom = H - (1.0f - alignment.y) * (VH + H);
		const float k = std::max (-0.99f, std::pow (2.0f - alignment.zoom, 4.0f) - 1.0f);
		const float dx = W - right - left;
		const float dy = H - top - bottom;
		trims.right = right - dx * k * (1.0f - alignment.x);
		trims.left = left - dx * k * alignment.x;
		trims.top = top - dy * k * alignment.y;
		trims.bottom = bottom - dy * k * (1.0f - alignment.y);
		break;
	    }
	default:
	    // cover: the screen is filled and the overflow is cut
	    if (W / H > VW / VH) {
		const float d = 0.5f * (W - H * VW / VH);
		trims.left = 2.0f * (1.0f - q) * d;
		trims.right = 2.0f * q * d;
	    } else {
		const float d = 0.5f * (H - W * VH / VW);
		trims.bottom = 2.0f * (1.0f - q) * d;
		trims.top = 2.0f * q * d;
	    }
	    break;
    }
    return trims;
}

void WallpaperState::applyFit () {
    const float W = static_cast<float> (this->getProjectionWidth ());
    const float H = static_cast<float> (this->getProjectionHeight ());
    if (W <= 0.0f || H <= 0.0f || this->getViewportWidth () <= 0 || this->getViewportHeight () <= 0) {
	this->resetUVs ();
	return;
    }
    const Trims trims = fitTrims (
	this->m_textureUVsMode, W, H, static_cast<float> (this->getViewportWidth ()),
	static_cast<float> (this->getViewportHeight ()), this->m_alignment
    );
    const float bottom = trims.bottom / H;
    const float top = (H - trims.top) / H;

    this->m_UVs.ustart = trims.left / W;
    this->m_UVs.uend = (W - trims.right) / W;
    // vstart is the top row of the screen; a flipped output stores the scene top-down
    if (this->m_vflip) {
	this->m_UVs.vstart = 1.0f - top;
	this->m_UVs.vend = 1.0f - bottom;
    } else {
	this->m_UVs.vstart = top;
	this->m_UVs.vend = bottom;
    }
}

// Reset UVs to 0/1 values
void WallpaperState::resetUVs () {
    this->m_UVs.ustart = 0;
    this->m_UVs.uend = 1;

    if (m_vflip) {
	this->m_UVs.vstart = 0.0f;
	this->m_UVs.vend = 1.0f;
    } else {
	this->m_UVs.vstart = 1.0f;
	this->m_UVs.vend = 0.0f;
    }
}

// Update Us coordinates for current viewport and projection
void WallpaperState::updateUs (const int& projectionWidth, const int& projectionHeight) {
    const float viewportWidth = this->getViewportWidth ();
    const float viewportHeight = this->getViewportHeight ();
    const int newWidth = viewportHeight / projectionHeight * projectionWidth;
    const float newCenter = newWidth / 2.0f;
    const float viewportCenter = viewportWidth / 2.0;

    const float left = newCenter - viewportCenter;
    const float right = newCenter + viewportCenter;

    this->m_UVs.ustart = left / newWidth;
    this->m_UVs.uend = right / newWidth;
}

// Update Vs coordinates for current viewport and projection
void WallpaperState::updateVs (const int& projectionWidth, const int& projectionHeight) {
    const float viewportWidth = this->getViewportWidth ();
    const float viewportHeight = this->getViewportHeight ();
    const int newHeight = viewportWidth / projectionWidth * projectionHeight;
    const float newCenter = newHeight / 2.0f;
    const float viewportCenter = viewportHeight / 2.0;

    const float down = newCenter - viewportCenter;
    const float up = newCenter + viewportCenter;

    if (m_vflip) {
	this->m_UVs.vstart = down / newHeight;
	this->m_UVs.vend = up / newHeight;
    } else {
	this->m_UVs.vstart = up / newHeight;
	this->m_UVs.vend = down / newHeight;
    }
}

template <> void WallpaperState::updateTextureUVs<WallpaperState::TextureUVsScaling::DefaultUVs> () {
    this->resetUVs ();

    const int viewportWidth = this->getViewportWidth ();
    const int viewportHeight = this->getViewportHeight ();
    const int projectionWidth = this->getProjectionWidth ();
    const int projectionHeight = this->getProjectionHeight ();

    if ((viewportHeight > viewportWidth && projectionWidth >= projectionHeight)
	|| (viewportWidth > viewportHeight && projectionHeight > projectionWidth)) {
	updateUs (projectionWidth, projectionHeight);
    }

    if ((viewportWidth > viewportHeight && projectionWidth >= projectionHeight)
	|| (viewportHeight > viewportWidth && projectionHeight > projectionWidth)) {
	updateVs (projectionWidth, projectionHeight);
    }
}

template <WallpaperState::TextureUVsScaling T> void WallpaperState::updateTextureUVs () {
    sLog.exception (
	"Using generic template for scaling is not allowed. Write specialization template for your scaling mode.\
     This message is for developers, if you are just user it's a bug."
    );
}

WallpaperState::TextureUVsScaling WallpaperState::getTextureUVsScaling () const { return this->m_textureUVsMode; }

uint32_t WallpaperState::getClampingMode () const { return this->m_clampingMode; }

void WallpaperState::setTextureUVsStrategy (WallpaperState::TextureUVsScaling strategy) {
    this->m_textureUVsMode = strategy;
}

int WallpaperState::getViewportWidth () const { return this->m_viewport.width; }

int WallpaperState::getViewportHeight () const { return this->m_viewport.height; }

int WallpaperState::getProjectionWidth () const { return this->m_projection.width; }

int WallpaperState::getProjectionHeight () const { return this->m_projection.height; }

void WallpaperState::updateState (
    const glm::ivec4& viewport, const bool& vflip, const int& projectionWidth, const int& projectionHeight
) {
    this->m_viewport.width = viewport.z;
    this->m_viewport.height = viewport.w;
    this->m_vflip = vflip;
    this->m_projection.width = projectionWidth;
    this->m_projection.height = projectionHeight;

    this->m_alignment = this->m_pendingAlignment;
    this->m_computedMode = this->m_textureUVsMode;

    // Set texture UVs according to choosen scaling mode for this wallpaper
    if (this->m_textureUVsMode == TextureUVsScaling::DefaultUVs) {
	this->updateTextureUVs<WallpaperState::TextureUVsScaling::DefaultUVs> ();
    } else {
	this->applyFit ();
    }
}