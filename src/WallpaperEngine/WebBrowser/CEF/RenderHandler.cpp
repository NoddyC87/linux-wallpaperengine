#include "RenderHandler.h"
#include "WallpaperEngine/Logging/Log.h"
#include <cstdlib>

using namespace WallpaperEngine::WebBrowser::CEF;

RenderHandler::RenderHandler (WallpaperEngine::Render::Wallpapers::CWeb* webdata) : m_webdata (webdata) { }

// Required by CEF
void RenderHandler::GetViewRect (CefRefPtr<CefBrowser> browser, CefRect& rect) {
    rect = CefRect (0, 0, this->m_webdata->getViewWidth (), this->m_webdata->getViewHeight ());
}

// "Half resolution": the page is laid out at the full size and drawn with half the pixels
bool RenderHandler::GetScreenInfo (CefRefPtr<CefBrowser> browser, CefScreenInfo& screen_info) {
    if (!this->m_webdata->getContext ().getApp ().getContext ().settings.render.halfTextureResolution) {
	return false;
    }
    screen_info.device_scale_factor = 0.5f;
    screen_info.rect = CefRect (0, 0, this->m_webdata->getViewWidth (), this->m_webdata->getViewHeight ());
    screen_info.available_rect = screen_info.rect;
    return true;
}

// Will be executed in CEF message loop
void RenderHandler::OnPaint (
    CefRefPtr<CefBrowser> browser, PaintElementType type, const RectList& dirtyRects, const void* buffer,
    const int width, const int height
) {
    if (std::getenv ("LWE_DEBUG_WEB") != nullptr) {
	static int paints = 0;
	if (paints++ < 5) {
	    const auto* px = static_cast<const unsigned char*> (buffer);
	    unsigned long sum = 0;
	    for (int i = 0; i < width * height * 4; i += 4 * 97) {
		sum += px[i] + px[i + 1] + px[i + 2] + px[i + 3];
	    }
	    sLog.out (
		"OnPaint ", paints, ": ", width, "x", height, " type=", static_cast<int> (type),
		" texture=", this->texture (), " sample-sum=", sum
	    );
	}
    }
    glActiveTexture (GL_TEXTURE0);
    glBindTexture (GL_TEXTURE_2D, this->texture ());
    glTexImage2D (GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_BGRA_EXT, GL_UNSIGNED_BYTE, buffer);
    glBindTexture (GL_TEXTURE_2D, 0);
}

int RenderHandler::getWidth () const { return this->m_webdata->getWidth (); }

int RenderHandler::getHeight () const { return this->m_webdata->getHeight (); }

// Must be the color texture attached to the wallpaper FBO — not the FBO name
// itself. Binding the FBO id as GL_TEXTURE_2D leaves the wallpaper black.
GLuint RenderHandler::texture () const { return this->m_webdata->getWallpaperTexture (); }