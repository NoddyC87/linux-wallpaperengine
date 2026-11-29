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

    // search the background in the viewport selection

    // render the background
    if (const auto ref = this->m_wallpapers.find (viewport->name); ref != this->m_wallpapers.end ()) {
	ref->second->render (
	    viewport->viewport, this->getOutput ().renderVFlip (), viewport->globalPosition, viewport->logicalSize
	);
    } else {
	// nothing assigned (closed over the control socket): black, not whatever the buffer held
	glBindFramebuffer (GL_FRAMEBUFFER, this->m_app.getDestinationFramebuffer ());
	glViewport (viewport->viewport.x, viewport->viewport.y, viewport->viewport.z, viewport->viewport.w);
	glClearColor (0.0f, 0.0f, 0.0f, 1.0f);
	glClear (GL_COLOR_BUFFER_BIT);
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
