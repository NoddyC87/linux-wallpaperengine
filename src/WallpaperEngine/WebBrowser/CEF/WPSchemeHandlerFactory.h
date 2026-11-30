#pragma once

#include "include/cef_scheme.h"
#include <string>

namespace WallpaperEngine::Data::Model {
struct Project;
}

namespace WallpaperEngine::WebBrowser::CEF {
using namespace WallpaperEngine::Data::Model;

/**
 * Simple factory that creates a scheme handler for wp when requested by Cef
 */
class WPSchemeHandlerFactory : public CefSchemeHandlerFactory {
public:
    explicit WPSchemeHandlerFactory (const Project& project);

    CefRefPtr<CefResourceHandler> Create (
	CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame, const CefString& scheme_name,
	CefRefPtr<CefRequest> request
    ) override;

    /**
     * Every web wallpaper's files are served under one custom scheme, registered when CEF starts
     * (custom schemes can only be registered then). Each opened wallpaper gets its own host on it,
     * whose handler is registered while it is open, so a wallpaper opened in place loads too.
     */
    static constexpr const char* kScheme = "wp";
    /** A new host name for an opened wallpaper ("w" + workshop id + a counter; unique per process) */
    static std::string newHostName (const std::string& workshopId);
    /** "wp://<host>": the page's origin; the wallpaper's files are paths under it */
    static std::string baseUrl (const std::string& host);

private:
    const Project& m_project;

    IMPLEMENT_REFCOUNTING (WPSchemeHandlerFactory);
    DISALLOW_COPY_AND_ASSIGN (WPSchemeHandlerFactory);
};
} // namespace WallpaperEngine::WebBrowser::CEF