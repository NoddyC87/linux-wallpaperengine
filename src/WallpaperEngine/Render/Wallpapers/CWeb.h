#pragma once

#include <filesystem>
#include <map>

// Matrices manipulation for OpenGL
#include <glm/ext.hpp>
#include <glm/glm.hpp>

#include <algorithm>
#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "WallpaperEngine/Audio/AudioStream.h"
#include "WallpaperEngine/Render/CWallpaper.h"
#include "WallpaperEngine/WebBrowser/CEF/BrowserClient.h"
#include "WallpaperEngine/WebBrowser/CEF/RenderHandler.h"

#include "WallpaperEngine/Data/Model/Wallpaper.h"

namespace WallpaperEngine::WebBrowser::CEF {
class RenderHandler;
}

namespace WallpaperEngine::Render::Wallpapers {
class CWeb : public CWallpaper {
public:
    CWeb (
	const Wallpaper& wallpaper, RenderContext& context, AudioContext& audioContext,
	WallpaperEngine::WebBrowser::WebBrowserContext& browserContext,
	const WallpaperState::TextureUVsScaling& scalingMode, const uint32_t& clampMode
    );
    ~CWeb () override;
    [[nodiscard]] int getWidth () const override { return this->m_width; }

    [[nodiscard]] int getHeight () const override { return this->m_height; }

    void setSize (int width, int height);
    [[nodiscard]] int getViewWidth () const { return this->m_viewWidth; }
    [[nodiscard]] int getViewHeight () const { return this->m_viewHeight; }

    /** Pause the page like Wallpaper Engine: wallpaperPropertyListener.setPaused and hidden */
    void setPause (bool newState) override;
    /** Wallpaper Engine gives a web page half a second before a transition starts */
    [[nodiscard]] bool readyForTransition (double waited) const override { return waited >= 0.5; }
    /**
     * Hand the page a changed setting (wallpaperPropertyListener.applyUserProperties) without
     * reloading it. Returns false when the page isn't ready yet.
     */
    bool applyUserProperty (const std::string& name);

protected:
    void renderFrame (const glm::ivec4& viewport) override;
    void updateMouse (const glm::ivec4& viewport);
    const Web& getWeb () const { return *this->getWallpaperData ().as<Web> (); }

    friend class CWallpaper;

private:
    WallpaperEngine::WebBrowser::WebBrowserContext& m_browserContext;
    CefRefPtr<CefBrowser> m_browser = nullptr;
    /** This wallpaper's host on the wp: scheme (see WPSchemeHandlerFactory) */
    std::string m_host;
    CefRefPtr<WallpaperEngine::WebBrowser::CEF::BrowserClient> m_client = nullptr;
    WallpaperEngine::WebBrowser::CEF::RenderHandler* m_renderHandler = nullptr;

    int m_width = 16;
    int m_height = 17;
    /** The size the page is laid out at: the screen's. The texture has half of it at half resolution */
    int m_viewWidth = 16;
    int m_viewHeight = 17;

    WallpaperEngine::Input::MouseClickStatus m_leftClick = Input::Released;
    WallpaperEngine::Input::MouseClickStatus m_rightClick = Input::Released;

    glm::vec2 m_mousePosition = {};
    glm::vec2 m_mousePositionLast = {};

    // Wallpaper Engine page API
    void runJavaScript (const std::string& code) const;
    void sendUserProperties (const std::vector<std::string>& names) const;
    void sendMedia (bool properties, bool thumbnail);
    void pushAudio ();
    /** Tells the page which files the user's folders hold, and what changed in them */
    void sendFolders ();
    /** Property name to the files its folder held when last looked at */
    std::map<std::string, std::map<std::string, std::filesystem::file_time_type>> m_folders;
    std::chrono::steady_clock::time_point m_lastFolders = {};
    bool m_audioMuted = false;
    bool m_loaded = false;
    bool m_mediaDirty = true;
    bool m_artDirty = true;
    std::chrono::steady_clock::time_point m_lastAudio = {};
    std::chrono::steady_clock::time_point m_lastTimeline = {};
    std::function<void ()> m_removeMetadataListener = nullptr;
    std::function<void ()> m_removeArtListener = nullptr;
};
}
