# Conformance harness

Renders a corpus of wallpapers in the renderer's deterministic mode and compares each frame with
a stored one. See the notes at the top of `conformance.py` for the comparison kinds.

```
tools/conformance/conformance.py list
tools/conformance/conformance.py run            # compare with the goldens, write an HTML report
tools/conformance/conformance.py run --update   # accept the current frames
```

Needs Python 3.10+, ImageMagick 7 and a built renderer (`build/output/linux-wallpaperengine`, or
`--binary`). The built-in wallpapers and the shipped assets are read from the local Steam
install of Wallpaper Engine; entries that are not installed are skipped.

## Shader survey

`tools/conformance/shaders.py` compiles every shader of the Wallpaper Engine install (`--check-shaders`),
once as shipped and once per option with that option flipped, and fails when a shader stops
compiling that is not listed in `shaders.expected`. Run it after any change to shader handling.

## Deterministic mode

`--deterministic` makes two runs draw the same frames:

- scene time advances by `--time-step` seconds per frame (default 1/30), whatever the real frame rate;
- every random generator is seeded from `--seed`;
- scripts get a seeded `Math.random` and a `Date` that starts at noon on 1 January 2025 UTC (or at `--clock <seconds since the epoch>`, to match the time shown in a reference capture) and follows scene time;
- the audio spectrum is a synthetic sweep that depends only on scene time;
- the time of day is fixed at noon;
- the renderer exits once `--screenshot` has been written (`--screenshot-delay` is the frame number).

The harness also sets `TZ=UTC` and a fixed locale. Web and video wallpapers run in their own
engines and are not repeatable: they are only checked for starting and drawing something.

## Corpus

`corpus.json` lists what is rendered:

| Field | Meaning |
|---|---|
| `id` | Name used for goldens, references and reports |
| `source` | `micro:<folder>` (in `micro/`), `builtin:<name>` (shipped with Wallpaper Engine), `workshop:<id>`, `path:<folder>`, `gallery:<effect>` (see below), `element:<name>` (the preview scene Wallpaper Engine ships for one particle element) |
| `kind` | `scene` (compared), `video` or `web` (smoke test) |
| `frames` | Frame numbers to capture |
| `expect` | `renders`; `fails` for a wallpaper known not to render yet (reported as `fixed` once it does); `unstable` for one that may or may not draw |
| `properties` | Property values to set |
| `tolerance` | Share of pixels that may differ from the golden |

Workshop wallpapers you want in your own runs go in `corpus.local.json` in the store (same
format), so the repository does not list anyone's subscriptions.

## Where things are kept

The store is `~/.local/share/linux-wallpaperengine-conformance` (or `--store`, or
`LWE_CONFORMANCE_STORE`):

```
goldens/<id>/frame-<n>.png      frames accepted earlier
references/<id>/*.png           screenshots of the wallpaper taken on Windows
runs/<time>/index.html          reports
corpus.local.json               your own corpus entries
```

Goldens and references of shipped or Workshop wallpapers are other people's artwork and stay in
the store. Micro-scenes are written for this project: their goldens live in
`goldens/<id>/` and are committed.

## Effect gallery

`gallery-<effect>` entries (source `gallery:<effect>`) draw the picture in `gallery/` twice, plain
on the left and with one shipped effect at its default settings on the right. The scene is
generated at run time; the effect comes from the installation, so these goldens stay in the local
store. Some effects leave the picture unchanged with default settings (blend, colorkey, fire,
motionblur, opacity, perspective, shake, shimmer, skew, transform, waterflow): for those the entry
only shows that the effect compiles and passes the picture through.

## Particle element scenes

`element-<name>` entries render the 48 small scenes Wallpaper Engine ships to preview each particle
emitter, initializer, operator and renderer in its editor. They come from the installation, so
their goldens stay in the local store.

## Test textures

`make-textures.py` writes the `texture-formats` micro-scene: one 8 x 8 texture per pixel format and
container variant, a mip chain, and a volume, all produced by the script itself. Run it again
after changing the pattern, then re-record the two `micro-texture-formats` goldens.

`make-models.py` writes the 3D micro-scenes (`model-3d`, `camera-path`, `camera-layer`) the same way:
their small model files, materials, shaders and scenes.

## Micro-scenes

A micro-scene is a tiny wallpaper that exercises one feature with nothing else in the way, using
only this project's own files (plus the shared shaders from the Wallpaper Engine install at run
time). Add one for each rule a phase implements.
