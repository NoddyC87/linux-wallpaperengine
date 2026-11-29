#pragma once

#include <glm/vec4.hpp>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "TextureCache.h"
#include "WallpaperEngine/Application/WallpaperApplication.h"
#include "WallpaperEngine/Input/InputContext.h"
#include "WallpaperEngine/Input/MouseInput.h"
#include "WallpaperEngine/Render/Drivers/Output/Output.h"
#include "WallpaperEngine/Render/Drivers/Output/OutputViewport.h"
#include "WallpaperEngine/Render/Drivers/VideoDriver.h"

namespace WallpaperEngine {
namespace Application {
    class WallpaperApplication;
}
namespace Media {
    class MediaSource;
}

namespace Render {
    namespace Drivers {
	class VideoDriver;

	namespace Output {
	    class Output;
	    class OutputViewport;
	} // namespace Output
    } // namespace Drivers

    class CWallpaper;
    class TextureCache;

    class RenderContext {
    public:
	RenderContext (Drivers::VideoDriver& driver, WallpaperApplication& app, Media::MediaSource& mediaSource);

	void render (Drivers::Output::OutputViewport* viewport);
	void setWallpaper (const std::string& display, std::shared_ptr<CWallpaper> wallpaper);
	/** Leaves the display without a wallpaper (it is cleared to black) */
	void removeWallpaper (const std::string& display);
	/** Call before building a different wallpaper: texture names repeat between wallpapers */
	void purgeTextureCache () const;
	void setPause (bool newState) const;
	/**
	 * Screens to hold on their last frame (a playback rule paused them). Wallpapers shown only on
	 * held screens are paused too.
	 *
	 * @return Held screens that are let go and must be drawn once to start their frames again
	 */
	std::vector<std::string> setHeldScreens (const std::set<std::string>& screens);
	/**
	 * How screens show wallpapers besides their own.
	 *
	 * @param aliases Screen -> the screen whose wallpaper it shows (duplicate layout)
	 * @param splits Screen -> its parts and their shares of it (see ScreenLayout::splitScreen)
	 * @param mirrored Screens (or parts) that show the wallpaper mirrored
	 */
	void setLayout (
	    std::map<std::string, std::string> aliases, std::map<std::string, std::map<std::string, glm::vec4>> splits,
	    std::set<std::string> mirrored
	);
	/** @return The wallpaper a screen or part shows: its own, or its duplicate source's */
	[[nodiscard]] std::shared_ptr<CWallpaper> wallpaperFor (const std::string& screen) const;
	[[nodiscard]] Input::InputContext& getInputContext () const;
	[[nodiscard]] const WallpaperApplication& getApp () const;
	[[nodiscard]] const Drivers::VideoDriver& getDriver () const;
	[[nodiscard]] const Drivers::Output::Output& getOutput () const;
	[[nodiscard]] std::shared_ptr<const TextureProvider> resolveTexture (const std::string& name) const;
	[[nodiscard]] const std::map<std::string, std::shared_ptr<CWallpaper>>& getWallpapers () const;
	[[nodiscard]] Media::MediaSource& getMediaSource () const;

    private:
	/** Video driver in use */
	Drivers::VideoDriver& m_driver;
	/** Maps screen -> wallpaper list */
	std::map<std::string, std::shared_ptr<CWallpaper>> m_wallpapers = {};
	std::map<std::string, std::string> m_aliases = {};
	std::map<std::string, std::map<std::string, glm::vec4>> m_splits = {};
	std::set<std::string> m_mirroredScreens = {};
	/** Screens held on their last frame */
	std::set<std::string> m_heldScreens = {};
	/** Held screens that skipped a frame: no frame is coming for them until they are drawn */
	std::set<std::string> m_stalledScreens = {};
	/** @return Whether every screen showing this wallpaper is held */
	[[nodiscard]] bool isHeld (const CWallpaper* wallpaper) const;
	/** App that holds the render context */
	WallpaperApplication& m_app;
	/** Source for the media playback information */
	Media::MediaSource& m_mediaSource;
	/** Texture cache for the render */
	std::unique_ptr<TextureCache> m_textureCache = nullptr;
    };
} // namespace Render
} // namespace WallpaperEngine
