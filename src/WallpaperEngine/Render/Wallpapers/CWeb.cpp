// This code is a modification of the original projects that can be found at
// https://github.com/if1live/cef-gl-example
// https://github.com/andmcgregor/cefgui
#include "CWeb.h"
#include "WallpaperEngine/WebBrowser/CEF/WPSchemeHandlerFactory.h"

#include "WallpaperEngine/Application/WallpaperApplication.h"
#include "WallpaperEngine/Audio/AudioContext.h"
#include "WallpaperEngine/Data/Model/Project.h"
#include "WallpaperEngine/Data/Model/Property.h"
#include "WallpaperEngine/Data/Model/Wallpaper.h"
#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/Media/MediaSource.h"
#include "WallpaperEngine/WebBrowser/UserDirectory.h"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <nlohmann/json.hpp>

using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::Render::Wallpapers;

using namespace WallpaperEngine::WebBrowser;
using namespace WallpaperEngine::WebBrowser::CEF;

CWeb::CWeb (
    const Wallpaper& wallpaper, RenderContext& context, AudioContext& audioContext, WebBrowserContext& browserContext,
    const WallpaperState::TextureUVsScaling& scalingMode, const uint32_t& clampMode
) : CWallpaper (wallpaper, context, audioContext, scalingMode, clampMode), m_browserContext (browserContext) {
    // setup framebuffers
    this->setupFramebuffers ();

    CefWindowInfo window_info;
    window_info.SetAsWindowless (0);

    this->m_renderHandler = new WebBrowser::CEF::RenderHandler (this);

    CefBrowserSettings browserSettings;
    // documentaion says that 60 fps is maximum value
    // follow --fps, with 60 as CEF's ceiling (std::max forced every web wallpaper to >= 60 fps)
    browserSettings.windowless_frame_rate = std::min (60, context.getApp ().getContext ().settings.render.maximumFPS);

    this->m_client = new WebBrowser::CEF::BrowserClient (m_renderHandler);
    // use the custom scheme for the wallpaper's files, on a host of this wallpaper's own: handlers
    // can be added while CEF runs (schemes cannot), so a web wallpaper opened in place loads too
    this->m_host = WPSchemeHandlerFactory::newHostName (this->getWeb ().project.workshopId);
    if (!CefRegisterSchemeHandlerFactory (
	    WPSchemeHandlerFactory::kScheme, this->m_host, new WPSchemeHandlerFactory (this->getWeb ().project)
	)) {
	sLog.error ("Could not register the web wallpaper's files handler for ", this->m_host);
    }
    // (a wallpaper that is a web address is opened as it is)
    const std::string& main = this->getWeb ().filename;
    const bool address = main.starts_with ("http://") || main.starts_with ("https://");
    const std::string htmlURL = address ? main
	: main.starts_with ("www.")     ? "https://" + main
					: WPSchemeHandlerFactory::baseUrl (this->m_host) + "/" + main;
    // Hand the page its settings (and media state) once it has loaded, like Wallpaper Engine
    this->m_client->onMainFrameLoaded = [this] () {
	this->m_loaded = true;
	std::vector<std::string> names;
	for (const auto& name : this->getWeb ().project.properties | std::views::keys) {
	    names.push_back (name);
	}
	this->sendUserProperties (names);
	nlohmann::json general = { { "fps", this->getContext ().getApp ().getContext ().settings.render.maximumFPS } };
	this->runJavaScript (
	    "var l = window.wallpaperPropertyListener; if (l && l.applyGeneralProperties) l.applyGeneralProperties("
	    + general.dump () + ");"
	);
	this->m_mediaDirty = true;
	this->m_artDirty = true;
	this->m_folders.clear ();
	this->m_lastFolders = {};
    };
    this->m_removeMetadataListener
	= this->getContext ().getMediaSource ().addMetadataListener ([this] (const Media::MediaSource::MediaInfo&) {
	      this->m_mediaDirty = true;
	  });
    this->m_removeArtListener
	= this->getContext ().getMediaSource ().addAlbumArtListener ([this] (const Media::MediaSource::MediaInfo&) {
	      this->m_artDirty = true;
	  });

    this->m_browser
	= CefBrowserHost::CreateBrowserSync (window_info, this->m_client, htmlURL, browserSettings, nullptr, nullptr);
}

void CWeb::runJavaScript (const std::string& code) const {
    if (this->m_browser == nullptr || !this->m_loaded) {
	return;
    }
    const CefRefPtr<CefFrame> frame = this->m_browser->GetMainFrame ();
    if (frame != nullptr) {
	// a page that throws must not break the next call
	frame->ExecuteJavaScript ("try {" + code + "} catch (e) { console.error(e); }", "lwe://wallpaper-api", 1);
    }
}

namespace {
// The value Wallpaper Engine hands the page for a property: colours as "r g b" (0-1), switches as
// booleans, sliders as numbers, everything else as its text.
nlohmann::json propertyValue (const WallpaperEngine::Data::Model::Property& property) {
    using namespace WallpaperEngine::Data::Model;
    if (dynamic_cast<const PropertyColor*> (&property) != nullptr) {
	const glm::vec4 c = property.getVec4 ();
	char buffer[64];
	snprintf (buffer, sizeof (buffer), "%.4g %.4g %.4g", c.r, c.g, c.b);
	return buffer;
    }
    if (dynamic_cast<const PropertyBoolean*> (&property) != nullptr) {
	return property.getBool ();
    }
    if (dynamic_cast<const PropertySlider*> (&property) != nullptr) {
	return property.getFloat ();
    }
    return property.getString ();
}

std::string base64 (const std::string& data) {
    static const char* alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve ((data.size () + 2) / 3 * 4);
    for (size_t i = 0; i < data.size (); i += 3) {
	const uint32_t n = (static_cast<uint8_t> (data[i]) << 16)
	    | (i + 1 < data.size () ? static_cast<uint8_t> (data[i + 1]) << 8 : 0)
	    | (i + 2 < data.size () ? static_cast<uint8_t> (data[i + 2]) : 0);
	out += alphabet[(n >> 18) & 63];
	out += alphabet[(n >> 12) & 63];
	out += i + 1 < data.size () ? alphabet[(n >> 6) & 63] : '=';
	out += i + 2 < data.size () ? alphabet[n & 63] : '=';
    }
    return out;
}
} // namespace

void CWeb::sendUserProperties (const std::vector<std::string>& names) const {
    nlohmann::json properties = nlohmann::json::object ();
    for (const auto& name : names) {
	const auto it = this->getWeb ().project.properties.find (name);
	if (it != this->getWeb ().project.properties.end ()) {
	    properties[name] = { { "value", propertyValue (*it->second) } };
	}
    }
    if (properties.empty ()) {
	return;
    }
    this->runJavaScript (
	"var l = window.wallpaperPropertyListener; if (l && l.applyUserProperties) l.applyUserProperties("
	+ properties.dump () + ");"
    );
}

bool CWeb::applyUserProperty (const std::string& name) {
    if (!this->m_loaded) {
	return false;
    }
    this->sendUserProperties ({ name });
    // a folder property pointed elsewhere is looked at on the next frame
    this->m_lastFolders = {};
    return true;
}

void CWeb::setPause (const bool newState) {
    CWallpaper::setPause (newState);
    if (!newState && this->m_browser != nullptr) {
	this->m_browser->GetHost ()->WasHidden (false);
    }
    // the page is told and everything it runs is held (timers, animation, media, audio contexts)
    this->runJavaScript (
	std::string ("window.__lwe && window.__lwe.setPaused(") + (newState ? "true" : "false") + ");"
    );
    if (newState && this->m_browser != nullptr) {
	// a hidden page also stops being drawn
	this->m_browser->GetHost ()->WasHidden (true);
    }
}

void CWeb::pushAudio () {
    if (!this->getWeb ().project.supportsAudioProcessing) {
	return;
    }
    // Wallpaper Engine calls audio listeners about 30 times a second with 128 values:
    // 64 bands for the left channel, then 64 for the right
    const auto now = std::chrono::steady_clock::now ();
    if (now - this->m_lastAudio < std::chrono::milliseconds (33)) {
	return;
    }
    this->m_lastAudio = now;
    const auto& recorder = this->getAudioContext ().getRecorder ();
    std::string values;
    values.reserve (128 * 6);
    char buffer[16];
    for (int i = 0; i < 128; i++) {
	// as Wallpaper Engine sends them: the bands before levelling and smoothing
	const float v = recorder.rawBands[i];
	snprintf (buffer, sizeof (buffer), i == 0 ? "%.3g" : ",%.3g", v);
	values += buffer;
    }
    this->runJavaScript ("if (window.__lwe && window.__lwe.hasAudio()) window.__lwe.audio([" + values + "]);");
}

void CWeb::sendFolders () {
    // Folders the user picked for "directory" properties that hand the page all their files: the
    // page hears what is there when it loads and what changes afterwards (looked at every two
    // seconds, and at once when the property is pointed elsewhere).
    const auto now = std::chrono::steady_clock::now ();
    if (now - this->m_lastFolders < std::chrono::seconds (2)) {
	return;
    }
    this->m_lastFolders = now;
    const std::string scheme = WPSchemeHandlerFactory::baseUrl (this->m_host);

    for (const auto& [name, property] : this->getWeb ().project.properties) {
	if (property == nullptr || !property->is<Data::Model::PropertyFile> ()) {
	    continue;
	}
	const auto* folder = property->as<Data::Model::PropertyFile> ();
	if (!folder->directory || folder->mode != "fetchall") {
	    continue;
	}
	// with the time each file was last written, so a changed file counts as new
	std::map<std::string, std::filesystem::file_time_type> found;
	for (const auto& file : userDirectoryFiles (folder->getString ())) {
	    std::error_code error;
	    found[file] = std::filesystem::last_write_time (std::filesystem::path (folder->getString ()) / file, error);
	}
	auto& known = this->m_folders[name];
	nlohmann::json added = nlohmann::json::array (), removed = nlohmann::json::array ();
	for (const auto& [file, written] : found) {
	    const auto before = known.find (file);
	    if (before == known.end () || before->second != written) {
		added.push_back (userFileUrl (scheme, name, file));
	    }
	}
	for (const auto& file : known | std::views::keys) {
	    if (!found.contains (file)) {
		removed.push_back (userFileUrl (scheme, name, file));
	    }
	}
	known = std::move (found);
	if (!added.empty () || !removed.empty ()) {
	    this->runJavaScript (
		"window.__lwe && window.__lwe.files(" + nlohmann::json (name).dump () + ", " + added.dump () + ", "
		+ removed.dump () + ");"
	    );
	}
    }
}

void CWeb::sendMedia (const bool properties, const bool thumbnail) {
    const auto& info = this->getContext ().getMediaSource ().getMediaInfo ();
    const auto media = [this] (const char* kind, const nlohmann::json& event) {
	this->runJavaScript (
	    std::string ("window.__lwe && window.__lwe.media('") + kind + "', " + event.dump () + ");"
	);
    };

    if (properties) {
	// the media source never sets `available`; a player with a track or a state counts
	const bool enabled
	    = info.available || !info.title.empty () || info.playbackState != Media::MediaSource::Stopped;
	media ("status", { { "enabled", enabled } });
	media (
	    "properties",
	    { { "title", info.title },
	      { "artist", info.artist },
	      { "subTitle", "" },
	      { "albumTitle", info.album },
	      { "albumArtist", info.artist },
	      { "genres", "" },
	      { "contentType", "music" } }
	);
	media ("playback", { { "state", static_cast<int> (info.playbackState) } });
    }

    if (thumbnail) {
	std::string image;
	if (info.url.has_value ()) {
	    const std::string& url = info.url.value ();
	    if (url.rfind ("file://", 0) == 0) {
		std::ifstream file (url.substr (7), std::ios::binary);
		const std::string data ((std::istreambuf_iterator<char> (file)), std::istreambuf_iterator<char> ());
		// album art is small; don't push megabytes through ExecuteJavaScript
		if (!data.empty () && data.size () < 4 * 1024 * 1024) {
		    const bool png = data.size () > 4 && data.compare (1, 3, "PNG") == 0;
		    image = std::string ("data:image/") + (png ? "png" : "jpeg") + ";base64," + base64 (data);
		}
	    } else {
		image = url;
	    }
	}
	media (
	    "thumbnail",
	    { { "thumbnail", image },
	      { "primaryColor", "#202020" },
	      { "secondaryColor", "#404040" },
	      { "tertiaryColor", "#606060" },
	      { "textColor", "#ffffff" },
	      { "highContrastColor", "#ffffff" } }
	);
    }
}

void CWeb::setSize (const int width, const int height) {
    this->m_viewWidth = width > 0 ? width : this->m_viewWidth;
    this->m_viewHeight = height > 0 ? height : this->m_viewHeight;

    // do not refresh the texture if any of the sizes are invalid
    if (this->m_viewWidth <= 0 || this->m_viewHeight <= 0) {
	return;
    }
    // "half resolution": the page keeps its size and is drawn with half the pixels
    const int divide = this->getContext ().getApp ().getContext ().settings.render.halfTextureResolution ? 2 : 1;
    this->m_width = std::max (1, this->m_viewWidth / divide);
    this->m_height = std::max (1, this->m_viewHeight / divide);

    // reconfigure the texture
    glBindTexture (GL_TEXTURE_2D, this->getWallpaperTexture ());
    glTexImage2D (
	GL_TEXTURE_2D, 0, GL_RGBA8, this->getWidth (), this->getHeight (), 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr
    );

    // Notify cef that it was resized(maybe it's not even needed)
    this->m_browser->GetHost ()->WasResized ();
}

void CWeb::renderFrame (const glm::ivec4& viewport) {
    // ensure the viewport matches the window size, and resize if needed
    if (viewport.z != this->m_viewWidth || viewport.w != this->m_viewHeight) {
	this->setSize (viewport.z, viewport.w);
    }

    // ensure the virtual mouse position is up to date
    this->updateMouse (viewport);
    // use the scene's framebuffer by default
    glBindFramebuffer (GL_FRAMEBUFFER, this->getWallpaperFramebuffer ());
    // ensure we render over the whole framebuffer
    glViewport (0, 0, this->getWidth (), this->getHeight ());

    // Cef processes all messages, including OnPaint, which renders frame
    // If there is no OnPaint in message loop, we will not update(render) frame
    //  This means some frames will not have OnPaint call in cef messageLoop
    //  Because of that glClear will result in flickering on higher fps
    //  Do not use glClear until some method to control rendering with cef is supported
    // We might actually try to use cef to execute javascript, and not using off-screen rendering at all
    // But for now let it be like this
    //  glClear (GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    CefDoMessageLoopWork ();

    // the page's sound follows the audio settings and gives way to other applications
    if (this->m_browser != nullptr) {
	const bool muted = !this->getContext ().getApp ().getContext ().settings.audio.enabled
	    || this->getContext ().getApp ().getContext ().state.audio.volume <= 0
	    || this->getAudioContext ().getDriver ().getAudioDetector ().anythingPlaying ();
	if (muted != this->m_audioMuted) {
	    this->m_audioMuted = muted;
	    this->m_browser->GetHost ()->SetAudioMuted (muted);
	}
    }

    if (this->m_loaded) {
	this->pushAudio ();
	this->sendFolders ();
	if (this->m_mediaDirty || this->m_artDirty) {
	    this->sendMedia (this->m_mediaDirty, this->m_artDirty);
	    this->m_mediaDirty = this->m_artDirty = false;
	}
	// the timeline moves on its own: once a second
	const auto now = std::chrono::steady_clock::now ();
	if (now - this->m_lastTimeline > std::chrono::seconds (1)) {
	    this->m_lastTimeline = now;
	    const auto& info = this->getContext ().getMediaSource ().getMediaInfo ();
	    // MPRIS reports microseconds; pages expect seconds
	    nlohmann::json event = { { "position", info.position / 1e6 }, { "duration", info.duration / 1e6 } };
	    this->runJavaScript ("window.__lwe && window.__lwe.media('timeline', " + event.dump () + ");");
	}
    }
}

void CWeb::updateMouse (const glm::ivec4& viewport) {
    // update virtual mouse position first
    auto& input = this->getContext ().getInputContext ().getMouseInput ();

    const glm::dvec2 position = input.position ();
    const auto leftClick = input.leftClick ();
    const auto rightClick = input.rightClick ();

    CefMouseEvent evt;
    // Set mouse current position. Maybe clamps are not needed
    evt.x = std::clamp (static_cast<int> (position.x - viewport.x), 0, viewport.z);
    // Convert from OpenGL coordinates (Y=0 at bottom) to CEF coordinates (Y=0 at top)
    evt.y = viewport.w - std::clamp (static_cast<int> (position.y - viewport.y), 0, viewport.w);
    // Send mouse position to cef
    this->m_browser->GetHost ()->SendMouseMoveEvent (evt, false);

    // TODO: ANY OTHER MOUSE EVENTS TO SEND?
    if (leftClick != this->m_leftClick) {
	this->m_browser->GetHost ()->SendMouseClickEvent (
	    evt, CefBrowserHost::MouseButtonType::MBT_LEFT,
	    leftClick == WallpaperEngine::Input::MouseClickStatus::Released, 1
	);
    }

    if (rightClick != this->m_rightClick) {
	this->m_browser->GetHost ()->SendMouseClickEvent (
	    evt, CefBrowserHost::MouseButtonType::MBT_RIGHT,
	    rightClick == WallpaperEngine::Input::MouseClickStatus::Released, 1
	);
    }

    if (const glm::dvec2 scroll = input.takeScroll (); scroll.x != 0.0 || scroll.y != 0.0) {
	// one notch is 120 units to a page
	this->m_browser->GetHost ()->SendMouseWheelEvent (
	    evt, static_cast<int> (std::lround (-scroll.x * 120.0)), static_cast<int> (std::lround (scroll.y * 120.0))
	);
    }

    this->m_leftClick = leftClick;
    this->m_rightClick = rightClick;
}

CWeb::~CWeb () {
    if (this->m_removeMetadataListener) {
	this->m_removeMetadataListener ();
    }
    if (this->m_removeArtListener) {
	this->m_removeArtListener ();
    }
    this->m_client->onMainFrameLoaded = nullptr;
    CefDoMessageLoopWork ();
    this->m_browser->GetHost ()->CloseBrowser (true);
    // the handler refers to this wallpaper's project, which goes with it
    CefRegisterSchemeHandlerFactory (WPSchemeHandlerFactory::kScheme, this->m_host, nullptr);
    // m_renderHandler is ref-counted and still owned by the BrowserClient's CefRefPtr;
    // deleting it here made CefShutdown () release freed memory ("pure virtual method called").
}
