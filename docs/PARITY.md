# Feature parity matrix

This file tracks how closely this project matches Wallpaper Engine 2.8.42 for Windows. It covers
the renderer in this repository (`src/WallpaperEngine/`) and the front-end app, which lives in a
separate repository. It is the single list of what exists, what is missing and which phase of the
plan will deliver it.

## Status legend

| Status | Meaning |
|---|---|
| `missing` | Not implemented. |
| `partial` | Some of the behaviour exists, or it exists as our own approximation. The note says what is lacking. |
| `done` | Implemented and believed to match, but not yet compared with a Windows capture. |
| `verified` | Implemented and matches a capture taken from the Windows app. No row is `verified` yet because no captures exist. |
| `inferred` | Implemented from indirect evidence (shipped shaders, JSON files, documentation). Needs a capture to confirm. |
| `excluded` | Deliberately not planned. The note gives the reason. |

A note that says "unchecked" means the status was not settled by reading the code and should be
confirmed when the row's phase starts.

## Phases

| Phase | Scope |
|---|---|
| F0b | Conformance harness, capability report, control protocol v2, OpenGL 4.5 context |
| R1 | Scene core and layer model |
| R2a | Shader front end, builtin uniforms, texture container |
| R2b | Effect executor, materials, blending, bloom, colour filter |
| R3 | Text |
| R4 | Particles |
| R5a | SceneScript |
| R5b | Audio, sound, video, web |
| R6a | 3D core |
| R6b | Lighting, shadows, volumetrics, reflection |
| R6c | HDR scenes: float targets and the HDR bloom chain |
| R7 | Puppets and character animation |
| A1a | Engine daemon, monitors, playback rules |
| A1b | Playlist engine and the 27 transitions |
| A2 | App: Installed tab, property panel, presets |
| A3 | App: Workshop and Discover |
| A4 | App: playlists, displays, settings, hotkeys, tray |
| A5 | System integration and LED output through OpenRGB |
| A6 | Release |
| O1 | Optional, unscheduled: application wallpapers |
| O2 | Optional, unscheduled: mobile companion |
| O3 | Optional, unscheduled: scene editor |

## How to update

- Change a row's status in the same commit that changes the behaviour. Keep the note to one short line.
- Add a row when a feature is found that has none. Give it a phase, or list it under "Optional stages" or "Excluded" with a reason.
- Move a row to `verified` only when a Windows capture exists and the conformance run compares against it. Name the capture in the note.
- Use `inferred` when the implementation rests on indirect evidence, and say which capture would settle it.
- Recount the summary table at the end after any change to the rows.
- Use public names only: JSON keys, uniform names, effect names, configuration keys.

---

## 1. Wallpaper types and loading

| Feature | Status | Phase | Notes |
|---|---|---|---|
| Scene wallpaper from a loose `scene.json` folder | done | R1 | |
| Scene wallpaper from `scene.pkg` | done | R1 | |
| Package version gate (reject versions above 24) | partial | R1 | Versions above 24 load with a warning instead of being refused |
| Video wallpaper | done | R5b | Played through mpv |
| Web wallpaper from local `index.html` | done | R5b | Embedded Chromium |
| Web wallpaper from a URL (`http://`, `https://`, `www.`) | partial | R5b | unchecked |
| Image wallpaper (`.png .bmp .jpeg .jpg .jfif`) | done | R1 | Shown through a one-layer scene; `picture.png` can also be opened directly |
| GIF wallpaper loaded through the built-in GIF scene template | done | R1 | Uses the template shipped with Wallpaper Engine; frames are held uncompressed (1 GiB cap) |
| Application wallpaper (`.exe`) | missing | O1 | Optional stage |
| Wallpaper type chosen by file extension | done | R1 |  |
| `project.json` core keys (`file`, `title`, `type`, `general.properties`, `workshopid`) | done | R1 | |
| `project.json` `type` compared without regard to case | done | R1 | `type` is not consulted |
| `general.supportsaudioprocessing` gate | partial | R5b | Parsed; gating unchecked |
| Preset projects (`preset` + `dependency`) resolved by the renderer | partial | R1 | Property values apply; the display keys (`alignment*`, `wec_*`, `rate`) are still applied by the front end |
| Lenient JSON for scene files (comments, trailing commas) | done | R2b | `project.json`, effect, material and model files accept comments and a comma after the last element |
| Strict JSON for configuration files | missing | R1 | |
| Duplicate JSON keys: last one wins | done | R1 |  |
| Shared asset folder lookup after the project folder | done | R1 | `--assets-dir` |
| Per-type default properties merged with stored user values | partial | A2 | Done by the front end, not the renderer |
| Reload in place when the new wallpaper has the same type | done | F0b | Control verb `open`; the front end still restarts until A1a |
| Close and recreate when the type differs, without restarting | partial | F0b | Works for scene and video; a web wallpaper opened after another web wallpaper is unchecked |
| Lazy compilation of source textures and models | partial | O3 | Textures: PNG, JPEG, BMP, TGA and GIF files are read when no `.tex` exists. Models: missing |
| Run as screensaver | missing | A5 | |

## 2. Scene and camera

Keys of the `general` block of `scene.json`, then camera and fit behaviour.

| Feature | Status | Phase | Notes |
|---|---|---|---|
| `orthogonalprojection` `width` / `height` | done | R1 | |
| `orthogonalprojection` `auto` | done | R1 | First image layer gives the size and is centred |
| `orthogonalprojection` absent means perspective | done | R6a | Also `null` and zero sizes. A 3D scene is drawn at the size of the screen |
| `camera` `center` / `eye` / `up` | done | R6a | The camera of a 3D scene. Not applied to 2D scenes: a reference capture shows the stored eye does not move them |
| `clearcolor` | done | R1 | Read every frame, so a bound colour changes live |
| `clearenabled` | done | R1 |  |
| `ambientcolor` | done | R1 | Passed to shaders |
| `skylightcolor` | done | R1 | Passed to shaders |
| `bloom` | done | R2b | The shipped standard chain, drawn after every layer |
| `bloomstrength` | done | R2b |  |
| `bloomthreshold` | done | R2b |  |
| `bloomtint` | done | R2b | Conformance scene `micro-bloom` |
| `hdr` | done | R6c | The scene, its layers and effect targets "in the format of the screen" hold 16-bit float colours; materials are built with `HDR`; the glow is the HDR chain; colours are cut off at white when shown |
| `bloomhdrstrength` | inferred | R6c | Divided by the root of the number of halvings plus one: Windows divides by a number of that kind that is not decoded; this one comes closest to pictures made on Windows |
| `bloomhdrthreshold` | done | R6c |  |
| `bloomhdrfeather` | done | R6c | The gentle start below and above the threshold, as decoded |
| `bloomhdrscatter` | done | R6c |  |
| `bloomhdriterations` | done | R6c | As many halvings as fit into the picture, eight at most |
| `zoom` | done | R1 |  |
| `camerafade` | missing | R1 | Parsed; what it changes is not known yet (needs a capture) |
| `camerashake` | inferred | R1 | Formula implemented; direction of travel needs a capture |
| `camerashakespeed` | inferred | R1 |  |
| `camerashakeamplitude` | inferred | R1 |  |
| `camerashakeroughness` | inferred | R1 |  |
| `cameraparallax` | done | R1 |  |
| `cameraparallaxamount` | done | R1 |  |
| `cameraparallaxdelay` | done | R1 |  |
| `cameraparallaxmouseinfluence` | done | R1 |  |
| `customsortorder` | inferred | R1 | Layers are drawn by `sortorder`; ascending assumed |
| `refreshdelay` | partial | R1 | Parsed, not honoured |
| `precache` | partial | R1 | Parsed, not honoured |
| `spritesheetrefreshsync` | partial | R1 | Parsed, not honoured |
| `version` | missing | R1 | Stored only on Windows |
| `norecompile` | missing | O3 | Asset recompile switch |
| `gravitydirection` | partial | R1 | Parsed; used by particles in R4 |
| `gravitystrength` | partial | R1 | Parsed; used by particles in R4 |
| `windenabled` | partial | R1 | Parsed; used by particles in R4 |
| `winddirection` | partial | R1 | Parsed; used by particles in R4 |
| `windstrength` | partial | R1 | Parsed; used by particles in R4 |
| `fov` | done | R6a | Vertical angle of a 3D scene, kept between 0.1 and 179.9 degrees |
| `perspectiveoverridefov` | inferred | R6a | The angle of view for layers with `perspective` in a flat scene (default 95): the eye stands where it sees the whole height of the scene, and looks at its middle. Unchecked against Windows |
| `nearz` | done | R6a | 3D scenes; 2D scenes have a fixed range, as on Windows |
| `farz` | done | R6a | 3D scenes; 2D scenes have a fixed range, as on Windows |
| `transparentsorting` | inferred | R6a | 3D scenes: blended layers (particles, translucent or additive materials) after the others, farthest first by their own origin. That "farthest first" is the direction, and which layers count as blended, are inferred |
| `fogdistance` | done | R6a | On or off is read when a layer is loaded; the other values follow user properties live |
| `fogdistancecolor` | done | R6a |  |
| `fogdistancestart` | done | R6a |  |
| `fogdistanceend` | done | R6a |  |
| `fogdistancestartdensity` | done | R6a |  |
| `fogdistanceenddensity` | done | R6a |  |
| `fogheight` | done | R6a | On or off is read when a layer is loaded; the other values follow user properties live |
| `fogheightcolor` | done | R6a |  |
| `fogheightstart` | done | R6a |  |
| `fogheightend` | done | R6a |  |
| `fogheightstartdensity` | done | R6a |  |
| `fogheightenddensity` | done | R6a |  |
| `lightconfig` | done | R6b | Counts per kind and how many have shadows or cookies; numbers past what a field holds wrap, as on Windows; without shadows the shadow counts are none and lights with shadow and cookie count as cookie lights |
| Orthographic near/far fixed at plus and minus 2000 | done | R1 |  |
| Fit mode: cover | done | R1 | `--scaling cover`, control `display alignment` |
| Fit mode: fit | partial | R1 | Bars take the clear colour; layers that reach outside the scene are not drawn in the bars |
| Fit mode: stretch | done | R1 |  |
| Fit mode: free (1:1) | partial | R1 | As fit: nothing is drawn outside the scene |
| Fit mode: zoom | inferred | R1 | Magnification curve from the decoded formula; needs a capture |
| Alignment position (`alignmentx`, `alignmenty`, `alignmentz`) | inferred | R1 | `--align-position/x/y/zoom`, control `display align*`; which end 0 and 100 mean needs a capture |
| Horizontal flip | done | R1 | `--flip` and control `display flip` |
| Visible-area margins feeding layer anchors | missing | R1 | |
| Parallax limited to root layers, orthographic only | done | R1 | A parent chain moves with its root |
| Draw order follows the layer list | done | R1 | |
| Layer cap of 2048 | done | R1 | |
| Frame time clamp (0.0001 to 0.25 s) and `g_Time` wrap | done | R2a | Clamped before and after the playback rate is applied; `g_Time` starts again after five days |
| Frame rate limit | done | A1a | `--fps` |
| Playback rate (percent) scaling time | done | R1 | `--playback-rate`, control `display rate` |
| Pause fade (about half a second) with audio following | missing | R5b | |

## 3. Layers

### 3.1 Object types

| Feature | Status | Phase | Notes |
|---|---|---|---|
| Image layer (`image`) | done | R1 | |
| Text layer (`text`) | partial | R3 | See section 10 |
| Particle layer (`particle`) | partial | R4 | See section 11 |
| Sound object (`sound`) | partial | R5b | See section 13 |
| Group node (object with only transform keys) | done | R1 | Any layer with none of the type keys; positions and hides its children |
| Shape layer (`shape: quad`) | partial | R1 | Only the volume-light quad case. Its quad is a square as tall as the scene's projection, then scaled; scenes without a fixed height (automatic, perspective) use 512, a guess |
| Sprite layer (`sprite`, occlusion test) | inferred | R6a | A square that faces the camera, drawn with the sprite's material and as strong as the share of it nothing nearer hides (counted every frame). The size and the use of the share as the layer's alpha are inferred |
| Light layer (`light`) | partial | R6b | The older `point` lights fill the four lights older materials use. The newer kinds (`lpoint`, `lspot`, `ltube`, `ldirectional`) light materials built for them, with shadows, spot cookies and (point and spot lights) their glow in the air; which way spot and directional lights shine (down their own -z here) is inferred |
| Model layer (`model`) | partial | R6a | Meshes with their materials and `skin`, in 3D and 2D scenes; `perspective` gives a model depth in a 2D scene; models built by scripts; models with a skeleton play their `animationlayers` (R7). Root motion is not played |
| Camera paths layer (`camera` + `path`) | partial | R6a | A camera layer places the camera (the last visible one wins; it looks down its own -z) and gives `fov` and `zoom`. Paths of its own are not played: no sample to learn their form from |
| Puppet image layer (`puppet` in the model JSON) | partial | R7 | The flat picture goes through the layer's effects first and the moving mesh puts the result into the scene, so effect masks follow the parts; bones' own pose (parts stored apart on a sheet), depth of parts ignored; model versions 13, 17, 19, 21 and 23 checked on Workshop wallpapers. Attachments, morph targets and clipping masks are not followed: no puppet wallpaper with one was found (searched the Workshop for puppet physics, blend shapes, attachments and clipping masks; ten puppet wallpapers checked) |
| Compose layer (`passthrough` model) | done | R2b | Copies what is behind it through its own quad, so it stays exact when scaled, mirrored or rotated |
| Solid layer template | partial | R1 | Parsed |
| Full-screen layer (`fullscreen`) | partial | R1 | |
| Project layer (`projectlayer`) | inferred | R6b | A layer as large as the scene when the scene gives it no size. That it is drawn before other layers on Windows is not copied |

### 3.2 Keys common to every layer

| Feature | Status | Phase | Notes |
|---|---|---|---|
| `id` | done | R1 | |
| `name` | done | R1 | |
| `origin` | done | R1 | |
| `scale` | done | R1 | |
| `angles` | done | R1 | Radians, about x then y then z |
| `visible` | done | R1 | Read every frame |
| `parent` | done | R1 | Chain capped at 32 levels; the exact depth rule of Windows is not reproduced |
| `attachment` | missing | R7 | Parsed nowhere yet: no puppet wallpaper with one was found (searched the Workshop for puppet physics, blend shapes, attachments and clipping masks; ten puppet wallpapers checked) |
| `dependencies` | done | R1 | Plain ids and `{id, index, type}` objects |
| `parallaxDepth` | done | R1 | |
| `sortorder` | inferred | R1 | Used with `customsortorder`; ascending order assumed, needs a capture |
| `solid` | inferred | R5a | Decides which layers take cursor events; on unless the scene says otherwise (the shipped scenes with cursor scripts never write it) |
| `disablepropagation` | done | R5a | A layer under the pointer with this set keeps the layers below from cursor events |
| `locktransforms` | excluded | - | Editor-only; the Windows renderer never reads it |
| World matrix: scale, rotate (Z then Y then X), translate, then parent | done | R1 | Images, text, particles and groups share one path |

### 3.3 Keys of effect-capable layers (image, text, shape)

| Feature | Status | Phase | Notes |
|---|---|---|---|
| `size` | done | R1 | |
| `color` | done | R1 | |
| `alpha` | done | R1 | |
| `brightness` | done | R1 | |
| `colorBlendMode` (values 0 to 31) | done | R2b | Values 1 to 30 run the shipped blend pass over a copy of the frame; 0 and 31 are normal. Colour and opacity are applied once |
| `effects` | done | R2b | See section 7 |
| `alignment` (nine pivots) | done | R1 |  |
| `anchor` on image layers | excluded | - | Image layers have no anchor on Windows either; only text layers do |
| `copybackground` | partial | R2b | A pass that reads the frame while drawing into it gets a copy; the layer key itself is not consulted |
| `perspective` | inferred | R6a | In a flat scene a layer turned about x or y is drawn with depth, at the scene's `perspectiveoverridefov`. Unchecked against Windows |
| `castshadow` | inferred | R6b | Image layers cast the shadow of their rectangle (not of what is drawn in it); models cast unless told not to |
| `ledsource` | missing | A5 | |
| `nointerpolation` | done | R2a | Layer key and texture flag |
| `clampuvs` | done | R2a | Layer key and texture flag. Off unless set: the research reads the layers' default flag word as having it on, but which bit means clamping is a guess, so it stays off until a capture shows edge wrapping on Windows |
| `config` | missing | R1 | unchecked |

### 3.4 Keys of the image model JSON

| Feature | Status | Phase | Notes |
|---|---|---|---|
| `material` | done | R1 | |
| `width` / `height` | done | R1 | |
| `fullscreen` | partial | R1 | |
| `autosize` | partial | R2a | Texture size is used when the layer gives none; sprite-sheet frame size is R2a |
| `nopadding` | done | R2a | Switches off the 0.15-texel edge inset |
| `passthrough` | done | R2b |  |
| `solidlayer` | partial | R1 | Parsed |
| `projectlayer` | inferred | R6b | See the project layer |
| `instanced` | missing | R6b | No shipped or installed scene found that uses it |
| `puppet` | partial | R7 | See the puppet image layer |

### 3.5 Effect instance keys on a layer

| Feature | Status | Phase | Notes |
|---|---|---|---|
| `file` | done | R2b | |
| `id` | done | R2b | |
| `name` | done | R2b | |
| `visible` | partial | R2b | Fixed when the layer is built |
| `passes[].combos` | done | R2b | |
| `passes[].constantshadervalues` | done | R2b | |
| `passes[].textures` | done | R2b | |
| `passes[].usertextures` | done | R2b | |

## 4. Animation and bindings

| Feature | Status | Phase | Notes |
|---|---|---|---|
| User binding, string form (`user: "name"`) | done | R1 | |
| User binding, object form (`name`, `condition`) | done | R1 | `condition` is optional; a binding without a string `name` is ignored |
| User binding `type: system` | partial | A2 | Recognised; no system values are supplied yet |
| User binding `type: usershortcut` | partial | A2 | Recognised; shortcuts are an app feature |
| Animation binding (`animation`) | done | R1 |  |
| Script binding (`script`) | done | R5a | See section 12 |
| `scriptproperties` | done | R5a | |
| User, animation and script bindings on the same value | inferred | R1 | All three attach; the animation is applied each frame before scripts run. The order on Windows is not known |
| Animation option `length` | done | R1 | Required; an animation without a positive `length` and `fps` is rejected |
| Animation option `fps` | done | R1 | |
| Animation mode `loop` | done | R1 | |
| Animation mode `mirror` | done | R1 | Overshoot carries across each turn |
| Animation mode `single` | done | R1 | |
| Animation option `wraploop` | done | R1 | Off unless set; closes the loop with the first key at `length` |
| Animation option `random` | missing | R1 | Parsed; its effect is not known yet (needs a capture) |
| Animation option `startpaused` | done | R1 |  |
| Animation option `relative` | done | R1 | Keys are offsets from a static vector value |
| Animation `events` | done | R5a | Fired as playback passes them; scripts get `animationEvent` |
| Animation names (lookup by name) | done | R5a | `getAnimation` in scripts |
| Keyframe `frame` / `value` | done | R1 | |
| Keyframe handles `front` / `back` (`enabled`, `x`, `y`) | done | R1 | Cubic Bezier solved per whole frame as on Windows; values between whole frames are interpolated (inferred) |
| Keyframe `step` (hold) | done | R1 | Read from the key being approached |
| Easing for keys without handles | done | R1 | A straight line |
| Events firing across a loop wrap | done | R1 |  |

## 5. Shaders and uniforms

### 5.1 Shader front end

| Feature | Status | Phase | Notes |
|---|---|---|---|
| Vertex stage | done | R2a | |
| Fragment stage | done | R2a | |
| Geometry stage | partial | R4 | The translator accepts one; the shipped particle geometry shaders are used from R4 |
| OpenGL 4.5 core context | done | F0b | Asks for 4.6, then 4.5, then 3.3 |
| Zero-to-one depth range and reverse-Z support | done | R6a | 3D scenes, when the driver has clip control (OpenGL 4.5); otherwise the usual depth range |
| Dialect translation to GLSL (`mul`, `frac`, `lerp`, `texSample2D`, casts) | partial | R2a | Full helper set. 125 of 127 shipped programs compile, 290 of 298 with each option flipped (`tools/conformance/shaders.py`). Code that leans on Direct3D's silent conversions (a number assigned to a vector) still needs the narrow/wide varying rewrites and can fail |
| `#include` | done | R2a | Spliced where it stands, includes of includes too |
| Include-once rule | done | R2a |  |
| Integer combos | done | R2a | |
| Float and string combos | done | R2a | Read as whole numbers; text that is not a number is 0 |
| `// [COMBO]` annotations with defaults | done | R2a | |
| Combo `require` rules | partial | R2a | |
| `#if` operator set | done | R2a | Resolved by our own evaluator: undefined names are 0, `defined`, C operators without `?:`, `SHADERVERSION` |
| `[PASS]` annotations | missing | R7 | Names the shader that draws a material into shadow pictures; needed for skinned, foliage and fur materials. Shadows here are drawn from the plain shape of models |
| Uniform annotations with a `material` key | done | R2a | |
| Uniform `conversion` | missing | R2b | `rad2deg` marks direction values; whether the engine converts or only the editor does is not known |
| Sampler annotations `combo` / `components` / `formatcombo` | partial | R2b | `combo`, and `formatcombo` from the format of the texture named for each slot (two-channel and compressed normal maps, one-channel masks, half floats); slots filled by a shader's own default read as plain RGBA. `components` is not read |
| Vector and array uniforms of any length | partial | R2b | Arrays sized by numbers, options or names defined in the shader; defaults with too few numbers are padded. Array values cannot be set from a material yet |
| Vertex attribute table (`a_Position` and friends) | done | R2a | Types come from the attribute names |
| `texSample2DCompare` as shadow samplers | done | R6b |  |
| `texLoad2D` | done | R2a |  |
| Declarations may come after their first use (uniforms, varyings) | done | R2a | Moved to the top, duplicates dropped |
| Pixel shaders that change their inputs (`v_TexCoord = v_TexCoord.yx`) | done | R2a | Allowed in HLSL, not in GLSL: the shader works on a copy of each input it writes |
| Uniform defaults: missing, a single number for a vector, too few numbers | done | R2a | |
| Built-in declarations (`gl_VertexID`, `gl_InstanceID`, `gl_ViewportIndex`) | partial | R6b | Dropped; the viewport index is a plain variable until shadows render |
| Fragment inputs taken from the vertex outputs | partial | R2b | Approximated by widening or narrowing mismatched varyings |
| Legacy lighting include (`LightingV1`) | done | R6b | Our own text for the function, on the functions of Wallpaper Engine's lighting header, with shadows and cookies |
| Uniforms such as `g_Alpha` and `g_Color` read live every draw | done | R1 |  |

### 5.2 Builtin uniforms

Windows has 140 builtin uniforms. Rows group them; each row names its members.

| Feature | Status | Phase | Notes |
|---|---|---|---|
| Core (5): `g_Alpha`, `g_Color`, `g_Color4`, `g_Time`, `g_Daytime` | done | R2a | `g_Time` starts again after 432,000 s; `g_Daytime` counts seconds too |
| Core (1): `g_Frametime` | done | R2a | Kept between 0.0001 and 0.25 s |
| Screen (2): `g_TexelSize`, `g_TexelSizeHalf` | done | R2a | One over the frame buffer's size, which follows the screens |
| Screen (1): `g_Screen` | done | R2b | The frame buffer's width, height and aspect; the frame buffer is the size the screens show the scene, as on Windows |
| Screen (1): `g_TextureReductionScale` | partial | R2a | Always 1 |
| Matrices (5): `g_ModelMatrix`, `g_ViewProjectionMatrix`, `g_ModelViewProjectionMatrix`, `g_ModelViewProjectionMatrixInverse`, `g_ModelMatrixInverse` | done | R2a |  |
| Matrices (5): `g_NormalModelMatrix`, `g_EffectModelMatrix`, `g_EffectModelViewProjectionMatrix`, `g_EffectTextureProjectionMatrix`, `g_EffectTextureProjectionMatrixInverse` | done | R2b | The layer's model and screen matrices scaled by half its size, so a -1 to 1 square stands for the layer (pointer effects land under the pointer on any layer); the pass that draws the layer into the scene keeps them unscaled except the texture projection |
| Matrices (6): `g_AltModelMatrix`, `g_AltNormalModelMatrix`, `g_AltViewProjectionMatrix`, `g_ViewportViewProjectionMatrices`, `g_EffectModelViewProjectionMatrixInverse`, `g_LayerModelMatrix` | partial | R6a | `g_EffectModelViewProjectionMatrixInverse` and `g_LayerModelMatrix` are set; the `Alt` and viewport matrices are 3D |
| View vectors (6): `g_EyePosition`, `g_ViewRight`, `g_ViewUp`, `g_OrientationForward`, `g_OrientationRight`, `g_OrientationUp` | done | R2a | From the camera in 3D scenes (particles get the camera in their own space); defaults for a flat scene |
| View vectors (1): `g_ViewForward` | done | R6a | From the camera in 3D scenes |
| Texture samplers (8): `g_Texture0` to `g_Texture7` | done | R2a | |
| Texture samplers (2): `g_Texture8`, `g_Texture9` | done | R2a |  |
| Texture resolution (8): `g_Texture0Resolution` to `g_Texture7Resolution` | done | R2a | Refreshed for every draw from what is bound; (2, 2, 2, 2) for an empty slot |
| Texture resolution (2): `g_Texture8Resolution`, `g_Texture9Resolution` | done | R2a |  |
| Texture rotation (1): `g_Texture0Rotation` | done | R2a | |
| Texture rotation (9): `g_Texture1Rotation` to `g_Texture9Rotation` | done | R2a | Every slot plays its own animation |
| Texture translation (1): `g_Texture0Translation` | done | R2a | |
| Texture translation (9): `g_Texture1Translation` to `g_Texture9Translation` | done | R2a |  |
| Texture texel (10): `g_Texture0Texel` to `g_Texture9Texel` | done | R2a |  |
| Texture mip info (10): `g_Texture0MipMapInfo` to `g_Texture9MipMapInfo` | done | R2a |  |
| Audio (6): `g_AudioSpectrum16Left`, `g_AudioSpectrum16Right`, `g_AudioSpectrum32Left`, `g_AudioSpectrum32Right`, `g_AudioSpectrum64Left`, `g_AudioSpectrum64Right` | done | R2a | Values come from our own spectrum maths, see section 13 |
| Pointer (2): `g_PointerPosition`, `g_PointerPositionLast` | done | R2a | |
| Pointer (2): `g_PointerState`, `g_ParallaxPosition` | partial | R5a | `g_ParallaxPosition` done; `g_PointerState` follows the left button but not "press consumed" |
| Render variables (2): `g_RenderVar0`, `g_RenderVar1` | partial | R2a | Zero outside particle systems; what Windows puts there for other layers is not known |
| Render variables (3): `g_RenderVar2`, `g_RenderVar3`, `g_RenderVar4` | partial | R2a | Zero; meaning not known |
| Scene light colours (2): `g_LightAmbientColor`, `g_LightSkylightColor` | done | R2a | |
| Legacy lights (3): `g_LightsColorRadius`, `g_LightsColorPremultiplied`, `g_LightsPosition` | partial | R6a | Every light holds one of four places (a fifth reuses the first) and writes its position; only `point` lights write colour times intensity with the radius, any other or a hidden one leaves (0, 0, 0, 1). `g_LightsColorPremultiplied` is missing |
| Point lights (2): `g_LPoint_Color`, `g_LPoint_Origin` | done | R6b |  |
| Spot lights (4): `g_LSpot_Color`, `g_LSpot_Origin`, `g_LSpot_Direction`, `g_LSpot_Exponent` | inferred | R6b | The direction is the light's own -z: unchecked |
| Tube lights (3): `g_LTube_Color`, `g_LTube_OriginA`, `g_LTube_OriginB` | inferred | R6b | The far end is `controlpoint` in the light's own space: unchecked |
| Directional lights (2): `g_LDirectional_Color`, `g_LDirectional_Direction` | inferred | R6b | Shines down the light's own -z: unchecked. Unused places are dark |
| Shadow projection (4): `g_LFeature_ShadowProjection`, `g_LFeature_ShadowProjectionTransform`, `g_LFeature_ShadowPointProjection`, `g_LFeature_ShadowPointProjectionTransform` | done | R6b |  |
| Fog (4): `g_FogDistanceColor`, `g_FogDistanceParams`, `g_FogHeightColor`, `g_FogHeightParams` | done | R6a | With the `FOG_DIST` / `FOG_HEIGHT` options for materials that have not set `FOG` to 0 |
| HDR (1): `g_HDRParams` | missing | R6c | What Windows puts there is not decoded; only the editor's and real HDR output seem to need it |
| Skinning (3): `g_Bones`, `g_BonesAlpha`, `g_BlendMap` | partial | R7 | Meshes are moved by their bones before they reach the graphics card, so shaders are built without `SKINNING` and need none of the three; `g_BonesAlpha` and `g_BlendMap` have no stand-in |
| Morph targets (4): `g_MorphOffsets`, `g_MorphWeights`, `g_MorphBoneTransform`, `g_MorphBoneRules` | missing | R7 | No puppet wallpaper with one was found (searched the Workshop for puppet physics, blend shapes, attachments and clipping masks; ten puppet wallpapers checked) |

## 6. Textures

| Feature | Status | Phase | Notes |
|---|---|---|---|
| `TEXV0005` container with `TEXI0001` header | done | R2a | |
| Legacy `TEXV0004` container | done | R2a |  |
| Image blocks `TEXB0001` to `TEXB0004` | done | R2a | |
| Sprite-sheet blocks `TEXS0001` to `TEXS0003` | done | R2a | |
| Format RGBA8888 | done | R2a | |
| Format DXT1 | done | R2a | |
| Format DXT3 | done | R2a | |
| Format DXT5 | done | R2a | |
| Format RG88 | done | R2a | |
| Format R8 | done | R2a | |
| Format BC7 | inferred | R2a | Uploaded as BPTC; no shipped or test texture uses it, so it is untested |
| Format RGB888 | done | R2a | Checked with our own test texture |
| Format RGB565 | done | R2a | Checked with our own test texture |
| Format RGBA1010102 | inferred | R2a | Renders our own test texture; the bit order on Windows is assumed |
| Float formats (`r16f`, `rg1616f`, `rgba16161616f`) | done | R2a | `r16f`, `rg1616f`, `rgb161616f`, `rgba16161616f`, checked with our own test textures |
| Signed format `rgba8888s` | missing | R2b | Named in the format list; its number is not known and no file uses it |
| LZ4-compressed mip levels | done | R2a | |
| Mip chain upload and sampling | done | R2a | Every level is uploaded; trilinear filtering |
| Embedded PNG and JPEG payloads | done | R2a | |
| Animated GIF textures (frame data) | done | R2a | |
| Video textures (MP4 payload) | partial | R5b | See section 14 |
| Flag: no interpolation | done | R2a | |
| Flag: clamp UVs | done | R2a | |
| Flag: sprite sheet | done | R2a | |
| Flag: 3D slices | done | R2a | Volume textures (the colour lookup tables), from raw slices or an embedded strip image |
| Unknown header flag bits are kept, not fatal | done | R2a | |
| Size limits (8192 x 8192, 128 slices) | done | R2a | |
| Ordinary image files used as textures (PNG, JPEG, BMP, TGA, GIF) | done | R1 | When no compiled `.tex` exists |
| Material `usertextures`, string form | done | R2b | |
| Material `usertextures`, object form (`system` / `usershortcut`, `keepaspect`, `value`) | partial | R2b | |
| `scenetexture` property bound as a user texture | partial | R2b | unchecked |
| `$mediaThumbnail` album-art texture | done | R2a | Fed from the desktop media player interface |
| Texture resolution setting (full / half / auto) | partial | A1a | `--texture-resolution half` loads one mip level down and sets `g_TextureReductionScale`; `auto` and the live setting are A1a |
| Reserved target `_rt_FullFrameBuffer` | done | R2b | |
| Frame buffer at the size the scene is shown, not the scene's own size | done | R2b | Windows makes it the window's size. Ours: the size the largest screen showing the wallpaper needs for its fit mode (cover, fit, stretch, free, zoom; a span counts per screen), followed when screens or the fit mode change, at most what the GPU allows. The glow targets, reflections, frame copies and refraction copies follow it; layers' own targets keep the layer's size, as on Windows. `--scene-resolution scene` draws at the scene's size as before |
| Reserved target `_rt_imageLayerComposite` family | partial | R2b | unchecked |
| Reserved target `_rt_FullAlphaMask` | missing | R7 | Used by clipping masks on puppets; no puppet wallpaper with one was found (searched the Workshop for puppet physics, blend shapes, attachments and clipping masks; ten puppet wallpapers checked) |
| Reserved target `_rt_MipMappedFrameBuffer` | partial | R6b | The scene as it was a frame ago (before post-processing), with smaller copies for rough surfaces. Windows draws the layers marked `reflected` into it instead: `reflected` is not followed |
| Reserved target `_rt_shadowAtlas` | done | R6b | A picture of depths, one square per view; `_alias_lightCookie` is the cookie of the last light that has one |
| Sampler state: trilinear or 8x anisotropic by sampler flag | missing | R2b | unchecked |
| Render-target mip count rule | missing | R2b | |
| Texture wrap override | done | R2a | `--clamp` is our own option |

## 7. Effects executor and materials

### 7.1 `effect.json`

| Feature | Status | Phase | Notes |
|---|---|---|---|
| `passes` with `material` | done | R2b | |
| Pass `target` | done | R2b | |
| Pass `source` | done | R2b | Used by the copy and swap steps |
| Pass `bind` (`name`, `index`) | done | R2b | An unbound slot 0 reads the effect's input, as the name `previous` does |
| Bind `conditions` | done | R2b |  |
| Pass `command: copy` | done | R2b | |
| Pass `command: swap` | done | R2b | The two targets exchange their contents when the step is reached, so a result carries over to the next frame |
| Pass `compose` | inferred | R2b | Its result becomes the input of the passes after it; other target-less passes before the effect's last one draw over the same buffer. Only one shipped effect uses it |
| Pass `conditions` (evaluated against instance combos) | done | R2b | Checked against the instance's `combos` and the per-pass options the editor writes |
| `fbos` `name` | done | R2b | |
| `fbos` `scale` | done | R2b | A whole-number divisor; nothing smaller than 2 x 2 |
| `fbos` `format` (20 formats including float and `rgba_backbuffer` / `rgb_backbuffer`) | partial | R2b | 8-bit, float, 10-bit and the two backbuffer names; the 16-bit integer and signed formats fall back to RGBA8888; backbuffer formats are 8-bit until HDR |
| `fbos` `unique` | partial | R2b | Every effect instance has its own targets, so all behave as unique; sharing of non-unique targets between layers is not reproduced |
| `fbos` `fit` | done | R2b |  |
| `fbos` `width` / `height` | done | R2b |  |
| `fbos` `clear` | done | R2b | Applied when the target is created |
| `fbos` `uvs: repeat` | done | R2b | Targets clamp unless this is set |
| `fbos` `conditions` | done | R2b |  |
| `dependencies` | partial | R2b | Parsed |
| `functions` | missing | R5a | `clear` actions are called from scripts (`executeMaterialFunction` is accepted and does nothing) |
| `name`, `group`, `version`, `replacementkey` metadata | done | R2b | Not used at run time on Windows either |
| Effect chain ping-pong between layer targets | done | R2b | |
| Final-pass hook straight to the scene target | partial | R2b | The last pass draws into the scene with the layer's transform; the exact blend-state switches around it are not reproduced |
| Child objects rendered inside the parent's target | missing | R6b | Only fullscreen layers with children use it; no shipped or installed scene found that does |
| Effect visibility changing at run time | done | R2b | The layer's chain is rebuilt when an effect is switched on or off |
| `usershadervalues` (property to material constant) | done | R2b | |
| Reading the frame while drawing into it (blend modes, composite effects, refraction) | done | R2b | The pass reads a copy taken just before it draws |
| Option names are upper case whatever the file says | done | R2b | |

### 7.2 `material.json`

| Feature | Status | Phase | Notes |
|---|---|---|---|
| `shader` | done | R2b | |
| `combos` | done | R2b | |
| `constantshadervalues` | done | R2b | |
| `usershadervalues` | done | R2b | |
| `textures` (slots, `null` entries) | done | R2b | Ten slots; `null` keeps the slot below |
| `usertextures` | partial | R2b | See section 6 |
| `blending: normal` | done | R2b | |
| `blending: translucent` | done | R2b | |
| `blending: additive` | done | R2b | |
| `blending: alphatocoverage` | done | R6a | Has an effect where the target is multisampled: 3D scenes with anti-aliasing |
| `alphawriting` | done | R2b | `default` writes alpha into a layer's own buffers and not into the scene |
| `depthtest` | done | R2b | A material that does not name it: on when drawing into a 3D scene, off elsewhere |
| `depthwrite` | done | R2b | As `depthtest`; blended passes (translucent, additive) never write depth in 3D scenes, as on Windows |
| `cullmode` | done | R2b | A material that does not name it: back faces are culled in 3D scenes, nothing elsewhere |
| Implicit combos from blending (`ADDITIVE`, `ALPHATOCOVERAGE`) | done | R2b |  |
| Instance pass overrides merged over the material | partial | R2b | Options, constants and textures; render-state keys in an instance pass are not read (the editor does not write them) |
| Multiply, minimum and maximum blend states | missing | R7 | Raised by the executor around child draws and masks |

## 8. Shipped effects

The 45 effects that ship with Wallpaper Engine, plus the `_empty` template. They run through our
generic executor using the shaders from the user's own installation. The conformance corpus has a
gallery entry for each (`gallery-<name>`): the effect with its default settings on one picture,
next to the plain picture. All 45 compile and draw; none has been compared with Windows yet, so
the rows are `inferred` until a capture of the same gallery exists.

| Feature | Status | Phase | Notes |
|---|---|---|---|
| `_empty` | done | R2b | Pass-through template |
| `blend` | inferred | R2b | In the gallery (its default settings leave the picture unchanged); needs a Windows capture |
| `blendgradient` | inferred | R2b | In the gallery; needs a Windows capture |
| `blur` | inferred | R2b | In the gallery; four passes on quarter-size targets; needs a Windows capture |
| `blurprecise` | inferred | R2b | In the gallery; needs a Windows capture |
| `blurradial` | inferred | R2b | In the gallery; needs a Windows capture |
| `chromaticaberration` | inferred | R2b | In the gallery; needs a Windows capture |
| `cloudmotion` | inferred | R2b | In the gallery; needs a Windows capture |
| `clouds` | inferred | R2b | In the gallery; needs a Windows capture |
| `colorkey` | inferred | R2b | In the gallery (its default settings leave the picture unchanged); needs a Windows capture |
| `cursorripple` | inferred | R2b | In the gallery; needs target `fit`, float targets, frame time; needs a Windows capture |
| `depthparallax` | inferred | R2b | In the gallery; needs `g_ParallaxPosition`; needs a Windows capture |
| `edgedetection` | inferred | R2b | In the gallery; needs a Windows capture |
| `filmgrain` | inferred | R2b | In the gallery; needs a Windows capture |
| `fire` | inferred | R2b | In the gallery (its default settings leave the picture unchanged); needs a Windows capture |
| `fisheye` | inferred | R2b | In the gallery; needs a Windows capture |
| `fluidsimulation` | inferred | R2b | In the gallery; needs `swap`, float targets, `conditions`, `g_PointerState`; needs a Windows capture |
| `foliagesway` | inferred | R2b | In the gallery; needs a Windows capture |
| `glitter` | inferred | R2b | In the gallery; needs a Windows capture |
| `godrays` | inferred | R2b | In the gallery; five passes; needs a Windows capture |
| `iris` | inferred | R2b | In the gallery; follows the pointer; needs a Windows capture |
| `lightshafts` | inferred | R2b | In the gallery; volume-light quad path exists; needs a Windows capture |
| `localcontrast` | inferred | R2b | In the gallery; four passes; needs a Windows capture |
| `motionblur` | inferred | R2b | In the gallery (its default settings leave the picture unchanged); needs `unique` targets and frame time; needs a Windows capture |
| `nitro` | inferred | R2b | In the gallery; needs a Windows capture |
| `opacity` | inferred | R2b | In the gallery (its default settings leave the picture unchanged); needs a Windows capture |
| `perspective` | inferred | R2b | In the gallery (its default settings leave the picture unchanged); needs a Windows capture |
| `pulse` | inferred | R2b | In the gallery; audio-reactive option; needs a Windows capture |
| `reflection` | inferred | R2b | In the gallery; needs a Windows capture |
| `refraction` | inferred | R2b | In the gallery; needs `compose` and background copy; needs a Windows capture |
| `scroll` | inferred | R2b | In the gallery; needs a Windows capture |
| `shake` | inferred | R2b | In the gallery (its default settings leave the picture unchanged); audio-reactive option; needs a Windows capture |
| `shimmer` | inferred | R2b | In the gallery (its default settings leave the picture unchanged); needs a Windows capture |
| `shine` | inferred | R2b | In the gallery; five passes; needs a Windows capture |
| `skew` | inferred | R2b | In the gallery (its default settings leave the picture unchanged); needs a Windows capture |
| `spin` | inferred | R2b | In the gallery; needs a Windows capture |
| `swing` | inferred | R2b | In the gallery; needs a Windows capture |
| `tint` | inferred | R2b | In the gallery; needs a Windows capture |
| `transform` | inferred | R2b | In the gallery (its default settings leave the picture unchanged); needs a Windows capture |
| `twirl` | inferred | R2b | In the gallery; needs a Windows capture |
| `vhs` | inferred | R2b | In the gallery; needs a Windows capture |
| `watercaustics` | inferred | R2b | In the gallery; needs a Windows capture |
| `waterflow` | inferred | R2b | In the gallery (its default settings leave the picture unchanged); needs a Windows capture |
| `waterripple` | inferred | R2b | In the gallery; needs a Windows capture |
| `waterwaves` | inferred | R2b | In the gallery; needs a Windows capture |
| `xray` | inferred | R2b | In the gallery; follows the pointer; needs a Windows capture |

## 9. Post-processing

| Feature | Status | Phase | Notes |
|---|---|---|---|
| Standard bloom chain (quarter downsample, eighth blur, combine) | done | R2b | The shipped materials, with strength, threshold and tint; needs a Windows capture to verify |
| HDR bloom chain (downsample and upsample mips) | inferred | R6c | Our own passes for the decoded chain: what is brighter than the threshold at half size, halved up to eight times, each halving added into the one above with `scatter`, the result added onto the picture. The two widest steps are not smoothed with the cubic filter Windows uses |
| `postprocessing` levels: disabled / enabled / ultra / displayhdr | partial | R6c | `--post-processing` and `general postprocessing`: disabled switches the glow off live (both chains); ultra is drawn as enabled; `displayhdr` is excluded |
| HDR scenes tone-mapped to SDR | done | R6c | As Windows does without an HDR display: colours brighter than white are cut off after the glow |
| Colour filter lookup table (`wcc_v`, `wcc_amt`) | inferred | R2b | `--lut`, `--lut-amount`, `display lut`, `display lutamount`: a table from `materials/lut`, read as the colour correction shader does; the 0-100 range of the amount needs a capture |
| Display brightness (`wec_brs`) | done | R2b | The colour correction shader's maths (contrast around mid grey, then HSV); needs a Windows capture to verify |
| Display contrast (`wec_con`) | done | R2b | The colour correction shader's maths (contrast around mid grey, then HSV); needs a Windows capture to verify |
| Display saturation (`wec_sa`) | done | R2b | The colour correction shader's maths (contrast around mid grey, then HSV); needs a Windows capture to verify |
| Display hue shift (`wec_hue`) | done | R2b | The colour correction shader's maths (contrast around mid grey, then HSV); needs a Windows capture to verify |
| Display colour options enable switch (`wec_e`) | partial | R2b | unchecked |
| MSAA x2 / x4 / x8 (model layers) | done | R6a | The whole of a 3D scene is drawn multisampled (default x2), not only its models |
| Screenshot of the rendered wallpaper | done | F0b | `--screenshot` |

## 10. Text

| Feature | Status | Phase | Notes |
|---|---|---|---|
| `text`, static | done | R3 | |
| `text` from a script | done | R3 | |
| `text` bound to a user property | done | R3 | |
| `font` from the project (`.ttf`, `.otf`) | done | R3 | FreeType; default `systemfont_arial` |
| `font` `systemfont_*` names | done | R3 | The eight names map to their Windows families and fontconfig picks the nearest installed font (Liberation Sans for Arial, a monospace font for Consolas...), so widths and wrapping can differ from Windows |
| Font fallback chain | done | R3 | The named font, the shipped emoji font, then the system's font for the character. Windows falls back to Arial Unicode and Segoe UI Symbol instead |
| Colour emoji | done | R3 | From the shipped emoji font, drawn with the font shader's colour option; not outlined or shadowed |
| `pointsize` | done | R3 | 300 dpi, clamped to 1-256; matches a Windows capture of Audi F1 |
| `size` | done | R3 | |
| `padding` | done | R3 | Default 32 32, clamped to 512; sizes the layer's own target |
| `horizontalalign` | done | R3 | The ink box starts, is centred or ends on the origin |
| `verticalalign` | done | R3 | By the font's ascender and descender and the row count, not the ink |
| `anchor` | partial | R3 | Default `none`; shifts by the margins the fit cut off, also for text with effects |
| `color`, `alpha`, `visible`, `scale` | done | R3 | |
| `limitwidth` / `maxwidth` wrapping | inferred | R3 | Breaks at the last space when a glyph would pass the limit, mid-word when there is none; whether the space is dropped needs a capture |
| `limitrows` / `maxrows` | done | R3 | |
| `limituseellipsis` | inferred | R3 | Three full stops after the last kept row, trimmed to fit `maxwidth`; the exact mark needs a capture |
| `blockalign` | inferred | R3 | Rows keep a common left edge and only the block follows the alignment; needs a capture |
| `spacing` | done | R3 | x after every glyph, y on the line height |
| Multi-line text | done | R3 | Line height is the font's; rows are aligned inside the widest row |
| UTF-8 decoding | done | R3 | |
| Complex shaping (HarfBuzz) | done | R3 | Per font run, direction guessed per run as the engine does; no bidirectional reordering |
| Signed-distance glyph atlas with the shipped font materials | done | R3 | The shipped `font` shader draws all text. Multi-channel fields from msdfgen at 32 pixels per em with 24 pixels of range and the same corner angle as the engine; atlas page size and packing are our own |
| `msdf` switch | done | R3 | Draws plain text from distance fields too |
| `opaquebackground`, `backgroundcolor`, `backgroundbrightness` | done | R3 | The text's box plus padding, in the background colour; brightness counts only in HDR scenes |
| `outline`, `outlinethickness`, `outlinecolor` | inferred | R3 | Shader path with the engine's scaling (thickness in text pixels, limit 5.1 atlas pixels); needs a capture |
| `dropshadow`, `dropshadowsize`, `dropshadowopacity`, `dropshadowcolor`, `dropshadowoffset` | inferred | R3 | Shader path; positive offset is right and down; needs a capture |
| `blur`, `blursize` | inferred | R3 | Shader path; needs a capture |
| `depthtest` | done | R6a | On in 3D scenes unless the material says otherwise; nearer wins |
| Style keys bindable to properties and scripts | partial | R3 | Outline, blur, shadow and background keys follow user properties live; scripts reach the background keys and the layout keys (font, alignment, limits), not outline, blur and shadow, which the script API does not list |
| Effects on text layers | done | R3 | The text draws into a target of its box plus padding and an image layer runs the effects; Audi F1's Perspective clock matches a Windows capture within a few pixels |
| Relayout when text or style changes | partial | R3 | Text, point size and switching styles on or off; layout keys are fixed at load |
| Rotation and pivots | done | R3 | Full world matrix, pivot from the layout |

## 11. Particles

### 11.1 System keys and emitters

| Feature | Status | Phase | Notes |
|---|---|---|---|
| `material` | done | R4 | |
| `maxcount` | done | R4 | When left out we allow 1000; the research reads the default as 0 but also a forced 128 in one case, so the real rule is unsure (no shipped preset leaves it out) |
| `starttime` pre-warm | inferred | R4 | The system is run for that long before its first frame; the step used (1/30 s) is ours |
| `animationmode` (sequence / randomframe) | done | R4 | The particle's life (times `sequencemultiplier`, wrapping) is the place in the animation; `randomframe` fixes one frame per particle from its random value |
| `sequencemultiplier` | done | R4 | |
| `flags` | partial | R4 | unchecked |
| `controlpoint` (up to 8, mouse link, world space) | partial | R4 | Offsets are y up; `locktopointer`; the layer's `controlpointN` overrides. `parentcontrolpoint`, angles and rotation are not followed |
| `instanceoverride` (`alpha`, `size`, `count`, `rate`, `lifetime`, `speed`, `color`, `colorn`, `controlpointN`) | partial | R4 | `brightness` and control point angles are missing |
| `children` | done | R4 | One system per child; the child's file may be given as its `name`; `controlpointstartindex` is not used |
| Emitter `sphererandom` | done | R4 | The engine's shaping: a ball squashed by `directions`, its length mapped onto the distances, `cone` around x, `sign` keeps a side |
| Emitter `boxrandom` | done | R4 | Per axis between `distancemin` and `distancemax` on either side (a non-zero minimum on two axes gives four corner blocks, as decoded) |
| Emitter `layerimage` | partial | R4 | Emits evenly across the image layer named in the dependencies; the engine also weighs by the picture and can follow puppet animation |
| Emitter timing: `rate`, `instantaneous`, `delay`, `duration` | done | R4 | Rate accumulator; a burst is emitted at once and charged to it; flag 2 = at most one per frame |
| Emitter periodic keys (`minperiodicduration`, `maxperiodicduration`, `minperiodicdelay`, `maxperiodicdelay`, `maxtoemitperperiod`) | done | R4 | Flag 4: emitting periods and pauses of random length, each period starts with the burst |
| Emitter `cone`, `sign`, `directions`, `distancemin`, `distancemax`, `speedmin`, `speedmax` | done | R4 | `sign` accepts the string form |
| Emitter audio response (`audioprocessingmode` and bounds) | partial | R4 | Scales the rate; the response curve itself is revisited in R5b |
| Capacity rule (emit at most capacity minus live) | done | R4 | |
| Pixel-scale against unit-scale defaults | done | R4 | Settings a file leaves out take pixel-sized defaults in orthographic scenes and unit-sized ones in perspective scenes, as Wallpaper Engine chooses |

### 11.2 Initializers

| Feature | Status | Phase | Notes |
|---|---|---|---|
| `lifetimerandom` | done | R4 | At least 0.001 s; `exponent` biases the draw |
| `sizerandom` | done | R4 | Multiplies the starting size of 0.5; `exponent` biases the draw |
| `colorrandom` | done | R4 | One draw for the three channels, biased by `exponent` |
| `alpharandom` | done | R4 | Multiplies the starting opacity; `exponent` biases the draw |
| `velocityrandom` | done | R4 | Draw order z, y, x; `exponent` biases each draw |
| `rotationrandom` | done | R4 | Added to the rotation; `exponent` biases each draw |
| `angularvelocityrandom` | done | R4 | |
| `turbulentvelocityrandom` | done | R4 | `forward` swung about `right` by an angle from the engine's 1-D noise over the system's running time; the audio response scales the phase spread |
| `mapsequencearoundcontrolpoint` | done | R4 | Keeps each particle's distance from the point and along `axis` and moves it to the next angle over `bounds`; speeds out, around and along the axis; `limitbehavior` repeat or mirror |
| `hsvcolorrandom` | done | R4 | Hue in steps |
| `colorlist` | done | R4 | Entries read as hue, saturation, value with the three noise amounts |
| `inheritcontrolpointvelocity` | done | R4 | Control point movement over the previous frame time |
| `positionoffsetrandom` | missing | R4 | Needs the engine's 2-D noise, not decoded exactly |
| `mapsequencebetweencontrolpoints` | inferred | R4 | Sequence along the stretch, bulge flags, arc; the arc scale needs a capture |
| `remapinitialvalue` | inferred | R4 | Same pipeline as `remapvalue` on the starting values; noise transforms use our noise |
| `inheritinitialvaluefromevent` | done | R4 | |

### 11.3 Operators

| Feature | Status | Phase | Notes |
|---|---|---|---|
| `movement` | done | R4 | Gravity, then drag by the smoothed step, then the move |
| `angularmovement` | done | R4 |  |
| `alphafade` | inferred | R4 | Fades in until `fadeintime`, out from `fadeouttime`. One research note reads the fade-out as starting at 1 - `fadeouttime`; that reading is unconfirmed, so this stays as it is until a capture |
| `sizechange` | done | R4 | Multiplies, so it combines with other operators |
| `colorchange` | done | R4 |  |
| `alphachange` | done | R4 |  |
| `oscillateposition` | done | R4 | Frame difference of a sine; frequency, phase and scale from the per-particle value |
| `oscillatealpha` | done | R4 |  |
| `oscillatesize` | done | R4 |  |
| `controlpointattract` | done | R4 | Stronger near the point, never past it in one step; `deletethreshold` as a plain distance test (the engine sweeps the path) |
| `turbulence` | done | R4 | Velocity kick from the engine's 3-D simplex noise, coordinates rotated per axis |
| `vortex` | done | R4 |  |
| `vortex_v2` | done | R4 | Orbit holding force and ring pull as decoded |
| `maintaindistancetocontrolpoint` | done | R4 | Control point rotation is not followed |
| `maintaindistancebetweencontrolpoints` | done | R4 |  |
| `reducemovementnearcontrolpoint` | done | R4 |  |
| `boids` | done | R4 | Sub-sampled like the engine above 200 particles |
| `capvelocity` | done | R4 |  |
| `remapvalue` | inferred | R4 | Inputs, components, ranges, sine/square/saw/triangle and most outputs as decoded; noise transforms use our noise; control-point outputs are not written |
| `inheritvaluefromevent` | done | R4 | Reads the parent particle's last values after it has died, until its slot is reused |
| `collisionplane` | inferred | R4 | Plane relative to the control point; distance -150 by default in orthographic scenes |
| `collisionsphere` | inferred | R4 | Keeps particles out; radius 50 at (0, -200) by default in orthographic scenes |
| `collisionbox` | done | R4 | Does nothing on Windows either |
| `collisionbounds` | inferred | R4 | The edges of the scene; layer scale and rotation are not followed |
| `collisionquad` | missing | R4 | |
| `collisionmodel` | missing | R4 | |
| Blend-envelope variants of 13 operators | done | R4 | The operator's whole effect is weighted by the ramp |
| Collision behaviours: bounce, slide, stop, delete | done | R4 | |
| Operator audio response | partial | R4 | Turbulence and both vortices scale their speed; the response curve is revisited in R5b |

### 11.4 Renderers, events and simulation rules

| Feature | Status | Phase | Notes |
|---|---|---|---|
| Renderer `sprite` | done | R4 | |
| Renderer `spritetrail` | inferred | R4 | Shader path with length, minimum and maximum; needs a capture |
| Renderer `rope` | inferred | R4 | Joins particles in emission order; subdivided on the CPU instead of in a geometry shader |
| Renderer `ropetrail` | inferred | R4 | A trail behind every particle from its past positions (`length`, `segments`), `fadealpha` and `fadesize` as linear fades; the engine fades in the shader |
| Rope subdivision | done | R4 | |
| Rope UV scrolling | partial | R4 | unchecked |
| Sprite-sheet frame blending | done | R4 | Shader option set unless every particle keeps one frame |
| Child event `eventfollow` | done | R4 | Emits at the particle while it lives, then stops; what was emitted stays behind |
| Child event `eventspawn` | done | R4 | |
| Child event `eventdeath` | done | R4 | Probability and limit per child |
| Mersenne Twister generator with one random value per particle | done | R4 | One generator per scene, standard seed, 24-bit mapping; oscillators and turbulence take all their variation from the per-particle value |
| Simplex noise field | done | R4 | 3-D simplex with the engine's tables and scale; its seeded 2-D noise is not decoded |
| Frame-time smoothing factor for forces | done | R4 | dt x min(0.025 / previous dt, 1)^0.7 |
| Draw order by slot, no depth sort | done | R4 | Slots are reused in place, never moved; ropes follow emission order |
| Step order: age and free, emit, then operators | done | R4 | New particles get the operators in the frame they are born |
| Size, colour and opacity restart from the initial values each frame | done | R4 | Operators multiply |
| Script control (`play`, `pause`, `stop`, `emitParticles`) | done | R5a | |

## 12. SceneScript

### 12.1 Engine and globals

| Feature | Status | Phase | Notes |
|---|---|---|---|
| JavaScript engine | partial | R5a | QuickJS instead of V8; one script may run for 3 s per call before it is stopped |
| ES module syntax | done | R5a | |
| One script per bound value; `thisLayer` and `thisObject` switched before each call | done | R5a | |
| Scripts on layer values, scene settings, effect visibility and material values | done | R5a | |
| Script properties (`scriptproperties`) applied before `init`, and again when a bound user property changes | done | R5a | |
| Script errors named by layer and property | done | R5a | The first three per script are shown; the other scripts keep running |
| Shipped base classes and modules loaded at run time | done | R5a | `assets/scripts/jsclasses/baseclasses.js` and `assets/scripts/jsmodules`, read from the install |
| `Intl` and `toLocale*String` | partial | R5a | Own implementation of what clock and calendar scripts use: date, time and number formats, `Intl.DateTimeFormat` (with `formatToParts`), `Intl.NumberFormat`, time zones by name. Names and field order come from the system's locale data, English when the locale is not installed |
| `engine` | partial | R5a | See 12.2 |
| `input` | done | R5a | |
| `thisScene` | partial | R5a | See 12.3 |
| `thisLayer` | partial | R5a | See 12.4 |
| `thisObject` | done | R5a | The layer, the scene, the effect or the material the script's value belongs to |
| `localStorage` | done | R5a | See 12.2 |
| `shared` | done | R5a | |
| `console` (`log`, `error`) | done | R5a | |
| `createScriptProperties()` builder (`addSlider`, `addCheckbox`, `addText`, `addCombo`, `addColor`, `finish`) | done | R5a | |
| `scriptProperties` | done | R5a | |
| `setTimeout`, `setInterval` | done | R5a | On `engine`, in scene time; each returns the function that stops it |
| `clearTimeout`, `clearInterval` | excluded | R5a | Not part of the script API: the function a timer returns stops it |
| `requestFeatures` | missing | R5a | |
| `registerAsset` | done | R5a | The handle creates layers; nothing is precached |
| `registerAudioBuffers` (16 / 32 / 64) | done | R5a | Left, right and average; the spectrum itself is revised in R5b |
| `Vec2`, `Vec3`, `Vec4` | done | R5a | The shipped classes |
| `Mat3`, `Mat4` | done | R5a | The shipped classes |
| `WEMath` module | done | R5a | The shipped module |
| `WEColor` module | done | R5a | The shipped module |
| `WEVector` module | done | R5a | The shipped module |
| `MediaPlaybackEvent` constants | done | R5a | |
| Script tick order relative to the scene update | partial | R5a | Ours: pointer and property events, timers, then every `update` in layer order, before the frame is drawn; scripts load in layer order, the scene's own first; `init` for all, then `applyUserProperties`. The micro-scene `script-events` prints its order: run it on Windows to compare |

### 12.2 `engine`, `input`, `localStorage`

| Feature | Status | Phase | Notes |
|---|---|---|---|
| `engine.frametime` | done | R5a | |
| `engine.runtime` | done | R5a | |
| `engine.timeOfDay` | done | R5a | |
| `engine.openUserShortcut` | partial | R5a | Always false; shortcuts come with A2 |
| `engine.userProperties` | done | R5a | Colours as Vec3; follows changes |
| `engine.screenResolution` | done | R5a |  |
| `engine.canvasSize` | done | R5a |  |
| `engine.isRunningInEditor` | done | R5a | Always false |
| `engine.isPortrait` | done | R5a |  |
| `engine.isLandscape` | done | R5a |  |
| `engine.isMobileDevice` | done | R5a | Always false |
| `engine.isDesktopDevice` | done | R5a | Always true |
| `engine.isWallpaper` | done | R5a |  |
| `engine.isScreensaver` | partial | R5a | Always false until there is a screensaver (A5) |
| `engine.isObjectValid` | done | R5a |  |
| `input.cursorWorldPosition` | done | R5a | In a 3D scene (where Windows gives no promise): where the line of sight through the pointer meets the plane z = 0 |
| `input.cursorScreenPosition` | inferred | R5a | Pixels from the top left corner of the screen; the origin on Windows is unchecked |
| `input.cursorLeftDown` | done | R5a |  |
| `localStorage.get` | done | R5a | |
| `localStorage.set` | done | R5a | |
| `localStorage.delete` | done | R5a | `remove` is kept as a second name |
| `localStorage.clear` | done | R5a | |
| `localStorage` locations (`LOCATION_GLOBAL`, `LOCATION_SCREEN`) | partial | R5a | Both kept apart; every screen shares one "screen" store until monitors have identities (A1a) |
| `localStorage` saved to disk | done | R5a | One JSON file per wallpaper under `~/.local/share/linux-wallpaperengine/scenestorage`, not Wallpaper Engine's binary format |

### 12.3 `thisScene`

| Feature | Status | Phase | Notes |
|---|---|---|---|
| `getLayer` | done | R5a | |
| `getLayerByID` | done | R5a |  |
| `getLayerCount` | done | R5a |  |
| `enumerateLayers` | done | R5a |  |
| `getLayerIndex` | done | R5a |  |
| `sortLayer` | done | R5a | The layer list and the draw order move together |
| `createLayer` | done | R5a | From a model or particle file, an asset handle, a description as scene files write layers, or model data a script built |
| `destroyLayer` | done | R5a | Removed once every script of the frame has run |
| `getInitialLayerConfig` | done | R5a |  |
| `getCameraTransforms` | done | R5a |  |
| `setCameraTransforms` | inferred | R5a | Flat scenes: moving the eye slides the scene, `zoom` zooms, turning has no effect. 3D scenes: the camera goes where it is put (camera paths and camera layers come first) |
| `getAnimation` | done | R5a | On the scene, layers, effects and materials; without a name, the animation of the script's own value |
| `createModelData` | done | R6a | Shapes of position, normal, texture coordinate, tangent and colour in any order, with or without indices; a box for cursor events |
| `destroyModelData` | done | R6a | Layers showing the model keep it |
| Writable scene properties (bloom, clear colour, camera, parallax, shake, light colours) | partial | R5a | Values stored; several have no renderer effect yet |

### 12.4 Layer classes

| Feature | Status | Phase | Notes |
|---|---|---|---|
| Layer: `origin`, `scale`, `angles`, `visible` | done | R5a | Angles in degrees |
| Layer: `name`, `alpha`, `color`, `brightness`, `parallaxDepth` | done | R5a |  |
| Layer: `getParent`, `getChildren` | done | R5a | |
| Layer: `setParent` (with and without keeping the place) | done | R5a | Puppet attachment points come with R7 |
| Layer: `getTransformMatrix`, `rotateObjectSpace` | done | R5a | |
| Layer: `lookAt`, `lookAtYaw` | inferred | R5a | Which axis faces the target is unchecked |
| Layer: `solid`; image layer: `perspective` | done | R5a | `solid` decides cursor events; `perspective` is live |
| Layer: attachment methods (`getAttachmentIndex`, `getAttachmentMatrix`, `getAttachmentOrigin`, `getAttachmentAngles`) | missing | R7 | No puppet wallpaper with one was found (searched the Workshop for puppet physics, blend shapes, attachments and clipping masks; ten puppet wallpapers checked) |
| Image and text layers: `getEffect`, `getEffectCount` | done | R5a | |
| Effect: `getMaterial`, `getMaterialCount`, `setMaterialProperty` | done | R5a | |
| Effect: `executeMaterialFunction` | partial | R5a | Accepted; effect functions are not run yet |
| Text layer: `font`, `padding`, `horizontalalign`, `verticalalign`, `anchor`, `limitrows`, `maxrows`, `limitwidth`, `maxwidth` | done | R5a | The text is laid out again on a change |
| Animation object: `fps`, `frameCount`, `duration`, `name`, `rate`, `play`, `pause`, `stop`, `isPlaying`, `getFrame`, `setFrame` | done | R5a | |
| `transformAttachmentToTexture` | missing | R7 | |
| Image layer: `size`, `alignment` (read) | done | R5a | |
| Text layer: `pointsize`, `opaquebackground`, `backgroundcolor` | done | R5a |  |
| Effect: `name`, `visible` | done | R5a | |
| Material: the values the scene gives the pass | done | R5a | Every value the material's shader takes; one the scene does not list is added to it |
| Layer: `getMaterial`, `getMaterialCount` | done | R5a | The layer's own material |
| Layer: `setMaterialProperty` | done | R5a |  |
| Layer: `executeMaterialFunction` | partial | R5a | Accepted; effect functions are not run yet |
| Text layer: `text` | done | R5a | |
| Image layer: `getTextureAnimation` | done | R5a |  |
| Texture animation: `rate`, `frameCount`, `duration`, `pause`, `isPlaying`, `setFrame`, `getFrame` | done | R5a | Also `play`, `stop`, `join`; a layer follows the shared clock until a script takes its animation over |
| Image layer: `getVideoTexture` | done | R5b | |
| Video texture: `rate`, `loop`, `duration`, `play`, `pause`, `stop`, `isPlaying`, `setCurrentTime`, `getCurrentTime`, `addEndedCallback` | done | R5b | The end callback is for videos that do not loop |
| Sound layer: `play`, `stop`, `pause`, `isPlaying`, `volume` | done | R5b | `play` after `pause` goes on from the same place |
| Particle layer: `play`, `pause`, `stop`, `isPlaying`, `emitParticles`, instance overrides | done | R5a | `instance`: alpha, size, count, speed, lifetime, rate, colorn, controlpoint0-7; control point angles are not there |
| Camera paths layer: `fov`, `zoom`, `queuemode` | partial | R6a | `fov` and `zoom` are live; `queuemode` is kept only, as the layer's own paths are not played |
| Model layer: animation layer methods, `rootmotion` | partial | R7 | `perspective`, `castshadow`, `rootmotion` (kept; root motion is not played), materials (`getMaterial`, `setMaterialProperty`), and the animation layer methods. Bone methods are offered on model layers too |
| Model data object (`applyData`, `replaceData`, vertex formats) | done | R6a | `applyData` needs the buffer made dynamic and may not grow it, as on Windows; `replaceData` may change everything and take shapes away. That `replaceData` is refused inside `update` is not copied |
| Animation layer object | done | R7 | See section 17 |
| Bone and blend-shape methods | partial | R7 | Bones and bone physics; blend shapes missing. See section 17 |

### 12.5 Events

| Feature | Status | Phase | Notes |
|---|---|---|---|
| `init` | done | R5a | |
| `update` | done | R5a | |
| `destroy` | done | R5a | |
| `resizeScreen` | done | R5a | Not called when the scene starts |
| `applyUserProperties` | done | R5a | Once after `init` with every property, then with the ones that changed |
| `applyGeneralSettings` | partial | R5a | Once after `init` with `language`; the value's form on Windows is unchecked, and nothing changes it later |
| `animationEvent` | done | R5a | For keyframe animations, and puppet and model animations (R7) |
| `cursorHitTest` | missing | R5a | Not in the 2.8 script API declaration; never sent by the engine |
| `cursorEnter` | done | R5a |  |
| `cursorLeave` | done | R5a |  |
| `cursorMove` | inferred | R5a | A layer the button went down on keeps getting moves while the button is held: unchecked |
| `cursorClick` | done | R5a | Pressed and released on the same layer |
| `cursorDown` | done | R5a |  |
| `cursorUp` | done | R5a | Also for the layer the button went down on |
| Cursor events: hit testing on `solid` layers, topmost first, `disablepropagation` hides the layers below | done | R5a | Image and text layers by their rectangle, models by the box around them; in 3D scenes along the line of sight through the pointer. Layers are tried in draw order, not by distance. `solid` is on unless the scene says otherwise (inferred from the shipped scenes) |
| Cursor events reach the layer's scripts and the scripts of the scene itself | inferred | R5a | From the engine's sender; unchecked on Windows |
| `CursorEvent`: `worldPosition`, `localPosition` | inferred | R5a | `localPosition` runs from 0 to the layer's size (from its lower left corner: which corner is unchecked); for models it is in the model's own space. `hitBox` (puppets) comes with R7 |
| Media events (`mediaPropertiesChanged`, `mediaPlaybackChanged`, `mediaTimelineChanged`, `mediaThumbnailChanged`) | partial | R5a | Sent from MPRIS; the cover colours are fixed values; `mediaStatusChanged` is never sent |
| `mediaStatusChanged` | missing | R5a | |
| `mediaPlaybackChanged` | done | R5a | |
| `mediaPropertiesChanged` | done | R5a | |
| `mediaThumbnailChanged` | done | R5a | |
| `mediaTimelineChanged` | done | R5a | |

## 13. Audio and sound

| Feature | Status | Phase | Notes |
|---|---|---|---|
| Capture of system audio output | done | R5b | PulseAudio monitor source |
| Choice of input device | partial | R5b | `--audio-source`; a source that is not an output's monitor counts as a microphone |
| Input volume | done | R5b | `--audio-gain`, a factor (the Windows setting 50 is 1) |
| Input threshold | done | R5b | `--audio-threshold`: the loudest sample (1 is full scale) must reach it |
| Capture runs only when a wallpaper asks for audio | partial | R5b | unchecked |
| 64 log-spaced bands per channel | done | R5b | 640 bins 23 Hz apart at any sample rate, each band keeping its loudest bin |
| Frequency-to-band warp and tilt | done | R5b | Fourth-root warp, one band per bin at the bottom, treble weight 0.501 |
| Automatic gain, peak and smoothing on playback capture | done | R5b | Sixteen groups following their own peak, floor of a third of the loudest, low-pass and limited change per frame |
| 64 to 32 to 16 merge by pairwise maximum | done | R5b |  |
| Separate left and right channels | done | R5b | |
| Spectrum cleared after one second of silence | done | R5b | After a second without data, and at once when everything is below the threshold |
| Microphone path without normalisation | done | R5b |  |
| Rectangular window of two thirds of the transform, padded with silence; samples entered as (x, 1/x) | done | R5b | The transform of any size is done exactly (Bluestein), as on Windows |
| Capture polled 15 times a second, extra audio between polls dropped | partial | R5b | Every completed window is analysed on the next frame; when frames are slow only the newest counts |
| Particle audio response (`audioprocessing*`): band range, left / right / mean, bounds, smoothing, exponent | done | R5b | |
| Sound object `sound` file list | done | R5b | |
| Sound formats MP3, OGG, FLAC, WAV | partial | R5b | unchecked |
| `playbackmode: loop` | done | R5b | |
| `playbackmode: random` | done | R5b | One sound at a time, picked at random |
| `playbackmode: single` | done | R5b |  |
| `mintime` / `maxtime` | done | R5b | The wait between two sounds in random mode (1 to 5 s when left out); it only runs while the layer can be heard |
| Sound `volume` | done | R5b | Bindable to a user property and to scripts |
| `startsilent` | done | R5b |  |
| `muteineditor` | excluded | - | Editor-only key |
| Spatial sound (`spatialization`, `attenuation`, `mindistance`) | missing | R5b | Sounds are not placed in space |
| Gain law (volume squared times master) | done | R5b |  |
| Master volume | done | R5b | `--volume` |
| Mute | done | R5b | `--silent`, control `audio` |
| Per-wallpaper `volume` property | missing | A1a | A1a: the master volume is one setting for now |
| Mute while another application plays audio | done | A1a | Can be turned off with `--noautomute` |
| Now-playing data (title, artist, album, state, timeline) | done | R5b | MPRIS over D-Bus instead of the Windows media interface |
| Album art with derived colours | done | R5b | |
| Media integration on/off and player blocklist | missing | A4 | |

## 14. Video

| Feature | Status | Phase | Notes |
|---|---|---|---|
| Video wallpaper playback | done | R5b | mpv |
| Containers `.mp4 .webm .mkv .avi .mov .wmv .m4v` | partial | R5b | unchecked; whatever mpv decodes |
| Hardware decoding | done | R5b | `--hwdec` |
| Looping | done | R5b | |
| Loop mode setting (`videoloopmode`) | excluded | - | Chooses between ways of looping in two Windows media frameworks; mpv loops on its own |
| Fit modes with alignment | done | R5b | The same cover, fit, stretch, free and zoom modes as scenes |
| Letterbox colour | partial | R5b | Black; Windows uses the wallpaper window's background colour |
| Pause and resume | done | R5b | |
| Volume ramp on pause and resume | partial | R5b | The volume glides at the engine's rates when another application plays audio and after a resume; a pause is immediate |
| Audio output on/off globally and per monitor | partial | R5b | Global only |
| End-of-video event for playlists (`videosequence`) | partial | A1b | Setting parsed; unchecked |
| Video textures inside scenes | done | R5b | Micro-scene `video-texture` |
| Video texture pauses when not drawn | done | R5b | After 30 frames without the layer being visible |
| Video texture script object | done | R5b | See section 12.4 |
| HDR video tone-mapped to SDR | inferred | R5b | Left to mpv, which tone-maps for an SDR target; not compared with Windows |
| Playback rate option | done | R5b | |

## 15. Web

| Feature | Status | Phase | Notes |
|---|---|---|---|
| Chromium host rendering into the wallpaper | done | R5b | Off-screen rendering |
| Local files served to the page | done | R5b | Custom scheme handler |
| File requests limited to the project folder | done | R5b | Paths leading out are refused; files of the user's folders are served only for "directory" properties, and never links |
| `wallpaperPropertyListener.applyUserProperties` | done | R5b | |
| `wallpaperPropertyListener.applyGeneralProperties` | partial | R5b | Sent when the page has loaded, with `fps`; not sent again later |
| `wallpaperPropertyListener.setPaused` | done | R5b | Told before the page is held, and after it is released |
| `wallpaperPropertyListener.userDirectoryFilesAddedOrChanged` | done | R5b | For "directory" properties in `fetchall` mode: all files when the page loads, then changes (looked at every two seconds) |
| `wallpaperPropertyListener.userDirectoryFilesRemoved` | done | R5b |  |
| `wallpaperRegisterAudioListener` (128 values) | done | R5b | 64 left then 64 right, about 30 times a second, the bands before levelling and smoothing as on Windows |
| `wallpaperRegisterMediaStatusListener` | done | R5b | |
| `wallpaperRegisterMediaPropertiesListener` | done | R5b | |
| `wallpaperRegisterMediaThumbnailListener` | done | R5b | |
| `wallpaperRegisterMediaPlaybackListener` | done | R5b | |
| `wallpaperRegisterMediaTimelineListener` | done | R5b | |
| `wallpaperMediaIntegration` constants | done | R5b | |
| `wallpaperRequestRandomFileForProperty` | done | R5b | `callback (propertyName, file)`; the callback's arguments are inferred |
| `wallpaperRequestTakeScreenshotResponse` | partial | R5b | Exists and does nothing: it belongs to Wallpaper Engine's own snapshot script |
| `wallpaperOnVideoEnded` | partial | R5b | Exists and does nothing: it belongs to Wallpaper Engine's own video page |
| `wallpaperGetUtilities` | partial | R5b | Returns an empty object; what Windows returns is not known |
| `wallpaperPluginListener.onPluginLoaded` | missing | A5 | LED page API, see section 27 |
| Full pause (timers, animation frames, CSS animation, media, audio contexts) | done | R5b | Own script with the same effect: what comes due while paused runs when the page goes on (at most 1000 calls) |
| Mouse move and click | done | R5b | |
| Mouse wheel | done | R5b | On Wayland |
| Keyboard input | missing | A1a | A wallpaper surface gets no keys from the compositor; Windows forwards keys typed over the desktop to web address wallpapers |
| Frame rate cap | done | R5b | |
| Half resolution | done | R5b | `--texture-resolution half`: the page keeps its layout and is drawn with half the pixels |
| Extra Chromium command line (`cefcommandline`) | done | R5b | `--web-switches` |
| Developer tools window | partial | R5b | `--web-devtools-port`: the tools are served on localhost for a browser, there is no window of their own |
| Mute | done | R5b | With `--silent`, at volume 0 and while another application plays audio |
| Per-wallpaper compatibility patches | done | R5b | The shipped `zcompat/web/<id>.json` text replacements are applied to the files they name |
| A web address as a wallpaper (`http://`, `https://`, `www.`) | done | R5b | Given instead of a folder; `edge://` addresses are Windows only |

## 16. 3D and lighting

| Feature | Status | Phase | Notes |
|---|---|---|---|
| Perspective camera | done | R6a | Right-handed look-at and projection as decoded; camera shake moves eye and centre |
| Depth buffer with reverse-Z | done | R6a | 32-bit float depth on the scene target; "greater" comparison |
| Scene camera paths (`camera.paths`) | done | R6a | Paths play in turn and start again; eased between timed places as decoded. The list stops at the first entry without places; `disabled` paths and places are skipped; a place without a time gets its share of the duration. That each path starts at its own time 0 is assumed |
| Camera path layers (`options`, `eye`, `center`, `up`, `zoom`, `fov` tracks) | partial | R6a | The layer's own place, `fov` and `zoom`; no tracks |
| Camera fade at the start and end of each path | inferred | R6a | To black over one second at each end of a path when there is more than one. The length and shape are guesses: Windows code for it was not found |
| Transparent layer sorting | inferred | R6a | See `transparentsorting` |
| Distance fog | done | R6a |  |
| Height fog | done | R6a |  |
| Model file reader (versions 4, 14, 17, 23) | done | R6a | Meshes of every version up to 23, 16- and 32-bit indices, and the skeleton and animation sections (R7). Bad data is dropped, where Windows stops the program |
| Model layers with materials | done | R6a | One pass per material pass and mesh; vertex values wired by name |
| Instanced models | missing | R6b | No shipped or installed scene found that uses it |
| Legacy four-light uniforms | done | R6a | As decoded: places for every light, colour only from `point` lights |
| Light type `point` | done | R6b | `lpoint` |
| Light type `spot` | inferred | R6b | `lspot`: full strength inside the inner cone, none outside the outer; shines down its own -z (unchecked) |
| Light type `tube` | inferred | R6b | `ltube`: from its origin to `controlpoint` (unchecked) |
| Light type `directional` | inferred | R6b | `ldirectional`: shines down its own -z (unchecked) |
| Light keys `color`, `intensity`, `radius`, `exponent` | done | R6b | Also `innercone`, `outercone`, `controlpoint`; read every frame, so scripts and user properties change them live |
| Light keys `castshadow`, `density`, `volumetricsexponent`, `cascadedistance0` to `cascadedistance2` | done | R6b | `castshadow`, `usecookie`, `cookie`, `castvolumetrics`, `density`, `volumetricsexponent` and the three cascade distances; `lightsourcesize` is read and not used (what it does is not known) |
| `lightconfig` counts, sort order and caps | inferred | R6b | Kind by kind; within a kind plain lights first, then those with a shadow, a cookie, both (so over the cap the shadowed lights are left out, as decoded), then the least far along the camera's view (what the engine measures against is not certain); lights past the count are left out |
| Lighting combos derived from the light configuration | done | R6b |  |
| Spot light cookies | inferred | R6b | The picture takes the place of the cone and is as wide as the outer cone; one picture for all lights, as on Windows. Its key in the scene file (`cookie`) is unchecked |
| Spot shadows | inferred | R6b | Seen as wide as the outer cone, from `lightsourcesize` (at least 0.05; 1 in flat scenes) to the radius, as decoded. The depth bias that stops surfaces shadowing themselves is ours: Windows nudges each view by a fixed amount in its own depth convention, not yet carried over |
| Directional cascaded shadows | inferred | R6b | Three boxes as wide as `cascadedistance0` to `2`, each centred half its width ahead of the camera (the middle of the scene in flat scenes): where Windows centres them is not known |
| Point light cube shadows | done | R6b | Six views in one square, as the shipped lighting header reads them |
| Shadow atlas | partial | R6b | Equal squares of 256 (low, medium), 512 (high) or 1024 (ultra) pixels, laid out once; Windows packs squares anew when lights change. What casts: models and image layers by their plain shape; no materials that cut holes, no particles or text |
| Volumetric lighting | inferred | R6b | Our own pass: for every pixel the light gathered along the line of sight inside the light's reach, up to what the scene shows there, with the light's shadow and cookie; worked out at an eighth (low, medium) or a quarter (high, ultra) of the picture and smoothed, with the shipped shader's step counts (2, 3, 5, 8; 12 to 64 with a shadow or cookie) and its slightly widened spot projection. The same amounts as the shipped shaders add up, by other means; fog does not dim it |
| Reflection (mip-mapped frame buffer) | partial | R6b | Mirroring materials (`REFLECTION`) show the frame before; see `_rt_MipMappedFrameBuffer` |
| Ambient and skylight colours | done | R6b | |
| Performance exit rule on low-end graphics | done | R6b | Intel HD 530 at 1920x1080: every shadow, volumetric and reflection setting holds 60 frames a second on the test scenes except volumetrics on ultra (about 46). Shadows cost more with more geometry; they can be turned down or off |

## 17. Puppets

| Feature | Status | Phase | Notes |
|---|---|---|---|
| Puppet mesh (bind pose) | done | R7 | One mesh over the picture, drawn into the layer's own picture first; a puppet layer without effects gets a pass that puts it into the scene |
| Skeleton section | done | R7 | Bones with their parent, place and settings; the bones' own pose (when the parts are stored apart) and hit boxes; versions 1 to 4 checked on Workshop wallpapers, every one read to its last byte. Helper records, constraint curves, lookup tables and chains are passed over |
| Animation section | done | R7 | Id, name, mode, rate, frames, one track of place, turn and size per bone, events; versions 1, 4 and 6 checked on Workshop wallpapers |
| Attachment section | missing | R7 | Skipped by its length. No puppet wallpaper with one was found (searched the Workshop for puppet physics, blend shapes, attachments and clipping masks; ten puppet wallpapers checked) |
| Morph target section | missing | R7 | Skipped by its length. No puppet wallpaper with one was found (searched the Workshop for puppet physics, blend shapes, attachments and clipping masks; ten puppet wallpapers checked) |
| Bone palette upload with `SKINNING` / `BONECOUNT` | partial | R7 | The palette is worked out and applied to the vertices here instead of in the shader. On 3D models places, normals and tangents are turned with the bones; on puppets only places (puppet normals stay as drawn) |
| `animationlayers` on a layer (`id`, `animation`, `rate`, `blend`, `visible`) | done | R7 | Also `additive`; rate, blend and visible follow user properties and scripts live |
| Animation layer blending (additive, blend in, blend out, blend time) | inferred | R7 | `blend`, `additive`, and fades in and out over `blendtime` (at most half the animation; a fade in happens once, a fade out at every end) as Windows works them out. How turns are combined when adding is our choice |
| Animation layer script object (`play`, `pause`, `stop`, `isPlaying`, `setFrame`, `getFrame`, `frameCount`, `duration`, `addEndedCallback`) | done | R7 | Also `name`, `fps`, `rate`, `blend`, `visible`, `additive`, `blendin`, `blendout`, `blendtime`. Ended callbacks fire at every end of a looping layer; for a mirrored one at the end of each there-and-back (inferred) |
| `createAnimationLayer`, `destroyAnimationLayer`, `getAnimationLayer`, `getAnimationLayerCount`, `playSingleAnimation` | done | R7 | On puppet image layers and model layers; animations by name or id, settings object with `autosort` and `index`. A single play is placed before trailing additive layers unless told otherwise (inferred) and is removed at its end |
| Bone constraints and physics | inferred | R7 | The editor's settings are read (swing `r`, give `t`, spring or stiff `se`/`re`, stiffness, friction and inertia `rs`/`rf`/`ri`/`ts`/`tf`/`ti`, gravity `ge`/`gd`/`m`, end `tp`/`tm`, limits `la`/`lamin`/`lamax`/`lt`/`ltmax`, axes `tax`/`tay`/`taz`). The solver itself was not decoded: a spring, friction and gravity on the bone's end and joint of our own, steady and checked on Workshop 3227072870; needs a recording to tune |
| Inverse kinematics solver (10 iterations) | missing | R7 | No puppet with `ik` switched on was found |
| Clipping masks | missing | R7 | The mesh's part list is read past; no puppet wallpaper with one was found (searched the Workshop for puppet physics, blend shapes, attachments and clipping masks; ten puppet wallpapers checked) |
| Bone script methods (`getBoneIndex`, `getBoneParentIndex`, `getBoneTransform`, `setBoneTransform`, local transform, angles and origin variants) | inferred | R7 | Also `getBoneCount`. A pose set by a script is kept and is where animations start from: bones an animation moves follow the animation (inferred; needs a capture). Angles in degrees, transforms in the model's own space |
| Bone physics script methods (`applyBonePhysicsImpulse`, `resetBonePhysicsSimulation`) | inferred | R7 | With or without the bone; a push in model units a second, a turn as a spin of the bone's end |
| Blend-shape script methods (`getBlendShapeIndex`, `getBlendShapeWeight`, `setBlendShapeWeight`) | missing | R7 | Callable, without effect (index -1): no puppet wallpaper with one was found (searched the Workshop for puppet physics, blend shapes, attachments and clipping masks; ten puppet wallpapers checked) |
| Animation events reaching scripts | done | R7 | `animationEvent(event, layer)` to the scripts of the layer, with `name` and `frame`, once each time playback passes the event's frame |
| Bone hit boxes for cursor events | inferred | R7 | The box per bone in the skeleton section (size, then where it is), moved with its bone; cursor events on a puppet carry `hitBox`, the bone's name (its number when it has none). Which box wins where boxes overlap is our choice (the later bone) |
| Layer `attachment` to a bone | missing | R7 | No puppet wallpaper with one was found (searched the Workshop for puppet physics, blend shapes, attachments and clipping masks; ten puppet wallpapers checked) |
| Animated 3D models (skeleton and `animationlayers` on model layers) | done | R7 | Moved on the processor like puppets, shadows included; root motion is not played. No built-in or Workshop sample has one: checked on a test scene |

## 18. Engine process, monitors, playback rules

| Feature | Status | Phase | Notes |
|---|---|---|---|
| One long-lived engine owning every monitor | missing | A1a | One process per wallpaper today |
| Switching wallpapers without a restart | done | F0b | Control verb `open` |
| Background surface on Wayland (layer shell) | done | A1a | |
| Fractional display scaling (125%, 150%...) on Wayland | done | A1a | With the compositor's fractional-scale and viewporter protocols the buffer has exactly the screen's pixels (Windows draws at the monitor's pixels); without them the next whole scale, as before |
| Background on the X11 root window | done | A1a | |
| Run in a window | done | A1a | `--window` |
| A different wallpaper per monitor | partial | A1a | Renderer supports it; the front end shows one everywhere |
| Layout: independent | partial | A1a | |
| Layout: span | partial | A1a | `--screen-span` |
| Layout: duplicate (clone) | missing | A1a | |
| Monitor splits | missing | A1a | |
| Monitor groups | missing | A1a | |
| Per-monitor flip | partial | A1a | Global flip only |
| Per-monitor mute | missing | A1a | |
| Profiles | missing | A1a | |
| Recent wallpaper list | missing | A1a | |
| Monitor identity mapped to compositor output names | partial | A1a | Output names used; no stored map |
| Rule `playbackfocus` | missing | A1a | |
| Rule `playbackmaximized` | missing | A1a | |
| Rule `playbackfullscreen` | partial | A1a | Pause only; X11 and Wayland detection |
| Rule `playbackaudio` | partial | A1a | Mute only |
| Rule `playbackonbattery` | missing | A1a | |
| Rule `playbacksleep` | missing | A1a | |
| Rule outcomes: run, mute, pause, pause all, stop | partial | A1a | Pause and mute only |
| Rule precedence | missing | A1a | |
| Application rules | missing | A1a | Only an ignore list for the fullscreen rule |
| Pause when the session is locked | missing | A1a | |
| User pause, stop and mute states | done | F0b | `pause`, `play`, `mute`, `close` |
| Frame limit semantics (default, 0 means unlimited, scenes only) | partial | A1a | Limit exists; semantics differ |
| Window state polling interval (`windowupdaterate`) | missing | A1a | Event-driven here |
| Process priority | missing | A1a | |
| Import of a Windows `config.json` | missing | A1a | Playlists are already read from one |
| Native configuration reusing the Windows key names | missing | A1a | |
| Capability report (`--capabilities`) | done | F0b | |
| Deterministic rendering for tests (stepped time, seeded random) | done | F0b | `--deterministic`; scenes repeat exactly, web and video do not |
| Conformance corpus, goldens and report | done | F0b | `tools/conformance`, with the effect gallery |
| Render harness and unit tests | partial | F0b | |

## 19. Control interface

Windows accepts commands from a second process (`-control <verb>`). We use a Unix socket
(`--control-socket`).

| Feature | Status | Phase | Notes |
|---|---|---|---|
| Our verb `ping` | done | F0b | |
| Our verb `set <property> <value>` | done | F0b | |
| Our verb `reload` | done | F0b | |
| Our verb `display` (flip, brightness, contrast, saturation, hue, lut, lutamount, rate) | done | F0b | |
| Our verb `audio on/off` | done | F0b | |
| Our verb `status` (state as JSON) | done | F0b | |
| Our verb `screenshot <file>` | done | F0b | |
| Our verb `general <key> <value>` | partial | F0b | `fps` and `volume` apply; the quality keys are stored until their phases |
| Windows verb `pause` | done | F0b | `pause` |
| Windows verb `stop` | partial | F0b | `close *` leaves the screens black; freeing resources as Windows does is A1a |
| Windows verb `play` | done | F0b | `play` |
| Windows verb `mute` | done | F0b | `mute on` |
| Windows verb `unmute` | done | F0b | `mute off` |
| Windows verb `openWallpaper` (file, monitor or location, preset) | partial | F0b | `open <screen> <path>` with property values; preset files are resolved in R1 |
| `openWallpaper` in a window (title, size, position, borderless) | missing | A2 | |
| Windows verb `closeWallpaper` | done | F0b | `close <screen>` |
| Windows verb `applyProperties` | partial | A1a | One property per `set` |
| Windows verb `openPlaylist` | missing | A1b | |
| Windows verb `nextWallpaper` | missing | A1b | |
| Windows verb `openProfile` | missing | A1a | |
| Windows verb `getWallpaper` | done | F0b | `status` lists the wallpaper on each screen |
| Windows verb `revealWallpaper` | missing | A2 | |
| Windows verb `aws` (screensaver is active) | missing | A5 | |
| Windows verb `hideIcons` | excluded | - | No desktop icons on the target desktop |
| Windows verb `showIcons` | excluded | - | As above |
| Hotkey action `pause` | missing | A4 | |
| Hotkey action `stop` | missing | A4 | |
| Hotkey action `mute` | missing | A4 | |
| Hotkey action `nextwallpaper` | missing | A4 | |
| Hotkey action `screenshot` | missing | A4 | |
| Hotkey action `togglerecord` (audio capture) | missing | A4 | |
| Hotkey action `toggleicons` | excluded | - | No desktop icons |
| Hotkey action `windowbrowser` | missing | A4 | |
| Hotkey action `windowsettings` | missing | A4 | |
| Hotkey action `windoweditor` | missing | O3 | |
| Hotkey action `screensaver` | missing | A5 | |
| Custom hotkey: load a wallpaper on a monitor | missing | A4 | |
| Custom hotkey: load a playlist | missing | A4 | |
| Custom hotkey: load a profile | missing | A4 | |
| Command-line property override | done | F0b | `--set-property` |
| Command-line property listing | done | F0b | `--list-properties` |

## 20. Playlists and transitions

| Feature | Status | Phase | Notes |
|---|---|---|---|
| Playlists read from a Windows `config.json` | partial | A1b | `--playlist` |
| Mode `timer` | partial | A1b | Works in the renderer; timing rules differ |
| Mode `logon` | missing | A1b | |
| Mode `daytime` | missing | A1b | |
| Mode `dayofweek` | missing | A1b | |
| Mode `never` | missing | A1b | |
| `order` random / sorted | partial | A1b | |
| `delay` in minutes | partial | A1b | Default differs |
| `videosequence` | partial | A1b | Parsed; unchecked |
| `updateonpause` | partial | A1b | unchecked |
| `beginfirst` | missing | A1b | |
| `playintro` | missing | A1b | |
| Items as paths | done | A1b | |
| Items as `{file, daytimeend, preset}` | missing | A1b | unchecked |
| Per-item preset | missing | A1b | |
| Playlist with fewer than two items is ignored | missing | A1b | unchecked |
| Playlist state saved between runs | missing | A1b | |
| Timer keeps counting while the program is closed | missing | A1b | |
| Timer capped per tick and blocked by a playing video | missing | A1b | |
| Transition settings `transition`, `transitiontime`, `transitionpool` | missing | A1b | |
| Random transition from a pool | missing | A1b | |
| `browsetransition` for manual changes | missing | A1b | |
| Wait for the new wallpaper to be ready (3 s, 0.5 s for web and application) | missing | A1b | |
| Transition: none | partial | A1b | Hard switch through restart |
| Transition: none, no flicker | missing | A1b | |
| Transition 0: fade | missing | A1b | |
| Transition 1: mosaic | missing | A1b | |
| Transition 2: diffuse | missing | A1b | |
| Transition 3: horizontal slide | missing | A1b | |
| Transition 4: vertical slide | missing | A1b | |
| Transition 5: horizontal fade | missing | A1b | |
| Transition 6: vertical fade | missing | A1b | |
| Transition 7: clouds | missing | A1b | |
| Transition 8: burnt paper | missing | A1b | |
| Transition 9: circular | missing | A1b | |
| Transition 10: zipper | missing | A1b | |
| Transition 11: door | missing | A1b | |
| Transition 12: lines | missing | A1b | |
| Transition 13: zoom | missing | A1b | |
| Transition 14: drip | missing | A1b | |
| Transition 15: pixelate | missing | A1b | |
| Transition 16: bricks | missing | A1b | |
| Transition 17: paint | missing | A1b | |
| Transition 18: fade to black | missing | A1b | |
| Transition 19: twister | missing | A1b | |
| Transition 20: black hole | missing | A1b | |
| Transition 21: CRT | missing | A1b | |
| Transition 22: radial wipe | missing | A1b | |
| Transition 23: glass shatter | missing | A1b | Needs its own mesh; will be inferred from a capture |
| Transition 24: bullets | missing | A1b | |
| Transition 25: ice | missing | A1b | |
| Transition 26: boilover | missing | A1b | |

## 21. Configuration keys

Keys of the Windows `config.json`. Our configuration will reuse these names where a key applies.
Windows-only keys are listed in section 28 instead.

### 21.1 Playback and quality

| Key | Meaning | Status | Phase |
|---|---|---|---|
| `playbackfocus` | What to do when another window has focus (default run) | missing | A1a |
| `playbackmaximized` | What to do when a window is maximised (default pause) | missing | A1a |
| `playbackfullscreen` | What to do when a window is fullscreen (default pause) | partial | A1a |
| `playbackaudio` | What to do when another application plays audio (default run) | partial | A1a |
| `playbackonbattery` | What to do on battery power (default run) | missing | A1a |
| `playbacksleep` | What to do when the display sleeps (default stop) | missing | A1a |
| `apprules` | Per-application playback rules | missing | A1a |
| `fps` | Frame limit for scenes (default 15) | partial | A1a |
| `msaa` | Anti-aliasing level (default x2) | done | R6a |
| `resolution` | Texture resolution: full, half, auto (default full) | missing | R2a |
| `postprocessing` | disabled, enabled, ultra, displayhdr (default disabled) | partial | R6c | disabled and enabled work; ours defaults to enabled |
| `shadows` | Shadow quality (default medium) | done | R6b |
| `volumetrics` | Volumetric quality (default medium) | missing | R6b |
| `reflection` | Reflections on or off (default on) | missing | R6b |
| `preset` | Quality preset chosen in the app: low, medium, high, ultra | missing | A4 |
| `windowupdaterate` | Window-state poll interval in ms (default 1000) | missing | A1a |
| `processpriority` | normal or belownormal | missing | A1a |

### 21.2 Audio, video, web

| Key | Meaning | Status | Phase |
|---|---|---|---|
| `audioinputdevice` | Capture device (default the playback device) | partial | R5b |
| `audioinputvolume` | Capture gain in percent (default 50) | partial | R5b |
| `audioinputthreshold` | Noise threshold (default 0) | partial | R5b |
| `reloadaudio` | Follow device changes (default on) | missing | R5b |
| `mediaintegration` | Now-playing data on or off (default on) | missing | A4 |
| `mediablocklist` | Players to ignore | missing | A4 |
| `videoloopmode` | Video loop behaviour | missing | R5b |
| `videoreadmode` | Read video from disk or memory | missing | R5b |
| `videoaudiooutput` | Video sound on or off | partial | R5b |
| `videohardwareacceleration` | Hardware video decoding | partial | R5b |
| `usermonitors.<monitor>.videoaudiooutput` | Sound on or off per monitor | missing | A1a |
| `cefcommandline` | Extra command line for web wallpapers | missing | R5b |

### 21.3 Wallpaper selection, monitors, playlists

| Key | Meaning | Status | Phase |
|---|---|---|---|
| `wallpaperconfig.selectedwallpapers.<monitor>.file` | Wallpaper shown on a monitor | missing | A1a |
| `wallpaperconfig.selectedwallpapers.<monitor>.playlist` | Playlist running on a monitor | partial | A1b |
| `wallpaperconfig.layout` | 0 independent, 1 span, 2 duplicate | missing | A1a |
| `wallpaperconfig.profile.splits` | Monitor splits (direction, position) | missing | A1a |
| `wallpaperconfig.profile.groups` | Monitor groups (members, layout, source) | missing | A1a |
| `wallpaperconfig.profile.monitorconfig` | Per-monitor flip | missing | A1a |
| `wallpaperconfig.profile.source` | Clone source monitor | missing | A1a |
| `wallpaperconfigscreensaver` | Separate selection for the screensaver | missing | A5 |
| `wallpaperconfigscreensaver.sameaswallpaper` | Screensaver uses the desktop selection | missing | A5 |
| `wallpaperconfigrecent` | Recently used wallpapers | missing | A1a |
| `wallpaperconfigvd<N>` | Selection per virtual desktop | missing | A5 |
| `virtualdesktops` | Virtual desktop id map | missing | A5 |
| `wpropertiesvd` | Property values per virtual desktop | missing | A5 |
| `vdesktopenabled` | Per-virtual-desktop wallpapers on or off | missing | A5 |
| `monitormap` | Stored monitor identities and positions | missing | A1a |
| `playlists` | Saved playlists | partial | A1b |
| `profiles` | Saved profiles | missing | A1a |
| `wproperties` | User property values per wallpaper and monitor (changed values only) | partial | A2 |
| `wpresets` | Property presets per wallpaper | partial | A2 |
| `browsetransition` | Transition for manual wallpaper changes | missing | A1b |
| `browsetransition.transition` | Transition id, `none` or `random` | missing | A1b |
| `browsetransition.transitiontime` | Duration in ms (default 1500) | missing | A1b |
| `browsetransition.transitionpool` | Pool for random transitions | missing | A1b |

### 21.4 Application, hotkeys, plugins

| Key | Meaning | Status | Phase |
|---|---|---|---|
| `hotkeys` | List of hotkey bindings | missing | A4 |
| `hotkeys[].action` | Built-in action or wallpaper / playlist / profile | missing | A4 |
| `hotkeys[].keys` | Key codes | missing | A4 |
| `hotkeys[].value` | Wallpaper path, playlist name or profile name | missing | A4 |
| `hotkeys[].location` | Target monitor | missing | A4 |
| `plugins` | Per-plugin options (LED) | missing | A5 |
| `plugindelay` | Seconds to wait before loading plugins | missing | A5 |
| `autostart` | Start with the session | missing | A5 |
| `safemode` | Start without wallpapers after a faulty shutdown (default on) | missing | A5 |
| `anticrash` | Restart after a crash | missing | A5 |
| `loglevel` | error or verbose (default error) | missing | A5 |
| `language` | App language | missing | A4 |
| `steamlanguage` | Language reported by Steam | missing | A4 |
| `hasshownwelcomedialog` | First-run wizard already shown | missing | A4 |
| `overridewallpaper` | Replace the system wallpaper image | missing | A5 |
| `overridelockscreen` | Replace the lock-screen image | missing | A5 |
| `adjustdwmcolormode` | Follow the wallpaper's scheme colour in the desktop theme | missing | A5 |
| `minimodeminimizewindows` | Mini mode minimises other windows | missing | A2 |

### 21.5 App browser settings and state files

| Key | Meaning | Status | Phase |
|---|---|---|---|
| `viewiconsize` | Grid icon size: small, medium, large | missing | A2 |
| `resultsperpage` | 50, 100 or 200 | missing | A2 |
| `folders` | Folder tree for installed wallpapers | missing | A2 |
| `filterinfo` | Saved filters per list | missing | A2 |
| `defaultfilterconfig` | Default resolution and genre filters | missing | A3 |
| `explore` | Discover likes, dislikes, favourites, custom queries | missing | A3 |
| `authorblocklistnames` | Blocked Workshop authors | missing | A3 |
| `agegateconfirmed` | Age gate accepted | missing | A3 |
| `showmonitorselectiononstart` | Show the displays overlay on start | missing | A4 |
| `lastselectedmonitor` | Last monitor selected in the app | missing | A4 |
| `paireddevices` | Paired mobile devices | missing | O2 |
| `applicationwhitelist` | Application wallpapers the user has accepted | missing | O1 |
| Playlist state files | Current item and queue, plus elapsed time while closed | missing | A1b |
| Script storage files | `localStorage` contents per scene | done | R5a |
| Thumbnail cache | Cached previews for the app | missing | A2 |
| Daily configuration backups (seven kept) | Fallback when the configuration cannot be read | missing | A5 |
| Log file | Appended engine log | partial | A5 |

## 22. App: Installed

The front end is in a separate repository. Status reflects that app.

| Feature | Status | Phase | Notes |
|---|---|---|---|
| Installed library grid with previews | done | A2 | |
| Apply a wallpaper | done | A2 | Same wallpaper on every monitor |
| Apply a wallpaper to a chosen monitor | missing | A2 | |
| Title search | partial | A2 | No fuzzy matching |
| Fuzzy search (edit distance below 3) | missing | A2 | |
| Search keywords `hdr`, `3d`, `puppet` as tag filters | missing | A2 | |
| Sort by name | missing | A2 | |
| Sort by rating | missing | A2 | |
| Sort by favourite | missing | A2 | |
| Sort by file size | missing | A2 | |
| Sort by subscription date | missing | A2 | |
| Sort by update date | missing | A2 | |
| Descending toggle | missing | A2 | |
| Filter by type (scene, web, video, application) | missing | A2 | |
| Filter by category (wallpaper, preset) | missing | A2 | |
| Filter by source (official, Workshop, local) | missing | A2 | |
| Filter by age rating | missing | A2 | |
| Filter by resolution (25 tags in five groups) | missing | A2 | |
| Filter by genre | missing | A2 | |
| Utility tag filters (require / exclude) | missing | A2 | |
| Favourites-only filter | missing | A2 | |
| Filters remembered between sessions | missing | A2 | |
| Favourites | missing | A2 | |
| Folders (create, remove, move, icon, colour) | missing | A2 | |
| Folder navigation with back and forward | missing | A2 | |
| Multi-select (ctrl, shift, rubber band, select all) | missing | A2 | |
| Context menu | missing | A2 | |
| Keyboard navigation of the grid | missing | A2 | |
| Icon sizes small / medium / large | missing | A2 | |
| Pagination (50 / 100 / 200) | missing | A2 | |
| Detail pane (title, preview, type, size, tags, rating) | partial | A2 | unchecked |
| Remove or unsubscribe from the detail pane | partial | A2 | unchecked |
| Open containing folder | missing | A2 | unchecked |
| Open wallpaper from a file | missing | A2 | |
| Open wallpaper from a URL | missing | A2 | |
| Drop files to add local wallpapers | missing | A2 | |
| Rename local wallpapers | missing | A2 | |
| Recent wallpapers | missing | A2 | |
| Preview in a window (desktop, phone, maximised sizes) | missing | A2 | |
| Switch between wallpaper and screensaver selection | missing | A5 | |
| Banner: active application rule | missing | A2 | |
| Banner: safe mode | missing | A2 | |
| Mini mode | missing | A2 | |
| Prompt to subscribe to a preset's base wallpaper | missing | A2 | |
| Compatibility probe before applying | partial | A2 | Hand-written rules; to be generated from the capability report |

## 23. App: property panel and presets

| Feature | Status | Phase | Notes |
|---|---|---|---|
| Property type `bool` | done | A2 | |
| Property type `slider` | done | A2 | |
| Property type `color` | done | A2 | Colour picker |
| Property type `combo` | done | A2 | |
| Property type `group` | done | A2 | Collapsible |
| Property type `text` (label) | partial | A2 | unchecked |
| Property type `textinput` | partial | A2 | unchecked |
| Property type `file` | missing | A2 | |
| Property type `directory` | missing | A2 | |
| Property type `scenetexture` | missing | A2 | |
| Property type `usershortcut` | missing | A2 | |
| Property type `divider` | missing | A2 | |
| System property `volume` | missing | A2 | |
| System property `combolutfilters` (colour filter) | missing | A2 | |
| Slider fields `min`, `max`, `step`, `precision`, `fraction`, `editable` | partial | A2 | unchecked |
| Combo `options` (`label`, `value`) | done | A2 | |
| Property `order` | partial | A2 | unchecked |
| Property `condition` expressions | partial | A2 | unchecked |
| Labels given as locale keys | missing | A2 | |
| Live apply of a single change | done | A2 | Through the control socket |
| Engine option: scheme colour (`schemecolor`) feeding the desktop accent | missing | A2 | |
| Engine option: alignment mode (`alignment`) | missing | A2 | |
| Engine option: alignment position (`alignmentposition`, `alignmentx`, `alignmenty`, `alignmentz`) | missing | A2 | |
| Engine option: flip (`alignmentfliph`) | done | A2 | |
| Engine option: playback rate (`rate`) | done | A2 | |
| Engine option: brightness, contrast, saturation, hue | done | A2 | |
| Engine option: colour filter (`wcc_v`, `wcc_amt`) | missing | A2 | |
| Engine option: volume | missing | A2 | |
| Engine option: audio processing on or off | missing | A2 | unchecked |
| Engine option: LED output on or off (`enableleds`) | missing | A5 | |
| Values stored per monitor | missing | A2 | |
| Shared default values per wallpaper type | missing | A2 | |
| Reset to defaults | partial | A2 | Script storage is not cleared |
| Presets: list and apply | done | A2 | Applied by the front end |
| Presets: save | missing | A2 | |
| Presets: save as defaults (for chosen wallpapers and monitors) | missing | A2 | |
| Presets: share as a text code | missing | A2 | |
| Presets: browse Workshop presets for a wallpaper | missing | A2 | |
| Assign a hotkey to a wallpaper | missing | A4 | |

## 24. App: Workshop and Discover

| Feature | Status | Phase | Notes |
|---|---|---|---|
| Workshop browse | done | A3 | |
| Subscribe | done | A3 | |
| Unsubscribe | partial | A3 | unchecked |
| Text search | partial | A3 | unchecked |
| Exact-match search | missing | A3 | |
| Sort: top rated | missing | A3 | unchecked |
| Sort: trending this year | missing | A3 | unchecked |
| Sort: trending this month | missing | A3 | unchecked |
| Sort: trending this week | missing | A3 | unchecked |
| Sort: trending today | missing | A3 | unchecked |
| Sort: most recent | missing | A3 | unchecked |
| Sort: most up-votes | missing | A3 | unchecked |
| Sort: subscriptions | missing | A3 | unchecked |
| List: my favourites | missing | A3 | |
| List: voted up | missing | A3 | |
| List: friends' favourites | missing | A3 | |
| List: created by friends | missing | A3 | |
| List: created by followed authors | missing | A3 | |
| Tag filters (type, genre, category) | missing | A3 | unchecked |
| Resolution filters | missing | A3 | |
| Age rating filters with age gate | missing | A3 | |
| Approved-only filter | missing | A3 | |
| Author view with its own sort orders | missing | A3 | |
| Browse presets of an item | missing | A3 | |
| Vote up / down | missing | A3 | |
| Steam favourites | missing | A3 | |
| Collections | missing | A3 | |
| Dependency prompt on subscribe | missing | A3 | |
| Report an item | missing | A3 | |
| Author blocklist | missing | A3 | |
| Download status bar | partial | A3 | unchecked |
| Workshop agreement prompt | missing | A3 | |
| Open the item's Steam page / copy its link | missing | A3 | |
| Pagination of Workshop results | partial | A3 | unchecked |
| Playlist and folder sync through Steam cloud | missing | A3 | |
| Discover: home page of query rows | missing | A3 | |
| Discover: genre rows | missing | A3 | |
| Discover: seasonal collections | missing | A3 | |
| Discover: best-of-year rows | missing | A3 | |
| Discover: personalised rows (favourites, voted up, own items, friends, followed) | missing | A3 | |
| Discover: custom saved queries | missing | A3 | |
| Discover: like / dislike shaping later rows | missing | A3 | |
| Discover: rows loaded lazily while scrolling | missing | A3 | |

## 25. App: playlists, displays, settings

| Feature | Status | Phase | Notes |
|---|---|---|---|
| Playlist: add and remove wallpapers | done | A4 | Simple playlists |
| Playlist: clear | partial | A4 | unchecked |
| Playlist: reorder by dragging | missing | A4 | unchecked |
| Playlist: save and load by name | partial | A4 | unchecked |
| Playlist settings: mode | missing | A4 | |
| Playlist settings: order | missing | A4 | |
| Playlist settings: delay in hours and minutes | partial | A4 | unchecked |
| Playlist settings: transition, pool and duration slider | missing | A4 | |
| Playlist settings: transition preview | missing | A4 | |
| Playlist settings: `videosequence`, `updateonpause`, `beginfirst`, `playintro` | missing | A4 | |
| Playlist: time-of-day timeline with draggable borders | missing | A4 | |
| Playlist: day-of-week labels (at most seven items) | missing | A4 | |
| Playlist: preset per item | missing | A4 | |
| Playlist: placeholder for items missing on disk | missing | A4 | |
| Displays: monitor overlay and selection | missing | A4 | |
| Displays: layout choice (independent, span, duplicate) | missing | A4 | |
| Displays: add, move and remove a split | missing | A4 | |
| Displays: automatic split for surround setups | missing | A4 | |
| Displays: stretch group | missing | A4 | |
| Displays: clone group and clone source | missing | A4 | |
| Displays: flip per monitor | missing | A4 | |
| Displays: mute per monitor | missing | A4 | |
| Displays: copy to / swap with another monitor | missing | A4 | |
| Displays: remove wallpaper from a monitor | missing | A4 | |
| Displays: profiles save and load | missing | A4 | |
| Settings tab in the app | partial | A4 | Basic; unchecked |
| Settings, Performance: six playback rule selectors | missing | A4 | |
| Settings, Performance: application rules editor | missing | A4 | |
| Settings, Performance: quality presets low / medium / high / ultra | missing | A4 | |
| Settings, Performance: frame rate slider with warnings | missing | A4 | |
| Settings, Performance: anti-aliasing | missing | A4 | |
| Settings, Performance: post-processing | missing | A4 | |
| Settings, Performance: texture resolution | missing | A4 | |
| Settings, Performance: shadows, volumetrics, reflections | missing | A4 | |
| Settings, General: start with the session | missing | A4 | |
| Settings, General: safe mode | missing | A4 | |
| Settings, General: language | missing | A4 | Our own strings in our own locale file |
| Settings, General: hotkey editor | missing | A4 | As compositor key bindings |
| Settings, General: transition for manual changes | missing | A4 | |
| Settings, General: media integration and player blocklist | missing | A4 | |
| Settings, General: scheme colour follows the wallpaper | missing | A4 | Maps to the desktop theme accent |
| Settings, Audio: input device, volume, threshold, follow device changes | missing | A4 | |
| Settings, Video: audio output, hardware decoding, read mode, loop mode | missing | A4 | |
| Settings, Advanced: process priority | missing | A4 | |
| Settings, Advanced: restart after crash | missing | A4 | |
| Settings, Developers: log level | missing | A4 | |
| Settings, Developers: web command line and developer tools | missing | A4 | |
| Settings: reset configuration | missing | A4 | |
| Settings, Plugins tab: list, enable, options, load delay | missing | A5 | LED only |
| Settings, About tab: version, changelog, credits | missing | A6 | |
| First-run wizard (language, quality preset, autostart, finish) | missing | A4 | |
| Tray menu equivalent (pause, mute, change wallpaper, settings, quit) | missing | A4 | As a bar widget and menu entries |

## 26. System integration

| Feature | Status | Phase | Notes |
|---|---|---|---|
| Start with the session | partial | A5 | Started by the background plugin; no dedicated unit; unchecked |
| Screensaver through the idle daemon | missing | A5 | |
| Screensaver with its own wallpaper selection | missing | A5 | |
| Screensaver "same as wallpaper" option | missing | A5 | |
| Lock-screen image equivalent | missing | A5 | |
| System wallpaper image as fallback when the engine is off | partial | A5 | Theme stills remain the fallback |
| Scheme colour applied to the desktop theme accent | missing | A5 | |
| Safe mode after a faulty shutdown | missing | A5 | |
| Restart after a crash | missing | A5 | |
| Log levels and log file | partial | A5 | unchecked |
| Daily configuration backups | missing | A5 | |
| Compositor workspaces as virtual desktops | missing | A5 | Optional |
| Pause on battery power detection | missing | A1a | |
| Display sleep detection | missing | A1a | |
| Packaging for other users | missing | A6 | |
| User documentation | missing | A6 | |

## 27. LED

Windows drives two vendor SDKs through a plugin. We plan one output through OpenRGB.

| Feature | Status | Phase | Notes |
|---|---|---|---|
| 80 by 10 RGB frame from a scene (`ledsource` layers) | missing | A5 | |
| 80 by 10 RGB frame from a video wallpaper | missing | A5 | |
| Colours pushed by a web wallpaper | missing | A5 | |
| Output to devices through the OpenRGB SDK server | missing | A5 | |
| Per-LED sampling by LED position | missing | A5 | |
| Single-colour and five-strip averaging for simple devices | missing | A5 | Will be inferred |
| Option `brightnessfactor` (0 to 100) | missing | A5 | |
| Option `ledbrightness` (normalise to full brightness) | missing | A5 | |
| Option `reducefps` (15 updates per second) | missing | A5 | |
| Option `enablescene` | missing | A5 | |
| Option `enablevideo` | missing | A5 | |
| Option `enableweb` | missing | A5 | |
| Option `sourcemonitor` | missing | A5 | |
| Options `enablecue`, `enablechroma`, `chromalinkmulticolor` | excluded | - | Vendor SDK switches; OpenRGB device selection replaces them |
| Per-wallpaper property `enableleds` | missing | A5 | |
| Web API `cue.getProtocolDetails` | missing | A5 | |
| Web API `cue.getDeviceCount` | missing | A5 | |
| Web API `cue.getDeviceInfo` | missing | A5 | |
| Web API `cue.getLedPositionsByDeviceIndex` | missing | A5 | |
| Web API `cue.setLedsColorsAsync` | missing | A5 | |
| Web API `cue.setAllLedsColorsAsync` | missing | A5 | |
| Web API `cue.setLedColorsByImageData` | missing | A5 | |
| Web API `led.setAllDevicesByImageData` | missing | A5 | |
| Web callback `wallpaperPluginListener.onPluginLoaded` | missing | A5 | |
| Plugin loading interface for third-party output modules | excluded | - | One built-in output; no binary plugin interface |

## 28. Excluded (Windows-only)

| Feature | Status | Phase | Notes |
|---|---|---|---|
| `autostartscheduler` | excluded | - | Windows task or service at high priority; a session unit covers autostart |
| `unpauseaero` | excluded | - | Reacts to the Windows desktop peek feature |
| `slideshowkiller` | excluded | - | Stops the Windows wallpaper slideshow |
| `iconopacity` | excluded | - | Fades Windows desktop icons; the target desktop has none |
| `videomfstutterhack` | excluded | - | Workaround for the Windows media framework; mpv is used |
| `extremesleephack` | excluded | - | Quits on session lock to work around Windows sleep problems |
| `highprecisiontimer` | excluded | - | Windows timer resolution switch |
| `videoframework` | excluded | - | Chooses between Windows video back ends; mpv is the only back end |
| `webmframework` | excluded | - | Routes WebM through the web host on Windows; mpv plays WebM |
| UI skins (`uiskin`, `uiskinseasonal`) | excluded | - | The app follows the Omarchy theme instead |
| App rendering switches (`uicmd`, `uihardwareacceleration`, `uiquality`, `uieffects`) | excluded | - | Belong to the Windows app's embedded browser |
| `graphicsapi` | excluded | - | Chooses the Windows graphics API; OpenGL only here |
| `monitordetection` and the managed-monitors editor | excluded | - | Windows display enumeration modes; the compositor reports outputs |
| `autostartx64` | excluded | - | Chooses the 32-bit or 64-bit Windows binary |
| Real HDR display output (`postprocessing: displayhdr`) | excluded | - | HDR scenes are tone-mapped to SDR |
| `pausevram` | excluded | - | Needs a per-process video memory counter; excluded unless a usable one exists |
| Admin-only Workshop items and moderation tools | excluded | - | Restricted to the vendor's staff accounts |
| Proprietary Discover web endpoints (home rows, highlights, message of the day, backup query) | excluded | - | Vendor service; used only if reachable without credentials |
| Desktop icon hide / show (control verbs and hotkey) | excluded | - | No desktop icons on the target desktop |
| WebView2 host for `edge://` addresses | excluded | - | Chromium host handles all web wallpapers |
| Compiled shader cache on disk | excluded | - | Specific to the Windows shader compiler; shaders compile at load |
| Windows service that starts the engine at logon | excluded | - | A session unit does this |
| Desktop composition repair prompts | excluded | - | Windows desktop compositor only |
| Remote desktop session handling | excluded | - | Windows session feature |
| Conflicting-software diagnostics tool | excluded | - | Scans for Windows programs |
| Crash dump upload through Steam | excluded | - | Windows crash reporting path |
| Trial-version prompts and store page links | excluded | - | No trial version |
| 32-bit build | excluded | - | 64-bit only |
| Hidden skin unlock (`konami`) | excluded | - | Tied to the Windows UI skins |
| Windows Insider build warnings | excluded | - | Windows only |

## 29. Optional stages

Not scheduled. Listed so that nothing is lost.

| Feature | Status | Phase | Notes |
|---|---|---|---|
| Application wallpapers: start the program (through a compatibility layer) | missing | O1 | |
| Application wallpapers: adopt the program's windows into the wallpaper surface | missing | O1 | |
| Application wallpapers: pause by suspending the process | missing | O1 | |
| Application wallpapers: mouse forwarding | missing | O1 | |
| Application wallpapers: refused in screensaver mode | missing | O1 | |
| Application wallpapers: warning for untrusted authors | missing | O1 | |
| Mobile: device discovery on the local network | missing | O2 | |
| Mobile: PIN pairing | missing | O2 | |
| Mobile: encrypted session | missing | O2 | |
| Mobile: send wallpapers to a device with progress | missing | O2 | |
| Mobile: package export | missing | O2 | |
| Mobile: paired device manager | missing | O2 | |
| Mobile: mobile-compatible filter | missing | O2 | |
| Editor: scene editor | missing | O3 | |
| Editor: texture compilation | missing | O3 | |
| Editor: model compilation | missing | O3 | |
| Editor: package building | missing | O3 | |
| Editor: Workshop publishing, including presets | missing | O3 | |
| Editor: project templates (`templateoptions`) | missing | O3 | |
| Editor: user property editor | missing | O3 | |
| Editor: script and shader editor | missing | O3 | |
| Editor: curve editor for animations | missing | O3 | |
| Editor: puppet tools (mesh, bones, constraints, blend shapes) | missing | O3 | |
| Editor: depth map generation | missing | O3 | |

---

## Summary

Rows per status in each section, counted from the tables above by `tools/parity-summary.py`.
Grouped rows (for example the builtin uniform groups) count as one row each.

| Section | missing | partial | done | verified | inferred | excluded | Total |
|---|---|---|---|---|---|---|---|
| 1. Wallpaper types and loading | 3 | 7 | 13 | 0 | 0 | 0 | 23 |
| 2. Scene and camera | 5 | 10 | 48 | 0 | 10 | 0 | 73 |
| 3. Layers | 4 | 16 | 34 | 0 | 7 | 2 | 63 |
| 4. Animation and bindings | 1 | 2 | 20 | 0 | 1 | 0 | 24 |
| 5. Shaders and uniforms | 4 | 14 | 43 | 0 | 3 | 0 | 64 |
| 6. Textures | 4 | 6 | 30 | 0 | 2 | 0 | 42 |
| 7. Effects executor and materials | 3 | 6 | 35 | 0 | 1 | 0 | 45 |
| 8. Shipped effects | 0 | 0 | 1 | 0 | 45 | 0 | 46 |
| 9. Post-processing | 0 | 2 | 8 | 0 | 2 | 0 | 12 |
| 10. Text | 0 | 3 | 24 | 0 | 6 | 0 | 33 |
| 11. Particles | 3 | 7 | 59 | 0 | 11 | 0 | 80 |
| 12. SceneScript | 5 | 17 | 96 | 0 | 6 | 1 | 125 |
| 13. Audio and sound | 3 | 4 | 25 | 0 | 0 | 1 | 33 |
| 14. Video | 0 | 5 | 9 | 0 | 1 | 1 | 16 |
| 15. Web | 2 | 5 | 24 | 0 | 0 | 0 | 31 |
| 16. 3D and lighting | 1 | 3 | 15 | 0 | 10 | 0 | 29 |
| 17. Puppets | 6 | 1 | 8 | 0 | 5 | 0 | 20 |
| 18. Engine process, monitors, playback rules | 18 | 10 | 9 | 0 | 0 | 0 | 37 |
| 19. Control interface | 19 | 4 | 15 | 0 | 0 | 3 | 41 |
| 20. Playlists and transitions | 44 | 7 | 1 | 0 | 0 | 0 | 52 |
| 21. Configuration keys | 70 | 14 | 3 | 0 | 0 | 0 | 87 |
| 22. App: Installed | 39 | 4 | 2 | 0 | 0 | 0 | 45 |
| 23. App: property panel and presets | 22 | 6 | 11 | 0 | 0 | 0 | 39 |
| 24. App: Workshop and Discover | 37 | 4 | 2 | 0 | 0 | 0 | 43 |
| 25. App: playlists, displays, settings | 47 | 4 | 1 | 0 | 0 | 0 | 52 |
| 26. System integration | 13 | 3 | 0 | 0 | 0 | 0 | 16 |
| 27. LED | 23 | 0 | 0 | 0 | 0 | 2 | 25 |
| 28. Excluded (Windows-only) | 0 | 0 | 0 | 0 | 0 | 30 | 30 |
| 29. Optional stages | 24 | 0 | 0 | 0 | 0 | 0 | 24 |
| **Total** | **400** | **164** | **536** | **0** | **110** | **40** | **1250** |
