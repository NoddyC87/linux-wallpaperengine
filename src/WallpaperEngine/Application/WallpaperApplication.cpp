#include "WallpaperApplication.h"
#include "Capabilities.h"
#include "Determinism.h"
#include "EngineProperties.h"
#include "PlaybackRules.h"
#include "SystemState.h"
#include "WallpaperEngine/Audio/Drivers/Recorders/PlaybackRecorder.h"
#include "WallpaperEngine/Data/Model/KeyframeAnimation.h"
#include "WallpaperEngine/Data/Utils/LenientJson.h"
#include "WallpaperEngine/Data/Utils/ScopeGuard.h"
#include "WallpaperEngine/Render/Shaders/GLSLContext.h"
#include "WallpaperEngine/Render/Shaders/Shader.h"
#include "WallpaperEngine/Render/Wallpapers/CWeb.h"
#include "WallpaperEngine/Scripting/SceneBindings.h"

#include "Steam/FileSystem/FileSystem.h"
#include "WallpaperEngine/Application/ApplicationState.h"
#include "WallpaperEngine/Assets/AssetLoadException.h"
#include "WallpaperEngine/Audio/Drivers/Detectors/PulseAudioPlayingDetector.h"
#include "WallpaperEngine/FileSystem/Container.h"
#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/Render/Drivers/VideoFactories.h"
#include "WallpaperEngine/Render/RenderContext.h"
#include "WallpaperEngine/Render/ScreenLayout.h"

#include "WallpaperEngine/Data/Dumpers/StringPrinter.h"
#include "WallpaperEngine/Data/Parsers/ProjectParser.h"

#include "WallpaperEngine/Data/Model/Property.h"
#include "WallpaperEngine/Data/Model/Wallpaper.h"
#include "WallpaperEngine/Debugging/CallStack.h"
#include "WallpaperEngine/FileSystem/Adapters/MediaCover.h"
#include "WallpaperEngine/Media/DBusMediaSource.h"

#if DEMOMODE
#include "recording.h"
#endif /* DEMOMODE */

#include <algorithm>
#include <climits>
#include <fstream>
#include <numeric>
#include <sstream>
#include <unistd.h>
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>
#include <thread>

// microseconds between checks while paused
#define FULLSCREEN_CHECK_WAIT_TIME 50000

/** How long to wait for video wallpapers to produce their first frame before capturing anyway */
constexpr auto SCREENSHOT_READY_TIMEOUT = std::chrono::seconds (3);

float g_Time;
float g_TimeLast;
float g_Daytime;

using namespace WallpaperEngine::Assets;
using namespace WallpaperEngine::Application;
using namespace WallpaperEngine::Data::Model;
using namespace WallpaperEngine::FileSystem;

void CustomGLDebugCallback (
    GLenum source, GLenum type, GLuint id, GLenum severity, GLsizei length, const GLchar* message, const void* userParam
) {
    if (severity != GL_DEBUG_SEVERITY_HIGH) {
	return;
    }

    sLog.error ("OpenGL error: ", message, ", type: ", type, ", id: ", id);

    std::vector<WallpaperEngine::Debugging::CallStack::CallInfo> callInfo;

    WallpaperEngine::Debugging::CallStack::GetCalls (callInfo);

    for (std::vector<WallpaperEngine::Debugging::CallStack::CallInfo>::size_type i = 0; i < callInfo.size (); ++i) {
	fprintf (
	    stderr, "[%3lu] %15lu: %s in %s\n", callInfo.size () - i, callInfo[i].offset, callInfo[i].function.c_str (),
	    callInfo[i].module.c_str ()
	);
    }
}

WallpaperApplication::WallpaperApplication (ApplicationContext& context) : m_context (context) {
    this->initializeSubsystems ();
    this->initializePlaylists ();
    this->loadBackgrounds ();
    this->setupProperties ();
    this->setupBrowser ();
}

void WallpaperApplication::initializeSubsystems () {
    // initialize player dbus (update every 2 seconds)
    m_mediaSource = std::make_unique<WallpaperEngine::Media::DBusMediaSource> (std::chrono::milliseconds (2000));
    m_mediaSource->setBlocklist (this->m_context.settings.general.mediaBlocklist);
    m_mediaSource->setEnabled (this->m_context.settings.general.mediaIntegration);
}

AssetLocatorUniquePtr
WallpaperApplication::setupAssetLocator (const std::string& bg, const std::map<std::string, JSON>& extraFiles) const {
    auto container = std::make_unique<Container> ();

    const std::filesystem::path path = bg;

    container->registerAdapterFactory (std::make_unique<MediaCoverFactory> (*this->m_mediaSource));
    container->mount ("$mediaThumbnail", "$mediaThumbnail");
    container->mount (path, "/");

    try {
	container->mount (path / "scene.pkg", "/");
    } catch (std::runtime_error&) { }

    try {
	container->mount (path / "gifscene.pkg", "/");
    } catch (std::runtime_error&) { }

    try {
	container->mount (this->m_context.settings.general.assets, "/");
    } catch (std::runtime_error&) {
	sLog.exception ("Cannot find a valid assets folder, resolved to ", this->m_context.settings.general.assets);
    }

    // Wallpapers carry their own copy of the effects they use. One that names a stock effect
    // without carrying it (hand-made wallpapers, the test gallery) still finds the effect's
    // materials and shaders in the effect's folder of the install; these come last.
    {
	std::error_code ignored;
	std::vector<std::filesystem::path> effects;
	for (std::filesystem::directory_iterator it (this->m_context.settings.general.assets / "effects", ignored), end;
	     !ignored && it != end; it.increment (ignored)) {
	    if (it->is_directory ()) {
		effects.push_back (it->path ());
	    }
	}
	std::ranges::sort (effects);
	for (const auto& effect : effects) {
	    try {
		container->mount (effect, "/");
	    } catch (std::runtime_error&) { }
	}
    }

    // mount the current directory as root
    try {
	container->mount (std::filesystem::current_path (), "/");
    } catch (std::runtime_error&) { }

    auto& vfs = container->getVFS ();

    for (const auto& [name, contents] : extraFiles) {
	vfs.add (name, contents);
    }

    //
    // Had to get a little creative with the effects to achieve the same bloom effect without any custom code
    // these virtual files are loaded by an image in the scene that takes current _rt_FullFrameBuffer and
    // applies the bloom effect to render it out to the screen
    //

    // add the effect file for screen bloom

    // add some model for the image element even if it's going to waste rendering cycles
    vfs.add (
	"effects/wpenginelinux/bloomeffect.json",
	{ { "name", "camerabloom_wpengine_linux" },
	  { "group", "wpengine_linux_camera" },
	  { "dependencies", JSON::array () },
	  {
	      "passes",
	      JSON::array (
		  { { { "material", "materials/util/downsample_quarter_bloom.json" },
		      { "target", "_rt_4FrameBuffer" },
		      { "bind", JSON::array ({ { { "name", "_rt_FullFrameBuffer" }, { "index", 0 } } }) } },
		    { { "material", "materials/util/downsample_eighth_blur_v.json" },
		      { "target", "_rt_8FrameBuffer" },
		      { "bind", JSON::array ({ { { "name", "_rt_4FrameBuffer" }, { "index", 0 } } }) } },
		    { { "material", "materials/util/blur_h_bloom.json" },
		      { "target", "_rt_Bloom" },
		      { "bind", JSON::array ({ { { "name", "_rt_8FrameBuffer" }, { "index", 0 } } }) } },
		    { { "material", "materials/util/combine.json" },
		      { "target", "_rt_FullFrameBuffer" },
		      { "bind",
			JSON::array (
			    { { { "name", "_rt_imageLayerComposite_-1_a" }, { "index", 0 } },
			      { { "name", "_rt_Bloom" }, { "index", 1 } } }
			) } } }
	      ),
	  } }
    );

    vfs.add ("models/wpenginelinux.json", { { "material", "materials/wpenginelinux.json" } });

    vfs.add (
	"materials/wpenginelinux.json",
	{ { "passes",
	    JSON::array (
		{ { { "blending", "normal" },
		    { "cullmode", "nocull" },
		    { "depthtest", "disabled" },
		    { "depthwrite", "disabled" },
		    { "shader", "genericimage2" },
		    { "textures", JSON::array ({ "_rt_FullFrameBuffer" }) } } }
	    ) } }
    );

    vfs.add (
	"shaders/commands/copy.frag",
	"uniform sampler2D g_Texture0;\n"
	"in vec2 v_TexCoord;\n"
	"void main () {\n"
	"out_FragColor = texture (g_Texture0, v_TexCoord);\n"
	"}"
    );
    vfs.add (
	"shaders/commands/copy.vert",
	"in vec3 a_Position;\n"
	"in vec2 a_TexCoord;\n"
	"out vec2 v_TexCoord;\n"
	"void main () {\n"
	"gl_Position = vec4 (a_Position, 1.0);\n"
	"v_TexCoord = a_TexCoord;\n"
	"}"
    );

    return std::make_unique<AssetLocator> (std::move (container));
}

void WallpaperApplication::loadBackgrounds () {
    if (this->m_context.settings.render.mode == ApplicationContext::NORMAL_WINDOW
	|| this->m_context.settings.render.mode == ApplicationContext::EXPLICIT_WINDOW) {
	// a playlist has put its first choice here
	const auto path = this->m_context.settings.general.defaultBackground;

	this->m_backgrounds["default"] = this->loadBackground (path);
	return;
    }

    for (const auto& [screen, path] : this->m_context.settings.general.screenBackgrounds) {
	// skip span group synthetic keys here, they're handled below
	if (screen.rfind ("span:", 0) == 0) {
	    continue;
	}
	// screens with no path should use the default
	if (path.empty ()) {
	    this->m_backgrounds[screen] = this->loadBackground (this->m_context.settings.general.defaultBackground);
	} else {
	    this->m_backgrounds[screen] = this->loadBackground (path);
	}
    }

    // Load one background per span group
    for (const auto& spanGroup : this->m_context.settings.general.spanGroups) {
	if (spanGroup.screens.empty ()) {
	    continue;
	}

	std::filesystem::path bgPath = spanGroup.background;
	if (bgPath.empty ()) {
	    bgPath = this->m_context.settings.general.defaultBackground;
	}

	// use the first screen's name as the group key for the loaded project
	const std::string groupKey = "span:" + spanGroup.screens.front ();
	this->m_backgrounds[groupKey] = this->loadBackground (bgPath);
    }
}

ProjectUniquePtr WallpaperApplication::loadBackground (const std::string& bg) {
    using WallpaperEngine::Data::Parsers::ProjectParser;

    std::filesystem::path directory = bg;
    JSON json;
    AssetLocatorUniquePtr container;

    const auto isAddress = [] (const std::string& text) {
	return text.starts_with ("http://") || text.starts_with ("https://") || text.starts_with ("www.");
    };
    if (isAddress (bg)) {
	// a web address: the project is just that page; it has no files of its own
	json = { { "file", bg }, { "title", bg }, { "workshopid", "address" } };
	directory = this->m_context.settings.general.assets;
	container = this->setupAssetLocator (directory.string ());
    } else if (std::filesystem::is_regular_file (directory)) {
	// a bare file (a picture, a GIF, a video...): the project is just that file
	json = { { "file", directory.filename ().string () }, { "title", directory.stem ().string () } };
	directory = directory.parent_path ();
	container = this->setupAssetLocator (directory.string ());
    } else {
	container = this->setupAssetLocator (bg);
	// project.json is read leniently by Wallpaper Engine: comments and trailing commas are allowed
	json = JSON::parse (Data::Utils::lenientJson (container->readString ("project.json")));
    }

    // A preset has no file of its own: it names the wallpaper it belongs to ("dependency", a
    // sibling folder) and carries values for that wallpaper's properties
    JSON presetValues;
    if (!json.contains ("file") && json.contains ("dependency") && json["dependency"].is_string ()) {
	const std::filesystem::path dependency = json["dependency"].get<std::string> ();
	presetValues = json.contains ("preset") ? json["preset"] : JSON::object ();
	directory = dependency.is_absolute () ? dependency : directory.parent_path () / dependency;
	if (!std::filesystem::is_directory (directory)) {
	    sLog.exception ("This is a preset for wallpaper ", dependency.string (), ", which is not installed");
	}
	container = this->setupAssetLocator (directory.string ());
	json = JSON::parse (Data::Utils::lenientJson (container->readString ("project.json")));
    }

    std::filesystem::path sourceImage;
    std::string sourceImageTexture;
    if (json.contains ("file") && json["file"].is_string ()) {
	const std::string file = json["file"].get<std::string> ();
	const auto kind = ProjectParser::classify (file);

	if (kind == ProjectParser::FileKind::Gif) {
	    // a GIF plays through the scene template shipped with Wallpaper Engine
	    const auto templateDirectory = this->m_context.settings.general.assets / "scenes" / "gifs";
	    if (!std::filesystem::is_regular_file (templateDirectory / "gifscene.json")) {
		sLog.exception ("GIF wallpapers need Wallpaper Engine's assets/scenes/gifs folder");
	    }
	    sourceImage = directory / file;
	    sourceImageTexture = "background";
	    container = this->setupAssetLocator (templateDirectory.string ());
	    json["file"] = "gifscene.json";
	} else if (kind == ProjectParser::FileKind::Image) {
	    // a picture is shown by a one-layer scene of its own size
	    sourceImage = directory / file;
	    sourceImageTexture = "picturewallpaper";
	    std::map<std::string, JSON> files;
	    files.emplace (
		"picturewallpaper/scene.json",
		JSON { { "camera", { { "center", "0 0 -1" }, { "eye", "0 0 0" }, { "up", "0 1 0" } } },
		       { "general",
			 { { "bloom", false },
			   { "clearcolor", "0 0 0" },
			   { "orthogonalprojection", { { "auto", true } } } } },
		       { "objects",
			 JSON::array (
			     { { { "id", 1 },
				 { "name", "picture" },
				 { "image", "models/picturewallpaper.json" },
				 { "origin", "0 0 0" },
				 { "scale", "1 1 1" },
				 { "angles", "0 0 0" } } }
			 ) } }
	    );
	    files.emplace (
		"models/picturewallpaper.json",
		JSON { { "material", "materials/picturewallpaper.json" }, { "nopadding", true }, { "autosize", true } }
	    );
	    files.emplace (
		"materials/picturewallpaper.json",
		JSON { { "passes",
			 JSON::array (
			     { { { "cullmode", "nocull" },
				 { "depthtest", "disabled" },
				 { "depthwrite", "disabled" },
				 { "shader", "genericimage" },
				 { "textures", JSON::array ({ "picturewallpaper" }) } } }
			 ) } }
	    );
	    files.emplace ("materials/picturewallpaper.tex-json", JSON { { "clampuvs", true } });
	    container = this->setupAssetLocator (directory.string (), files);
	    json["file"] = "picturewallpaper/scene.json";
	}
	if (!sourceImage.empty () && !std::filesystem::is_regular_file (sourceImage)) {
	    sLog.exception ("Cannot find ", sourceImage.string ());
	}
    }

    // when a background is loaded, reset the screenshot variables
    // this allows taking screenshots after a background changes
    // useful for playlists
    if (this->m_context.settings.screenshot.take) {
	const uint32_t baseFrame = this->m_videoDriver != nullptr ? this->m_videoDriver->getFrameCounter () : 0;

	this->m_nextFrameScreenshot = baseFrame + this->m_context.settings.screenshot.delay;
	// the delay is only the lower bound: video wallpapers need their first decoded frame too.
	// The readiness wait is bounded by a wall-clock deadline (started once the delay elapses),
	// so paused rendering or a broken stream can never block the capture forever.
	this->m_screenshotDeadline = {};
	this->m_screenshotReadyFrame = 0;
	this->m_screenShotTaken = false;
    }

    auto project = ProjectParser::parse (json, std::move (container));
    project->sourceImage = sourceImage;
    project->sourceImageTexture = sourceImageTexture;

    // a preset's values are the wallpaper's starting values; the user's own changes still win
    if (presetValues.is_object ()) {
	for (const auto& [name, value] : presetValues.items ()) {
	    const auto property = project->properties.find (name);
	    if (property == project->properties.end () || value.is_null ()) {
		continue;
	    }
	    try {
		property->second->update (
		    value.is_string () ? value.get<std::string> () : value.dump (), DynamicValue::UpdateSource::User
		);
	    } catch (const std::exception& e) {
		sLog.error ("Preset value for ", name, " ignored: ", e.what ());
	    }
	}
    }

    return project;
}

std::filesystem::path WallpaperApplication::playlistStatePath () const {
    if (!this->m_context.settings.general.playlistState.empty ()) {
	return this->m_context.settings.general.playlistState;
    }
    std::filesystem::path base;
    if (const char* state = std::getenv ("XDG_STATE_HOME"); state != nullptr && *state != '\0') {
	base = state;
    } else if (const char* home = std::getenv ("HOME"); home != nullptr && *home != '\0') {
	base = std::filesystem::path (home) / ".local" / "state";
    } else {
	return {};
    }
    return base / "linux-wallpaperengine" / "playlists.json";
}

void WallpaperApplication::readPlaylistState () {
    const auto path = this->playlistStatePath ();
    std::ifstream stream (path);
    if (path.empty () || !stream.is_open ()) {
	return;
    }
    try {
	const auto json = nlohmann::json::parse (stream);
	const auto savedAt = json.value ("savedAt", static_cast<int64_t> (0));
	// the time the program was closed counts towards the timers
	this->m_playlistDowntime = std::max<double> (0.0, static_cast<double> (std::time (nullptr) - savedAt));
	if (json.contains ("screens") && json["screens"].is_object ()) {
	    for (const auto& [screen, entry] : json["screens"].items ()) {
		if (auto state = Playlist::savedStateFromJson (entry)) {
		    this->m_savedPlaylists[screen] = std::move (*state);
		}
	    }
	}
    } catch (const std::exception& e) {
	// a broken file only loses the places
	sLog.error ("Ignoring the playlist state in ", path, ": ", e.what ());
    }
}

void WallpaperApplication::savePlaylistState () const {
    const auto path = this->playlistStatePath ();
    if (path.empty ()) {
	return;
    }
    // while an application rule's load plays, the user's own playlists are the ones to keep
    const auto& playlists = this->m_activeLoad ? this->m_playlistsBeforeLoad : this->m_playlists;
    nlohmann::json screens = nlohmann::json::object ();
    for (const auto& [screen, runner] : playlists) {
	screens[screen] = Playlist::toJson (runner.save ());
    }
    const nlohmann::json json
	= { { "version", 1 }, { "savedAt", static_cast<int64_t> (std::time (nullptr)) }, { "screens", screens } };
    try {
	std::filesystem::create_directories (path.parent_path ());
	const auto temporary = std::filesystem::path (path.string () + ".tmp");
	{
	    std::ofstream out (temporary, std::ios::trunc);
	    out << json.dump (1) << '\n';
	    if (!out) {
		throw std::runtime_error ("cannot write " + temporary.string ());
	    }
	}
	std::filesystem::rename (temporary, path);
    } catch (const std::exception& e) {
	sLog.error ("Cannot save the playlist state: ", e.what ());
    }
}

namespace {
bool playlistItemUsable (const std::string& file) {
    return file.rfind ("http://", 0) == 0 || file.rfind ("https://", 0) == 0 || std::filesystem::exists (file);
}

std::string playlistSource (const Playlist::Definition& definition) {
    nlohmann::json items = nlohmann::json::array ();
    for (const auto& item : definition.items) {
	items.push_back ({ item.file, item.preset, item.properties, item.daytimeEnd });
    }
    const auto& settings = definition.settings;
    return nlohmann::json {
	{ "name", definition.name },
	{ "items", items },
	{ "settings",
	  { static_cast<int> (settings.mode), settings.delayMinutes, settings.sorted, settings.videoSequence,
	    settings.updateOnPause, settings.beginFirst, settings.playIntro, settings.transition.id,
	    settings.transition.timeMs, settings.transition.pool } }
    }.dump ();
}
} // namespace

void WallpaperApplication::initializePlaylists () {
    auto& general = this->m_context.settings.general;
    std::map<std::string, Playlist::Definition> playlists = general.screenPlaylists;
    if (general.defaultPlaylist.has_value ()
	&& (this->m_context.settings.render.mode == ApplicationContext::NORMAL_WINDOW
	    || this->m_context.settings.render.mode == ApplicationContext::EXPLICIT_WINDOW)) {
	playlists.insert_or_assign ("default", *general.defaultPlaylist);
    }
    if (playlists.empty ()) {
	return;
    }

    this->readPlaylistState ();
    std::random_device seed;
    for (const auto& [screen, definition] : playlists) {
	const auto saved = this->m_savedPlaylists.find (screen);
	auto [it, _] = this->m_playlists.insert_or_assign (
	    screen,
	    Playlist::Runner (
		definition, seed (),
		saved != this->m_savedPlaylists.end () ? std::optional (saved->second) : std::nullopt,
		this->m_playlistDowntime
	    )
	);
	this->m_playlistSources[screen] = playlistSource (definition);
	// the screen opens with the playlist's choice
	const auto item = it->second.pick (Playlist::Reason::Start, Playlist::localClock (), playlistItemUsable);
	if (!item) {
	    continue;
	}
	it->second.shown (*item);
	if (screen == "default") {
	    general.defaultBackground = item->file;
	} else {
	    general.screenBackgrounds[screen] = item->file;
	}
	// the item's values; at startup they apply to every screen (each screen has its own once it changes)
	for (const auto& [name, value] : item->properties) {
	    general.properties[name] = value;
	}
	sLog.out ("Playlist ", definition.name, " on ", screen, " starts with ", item->file);
    }
    this->m_lastPlaylistTick = std::chrono::steady_clock::now ();
}

bool WallpaperApplication::showPlaylistItem (const std::string& screen, const Playlist::Item& item) {
    int transition = Playlist::TransitionNone;
    int transitionMs = 0;
    if (const auto playing = this->m_playlists.find (screen); playing != this->m_playlists.end ()) {
	const auto& settings = playing->second.definition ().settings.transition;
	transition = this->transitionFor (screen, settings);
	transitionMs = settings.timeMs;
    }
    auto previous = std::exchange (this->m_context.settings.general.properties, item.properties);
    if (const std::string error = this->openBackground (screen, item.file, transition, transitionMs); !error.empty ()) {
	this->m_context.settings.general.properties = std::move (previous);
	sLog.error ("Playlist on ", screen, ": cannot load ", item.file, ": ", error);
	return false;
    }
    const auto runner = this->m_playlists.find (screen);
    if (runner != this->m_playlists.end ()) {
	runner->second.shown (item);
	if (const auto wallpaper = this->m_renderContext->wallpaperFor (screen)) {
	    wallpaper->setPlaysOnce (runner->second.videoPlaysOnce ());
	}
    }
    this->m_playlistSaveAt = std::chrono::steady_clock::now () + std::chrono::seconds (3);
    return true;
}

bool WallpaperApplication::advancePlaylist (const std::string& screen, const Playlist::Reason reason) {
    const auto it = this->m_playlists.find (screen);
    if (it == this->m_playlists.end () || this->m_renderContext == nullptr) {
	return false;
    }
    auto& runner = it->second;
    const auto item = runner.pick (reason, Playlist::localClock (), playlistItemUsable);
    if (!item) {
	return false;
    }
    if (runner.current () && runner.current ()->same (*item) && this->m_backgrounds.contains (screen)) {
	// the same video again: from the start
	if (reason == Playlist::Reason::VideoEnded) {
	    if (const auto wallpaper = this->m_renderContext->wallpaperFor (screen)) {
		wallpaper->restartVideo ();
	    }
	}
	runner.shown (*item);
	return false;
    }
    sLog.out ("Playlist ", runner.definition ().name, " on ", screen, ": ", item->file);
    return this->showPlaylistItem (screen, *item);
}

void WallpaperApplication::startPlaylist (
    const std::string& screen, const Playlist::Definition& definition, const std::string& source
) {
    auto [it, _] = this->m_playlists.insert_or_assign (screen, Playlist::Runner (definition, std::random_device {}()));
    this->m_playlistSources[screen] = source;
    const auto item = it->second.pick (Playlist::Reason::Start, Playlist::localClock (), playlistItemUsable);
    if (item) {
	this->showPlaylistItem (screen, *item);
    }
}

void WallpaperApplication::updatePlaylists () {
    if (this->m_playlists.empty () || this->m_renderContext == nullptr) {
	return;
    }
    const auto now = std::chrono::steady_clock::now ();

    // videos that change at their end: told every frame
    if (!this->m_stopped) {
	std::vector<std::string> ended;
	for (auto& [screen, runner] : this->m_playlists) {
	    const auto wallpaper = this->m_renderContext->wallpaperFor (screen);
	    if (wallpaper == nullptr) {
		continue;
	    }
	    wallpaper->setPlaysOnce (runner.videoPlaysOnce ());
	    if (wallpaper->takeVideoEnded () && runner.videoEndedMovesOn ()) {
		ended.push_back (screen);
	    }
	}
	for (const auto& screen : ended) {
	    this->advancePlaylist (screen, Playlist::Reason::VideoEnded);
	}
    }

    // the timers, every windowupdaterate
    const auto interval = std::chrono::milliseconds (
	std::clamp<int> (static_cast<int> (this->m_context.settings.playback.windowUpdateRate), 50, 5000)
    );
    if (now - this->m_lastPlaylistTick >= interval) {
	const double seconds = std::chrono::duration<double> (now - this->m_lastPlaylistTick).count ();
	this->m_lastPlaylistTick = now;
	// nothing moves while stopped or with the displays asleep, even with updateonpause
	if (!this->m_stopped && !this->m_asleep) {
	    std::vector<std::string> due;
	    for (auto& [screen, runner] : this->m_playlists) {
		const std::string physical = screen.substr (0, screen.find ('/'));
		const bool paused = this->m_userPaused || this->m_rulePausedScreens.contains (physical);
		if (paused && !runner.definition ().settings.updateOnPause) {
		    continue;
		}
		const auto background = this->m_backgrounds.find (screen);
		const bool video
		    = background != this->m_backgrounds.end () && background->second->wallpaper->is<Video> ();
		const auto mode = runner.definition ().settings.mode;
		if (runner.tick (seconds, video) || mode == Playlist::Mode::Daytime
		    || mode == Playlist::Mode::DayOfWeek) {
		    due.push_back (screen);
		}
	    }
	    for (const auto& screen : due) {
		this->advancePlaylist (screen, Playlist::Reason::Timer);
	    }
	}
    }

    if (this->m_playlistSaveAt != std::chrono::steady_clock::time_point {} && now >= this->m_playlistSaveAt) {
	this->m_playlistSaveAt = {};
	this->savePlaylistState ();
    }
}

void WallpaperApplication::ensureBrowserForProject (const Project& project) {
    if (!project.wallpaper->is<Web> ()) {
	return;
    }

    if (!this->m_browserContext) {
	this->m_browserContext = std::make_unique<WebBrowser::WebBrowserContext> (*this);
    }
}

bool WallpaperApplication::makeAnyViewportCurrent () const {
    if (!this->m_renderContext) {
	return false;
    }

    const auto& viewports = this->m_renderContext->getOutput ().getViewports ();

    if (viewports.empty ()) {
	return false;
    }

    viewports.begin ()->second->makeCurrent ();
    return true;
}

void WallpaperApplication::setupPropertiesForProject (const Project& project) {
    // show properties if required
    for (const auto& [key, cur] : project.properties) {
	// update the value of the property
	auto override = this->m_context.settings.general.properties.find (key);

	if (override != this->m_context.settings.general.properties.end ()) {
	    sLog.out ("Applying override value for ", key);

	    cur->update (override->second, DynamicValue::UpdateSource::User);
	}

	if (this->m_context.settings.general.onlyListProperties) {
	    sLog.out (cur->dump ());
	}
    }
}

std::string WallpaperApplication::handleControlCommand (const std::string& command, const std::string& arguments) {
    if (command == "ping") {
	return "ok";
    }
    if (command == "status") {
	return "ok " + this->statusJson ();
    }
    if (command == "open") {
	// open <screen|*> <path>[<TAB><property>=<value>]...   (the properties replace the current overrides)
	const size_t split = arguments.find (' ');
	if (split == std::string::npos || split == 0) {
	    return "error usage: open <screen|*> <path>[<TAB><property>=<value>]...";
	}
	const std::string screen = arguments.substr (0, split);
	std::vector<std::string> fields;
	for (size_t start = split + 1;;) {
	    const size_t tab = arguments.find ('\t', start);
	    fields.push_back (arguments.substr (start, tab == std::string::npos ? tab : tab - start));
	    if (tab == std::string::npos) {
		break;
	    }
	    start = tab + 1;
	}
	std::filesystem::path path;
	try {
	    path = ApplicationContext::translateBackground (fields.front ());
	} catch (const std::exception& e) {
	    return std::string ("error ") + e.what ();
	}
	std::map<std::string, std::string> properties;
	for (size_t i = 1; i < fields.size (); i++) {
	    const size_t equals = fields[i].find ('=');
	    if (equals == std::string::npos || equals == 0) {
		return "error bad property " + fields[i];
	    }
	    properties[fields[i].substr (0, equals)] = fields[i].substr (equals + 1);
	}

	std::vector<std::string> screens;
	if (screen == "*") {
	    for (const auto& key : this->m_backgrounds | std::views::keys) {
		screens.push_back (key);
	    }
	    if (screens.empty () && this->m_renderContext != nullptr) {
		for (const auto& viewport : this->m_renderContext->getOutput ().getViewports () | std::views::keys) {
		    screens.push_back (viewport);
		}
	    }
	} else {
	    screens.push_back (screen);
	}
	if (screens.empty ()) {
	    return "error no screens";
	}

	const auto previous = std::exchange (this->m_context.settings.general.properties, std::move (properties));
	this->m_pendingReloads.clear ();
	// a wallpaper chosen by hand ends the screen's playlist
	for (const auto& target : screens) {
	    if (this->m_playlists.erase (target) > 0) {
		this->m_playlistSources.erase (target);
		this->m_playlistSaveAt = std::chrono::steady_clock::now ();
	    }
	}
	std::string failed;
	const auto& browse = this->m_context.settings.general.browseTransition;
	for (const auto& target : screens) {
	    if (const std::string error
		= this->openBackground (target, path, this->transitionFor (target, browse), browse.timeMs);
		!error.empty ()) {
		failed = target + ": " + error;
		break;
	    }
	}
	if (!failed.empty ()) {
	    this->m_context.settings.general.properties = previous;
	    return "error " + failed;
	}
	return "ok";
    }
    if (command == "close") {
	// close <screen|*>
	if (arguments.empty () || this->m_renderContext == nullptr) {
	    return "error usage: close <screen|*>";
	}
	if (arguments != "*" && !this->m_backgrounds.contains (arguments)) {
	    return "error nothing open on " + arguments;
	}
	if (!this->makeAnyViewportCurrent ()) {
	    return "error no active viewport";
	}
	for (auto it = this->m_backgrounds.begin (); it != this->m_backgrounds.end ();) {
	    if (arguments == "*" || it->first == arguments) {
		this->m_playlists.erase (it->first);
		this->m_playlistSources.erase (it->first);
		this->m_renderContext->removeWallpaper (it->first);
		this->m_pendingReloads.erase (it->first);
		it = this->m_backgrounds.erase (it);
	    } else {
		++it;
	    }
	}
	this->applyAudioState ();
	return "ok";
    }
    if (command == "playlist") {
	// playlist <screen|*> <playlist JSON> | off
	const size_t split = arguments.find (' ');
	if (split == std::string::npos || split == 0 || this->m_renderContext == nullptr) {
	    return "error usage: playlist <screen|*> <playlist JSON>|off";
	}
	const std::string screen = arguments.substr (0, split);
	const std::string value = arguments.substr (split + 1);
	std::vector<std::string> screens;
	if (screen == "*") {
	    // every screen (or part of one) that shows a wallpaper of its own
	    for (const auto& key : this->m_backgrounds | std::views::keys) {
		if (key.rfind ("span:", 0) != 0) {
		    screens.push_back (key);
		}
	    }
	} else {
	    screens.push_back (screen);
	}
	if (value == "off") {
	    for (const auto& target : screens) {
		this->m_playlists.erase (target);
		this->m_playlistSources.erase (target);
	    }
	    this->m_playlistSaveAt = std::chrono::steady_clock::now ();
	    return "ok";
	}
	std::optional<Playlist::Definition> definition;
	try {
	    definition = Playlist::parse (nlohmann::json::parse (value), [] (const std::string& file) -> std::string {
		if (file.rfind ("http://", 0) == 0 || file.rfind ("https://", 0) == 0) {
		    return file;
		}
		try {
		    return ApplicationContext::translateBackground (file).string ();
		} catch (const std::exception&) {
		    return "";
		}
	    });
	} catch (const std::exception& e) {
	    return std::string ("error ") + e.what ();
	}
	if (!definition) {
	    return "error a playlist needs at least two usable items";
	}
	const std::string source = playlistSource (*definition);
	bool changed = false;
	for (const auto& target : screens) {
	    // the same playlist again carries on where it is
	    if (const auto current = this->m_playlistSources.find (target);
		current != this->m_playlistSources.end () && current->second == source) {
		continue;
	    }
	    changed = true;
	    this->startPlaylist (target, *definition, source);
	}
	if (changed) {
	    // opening a playlist starts every playlist's timer again, as on Windows
	    for (auto& runner : this->m_playlists | std::views::values) {
		runner.resetTimer ();
	    }
	}
	return changed ? "ok" : "ok unchanged";
    }
    if (command == "transition") {
	// transition <screen|*> <settings JSON>: plays a transition over the wallpaper already showing
	const size_t split = arguments.find (' ');
	if (split == std::string::npos || split == 0 || this->m_renderContext == nullptr) {
	    return "error usage: transition <screen|*> {\"transition\": \"0\", \"transitiontime\": 1500}";
	}
	const std::string screen = arguments.substr (0, split);
	Playlist::Transition settings;
	try {
	    settings = Playlist::parseTransition (nlohmann::json::parse (arguments.substr (split + 1)));
	} catch (const std::exception& e) {
	    return std::string ("error ") + e.what ();
	}
	if (!this->makeAnyViewportCurrent ()) {
	    return "error no active viewport";
	}
	bool played = false;
	for (const auto& key : this->m_backgrounds | std::views::keys) {
	    if (screen != "*" && key != screen) {
		continue;
	    }
	    const int effect = this->transitionFor (key, settings);
	    if (effect == Playlist::TransitionNone) {
		continue;
	    }
	    this->m_renderContext->captureTransition (key, effect, settings.timeMs);
	    this->m_renderContext->armTransition (key);
	    played = true;
	}
	return played ? "ok" : "error nothing to play it on";
    }
    if (command == "next") {
	// next [<screen>]: the next item of a screen's playlist, or of every playlist
	std::vector<std::string> screens;
	if (arguments.empty () || arguments == "*") {
	    for (const auto& screen : this->m_playlists | std::views::keys) {
		screens.push_back (screen);
	    }
	} else if (this->m_playlists.contains (arguments)) {
	    screens.push_back (arguments);
	} else {
	    return "error no playlist on " + arguments;
	}
	if (screens.empty ()) {
	    return "error no playlist is playing";
	}
	for (const auto& screen : screens) {
	    this->advancePlaylist (screen, Playlist::Reason::Next);
	}
	return "ok";
    }
    if (command == "pause" || command == "play") {
	this->m_userPaused = command == "pause";
	// play also ends a stop
	if (command == "play") {
	    this->m_commandStopped = false;
	}
	return "ok";
    }
    if (command == "layout") {
	// layout independent|duplicate [source]
	const size_t split = arguments.find (' ');
	const std::string mode = arguments.substr (0, split);
	if (mode != "independent" && mode != "duplicate") {
	    return "error usage: layout independent|duplicate [source]";
	}
	if (!this->m_context.settings.general.spanGroups.empty ()) {
	    return "error a span set at start stays until the renderer restarts";
	}
	this->m_context.settings.general.layout = mode == "duplicate" ? 2 : 0;
	if (split != std::string::npos) {
	    this->m_context.settings.general.cloneSource = arguments.substr (split + 1);
	}
	this->applyLayout ();
	return "ok";
    }
    if (command == "profile") {
	// profile <json>: Wallpaper Engine's wallpaperconfig.profile ({ splits, source, monitorconfig })
	try {
	    const auto profile = nlohmann::json::parse (arguments);
	    if (!profile.is_object ()) {
		return "error profile takes a JSON object";
	    }
	    auto& general = this->m_context.settings.general;
	    general.splits = profile.contains ("splits") && profile["splits"].is_object () ? profile["splits"]
											   : nlohmann::json::object ();
	    if (profile.contains ("source") && profile["source"].is_string ()) {
		general.cloneSource = profile["source"].get<std::string> ();
	    }
	    if (profile.contains ("monitorconfig") && profile["monitorconfig"].is_object ()) {
		general.mirroredScreens.clear ();
		for (const auto& [screen, config] : profile["monitorconfig"].items ()) {
		    if (config.is_object () && config.value ("flip", false)) {
			general.mirroredScreens.insert (screen);
		    }
		}
	    }
	} catch (const std::exception& e) {
	    return std::string ("error profile: ") + e.what ();
	}
	this->applyLayout ();
	return "ok";
    }
    if (command == "screen") {
	// screen <name> set <property> <value>: a value for the wallpaper on one screen only
	if (const size_t first = arguments.find (' ');
	    first != std::string::npos && arguments.compare (first + 1, 4, "set ") == 0) {
	    const std::string screen = arguments.substr (0, first);
	    const std::string rest = arguments.substr (first + 5);
	    const size_t space = rest.find (' ');
	    const std::string name = rest.substr (0, space);
	    if (name.empty ()) {
		return "error usage: screen <name> set <property> <value>";
	    }
	    return this->setProperty (name, space == std::string::npos ? "" : rest.substr (space + 1), screen);
	}
	// screen <name> audio on|off  |  screen <name> mirror on|off
	std::istringstream words (arguments);
	std::string screen, what, state;
	words >> screen >> what >> state;
	if (screen.empty () || (what != "audio" && what != "mirror") || (state != "on" && state != "off")) {
	    return "error usage: screen <name> audio|mirror on|off";
	}
	auto& set = what == "audio" ? this->m_context.settings.general.silentScreens
				    : this->m_context.settings.general.mirroredScreens;
	// audio on means not silent; mirror on means mirrored
	if ((what == "audio") == (state == "on")) {
	    set.erase (screen);
	} else {
	    set.insert (screen);
	}
	this->applyLayout ();
	return "ok";
    }
    if (command == "resetstorage") {
	// resetstorage <screen|*>: forgets what the wallpaper's scripts stored, and starts it again
	if (arguments.empty ()) {
	    return "error usage: resetstorage <screen|*>";
	}
	std::vector<std::string> screens;
	for (const auto& [screen, project] : this->m_backgrounds) {
	    if (arguments != "*" && screen != arguments) {
		continue;
	    }
	    if (const auto file = Scripting::scriptStorageFile (*project)) {
		std::error_code ignored;
		std::filesystem::remove (*file, ignored);
	    }
	    screens.push_back (screen);
	}
	if (screens.empty ()) {
	    return "error nothing open on " + arguments;
	}
	for (const auto& screen : screens) {
	    this->reloadBackground (screen);
	}
	return "ok";
    }
    if (command == "stop") {
	// unloads the wallpapers (the screens keep their last frame) until "play"
	this->m_commandStopped = true;
	return "ok";
    }
    if (command == "mute") {
	if (arguments != "on" && arguments != "off") {
	    return "error usage: mute on|off";
	}
	this->m_muted = arguments == "on";
	this->applyAudioState ();
	return "ok";
    }
    if (command == "general") {
	// general <key> <value>: engine-wide settings, named as in Wallpaper Engine's config
	const size_t split = arguments.find (' ');
	const std::string key = arguments.substr (0, split);
	const std::string value = split == std::string::npos ? "" : arguments.substr (split + 1);
	if (key.empty () || value.empty ()) {
	    return "error usage: general <key> <value>";
	}
	try {
	    if (key == "fps") {
		// 0: no limit, as in Wallpaper Engine
		this->m_context.settings.render.maximumFPS = std::clamp (std::stoi (value), 0, 1000);
		return "ok";
	    }
	    if (key == "volume") {
		// 0-100 as in the app; the mixer works in 0-128
		this->m_context.settings.audio.volume = std::clamp (std::stoi (value), 0, 100) * 128 / 100;
		this->applyAudioState ();
		return "ok";
	    }
	} catch (const std::exception&) {
	    return "error bad value";
	}
	if (key == "postprocessing") {
	    // disabled | enabled | ultra, as the app's setting; ultra is drawn as enabled for now
	    if (value != "disabled" && value != "enabled" && value != "ultra") {
		return "error usage: general postprocessing disabled|enabled|ultra";
	    }
	    this->m_context.settings.render.postProcessing = value != "disabled";
	    this->m_context.settings.general.stored[key] = value;
	    return "ok";
	}
	if (key == "msaa") {
	    // none | x2 | x4 | x8; anything else is none, as on Windows. Used when a scene is next loaded.
	    this->m_context.settings.render.msaa = value == "x2" ? 2 : value == "x4" ? 4 : value == "x8" ? 8 : 1;
	    this->m_context.settings.general.stored[key] = value;
	    return "ok";
	}
	if (key == "shadows") {
	    // off | low | medium | high | ultra; anything else is off. Used when a scene is next loaded.
	    this->m_context.settings.render.shadows = value == "low" ? 1
		: value == "medium"                                  ? 2
		: value == "high"                                    ? 3
		: value == "ultra"                                   ? 4
								     : 0;
	    this->m_context.settings.general.stored[key] = value;
	    return "ok";
	}
	if (key == "volumetrics") {
	    // off | low | medium | high | ultra; anything else is off. Applies from the next frame.
	    this->m_context.settings.render.volumetrics = value == "low" ? 1
		: value == "medium"                                      ? 2
		: value == "high"                                        ? 3
		: value == "ultra"                                       ? 4
									 : 0;
	    this->m_context.settings.general.stored[key] = value;
	    return "ok";
	}
	if (key == "reflection") {
	    // on | off (also true | false, 1 | 0). Applies from the next frame.
	    this->m_context.settings.render.reflection = value != "off" && value != "false" && value != "0";
	    this->m_context.settings.general.stored[key] = value;
	    return "ok";
	}
	static const std::map<std::string, PlaybackRules::Action PlaybackRules::Settings::*> ruleKeys = {
	    { "playbackfocus", &PlaybackRules::Settings::focus },
	    { "playbackmaximized", &PlaybackRules::Settings::maximized },
	    { "playbackfullscreen", &PlaybackRules::Settings::fullscreen },
	    { "playbackaudio", &PlaybackRules::Settings::audio },
	    { "playbackonbattery", &PlaybackRules::Settings::onBattery },
	    { "playbacksleep", &PlaybackRules::Settings::sleep },
	};
	if (const auto rule = ruleKeys.find (key); rule != ruleKeys.end ()) {
	    // run | mute | pause | pauseall | stop; applies from the next frame
	    if (value != "run" && value != "mute" && value != "pause" && value != "pauseall" && value != "stop") {
		return "error " + key + " takes run, mute, pause, pauseall or stop";
	    }
	    this->m_context.settings.playback.rules.*(rule->second) = PlaybackRules::parseAction (value);
	    this->m_context.settings.general.stored[key] = value;
	    this->syncAudioRule ();
	    return "ok";
	}
	if (key == "apprules") {
	    // a JSON array of { executable, condition, action[, file] }, as in Wallpaper Engine's config
	    try {
		const auto list = nlohmann::json::parse (value);
		if (!list.is_array ()) {
		    return "error apprules takes a JSON array";
		}
		std::vector<PlaybackRules::AppRule> rules;
		for (const auto& entry : list) {
		    if (!entry.is_object ()) {
			continue;
		    }
		    const auto text = [&entry] (const char* name) {
			return entry.contains (name) && entry[name].is_string () ? entry[name].get<std::string> () : "";
		    };
		    if (auto rule = PlaybackRules::parseAppRule (
			    text ("executable"), text ("condition"), text ("action"), text ("file")
			)) {
			rules.push_back (std::move (*rule));
		    }
		}
		this->m_context.settings.playback.rules.appRules = std::move (rules);
	    } catch (const std::exception& e) {
		return std::string ("error apprules: ") + e.what ();
	    }
	    this->m_context.settings.general.stored[key] = value;
	    this->syncAudioRule ();
	    return "ok";
	}
	if (key == "resolution") {
	    // full | half | auto (auto is full here); like Wallpaper Engine, the wallpapers are built again
	    if (value != "full" && value != "half" && value != "auto") {
		return "error resolution takes full, half or auto";
	    }
	    const bool half = value == "half";
	    this->m_context.settings.general.stored[key] = value;
	    if (half != this->m_context.settings.render.halfTextureResolution) {
		this->m_context.settings.render.halfTextureResolution = half;
		for (const auto& screen : this->m_backgrounds | std::views::keys) {
		    if (screen.rfind ("span:", 0) != 0) {
			this->m_pendingReloads.insert (screen);
		    }
		}
		this->m_reloadAt = std::chrono::steady_clock::now ();
	    }
	    return "ok";
	}
	if (key == "browsetransition") {
	    // { "transition": "0".."26"|"none"|"random"|"-2", "transitiontime": ms, "transitionpool": [...] }
	    try {
		this->m_context.settings.general.browseTransition
		    = Playlist::parseTransition (nlohmann::json::parse (value));
	    } catch (const std::exception& e) {
		return std::string ("error browsetransition: ") + e.what ();
	    }
	    this->m_context.settings.general.stored[key] = value;
	    return "ok";
	}
	if (key == "loglevel") {
	    // none | error | warning | info | debug
	    if (!sLog.setLevel (value)) {
		return "error loglevel takes none, error, warning, info or debug";
	    }
	    this->m_context.settings.general.stored[key] = value;
	    return "ok";
	}
	if (key == "mediaintegration") {
	    // on | off (also true | false, 1 | 0): wallpapers see what media players play
	    const bool on = value != "off" && value != "false" && value != "0";
	    this->m_context.settings.general.mediaIntegration = on;
	    if (this->m_mediaSource) {
		this->m_mediaSource->setEnabled (on);
	    }
	    this->m_context.settings.general.stored[key] = value;
	    return "ok";
	}
	if (key == "mediablocklist") {
	    // a JSON array of MPRIS player names or {"appid": name} objects
	    try {
		this->m_context.settings.general.mediaBlocklist = ApplicationContext::parseMediaBlocklist (value);
	    } catch (const std::exception& e) {
		return std::string ("error mediablocklist: ") + e.what ();
	    }
	    if (this->m_mediaSource) {
		this->m_mediaSource->setBlocklist (this->m_context.settings.general.mediaBlocklist);
	    }
	    this->m_context.settings.general.stored[key] = value;
	    return "ok";
	}
	if (key == "windowupdaterate") {
	    this->m_context.settings.playback.windowUpdateRate = std::clamp (std::stoi (value), 50, 5000);
	    this->m_context.settings.general.stored[key] = value;
	    return "ok";
	}
	if (key == "processpriority") {
	    if (value != "normal" && value != "belownormal") {
		return "error processpriority takes normal or belownormal";
	    }
	    this->m_context.settings.playback.processPriority = value;
	    this->m_context.settings.general.stored[key] = value;
	    if (!SystemState::setProcessPriority (value)) {
		// going back up from belownormal needs a privilege the renderer usually lacks
		return "ok partial";
	    }
	    return "ok";
	}
	static const std::set<std::string> known
	    = { "msaa", "shadows", "volumetrics", "reflection", "bloom", "displayhdr" };
	if (!known.contains (key)) {
	    return "error unknown setting " + key;
	}
	// nothing reads these yet; they are kept so a front end can set them now and status shows them
	this->m_context.settings.general.stored[key] = value;
	return "ok stored";
    }
    if (command == "screenshot") {
	if (arguments.empty () || this->m_renderContext == nullptr || this->m_backgrounds.empty ()) {
	    return "error usage: screenshot <file.png|jpg|bmp>";
	}
	try {
	    this->takeScreenshot (arguments);
	    // "ok" means the file is there
	    if (this->m_screenshotWriter.joinable ()) {
		this->m_screenshotWriter.join ();
	    }
	} catch (const std::exception& e) {
	    return std::string ("error ") + e.what ();
	}
	return "ok";
    }
    if (command == "display") {
	// display <flip|brightness|contrast|saturation|hue|rate> <value>
	const size_t split = arguments.find (' ');
	const std::string key = arguments.substr (0, split);
	const std::string value = split == std::string::npos ? "" : arguments.substr (split + 1);
	auto& display = this->m_context.settings.render.display;
	try {
	    if (key == "flip") {
		display.flip = value == "on" || value == "1" || value == "true";
	    } else if (key == "brightness") {
		display.brightness = std::stof (value);
	    } else if (key == "contrast") {
		display.contrast = std::stof (value);
	    } else if (key == "saturation") {
		display.saturation = std::stof (value);
	    } else if (key == "hue") {
		display.hue = std::stof (value);
	    } else if (key == "lut") {
		display.lut = value == "none" ? "" : value;
	    } else if (key == "lutamount") {
		display.lutAmount = std::stof (value);
	    } else if (key == "alignposition") {
		display.alignPosition = std::stof (value);
	    } else if (key == "alignx") {
		display.alignX = std::stof (value);
	    } else if (key == "aligny") {
		display.alignY = std::stof (value);
	    } else if (key == "alignzoom") {
		display.alignZoom = std::stof (value);
	    } else if (key == "alignment") {
		using Scaling = WallpaperEngine::Render::WallpaperState::TextureUVsScaling;
		static const std::map<std::string, Scaling> modes = {
		    { "cover", Scaling::ZoomFillUVs }, { "fill", Scaling::ZoomFillUVs },
		    { "fit", Scaling::ZoomFitUVs },    { "stretch", Scaling::StretchUVs },
		    { "free", Scaling::FreeUVs },      { "zoom", Scaling::LensUVs },
		};
		const auto mode = modes.find (value);
		if (mode == modes.end ()) {
		    return "error usage: display alignment cover|fit|stretch|free|zoom";
		}
		// kept for wallpapers opened later too
		this->m_context.settings.render.window.scalingMode = mode->second;
		for (auto& scaling : this->m_context.settings.general.screenScalings | std::views::values) {
		    scaling = mode->second;
		}
		if (this->m_renderContext != nullptr) {
		    for (const auto& wallpaper : this->m_renderContext->getWallpapers () | std::views::values) {
			wallpaper->setScaling (mode->second);
		    }
		}
	    } else if (key == "rate") {
		display.rate = std::clamp (std::stof (value), 0.0f, 1000.0f);
		if (this->m_renderContext != nullptr) {
		    for (const auto& wallpaper : this->m_renderContext->getWallpapers () | std::views::values) {
			wallpaper->setPlaybackRate (display.rate / 100.0f);
		    }
		}
	    } else {
		return "error usage: display "
		       "flip|brightness|contrast|saturation|hue|lut|lutamount|rate|alignment|alignposition|"
		       "alignx|aligny|alignzoom <value>";
	    }
	} catch (const std::exception&) {
	    return "error bad value";
	}
	// every wallpaper takes the change, with its own engine options on top
	for (const auto& screen : this->m_backgrounds | std::views::keys) {
	    this->refreshEngineValues (screen);
	}
	return "ok";
    }
    if (command == "audio") {
	if (arguments != "on" && arguments != "off") {
	    return "error usage: audio on|off";
	}
	this->m_audioResponseOff = arguments == "off";
	this->applyAudioState ();
	return "ok";
    }
    if (command == "reload") {
	for (const auto& [background, project] : this->m_backgrounds) {
	    this->m_pendingReloads.insert (background);
	}
	this->m_reloadAt = std::chrono::steady_clock::now ();
	return "ok";
    }
    if (command != "set") {
	return "error unknown command";
    }

    const size_t space = arguments.find (' ');
    const std::string name = arguments.substr (0, space);
    const std::string value = space == std::string::npos ? "" : arguments.substr (space + 1);
    if (name.empty ()) {
	return "error usage: set <property> <value>";
    }
    return this->setProperty (name, value, "");
}

std::string
WallpaperApplication::setProperty (const std::string& name, const std::string& value, const std::string& only) {
    // Wallpaper Engine's own options (alignment, colours, rate, volume, filter, parallax) are kept with
    // the values of each screen and become that wallpaper's display settings
    if (EngineProperties::isEngineKey (name)) {
	bool any = false;
	for (const auto& screen : this->m_backgrounds | std::views::keys) {
	    if (!only.empty () && screen != only) {
		continue;
	    }
	    this->m_screenProperties[screen][name] = value;
	    this->refreshEngineValues (screen);
	    any = true;
	}
	if (only.empty ()) {
	    this->m_context.settings.general.properties[name] = value;
	}
	if (name == "volume") {
	    this->applyAudioState ();
	}
	return any || only.empty () ? "ok" : "error nothing open on " + only;
    }

    bool found = false;
    for (const auto& [background, project] : this->m_backgrounds) {
	if (!only.empty () && background != only) {
	    continue;
	}
	const auto property = project->properties.find (name);
	if (property == project->properties.end ()) {
	    continue;
	}
	try {
	    property->second->update (value, DynamicValue::UpdateSource::User);
	} catch (const std::exception& e) {
	    return std::string ("error ") + e.what ();
	}
	// keep it for anything set up later (reloads and playlist switches reuse the values)
	this->m_screenProperties[background][name] = value;
	if (only.empty ()) {
	    this->m_context.settings.general.properties[name] = value;
	}
	found = true;

	// Colours and sliders reach their bindings live. Combos, switches and text mostly turn
	// effects or layers on and off, or feed SceneScript properties, which are only read when
	// the scene is built: rebuild it shortly (several quick changes rebuild once).
	// Web wallpapers take every change through wallpaperPropertyListener.applyUserProperties
	if (project->wallpaper->is<Web> () && this->m_renderContext != nullptr) {
	    const auto& wallpapers = this->m_renderContext->getWallpapers ();
	    const auto live = wallpapers.find (background);
	    auto* web = live != wallpapers.end ()
		? dynamic_cast<WallpaperEngine::Render::Wallpapers::CWeb*> (live->second.get ())
		: nullptr;
	    if (web != nullptr && web->applyUserProperty (name)) {
		continue;
	    }
	}

	const Property* raw = property->second.get ();
	if (dynamic_cast<const PropertyColor*> (raw) == nullptr
	    && dynamic_cast<const PropertySlider*> (raw) == nullptr) {
	    this->m_pendingReloads.insert (background);
	    this->m_reloadAt = std::chrono::steady_clock::now () + std::chrono::milliseconds (150);
	}
    }

    // the wallpaper's own volume property scales its sound
    if (found && name == "volume") {
	this->applyAudioState ();
    }
    return found ? "ok" : "error unknown property " + name;
}

void WallpaperApplication::refreshEngineValues (const std::string& screen) {
    if (this->m_renderContext == nullptr) {
	return;
    }
    const auto wallpaper = this->m_renderContext->wallpaperFor (screen);
    if (wallpaper == nullptr) {
	return;
    }
    EngineProperties::Values values;
    values.display = this->m_context.settings.render.display;
    if (const auto stored = this->m_screenProperties.find (screen); stored != this->m_screenProperties.end ()) {
	for (const auto& [name, value] : stored->second) {
	    EngineProperties::apply (name, value, values);
	}
    }
    wallpaper->setDisplay (values.display);
    wallpaper->setPlaybackRate (values.display.rate / 100.0f);
    wallpaper->setParallax (values.parallax);
    if (values.scaling.has_value ()) {
	wallpaper->setScaling (*values.scaling);
    }
}

std::optional<float> WallpaperApplication::engineVolume (const std::string& screen) const {
    EngineProperties::Values values;
    const auto stored = this->m_screenProperties.find (screen);
    if (stored == this->m_screenProperties.end ()) {
	return std::nullopt;
    }
    const auto volume = stored->second.find ("volume");
    if (volume == stored->second.end ()) {
	return std::nullopt;
    }
    EngineProperties::apply ("volume", volume->second, values);
    return values.volume;
}

void WallpaperApplication::reloadBackground (const std::string& background) {
    const auto screenIt = this->m_context.settings.general.screenBackgrounds.find (background);
    const std::filesystem::path path = screenIt != this->m_context.settings.general.screenBackgrounds.end ()
	? screenIt->second
	: this->m_context.settings.general.defaultBackground;

    // the screen's own values, not the last ones opened elsewhere
    auto previous = this->m_context.settings.general.properties;
    if (const auto own = this->m_screenProperties.find (background); own != this->m_screenProperties.end ()) {
	this->m_context.settings.general.properties = own->second;
    }
    const std::string error = this->openBackground (background, path);
    this->m_context.settings.general.properties = std::move (previous);
    if (!error.empty ()) {
	sLog.error ("Live reload of ", background, " failed: ", error);
    } else {
	sLog.out ("Reloaded ", background, " with the current properties");
    }
}

int WallpaperApplication::transitionFor (const std::string& screen, const Playlist::Transition& transition) {
    const std::string physical = screen.substr (0, screen.find ('/'));
    if (this->m_stopped || this->m_userPaused || this->m_isPaused || this->m_rulePausedScreens.contains (physical)
	|| !this->m_backgrounds.contains (screen)) {
	return Playlist::TransitionNone;
    }
    return Playlist::chooseTransition (transition, this->m_playlistRng);
}

std::string WallpaperApplication::openBackground (
    const std::string& screen, const std::filesystem::path& path, const int transition, const int transitionMs
) {
    if (screen.rfind ("span:", 0) == 0 || this->m_renderContext == nullptr) {
	return "not supported for " + screen;
    }

    try {
	if (!this->makeAnyViewportCurrent ()) {
	    throw std::runtime_error ("no active viewport");
	}

	auto project = this->loadBackground (path.string ());
	this->setupPropertiesForProject (*project);
	this->ensureBrowserForProject (*project);

	const auto scalingIt = this->m_context.settings.general.screenScalings.find (screen);
	const auto clampIt = this->m_context.settings.general.screenClamps.find (screen);
	const auto scaling = scalingIt != this->m_context.settings.general.screenScalings.end ()
	    ? scalingIt->second
	    : this->m_context.settings.render.window.scalingMode;
	const auto clamp = clampIt != this->m_context.settings.general.screenClamps.end ()
	    ? clampIt->second
	    : this->m_context.settings.render.window.clamp;

	// the old picture for the transition, while the old wallpaper's textures are still loaded
	if (transition != Playlist::TransitionNone) {
	    this->m_renderContext->captureTransition (screen, transition, transitionMs);
	}
	// build the new wallpaper before letting go of the old one: when this throws, the screen
	// keeps what it was showing
	this->m_renderContext->purgeTextureCache ();
	this->m_loadingProject = project.get ();
	const Data::Utils::ScopeGuard loaded ([this] () { this->m_loadingProject = nullptr; });
	auto wallpaper = WallpaperEngine::Render::CWallpaper::fromWallpaper (
	    *project->wallpaper, *this->m_renderContext, *this->m_audioContext, this->m_browserContext.get (), scaling,
	    clamp
	);
	this->m_renderContext->setWallpaper (screen, std::move (wallpaper));
	this->m_renderContext->armTransition (screen);
	// the values it opened with are this screen's from now on (engine options included)
	this->m_screenProperties[screen] = this->m_context.settings.general.properties;
	this->refreshEngineValues (screen);
	// the old project must outlive the old wallpaper, which setWallpaper just released
	this->m_backgrounds[screen] = std::move (project);

	if (screen == "default") {
	    this->m_context.settings.general.defaultBackground = path;
	} else {
	    this->m_context.settings.general.screenBackgrounds[screen] = path;
	}
	this->applyAudioState ();
	if (this->m_userPaused) {
	    this->m_renderContext->setPause (true);
	}
    } catch (const std::exception& e) {
	this->m_renderContext->cancelTransition (screen);
	return e.what ();
    }
    return "";
}

void WallpaperApplication::applyAudioState () {
    this->m_context.state.audio.volume = this->m_muted || this->m_ruleMuted ? 0 : this->m_context.settings.audio.volume;
    if (this->m_renderContext != nullptr) {
	const auto& silent = this->m_context.settings.general.silentScreens;
	for (const auto& [screen, wallpaper] : this->m_renderContext->getWallpapers ()) {
	    // a screen (or the screen a part belongs to) with its sound off keeps its wallpaper silent
	    const bool quiet = silent.contains (screen) || silent.contains (screen.substr (0, screen.find ('/')));
	    // a wallpaper's own "volume" property (0-100) scales its sound, as in Wallpaper Engine
	    float own = 1.0f;
	    if (const auto project = this->m_backgrounds.find (screen); project != this->m_backgrounds.end ()) {
		if (const auto volume = project->second->properties.find ("volume");
		    volume != project->second->properties.end () && volume->second != nullptr) {
		    own = std::clamp (volume->second->getFloat () / 100.0f, 0.0f, 1.0f);
		} else if (const auto engine = this->engineVolume (screen)) {
		    // Wallpaper Engine's own volume option, for wallpapers without a volume property
		    own = *engine;
		}
	    }
	    wallpaper->setVolume (
		this->m_context.settings.audio.enabled && !quiet
		    ? static_cast<int> (static_cast<float> (this->m_context.state.audio.volume) * own)
		    : 0
	    );
	}
    }
    if (this->m_audioRecorder != nullptr) {
	const bool wanted = std::ranges::any_of (this->m_backgrounds, [] (const auto& pair) -> bool {
	    return pair.second->supportsAudioProcessing;
	});
	this->m_audioRecorder->enabled = wanted && !this->m_audioResponseOff;
    }
}

std::string WallpaperApplication::statusJson () const {
    nlohmann::json status;
    status["control"] = CONTROL_SCHEMA;
    const auto* version = reinterpret_cast<const char*> (glGetString (GL_VERSION));
    status["gl"] = version != nullptr ? version : "";
    status["paused"] = this->m_userPaused;
    // stopped by the "stop" command (until "play"), as the tray's Stop does
    status["stopped"] = this->m_commandStopped;
    status["pausedByRule"] = this->m_isPaused && !this->m_userPaused;
    status["coveredScreens"]
	= this->m_windowDetector != nullptr ? this->m_windowDetector->coveredOutputs () : std::set<std::string> {};
    status["layout"] = {
	{ "mode",
	  this->m_context.settings.general.spanGroups.empty ()
	      ? (this->m_context.settings.general.layout == 2 ? "duplicate" : "independent")
	      : "span" },
	{ "source", this->m_context.settings.general.cloneSource },
	{ "splits", this->m_context.settings.general.splits },
	{ "mirrored", this->m_context.settings.general.mirroredScreens },
	{ "silent", this->m_context.settings.general.silentScreens },
    };
    status["rules"] = {
	{ "pausedScreens", this->m_rulePausedScreens },
	{ "muted", this->m_ruleMuted },
	{ "stopped", this->m_stopped },
	{ "asleep", this->m_asleep },
	{ "locked", this->m_locked },
	{ "onBattery", this->m_onBattery },
	{ "otherAudio",
	  this->m_lastOtherAudio != std::chrono::steady_clock::time_point {}
	      && std::chrono::steady_clock::now () - this->m_lastOtherAudio <= std::chrono::seconds (5) },
	{ "load", this->m_activeLoad ? this->m_activeLoad->load + " " + this->m_activeLoad->file : "" },
    };
    status["muted"] = this->m_muted;
    status["audioResponse"] = !this->m_audioResponseOff;
    status["fps"] = this->m_context.settings.render.maximumFPS;
    status["volume"] = this->m_context.settings.audio.volume;
    status["time"] = g_Time;
    status["frame"] = this->m_videoDriver != nullptr ? this->m_videoDriver->getFrameCounter () : 0;
    status["deterministic"] = Determinism::get ().enabled;
    auto& screens = status["screens"] = nlohmann::json::object ();
    for (const auto& [screen, project] : this->m_backgrounds) {
	const auto it = this->m_context.settings.general.screenBackgrounds.find (screen);
	screens[screen] = it != this->m_context.settings.general.screenBackgrounds.end ()
	    ? it->second.string ()
	    : this->m_context.settings.general.defaultBackground.string ();
    }
    auto& playlists = status["playlists"] = nlohmann::json::object ();
    for (const auto& [screen, runner] : this->m_playlists) {
	const auto& definition = runner.definition ();
	const auto remaining = runner.remainingSeconds ();
	playlists[screen] = {
	    { "name", definition.name },
	    { "mode", Playlist::modeName (definition.settings.mode) },
	    { "order", definition.settings.sorted ? "sorted" : "random" },
	    { "delay", definition.settings.delayMinutes },
	    { "items", definition.items.size () },
	    { "current", runner.current () ? runner.current ()->file : "" },
	    { "preset", runner.current () ? runner.current ()->preset : "" },
	    { "elapsed", runner.elapsedSeconds () },
	    { "remaining", remaining ? nlohmann::json (*remaining) : nlohmann::json () },
	    { "transition", definition.settings.transition.id },
	};
    }
    status["transitions"] = this->m_renderContext != nullptr ? this->m_renderContext->runningTransitions ()
							     : std::map<std::string, int> {};
    status["general"] = this->m_context.settings.general.stored;
    const auto& display = this->m_context.settings.render.display;
    status["display"] = { { "flip", display.flip },
			  { "brightness", display.brightness },
			  { "contrast", display.contrast },
			  { "saturation", display.saturation },
			  { "lut", display.lut },
			  { "lutamount", display.lutAmount },
			  { "hue", display.hue },
			  { "rate", display.rate },
			  { "alignposition", display.alignPosition },
			  { "alignx", display.alignX },
			  { "aligny", display.alignY },
			  { "alignzoom", display.alignZoom } };
    return status.dump ();
}

void WallpaperApplication::checkShaders () {
    namespace fs = std::filesystem;
    if (this->m_backgrounds.empty () || !this->makeAnyViewportCurrent ()) {
	sLog.error ("--check-shaders needs a wallpaper and a screen to work with");
	return;
    }

    // every fragment shader under a "shaders" folder names one program
    // program name -> the folder that holds its "shaders" folder
    std::map<std::string, fs::path> names;
    std::vector<fs::path> roots = { this->m_context.settings.general.assets / "shaders" };
    {
	const auto screen
	    = this->m_context.settings.general.screenBackgrounds.find (this->m_backgrounds.begin ()->first);
	const fs::path wallpaper = screen != this->m_context.settings.general.screenBackgrounds.end ()
	    ? screen->second
	    : this->m_context.settings.general.defaultBackground;
	roots.push_back (fs::is_directory (wallpaper) ? wallpaper : wallpaper.parent_path ());
    }
    roots[0] = this->m_context.settings.general.assets;
    for (const auto& root : roots) {
	std::error_code ignored;
	for (fs::recursive_directory_iterator it (root, ignored), end; !ignored && it != end; it.increment (ignored)) {
	    if (!it->is_regular_file () || it->path ().extension () != ".frag") {
		continue;
	    }
	    // the name of a program is its path below the nearest "shaders" folder
	    const std::string path = it->path ().generic_string ();
	    const auto marker = path.rfind ("/shaders/");
	    // "HLSL" holds Direct3D sources (fallbacks and playlist transitions), not shader dialect;
	    // "workshop" holds whatever the user happens to subscribe to
	    if (marker != std::string::npos && path.find ("/shaders/HLSL/") == std::string::npos
		&& path.find ("/workshop/") == std::string::npos) {
		names.emplace (
		    fs::path (path.substr (marker + 9)).replace_extension ().generic_string (), path.substr (0, marker)
		);
	    }
	}
    }

    const auto compile = [] (const std::string& source, const GLenum type, std::string& log) {
	const GLuint id = glCreateShader (type);
	const char* text = source.c_str ();
	glShaderSource (id, 1, &text, nullptr);
	glCompileShader (id);
	GLint ok = GL_FALSE;
	glGetShaderiv (id, GL_COMPILE_STATUS, &ok);
	if (ok != GL_TRUE) {
	    char buffer[2048] = { 0 };
	    glGetShaderInfoLog (id, sizeof (buffer) - 1, nullptr, buffer);
	    log = buffer;
	}
	return id;
    };

    int passed = 0;
    int total = 0;
    std::vector<std::pair<std::string, std::string>> failures;
    std::map<fs::path, AssetLocatorUniquePtr> locators;

    // one program with the given options; returns what went wrong, and the options it declares
    const auto build
	= [&] (const std::string& name, const fs::path& folder, const ComboMap& combos, ComboMap* declared) {
	      std::string problem;
	      try {
		  // effects keep their shaders in their own folder, which is mounted like a wallpaper's
		  auto& locator = locators[folder];
		  if (locator == nullptr) {
		      locator = this->setupAssetLocator (folder.string ());
		  }
		  Render::Shaders::Shader shader (*locator, name, combos, {}, {}, {}, {});
		  const auto [vertex, fragment]
		      = Render::Shaders::GLSLContext::get ().toGlsl (shader.vertex (), shader.fragment ());
		  if (declared != nullptr) {
		      *declared = shader.getVertex ().getDiscoveredCombos ();
		      declared->insert (
			  shader.getFragment ().getDiscoveredCombos ().begin (),
			  shader.getFragment ().getDiscoveredCombos ().end ()
		      );
		  }
		  if (vertex.empty () || fragment.empty ()) {
		      return std::string ("translation failed");
		  }
		  const GLuint vertexId = compile (vertex, GL_VERTEX_SHADER, problem);
		  const GLuint fragmentId = problem.empty () ? compile (fragment, GL_FRAGMENT_SHADER, problem) : 0;
		  if (problem.empty ()) {
		      const GLuint program = glCreateProgram ();
		      glAttachShader (program, vertexId);
		      glAttachShader (program, fragmentId);
		      glLinkProgram (program);
		      GLint ok = GL_FALSE;
		      glGetProgramiv (program, GL_LINK_STATUS, &ok);
		      if (ok != GL_TRUE) {
			  char buffer[2048] = { 0 };
			  glGetProgramInfoLog (program, sizeof (buffer) - 1, nullptr, buffer);
			  problem = std::string ("link: ") + buffer;
		      }
		      glDeleteProgram (program);
		  }
		  glDeleteShader (vertexId);
		  if (fragmentId != 0) {
		      glDeleteShader (fragmentId);
		  }
	      } catch (const std::exception& e) {
		  problem = e.what ();
	      }
	      // the first line says enough
	      return problem.substr (0, problem.find ('\n'));
	  };

    for (const auto& [name, folder] : names) {
	// as shipped, then once more per option with that option flipped
	ComboMap declared;
	std::vector<std::pair<std::string, ComboMap>> variants = { { "", {} } };
	for (size_t i = 0; i < variants.size (); i++) {
	    const auto& [label, combos] = variants[i];
	    const std::string problem = build (name, folder, combos, i == 0 ? &declared : nullptr);
	    total++;
	    if (problem.empty ()) {
		passed++;
	    } else {
		failures.emplace_back (label.empty () ? name : name + " [" + label + "]", problem);
	    }
	    if (i == 0 && problem.empty ()) {
		for (const auto& [combo, value] : declared) {
		    const int flipped = value == 0 ? 1 : 0;
		    variants.push_back ({ combo + "=" + std::to_string (flipped), { { combo, flipped } } });
		}
	    }
	}
    }

    for (const auto& [name, problem] : failures) {
	std::cout << "SHADER FAIL " << name << ": " << problem << std::endl;
    }
    std::cout << "SHADERS " << passed << " of " << total << " variants compile (" << names.size () << " programs)"
	      << std::endl;
}

void WallpaperApplication::setupProperties () {
    for (const auto& [background, info] : this->m_backgrounds) {
	this->setupPropertiesForProject (*info);
    }
}

void WallpaperApplication::setupBrowser () {
    bool anyWebProject = std::any_of (
	this->m_backgrounds.begin (), this->m_backgrounds.end (),
	[] (const std::pair<const std::string, ProjectUniquePtr>& pair) -> bool {
	    return pair.second->wallpaper->is<Web> ();
	}
    );

    // do not perform any initialization if no web background is present
    if (!anyWebProject || this->m_browserContext) {
	return;
    }

    this->m_browserContext = std::make_unique<WebBrowser::WebBrowserContext> (*this);
}

bool WallpaperApplication::backgroundsReadyForScreenshot () const {
    if (this->m_renderContext == nullptr) {
	return true;
    }

    for (const auto& entry : this->m_renderContext->getWallpapers ()) {
	// screens without a wallpaper cannot hold the capture back
	if (entry.second != nullptr && !entry.second->isReadyForScreenshot ()) {
	    return false;
	}
    }

    return true;
}

void WallpaperApplication::takeScreenshot (const std::filesystem::path& filename) const {
    const int width = this->m_renderContext->getOutput ().getFullWidth ();
    const int height = this->m_renderContext->getOutput ().getFullHeight ();
    const bool vflip = this->m_renderContext->getOutput ().renderVFlip ();
    const auto& wallpapers = this->m_renderContext->getWallpapers ();

    struct ViewportCapture {
	uint8_t* buffer;
	int readWidth;
	int readHeight;
	int vpWidth;
	int vpHeight;
	int xoffset;
	float ustart, uend, vstart, vend;
	/** Fill outside the wallpaper (fit and free modes) with this colour */
	bool bars;
	uint8_t bar[3];
	/** How the bands are filled: DisplayOptions::bars */
	int barMode;
    };

    std::vector<ViewportCapture> captures;
    int currentXOffset = 0;

    for (const auto& [screen, viewport] : this->m_renderContext->getOutput ().getViewports ()) {
	// activate opengl context so we can read from the framebuffer
	viewport->makeCurrent ();

	// find the wallpaper for this screen to read from its FBO (a duplicate screen's is its source's;
	// a split screen is captured from its first part)
	auto wallpaper = this->m_renderContext->wallpaperFor (screen);
	for (auto part = wallpapers.lower_bound (screen + "/");
	     wallpaper == nullptr && part != wallpapers.end () && part->first.rfind (screen + "/", 0) == 0; ++part) {
	    wallpaper = part->second;
	}
	if (wallpaper == nullptr) {
	    sLog.error ("Cannot find wallpaper for screen ", screen);
	    continue;
	}

	const int vpWidth = viewport->viewport.z - viewport->viewport.x;
	const int vpHeight = viewport->viewport.w - viewport->viewport.y;

	// bind the wallpaper's FBO to read from it directly
	// this is more reliable than the default framebuffer on some drivers (NVIDIA/Wayland)
	glBindFramebuffer (GL_FRAMEBUFFER, wallpaper->getWallpaperFramebuffer ());

	// ensure rendering is complete before reading
	glFinish ();

	// make room for storing the pixel of this viewport
	const int readWidth = static_cast<int> (wallpaper->getRenderSize ().x);
	const int readHeight = static_cast<int> (wallpaper->getRenderSize ().y);
	const auto bufferSize = readWidth * readHeight * 3;
	auto* buffer = new uint8_t[bufferSize];

	// read the FBO data into the pixel buffer
	glPixelStorei (GL_PACK_ALIGNMENT, 1);
	if (GLEW_VERSION_4_5) {
	    glReadnPixels (0, 0, readWidth, readHeight, GL_RGB, GL_UNSIGNED_BYTE, bufferSize, buffer);
	} else {
	    glReadPixels (0, 0, readWidth, readHeight, GL_RGB, GL_UNSIGNED_BYTE, buffer);
	}

	// restore default framebuffer
	glBindFramebuffer (GL_FRAMEBUFFER, 0);

	if (const GLenum error = glGetError (); error != GL_NO_ERROR) {
	    sLog.error ("Cannot obtain pixel data for screen ", screen, ". OpenGL error: ", error);
	    delete[] buffer;
	    continue;
	}

	// Get the UV coordinates which define the visible portion based on scaling mode
	auto [ustart, uend, vstart, vend] = wallpaper->getState ().getTextureUVs ();

	// the display options are applied when drawing to the screen, not in the wallpaper's own
	// framebuffer: apply them here too so a screenshot shows what is on screen (the wallpaper's
	// own, which include its engine options)
	const auto& display = wallpaper->getDisplay ();
	if (display.flip) {
	    std::swap (ustart, uend);
	}
	// the lookup table, read back so it can be sampled here
	std::vector<float> lutData;
	glm::ivec3 lutSize (0);
	if (const auto lut = wallpaper->getLut (); lut != nullptr) {
	    glBindTexture (GL_TEXTURE_3D, lut->getTextureID (0));
	    glGetTexLevelParameteriv (GL_TEXTURE_3D, 0, GL_TEXTURE_WIDTH, &lutSize.x);
	    glGetTexLevelParameteriv (GL_TEXTURE_3D, 0, GL_TEXTURE_HEIGHT, &lutSize.y);
	    glGetTexLevelParameteriv (GL_TEXTURE_3D, 0, GL_TEXTURE_DEPTH, &lutSize.z);
	    lutData.resize (static_cast<size_t> (lutSize.x) * lutSize.y * lutSize.z * 3);
	    glPixelStorei (GL_PACK_ALIGNMENT, 1);
	    glGetTexImage (GL_TEXTURE_3D, 0, GL_RGB, GL_FLOAT, lutData.data ());
	    glBindTexture (GL_TEXTURE_3D, 0);
	}
	const float lutAmount = glm::clamp (display.lutAmount, 0.0f, 100.0f) / 100.0f;
	const auto filter = [&display, &lutData, lutSize, lutAmount] (glm::vec3 rgb) {
	    rgb = display.applyColour (rgb);
	    if (!lutData.empty ()) {
		rgb = glm::mix (rgb, WallpaperEngine::Render::sampleVolume (lutData.data (), lutSize, rgb), lutAmount);
	    }
	    return glm::clamp (rgb, 0.0f, 1.0f);
	};
	if (!display.colourNeutral () || !lutData.empty ()) {
	    for (int i = 0; i < bufferSize; i += 3) {
		const glm::vec3 rgb = filter (glm::vec3 (buffer[i], buffer[i + 1], buffer[i + 2]) / 255.0f);
		buffer[i] = static_cast<uint8_t> (rgb.r * 255.0f + 0.5f);
		buffer[i + 1] = static_cast<uint8_t> (rgb.g * 255.0f + 0.5f);
		buffer[i + 2] = static_cast<uint8_t> (rgb.b * 255.0f + 0.5f);
	    }
	}

	const glm::vec3 barColour = filter (wallpaper->getBarColour ());
	captures.push_back (
	    { buffer,
	      readWidth,
	      readHeight,
	      vpWidth,
	      vpHeight,
	      currentXOffset,
	      ustart,
	      uend,
	      vstart,
	      vend,
	      wallpaper->getState ().hasBars (),
	      { static_cast<uint8_t> (barColour.r * 255.0f + 0.5f), static_cast<uint8_t> (barColour.g * 255.0f + 0.5f),
		static_cast<uint8_t> (barColour.b * 255.0f + 0.5f) },
	      display.bars }
	);

	if (viewport->single) {
	    currentXOffset += vpWidth;
	}
    }

    const auto extension = filename.extension ();
    const std::string extStr = extension.string ();

    // Offload pixel processing and saving to a background thread to avoid hitches; one at a time,
    // and joined before exit so a run that stops right after its capture still gets the file
    if (this->m_screenshotWriter.joinable ()) {
	this->m_screenshotWriter.join ();
    }
    this->m_screenshotWriter = std::thread ([captures, width, height, vflip, extStr, filename] () {
	auto* bitmap = new uint8_t[width * height * 3] { 0 };

	for (const auto& capture : captures) {
	    // copy pixels to bitmap, sampling from the UV-defined region
	    for (int y = 0; y < capture.vpHeight; y++) {
		for (int x = 0; x < capture.vpWidth; x++) {
		    // interpolate within the UV range to get source coordinates
		    const float u
			= capture.ustart + (static_cast<float> (x) / capture.vpWidth) * (capture.uend - capture.ustart);
		    const float v = capture.vstart
			+ (static_cast<float> (y) / capture.vpHeight) * (capture.vend - capture.vstart);

		    // convert UV to pixel coordinates in the source buffer
		    const int srcX = std::clamp (static_cast<int> (u * capture.readWidth), 0, capture.readWidth - 1);
		    const int srcY = std::clamp (static_cast<int> (v * capture.readHeight), 0, capture.readHeight - 1);
		    const int srcIdx = (srcY * capture.readWidth + srcX) * 3;

		    const int xfinal = x + capture.xoffset;
		    // FBO content is not flipped like default framebuffer, so invert vflip logic
		    const int yfinal = vflip ? y : (capture.vpHeight - y - 1);

		    if (yfinal >= 0 && yfinal < height && xfinal >= 0 && xfinal < width) {
			const bool outside = capture.bars && (u < 0.0f || u > 1.0f || v < 0.0f || v > 1.0f);
			const uint8_t* pixel = &capture.buffer[srcIdx];
			// the bands, as the output shader fills them: the scene's colour, black, the
			// edge pixel (srcX/srcY are already clamped to it) or the edge blurred along its
			// length (33 samples over a quarter of the wallpaper)
			static constexpr uint8_t black[3] = { 0, 0, 0 };
			uint8_t blurred[3];
			if (outside && capture.barMode == 3) {
			    const bool across = v < 0.0f || v > 1.0f;
			    int sum[3] = { 0, 0, 0 };
			    for (int i = -16; i <= 16; i++) {
				const int sx = across
				    ? std::clamp (srcX + i * capture.readWidth / 128, 0, capture.readWidth - 1)
				    : srcX;
				const int sy = across
				    ? srcY
				    : std::clamp (srcY + i * capture.readHeight / 128, 0, capture.readHeight - 1);
				const uint8_t* sample = &capture.buffer[(sy * capture.readWidth + sx) * 3];
				for (int c = 0; c < 3; c++) {
				    sum[c] += sample[c];
				}
			    }
			    for (int c = 0; c < 3; c++) {
				blurred[c] = static_cast<uint8_t> ((sum[c] + 16) / 33);
			    }
			    pixel = blurred;
			} else if (outside && capture.barMode == 1) {
			    pixel = black;
			} else if (outside && capture.barMode != 2) {
			    pixel = capture.bar;
			}
			bitmap[yfinal * width * 3 + xfinal * 3] = pixel[0];
			bitmap[yfinal * width * 3 + xfinal * 3 + 1] = pixel[1];
			bitmap[yfinal * width * 3 + xfinal * 3 + 2] = pixel[2];
		    }
		}
	    }
	    delete[] capture.buffer;
	}

	if (extStr == ".bmp") {
	    stbi_write_bmp (filename.c_str (), width, height, 3, bitmap);
	} else if (extStr == ".png") {
	    stbi_write_png (filename.c_str (), width, height, 3, bitmap, width * 3);
	} else if (extStr == ".jpg" || extStr == ".jpeg") {
	    stbi_write_jpg (filename.c_str (), width, height, 3, bitmap, 100);
	}

	delete[] bitmap;
    });
}

void WallpaperApplication::setupOutput () {
    const char* XDG_SESSION_TYPE = getenv ("XDG_SESSION_TYPE");

    if (!XDG_SESSION_TYPE) {
	sLog.exception (
	    "Cannot read environment variable XDG_SESSION_TYPE, window server detection failed. Please ensure proper "
	    "values are set"
	);
    }

    sLog.debug ("Checking for window servers: ");

    for (const auto& windowServer : sVideoFactories.getRegisteredDrivers ()) {
	sLog.debug ("\t", windowServer);
    }

    this->m_videoDriver = sVideoFactories.createVideoDriver (
	this->m_context.settings.render.mode, XDG_SESSION_TYPE, this->m_context, *this
    );
    this->m_fullScreenDetector
	= sVideoFactories.createFullscreenDetector (XDG_SESSION_TYPE, this->m_context, *this->m_videoDriver);

    // the "maximised" rule needs the compositor's window list; only Hyprland offers one so far
    if (this->m_context.settings.render.mode == ApplicationContext::DESKTOP_BACKGROUND && !Determinism::get ().enabled
	&& std::string_view (XDG_SESSION_TYPE) == "wayland") {
	this->m_windowDetector = std::make_unique<Render::Drivers::Detectors::HyprlandWindowDetector> ();
	if (!this->m_windowDetector->available ()) {
	    this->m_windowDetector = nullptr;
	}
    }
}

void WallpaperApplication::setupAudio () {
    // ensure audioprocessing is required by any background, and we have it enabled
    const bool audioProcessingRequired = std::ranges::any_of (
	this->m_backgrounds, [] (const std::pair<const std::string, ProjectUniquePtr>& pair) -> bool {
	    return pair.second->supportsAudioProcessing;
	}
    );

    // with a control socket a wallpaper that needs the spectrum can be opened later, so the
    // recorder must exist from the start (it stays idle while no wallpaper wants it)
    const bool mayBeRequired = audioProcessingRequired || this->m_controlSocket != nullptr;

    if (Determinism::get ().enabled) {
	this->m_audioRecorder
	    = std::make_unique<WallpaperEngine::Audio::Drivers::Recorders::SyntheticPlaybackRecorder> ();
    } else if (mayBeRequired && this->m_context.settings.audio.audioprocessing) {
	this->m_audioRecorder
	    = std::make_unique<WallpaperEngine::Audio::Drivers::Recorders::PulseAudioPlaybackRecorder> (
		this->m_context.settings.audio.source, this->m_context.settings.audio.inputGain,
		this->m_context.settings.audio.inputThreshold
	    );
	this->m_audioResponseOff = this->m_context.settings.audio.startMuted;
	this->m_audioRecorder->enabled = audioProcessingRequired && !this->m_audioResponseOff;
    } else {
	this->m_audioRecorder = std::make_unique<WallpaperEngine::Audio::Drivers::Recorders::PlaybackRecorder> ();
    }

    // the audio rules can change over the control socket, so with one the detector is always there
    const auto& rules = this->m_context.settings.playback.rules;
    if (this->m_context.settings.audio.automute || rules.audio != PlaybackRules::Action::Run || !rules.appRules.empty ()
	|| this->m_controlSocket != nullptr) {
	m_audioDetector = std::make_unique<WallpaperEngine::Audio::Drivers::Detectors::PulseAudioPlayingDetector> (
	    this->m_context, *this->m_fullScreenDetector
	);
    } else {
	m_audioDetector = std::make_unique<WallpaperEngine::Audio::Drivers::Detectors::AudioPlayingDetector> (
	    this->m_context, *this->m_fullScreenDetector
	);
    }

    this->syncAudioRule ();

    // initialize sdl audio driver
    m_audioDriver = std::make_unique<WallpaperEngine::Audio::Drivers::SDLAudioDriver> (
	this->m_context, *this->m_audioDetector, *this->m_audioRecorder
    );
    // initialize audio context
    m_audioContext = std::make_unique<WallpaperEngine::Audio::AudioContext> (*m_audioDriver);
}

void WallpaperApplication::prepareOutputs () {
    // initialize render context
    m_renderContext
	= std::make_unique<WallpaperEngine::Render::RenderContext> (*m_videoDriver, *this, *this->m_mediaSource);
    // create a new background for each screen

    // set all the specific wallpapers required (skip span group synthetic keys)
    for (const auto& [background, info] : this->m_backgrounds) {
	if (background.rfind ("span:", 0) == 0) {
	    continue;
	}
	const auto scalingIt = this->m_context.settings.general.screenScalings.find (background);
	const auto clampIt = this->m_context.settings.general.screenClamps.find (background);
	const auto scaling = scalingIt != this->m_context.settings.general.screenScalings.end ()
	    ? scalingIt->second
	    : this->m_context.settings.render.window.scalingMode;
	const auto clamp = clampIt != this->m_context.settings.general.screenClamps.end ()
	    ? clampIt->second
	    : this->m_context.settings.render.window.clamp;

	m_renderContext->setWallpaper (
	    background,
	    WallpaperEngine::Render::CWallpaper::fromWallpaper (
		*info->wallpaper, *m_renderContext, *m_audioContext, m_browserContext.get (), scaling, clamp
	    )
	);
    }

    // Set up span groups: one shared wallpaper per group, registered for each viewport
    for (const auto& spanGroup : this->m_context.settings.general.spanGroups) {
	if (spanGroup.screens.empty ()) {
	    continue;
	}

	const std::string groupKey = "span:" + spanGroup.screens.front ();
	const auto bgIt = this->m_backgrounds.find (groupKey);
	if (bgIt == this->m_backgrounds.end ()) {
	    continue;
	}

	// Compute the bounding box of all viewports in this span group
	const auto& viewports = m_renderContext->getOutput ().getViewports ();
	int minX = INT_MAX, minY = INT_MAX, maxX = INT_MIN, maxY = INT_MIN;
	bool anyFound = false;

	for (const auto& screenName : spanGroup.screens) {
	    const auto vpIt = viewports.find (screenName);
	    if (vpIt == viewports.end ()) {
		sLog.error ("Span group screen not found: ", screenName);
		continue;
	    }
	    anyFound = true;
	    const auto& vp = vpIt->second;
	    const int x = vp->globalPosition.x;
	    const int y = vp->globalPosition.y;
	    const int w = vp->logicalSize.x;
	    const int h = vp->logicalSize.y;
	    sLog.debug (
		"SPAN DEBUG prepareOutputs: screen '", screenName, "' globalPos=(", x, ",", y, ") logicalSize=", w, "x",
		h
	    );
	    minX = std::min (minX, x);
	    minY = std::min (minY, y);
	    maxX = std::max (maxX, x + w);
	    maxY = std::max (maxY, y + h);
	}

	if (!anyFound) {
	    sLog.error ("No viewports found for span group, skipping");
	    continue;
	}

	sLog.debug (
	    "SPAN DEBUG prepareOutputs: bounding box=(", minX, ",", minY, ",", maxX - minX, ",", maxY - minY, ")"
	);

	WallpaperEngine::Render::CWallpaper::SpanInfo spanInfo;
	spanInfo.totalBounds = { minX, minY, maxX - minX, maxY - minY };

	// Create one shared wallpaper with the span group's scaling mode
	auto sharedWallpaper = WallpaperEngine::Render::CWallpaper::fromWallpaper (
	    *bgIt->second->wallpaper, *m_renderContext, *m_audioContext, m_browserContext.get (), spanGroup.scaling,
	    spanGroup.clamp
	);

	// Convert to shared_ptr so it can be registered for multiple viewports
	std::shared_ptr<WallpaperEngine::Render::CWallpaper> shared (std::move (sharedWallpaper));
	shared->setSpanInfo (spanInfo);

	// Register the same wallpaper for each screen in the span group
	for (const auto& screenName : spanGroup.screens) {
	    m_renderContext->setWallpaper (screenName, shared);
	}
    }

    // the values each screen started with (--set-property), engine options included
    for (const auto& screen : this->m_backgrounds | std::views::keys) {
	this->m_screenProperties[screen] = this->m_context.settings.general.properties;
	this->refreshEngineValues (screen);
    }
    this->applyLayout ();
}

void WallpaperApplication::setupOpenGLDebugging () {
#if !NDEBUG
    glDebugMessageCallback (CustomGLDebugCallback, nullptr);
    glEnable (GL_DEBUG_OUTPUT_SYNCHRONOUS);
#endif
}

void WallpaperApplication::setup () {
    // before any thread starts, so they all inherit it
    if (this->m_context.settings.playback.processPriority != "normal") {
	SystemState::setProcessPriority (this->m_context.settings.playback.processPriority);
    }
    if (!this->m_context.settings.general.controlSocket.empty ()) {
	this->m_controlSocket = std::make_unique<ControlSocket> (
	    this->m_context.settings.general.controlSocket,
	    [this] (const std::string& command, const std::string& arguments) {
		return this->handleControlCommand (command, arguments);
	    }
	);
    }
    this->setupOutput ();
    this->setupAudio ();
    this->prepareOutputs ();
    this->setupOpenGLDebugging ();

    if (this->m_context.settings.general.checkShaders) {
	this->checkShaders ();
	this->m_context.state.general.keepRunning = false;
	return;
    }

    if (this->m_context.settings.general.dumpStructure) {
	auto prettyPrinter = Data::Dumpers::StringPrinter ();

	for (const auto& [background, info] : this->m_renderContext->getWallpapers ()) {
	    prettyPrinter.printWallpaper (info->getWallpaperData ());
	}

	std::cout << prettyPrinter.str () << std::endl;
    }

#if DEMOMODE
    // ensure only one background is running so everything can be properly caught
    if (this->m_renderContext->getWallpapers ().size () > 1) {
	sLog.exception ("Demo mode only supports one background");
    }

    int width = this->m_renderContext->getWallpapers ().begin ()->second->getRenderSize ().x;
    int height = this->m_renderContext->getWallpapers ().begin ()->second->getRenderSize ().y;
    std::vector<uint8_t> pixels (width * height * 3);
    bool initialized = false;
    int frame = 0;
#endif /* DEMOMODE */
}

void WallpaperApplication::syncAudioRule () {
    using PlaybackRules::Action;
    using PlaybackRules::Condition;
    const auto& rules = this->m_context.settings.playback.rules;
    // "mute" is the renderer's own auto-mute; the other outcomes only need to know that sound plays
    this->m_context.settings.audio.automute = rules.audio == Action::Mute;
    const bool appRulesListen = std::ranges::any_of (rules.appRules, [] (const PlaybackRules::AppRule& rule) {
	return rule.condition == Condition::PlayingAudio;
    });
    if (this->m_audioDetector != nullptr) {
	this->m_audioDetector->setWatching (
	    rules.audio == Action::Pause || rules.audio == Action::PauseAll || appRulesListen
	);
    }
}

bool WallpaperApplication::evaluateRules () {
    using PlaybackRules::Action;
    const auto& playback = this->m_context.settings.playback;
    const auto now = std::chrono::steady_clock::now ();
    const auto interval = std::chrono::milliseconds (std::clamp (playback.windowUpdateRate, 50, 5000));

    PlaybackRules::Inputs inputs;
    for (const auto& screen : this->m_videoDriver->getOutput ().getViewports () | std::views::keys) {
	inputs.screens.insert (screen);
    }
    inputs.sharedLayout
	= !this->m_context.settings.general.spanGroups.empty () || this->m_context.settings.general.layout == 2;

    // only as a desktop background, and never in repeatable test runs
    const bool watch = this->m_context.settings.render.mode == ApplicationContext::DESKTOP_BACKGROUND
	&& !Determinism::get ().enabled;

    // system state that has no events: power, running programs
    if (watch && now - this->m_lastSystemLook >= interval) {
	this->m_lastSystemLook = now;
	this->m_onBattery = SystemState::onBattery ();
	const bool needRunning = std::ranges::any_of (playback.rules.appRules, [] (const PlaybackRules::AppRule& rule) {
	    return rule.condition == PlaybackRules::Condition::Running;
	});
	this->m_runningPrograms = needRunning ? SystemState::runningPrograms () : std::set<std::string> {};
    }
    inputs.onBattery = watch && this->m_onBattery;

    // windows
    const Render::Drivers::Detectors::WindowState* windows = nullptr;
    if (watch && this->m_windowDetector != nullptr) {
	this->m_windowDetector->update (interval);
	windows = &this->m_windowDetector->state ();
	inputs.focused = windows->focused;
	inputs.maximized = windows->maximized;
	for (const auto& window : windows->windows) {
	    if (!window.fullscreen) {
		continue;
	    }
	    // --fullscreen-pause-ignore-appid still applies
	    const bool ignored = std::ranges::any_of (
		this->m_context.settings.render.fullscreenPauseIgnoreAppIds, [&window] (const std::string& ignore) {
		    return !ignore.empty ()
			&& PlaybackRules::normaliseExecutable (window.windowClass)
			       .find (PlaybackRules::normaliseExecutable (ignore))
			!= std::string::npos;
		}
	    );
	    if (!ignored) {
		inputs.fullscreen.insert (window.screen);
	    }
	}
    } else if (this->m_fullScreenDetector->anythingFullscreen ()) {
	// without a window list a fullscreen window counts on every screen
	inputs.fullscreen = inputs.screens;
    }

    // sound from other applications, held for five seconds after it stops; while paused the audio
    // driver does not run, so the detector is asked here
    if (this->m_isPaused && this->m_audioDetector != nullptr) {
	this->m_audioDetector->update ();
    }
    if (this->m_audioDetector != nullptr && this->m_audioDetector->otherAudioPlaying ()) {
	this->m_lastOtherAudio = now;
    }
    inputs.audioPlaying = this->m_lastOtherAudio != std::chrono::steady_clock::time_point {}
	&& now - this->m_lastOtherAudio <= std::chrono::seconds (5);

    // what each program does, for the application rules
    if (!playback.rules.appRules.empty ()) {
	if (windows != nullptr) {
	    for (const auto& window : windows->windows) {
		for (const auto& name :
		     { PlaybackRules::normaliseExecutable (window.windowClass), SystemState::programOf (window.pid) }) {
		    if (name.empty ()) {
			continue;
		    }
		    auto& app = inputs.apps[name];
		    if (window.focused) {
			app.focused.insert (window.screen);
		    }
		    if (window.covering) {
			app.maximized.insert (window.screen);
		    }
		    if (window.fullscreen) {
			app.fullscreen.insert (window.screen);
		    }
		}
	    }
	}
	for (const auto& program : this->m_runningPrograms) {
	    inputs.apps[program];
	}
	if (this->m_audioDetector != nullptr) {
	    for (const auto& program : this->m_audioDetector->playingApplications ()) {
		inputs.apps[PlaybackRules::normaliseExecutable (program)].playingAudio = true;
	    }
	}
    }

    auto outcome = PlaybackRules::evaluate (playback.rules, inputs);

    // the display going to sleep, and the lock screen, are events of their own
    this->m_asleep = windows != nullptr && !inputs.screens.empty ()
	&& std::ranges::all_of (inputs.screens, [windows] (const std::string& screen) {
			 return windows->asleep.contains (screen);
		     });
    if (this->m_asleep) {
	if (playback.rules.sleep == Action::Stop) {
	    outcome.stop = true;
	} else if (playback.rules.sleep != Action::Run) {
	    outcome.paused = inputs.screens;
	}
    }
    this->m_locked = windows != nullptr && windows->locked && playback.pauseOnLock;
    if (this->m_locked) {
	outcome.paused = inputs.screens;
    }

    // mute
    if (outcome.mute != this->m_ruleMuted) {
	this->m_ruleMuted = outcome.mute;
	this->applyAudioState ();
    }

    // stop: unload, and load again once nothing asks for it
    const bool stop = outcome.stop || this->m_commandStopped;
    if (stop && !this->m_stopped) {
	this->stopWallpapers ();
    } else if (!stop && this->m_stopped) {
	this->resumeWallpapers ();
    }

    // an application rule's loadwallpaper or loadprofile, while its condition holds
    if (!this->m_stopped) {
	const bool same = outcome.load.has_value () == this->m_activeLoad.has_value ()
	    && (!outcome.load
		|| (outcome.load->executable == this->m_activeLoad->executable
		    && outcome.load->load == this->m_activeLoad->load
		    && outcome.load->file == this->m_activeLoad->file));
	if (!same) {
	    this->applyRuleLoad (outcome.load);
	}
    }

    this->m_rulePausedScreens = outcome.paused;
    this->m_ruleOutcome = std::move (outcome);
    return this->m_stopped || this->m_ruleOutcome.pausesEverything (inputs.screens);
}

void WallpaperApplication::applyLayout () {
    if (this->m_renderContext == nullptr) {
	return;
    }
    const auto& general = this->m_context.settings.general;
    const auto& viewports = this->m_renderContext->getOutput ().getViewports ();

    std::map<std::string, std::string> aliases;
    std::map<std::string, std::map<std::string, glm::vec4>> splits;
    if (general.layout == 2 && !viewports.empty ()) {
	// duplicate: one wallpaper, on the source screen, shown by every screen
	const std::string source
	    = viewports.contains (general.cloneSource) ? general.cloneSource : viewports.begin ()->first;
	for (const auto& screen : viewports | std::views::keys) {
	    if (screen != source) {
		aliases[screen] = source;
	    }
	}
	// the other screens' own wallpapers would only take memory
	if (this->makeAnyViewportCurrent ()) {
	    for (auto it = this->m_backgrounds.begin (); it != this->m_backgrounds.end ();) {
		if (aliases.contains (it->first)) {
		    this->m_renderContext->removeWallpaper (it->first);
		    it = this->m_backgrounds.erase (it);
		} else {
		    ++it;
		}
	    }
	}
    } else if (general.layout == 0) {
	for (const auto& [screen, viewport] : viewports) {
	    if (auto parts = Render::ScreenLayout::splitScreen (
		    screen, { viewport->viewport.z, viewport->viewport.w }, general.splits
		);
		!parts.empty ()) {
		splits[screen] = std::move (parts);
	    }
	}
    }
    this->m_renderContext->setLayout (std::move (aliases), std::move (splits), general.mirroredScreens);
    this->applyAudioState ();
}

void WallpaperApplication::stopWallpapers () {
    this->m_stopped = true;
    if (this->m_renderContext == nullptr || !this->makeAnyViewportCurrent ()) {
	return;
    }
    sLog.out ("Playback rules: stopping the wallpapers");
    for (auto it = this->m_backgrounds.begin (); it != this->m_backgrounds.end ();) {
	// spans cannot be opened again in place; they stay loaded (and paused)
	if (it->first.rfind ("span:", 0) == 0) {
	    ++it;
	    continue;
	}
	const auto screen = this->m_context.settings.general.screenBackgrounds.find (it->first);
	this->m_stoppedScreens[it->first] = screen != this->m_context.settings.general.screenBackgrounds.end ()
	    ? screen->second
	    : this->m_context.settings.general.defaultBackground;
	this->m_renderContext->removeWallpaper (it->first);
	this->m_pendingReloads.erase (it->first);
	it = this->m_backgrounds.erase (it);
    }
    this->applyAudioState ();
}

void WallpaperApplication::resumeWallpapers () {
    this->m_stopped = false;
    sLog.out ("Playback rules: loading the wallpapers again");
    for (const auto& [screen, path] : std::exchange (this->m_stoppedScreens, {})) {
	auto previous = this->m_context.settings.general.properties;
	if (const auto own = this->m_screenProperties.find (screen); own != this->m_screenProperties.end ()) {
	    this->m_context.settings.general.properties = own->second;
	}
	const std::string error = this->openBackground (screen, path);
	this->m_context.settings.general.properties = std::move (previous);
	if (!error.empty ()) {
	    sLog.error ("Could not load ", path, " on ", screen, " again: ", error);
	}
    }
}

void WallpaperApplication::applyRuleLoad (const std::optional<PlaybackRules::AppRule>& rule) {
    // what each screen should show: the rule's choice, or what was there before it
    std::map<std::string, std::filesystem::path> targets;
    if (rule) {
	if (!this->m_activeLoad) {
	    this->m_beforeLoad.clear ();
	    for (const auto& screen : this->m_backgrounds | std::views::keys) {
		const auto path = this->m_context.settings.general.screenBackgrounds.find (screen);
		this->m_beforeLoad[screen] = path != this->m_context.settings.general.screenBackgrounds.end ()
		    ? path->second
		    : this->m_context.settings.general.defaultBackground;
	    }
	    this->m_propertiesBeforeLoad = this->m_context.settings.general.properties;
	    // the screens' playlists wait until the rule ends
	    this->m_playlistsBeforeLoad = std::exchange (this->m_playlists, {});
	    this->m_playlistSourcesBeforeLoad = std::exchange (this->m_playlistSources, {});
	}
	// another rule's playlist ends
	this->m_playlists.clear ();
	this->m_playlistSources.clear ();
	std::optional<Playlist::Definition> playlist;
	if (rule->load == "loadwallpaper") {
	    for (const auto& screen : this->m_beforeLoad | std::views::keys) {
		targets[screen] = rule->file;
	    }
	} else if (rule->load == "loadprofile") {
	    // a profile file: { "wallpaperconfig": { "selectedwallpapers": { "<screen>": { "file": ... } } } }
	    try {
		std::ifstream stream (rule->file);
		const auto profile = nlohmann::json::parse (stream);
		const nlohmann::json config
		    = profile.contains ("wallpaperconfig") ? profile["wallpaperconfig"] : profile;
		const nlohmann::json selected
		    = config.contains ("selectedwallpapers") && config["selectedwallpapers"].is_object ()
		    ? config["selectedwallpapers"]
		    : nlohmann::json::object ();
		for (const auto& [screen, entry] : selected.items ()) {
		    if (entry.is_object () && entry.contains ("file") && entry["file"].is_string ()) {
			targets[screen] = entry["file"].get<std::string> ();
		    }
		}
	    } catch (const std::exception& e) {
		sLog.error (
		    "Application rule for ", rule->executable, ": cannot read profile ", rule->file, ": ", e.what ()
		);
	    }
	} else if (rule->load == "loadplaylist") {
	    // a playlist file, played on every screen
	    try {
		std::ifstream stream (rule->file);
		playlist = Playlist::parse (nlohmann::json::parse (stream), [] (const std::string& file) {
		    return playlistItemUsable (file) ? file : std::string ();
		});
	    } catch (const std::exception& e) {
		sLog.error (
		    "Application rule for ", rule->executable, ": cannot read playlist ", rule->file, ": ", e.what ()
		);
	    }
	    if (!playlist) {
		sLog.error ("Application rule for ", rule->executable, ": ", rule->file, " is not a playlist");
	    }
	} else {
	    sLog.error ("Application rule for ", rule->executable, ": ", rule->load, " is not supported");
	}
	this->m_context.settings.general.properties.clear ();
	this->m_activeLoad = rule;
	if (playlist) {
	    const std::string source = playlistSource (*playlist);
	    for (const auto& screen : this->m_beforeLoad | std::views::keys) {
		this->startPlaylist (screen, *playlist, source);
	    }
	}
    } else {
	targets = this->m_beforeLoad;
	this->m_context.settings.general.properties = this->m_propertiesBeforeLoad;
	this->m_activeLoad = rule;
	this->m_playlists = std::exchange (this->m_playlistsBeforeLoad, {});
	this->m_playlistSources = std::exchange (this->m_playlistSourcesBeforeLoad, {});
    }

    for (const auto& [screen, path] : targets) {
	if (const std::string error = this->openBackground (screen, path); !error.empty ()) {
	    sLog.error ("Could not load ", path, " on ", screen, ": ", error);
	}
    }
    if (!rule) {
	this->m_beforeLoad.clear ();
    }
}

void WallpaperApplication::render () {
    static time_t seconds;
    static struct tm* timeinfo;

    if (this->m_controlSocket != nullptr) {
	this->m_controlSocket->poll ();
	if (!this->m_pendingReloads.empty () && std::chrono::steady_clock::now () >= this->m_reloadAt) {
	    const auto pending = std::move (this->m_pendingReloads);
	    this->m_pendingReloads.clear ();
	    for (const auto& background : pending) {
		this->reloadBackground (background);
	    }
	}
    }

    // Wallpaper Engine's playback rules: some screens, or everything, may pause
    const bool windowRulePauses = this->evaluateRules ();
    // before the pause below: some playlists change wallpaper while paused (updateonpause)
    this->updatePlaylists ();

    if (this->m_isPaused) {
	usleep (FULLSCREEN_CHECK_WAIT_TIME);
	if ((this->m_userPaused || this->m_fullScreenDetector->anythingFullscreen () || windowRulePauses)
	    && this->m_context.state.general.keepRunning) {
	    return;
	}
	m_renderContext->setPause (false);
	// scene time carries on from where it stopped
	this->m_lastRealTime = -1.0f;

	this->m_isPaused = false;
    } else {
	// update g_Daytime
	time (&seconds);
	timeinfo = localtime (&seconds);
	// fraction of the day gone, down to the second
	g_Daytime = Determinism::get ().enabled
	    ? 0.5f
	    : static_cast<float> (timeinfo->tm_hour * 3600 + timeinfo->tm_min * 60 + timeinfo->tm_sec) / 86400.0f;

	// keep track of the previous frame's time
	g_TimeLast = g_Time;
	// calculate the current time value; the playback rate scales how fast scene time runs
	{
	    const float realTime = m_videoDriver->getRenderTime ();
	    if (this->m_lastRealTime < 0.0f) {
		this->m_lastRealTime = realTime;
	    }
	    // a frame never counts for less than 0.1 ms or more than a quarter of a second, so a
	    // stall does not make everything jump; as in Wallpaper Engine the limit holds both for
	    // the real time and for it scaled by the playback rate
	    const float rate = this->m_context.settings.render.display.rate / 100.0f;
	    // (a rate of 0 stops time altogether)
	    if (rate > 0.0f) {
		g_Time += Determinism::get ().enabled
		    ? Determinism::get ().step * rate
		    : std::clamp (std::clamp (realTime - this->m_lastRealTime, 0.0001f, 0.25f) * rate, 0.0001f, 0.25f);
	    }
	    // scene time starts again after five days, as in Wallpaper Engine
	    if (g_Time > 432000.0f) {
		g_Time = 0.0f;
	    }
	    this->m_lastRealTime = realTime;
	}
	// advance timeline (keyframe) animations before anything renders this frame
	Data::Model::AnimationRegistry::tick (g_Time);
	// update audio recorder
	m_audioDriver->update ();
	// update the media source
	m_mediaSource->update ();
	// update input information
	m_videoDriver->getInputContext ().update ();
	// covered screens keep their last frame; a screen let go draws again. When the rule pauses
	// everything nothing is held: this frame is drawn and the pause below starts, and holding every
	// screen would leave no frame for the event queue to wait on
	const std::set<std::string> held = windowRulePauses ? std::set<std::string> {} : this->m_rulePausedScreens;
	for (const auto& screen : this->m_renderContext->setHeldScreens (held)) {
	    const auto& viewports = this->m_videoDriver->getOutput ().getViewports ();
	    if (const auto viewport = viewports.find (screen); viewport != viewports.end ()) {
		this->update (viewport->second);
	    }
	}
	// process driver events
	m_videoDriver->dispatchEventQueue ();

	if (m_videoDriver->closeRequested ()) {
	    sLog.out ("Stop requested by driver");
	    this->m_context.state.general.keepRunning = false;
	}

#if DEMOMODE
	// wait for a full render cycle before actually starting
	// this gives some extra time for video and web decoders to set themselves up
	// because of size changes
	if (m_videoDriver->getFrameCounter () > (uint32_t)this->m_context.settings.render.maximumFPS) {
	    if (!initialized) {
		width = this->m_renderContext->getWallpapers ().begin ()->second->getRenderSize ().x;
		height = this->m_renderContext->getWallpapers ().begin ()->second->getRenderSize ().y;
		pixels.reserve (width * height * 3);
		init_encoder ("output.webm", width, height);
		initialized = true;
	    }

	    glBindFramebuffer (
		GL_FRAMEBUFFER, this->m_renderContext->getWallpapers ().begin ()->second->getWallpaperFramebuffer ()
	    );

	    glPixelStorei (GL_PACK_ALIGNMENT, 1);
	    glReadPixels (0, 0, width, height, GL_RGB, GL_UNSIGNED_BYTE, pixels.data ());
	    write_video_frame (pixels.data ());
	    frame++;

	    // stop after the given framecount
	    if (frame >= FRAME_COUNT) {
		this->m_context.state.general.keepRunning = false;
	    }
	}
#endif /* DEMOMODE */
	// check for fullscreen windows and wait until there's none fullscreen
	if ((this->m_userPaused || this->m_fullScreenDetector->anythingFullscreen () || windowRulePauses)
	    && this->m_context.state.general.keepRunning) {
	    this->m_isPaused = true;
	    this->m_pauseStart = std::chrono::steady_clock::now ();

	    m_renderContext->setPause (true);
	    return;
	}
    }

    if (!this->m_context.settings.screenshot.take || this->m_screenShotTaken == true) {
	return;
    }

    const uint32_t currentFrame = this->m_videoDriver->getFrameCounter ();

    if (currentFrame < this->m_nextFrameScreenshot) {
	return;
    }

    // the minimum frame delay elapsed, start the wall-clock fallback once
    if (this->m_screenshotDeadline == std::chrono::steady_clock::time_point {}) {
	this->m_screenshotDeadline = std::chrono::steady_clock::now () + SCREENSHOT_READY_TIMEOUT;
    }

    if (std::chrono::steady_clock::now () < this->m_screenshotDeadline) {
	// give video wallpapers time to decode and upload their first frame
	if (!this->backgroundsReadyForScreenshot ()) {
	    return;
	}

	if (this->m_screenshotReadyFrame == 0) {
	    this->m_screenshotReadyFrame = currentFrame;
	}

	// rendering happens through the output driver's callbacks, so wait a couple of frames
	// after the backend reports a frame to make sure it landed in the wallpaper FBO
	if (currentFrame < this->m_screenshotReadyFrame + 2) {
	    return;
	}
    }

    this->takeScreenshot (this->m_context.settings.screenshot.path);
    this->m_screenShotTaken = true;
    if (Determinism::get ().enabled) {
	// a test render is finished once its frame is saved
	this->m_context.state.general.keepRunning = false;
    }
}

void WallpaperApplication::cleanup () {
    sLog.out ("Stopping");

#if DEMOMODE
    close_encoder ();
#endif /* DEMOMODE */

    SDL_Quit ();
}

volatile std::sig_atomic_t WallpaperEngine::Application::g_pendingStopSignal = 0;

void WallpaperApplication::show () {
    setup ();
    while (this->m_context.state.general.keepRunning) {
	if (const int sig = g_pendingStopSignal; sig != 0) {
	    this->signal (sig);
	    break;
	}
	render ();
    }
    // a run that stops right after its capture still gets the file
    if (this->m_screenshotWriter.joinable ()) {
	this->m_screenshotWriter.join ();
    }
    // the playlists' places and timers for the next run
    if (!this->m_playlists.empty () || !this->m_playlistsBeforeLoad.empty ()) {
	this->savePlaylistState ();
    }
    cleanup ();
}

void WallpaperApplication::update (Render::Drivers::Output::OutputViewport* viewport) {
    // render the scene
    m_renderContext->render (viewport);
}

void WallpaperApplication::signal (int signal) {
    sLog.out ("Stop requested by signal ", signal);
    this->m_context.state.general.keepRunning = false;
}

const std::map<std::string, ProjectUniquePtr>& WallpaperApplication::getBackgrounds () const {
    return this->m_backgrounds;
}

ApplicationContext& WallpaperApplication::getContext () const { return this->m_context; }

const WallpaperEngine::Render::Drivers::Output::Output& WallpaperApplication::getOutput () const {
    return this->m_renderContext->getOutput ();
}

void WallpaperApplication::setDestinationFramebuffer (GLuint framebuffer) {
    this->m_destinationFramebuffer = framebuffer;
    // Update all wallpapers with the new destination framebuffer
    for (const auto& [screen, wallpaper] : this->m_renderContext->getWallpapers ()) {
	wallpaper->setDestinationFramebuffer (framebuffer);
    };
}

GLuint WallpaperApplication::getDestinationFramebuffer () const { return this->m_destinationFramebuffer; }