#include <chrono>
#include <cstddef>
#include <iostream>

#include <GL/glew.h>

#include "CWallpaper.h"
#include "RenderContext.h"

#include "WallpaperEngine/Data/Model/Project.h"

namespace WallpaperEngine::Render {
namespace {
    /** A part of a split screen: its area in the framebuffer and its place and size on the desktop */
    void partArea (
	const Drivers::Output::OutputViewport& viewport, const glm::vec4& share, glm::ivec4& area, glm::ivec2& position,
	glm::ivec2& size
    ) {
	const glm::ivec4& whole = viewport.viewport;
	const int left = whole.x + static_cast<int> (share.x * static_cast<float> (whole.z));
	const int right = whole.x + static_cast<int> ((share.x + share.z) * static_cast<float> (whole.z));
	const int top = static_cast<int> (share.y * static_cast<float> (whole.w));
	const int bottom = static_cast<int> ((share.y + share.w) * static_cast<float> (whole.w));
	// OpenGL counts rows from the bottom
	area = { left, whole.y + whole.w - bottom, right - left, bottom - top };
	position
	    = { viewport.globalPosition.x + static_cast<int> (share.x * static_cast<float> (viewport.logicalSize.x)),
		viewport.globalPosition.y + static_cast<int> (share.y * static_cast<float> (viewport.logicalSize.y)) };
	size = { static_cast<int> (share.z * static_cast<float> (viewport.logicalSize.x)),
		 static_cast<int> (share.w * static_cast<float> (viewport.logicalSize.y)) };
    }
} // namespace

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
	for (const auto& [part, share] : parts->second) {
	    glm::ivec4 area;
	    glm::ivec2 position;
	    glm::ivec2 size;
	    partArea (*viewport, share, area, position, size);
	    if (const auto wallpaper = this->wallpaperFor (part)) {
		wallpaper->render (area, vflip, position, size, this->m_mirroredScreens.contains (part));
		this->drawTransition (part, area, vflip);
	    } else {
		clear (area);
	    }
	}
    } else if (const auto wallpaper = this->wallpaperFor (viewport->name)) {
	wallpaper->render (
	    viewport->viewport, vflip, viewport->globalPosition, viewport->logicalSize,
	    this->m_mirroredScreens.contains (viewport->name)
	);
	// a duplicated screen shows its source's transition
	const auto alias = this->m_aliases.find (viewport->name);
	this->drawTransition (
	    alias != this->m_aliases.end () ? alias->second : viewport->name, viewport->viewport, vflip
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

void RenderContext::removeWallpaper (const std::string& display) {
    this->m_wallpapers.erase (display);
    this->cancelTransition (display);
}

bool RenderContext::areaOf (const std::string& screen, glm::ivec4& area, glm::ivec2& position, glm::ivec2& size) const {
    const auto& viewports = this->getOutput ().getViewports ();
    for (const auto& [name, viewport] : viewports) {
	if (screen == name || (screen == "default" && viewports.size () == 1)) {
	    area = viewport->viewport;
	    position = viewport->globalPosition;
	    size = viewport->logicalSize;
	    return true;
	}
	if (screen.rfind (name + "/", 0) == 0) {
	    const auto parts = this->m_splits.find (name);
	    if (parts == this->m_splits.end ()) {
		return false;
	    }
	    const auto share = parts->second.find (screen);
	    if (share == parts->second.end ()) {
		return false;
	    }
	    partArea (*viewport, share->second, area, position, size);
	    return true;
	}
    }
    return false;
}

void RenderContext::destroyTransition (ScreenTransition& transition) {
    if (transition.framebuffer != 0) {
	glDeleteFramebuffers (1, &transition.framebuffer);
    }
    if (transition.texture != 0) {
	glDeleteTextures (1, &transition.texture);
    }
    if (transition.shards != 0) {
	glDeleteVertexArrays (1, &transition.shards);
    }
    if (transition.shardBuffer != 0) {
	glDeleteBuffers (1, &transition.shardBuffer);
    }
    transition = {};
}

void RenderContext::captureTransition (const std::string& screen, int effect, const int durationMs) {
    this->cancelTransition (screen);
    const auto old = this->wallpaperFor (screen);
    glm::ivec4 area;
    glm::ivec2 position;
    glm::ivec2 size;
    if (old == nullptr || (effect < 0 && effect != -2) || !this->areaOf (screen, area, position, size) || area.z <= 0
	|| area.w <= 0) {
	return;
    }
    if (this->m_transitionRenderer == nullptr) {
	this->m_transitionRenderer
	    = std::make_unique<TransitionRenderer> (this->m_app.getContext ().settings.general.assets);
    }
    // an effect that does not compile still holds the old picture until the new wallpaper is ready
    if (effect >= 0 && !this->m_transitionRenderer->prepare (effect)) {
	effect = -2;
    }
    if (!this->m_transitionRenderer->prepare (0)) {
	return;
    }

    ScreenTransition transition;
    transition.effect = effect;
    transition.durationMs = static_cast<float> (std::max (0, durationMs));
    transition.size = { area.z, area.w };
    std::uniform_real_distribution<float> unit (0.0f, 1.0f);
    transition.hash = unit (this->m_transitionRng);
    transition.hash2 = unit (this->m_transitionRng);

    // the old wallpaper draws itself once more, into a texture, rows from the top as the shader expects
    glGenTextures (1, &transition.texture);
    glBindTexture (GL_TEXTURE_2D, transition.texture);
    glTexImage2D (GL_TEXTURE_2D, 0, GL_RGBA8, area.z, area.w, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glGenFramebuffers (1, &transition.framebuffer);
    glBindFramebuffer (GL_FRAMEBUFFER, transition.framebuffer);
    glFramebufferTexture2D (GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, transition.texture, 0);
    if (glCheckFramebufferStatus (GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
	destroyTransition (transition);
	glBindFramebuffer (GL_FRAMEBUFFER, this->m_app.getDestinationFramebuffer ());
	return;
    }
    glClearColor (0.0f, 0.0f, 0.0f, 1.0f);
    glClear (GL_COLOR_BUFFER_BIT);
    old->setDestinationFramebuffer (transition.framebuffer);
    old->render ({ 0, 0, area.z, area.w }, true, position, size, this->m_mirroredScreens.contains (screen));
    old->setDestinationFramebuffer (this->m_app.getDestinationFramebuffer ());
    glBindTexture (GL_TEXTURE_2D, transition.texture);
    glGenerateMipmap (GL_TEXTURE_2D);
    glBindTexture (GL_TEXTURE_2D, 0);
    glBindFramebuffer (GL_FRAMEBUFFER, this->m_app.getDestinationFramebuffer ());

    if (effect == 23) {
	const auto shards
	    = glassShards (this->m_transitionRng, static_cast<float> (area.z) / static_cast<float> (area.w));
	transition.shardVertices = static_cast<GLsizei> (shards.size ());
	glGenVertexArrays (1, &transition.shards);
	glGenBuffers (1, &transition.shardBuffer);
	glBindVertexArray (transition.shards);
	glBindBuffer (GL_ARRAY_BUFFER, transition.shardBuffer);
	glBufferData (
	    GL_ARRAY_BUFFER, static_cast<GLsizeiptr> (shards.size () * sizeof (ShardVertex)), shards.data (),
	    GL_STATIC_DRAW
	);
	const auto attribute = [] (const GLuint location, const GLint components, const size_t offset) {
	    glEnableVertexAttribArray (location);
	    glVertexAttribPointer (
		location, components, GL_FLOAT, GL_FALSE, sizeof (ShardVertex), reinterpret_cast<void*> (offset)
	    );
	};
	attribute (0, 3, offsetof (ShardVertex, position));
	attribute (1, 2, offsetof (ShardVertex, texcoord));
	attribute (2, 3, offsetof (ShardVertex, center));
	attribute (3, 3, offsetof (ShardVertex, normal));
	glBindVertexArray (0);
	glBindBuffer (GL_ARRAY_BUFFER, 0);
    }
    this->m_transitions.insert_or_assign (screen, transition);
}

void RenderContext::armTransition (const std::string& screen) {
    if (const auto it = this->m_transitions.find (screen); it != this->m_transitions.end ()) {
	it->second.armed = true;
	it->second.armedAt = std::chrono::steady_clock::now ();
    }
}

void RenderContext::cancelTransition (const std::string& screen) {
    if (const auto it = this->m_transitions.find (screen); it != this->m_transitions.end ()) {
	destroyTransition (it->second);
	this->m_transitions.erase (it);
    }
}

std::map<std::string, int> RenderContext::runningTransitions () const {
    std::map<std::string, int> out;
    for (const auto& [screen, transition] : this->m_transitions) {
	out[screen] = transition.effect;
    }
    return out;
}

void RenderContext::drawTransition (const std::string& screen, const glm::ivec4& area, const bool vflip) {
    const auto it = this->m_transitions.find (screen);
    if (it == this->m_transitions.end () || !it->second.armed || this->m_transitionRenderer == nullptr) {
	return;
    }
    auto& transition = it->second;
    const auto now = std::chrono::steady_clock::now ();
    if (transition.waiting) {
	// the old picture stays until the new wallpaper is ready, or for at most a few seconds
	const auto wallpaper = this->wallpaperFor (screen);
	const double waited = std::chrono::duration<double> (now - transition.armedAt).count ();
	if (wallpaper == nullptr || wallpaper->readyForTransition (waited)) {
	    transition.waiting = false;
	    transition.startedAt = now;
	}
    }
    const float elapsed = std::chrono::duration<float, std::milli> (now - transition.startedAt).count ();
    const float progress = transition.waiting ? 0.0f
	: transition.durationMs > 0.0f        ? elapsed / transition.durationMs
					      : 1.0f;
    if (!transition.waiting && (transition.effect == -2 || progress >= 1.0f)) {
	this->cancelTransition (screen);
	return;
    }

    glBindFramebuffer (GL_FRAMEBUFFER, this->m_app.getDestinationFramebuffer ());
    glViewport (area.x, area.y, area.z, area.w);
    TransitionRenderer::Frame frame;
    frame.texture = transition.texture;
    frame.size = { area.z, area.w };
    frame.progress = progress;
    frame.hash = transition.hash;
    frame.hash2 = transition.hash2;
    frame.shards = transition.shards;
    frame.shardVertices = transition.shardVertices;
    frame.flip = vflip;
    // "hold" shows the old picture as it is: the fade at its start
    this->m_transitionRenderer->draw (transition.effect == -2 ? 0 : transition.effect, frame);
}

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

std::shared_ptr<const TextureProvider>
RenderContext::resolveUserFile (const std::filesystem::path& file, const float aspect) const {
    return this->m_textureCache->resolveFile (file, aspect);
}

std::shared_ptr<const TextureProvider> RenderContext::resolveTexture (const std::string& name) const {
    return this->m_textureCache->resolve (name);
}

const std::map<std::string, std::shared_ptr<CWallpaper>>& RenderContext::getWallpapers () const {
    return this->m_wallpapers;
}

Media::MediaSource& RenderContext::getMediaSource () const { return this->m_mediaSource; }

} // namespace WallpaperEngine::Render
