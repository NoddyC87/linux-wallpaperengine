# Control socket

A front end can drive a running renderer over a Unix socket instead of restarting it. Start the
renderer with `--control-socket <path>`; connect, send one command per line, read one reply line
per command. Replies start with `ok` or `error <reason>`.

This is command set 2 (`"control": {"schema": 2}` in `--capabilities` and `status`).

```
$ printf 'status\n' | socat - UNIX-CONNECT:$XDG_RUNTIME_DIR/wallpaper.sock
ok {"control":2,"paused":false,"screens":{"DP-1":"/path/to/wallpaper"}, ...}
```

| Command | Reply | What it does |
|---|---|---|
| `ping` | `ok` | Liveness check. |
| `status` | `ok {json}` | Wallpaper per screen, `paused`, `pausedByRule` (the playback rules paused everything), `coveredScreens` (screens with a covering window), `layout` (`mode`, `source`, `splits`, `mirrored`, `silent`), `rules` (`pausedScreens`, `muted`, `stopped`, `asleep`, `locked`, `onBattery`, `otherAudio`, and the application rule `load` in effect), `playlists` per screen (`name`, `mode`, `order`, `delay` in minutes, `items`, `current`, `preset`, `elapsed` and `remaining` seconds, `transition`), `transitions` running per screen (their effect), `muted`, `audioResponse`, `fps`, `volume`, scene `time`, `frame`, stored `general` settings, `display` options, the OpenGL version. |
| `open <screen> <path>` | `ok` / `error` | Replaces the wallpaper on a screen without restarting, with the `browsetransition` (none unless set). `<screen>` is an output name (`DP-1`), `default` in window mode, or `*` for every screen. `<path>` is a folder or a Workshop id. Property values may follow, each as a tab then `name=value`; they replace the previous wallpaper's values. If loading fails the screen keeps what it was showing. |
| `close <screen>` | `ok` | Removes the wallpaper (and its playlist); the screen goes black. `*` closes all. |
| `playlist <screen> <json>` | `ok` / `ok unchanged` / `error` | Plays a playlist on a screen (or part), `*` for every screen with a wallpaper. The JSON is Wallpaper Engine's playlist object: `name`, `settings` (`mode` timer/logon/daytime/dayofweek/never, `order` random/sorted, `delay` in minutes, `videosequence`, `updateonpause`, `beginfirst`, `playintro`, `transition`, `transitiontime`, `transitionpool`) and `items` (paths, or `{file, daytimeend, preset, properties}`; `properties` are the values the item plays with). A playlist that is already playing carries on (`ok unchanged`); a new one starts at its first choice and restarts every playlist's timer, as on Windows. `open` on a screen ends its playlist. |
| `playlist <screen> off` | `ok` | Ends the playlist; the wallpaper stays. |
| `next [screen]` | `ok` / `error` | The next item of a screen's playlist, or of every playlist. |
| `transition <screen> <json>` | `ok` / `error` | Plays a transition over the wallpaper already showing (a preview), `*` for every screen. The JSON takes `transition`, `transitiontime` and `transitionpool` as in a playlist's settings. |
| `pause` / `play` | `ok` | Stops and resumes rendering and scene time. `play` also ends a `stop`. |
| `stop` | `ok` | Unloads every wallpaper until `play`; the screens keep their last frame. |
| `layout independent\|duplicate [source]` | `ok` / `error` | Duplicate: every screen shows the source screen's wallpaper (the others' own wallpapers are closed). A span set at start stays until the renderer restarts. |
| `profile <json>` | `ok` / `error` | Wallpaper Engine's `wallpaperconfig.profile`: `splits` (`{"DP-1": {"direction": 0, "position": 0.5}, "DP-1/R": {...}}`; direction 1 cuts top from bottom; parts are `<screen>/L` and `<screen>/R` and take wallpapers with `open`), `source` (duplicate source), `monitorconfig` (`{"DP-2": {"flip": true}}` mirrors a screen). |
| `screen <name> audio on\|off` / `screen <name> mirror on\|off` | `ok` / `error` | Sound of the wallpaper on one screen (or part); mirroring of one screen. |
| `screen <name> set <property> <value>` | `ok` / `error` | Like `set`, for the wallpaper on that screen (or part) only: Wallpaper Engine keeps property values per monitor. |
| `resetstorage <screen\|*>` | `ok` / `error` | Forgets what the wallpaper's scripts stored (localStorage) and starts it again, as Wallpaper Engine's Reset does. |
| `mute on` / `mute off` | `ok` | Silences the wallpaper's own sound. |
| `general <key> <value>` | `ok` / `ok stored` | Engine-wide settings, named as in Wallpaper Engine's configuration. `fps` (0-1000, 0 = no limit), `volume` (0-100), `postprocessing disabled\|enabled\|ultra` (the scene bloom; ultra is drawn as enabled for now), `volumetrics`, `reflection`, the playback rules `playbackfocus`, `playbackmaximized`, `playbackfullscreen`, `playbackaudio`, `playbackonbattery`, `playbacksleep` (`run\|mute\|pause\|pauseall\|stop`), `apprules` (a JSON array of `{executable, condition, action[, file]}` as in Wallpaper Engine's configuration), `windowupdaterate` (ms), `processpriority normal\|belownormal` and `browsetransition` (`{"transition": "0"-"26"\|"none"\|"random"\|"-2", "transitiontime": ms, "transitionpool": [...]}`: the transition for `open`) apply at once; `resolution full\|half\|auto` rebuilds the wallpapers (auto is full here); `msaa` and `shadows` apply when the next wallpaper loads (or after `reload`). `bloom` and `displayhdr` are accepted and kept (`ok stored`) until the renderer uses them. |
| `set <property> <value>` | `ok` / `error` | Changes a wallpaper property. Colours and sliders change live; other types rebuild the scene after a short pause. Wallpaper Engine's own options are set the same way and apply to that wallpaper only: `alignment` (0 cover, 1 fit, 2 stretch, 3 free, 4 zoom), `alignmentposition`, `alignmentx`, `alignmenty`, `alignmentz`, `alignmentfliph`, `rate`, `volume`, `wec_e`, `wec_brs`, `wec_con`, `wec_sa`, `wec_hue`, `wcc_v` (a colour filter from `materials/lut`, or `None`), `wcc_amt`, `cameraparallax`. This renderer adds `wpebars`, which fills the bands that fit (and free or zoom when they leave gaps) leave around a wallpaper: 0 the scene's clear colour (as Wallpaper Engine does), 1 black, 2 the edge pixels repeated, 3 the edge blurred along its length. These options can also be given with `open` and `--set-property`. |
| `reload` | `ok` | Rebuilds every wallpaper with the current property values. |
| `display <key> <value>` | `ok` / `error` | `flip on\|off`; `brightness`, `contrast`, `saturation`, `hue` from 0 to 100 with 50 neutral; `lut <name\|none>` (a colour lookup table from the assets' `materials/lut` folder) and `lutamount` from 0 to 100; `rate` in percent; `alignment cover\|fit\|stretch\|free\|zoom`; `alignposition` (which part cover and fit keep), `alignx`, `aligny` (placement in free and zoom) from 0 to 100 with 50 centred; `alignzoom` in percent. |
| `audio on` / `audio off` | `ok` | Whether audio-reactive effects follow the sound. |
| `screenshot <file>` | `ok` / `error` | Saves what is on screen as `.png`, `.jpg` or `.bmp`. The file exists when the reply arrives. |

## Known limits

- `open` and `playlist` on a span group are not supported yet.
- Screens can only be opened on outputs the renderer was started for.
- Preset files are not read by `open`; send the preset's values as properties.
