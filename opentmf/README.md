# TMVS for OpenTMF: the shader pack `tmvs-look`

OpenTMF (the Rust rebuild of TrackMania Nations/United Forever, wgpu) takes shader packs in WGSL instead of a
Direct3D 9 proxy (OpenTMF `docs/PLUGIN-API.md`, section 8, draft rev. 2). This folder is my port of the TMVS screen
passes to that format: the same look, the same setting names, the same presets at the same Intensity levels.
The D3D9 mod is not touched by it. The ZIPs go out with the mod's releases ([docs/release.md](../docs/release.md)).

## What is in the pack

| TMVS (settings) | Pass(es) | Slot |
|---|---|---|
| Depth of field: `DepthOfField`, `FocusDistance` (0 = auto focus), `BokehSize`, `CinematicOnlyInReplays` | `focus` (the host's PS_Focus, eased), `dof-blur`, `dof-smooth`, in photo mode and the video export `dof-photo-blur`, `dof-photo-smooth`, `dof-composite` (PS_DofBlur, dofComposite) | hdr |
| Bloom: `Bloom`, `BloomRadius` | `bloom-down-1..6`, `bloom-up-5..1` (PS_BloomDown, PS_BloomUp) | hdr |
| Auto exposure: `AutoExposure` (meter) | `exposure-meter` + `exposure-store` (PS_Luminance, PS_Adapt, eased) | hdr |
| Chromatic aberration, lens flare, exposure, white balance, contrast, lift/gamma/gain, vibrance, saturation, split toning, tone curve (`ToneKnee`, `GameHdr`), vignette: `ChromaticAberration`, `LensFlare`, `Exposure`, `Temperature`, `Tint`, `Contrast`, `Lift`, `Gamma`, `Gain`, `Vibrance`, `Saturation`, `SplitToning`, `SunColor`, `SkyColor`, `GameSunColor`, `Vignette` | `final` (PS_Final up to the vignette) | hdr |
| Colour look (LUT): `Lut`, `LutAmount`; film grain and dither: `FilmGrain` | `display` | after-scene |
| Edge smoothing: `AntiAliasing`, `FXAA`, `SMAA` | `fxaa` (PS_FXAA), `smaa-edges`, `smaa-weights`, `smaa-blend` (PS_SmaaEdges, PS_SmaaWeights, PS_SmaaBlend: SMAA 1x, Ultra) | after-scene |
| Sharpen (CAS): `Sharpen` | `sharpen` (PS_Sharpen) | after-scene |

`GodRays`, `GodRayDecay` and `AOStrength` are params bound to the host (`host: improved.shafts`, `improved.shaft_decay`,
`improved.ao`): OpenTMF has TMVS' light shafts and ambient occlusion there (its TMVS chain reads these three, OpenTMF
ccf94a9 `tmvs/mod.rs:636`), the pack does not draw them a second time. `BorderGlow` was bound to `improved.glow` (one
factor on the improved look's neon and lamp glow) until the host's TMVS chain got the neon strips and lamps itself
(ccf94a9: `tmvs.BorderGlow`, `tmvs.Floodlights`, `tmvs.LampSkyHalos`); while the chain runs, which it does whenever a
pack binds a `tmvs.*` key, `improved.glow` does nothing (docs/PLUGIN-API.md 8.6: the improved look's lamps, haze and sun
disc switch off), so `BorderGlow` now binds `tmvs.BorderGlow` (TMVS' own knob, 0..5, default 1). No pass of the pack
draws neon or lamps.

**TMVS world passes (`tmvs.<Key>`).** The host (OpenTMF ccf94a9, docs/PLUGIN-API.md 8.6, `crates/tmf-shaderpack/src/tmvs.rs`)
renders TMVS' lighting, sky, haze and weather itself, ported literally from `shaders/tmvs.hlsl`, and runs them only when
an active pack binds a `tmvs.<Key>` param. In TMVS these passes are part of the look, so the pack binds all 82 keys the host
knows at dafcecd (`host: tmvs.<Key>`; 114 params in total, `RoadSheenFix` and `TextureFiltering` since OpenTMF 9debca8): `ShadowStrength` ... `Quality`, in the host's order, see `HOST_KEYS` in
`tools/opentmf/make_manifest.py`. Names, ranges and kinds are TMVS' (`src/config.cpp` field table, `fields.csv`), the
values per look and level come from `tmvs_presetdump` (applyPreset + applyIntensity), nothing is set by eye. Every look file
carries every param but `Lut`, `LutAmount`, the engine switches `RoadSheenFix`, `TextureFiltering` and the edge smoothing's `AntiAliasing`, `FXAA`, `SMAA` (107 keys; TMVS keeps
`AntiAliasing` out of presets, config.cpp `isSystemField`, and sets `FXAA`/`SMAA` from it, settings.h:262-276), because the host's `apply_look` sets only the keys a file has
and a TMVS preset replaces the whole state; applying look A and then B gives the state of B on the defaults (checked for
all 60 looks x 60, 3600 pairs, with the host's `tmf-shaderpack` of 1963ffb). Today the host draws geometry, own sky
(`SkyMode` 1-5), volumetric clouds, haze and the sun and sky light pass; shadows, AO, GI, reflections, water, weather
particles, lens drops, TAA and motion blur are translated but not in the picture yet, so those keys have no effect there.
`SkyColorDrop` (Golden Hour 7) has no ini key in TMVS (no row in config.cpp's field table); `tools/presetdump.cpp` prints
it next to the table's fields, so it comes from `applyPreset` like the rest.

TMVS settings the pack does not have as a param (config.cpp line of the field in brackets), because the host knows no
`tmvs.` key for them and no pack pass draws them: `CarHeadlights`, `CarHeadlightRange`, `CarHeadlightBeam` (27-29); `NightSurfaces` (99) and
`ToneCurve` (100); the neon trail `NeonTrail` ... `TrailKeepRuns` (123-128); of the video export
`VideoSoundRender`, `VideoLensDof`, `VideoHdr`, `VideoHdrPeak`, `VideoHdrWhite` (136-151, see "Video export and clips"); `MSAASamples`, `TAAOverlayFix`, `TAANoFXAA`,
`RenderScale`, `FsrSharpness` (154-171, the host has its own settings), `AutoQuality`, `TargetFPS` (the native part does them, below); the game-integration switches up to `GameLight` (173-208, e.g.
`EngineLights`, VR, Legacy*), which are about the game's own renderer (some of them are bound: `GameNight`, `EngineMoon`, `GameSkyClouds`,
`CasterAlphaTest`, `OverlapFix`, `EvenBlockLight`, `RealisticClouds`, `GameMaterials`). `GodRays`, `GodRayDecay` and
`AOStrength` are bound to the host's `improved.*` instead (above), `Lut`/`LutAmount` are the pack's own.
`RoadSheenFix` (default 1) and `TextureFiltering` (0-16, default 0) are params bound to the host's engine switches
`tmvs.RoadSheenFix` and `tmvs.TextureFiltering` (OpenTMF 9debca8); like `AntiAliasing` they are installation settings
in TMVS (config.cpp `isSystemField`, kept by `applyPreset`), so no look file sets them. Without the param the host
leaves the road sheen fix off. `WaterCalm` and `SharpWaterMirror` act in the host since 9debca8.
No counterpart in OpenTMF (PLUGIN-API 8.6): `BlockDetail` (OpenTMF always draws the finest detail), `GrassReach`
(its grass has no detail levels), `DisableGameFX` (the host's bloom and colour filter are always off with a pack in
the `hdr` slot). TMVS' aim for each is met, so they are notes, not deviations: the menu shows them locked on that
state. `ViewDistance` waits for the host.

Looks: `looks/<preset>.ini` is the preset at Intensity Medium (the default of a new TMVS installation),
`looks/<preset>-low|-medium|-high|-extreme.ini` the four levels, all 15 built-in presets, in TMVS' preset format
(`[Preset]`, `[Info] Description=`). They hold only the keys the pack has. `per_mood` picks Vibrant by day,
Golden Hour at sunrise and sunset, Night at night. The manifest says `looks.levels: ["low","medium","high","extreme"]`:
the host takes `<look>-<level>.ini` for the chosen look and level (`shader.look`, `shader.level`; default Medium), so
look `vibrant` + level `high` works. The old way (look `vibrant-high`, no level) still works, since those files
stay and the host loads `<name>.ini` when the level is not set.

## What is not in it

Everything of TMVS that needs more than the image and its depth: haze and fog (height fog needs the world's up
direction and the camera's height), shadows, light, the sun glare tame on the road, neon and lamp light, sky
modes, weather, water and reflections, the neon trail, motion blur. TAA is the host's (a host step in the pack's
plan since 5ea3caf, below). Some of it OpenTMF
already draws itself (its improved look), the rest needs host functions. Differences inside the ported passes:

- **Auto exposure** is eased over time as in TMVS (`1 - exp(-dt * 1.6)`, src/pipeline.cpp:4275), in the one 1x1
  `r32float` target a pack may keep between frames (`persistent`; `exposure-store` copies the new value into it). It starts
  as 0, so the stored exposure is the
  value plus 200 (0 = nothing stored yet, TMVS' reset flag). TMVS also resets on a map change and a device reset;
  the pack cannot see those, so after a cut the value eases like in a long frame.
- **Depth of field** runs in a replay, the replay editor and the video export, and in a race or menu only with
  `CinematicOnlyInReplays` off (`frame.mode.x`; src/plugin.cpp:6253). The video export takes TMVS' "best" settings
  (64 and 32 samples without per-pixel turn, src/pipeline.cpp:4114). The blur reads the depth like TMVS: the
  closest of each 2x2 block, point sampled (PS_DownsampleND, shaders/tmvs.hlsl:270). The focus
  distance is the host's input `focus` (OpenTMF 4f20ce6, PLUGIN-API 8.3): PS_Focus with `tmvs.DofAutofocus` (car) and
  `tmvs.FocusDistance`, eased as in TMVS. Where it is 0 (the host's TMVS chain does not run) the shader measures the
  middle itself, not eased. No target of the pack may be called `focus`: the host's input wins. Photo mode and the
  video export (`frame.mode.w` 1, in the export since OpenTMF 8c726c0) blur at full resolution with 64 and 32 samples,
  as TMVS does. Not in the pack: camera motion blur (the host's, `tmvs.MotionBlur`).
- **Lens flare** comes only from light above 2.5 on 1/8 resolution (shaders/tmvs.hlsl:4750). In TMVS that is the
  sun's disc and lamps with the game's float image; OpenTMF's scene rarely goes above white, so the ghosts mostly
  stay away.
- **Tone curve with `GameHdr`:** TMVS takes the wide shoulder (3.0 instead of 1.7) when the lighting pass has the
  game's float image (`u_Clean.y` = `in.hdr`, shaders/tmvs.hlsl:4708, src/pipeline.cpp:3292, src/plugin.cpp:5941-5942).
  OpenTMF draws that float image exactly while its TMVS chain runs with `tmvs.GameHdr` > 0.5 (renderer.rs:2431 at
  dafcecd), and the chain runs whenever this pack is active (it binds `tmvs.*` keys), so `GameHdr` is the switch:
  `select(1.7, 3.0, GameHdr != 0)`. (Until 520e164 the host had no float image, so the pack used 1.7 always.)
- **Edge smoothing:** TMVS' chain is Final -> [FXAA | SMAA] -> [TAA] -> Sharpen (src/pipeline.cpp:4341-4409), so the
  pack's `display` target is `rgba8unorm` like TMVS' `m_ldr` (A8R8G8B8, pipeline.cpp:299) with the luma in alpha
  (PS_Final, tmvs.hlsl:4910), FXAA and SMAA read it, `sharpen` reads their output. In the game TMVS sets the switches
  from `AntiAliasing` (`applyAntiAliasing`, settings.h:262-276: FXAA = AntiAliasing >= 1, SMAA on, TAA off), so on is
  SMAA; FXAA only when SMAA's textures fail or for the video export's float frame (pipeline.cpp:4350). The pack keeps
  `FXAA` and `SMAA` as params (default on, not in the looks) so that FXAA can be chosen and `tmvs_preview --set` runs
  compare; with the defaults it does what the game does. SMAA's area and search textures are TMVS' own
  (`src/smaa/AreaTex.h`, `SearchTex.h`, MIT, THIRD_PARTY_NOTICES.md "SMAA"), written byte for byte as PNG by
  `tools/opentmf/make_smaa_textures.py` and declared `srgb: false`. Each of the four passes copies (or writes 0)
  when its smoothing is off, since a pack pass always runs. TMVS turns the edge smoothing off where MSAA drew the
  camera's edges (`g_msaa.resolved`, src/plugin.cpp:6213), in the video export with its own supersampling
  (plugin.cpp:6292) and before TAA with its jitter (pipeline.cpp:4349, `TAANoFXAA`); since host 5ea3caf the pack does the
  same with `frame.mode.y` (samples of the main pass) and `frame.mode.z` (samples per video frame), see below.
- **Night lamp floor** (`NightSurfaces`, shaders/tmvs.hlsl:4868) needs the game's own image next to the lit one
  (`s8`); TMVS runs it only with *Game light sources* off. The pack does not have it, the older games' white
  keeping (`u_Pass1.z`: ESWC, Sunrise, Original) and the HDR10 branch neither.
- **LUT:** `Lut` picks a LUT by index (`lut:@Lut`): the pack's own (index 0 is the identity) and then the player's
  `.cube` files from `<data>/plugins/data/tmvs-look/luts` (TMVS' `luts` folder), -1 = none.
- **Auto exposure at night** is 0.3 of its amount as in TMVS (`nightSky || mapNight`, src/pipeline.cpp:698): `mapNight` is
  `frame.mood.x` = Night here, `nightSky` is Sky 2 - 4 (pipeline.cpp:627-628; the ring world, 5, keeps all of it).
- **Sun colour of the split toning:** the host's `frame.sun_color` is linearised, TMVS blends the light's colour as the game
  sets it (src/plugin.cpp:7739, src/pipeline.cpp:664-671), so `final.wgsl` turns it back first. Until 2026-12-22 it did not,
  and bright areas came out too warm. My comparison missed it because `wgsl-check` handed the pack the raw colour too; it
  linearises it now, as the host does. The black hole's own colour (pipeline.cpp:672-676) is in as well.
- **Lens flare with the black hole:** TMVS takes the black hole for the sun (pipeline.cpp:619-655), so its ghosts come from
  there. Here they still follow the map's sun: OpenTMF would have to give its place in `frame.sun` and `frame.sun_view`.
- **Grain** is the same hash as TMVS and the same clock (`frame.time.x`), the noise is the same function.

The host requirements are in my hand-off list for the OpenTMF side (not in this repo).

## Files and tools

- `tmvs-look/plugin.json`: written by `tools/opentmf/make_manifest.py` (params with TMVS' ranges and labels from
  `tools/opentmf/fields.csv`, defaults = Vibrant at Medium).
- `tmvs-look/looks/*.ini`: written by `tools/opentmf/make_looks.py` from the mod's own preset code
  (`tools/presetdump.cpp`, `tmvs_presetdump`: applyPreset + applyIntensity for every preset and level).
- `tools/opentmf/wgsl-check`: Rust, wgpu 31 and naga 31 (the versions OpenTMF uses). `validate` checks every pass
  with the host's prelude (a copy of OpenTMF's `prelude.rs` of f891dc9, with `frame.mode` and `exposure.w`) and
  that no `depth` or `r32float` input is sampled (the host binds those unfiltered); `run` runs the pack headless
  on a frame (persistent targets as 1x1 starting at 0, `lut:@Param`, `--frame-mode 0..4`), `compare` measures two
  images.
- Host check: OpenTMF's own `tmf-shaderpack` crate (1963ffb, read with `git show` and built outside its repo with a
  ten-line `Pack::load` + every look at every level) accepts the pack. Not part of this repo (GPL-3.0 code).
- `tmvs-look/textures/smaa_area.png`, `smaa_search.png`: written by `tools/opentmf/make_smaa_textures.py` from
  `src/smaa/AreaTex.h`, `SearchTex.h` (SMAA, MIT).
- `tools/opentmf/tmcap.py`: a TMVS capture (F12, `.tmcap`) as the runner's input (image, OpenTMF depth, frame values).
- `tools/opentmf/parity.py`: the pack against the mod's HLSL (`tmvs_preview`), effect by effect.
- `tools/opentmf/package.py`: the ZIPs (`any`, `windows-x64`, `android-arm64`) and their index entry for OpenTMF's
  plugin index, locally (see the TMVS menu below).

```
cmake --build <build> --config Release --target tmvs_presetdump tmvs_preview
python tools/opentmf/make_looks.py <build>/Release/tmvs_presetdump.exe      (also writes plugin.json)
cargo build --release --offline --manifest-path tools/opentmf/wgsl-check/Cargo.toml
tmvs-wgsl-check validate opentmf/tmvs-look
python tools/opentmf/parity.py <build>/Release/tmvs_preview.exe tmvs-wgsl-check.exe <work dir> capture_462.tmcap ...
```

## The TMVS menu in OpenTMF (`native/`, hybrid package)

`opentmf/native` is the TMVS menu as the native part of the package (PLUGIN-API 8.4, hybrid: `kind` `native` with the
shader section). It is a port of `src/menu.cpp` and `src/config.cpp`. The pages, groups and order are the same, and
so are the texts, tooltips, ranges, defaults and reset logic. It is built against OpenTMF's ABI 1.1 header
(`native/third_party/opentmf`, from OpenTMF cc8d88c, MIT, see the LICENSE there) through the Horizon SDK's adapter
`horizon_on_opentmf.h`. The adapter has to be the one of horizon-host's tag `ui-core-v1.0.5` or newer: it tells a plugin
that is switched on again about the map it missed. CMake stops with an older export
(`git archive ui-core-v1.0.5 include ui-core sdk third_party/imgui third_party/stb`, unpacked into `HORIZON_HOST`).

- `src/tmvs_model.*`: config.cpp's port: presets, Intensity, presets per map type, manual pick per map, Custom,
  revert to base, your presets (`<data>/plugins/data/tmvs-look/looks/<name>.ini`, the folder the host reads too),
  share codes `TMVS1`, the Author's Shader `[TMVS:…]` in map comments, saving 1.5 s after the first change.
- `src/tmvs_tables.*`: written by `tools/opentmf/make_menu_tables.py` from `fields.csv`, `presets_raw.csv`,
  `kept.csv` (`tmvs_presetdump --raw/--kept`) and plugin.json: 180 fields, 15 presets, 189 tooltips.
- `src/tmvs_ui.*`: TMVS' own widgets, taken from menu.cpp: the setting rows with the round reset arrow, `< value >`
  choices, sliders, switches, foldable panels in columns, the help panel, the page symbols and the round tabs. OpenTMF's
  theme (Stadium, Exchange, Classic) picks the look, as Horizon's does (src/modules/hostbridge.cpp `themeOf`). TMVS'
  ImGui style is only set while our windows are drawn.
- `src/menu_pages.cpp`: the eleven pages in TMVS order (Shaders, Customize, Studio, Maps, Performance, Video, Resource
  packs, Misc, Clips, Settings, About) in TMVS' own window (menu.cpp:3395 `drawMenu`). F8 opens it over the game,
  in the menus and in the race. It has the same header (name, version, frame rate, Effects switch, layout, close)
  and the same page bar: round tabs in OpenTMF's Stadium theme (menu.cpp:3972), the side bar in Exchange and
  Classic (menu.cpp:3316).
  - Place and size as menu.cpp:3086: 24 px in, beside the game 30 % of the width (660..1500 px), or the whole
    screen with the layout button. The minimum is 620 x 480 (menu.cpp:3404).
  - Placed again only on a new screen size or layout; otherwise it stays where you put it, as in TMVS.
  - The page and the layout are saved (`General.MenuPage`, `General.MenuFull`) with TMVS' numbers.
  - In the side bar (Exchange, Classic) the symbol at a page's right end opens it in a window of its own
    (menu.cpp:3463), with "Keep open when the menu closes" and Opacity. Saved as `Windows.<page>`, in the form of the
    [Windows] lines of settings.ini.
  - Stadium shows what the setting under the pointer does in a panel on the right (menu.cpp:4128), from 820 px.
- Under Mods in OpenTMF's plugin menu there is one short entry: "TMVS menu: Open (F8)", preset, Intensity, presets
  per map type and Effects. The Mods tab strip had no room for eleven page names.
- `src/opentmf_main.cpp`: the state is saved in the plugin's settings and pushed to the host every frame.
  - The look and level go through `shader_set_look`. "" means auto per mood, while the pick equals the pack's
    `per_mood`. On ABI 1.0 it uses `shader_load_look("<look>-<level>")`.
  - Then every pack param goes through `shader_set_*` with its plugin.json type, plus `Lut` and `LutAmount`.
  - The params are pushed again when `shader_get_look` changes, and every 120 frames.
  - F7 sets `Enabled` (`tmvs.Enabled`, OpenTMF e6251b1) and switches every pass of the pack with `shader_set_enabled`.
  - F8 opens and closes the window. Both keys go through `register_hotkey`, so they work in the menu and in the race.
  - While the window is open the plugin holds the keyboard with `capture_keyboard` (OpenTMF 80c6be0, checked with
    `OTMF_HAS`). OpenTMF then shows the pointer in a race too, and Esc closes the window as in TMVS (overlay.cpp:503;
    an open popup takes it first, menu.cpp:1397). On an OpenTMF without it the keys and Esc stay the game's.
  - While the window is open and OpenTMF's own menu is not, the plugin sets `OTMF_HOST_FLAG_PHOTO`: other plugins' widgets,
    the bar and toasts leave the screen, as Horizon's do for TMVS (plugin.cpp:8021). My split times stay and can be moved.
    `host_flags` is the sum of everybody's flags, so mine is taken off for a moment when the plugin asks whether a photo
    or a video is being taken.
  - The split times' place is a widget of their own, which goes too. Its last place counts meanwhile. Without one yet (just
    switched on, a new map) the widgets stay for up to 8 more frames.
  - A page's own window that is kept open without the menu holds it only while the pointer is over the window. That is
    when TMVS shows its pointer (overlay.cpp:1043). Held all the time, the game would never get Esc.
- `src/autoquality.*`: `src/autoquality.cpp` with the same effects, order, thresholds and waits (20 s after a start or a
  pause, 4 s after a hitch). It measures in `on_frame` with its own clock and lowers only the copy of the settings that
  goes to the host, so nothing of it is saved. `src/gpu_passes.*` gives it OpenTMF's `gpu_times` under TMVS' pass names, so
  it cuts by measured cost and turns nothing off when the game or the CPU holds the frame rate back. It asks only in a
  race with auto quality on. While OpenTMF has no times yet it decides nothing. On a GPU without timestamps
  (NOT_SUPPORTED) it takes TMVS' path for such drivers: one effect per decision, without that check. In photo mode every
  effect is back on and nothing is decided; after it the same ones are off again (plugin.cpp:6212, 7844).
- `src/photo.*`: photo mode's panel (Ctrl+F6) and the compare split's bar, on OpenTMF's own photo mode
  (`photo_get_state`, `photo_set`: PLUGIN-API 8.6a, OpenTMF 703d949, checked with `OTMF_HAS`). OpenTMF has the other keys,
  the photos and the line at the top left. Without the two functions there is no panel, no bar and no Ctrl+F6, and the
  rows that need them say "Not in OpenTMF yet".
  - Panel as in overlay.cpp:337, hidden while a photo is taken. Bar as in menu.cpp:4265, hidden during a hi-res photo's
    tiles. The Misc page's windows are hidden all through photo mode, a page's own window only during the tiles.
  - The aperture is `General.PhotoDof`. While the mode is on, OpenTMF's own value is the current one: the wheel's steps are
    saved, and the param waits until the mode is off.
  - The split's other side goes to OpenTMF as the text of a look file with `[Info] Name=`, built-in presets too: at the
    menu's Intensity and under the name the menu shows. The camera's settings (`DepthOfField`, `FocusDistance`,
    `DofAutofocus`, `BokehSize`) and the machine's are not in it, so both sides share them. My own preset's file is read
    again once a second.
- `src/clips.*`, `src/clip_runs.*`, `src/clips_page.cpp`: the clips (instant replay) of `src/clips/`. `src/clips_host.*` is
  the only file that calls OpenTMF's recorder. See "Video export and clips".
- `src/misc.*`, `src/splits.cpp`, `src/confetti.cpp`, `src/replay.*`: the split times, the Session panel and the finish
  effects of `src/misc/`, drawn in `draw_overlay` in OpenTMF's theme.
  - `src/race.*` gives them the race: `get_car_state`, `get_checkpoint_times`, the ghosts' times and the events.
  - Best runs are in `<data>/plugins/data/tmvs-look/splits/<uid>.txt`, in TMVS' format.
  - The replays for "Replay file" and your best sectors come from TrackMania's `Tracks/Replays`, OpenTMF's `replays`
    folder and `<data>/plugins/data/tmvs-look/Replays`. They are only read, on a thread.
  - No checkpoint positions, no minimap, no line: only times and speeds.
- Tests (`native/build.cmd`):
  - `tmvs_autoquality_test`: `tools/aqtest.cpp`, plus order, waits, blocking the path with GPU times and the pass names.
  - `tmvs_replay_test`: `tools/replaytest.cpp`; with files or folders as arguments it reads real replays.
  - `tmvs_clips_test`: the run, name and buffer cases of `tools/clipstest.cpp`, checkpoint clips, and whole races against
    a made-up recorder.
  - `tmvs_exit_test`, `tmvs_exit_shutdown_test`: a process that loads the built library, uses split times and ends,
    without and with `shutdown`. The exit code has to be 0 (a thread nobody joined ended the game with 0xC0000409).
  - `tmvs_model_test` covers the model. It also holds share codes, map codes and preset files to `tests/tmvs_codes.txt`,
    which the mod's own code wrote (`tmvs_presetdump --codes`): every built-in preset at every Intensity, and twelve
    looks with most settings moved.
  - `tmvs_host_test` runs a fake host with the shader API (set_look/get_look as in 8.4, the look files, param
    types from plugin.json, the host's switch per mood, `capture_keyboard`). It draws the window and the Mods entry
    in every frame and checks:
    - pick a look; pick a level;
    - an edit makes Custom; reset;
    - F7/F8;
    - a restart keeps the choice;
    - auto per mood (Day, Night, Sunset);
    - ABI 1.0;
    - no param with a wrong type;
    - the window opens with F8, at TMVS' place and size, also full screen, and stays where it was moved;
    - every page in the round tabs and in the side bar;
    - Esc closes it with `capture_keyboard` and not without it;
    - drawing every page changes no setting;
    - a page in its own window, kept open without the menu, and who has the keyboard then;
    - Ctrl+click on a slider and the arrow keys on a choice;
    - every built-in preset's picture loads from `thumbnails/` beside the library;
    - a preset's own picture: when it is asked for, saved, and given up;
    - the Author's Shader in a race and in the editor, and "Set as Author's Shader";
    - GPU times are asked for only while they are on screen or auto quality works;
    - whole races: checkpoints, a late finish event, restarts, a respawn, a new best, ghosts, photo mode, watching a
      replay, another map, the menus, a restart of the game;
    - the F8 window hides OpenTMF's widgets, and they are back however it closes (`tests/widgets_part.h`); the split times
      stay, photo mode is still noticed, auto quality still measures;
    - auto quality with made-up frame and GPU times: what the host gets, and that none of it is saved;
    - photo mode with the two functions and without them: panel, bar, what hides when, the wheel's aperture, the texts for
      the split's other side (their size too), a look OpenTMF refuses or drops;
    - photo mode, clips and auto quality in one host: the keys, what is lowered where (race, photo mode, menus), the clips'
      message in photo mode but in no picture;
    - the rows' state and the resource packs with OpenTMF's own answers (`shader_host_key_known`, `get_mod_packs`) and
      without the two functions;
    - the mouse on everything the Video, Clips, Misc, Performance and Settings pages show, in every theme (`tests/lock_part.h`):
      no value of a row with a note changes, and with an OpenTMF that has it all they do;
    - what I found reading the code (`tests/review_part.h`): the plugin switched off, another map or another run, on
      again; split times switched on in a run; the best run's file replaced as a whole; a picture that throws; the
      Shaders page in its own window with the menu closed; the package's files on Android; an odd name in the LUT folder;
    - the pack's passes and host keys in the generated tables are those of `plugin.json`;
    - the resource packs in a folder and how the choices are saved.
  - `tmvs_host_test <data> --shots <out> <repo> [key=value ...]` draws every page in every theme without a graphics card, one PNG per
    page and scroll position, named like those of the mod's own `tmvs_menupreview`: made to lay them side by side. And
    `<theme>_photo.png`: photo mode's panel and the compare split's bar.
- Builds:
  - `tmvs-look.dll` (Windows x64, MSVC, static runtime)
  - `libtmvs-look.so` (Linux x64, `build_linux.sh` in WSL with g++ 13: static libstdc++ and libgcc, stripped;
    needs glibc 2.38; both tests run there too)
  - `libtmvs-look.so` (Android arm64, NDK 28, `c++_static`, stripped, `--exclude-libs,ALL`, `-Bsymbolic`)
  - All three export only `otmf_plugin_info` and `otmf_plugin_init`.
- `tools/opentmf/package.py` writes one ZIP per platform (`--build <BUILD_ROOT>`; a missing library is an error, `--allow-missing`
  leaves its platform out) and checks it with `check_package.py`. For a release GitHub does it: [docs/release.md](../docs/release.md).
  - `tmvs-look-<version>-windows-x64.zip`, `-linux-x64.zip` and `-android-arm64.zip`: the hybrid, with
    permissions `ui`, `read-game`, `game-control` (only for "Set as Author's Shader") and `shader`, and the preset pictures in `thumbnails/`.
  - The index entry has only these three, kind `native`, plus `SHA256SUMS.txt`.
  - `tmvs-look-<version>-shaders-only.zip`: the shader pack alone, for installing by hand.
    - It is not in the index: OpenTMF's installer compares the index's kind with the ZIP's plugin.json
      (install.rs:114), so a native product cannot fall back to a shader ZIP.
    - The name is outside the Hub's release pattern `<id>-<version>[-opentmf][-<platform>].zip`, so the Hub skips it.
  - Same id: the look and level saved by the pack (`shader.look`, `shader.level`) carry over.
- In OpenTMF's main menu the pack runs with `frame.mode.x == 4` (shader_packs.rs:20-22). No pass skips there; only
  depth of field stays off (dof.wgsl:51-56). TMVS does the same: it shades the menus' 3D backgrounds
  (plugin.cpp:7842), and its depth of field only runs in replays and the video export (plugin.cpp:6253).

### Video export and clips

Video: OpenTMF exports in a program of its own, started from its replay browser. It gets the values the host has at that
moment. Ten settings go there as `tmvs.<Key>`: `VideoCodec`, `VideoQuality`, `Video10Bit`, `VideoBitrate`,
`VideoEncoder`, `VideoFfmpegPreset`, `VideoOwnFrames`, `VideoShutter`, `VideoAspect`, `VideoExportBest`. The row of a key
OpenTMF does not know is locked, and so are the chips (YouTube, Cinema, ...) while it knows none of theirs. `VideoGrain` is in `passes/display.wgsl`: it scales the film grain in a video when samples are blended
(plugin.cpp:6294). With `VideoExportBest` OpenTMF raises `Quality` to High in the export's values only (plugin.cpp:6247);
the menus keep the Quality you picked. Auto quality lowers nothing while no map is drawn, so an export from the menus is
not reduced by it.

Clips: OpenTMF records, keeps the last seconds in memory and cuts a span into an MP4 (`clips_get_state`, `clips_save`). It
reads the recording's settings itself (`Clips.Enabled`, size, frame rate, bitrate, encoder, sound, buffer, HUD). The plugin
decides what is saved and when: finished runs, personal bests, sectors, the keys, the lists and the message. The
calls are compiled in only with an `opentmf_plugin.h` that has them and are asked for with `OTMF_HAS`.

OpenTMF 0.4.0 does not record clips yet: `clips_get_state` answers NOT_SUPPORTED, and the page is one line that says so.

Not as in TMVS:

- No "Game's AVI" among the formats; a saved one becomes MP4 (H.264).
- No HDR10, so "Dynamic range" has two choices and the HDR10 chip is off. No lens depth of field. Sound render is always on.
- The tooltip of Video encoder: both encoders run through ffmpeg, whose path is set in OpenTMF's launcher.
- OpenTMF 0.4.0 blends a video frame's samples from finished 8-bit pictures, not in HDR. `VideoOwnFrames`
  blends them in linear light, but lights are no brighter than white. So the choice is called "SDR (blended)", not "SDR (HDR
  blend)", and its tooltip and the one of the Cinema look promise no HDR and no lens depth of field. Keys and values are TMVS'.
- An export started while a map is drawn gets what auto quality has lowered.
- The clips' keys (F4, Ctrl+F4, Ctrl+Shift+F4) are changed in OpenTMF's settings, not on the page.
- Best times are in `<data>/plugins/data/tmvs-look/clip-bests.ini`, not in TMClips/bests.ini.
- Clips are in OpenTMF's folder. The page shows the one OpenTMF names. Where OpenTMF cannot record, the page is one line that says so.
  Without the two functions its rows are locked and nothing is saved: OpenTMF reads `Clips.Enabled` itself, and a later one would record because of a click today.
- Sound sources OpenTMF cannot record yet are in the list but not to pick.
- OpenTMF sends the finish event up to 30 frames late, on purpose: it waits for `is_pb`. The finish time is there at once, and
  the clip's end counts from that frame.

### Left out

- TAA switches: menu.cpp:65-71 `hiddenFromMenu`, as in TMVS.
- Fields of the older games: `Legacy*` and `ToneCurve` (overlay.cpp:898), and the ESWC/Sunrise menu colours
  (menu.cpp:3712-3727).
- The VR section (menu.cpp:3207): only with the VR mod.
- The 100 Hz replay copy (menu.cpp:2766-2777, src/smoothcopy.h): the tool behind it is not in TMVS' release
  either.
- Reload Ctrl+F9 and Trace F11 (keys.cpp:30-31), frame capture F12 (keys.cpp:29): developer tools.
- Check for updates (menu.cpp:2920, 3048): OpenTMF's plugin list does that, the row is locked.

### Not as in TMVS

- Fixed state in OpenTMF, shown greyed out with a note:
  - BlockDetail (Max)
  - GrassReach (3x)
  - DisableGameFX, ReadableGameDepth, DisableGameMSAA, GameGBuffer, CleanHighlights (on)
  - ShadeMenuBars (off)
  - These are D3D9 workarounds or engine limits that OpenTMF does not have.
- Note, not a change: OpenTMF keeps EngineLights on, as the TMVS default does (settings.h:36, pipeline.cpp:3297).
  Floodlit surfaces (NightSurfaces) only works without it (pipeline.cpp:4327), so in TMVS it has no effect at the
  default either. Both rows are greyed out.
- Folder and link buttons (menu.cpp:1784, 2040, 2944, 3062) open Explorer or the browser on Windows. On Linux and
  Android they copy the path or address.
- Preset pictures: the built-in ones ship as files in `thumbnails/` (TMVS: resources, thumbnails.cpp:81).
  A new preset's picture and "Update picture" (config.cpp:1492/1498) come from OpenTMF's `capture_view`. Only the
  preset's own look is taken: TMVS would also take a card's hover preview.
- GPU cost per effect (menu.cpp:85): OpenTMF's `gpu_times`, its passes and the pack's in TMVS' groups. The game's own
  scene is left out of the total.
- Resource packs: the list comes from OpenTMF (`get_mod_packs`), once each time the page opens and with "Refresh". An
  OpenTMF without it: my own search in the player's `Skins`. The choices are read by OpenTMF when a map loads. No "Apply now", no "Last map" line, no picture from
  inside the ZIP.
- Photo mode is OpenTMF's own (F6); its settings are the keys `tmvs.Photo*`, `SplitPhotoLabels` and `MapFileNames`.
  - "Hide editor" stays greyed out: OpenTMF has nothing for it.
  - Compare split needs a map (a race or replay on screen). In TMVS it can be switched on in the menus too and waits.
  - No message when Ctrl+F6 hides the panel: OpenTMF writes the line at the top left.
  - No line above the bar's list about light the preset cannot show (photo.cpp:568): it is about real night and the moon.
  - A split photo names my side "Your look" when the menu says "Custom" or the name of my own preset: OpenTMF writes the
    labels and knows built-in looks only (photo.cpp:114 takes the menu's name).
  - With the effects off, and on the split's "game's image" side, OpenTMF (c4da9fb) draws no depth of field. TMVS keeps the
    lens there (src/pipeline.cpp:3406, src/plugin.cpp:985).
  - "Hide car" leaves the brake lights' glow in the picture (OpenTMF c4da9fb).
  - With the pointer on the panel or the bar, Esc does not end photo mode (the plugin holds the keyboard then, or OpenTMF
    would show no pointer).
- The side bar does not name F12 (frame capture).
- Theme (menu.cpp:2915): the pages follow OpenTMF's style.
- Stadium's window has the blurred game behind it in TMVS (menu.cpp:4112 `glass`): `OtmfStyle.menu_blur`.
  Where it is 0 (an older OpenTMF, or Blur off), the ground is as dense as in the other themes (97 %), so the text stays
  readable. With a blur it is TMVS' tint (62 %) again, without a new build.
- Video, Resource packs, Misc and Clips are always in the bar. TMVS hides them in a game without their part
  (menu.cpp:3230-3237); here their rows say what waits for OpenTMF.
- Split times: "Record (TMX, auto)" compares with my best. The TMX download needs the `network` permission, which this
  package does not ask for.
- Split times, "Automatic place" (TMVS: "Top right"): TMVS has a fixed place (src/misc/splits.cpp:708). Here OpenTMF
  places them with the other plugins' widgets: in the left column, below what is there, off the game's speed and
  distance. An empty widget "Split times" holds the place (misc.cpp `HostSlot`), the windows are drawn over it with their
  own look, width and opacity. OpenTMF's layout moves, sizes and hides them too. Dragged in the F8 menu they stay there and
  the widget goes. Their text has the menu's size, as the other widgets'. Attached, the two take at most half the screen's
  height: a low window shows three checkpoint rows instead of five, and the session leaves out what does not fit.
- Split times: the speed at a checkpoint is the car's in the frame that reports it. A ghost has times but no speeds.
- Real night (`GameNight`) and Game moonlight (`EngineMoon`): OpenTMF does not bake the map's lightmap again, TMVS does. The
  light baked for the map's own time of day, the moon's too, stays. Lamps that burn only at night and the mood folder's
  textures follow the map's own time of day. The moon changes at once, in TMVS with the next map, so "(next map)" is
  gone from its tooltip (PLUGIN-API 8.6).
- Auto quality on a GPU without timestamps cannot see that the CPU or a frame limit holds the frame rate back.
- Auto quality: OpenTMF's GPU times are averages over a quarter second. TMVS' passes the host has no own pass for
  (ClearWater) count as 0 ms, so auto quality leaves them on.
- Preset files copied over from TMVS are rewritten as UTF-8 when the menu finds them (TMVS writes Windows' code page):
  OpenTMF reads UTF-8 only. Back in TMVS the settings are the same; umlauts in the description line show wrong there.
- Built-in slugs (`vibrant`, `golden-hour`, …) are rejected as names for your presets. The host would otherwise
  load your file in place of the built-in look.

### Waits for OpenTMF

A row OpenTMF has no function or host key for shows "Not in OpenTMF yet", is greyed out and takes no click. For the settings the pack
binds to a host key (`tmvs.<Key>`), the menu asks OpenTMF once at the start with `shader_host_key_known`: a key it knows
frees the row, without a new build; without it the row is locked. "Known" means that the value reaches OpenTMF, not that the effect is drawn yet.
OpenTMF 0.4.0 lacks four of them: `OverlapFix` (it has no build order of the blocks, PLUGIN-API 8.6), `TrailKeepRuns` (left out
on purpose: earlier runs' trails are a driving line), and `EvenBlockLight` and `RealisticClouds` (new in TMVS 2.3.1).
OpenTMF 0a79c9a does not know these; without the function they are the fixed list `kWaiting` in menu_pages.cpp:

- NeonTrail, TrailColor, TrailWidth, TrailTyres, TrailDuration, TrailKeepRuns
- CasterAlphaTest, GameSkyClouds, OverlapFix, GameNight, EngineMoon, EvenBlockLight, RealisticClouds
- MSAASamples (0 while Anti-aliasing is off), RenderScale, FsrSharpness

The list of what OpenTMF has to provide (host function or key per entry) went to OpenTMF on 21.12.2026. In short:

- video export: HDR10 (`VideoHdr`, `VideoHdrPeak`, `VideoHdrWhite`), lens depth of field; the ten keys above and the clips'
  two functions need an OpenTMF that has them
- photo mode's "Hide editor"
- minimap (replays and video export only)

## How close it is

`tools/opentmf/parity.py` on my captures 462 (sunset) and 463 (night), 2560x1440 (re-run 2026-12-20 with the pack of
this folder; the first run also had 449, day with the sun in view, and 444, day without it, whose files are no longer
on disk; the worst values below were from 463 in both runs, only the sunset and day cases are one capture fewer). Both sides start from the same HDR image: the game's picture, linearised, with TMVS'
lighting pass cut out in a copy of `tmvs.hlsl` that only the script uses (that pass also tames the sun glare the
game bakes into the road, which no screen pass can do). "Effect" is how much the case changes TMVS' own image
(mean difference to its neutral image, 8-bit steps), the rest is TMVS against the pack, worst of the four captures.

| Case | Effect | Mean diff. | 99th pct. | Pixels off > 4 | > 16 |
|---|---|---|---|---|---|
| neutral (tone curve only) | - | 0.51 | 2 | 0.88 % | 0.58 % |
| Exposure 0.6 | 11.5 - 17.0 | 0.41 | 1 | 0.48 % | 0.34 % |
| AutoExposure 1 | 0.8 - 4.2 | 0.53 | 2 | 0.84 % | 0.55 % |
| Contrast 1.3 | 10.3 - 11.1 | 0.49 | 7 | 1.50 % | 0.13 % |
| Saturation 1.5 | 3.1 - 12.3 | 1.51 | 32 | 5.45 % | 2.80 % |
| Vibrance 0.8 | 1.4 - 4.2 | 0.58 | 4 | 0.98 % | 0.73 % |
| Temperature 0.5, Tint -0.4 | 1.9 - 3.2 | 0.55 | 2 | 0.80 % | 0.53 % |
| Lift/Gamma/Gain | 36 - 47 | 0.48 | 1 | 0.60 % | 0.44 % |
| SplitToning 1 | 1.3 - 1.5 | 0.52 | 2 | 0.86 % | 0.59 % |
| ToneKnee 0.85 | 0.6 - 1.4 | 0.36 | 1 | 0.44 % | 0.00 % |
| Bloom 0.3, BloomRadius 0.9 | 5.0 - 9.1 | 0.61 | 3 | 0.95 % | 0.72 % |
| Bloom on light above white (x16) | 10.9 - 28.9 | 0.45 | 1 | 0.60 % | 0.44 % |
| LensFlare 1 on light above white (x16) | 0 - 1.5 | 0.51 | 2 | 0.88 % | 0.58 % |
| ChromaticAberration 1 | 2.2 - 7.4 | 0.56 | 2 | 0.86 % | 0.59 % |
| Vignette 0.8 | 6.2 - 12.3 | 0.68 | 5 | 1.04 % | 0.68 % |
| FilmGrain 0.15 | 3.5 - 5.1 | 7.14 | 24 | 58 % | 8.6 % |
| Sharpen 1 | 0.03 - 0.43 | 0.52 | 3 | 0.93 % | 0.58 % |
| DepthOfField 1, focus 12 m | 9.2 - 14.8 | 0.65 | 4 | 0.68 % | 0.01 % |
| LUT (a warm test look) | 5.3 - 6.8 | 0.58 | 5 | 1.01 % | 0.45 % |
| Vibrant, Medium | 3.0 - 5.1 | 0.94 | 17 | 2.57 % | 1.06 % |
| Vibrant, Extreme | 4.8 - 7.3 | 1.18 | 22 | 2.77 % | 1.41 % |
| Realistic, Medium | 3.7 - 4.9 | 0.57 | 3 | 0.92 % | 0.63 % |
| Golden Hour, High | 4.1 - 4.9 | 0.84 | 6 | 1.07 % | 0.61 % |
| Dreamy, Medium | 6.9 - 9.3 | 0.86 | 6 | 1.15 % | 0.73 % |
| Night, Medium | 1.5 - 3.0 | 0.65 | 3 | 0.85 % | 0.54 % |
| Replay Cinema, Extreme | 5.9 - 8.2 | 1.15 | 4 | 0.83 % | 0.17 % |

On the sunset capture every case except grain stays below 0.05 % of pixels off by more than 4
(depth of field and Replay Cinema: 0.7 and 0.8 %, the bokeh's sample noise; the depth of field is closer than in the
first run since the blur reads the closest depth of each 2x2 block like TMVS). The worst values above are
all from the night capture 463, and there only on floodlights and neon: TMVS lifts what the game drew nearly
white on night maps when *Game light sources* is off (`NightSurfaces`), which the reference had to be (its
lamp light needs the lighting pass). With TMVS' default (on) that step does not run. Saturation 1.5 pushes these
lamps furthest. Film grain is the same noise function on a different frame clock: equally strong (the
same mean change), not the same pixels. The lens flare shows only where far light above 2.5 meets a visible sun
(462); OpenTMF's scene rarely gets that bright (see above).

Not compared: `GameHdr` on (the wide shoulder needs the game's float image, which neither the previewer here nor
OpenTMF has), auto exposure and auto focus over time (one frame per run here; the host check above shows that a still
scene gives the same picture after one and after sixty frames), and everything the reference had cut out.

## In the real OpenTMF host

The pack loads and runs in OpenTMF (`render-bench --shader-pack opentmf/tmvs-look --shader-look <look> --shader-level
<level>`, the build of 2026-12-20 17:27, which is before the host's final commit f891dc9; the host's own
`tmf-shaderpack` crate of f891dc9, built outside the OpenTMF repo, loads the manifest and all 75 looks at every level
without a warning or an unknown key). Checked there: the look and level pick, `frame.mode.x` (no depth of field in
mode 0, depth of field in 1 and 3, mode 3 a little smoother with its 64 samples), the persistent focus and exposure
(one frame after a reset and sixty frames later give the same picture of a still scene, difference 0), the bound
glow, and that `depth` and the `r32float` targets are only ever read with `textureLoad` (the host binds them
unfiltered next to its one linear clamp sampler). The bloom pyramid, the 3D LUT (edge texel centres as in
shaders/tmvs.hlsl:4895) and the 13-tap samples read filterable `rgba16float` and behave as in D3D9.

Looks at Medium in the host's scenes (1920x1080, C15 at sunset, Sweet by day, "an easy night of tech" at night, the
host's improved look on) against the host's own picture without a pack, and TMVS' full pipeline (`tmvs_preview`,
Intensity Medium) against the game's own picture of my captures 462 (sunset) and 463 (night). Brightness is the mean
of luma (x = against the base picture), contrast the standard deviation of luma, saturation the mean HSV
saturation. The numbers are one scene each, the pictures are in `G:\Coding\_build\tmvs-opentmf-wgsl\host\`.

| Scene, look | Luma | Contrast | Saturation | Clipped (> 0.98) |
|---|---|---|---|---|
| OpenTMF sunset, base | 0.495 | 0.186 | 0.112 | 2.8 % |
| OpenTMF sunset, Vibrant / Realistic / Golden Hour / Night | x0.93 / 0.91 / 0.93 / 0.98 | x0.86 / 0.87 / 0.87 / 0.86 | x1.12 / 0.95 / 1.10 / 1.13 | 0 % |
| OpenTMF day, base | 0.499 | 0.226 | 0.307 | 2.1 % |
| OpenTMF day, Vibrant / Realistic / Golden Hour / Night | x0.91 / 0.89 / 0.91 / 0.94 | x0.91 / 0.92 / 0.94 / 0.94 | x1.16 / 0.96 / 1.03 / 1.06 | 0 % |
| OpenTMF night, base | 0.162 | 0.172 | 0.287 | 0.9 % |
| OpenTMF night, Vibrant / Realistic / Golden Hour / Night | x0.96 / 0.93 / 0.96 / 1.06 | x0.93 / 0.91 / 0.93 / 0.99 | x1.09 / 0.92 / 1.00 / 0.98 | 0 - 0.02 % |
| TMVS 462 (sunset), game image | 0.419 | 0.239 | 0.276 | 1.5 % |
| TMVS 462, Vibrant / Realistic / Golden Hour | x0.95 / 0.92 / 0.98 | x1.01 / 0.96 / 0.94 | x1.19 / 0.93 / 1.06 | 0.2 - 0.3 % |
| TMVS 463 (night), game image | 0.213 | 0.135 | 0.213 | 0.8 % |
| TMVS 463, Vibrant / Realistic / Night | x1.01 / 0.93 / 0.89 | x0.97 / 0.98 / 0.99 | x1.25 / 1.09 / 1.32 | 0.1 - 0.2 % |

The colour mood, brightness and saturation go the way TMVS goes: Realistic a little darker and less saturated than
Vibrant, Vibrant more saturated, highlights tamed. Where it differs, and why (measured, nothing was tuned to a
picture):

- **Contrast and highlights.** By day and at sunset the pack lowers the contrast to x0.86 - 0.94, TMVS keeps it
  (x0.94 - 1.01), and the brightest 1 % of the picture ends at 0.77 - 0.85 where TMVS ends at 0.83 - 0.91. That is the
  host's scene, not the pack: OpenTMF's materials are LDR (white = 1.0, its spec 8.2), the pack's tone curve puts 1.0
  at 0.72 linear, and nothing is above it. In TMVS the lighting pass and the game's float image (`GameHdr`) put light
  above 1 into the same curve (sun light, bounce, lamps). On identical images the pack and the HLSL differ by 0.5
  steps on average (table below), so the curve is the same; the missing input is what is different.
- **Saturation** of Vibrant is x1.09 - 1.16 against x1.19 - 1.25 in TMVS, same cause (less light in the lit parts, so less
  chroma after the curve) plus the host's sky.
- **Warming (Golden Hour) and darkening (Night by day):** TMVS' Golden Hour warms the sunset capture (red/blue 0.91 to 1.03)
  and its Night look darkens a day capture to x0.27; in the pack Golden Hour moves red/blue by 0.02 and Night by day only
  x0.94 - 0.98. Both come from the parts of the presets that are not screen passes (sun light and ambient tint, `SkyNight` and
  `NightDepth` day-for-night, long shadows), which the pack does not have and OpenTMF does not offer as pack functions
  yet (spec 8.5). On a real night map the Night look matches (x1.06 against TMVS' x0.89 on its night capture).
- **Bloom** is the same pass; the share of clipped pixels falls from 2 - 3 % to 0 % in the host (0.2 - 0.3 % in TMVS).
  The halos' strength is compared below (re-run 2026-12-21 on the build 1963ffb).

### Re-run on OpenTMF 1963ffb (2026-12-21)

Same scenes, same command lines (`render-bench --fv ... --postfx --improved 1023 --anim-time 5`, 1920x1080, MSAA 4),
the build of the Desktop folder (1963ffb: sky, clouds, haze, light pass A/B). Pictures and numbers:
`G:\Coding\_build\tmvs-opentmf-wgsl\compare3\` (`host\`, `halo\`, `world\`, `tmvs\`, `stats-old-new.txt`, `halo.txt`).

- **The new build alone changes nothing for the pack of 3ff7239.** All 15 pictures (3 scenes x base + 4 looks) are pixel-identical to the
  run of the 17:27 build (mean difference 0.00, every ratio above unchanged). That is by design of the host: its TMVS
  world chain (`crates/tmf-render/src/tmvs/`) only runs when an active pack binds at least one `tmvs.<Key>` param
  (docs/PLUGIN-API.md 8.6 at 1963ffb); the pack of that run (3ff7239) bound none (its host params were `improved.*`), so nothing ran.
  The contrast, highlight and saturation gap of the table above is therefore unchanged.
- **Does the world chain close it? Partly.** First experiment (a hand-picked subset, superseded by the next section): a copy with `tmvs.SunColor`, `SkyColor`,
  `GameSunColor`, `GameHdr` bound and `SunLight` 0.45, `AmbientTint` 0.40, `FogDensity` 0.0375, `FogSunScatter` 0.45,
  `HazeDistance` 1, `FogHeightFalloff` 0.6, `HighlightBoost` 2.6 added (the Vibrant Medium values of `tmvs_presetdump`).
  Vibrant, host picture against the base picture, pack alone / with the chain:

  | Scene | Contrast | Brightest 1 % (absolute) | Saturation | Luma |
  |---|---|---|---|---|
  | sunset | x0.86 / x0.86 | 0.781 / 0.782 | x1.12 / **x1.24** (TMVS x1.19) | x0.93 / x0.94 |
  | day | x0.91 / x0.88 | 0.836 / **0.916** (TMVS 0.83 - 0.91) | x1.16 / x1.17 | x0.91 / x0.91 |
  | night | x0.93 / **x0.95** | 0.845 / 0.856 | x1.09 / x1.10 | x0.96 / x0.97 |

  So light above 1 does what the cause analysis said for the highlights (day) and the sunset saturation; the contrast
  does not move as a whole (sunset unchanged, day lower), so "LDR input" is one cause, not the only one. Shadows, AO
  and GI are translated but not wired in the host yet, which also keeps the dark side of the contrast where it is.
- **Bloom halo.** Change of the picture when `Bloom` goes from 0 to the look's value (Vibrant Medium 0.06), 99.9th
  percentile of the luma change and share of pixels that change by more than 4/255:

  | Picture | 99.9th pct. | Pixels > 4/255 |
  |---|---|---|
  | TMVS 462 sunset, Vibrant / Night | 0.066 / 0.022 | 2.6 % / 0.6 % |
  | TMVS 463 night, Vibrant / Night | 0.056 / 0.080 | 1.6 % / 2.7 % |
  | OpenTMF sunset, pack alone | 0.013 | 0.1 % |
  | OpenTMF night, pack alone | 0.012 | 0.1 % |
  | OpenTMF sunset, pack + `tmvs.*` chain | 0.050 | 1.1 % |
  | OpenTMF night, pack + `tmvs.*` chain | 0.025 | 0.5 % |

  The pass is the same (on identical HDR images the pack's bloom differs from TMVS' by 0.34 - 0.61 steps on average,
  also at x16 light, table above), but in the host with LDR input it is about 5 times weaker than in TMVS (Vibrant), because there is
  hardly any light above white to bloom. With the chain's light above 1 it comes to 45 - 76 % of TMVS' value (night - sunset).
  The mean luma moves by -1.0 to -1.7 % with bloom on in both (the bloom also pulls the highlights down), same sign.
- **Neon glow** is not the pack's. The host's `improved.glow` (the pack binds `BorderGlow` to it) is the host's own
  implementation of neon and lamp glow, TMVS' `BorderGlow` only covers the neon strips (lamps have `LampGlare`,
  `LampHaze`, `Floodlights`, which stay as they are in both runs). `BorderGlow` 0 against the look's value, Vibrant:
  host night 99.9th pct. 0.26, 19 % of pixels over 4/255, mean luma +8 %; TMVS 463 night 0.13, 1.6 %, +0.6 %;
  host sunset 0.16, 12 %; TMVS 462 sunset 0.005, 0.04 %. Night look (factor 1.5): host 0.35 / 24 % / +11 %, TMVS 463
  0.18 / 1.6 % / +0.7 %. So the host's glow is about twice as bright at its peaks and covers ten times more of the picture
  than TMVS' neon glow. Caveat: different maps (my captures 462/463 against C15 and "an easy night of tech"), and the host
  glow includes lamps. The host's glow is its own pass, so this stays a host-side difference; the pack has no way to
  change the shape (one factor only).

### With all 75 `tmvs.*` keys bound (2026-12-21)

Same scenes and command lines, the pack with every look's own TMVS values (not a subset). Pictures:
`G:\Coding\_build\tmvs-opentmf-wgsl\compare4\` (`host\`, `halo\`, `stats-before-after.txt`, `halo.txt`). The pack loads in
the host's own `tmf-shaderpack` of 1963ffb with 0 warnings and all 75 looks apply at every level without an unknown key;
75 params are bound to `tmvs.*`. Against the base picture (no pack), before (pack of 3ff7239) / after:

| Scene, look | Luma | Contrast | Brightest 1 % | Saturation |
|---|---|---|---|---|
| sunset, Vibrant | x0.93 / x0.94 | x0.86 / x0.86 | 0.781 / 0.783 | x1.12 / **x1.25** |
| sunset, Realistic | x0.91 / x0.92 | x0.87 / x0.86 | 0.772 / 0.773 | x0.95 / x0.96 |
| sunset, Golden Hour | x0.93 / x0.95 | x0.87 / x0.82 | 0.779 / 0.760 | x1.10 / x1.26 |
| day, Vibrant | x0.91 / x0.93 | x0.91 / x0.92 | 0.836 / **0.916** | x1.16 / x1.13 |
| day, Realistic | x0.89 / x0.90 | x0.92 / x0.89 | 0.826 / 0.901 | x0.96 / x0.95 |
| day, Night | x0.94 / **x0.27** | x0.94 / x0.49 | 0.848 / 0.792 | x1.06 / x1.24 |
| night, Vibrant | x0.96 / x1.00 | x0.93 / x0.94 | 0.845 / 0.856 | x1.09 / x1.06 |
| night, Golden Hour | x0.96 / **x1.70** | x0.93 / x1.52 | 0.844 / 0.855 | x1.00 / x0.92 |
| night, Night | x1.06 / x0.80 | x0.99 / x0.88 | 0.880 / 0.880 | x0.98 / x1.20 |
| TMVS 462 sunset, Vibrant / Realistic / Golden Hour | x0.95 / 0.92 / 0.98 | x1.01 / 0.96 / 0.94 | 0.910 / 0.856 / 0.828 | x1.19 / 0.93 / 1.06 |
| TMVS 462, Night (on a sunset) | x0.27 | x0.28 | 0.322 | x1.39 |
| TMVS 463 night, Vibrant / Realistic / Golden Hour / Night | x1.01 / 0.93 / 1.81 / 0.89 | x0.97 / 0.98 / 1.87 / 0.99 | 0.716 / 0.696 / 0.759 / 0.716 | x1.25 / 1.09 / 1.16 / 1.32 |

(The full table of all 12 cases is `stats-before-after.txt`; TMVS' own images are other maps, so only the direction and size
of the change count.) What the keys changed: the day-for-night of Night by day (x0.27, TMVS x0.27 on its sunset capture)
and the lift of Golden Hour on a night map (x1.70, TMVS x1.81) now work, which were the two gaps named above; sunset
saturation of Vibrant (x1.25, TMVS x1.19) and the brightest 1 % by day (0.916, TMVS 0.83 - 0.91 on its captures) too; the
clipped share is 0.1 - 0.6 % (TMVS 0.1 - 0.3 %). Still open: the contrast at sunset stays x0.82 - 0.86 (TMVS x0.94 -
1.01), shadows, AO and GI of the lighting pass are not in the host's picture yet, and the host's sunset is not the
capture's, so I would not read more into single numbers. The Night look at the host's sunset is x0.63 where TMVS' sunset
capture goes to x0.27; I did not look into why (the day-for-night factor `SkyNight` depends on the scene's sun and mood).

Bloom halo again (99.9th percentile of the change by `Bloom` 0 to the look's value / pixels over 4/255), host with the
bound keys against TMVS from the table above:

| Picture | 99.9th pct. | Pixels > 4/255 |
|---|---|---|
| TMVS 462 sunset, Vibrant / Night | 0.066 / 0.022 | 2.6 % / 0.6 % |
| host sunset, Vibrant / Night (before: 0.013 / 0.013) | 0.051 / 0.066 | 1.2 % / 3.0 % |
| TMVS 463 night, Vibrant / Night | 0.056 / 0.080 | 1.6 % / 2.7 % |
| host night, Vibrant / Night (before: 0.012 / 0.013) | 0.026 / 0.067 | 0.5 % / 2.3 % |

The bloom halo is now within a factor 0.5 - 3 of TMVS' (Vibrant: 77 % at sunset, 46 % at night) where it was a fifth.
The neon glow is unchanged (the host's own `improved.glow`, see above): 99.9th percentile 0.17 / 0.25 (Vibrant sunset /
night), 12 % / 18 % of the pixels.

### Host ccf94a9: engine lights, neon spill, AO, sun shadows, GI (2026-12-21)

New in the host: lamps and particles above white (`PS_GameImageAdded`), `NeonLight` spill, point sampling as TMVS binds
it, AO, screen-space sun shadows and GI. With the chain running, the improved look's glow, haze, sun disc and AO are off;
the neon comes from `tmvs.BorderGlow`. Pack change: `BorderGlow` binds `tmvs.BorderGlow` instead of `improved.glow`,
`Floodlights` and `LampSkyHalos` are new params bound to `tmvs.Floodlights` / `tmvs.LampSkyHalos` (78 `tmvs.*` keys, 105
params), values from `tmvs_presetdump` in every look and level. The lamp input `lamps` and `tmvs.LampGlare`/`LampHaze` are
not in 8.6 at ccf94a9 (nor in `tmf-shaderpack`), so `PS_Final`'s lamp scale is not built. Pictures and numbers:
`G:\Coding\_build\tmvs-opentmf-wgsl\compare5\` (`host\`, `halo\`, `timing\`, `stats-4-5.txt`, `halo.txt`), the same scenes
and command lines as before, render-bench of `G:\Coding\_build\tmnf-rust\rb-ccf94a9\`. The base pictures without a pack are
unchanged (mean difference 0.00). Host check: `tmf-shaderpack` of ccf94a9 loads the pack with 0 warnings, 78 params bound,
all 75 looks at every level without an unknown key, and applying look A then B equals B on the defaults for all 3600 pairs.

Host picture against the base picture, previous build (1963ffb) / ccf94a9, Vibrant and the extremes; TMVS for comparison:

| Scene, look | Luma | Contrast | Brightest 1 % | Saturation |
|---|---|---|---|---|
| sunset, Vibrant | x0.94 / x0.94 | x0.86 / x0.86 | 0.783 / 0.780 | x1.25 / x1.21 |
| sunset, Realistic | x0.92 / x0.91 | x0.86 / x0.87 | 0.773 / 0.771 | x0.96 / x0.89 |
| day, Vibrant | x0.93 / x0.95 | x0.92 / x0.89 | 0.916 / 0.838 | x1.13 / x1.15 |
| day, Night | x0.27 / x0.26 | x0.49 / **x0.29** | 0.792 / **0.248** | x1.24 / x1.27 |
| night, Vibrant | x1.00 / x1.10 | x0.94 / x1.04 | 0.856 / 0.912 | x1.06 / x1.08 |
| night, Golden Hour | x1.70 / x1.78 | x1.52 / x1.57 | 0.855 / 0.918 | x0.92 / x0.94 |
| night, Night | x0.80 / x0.97 | x0.88 / x1.01 | 0.880 / 0.904 | x1.20 / x1.10 |
| TMVS 462 sunset, Vibrant | x0.95 | x1.01 | 0.910 | x1.19 |
| TMVS 462, Night | x0.27 | x0.28 | 0.322 | x1.39 |
| TMVS 463 night, Vibrant / Golden Hour / Night | x1.01 / 1.81 / 0.89 | x0.97 / 1.87 / 0.99 | 0.716 / 0.759 / 0.716 | x1.25 / 1.16 / 1.32 |

All 12 cases: `compare5\stats-4-5.txt`. The day-for-night of Night by day now matches TMVS in the whole distribution (luma
x0.26 / contrast x0.29 / brightest 1 % 0.248, TMVS on its sunset capture x0.27 / x0.28 / 0.322); on a night map Vibrant
and Night come to TMVS' brightness (x1.10 against x1.01, x0.97 against x0.89), Golden Hour to its lift (x1.78 against
x1.81). The brightest 1 % by day went back to 0.838 (0.83 - 0.91 in TMVS), the contrast at sunset is still x0.82 - 0.87
(TMVS x0.94 - 1.01), saturation of Vibrant at sunset x1.21 (x1.19). The clipped share is 0.05 - 0.46 %.

Halo (change by `Bloom` / `BorderGlow` from 0 to the look's value, 99.9th percentile of the luma change, Vibrant / Night
look), previous build / ccf94a9 against TMVS:

| | Bloom, sunset | Bloom, night | Neon, sunset | Neon, night |
|---|---|---|---|---|
| TMVS (462 / 463) | 0.066 / 0.022 | 0.056 / 0.080 | 0.005 / 0.003 | 0.133 / 0.177 |
| host 1963ffb | 0.051 / 0.066 | 0.026 / 0.067 | 0.172 / 0.242 | 0.254 / 0.345 |
| host ccf94a9 | 0.022 / 0.028 | 0.036 / 0.043 | 0.115 / 0.162 | 0.000 / 0.000 |

Bloom is between 0.3 and 1.3 times TMVS' (sunset Vibrant 0.33, night Vibrant 0.64, Night look at night 0.54, Night look at
sunset 1.3). Neon: on the night track no neon strip is in the picture, `tmvs.BorderGlow` 0 against the look's value changes
nothing (0 pixels), where the improved look's glow (lamps included) changed 18 % of it; the sunset track changes 0.9 % (Vibrant)
and 0.4 % (Night) of the pixels, TMVS 462 0.04 %. So the neon glow is no longer a lamp glow; no comparison with TMVS'
night capture on a map with neon strips was made here.

GPU time per pass of the host's TMVS chain (`render-bench --tmvs-timing`, C15 sunset, 1920x1080, MSAA 4, Vibrant, 300
frames, RTX 2080 Ti): Medium and Extreme give the same chain, 1.91 ms and 1.89 ms (the levels only change the pack's own values,
the host's passes are the same): `PS_LightSurfaceEngine` 0.52, `PS_LightingEngine` 0.20, `PS_OcclusionShadow` 0.18,
`PS_Reflect` 0.15, `PS_GI` 0.11, `PS_Clouds` 0.09, `PS_SkyAverage` 0.07, `PS_GameImageAdded` 0.06, `PS_SpillDownSource`
0.06, `PS_LinearDepth` 0.05, `PS_Prepare` 0.05, `PS_SpillSourceEngine` 0.05, the rest below 0.03. The host's own passes take
0.45 ms (PostFx 0.19). The pack's passes are not in this list.

### Host 520e164: material mask, lamp pyramid (2026-12-21)

New in the host (fae0f35, 520e164): the material mask (`tmvs.GameMaterials`), the neon glow chain by material, the lamp
pyramid with `tmvs.LampGlare` / `tmvs.LampHaze`, a float main target while the chain runs with `GameHdr`. Pack changes:

- **`lamps` input in `final`** (binding 5, 1/8 size, `Rgba16Float`, linear: TMVS s10, `m_lampUp[0]`). `final.wgsl` adds, right
  after the bloom mix as in `shaders/tmvs.hlsl:4794-4801`, `lamp.rgb * glare + tint * lamp.a * haze`, `tint = min((lamp.rgb + 1e-5) /
  (luma + 1e-5), 3)`, with the scale of `src/pipeline.cpp:4263-4264` / `3330-3331`: glare = `Floodlights` x clamp(`LampGlare`, 0, 1) x
  0.4 / 7.4416 (7.4416 = sum of 1.2^i, i = 0..4: `glareNorm`, pipeline.cpp:4240-4247), haze = `Floodlights` x max(`LampHaze`, 0) / 5
  (`hazeNorm` 5). OpenTMF's 8.3 formula is the same as TMVS', no deviation. The pack reads `Floodlights` itself (its own
  param, bound to `tmvs.Floodlights`); the host's pyramid holds the light at `Floodlights` 1 (as the TMVS source does), so
  the pack must apply it. The pack's `wgsl-check` runner binds a black `lamps` image (the chain's value when it is off).
- **`materials` is not an input.** In TMVS' `PS_Final` s13 is read in one place only: the night-map lamp floor
  (`NightSurfaces`, `u_Lut.w`, hlsl 4868-4874, `bright *= 1 - s13.b` under a night sky), plus debug view 8. That branch runs
  only with the game's own image s8 and without EngineLights (pipeline.cpp:4326-4331), the host's chain runs with
  `GameHdr` (engine lights on) and a pack gets no s8. Binding the mask for it would be dead code, so the pack has no
  `materials` input; the mask works inside the host's chain (AO, reflections, neon glow) and is steered by `tmvs.GameMaterials`.
- **New keys:** `GameMaterials` (bool, 1), `LampGlare` (0..1), `LampHaze` (0..4) with the preset values; the other keys of
  8.6 are the same as at ccf94a9 (TMVS_COUNT 81 = 78 + these three). 108 params, all 81 keys bound; `tmf-shaderpack` of 520e164
  loads the pack with 0 warnings, 3600 look pairs A-then-B equal B on the defaults, `validate` 21 passes.

Same scenes, command lines and measures as for ccf94a9 (`G:\Coding\_build\tmvs-opentmf-wgsl\compare6\`, render-bench
of `G:\Coding\_build\tmnf-rust\rb-520e164\`; the base pictures without a pack are unchanged, difference 0.00). The aurora
is not deterministic in the host (up to 4/255), so differences below that are noise. ccf94a9 / 520e164, against the base picture:

| Scene, look | Luma | Contrast | Brightest 1 % | Saturation |
|---|---|---|---|---|
| sunset, Vibrant | x0.94 / x0.90 | x0.86 / x0.88 | 0.780 / 0.781 | x1.21 / x1.32 |
| sunset, Golden Hour | x0.95 / x0.84 | x0.82 / x0.89 | 0.755 / 0.755 | x1.22 / x1.34 |
| day, Vibrant | x0.95 / x0.96 | x0.89 / x0.88 | 0.838 / 0.842 | x1.15 / x1.13 |
| day, Night | x0.26 / x0.26 | x0.29 / x0.33 | 0.248 / 0.268 | x1.27 / x1.25 |
| night, Vibrant | x1.10 / x1.17 | x1.04 / x1.06 | 0.912 / 0.886 | x1.08 / x0.99 |
| night, Golden Hour | x1.78 / x1.75 | x1.57 / x1.62 | 0.918 / 0.895 | x0.94 / x0.98 |
| night, Night | x0.97 / x1.05 | x1.01 / x1.03 | 0.904 / 0.875 | x1.10 / x1.00 |
| TMVS 462 sunset, Vibrant / Golden Hour | x0.95 / 0.98 | x1.01 / 0.94 | 0.910 / 0.828 | x1.19 / 1.06 |
| TMVS 463 night, Vibrant / Golden Hour / Night | x1.01 / 1.81 / 0.89 | x0.97 / 1.87 / 0.99 | 0.716 / 0.759 / 0.716 | x1.25 / 1.16 / 1.32 |

All 12 cases: `compare6\stats-5-6.txt`. Vibrant at sunset is now x0.90 (TMVS x0.95) and a little more saturated than
TMVS (x1.32 against x1.19); Golden Hour at sunset got darker (x0.84, TMVS x0.98) and more contrasty (x0.89, TMVS x0.94); the
contrast at sunset moved from x0.82 - 0.86 to x0.88 - 0.89. On the night map the brightness rose further (Vibrant x1.17, TMVS
x1.01) and its saturation fell to x0.99 (TMVS x1.25). The Night look at night matches the brightness (x1.05, TMVS x0.89) less
well than before (x0.97).

Halos, 99.9th percentile of the luma change / pixels over 4/255, look's value against 0 (Vibrant | Night look):

| | Host sunset | Host night | TMVS 462 | TMVS 463 |
|---|---|---|---|---|
| Bloom | 0.023 / 0.35 % \| 0.031 / 2.0 % | 0.056 / 0.7 % \| 0.053 / 1.3 % | 0.066 / 2.6 % \| 0.022 / 0.6 % | 0.056 / 1.6 % \| 0.080 / 2.7 % |
| Neon (`BorderGlow`) | 0.151 / 1.7 % \| 0.210 / 0.7 % | 0 / 0 % \| 0 / 0 % | 0.005 / 0.04 % \| 0.003 / 0 % | 0.133 / 1.6 % \| 0.177 / 1.6 % |
| Lamps (`LampGlare` and `LampHaze` 0) | 0.020 / 0.25 % \| 0.043 / 0.7 % | **0.059 / 22 %** \| **0.064 / 25 %** | - | 0.055 / 3.8 % \| 0.121 / 7.5 % |

(ccf94a9 values for comparison: Bloom host night 0.036 / 0.043, sunset 0.022 / 0.028.) Bloom is now level with TMVS at
night (Vibrant 0.056 = 0.056) and below it at sunset (0.023 against 0.066). The lamps' glow has a peak like TMVS' (0.06 against
0.055 - 0.12) but covers 22 - 25 % of the picture where TMVS' covers 4 - 7 % (different map: C15 / "an easy night of tech" against
463, so the area is only a hint, the peak is the more reliable number). The neon glow with the material mask: the night track has no
neon strip in the picture (0 pixels), the sunset track 0.15 / 0.21 (TMVS 462: 0.005 / 0.003), so on that map the host paints a neon
glow where TMVS paints almost none; I did not find out what it takes for neon (colour or material class) there.

Golden Hour by day with the long shadows (host: Sweet; TMVS: my captures 471 and 475, IslandA1; **another map**, only a rough
comparison): `LongShadows` 0 against the look's value changes the host picture by 3.0 % of the pixels over 4/255, mean luma -0.0015,
99.9th percentile 0.006; in TMVS 27 % (471) and 35 % (475) of the pixels, mean luma -0.010 and -0.016. The long shadows are about
5 - 10 times weaker in the host picture (shadows off altogether: -0.004 mean luma in the host, -0.012 / -0.018 in TMVS), which can be the
map (Sweet is open) as much as the host.

GPU time (`--tmvs-timing`, C15 sunset, 1920x1080, MSAA 4, Vibrant, 300 frames, RTX 2080 Ti): chain Medium 2.63 ms, Extreme 2.45 ms
(ccf94a9: 1.91 / 1.89), the pack's own passes 0.43 ms in both (`final` 0.085, `exposure-meter` 0.055, `sharpen` 0.052,
`display` 0.035, `dof-composite` 0.033, `bloom-down-1` 0.029, `depth copy` and `hdr out` 0.025 each, all others below 0.02),
the host's own passes 0.53 ms. Largest chain passes: `PS_LightSurfaceEngine` 0.52, `PS_LightingEngine` 0.21 - 0.22,
`PS_OcclusionShadow` 0.20, `PS_Reflect` 0.15, `PS_GI` 0.11, `PS_Volumetric` 0.085, `PS_Clouds` 0.085. The frame rate of the
run was 118 / 151 FPS (median 7.2 / 5.9 ms, p99 33 / 21 ms) against 284 / 264 at ccf94a9 with the GPU passes adding up to only about 3.6
ms: the frame is not GPU-bound in this run (the host's CPU side or another process on the machine), I did not look into it.

### Host dafcecd: GameHdr shoulder, SkyColorDrop, FXAA and SMAA (2026-12-21)

Pack changes: the tone shoulder takes 3.0 with `GameHdr` (above, "Tone curve with `GameHdr`"); `SkyColorDrop` is bound to
`tmvs.SkyColorDrop` (the only new key in 8.6 at dafcecd; 82 keys, 112 params; Golden Hour 7 at every level, every other
look 0); FXAA and SMAA as four after-scene passes (above, "Edge smoothing"); `display` is `rgba8unorm` with the luma in
alpha. Host check: `tmf-shaderpack` of dafcecd loads the pack with 0 warnings, 82 params bound to `tmvs.*`, all 75 looks at
every level without an unknown key, 3600 look pairs A-then-B equal B on the defaults; `validate` 25 passes.

Against TMVS on my own captures: OpenTMF's `render-bench --tmcap-input` (dafcecd, `G:\Coding\_build\tmnf-rust\rb-dafcecd\`)
feeds the capture's float image, added light, depth and materials into the host chain and the pack, `tmvs_preview` renders
the same capture with the same preset at Medium (OpenTMF's `capab.sh`, my copy `compare7\capab7.sh`). Golden Hour with
`SunElevation=-1` on both sides, since `tmvs_preview` does not apply the preset's sun height (preview.cpp:1076-1081). Mean
absolute difference in 8-bit steps (and pixels off by more than 8), pack of c5d59e1 / this pack, 2560x1440, MSAA 8:

| Capture | Vibrant | Golden Hour |
|---|---|---|
| 462 | 2.68 (14.0 %) / 0.80 (0.32 %) | 6.04 (26.1 %) / 0.85 (0.31 %) |
| 463 | 1.45 (7.9 %) / 0.88 (0.16 %) | 8.59 (42.2 %) / 1.27 (0.60 %) |
| 464 | 2.87 (15.7 %) / 0.80 (0.30 %) | 6.69 (26.6 %) / 0.85 (0.29 %) |
| 465 | 2.88 (15.8 %) / 0.80 (0.32 %) | 6.21 (26.5 %) / 0.84 (0.29 %) |

Both sides with their defaults, so TMVS' reference has SMAA and the old pack had none. With the edge smoothing off on both
sides (`FXAA=0`) the old pack gives 2.28 - 2.50 (Vibrant, 462/464/465) and 5.68 - 8.35 (Golden Hour), this one 0.75 - 0.85.
What did it: Golden Hour on 462 with `SkyColorDrop` 0 is 4.08 (with it 0.85); the rest is the shoulder (and the 8-bit display
target). SMAA and FXAA themselves, as the change they make to each side's own image (with against without): SMAA changes
5.12 % / 5.07 % of the pixels (pack / TMVS, 462 Vibrant; 4.79 / 4.74 % on 464, 2.60 / 2.56 % on 463), on the same pixels
(4.63 % both), with a correlation of 0.95 and a mean absolute change of 0.469 / 0.464; FXAA (`SMAA=0`) on 464: 8.67 / 8.65 %,
correlation 0.97. The remaining difference at the edges (0.2 - 0.3 % of the pixels over 8) is where the input differs
slightly and the edge detection decides the other way. Pictures and numbers: `G:\Coding\_build\tmvs-opentmf-wgsl\compare7\`
(`before\`, `after\`, `attrib\`, `before.txt`, `after.txt`, `aaeffect.py`). Not measured: GPU time of the four new passes
(they run, copying, also with the edge smoothing off).

### Host 5ea3caf: TAA host step, MSAA in the prelude (2026-12-21)

OpenTMF 5ea3caf (PLUGIN-API 8.3 and 8.6) runs TMVS' TAA (`PS_TAA`) itself, at the place a pack's plan names with
`{"host": "taa", "input": ..., "output": ...}`, and gives the prelude `frame.mode.y` (MSAA samples of the main pass, 1 = off)
and `frame.mode.z` (samples per video frame in the export, else 1). Pack changes:

- **Plan:** `{"host": "taa", "input": "aa_out", "output": "taa_out"}` between `smaa-blend` and `sharpen`, as TMVS' chain
  Final -> [FXAA | SMAA] -> [TAA] -> Sharpen (src/pipeline.cpp:4356, TAA 4412-4438). `aa_out` is `rgba8unorm` (TMVS' TAA
  reads `m_ldr`/`m_ldr2`, A8R8G8B8, pipeline.cpp:299-300), `taa_out` `rgba16float` (TMVS writes `m_taa`, A16B16G16R16F,
  pipeline.cpp:4345-4346). `sharpen` reads `taa_out`; with TAA off the host lets it read `aa_out` under that name (no copy).
- **Sharpening with TAA:** `sharpen.wgsl` takes `TAASharpen` as TMVS' `u_Pass1.x` (`taaSharpen = TAA && TAASharpen > 0.001`,
  pipeline.cpp:4352-4355, 4450): the pass also runs at `Sharpen` 0, keeps the pixel where `Sharpen` is 0 and adds the
  wider 3x3 term (shaders/tmvs.hlsl:5162, 5187-5202). "TAA ran" is `TAA` on, since the host runs its step exactly then.
- **Edge smoothing off** where TMVS turns it off: `frame.mode.y` > 1 (plugin.cpp:6213), `frame.mode.z` > 1
  (plugin.cpp:6292), and `TAA` with `TAAJitter` (pipeline.cpp:4349; `TAANoFXAA` is on in TMVS, settings.h:96 and 270, and
  not a pack param). With the host's MSAA on, the pack therefore draws no FXAA/SMAA, as TMVS with the game's MSAA.
- **Params:** `TAA`, `TAAJitter`, `TAASharpen`, `TAACrisp`, `TAARawSamples` were already bound to `tmvs.*`; their defaults
  are TMVS' (settings.h:65, 97-99, 254: off, on, 0.5, 0, off). They are no longer in the looks (102 keys per look):
  `TAAJitter`, `TAASharpen`, `TAACrisp`, `TAARawSamples` are installation settings (config.cpp:600 `isSystemField`, kept by
  `applyPreset`, config.cpp:1643-1646), `TAA` is set from `AntiAliasing` in the game like `FXAA`/`SMAA`.
- **Deviation:** TMVS 2.2 keeps TAA off in the game (`applyAntiAliasing`, settings.h:267-268, also `TAAJitter` off; the
  menu has no TAA any more, settings.h:262-265). The pack offers it as an opt-in param with the field defaults, so with
  `TAA` on it behaves like TMVS before 2.2 (and VR), not like the 2.2 menu. TAA itself, its jitter, `TAACrisp`,
  `TAARawSamples` and the missing neon-trail and overlay terms are the host's (PLUGIN-API 8.6 at 5ea3caf).
- **Tools:** `wgsl-check` skips host steps and reads a step's output as its input (its runner has no TAA), loads `texture:`
  inputs (PNG, `srgb` as the host) and sets `frame.mode.yz` to 1.

Checks (CPU only; no picture comparison and no GPU run, while OpenTMF measures its frame rate): `validate` 25 passes;
OpenTMF's `tmf-shaderpack` of 5ea3caf, built outside its repo (`G:\Coding\_build\tmvs-opentmf-wgsl\hostpack6`), loads the
pack with 0 warnings, the TAA step before pass 5 of after-scene (`sharpen`) with `aa_out` -> `taa_out`, 82 params bound, all
75 looks at every level without an unknown key, 3600 look pairs A-then-B equal B on the defaults.

Pictures (short runs, no timing), OpenTMF's `render-bench` of 5ea3caf built outside its repo
(`G:\Coding\_build\tmvs-opentmf-wgsl\rb-5ea3caf\`), `compare8\capab8.sh` (capab7 with the MSAA count as a parameter):

- **No MSAA:** this pack and the one of 8320eb6 give the same image to the pixel on 462 - 465, Vibrant and Golden Hour
  (`SunElevation=-1`); against TMVS the numbers of the table above (Vibrant 0.80 / 0.88 / 0.80 / 0.80, Golden Hour
  0.85 / 1.27 / 0.85 / 0.84).
- **MSAA 8:** the pack with its defaults gives the same image to the pixel as with `FXAA=0`, so it draws no edge smoothing;
  against TMVS with `FXAA=0` Vibrant 0.75 / 0.85 / 0.75 / 0.75, Golden Hour 0.80 / 1.24 / 0.80 / 0.79.
- **TAA on** (no MSAA, 462 and 464): runs, no black or broken pixels, edges softer, against our image without smoothing
  1.5 - 1.7 (4 - 5 % of the pixels over 8) and 0.5 - 1.0 steps brighter (also with `TAASharpen` 0; 1.46 without jitter).
  `render-bench --tmcap-input` feeds the same still capture every frame, so the jitter only shifts a fixed image; not
  comparable with TMVS, whose `tmvs_preview` has no frame sequence. Not checked: where the brightening comes from (host).
- **`wgsl-check run`** with the SMAA textures and the host step: SMAA against none 0.59, FXAA against none 0.94; `--dump`
  of a host step's output now shows its input (before: the empty declared target).

Numbers and pictures: `G:\Coding\_build\tmvs-opentmf-wgsl\compare8\` (`checks.txt`, `run1.txt` - `run3.txt`, `taa\`).

### Host a7d9d64: skipped passes (2026-12-21)

The host skips a pass where it would only copy (PLUGIN-API 8.7, `skip_if`, d7bbda0 and a7d9d64). Marked on TMVS' own
conditions, written by `make_manifest.py`:

- `fxaa`, `smaa-edges`, `smaa-weights`, `smaa-blend`: `frame.mode.y>1` (MSAA), `frame.mode.z>1` (samples per video
  frame), `param:AntiAliasing==0`, `param:FXAA==0` (the shaders' `edge_aa()`, src/pipeline.cpp:4350-4351); `fxaa` also
  with `param:SMAA!=0`, the three SMAA passes with `param:SMAA==0`. `smaa-blend` forwards `aa`, `fxaa` its only input.
  The TAA-with-jitter case of `edge_aa()` is an AND of two params, which `skip_if` cannot say: it stays in the shaders.
- `dof-*`: `param:DepthOfField<=0` (pipeline.cpp:4099, `dof = depthOfField > 0`); `dof-composite` forwards `scene`.
  `CinematicOnlyInReplays` needs `frame.mode.x`, not a `skip_if` term: it stays in `dof_on()`.

Off stays off and on stays the same: every skipped pass returns its input unchanged under that condition (the
shaders' own early returns). `tmf-shaderpack` of a7d9d64 (built outside the OpenTMF repo) loads the pack with 0
warnings, 114 params, 84 bound to `tmvs.*`, 3600 look pairs A-then-B equal B. No render-bench run.

### Host 4f20ce6: the focus distance (2026-12-22)

The host measures the focus as TMVS does (input `focus`, PLUGIN-API 8.3), so `dof-focus`, `dof-focus-store` and their two
targets are gone and `FocusDistance` is bound to `tmvs.FocusDistance`.

- **Fixed with it:** the pack's persistent target was called `focus` too. On a host with the input the blur read the
  host's value, and `FocusDistance` was not bound: a focus distance set by hand did nothing, the auto focus was always
  on. On capture 462 the old pack gave the auto focus' image with `FocusDistance` 12 (mean difference 0.01).
- **Pictures** (`render-bench` of OpenTMF, a copy of its build of 2026-12-22 00:53, captures 462 and 463, Vibrant,
  `BokehSize` 14, no timing; the old pack with its target renamed, so that it does what it was made for):
  - depth of field off: 0 pixels different;
  - `FocusDistance` 12: 0 pixels different (462 also as video export, and in a race, where the blur stays off);
  - auto focus: mean 0.01 and 0.00, 0.01 % of the pixels off by more than 2 (the host reads its own linear depth).
- **Loader** (`tmf-shaderpack` of 4f20ce6, built outside its repo): 23 passes and the TAA step, 113 params bound,
  3600 look pairs A-then-B equal B. 12 warnings, as before: host keys the menu already binds and OpenTMF does not have yet.

### Photo mode's depth of field (2026-12-22)

Needs a host whose `skip_if` knows `frame.mode.w`: OpenTMF 31c9a2c or later (4f20ce6 refuses the pack, "unknown term").

`dof-photo-blur` and `dof-photo-smooth` are TMVS' "best" blur (src/pipeline.cpp:4111-4141): full resolution and full
depth, 64 and 32 samples, no per-pixel turn. The host skips both outside photo mode; there the half resolution passes
return at once and `dof-composite` takes `dof_full`. What stays outside photo mode is the memory of `dof_full`, because
the host creates every target: 8 bytes a pixel, 28 MB at 2560x1440.

- **Pictures** (`wgsl-check`, capture 462, Vibrant, `FocusDistance` 12, `BokehSize` 14): outside photo mode 0 pixels
  different from the pack before, in a replay, in the video export and with depth of field off; off in photo mode too.
  Photo mode against the half resolution blur: mean 0.65, 1.4 % of the pixels off by more than 4.
- **Against TMVS** (`tmvs_preview --photo`, depth of field alone as in `parity.py`, `FocusDistance` 12, `BokehSize` 14,
  no edge smoothing on either side, captures 462 and 463): mean 0.33 and 0.33, 0.00 % of the pixels off by more than 4.
  The half resolution blur against TMVS outside photo mode: 0.64 and 0.52.
- **Loader** (`tmf-shaderpack` of c480f97, built outside its repo): 25 passes, 0 problems, 3600 look pairs A-then-B
  equal B, 7 warnings for host keys OpenTMF does not have yet (12 before the neon trail).
- **In OpenTMF** (my own copy of the client c4da9fb; C15-Speed at 1600x900, a replay and a race driven from its inputs,
  the client's test script for keys, wheel and clicks): F6, the panel and Ctrl+F6, the wheel's aperture (kept after a restart), zoom, exposure,
  vignette, film grain, Hide HUD, Clear focus, a clicked focus, Hide car, F7, the compare split with the game's image and with Neon, a photo and a hi-res
  photo of 2 x 2 tiles without seams and without anything of the menu in them.

**Video export:** TMVS takes the same blur there (`best = in.photo || in.video`, src/pipeline.cpp:4114; `in.video` is
`g_exporting`, src/plugin.cpp:5998), unless its lens depth of field runs (`VideoLensDof` and `VideoOwnFrames`, both on by
default, with 16 samples a frame or more, src/plugin.cpp:607): then the screen blur is off (pipeline.cpp:4129), which
OpenTMF has no counterpart for. OpenTMF sets `frame.mode.x` 3 and `frame.mode.w` 1 while it exports (8c726c0), so the
pack does this there; an older one exports at half resolution.
Measured as above against `tmvs_preview --video` (462, 463): 0.33 and 0.33, the half resolution 0.46 and 0.39.
Not checked: a video exported by OpenTMF with it.
