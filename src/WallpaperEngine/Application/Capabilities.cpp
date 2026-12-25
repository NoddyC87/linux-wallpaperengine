#include "Capabilities.h"

#include <nlohmann/json.hpp>

using json = nlohmann::json;

std::string WallpaperEngine::Application::capabilitiesJson () {
    json caps;

    caps["schema"] = 1;
    caps["control"] = {
	{ "schema", CONTROL_SCHEMA },
	{ "commands", { "ping",    "status",  "open",   "close",    "pause", "play",       "mute",
			"general", "set",     "reload", "display",  "audio", "screenshot", "stop",
			"layout",  "profile", "screen", "playlist", "next",  "transition", "resetstorage" } },
	{ "general",
	  { { "applied",
	      { "fps",
		"volume",
		"postprocessing",
		"msaa",
		"shadows",
		"volumetrics",
		"reflection",
		"playbackfocus",
		"playbackmaximized",
		"playbackfullscreen",
		"playbackaudio",
		"playbackonbattery",
		"playbacksleep",
		"apprules",
		"windowupdaterate",
		"processpriority",
		"resolution",
		"browsetransition",
		"loglevel",
		"mediaintegration",
		"mediablocklist" } },
	    { "stored", { "bloom", "displayhdr" } } } },
	{ "display",
	  { "flip", "brightness", "contrast", "saturation", "hue", "lut", "lutamount", "rate", "alignment",
	    "alignposition", "alignx", "aligny", "alignzoom" } },
    };
    caps["gl"] = { { "requested", { "4.6", "4.5", "3.3" } }, { "stages", { "vertex", "fragment", "geometry" } } };
    caps["deterministic"] = true;

    caps["wallpaperTypes"] = { "scene", "video", "web", "image", "gif" };
    caps["presets"] = true;
    caps["cleanExitFile"] = true;
    // --screensaver: overlay layer, closed by input
    caps["screensaver"] = true;
    caps["scaling"] = { "cover", "fit", "stretch", "free", "zoom" };
    caps["scene"] = {
	{ "projection", { "orthographic", "perspective" } },
	{ "frameBuffer", "shown-size" },
	{ "general",
	  { "ambientcolor",
	    "skylightcolor",
	    "clearcolor",
	    "clearenabled",
	    "orthogonalprojection",
	    "zoom",
	    "bloom",
	    "bloomstrength",
	    "bloomthreshold",
	    "bloomtint",
	    "hdr",
	    "bloomhdrstrength",
	    "bloomhdrthreshold",
	    "bloomhdrfeather",
	    "bloomhdrscatter",
	    "bloomhdriterations",
	    "camerashake",
	    "camerashakespeed",
	    "camerashakeamplitude",
	    "camerashakeroughness",
	    "cameraparallax",
	    "cameraparallaxamount",
	    "cameraparallaxdelay",
	    "cameraparallaxmouseinfluence" } },
    };
    caps["objects"] = {
	{ "rendered", { "image", "text", "particle", "sound", "light", "model", "camera", "sprite", "shape" } },
	{ "groups", true },
	// shapes are effect-only layers: their last effect paints straight into the frame (DIRECTDRAW)
	{ "parsedOnly", json::array () },
	{ "rotation", "xyz" },
	{ "customSortOrder", true },
    };
    caps["effects"] = {
	{ "fbos", { "scale", "format", "fit", "width", "height", "clear", "uvs", "conditions", "unique" } },
	{ "passBind", true },
	{ "usershadervalues", true },
	{ "commands", { "copy", "swap" } },
	{ "compose", true },
	{ "passConditions", true },
	{ "liveVisibility", true },
    };
    caps["text"] = {
	{ "multiline", true },   { "shaping", true },
	{ "utf8", true },        { "wrapping", true },
	{ "systemFonts", true }, { "fontFallback", true },
	{ "effects", true },     { "styles", { "background", "outline", "shadow", "blur", "msdf" } },
	{ "fontShader", true },  { "colourGlyphs", true },
    };
    // Every name the particle code handles: wallpapers using any other part are reported as
    // partly supported, so keep these lists in step with CParticle and ObjectParser.
    caps["particles"] = {
	{ "audioResponse", true },
	{ "emitters", { "boxrandom", "sphererandom", "layerimage" } },
	{ "initializers",
	  { "colorrandom", "sizerandom", "alpharandom", "lifetimerandom", "velocityrandom", "rotationrandom",
	    "angularvelocityrandom", "turbulentvelocityrandom", "mapsequencearoundcontrolpoint",
	    "mapsequencebetweencontrolpoints", "hsvcolorrandom", "colorlist", "inheritcontrolpointvelocity",
	    "inheritinitialvaluefromevent", "remapinitialvalue" } },
	{ "operators",
	  { "movement",
	    "angularmovement",
	    "alphafade",
	    "sizechange",
	    "alphachange",
	    "colorchange",
	    "turbulence",
	    "vortex",
	    "vortex_v2",
	    "controlpointattract",
	    "oscillatealpha",
	    "oscillatesize",
	    "oscillateposition",
	    "capvelocity",
	    "reducemovementnearcontrolpoint",
	    "maintaindistancetocontrolpoint",
	    "maintaindistancebetweencontrolpoints",
	    "boids",
	    "collisionplane",
	    "collisionsphere",
	    "collisionbounds",
	    "collisionbox",
	    "remapvalue",
	    "inheritvaluefromevent" } },
	{ "renderers", { "sprite", "spritetrail", "rope", "ropetrail" } },
	{ "children", true },
	{ "events", true },
    };
    caps["shaders"] = {
	{ "textureSlots", 10 },           { "includeOnce", true },   { "conditionals", "own" },
	{ "floatAndStringCombos", true }, { "formatCombos", "all" },
    };
    caps["textures"] = {
	{ "formats",
	  { "rgba8888", "rgb888", "rgb565", "dxt1", "dxt3", "dxt5", "rg88", "r8", "rg1616f", "r16f", "bc7",
	    "rgba1010102", "rgba16161616f", "rgb161616f" } },
	{ "containers", { "TEXV0005", "TEXV0004" } },
	{ "videoTextures", true },
	{ "spriteSheets", true },
	{ "volumes", true },
	{ "sourceImages", { "png", "jpg", "bmp", "tga", "gif" } },
	{ "resolution", { "full", "half" } },
    };
    caps["animation"] = {
	{ "modes", { "loop", "mirror", "single" } },
	{ "handles", true },
	{ "step", true },
	{ "wraploop", true },
	{ "relative", true },
	{ "startpaused", true },
	{ "events", "internal" },
    };
    caps["propertyTypes"] = { "color",        "bool", "slider",    "combo",        "text", "textinput",
			      "scenetexture", "file", "directory", "usershortcut", "group" };
    caps["parsedOnlyPropertyTypes"] = json::array ();
    // scenetexture: the chosen file fills the material's usertextures slot of that name
    caps["userTextures"] = {
	{ "images", true }, { "gif", true }, { "video", true }, { "keepAspect", "crop (inferred; not for videos)" }
    };
    caps["scripting"] = {
	{ "engine", "quickjs" },
	{ "baseClasses", "shipped" },
	{ "localeFormatting", true },
	{ "cursorEvents", true },
	{ "sceneMutation", true },
	{ "audioBuffers", true },
	{ "persistentLocalStorage", true },
    };
    caps["audio"] = { { "spectrumBands", { 16, 32, 64 } }, { "stereo", true }, { "soundLayers", "basic" } };
    caps["video"] = { { "player", "mpv" }, { "fitModes", true } };
    caps["web"] = {
	{ "browser", "cef" },
	{ "api",
	  { "wallpaperPropertyListener", "wallpaperRegisterAudioListener", "wallpaperRegisterMediaStatusListener",
	    "wallpaperRegisterMediaPropertiesListener", "wallpaperRegisterMediaThumbnailListener",
	    "wallpaperRegisterMediaPlaybackListener", "wallpaperRegisterMediaTimelineListener",
	    "wallpaperRequestRandomFileForProperty", "userDirectoryFilesAddedOrChanged", "userDirectoryFilesRemoved",
	    "setPaused", "applyGeneralProperties" } },
    };
    caps["models3d"] = {
	{ "meshes", true },
	{ "perspectiveCamera", true },
	{ "lights", "four-point" },
	{ "lightKinds", { "point", "lpoint", "lspot", "ltube", "ldirectional" } },
	{ "cameraPaths", true },
	{ "cameraLayers", true },
	// a camera layer plays its own paths (its "path" file), sequential or random
	{ "cameraLayerPaths", true },
	{ "cameraFade", "inferred" },
	{ "fog", true },
	{ "transparentSorting", true },
	{ "msaa", { 1, 2, 4, 8 } },
	{ "sprites", true },
	{ "skinning", "cpu" },
	{ "reflection", "previous-frame" },
	{ "volumetrics", { "lpoint", "lspot" } },
	{ "shadows", { "spot", "directional", "point" } },
	{ "cookies", true },
	{ "scriptModels", true },
	{ "cursorEvents", true },
	{ "flatPerspective", "inferred" },
    };
    caps["puppets"] = { { "staticMesh", true },
			{ "animation", true },
			{ "fades", true },
			{ "animationEvents", true },
			{ "scriptLayers", true },
			{ "scriptBones", "inferred" },
			{ "modelVersions", { 13, 17, 19, 21, 23 } },
			{ "physics", "inferred" },
			{ "hitBoxes", "inferred" },
			{ "inverseKinematics", false },
			{ "attachments", false },
			{ "clippingMasks", false },
			{ "morphs", false } };
    caps["layouts"] = {
	{ "modes", { "independent", "span", "duplicate" } },
	{ "splits", true },
	{ "mirror", true },
	{ "screenAudio", true },
	// span is chosen at start (--screen-span); the others change live
	{ "live", { "independent", "duplicate" } },
    };
    caps["playbackRules"] = {
	{ "actions", { "run", "mute", "pause", "pauseall", "stop" } },
	{ "rules", { "focus", "maximized", "fullscreen", "audio", "onbattery", "sleep" } },
	// what each rule needs to see windows and displays
	{ "detection",
	  { { "focus", { "hyprland" } },
	    { "maximized", { "hyprland" } },
	    { "fullscreen", { "hyprland", "wlr-foreign-toplevel", "x11" } },
	    { "sleep", { "hyprland" } },
	    { "lock", { "hyprland" } },
	    // application rules' window conditions (focused, maximized, fullscreen) need the window list
	    { "appRuleWindows", { "hyprland" } } } },
	// what each rule does with each action, as Wallpaper Engine decodes them (other actions act as run;
	// audio's pause and sleep's mute pause every screen)
	{ "honoured",
	  { { "focus", { "run", "mute", "pause", "pauseall" } },
	    { "maximized", { "run", "mute", "pause", "pauseall", "stop" } },
	    { "fullscreen", { "run", "mute", "pause", "pauseall", "stop" } },
	    { "audio", { "run", "mute", "pause", "pauseall" } },
	    { "onbattery", { "run", "pause", "pauseall", "stop" } },
	    { "sleep", { "run", "mute", "pause", "pauseall", "stop" } } } },
	{ "appRules",
	  { { "conditions", { "running", "focused", "maximized", "fullscreen", "playingaudio" } },
	    { "actions", { "mute", "pause", "pauseall", "stop", "loadwallpaper", "loadplaylist", "loadprofile" } } } },
	{ "fpsUnlimited", true },
	{ "processPriority", { "normal", "belownormal" } },
    };
    caps["playlists"] = {
	{ "modes", { "timer", "logon", "daytime", "dayofweek", "never" } },
	{ "order", { "random", "sorted" } },
	{ "settings", { "delay", "videosequence", "updateonpause", "beginfirst", "playintro" } },
	{ "itemPresets", true },
	{ "state", true },
	// playlists play on screens of their own, not on a span
	{ "span", false },
	{ "transitions", true },
    };
    // Wallpaper Engine's transitions, drawn with the shader it ships; -2 holds the old picture
    caps["transitions"] = {
	{ "ids", { "fade",           "mosaic",
		   "diffuse",        "horizontal slide",
		   "vertical slide", "horizontal fade",
		   "vertical fade",  "clouds",
		   "burnt paper",    "circular",
		   "zipper",         "door",
		   "lines",          "zoom",
		   "drip",           "pixelate",
		   "bricks",         "paint",
		   "fade to black",  "twister",
		   "black hole",     "crt",
		   "radial wipe",    "glass shatter",
		   "bullets",        "ice",
		   "boilover" } },
	{ "special", { "none", "random", "-2" } },
	{ "browse", true },
    };
    // Wallpaper Engine's own options, set like properties (per screen with "screen <name> set")
    caps["engineProperties"] = { "alignment",  "alignmentposition",
				 "alignmentx", "alignmenty",
				 "alignmentz", "alignmentfliph",
				 "rate",       "volume",
				 "wec_e",      "wec_brs",
				 "wec_con",    "wec_sa",
				 "wec_hue",    "wcc_v",
				 "wcc_amt",    "cameraparallax",
				 "wpebars" };
    caps["userShortcuts"] = true;
    caps["led"] = false;

    return caps.dump (2);
}
