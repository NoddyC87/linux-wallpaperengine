# Reference captures from Windows

Some behaviour can only be settled by looking at what Wallpaper Engine itself draws. A reference
capture is a screenshot (or a short recording) of a wallpaper running in Wallpaper Engine on
Windows, taken in a way that can be compared with this renderer. The conformance harness scores
its frames against them (structural similarity); they never fail a run on their own.

Captures of Workshop wallpapers belong to their authors: keep them in the local store, not in
this repository.

## Before capturing

Set Wallpaper Engine up the same way every time, so differences come from the renderer and not
the settings:

1. One monitor at **1920 x 1080**, 100% display scaling, SDR (Windows HDR off).
2. Settings > Performance: quality preset **Ultra**; anti-aliasing **None**; post-processing
   **Ultra**; texture resolution **Full**; FPS **30**; resolution **Full**.
3. Settings > General: no playback rule that pauses (set every rule to *Keep running*).
4. The wallpaper's own properties: press **Reset** in the property panel, then change only what
   the request asks for. Alignment **Cover**, position centred, no flip, playback rate 100,
   brightness/contrast/saturation/hue at 50, unless the request says otherwise.
5. No audio playing, unless the request is about audio. For audio requests play the named file
   from its start at 100% volume in a player with no effects.
6. Keep the mouse pointer still at the centre of the screen (or off-screen for parallax-free
   captures, as requested).

## Taking a still

1. Apply the wallpaper and wait until the request's time has passed (default: 5 seconds).
2. Show the desktop (Win + D) so nothing covers the wallpaper; hide desktop icons
   (right-click the desktop > View > Show desktop icons) and auto-hide the taskbar.
3. Press **Win + PrtScn**. The PNG lands in `Pictures\Screenshots`. Do not crop or convert it.

## Taking a recording

For anything that moves (particles, transitions, puppets, audio response):

1. Record the screen with OBS at 1920 x 1080, 30 fps, lossless or CRF 16 or better, MKV or MP4.
2. Start recording first, then apply the wallpaper, so the start of the wallpaper is in the file.
3. Record for the time the request names (default: 15 seconds).

## Naming and delivery

Name files `<workshop id or built-in name>__<what>.png`, for example
`3651484075__align-fit-flipped.png` or `dino_run__5s.png`, and note anything that was not at the
defaults in a text file beside them.

Put them in the store, one folder per corpus entry:

```
~/.local/share/linux-wallpaperengine-conformance/references/<corpus id>/<name>.png
```

The corpus ids are listed by `tools/conformance/conformance.py list`.

## What gets compared

A still is compared with the renderer's frame at the same scene time. Windows cannot freeze the
clock, so anything animated will differ a little; the report shows both images side by side with
the similarity score, and a person decides whether the remaining difference matters.

## Checks that are not pictures

Some questions are about order, not looks. The micro-scene `tools/conformance/micro/script-events`
is an ordinary scene project: copy its folder into Wallpaper Engine's `projects/myprojects`, open
it, and note what its text shows.

- The last lines ("order: ...") list the order in which scripts were loaded and called: load,
  `init`, `applyUserProperties`, `applyGeneralSettings`, first `update`.
- Move the pointer over the grey rectangle (it turns green), press and release on it (it grows
  while held, "clicks" counts one), drag the orange square, click the red square where it covers
  the blue one (only "cover" counts) and the blue one beside it. "scene script" shows whether the
  script attached to a scene setting hears those clicks too.
- "settings: language is a ..." and the user properties line show what scripts are told at start.

A photo of the screen is enough; write the lines down if they differ from what this renderer
shows for the same scene.


## 3D scenes

Two stills settle what is still inferred about 3D scenes:

- `tools/conformance/micro/model-3d` (copy the folder into `projects/myprojects` and open it).
  Its models are files written by this project, so the first question is whether Wallpaper
  Engine draws them at all. If it does, a still at any time shows whether the lights have the
  strength and reach assumed here (the scene does not move). Name it `micro-model-3d.png`.
- The built-in "Techno" wallpaper, which has a camera that stands still. A still at any time,
  named `builtin-techno.png`.
- A recording of the built-in "Arsenal" wallpaper from the moment it is applied until a few
  seconds after its camera first jumps to a new view (the first move takes 30 seconds). It shows
  whether the picture fades around the jump and for how long, and whether the move starts and
  ends gently. Name it `builtin-arsenal-path.mp4`.
- `tools/conformance/micro/script-model`: models built by the scene's script. A still about a
  second after it is applied, with the pointer resting on the lower left pyramid, named
  `micro-script-model.png`. It shows how strongly a layer with "perspective" is drawn with depth
  (the lower pyramid against the upper one, which has none), whether the pyramids hide their own
  far sides, how the two orange squares at the top right differ (the left one has
  "perspective"), and whether a pointer on a model reaches the scene's script (the pyramid turns
  yellow; magenta means one of the three things that should be refused was accepted).
- `tools/conformance/micro/cursor-3d`: a still with the pointer resting on the red box, named
  `micro-cursor-3d.png`. The box under the pointer turns yellow and a small blue box goes where
  the pointer meets it; this shows whether cursor events reach models in 3D scenes at all, and
  what `worldPosition` holds there.
- `tools/conformance/micro/lights`: a still, named `micro-lights.png`. A floor and two boxes lit
  by two point lights (orange left, blue right), a spot light shining straight down between the
  boxes, a green tube light along the front edge and a faint directional light. It shows whether
  spot and directional lights shine the way assumed here (down their own -z), where a tube
  light's far end is, and that the far green point light is the one left out.
- `tools/conformance/micro/shadows-spot`, `shadows-sun` and `shadows-point`: one still each,
  named `micro-shadows-spot.png` and so on, with shadows on "medium". They show where shadows
  fall and how soft their edges are; `shadows-spot` also shows how a spot light's cookie (the
  blue rings) lies on the floor, and `shadows-sun` how far from the camera a directional
  light's shadows reach.
- `tools/conformance/micro/volumetrics` and `tools/conformance/micro/reflection`: one still
  each (`micro-volumetrics.png`, `micro-reflection.png`), with volumetrics on "medium" and
  reflections on. The first shows how bright and how grainy a light's beam and glow are; the
  second how strongly a mirroring floor shows what stands on it.

## HDR scenes

- `tools/conformance/micro/hdr-bloom`: a still (`micro-hdr-bloom.png`) with post-processing
  enabled and no HDR display mode. It settles how strong the glow of an HDR scene is for a given
  `bloomhdrstrength` (the one number of the chain that could not be decoded) and how wide it
  spreads: compare the halo of the middle square and of the blue line.
- The built-in "Razer Bedroom" wallpaper, a still a few seconds after it is applied
  (`builtin-razer-bedroom.png`): the same question on a real scene.

## Puppets and animated models

- `tools/conformance/micro/puppet-script`: a recording of the first two seconds
  (`micro-puppet-script.mp4`). It settles what Windows does with a bone pose a script sets on a
  bone an animation also moves (the second strip: the middle bone is turned by the script while
  no animation plays), how a script-made layer fades in (the first strip), and whether the green
  and blue squares appear when the single play ends and when the event at frame 12 is passed.
- `tools/conformance/micro/model-animated`: a recording of the first two seconds
  (`micro-model-animated.mp4`): how the column fading in starts, and whether the column played
  once by a script stops bent or goes back to rest.
- Workshop 3227072870 (Puppet Simulation Preview): a ten-second recording
  (`workshop-3227072870.mp4`) with the pointer moved across it a few times. It is the only sample
  with bone physics switched on; our physics is our own (the solver was not decoded) and is tuned
  from this recording: how far the hair strands swing and how quickly they settle.
- `tools/conformance/micro/puppet-physics`: a recording of the first two seconds
  (`micro-puppet-physics.mp4`) with the pointer resting on the right-hand strip's middle: how far
  the trailing and the pushed strips swing, how far gravity bends the third, and whether the
  green square appears (the `hitBox` cursor events name).
- Any two of the puppet wallpapers in the conformance corpus (Workshop 2541606883, 2515150033,
  2327387222, 3096277901, 3094637759, 3383204832), a five-second recording each.

## Wallpapers in daily use

Our own renders are checked against references made by this renderer, so a mistake that was
there from the start passes every run. A Windows picture of each wallpaper in regular use catches
those.

- Workshop 3299228616 (Lonely Cat): a ten-second recording (`workshop-3299228616.mp4`). Its
  spotlights are light shafts on a shape layer; this settles how far the beams reach and how
  bright they are with HDR bloom.
