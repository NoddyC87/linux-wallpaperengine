#include <iostream>

#include <GL/glew.h>

#include "CWallpaper.h"
#include "RenderContext.h"

#include "WallpaperEngine/Data/Model/Project.h"

namespace WallpaperEngine::Render {
RenderContext::RenderContext (
    Drivers::VideoDriver& driver, WallpaperApplication& app, Media::MediaSource& mediaSource
) :
    m_driver (driver), m_app (app), m_mediaSource (mediaSource),
    m_textureCache (std::make_unique<TextureCache> (*this)) { }

void RenderContext::render (Drivers::Output::OutputViewport* viewport) {
    // a held screen keeps what it shows; nothing is drawn or presented, so no new frame is asked for
    if (this->m_heldScreens.contains (viewport->name)) {
	this->m_stalledScreens.insert (viewport->name);
	return;
    }
    this->m_stalledScreens.erase (viewport->name);

    viewport->makeCurrent ();

#if !NDEBUG
    const std::string str = "Rendering to output " + viewport->name;

    glPushDebugGroup (GL_DEBUG_SOURCE_APPLICATION, 0, -1, str.c_str ());
#endif /* DEBUG */

    const bool vflip = this->getOutput ().renderVFlip ();
    const auto clear = [this] (const glm::ivec4& area) {
	// nothing assigned (closed over the control socket): black, not whatever the buffer held
	glBindFramebuffer (GL_FRAMEBUFFER, this->m_app.getDestinationFramebuffer ());
	glViewport (area.x, area.y, area.z, area.w);
	glClearColor (0.0f, 0.0f, 0.0f, 1.0f);
	glClear (GL_COLOR_BUFFER_BIT);
    };

    if (const auto parts = this->m_splits.find (viewport->name);
	parts != this->m_splits.end () && !parts->second.empty ()) {
	// a split screen: every part shows its own wallpaper in its share of the screen
	const glm::ivec4& whole = viewport->viewport;
	for (const auto& [part, share] : parts->second) {
	    const int left = whole.x + static_cast<int> (share.x * static_cast<float> (whole.z));
	    const int right = whole.x + static_cast<int> ((share.x + share.z) * static_cast<float> (whole.z));
	    const int top = static_cast<int> (share.y * static_cast<float> (whole.w));
	    const int bottom = static_cast<int> ((share.y + share.w) * static_cast<float> (whole.w));
	    // OpenGL counts rows from the bottom
	    const glm::ivec4 area { left, whole.y + whole.w - bottom, right - left, bottom - top };
	    const glm::ivec2 position {
		viewport->globalPosition.x + static_cast<int> (share.x * static_cast<float> (viewport->logicalSize.x)),
		viewport->globalPosition.y + static_cast<int> (share.y * static_cast<float> (viewport->logicalSize.y))
	    };
	    const glm::ivec2 size { static_cast<int> (share.z * static_cast<float> (viewport->logicalSize.x)),
				    static_cast<int> (share.w * static_cast<float> (viewport->logicalSize.y)) };
	    if (const auto wallpaper = this->wallpaperFor (part)) {
		wallpaper->render (area, vflip, position, size, this->m_mirroredScreens.contains (part));
	    } else {
		clear (area);
	    }
	}
    } else if (const auto wallpaper = this->wallpaperFor (viewport->name)) {
	wallpaper->render (
	    viewport->viewport, vflip, viewport->globalPosition, viewport->logicalSize,
	    this->m_mirroredScreens.contains (viewport->name)
	);
    } else {
	clear (viewport->viewport);
    }

#if !NDEBUG
    glPopDebugGroup ();
#endif /* DEBUG */

    viewport->swapOutput ();
}

void RenderContext::setWallpaper (const std::string& display, std::shared_ptr<CWallpaper> wallpaper) {
    wallpaper->setDestinationFramebuffer (this->m_app.getDestinationFramebuffer ());
    this->m_wallpapers.insert_or_assign (display, wallpaper);
}

void RenderContext::purgeTextureCache () const { this->m_textureCache->purge (); }

std::shared_ptr<CWallpaper> RenderContext::wallpaperFor (const std::string& screen) const {
    // a duplicate screen shows its source's wallpaper
    if (const auto alias = this->m_aliases.find (screen); alias != this->m_aliases.end ()) {
	const auto source = this->m_wallpapers.find (alias->second);
	return source != this->m_wallpapers.end () ? source->second : nullptr;
    }
    const auto own = this->m_wallpapers.find (screen);
    return own != this->m_wallpapers.end () ? own->second : nullptr;
}

void RenderContext::setLayout (
    std::map<std::string, std::string> aliases, std::map<std::string, std::map<std::string, glm::vec4>> splits,
    std::set<std::string> mirrored
) {
    this->m_aliases = std::move (aliases);
    this->m_splits = std::move (splits);
    this->m_mirroredScreens = std::move (mirrored);
}

void RenderContext::removeWallpaper (const std::string& display) { this->m_wallpapers.erase (display); }

void RenderContext::setPause (const bool newState) const {
    for (const auto& wallpaper : this->m_wallpapers | std::views::values) {
	wallpaper->setPause (newState || this->isHeld (wallpaper.get ()));
    }
}

bool RenderContext::isHeld (const CWallpaper* wallpaper) const {
    bool shown = false;
    for (const auto& [screen, candidate] : this->m_wallpapers) {
	if (candidate.get () != wallpaper) {
	    continue;
	}
	shown = true;
	if (!this->m_heldScreens.contains (screen)) {
	    return false;
	}
    }
    return shown;
}

std::vector<std::string> RenderContext::setHeldScreens (const std::set<std::string>& screens) {
    if (screens == this->m_heldScreens) {
	return {};
    }

    std::map<const CWallpaper*, bool> wasHeld;
    for (const auto& wallpaper : this->m_wallpapers | std::views::values) {
	wasHeld[wallpaper.get ()] = this->isHeld (wallpaper.get ());
    }

    this->m_heldScreens = screens;

    for (const auto& wallpaper : this->m_wallpapers | std::views::values) {
	const bool held = this->isHeld (wallpaper.get ());
	if (held != wasHeld[wallpaper.get ()]) {
	    wasHeld[wallpaper.get ()] = held;
	    wallpaper->setPause (held);
	}
    }

    std::vector<std::string> released;
    for (auto it = this->m_stalledScreens.begin (); it != this->m_stalledScreens.end ();) {
	if (screens.contains (*it)) {
	    ++it;
	    continue;
	}
	released.push_back (*it);
	it = this->m_stalledScreens.erase (it);
    }
    return released;
}

Input::InputContext& RenderContext::getInputContext () const { return this->m_driver.getInputContext (); }

const WallpaperApplication& RenderContext::getApp () const { return this->m_app; }

const Drivers::VideoDriver& RenderContext::getDriver () const { return this->m_driver; }

const Drivers::Output::Output& RenderContext::getOutput () const { return this->m_driver.getOutput (); }

std::shared_ptr<const TextureProvider> RenderContext::resolveTexture (const std::string& name) const {
    return this->m_textureCache->resolve (name);
}

const std::map<std::string, std::shared_ptr<CWallpaper>>& RenderContext::getWallpapers () const {
    return this->m_wallpapers;
}

Media::MediaSource& RenderContext::getMediaSource () const { return this->m_mediaSource; }

} // namespace WallpaperEngine::Render
