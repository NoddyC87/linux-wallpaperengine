<p align="center">
	<a href="https://github.com/NoddyC87/linux-wallpaperengine/blob/main/LICENSE"><img src="https://img.shields.io/github/license/NoddyC87/linux-wallpaperengine" /></a>
	<a href="https://github.com/NoddyC87/linux-wallpaperengine/actions?query=branch%3Amain"><img src="https://img.shields.io/github/actions/workflow/status/NoddyC87/linux-wallpaperengine/cmake.yml?branch=main" /></a>
</p>

# 🖼️ Linux Wallpaper Engine (NoddyC87 fork)

Bring **Wallpaper Engine**-style live wallpapers to Linux! This project allows you to run animated wallpapers from Steam’s Wallpaper Engine right on your desktop.

This is a fork of [Almamu/linux-wallpaperengine](https://github.com/Almamu/linux-wallpaperengine). It aims at
**parity with Wallpaper Engine 2.8.42 on Windows**: wallpapers should look and behave as they do there. Everything
upstream built is still here; the fork adds the features below. [`docs/STATUS.md`](docs/STATUS.md) says what works
and what is still missing.

> ⚠️ This project is not affiliated with Wallpaper Engine or Valve. You need your own copy of Wallpaper Engine from
> Steam: its assets are read from your Steam install at run time and are never part of this repository.

## ✨ What this fork adds

**Wallpapers that now work**
- **3D scenes:** perspective cameras, compiled models, point, spot, tube and directional lights, shadows, fog,
  volumetric light, reflections, anti-aliasing and camera paths (all ten built-in 3D wallpapers render).
- **Animated puppets:** skeletons, animations and animation layers, bone physics and hit boxes.
- **SceneScript:** Wallpaper Engine's own script classes, most of the scene and layer script API, cursor and media
  events, persistent local storage and locale-aware clocks and dates.
- **Web wallpapers:** the page API (properties, audio, media, pause, user folders).
- **HDR scenes**, picture and GIF wallpapers, and settings presets.

**Closer to Windows**
- **Text:** UTF-8, shaping, system fonts and fallbacks (colour emoji too), wrapping, and the shipped font shader
  (distance fields, outline, blur, shadow, background).
- **Particles:** nearly every emitter, initializer and operator with the engine's maths, child systems, events,
  collisions, ropes and trails.
- **Effects and materials:** the full effect pipeline (conditions, render targets, swap, compose, live switching),
  exact blend modes, every texture format, colour and lookup-table filters, bloom; all 45 shipped effects.
- **Animation:** keyframe curves, bindings and playback modes as the engine solves them.
- **Fit modes:** cover, fit, stretch, free and zoom with alignment, plus mirroring and colour adjustments.
- **Audio:** a stereo 64-band spectrum like Wallpaper Engine's, audio source, gain and noise gate, and sound layers
  with the engine's volume and playback rules.

**Performance and integration**
- Scenes are drawn at the size the screens show them (as Wallpaper Engine does), not at their own size.
- Fractional display scaling on Wayland draws exactly the screen's pixels.
- A control socket switches wallpapers and changes settings on a running renderer ([`docs/CONTROL.md`](docs/CONTROL.md)).
- `--capabilities` reports what the build supports, for front ends.
- A conformance harness renders scenes repeatably and compares them with stored frames.

**Status:** most of what scenes, videos and web pages use renders; a few behaviours were worked out from the files
Wallpaper Engine ships rather than seen on Windows. Wallpaper Engine's playback rules, layouts and playlists are in the
renderer; its app features (the Workshop browser, hotkeys, screensaver) belong to a front end. Details in [`docs/STATUS.md`](docs/STATUS.md). Tested on Arch Linux with
Hyprland, on Intel HD 530, Intel UHD and NVIDIA Quadro P620 graphics.

---

## 📦 System Requirements

To compile and run this, you'll need:

- OpenGL 3.3 support (4.5 or newer for 3D scenes)
- CMake
- LZ4, Zlib
- SDL2
- FFmpeg
- X11 or Wayland
- Xrandr (for X11)
- GLFW3, GLEW, GLUT, GLM
- MPV
- PulseAudio
- FreeType, HarfBuzz, Fontconfig
- wayland-protocols (for Wayland)

Install the required dependencies on Ubuntu/Debian-based systems:

### Ubuntu 22.04
```bash
sudo apt-get update
sudo apt-get install build-essential cmake libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libgl-dev libglew-dev freeglut3-dev libsdl2-dev liblz4-dev libavcodec-dev libavformat-dev libavutil-dev libswscale-dev libxxf86vm-dev libglm-dev libglfw3-dev libmpv-dev mpv libmpv1 libpulse-dev libpulse0 libfreetype-dev libharfbuzz-dev libfontconfig-dev wayland-protocols libwayland-dev
```

### Ubuntu 24.04
```bash
sudo apt-get update
sudo apt-get install build-essential cmake libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libgl-dev libglew-dev freeglut3-dev libsdl2-dev liblz4-dev libavcodec-dev libavformat-dev libavutil-dev libswscale-dev libxxf86vm-dev libglm-dev libglfw3-dev libmpv-dev mpv libmpv2 libpulse-dev libpulse0 libfreetype-dev libharfbuzz-dev libfontconfig-dev wayland-protocols libwayland-dev
```

### Alt linux
```bash
sudo epm update
sudo epm install gcc-c++ make cmake libXrandr-devel libXinerama-devel libXcursor-devel libXi-devel libGL-devel libGLEW-devel freeglut-devel libSDL2-devel liblz4-devel libavcodec-devel libavformat-devel libavutil-devel libswscale-devel libXxf86vm-devel libglm-devel libglfw3-devel libmpv-devel mpv libpulseaudio-devel libpulseaudio libfreetype-devel libharfbuzz-devel fontconfig-devel wayland-protocols libpng-devel libffi-devel libswresample-devel libgmpxx-devel
```

Install the required dependencies on RHEL/Fedora-based systems:

### Fedora 42
```bash
sudo dnf update
sudo dnf install gcc g++ cmake libXrandr-devel libXinerama-devel libXcursor-devel libXi-devel mesa-libGL-devel glew-devel freeglut-devel SDL2-devel lz4-devel ffmpeg ffmpeg-free-devel libXxf86vm-devel glm-devel glfw-devel mpv mpv-devel pulseaudio-libs-devel gmp-devel freetype-devel harfbuzz-devel fontconfig-devel wayland-devel wayland-protocols-devel
```

---

## 🐧 Arch Linux Users

Build and install this fork's package, `linux-wallpaperengine-noddyc87-git`, with the PKGBUILD in the repository. It
provides and conflicts with `linux-wallpaperengine` and `linux-wallpaperengine-git`:

```bash
git clone https://github.com/NoddyC87/linux-wallpaperengine.git
cd linux-wallpaperengine/packaging/archlinux
makepkg -si
```

Upstream's version is on the AUR as `linux-wallpaperengine-git`.

**Note:** You’ll still need assets from the official Wallpaper Engine (via Steam). See below for details.

---

## 🚀 Getting Started

### 1. Get Wallpaper Engine Assets

You **must own and install Wallpaper Engine** via Steam. This provides the required assets used by many backgrounds.

Right now the application will automatically detect everything for you as long as the official Wallpaper Engine is installed
in one of these locations:

```
~/.steam/steam/steamapps/common
~/.local/share/Steam/steamapps/common
~/.var/app/com.valvesoftware.Steam/.local/share/Steam/steamapps/common
~/snap/steam/common/.local/share/Steam/steamapps/common
```

> ✅ If Wallpaper Engine is installed in one of these paths, the assets will be detected automatically!

---

#### ❗ If Assets Aren’t Found Automatically

If the assets are not detected automatically, you'll see a message like this:
```
Cannot find a valid assets folder, resolved to 'assets'
```

You can copy the `assets` folder manually:

1. In Steam, right-click **Wallpaper Engine** → **Manage** → **Browse local files**
2. Copy the `assets` folder
3. Paste it into the same folder where the `linux-wallpaperengine` binary is located (build/output if you followed the build instructions)

Another option is to specify the path manually with the `--assets-dir` option, like this:
```bash
linux-wallpaperengine --assets-dir /path/to/assets
```
---

### 2. Build from Source

> ⚠️ If you installed the Arch package mentioned before, you can skip this step.

Clone the repo:

```bash
git clone --recurse-submodules https://github.com/NoddyC87/linux-wallpaperengine.git
cd linux-wallpaperengine
```

Build it:

```bash
mkdir build && cd build
cmake -DCMAKE_BUILD_TYPE='Release' ..
make
```

Once the build process is finished, this should create a new `output` folder containing the app and all the required
support files to run.

---

## 🧪 Usage

Basic syntax:

```bash
linux-wallpaperengine [options] <background_id or path>
```

You can use either:
- A Steam Workshop ID (e.g. `1845706469`)
- A path to a background folder

---

### What about a GUI?

Implementing a GUI is out of scope for now.
There's a few developers that decided to focus on this and created their own.
If you're one of those developers, feel free to open an issue to get your project included here!

- [simple-linux-wallpaperengine-gui](https://github.com/Maxnights/simple-linux-wallpaperengine-gui) by @Maxnights
- [linux-wallpaper-engine](https://github.com/jagrat7/linux-wallpaper-engine) by @jagrat7
- [wallpaperengine-gui](https://github.com/MikiDevLog/wallpaperengine-gui) by @MikiDevLog
- [linux-wallpaperengine-controller for Noctalia Shell](https://noctalia.dev/plugins/linux-wallpaperengine-controller/) by @PaloMiku
- [waypaper](https://github.com/anufrievroman/waypaper) by @anufrievroman

### 🔧 Common Options

| Option | Description |
|--------|-------------|
| `--silent` | Mute background audio |
| `--volume <val>` | Set audio volume, 0-128 (default 15) |
| `--noautomute` | Don't mute when other apps play audio |
| `--no-audio-processing` | Disable audio reactive features |
| `--fps <val>` | Limit frame rate (0: no limit) |
| `--hwdec <mode>` | Set libmpv hardware decoding: `auto`, `nvdec-copy`, or `no` (default: `auto`) |
| `--window <XxYxWxH>` | Run in windowed mode with custom size/position |
| `--screen-root <screen>` | Set as background for specific screen |
| `--screen-span <screen-1>,<screen-2>,...` | Stretch a single wallpaper across multiple screens |
| `--bg <id/path>` | Assign a background to a specific screen (use after `--screen-root`/`--screen-span`) |
| `--scaling <mode>` | Wallpaper scaling: `stretch`, `fit`, `fill`, or `default` |
| `--clamp <mode>` | Set texture clamping: `clamp`, `border`, `repeat` |
| `--assets-dir <path>` | Set custom path for assets |
| `--screenshot <file>` | Save screenshot (PNG, JPEG, BMP) |
| `--screenshot-delay <frames>` | Minimum frames to wait before capturing; video wallpapers also wait for their first decoded frame |
| `--list-properties` | Show customizable properties of a wallpaper |
| `--set-property name=value` | Override a specific property |
| `--disable-mouse` | Disable mouse interaction |
| `--disable-parallax` | Disable parallax effect on backgrounds that support it |
| `--no-fullscreen-pause` | Prevent pausing while fullscreen apps are running |
| `--fullscreen-pause-only-active` | Wayland only: pause only when a fullscreen window is active |
| `--fullscreen-pause-ignore-appid <val>` | Wayland only: ignore fullscreen windows whose app_id contains `<val>` (repeatable) |

Options this fork adds (`--help` lists them all):

| Option | Description |
|--------|-------------|
| `--scaling <mode>` | Also `cover`, `free` (1:1) and `zoom`, with `--align-position`, `--align-x`, `--align-y`, `--align-zoom` |
| `--scene-resolution <mode>` | `screen` (default): draw scenes at the size the screens show them; `scene`: at the scene's own size; or a multiple of it |
| `--texture-resolution half` | Load textures at half resolution on weak GPUs |
| `--msaa x2\|x4\|x8`, `--shadows`, `--volumetrics`, `--reflection`, `--post-processing` | Quality settings for 3D and HDR scenes (defaults: x2, medium, medium, on, enabled) |
| `--playback-focus`, `--playback-maximized`, `--playback-fullscreen`, `--playback-audio`, `--playback-on-battery`, `--playback-sleep` | Wallpaper Engine's playback rules: `run`, `mute`, `pause`, `pauseall` or `stop` while another window has focus, a window covers a screen (on Hyprland: tiled, maximised or fullscreen), a fullscreen window has focus, another app plays sound, on battery, or every display is off. Defaults as in Wallpaper Engine (pause for maximised and fullscreen, stop for sleep), except that other apps' sound mutes unless `--noautomute` |
| `--layout independent\|duplicate`, `--clone-source <screen>` | Duplicate: every screen shows one screen's wallpaper |
| `--screen-split <screen>:<h\|v>:<position>` | Split a screen into parts `<screen>/L` and `<screen>/R` (repeatable, parts can be split again); give each part a wallpaper with `--screen-root <screen>/L --bg ...` |
| `--screen-mirror <screen>`, `--screen-audio-off <screen>` | Mirror one screen's wallpaper; keep one screen's wallpaper silent |
| `--app-rule <program>:<condition>:<action>[:<file>]` | A rule for one program (repeatable): conditions `running`, `focused`, `maximized`, `fullscreen`, `playingaudio`; actions `mute`, `pause`, `pauseall`, `stop`, `loadwallpaper`, `loadplaylist` (a playlist file), `loadprofile` |
| `--screen-playlist <file>` | Play a playlist (Wallpaper Engine's playlist JSON) on the screen of the preceding `--screen-root`, or in the window |
| `--browse-transition <json>` | Transition for wallpapers opened over the control socket: Wallpaper Engine's `{"transition": "0"-"26"\|"none"\|"random"\|"-2", "transitiontime": 1500}`; playlists use their own |
| `--playlist-state <file>` | Where playlists keep their place between runs (default `~/.local/state/linux-wallpaperengine/playlists.json`) |
| `--window-update-rate <ms>`, `--process-priority normal\|belownormal`, `--no-lock-pause` | How often state without events is checked; lower CPU and disk priority; keep playing behind the lock screen (it pauses by default) |
| `--audio-source`, `--audio-gain`, `--audio-threshold` | Which sound audio-reactive wallpapers follow, and how strongly |
| `--flip`, `--brightness`, `--contrast`, `--saturation`, `--hue`, `--lut`, `--playback-rate` | Display options |
| `--control-socket <path>` | Accept live commands (switch wallpaper, pause, mute, settings); see [`docs/CONTROL.md`](docs/CONTROL.md) |
| `--window-title <title>` | Title of the window in window mode (default `wallpaperengine`) |
| `--layer <layer>` | Wayland layer-shell layer for the wallpaper (default `bottom`) |
| `--capabilities` | Print what this build supports as JSON |
| `--deterministic`, `--time-step`, `--seed`, `--clock`, `--pointer` | Repeatable renders for testing |

---

### 💡 Examples

#### Run a background by ID
```bash
linux-wallpaperengine 1845706469
```

#### Run a background from a folder
```bash
linux-wallpaperengine ~/backgrounds/1845706469/
```

#### Assign backgrounds to screens with scaling
```bash
linux-wallpaperengine \
  --scaling stretch --screen-root eDP-1 --bg 2667198601 \
  --scaling fill --screen-root HDMI-1 --bg 2667198602
```

#### Stretch one wallpaper across multiple monitors
```bash
linux-wallpaperengine \
  --scaling fill --screen-span HDMI-A-1,DP-2,DP-3 --bg 1845706469
```

#### Run in a window
```bash
linux-wallpaperengine --window 0x0x1280x720 1845706469
```

#### Limit FPS to save power
```bash
linux-wallpaperengine --fps 30 1845706469
```

#### Take a screenshot
```bash
linux-wallpaperengine --screenshot ~/wallpaper.png 1845706469
```

`--screenshot-delay` sets the minimum number of rendered frames to wait before capturing. Video
wallpapers additionally wait until the video backend produced its first frame, so screenshots of
video backgrounds are not captured before anything was decoded.

This can be useful as output for pywal or other color systems that use images as basis to generate a set of colors
to apply to your system.

#### View and change properties
```bash
linux-wallpaperengine --list-properties 2370927443
```

The output includes all the relevant information for each of the different properties:
```
barcount - slider
	Description: Bar Count
	Value: 64
	Minimum value: 16
	Maximum value: 64
	Step: 1

bloom - boolean
	Description: Bloom
	Value: 0
frequency - combolist
	Description: Frequency
	Value: 2
		Possible values:
		16 -> 1
		32 -> 2
		64 -> 3

owl - boolean
	Description: Owl
	Value: 0
rain - boolean
	Description: Rain
	Value: 1
schemecolor - color
	Description: ui_browse_properties_scheme_color
	R: 0.14902 G: 0.23137 B: 0.4 A: 1
visualizer - boolean
	Description: <hr>Add Visualizer<hr>
	Value: 1
visualizercolor - color
	Description: Bar Color
	R: 0.12549 G: 0.215686 B: 0.352941 A: 1
visualizeropacity - slider
	Description: Bar Opacity
	Value: 1
	Minimum value: 0
	Maximum value: 1
	Step: 0.1

visualizerwidth - slider
	Description: Bar Spacing
	Value: 0.25
	Minimum value: 0
	Maximum value: 0.5
	Step: 0.01
```

Any of these values can be modified with the --set-property switch. Say you want to enable the bloom in this background, you would do so like this:
```
linux-wallpaperengine --set-property bloom=1 2370927443
```

---

## 🧭 Status, control and testing

- [`docs/STATUS.md`](docs/STATUS.md): what works, what works in part and what is missing.
- [`docs/CONTROL.md`](docs/CONTROL.md): the control socket (`--control-socket`), which switches
  wallpapers, pauses, mutes and changes settings on a running renderer.
- `--capabilities` prints what the build supports as JSON, for front ends.
- Unit tests: configure with `-DBUILD_TESTING=1`, build the `tests` target, then run `output/tests` from the
  build folder.
- [`tools/conformance`](tools/conformance/README.md): repeatable test renders (`--deterministic`)
  compared with stored frames, for contributors.

## 🧪 Wayland & X11 Support

- **Wayland**: Works with compositors that support `wlr-layer-shell-unstable`. Uses `xdg-output-unstable-v1` for accurate monitor positioning (required for `--screen-span`).
- **X11**: Requires XRandr. Use `--screen-root <screen_name>` (as shown in `xrandr`).

> ⚠ For X11 users: Currently doesn't work if a compositor or desktop environment (e.g. GNOME, KDE, Nautilus) is drawing the background.

---

## 🌈 Example Backgrounds

![example1](docs/images/example.gif)
![example2](docs/images/example2.gif)

Want to see more examples of backgrounds that work? Head over to the [project's website](https://wpengine.alma.mu/#showcase)

## 🪲 Common issues
### Black screen when setting as screen's background
This can be caused by a few different things depending on your environment and setup.

### X11
Common symptom of a compositor drawing to the background which prevents Wallpaper Engine from being properly visible.
The only solution currently is disabling the compositor so Wallpaper Engine can properly draw on the screen

### NVIDIA
Some users have had issues with GLFW initialization and other OpenGL errors. These are generally something that's
worth reporting in the issues. Sometimes adding this variable when running Wallpaper Engine helps and/or solves
the issue:
```bash
__GL_THREADED_OPTIMIZATIONS=0 linux-wallpaperengine
```

We'll be looking at improving this in the future, but for now it can be a useful workaround.

---

## 🙏 Special Thanks

- [Alexis Maiquez (Almamu)](https://github.com/Almamu) and the [upstream contributors](https://github.com/Almamu/linux-wallpaperengine/graphs/contributors),
  who built the engine this fork extends.
- [Haberno/linux-wallpaperengine](https://github.com/Haberno/linux-wallpaperengine), consulted as a reference while
  planning the 3D work.
- [msdfgen](https://github.com/Chlumsky/msdfgen), [HarfBuzz](https://harfbuzz.github.io/), [QuickJS](https://bellard.org/quickjs/),
  [glslang and SPIRV-Cross](https://github.com/KhronosGroup), [KISS FFT](https://github.com/mborgerding/kissfft),
  [stb](https://github.com/nothings/stb), [nlohmann/json](https://github.com/nlohmann/json),
  [argparse](https://github.com/p-ranav/argparse) and [Catch2](https://github.com/catchorg/Catch2).

- [RePKG](https://github.com/notscuffed/repkg) – for texture flag insights
- [RenderDoc](https://github.com/baldurk/renderdoc) – the best OpenGL debugger out there!
