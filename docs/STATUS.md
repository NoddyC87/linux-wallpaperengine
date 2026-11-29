# What works

This fork aims to render wallpapers the way Wallpaper Engine 2.8.42 does on Windows. This page
says what works today, what works only in part and what is missing. For the exact list a build
supports, run `linux-wallpaperengine --capabilities` (JSON, meant for front ends).

"Works" means the feature is implemented and compared with test renders. A few behaviours had to be
worked out from the files Wallpaper Engine ships rather than seen on Windows; they are noted below
and may differ in small ways.

Tested on Arch Linux with Hyprland, on Intel HD 530, Intel UHD and NVIDIA Quadro P620 graphics.

## Wallpaper types

| Type | State |
|---|---|
| Scene | Works, 2D and 3D |
| Video | Works (anything mpv plays) |
| Web | Works, including the page API (properties, audio, media, pause, user folders) |
| Picture and GIF | Works |
| Presets | Property values work; display options in a preset (alignment, colour) are left to the front end |
| Application (`.exe`) | Not supported: these are Windows programs |

## Scenes

- **Works:** cameras (orthographic and perspective), parallax, camera shake, zoom, clear colour,
  fit modes (cover, fit, stretch, free, zoom) with alignment and mirroring, colour adjustments and
  lookup-table filters, bloom (normal and HDR), HDR scenes drawn for normal screens.
- **Layers:** image, text, particle, sound, model, light, camera, sprite, group, shape and puppet
  layers (a shape is an effect-only layer: its last effect paints straight into the picture, as in
  Wallpaper Engine); anchors, parenting, sort order, visibility, alignment pivots.
- **User textures:** a `scenetexture` setting puts the chosen picture or GIF into the material's
  user texture slot of that name, cut to the layer's shape with `keepaspect` (a crop: worked out,
  not seen on Windows). Videos chosen as a scene texture are not read yet.
- **Animation:** keyframe curves, loop, mirror and single modes, bindings to properties and scripts.
- **Partial:** `fit` and `free` leave the bars empty where Windows can draw layers that reach past
  the scene. Wind and gravity scene settings are read but not used. Scenes are not paused with a
  fade.
- **Worked out from the shipped files:** `camerafade`.
- **Missing:** the animation `random` option (what it does on Windows is not known).

## Effects, shaders and textures

- **Works:** the full effect pipeline (render targets, conditions, swap, compose, live switching),
  exact blend modes, every texture format, all 45 effects that ship with Wallpaper Engine.
  125 of the 127 shipped shader programs compile.
- **Partial:** some render-target formats fall back to 8-bit; array uniforms cannot be set from a
  material; material functions called from scripts do nothing.

## Text

- **Works:** UTF-8, shaping, system fonts with fallbacks (colour emoji too), wrapping, row limits,
  ellipsis, and the shipped font shader (outline, blur, shadow, background).
- **Partial:** a wallpaper that asks for a Windows font gets the nearest installed one, so lines may
  wrap differently. Layout settings are fixed when the wallpaper loads.

## Particles

- **Works:** all three emitters, nearly every initializer and operator, child systems, events,
  collisions with planes and spheres, ropes and trails, audio response.
- **Missing:** collisions with quads and models, `positionoffsetrandom`.
- **Partial:** control points do not follow angles or parent control points; the image emitter
  emits evenly instead of following the picture.

## SceneScript

- **Works:** Wallpaper Engine's own script classes and modules, most of the scene and layer API,
  cursor and media events, timers, persistent local storage, clocks and dates in your locale.
- **Partial:** scripts run on QuickJS rather than V8, so rare language features may differ. Writable
  scene settings such as camera and light colours are stored but some have no effect yet.
- **Missing:** `requestFeatures`, `mediaStatusChanged`, attachment and blend-shape methods.

## Audio, sound and video

- **Works:** a stereo 64-band spectrum for audio-reactive wallpapers, choice of audio source, gain
  and noise gate, sound layers with Wallpaper Engine's volume and playback rules, video fit modes and
  looping.
- **Missing:** sounds placed in space.
  Video letterbox bars are black.

## 3D and puppets

- **Works:** models, point, spot, tube and directional lights, shadows, fog, volumetric light,
  reflections, anti-aliasing; all ten built-in 3D wallpapers render. Puppets play their skeletons,
  animations and animation layers, with bone physics and hit boxes.
- **Partial:** shadows are cast from each model's plain shape. Camera layers play their own paths
  (sequential or random); whether Wallpaper Engine eases between their keys or blends from one
  path to the next is not known, so keys are followed as written and paths change at their end.
- **Missing:** puppet attachments, morph targets (blend shapes), clipping masks and inverse
  kinematics. No wallpaper using them has been found to test against.
- **Performance:** 3D scenes with shadows and volumetrics are heavy on older integrated graphics.

## Running the renderer

- **Works:** one wallpaper per screen, one spanned across screens, or one duplicated on every
  screen (Wallpaper Engine's three layouts), screens split into parts with a wallpaper each,
  mirroring and sound on or off per screen, frame limit (0 for none), the
  [control socket](CONTROL.md) for switching wallpapers and settings live, fractional display
  scaling on Wayland.
- **Playback rules:** all of Wallpaper Engine's (focus, maximised, fullscreen, other applications'
  sound, battery, display sleep) with its outcomes (mute, pause, pause all, stop) and order of
  precedence, application rules, and a pause while the session is locked. On Hyprland a screen
  counts as covered by a tiled, maximised or fullscreen window; focus, maximised, sleep and lock
  need Hyprland, fullscreen works on any compositor with the wlr toplevel protocol and on X11.
- **Playlists:** Wallpaper Engine's five modes (timer, logon, time of day, day of the week, never),
  random order without repeats or sorted order, change at the end of a video, change while paused,
  begin with the first item, an intro that plays once, and an item's own property values. A
  playlist keeps its place and timer between runs (`--playlist-state`), and the time the program
  was closed counts. Playlists come from a JSON file (`--screen-playlist`), from Wallpaper
  Engine's `config.json` (`--playlist <name>`), or over the control socket; application rules can
  load one.
- **Transitions:** all 27 of Wallpaper Engine's (fade, mosaic, diffuse, slides, clouds, burnt paper,
  door, bricks, CRT, glass shatter, boilover and the rest), drawn with the shader it ships, plus
  random from a pool and "hold the old picture until the new one is ready". Playlists use their own;
  wallpapers opened over the control socket use `--browse-transition`. The new wallpaper gets up to
  three seconds to be ready (half a second for web pages) before the transition starts. Glass
  shatter's camera and the transitions' timing curve are worked out, not seen on Windows. A paused
  screen changes without a transition.
- **Partial:** while only some screens are paused, a scene on a paused screen keeps its clock and
  sounds running and catches up when it plays again (video wallpapers do pause). The `fps` limit
  covers every wallpaper type, where Wallpaper Engine limits only scenes. A spanned wallpaper cannot
  play a playlist. Parts of a split screen share the screen's playback rules, and screenshots
  of a split screen show its first part. Duplicate and split layouts need Wayland.
- **Not in the renderer:** a Workshop browser, hotkeys, screensaver
  mode and RGB lighting. These belong to a front end.
