#include "WPSchemeHandlerFactory.h"
#include "WPSchemeHandler.h"
#include "WallpaperEngine/WebBrowser/WebBrowserContext.h"
#include "include/wrapper/cef_helpers.h"
#include <cctype>

using namespace WallpaperEngine::WebBrowser::CEF;

WPSchemeHandlerFactory::WPSchemeHandlerFactory (const Project& project) : m_project (project) { }

CefRefPtr<CefResourceHandler> WPSchemeHandlerFactory::Create (
    CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame, const CefString& scheme_name,
    CefRefPtr<CefRequest> request
) {
    CEF_REQUIRE_IO_THREAD ();
    return new WPSchemeHandler (this->m_project);
}

std::string WPSchemeHandlerFactory::newHostName (const std::string& workshopId) {
    static int counter = 0;
    // a host is letters, digits and '-' (local wallpapers have negative ids)
    std::string host = "w";
    for (const char c : workshopId) {
	host += std::isalnum (static_cast<unsigned char> (c)) ? static_cast<char> (std::tolower (c)) : 'n';
    }
    return host + "-" + std::to_string (++counter);
}

std::string WPSchemeHandlerFactory::baseUrl (const std::string& host) { return std::string (kScheme) + "://" + host; }