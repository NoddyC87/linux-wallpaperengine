#pragma once

#include "include/cef_client.h"
#include "include/cef_load_handler.h"

#include <functional>

namespace WallpaperEngine::WebBrowser::CEF {
// *************************************************************************
//! \brief Provide access to browser-instance-specific callbacks. A single
//! CefClient instance can be shared among any number of browsers.
// *************************************************************************
class BrowserClient : public CefClient, public CefLoadHandler {
public:
    explicit BrowserClient (CefRefPtr<CefRenderHandler> ptr);

    [[nodiscard]] CefRefPtr<CefRenderHandler> GetRenderHandler () override;
    [[nodiscard]] CefRefPtr<CefLoadHandler> GetLoadHandler () override { return this; }

    void OnLoadEnd (CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame, int httpStatusCode) override;

    CefRefPtr<CefRenderHandler> m_renderHandler = nullptr;
    /** Called when the main frame finished loading (the page can take its settings then) */
    std::function<void ()> onMainFrameLoaded = nullptr;

    IMPLEMENT_REFCOUNTING (BrowserClient);
};
} // namespace WallpaperEngine::WebBrowser::CEF
