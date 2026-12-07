# TM Vibrant Shaders for ManiaPlanet (TrackMania 2)

**Status: released with 1.4.1, tested in the game on Stadium.** The interface (HUD, menus,
chat) is left alone. The TMNF mod's effects, on what ManiaPlanet's deferred HDR renderer
knows (its normals, material colours, sun shadow maps, motion vectors and HDR image):

- **Light:** the engine's light is taken apart (sun, ambient, and the rest: light maps, lamps,
  neon, reflections), so the effects work on each part. With every effect at zero the parts add up
  to the game's image exactly. Ambient occlusion, contact shadows, bounce light (GI), neon light
  on the surroundings, sun warmth and sky tint, haze, volumetric light through the engine's own
  shadow maps.
- **Sky:** the custom skies (clear, starry night, black hole, aurora, ring world), the game's sky
  enhanced, volumetric clouds, light shafts, lens flare. Under a night sky over a day map the
  engine's sun goes and "real night" brings its sky light down to moonlight; lamps and neon stay.
- **Weather:** wet roads, puddles, screen-space reflections, snow cover, rain, snow, splashes,
  the spray behind the car, lightning, drops on the lens, the weather sound.
- **Cinema:** depth of field, motion blur (the engine's motion vectors), photo mode with the
  compare split.
- **Anti-aliasing** (*Anti-aliasing*, On by default): SMAA at its highest quality on the finished
  image before the interface (`smaa11.cpp`, the TMNF mod's passes). No TAA: an old `TAA=1` no
  longer turns it on. The log: `anti-aliasing: SMAA (ultra) on the finished image, ...` and, after
  a few hundred frames, `anti-aliasing: SMAA costs ... ms at ...`.
- **Neon trail** behind the car (the car's position from the engine's own constants); *Earlier runs kept*
  (`TrailKeepRuns`) keeps the last runs after a restart (the car back at the run's start), dimmer.
- **Spray** behind the car (*Car spray*, on wet roads or snow cover) from its four tyres, the rear ones
  throwing most, along its own axes and at its own speed (the TMNF mod's). The car is the one the
  camera follows (`Tech3/CarSkin_DefWrite`'s constants: VisualToCamera, and BonesToVisuals for the
  wheels where four bones lie like a car's; else the Stadium car's axles, +1.7 and -1.2 m, half track
  0.86 m); the spray stands on the road the camera sees beside each tyre. Which of the model's axes
  is ahead is checked from the car's motion. Without the car (not drawn) the rear tyres of the car
  below the screen's centre throw it. The log: `weather: spray from ...` (where it comes from, once per
  change), `weather: the car's forward from its motion ...`, `hooks: the car's wheels ...`.
- **Car headlights** (*Car headlights*, *Headlight range*, *Headlight beam*) and the **Horror** preset: two
  spotlights on the front of the car the camera follows (the spray's car and axes), the TMNF mod's, on the
  engine's G-buffer: its material colour, normals and specular (the glint with the engine's own model), and
  as beams in the haze, after the lighting and before depth of field, motion blur and TAA. Which of the
  model's axes is ahead: the car's motion (the spray's check), until then the chase camera's view along the
  car (30 frames). *Floodlights* here are every light the engine draws as light (lamps, neon, screens);
  at 0 under a night sky (Horror) the lamps' light in the light maps and the moon go too, as real night
  does on day maps. The log: `headlights: on the car's front ...` (where the lamps sit, once per change),
  `headlights: the car's front from the camera's view ...`, `headlights: no car from the engine ...`.
  About 0.5 ms at 2560 x 1440 in my previewer measurement; tested in my game.
- **Water** (*Water clarity*, *Water splash*): the engine fogs what lies under its water
  (`Tech3/DeferredWaterFog_p`, one draw per water volume, premultiplied over its HDR image) before it
  copies the image for the surface's refraction (`Tech3/Sea_DefWrite_p`). The mod lets those draws go
  into a buffer of its own (the engine's shader, only the target and the blend are the mod's) and puts
  that into the image itself right before the next draw: with *Water clarity* the murk is thinner (at
  1 the same murk needs eight times the water), red goes first so deep water turns blue-green, the
  sun draws caustics on the bottom and foam forms where the bottom comes up to the surface; at 0 it is
  the engine's fog exactly. The engine's surface (refraction, its reflections, Fresnel) stays. *Water
  splash* (TMNF's: fountain, mist, rings and foam where the car goes in, a wake and a bow wave while it
  drives through, drips when it comes out) finds the surface near the car on the screen: points around
  the car where the camera sees one of the water volumes' planes with the engine's fog behind it (read
  back a few frames later). Needs the HDR stage. The log: `water: the engine's water fog drawn into the
  mod's buffer (...)`, `water: put into the image (...)`, `water: surface near the car at ...`,
  `water: splash at ... m/s`; the menu's status line *Water*. Nothing in the game's memory changes, no
  engine shader is replaced.
- **Look:** the HDR stage in place of the engine's tone map (curves, bloom), grading, LUT looks.
- **Auto quality** (the TMNF mod's, on the effects' GPU times) and the Performance page.

- **Author's Shaders:** a look stored in the map's comments is applied when the map loads; in the
  editor *Set as Author's Shader* writes it into the map (save the map to keep it).

- **Game camera** (Settings page, panel *ManiaPlanet*; `GameCamera` in `maniaplanet.ini`, **off by
  default**): photo zoom (`Shift`+wheel, `Shift`+middle click resets it), hi-res photos (`Shift+F12`,
  2 x 2 to 4 x 4 tiles put together, the engine's exposure frozen at the first tile). (Its *TAA jitter*
  went with TAA: the camera is no longer moved every frame.)
  ManiaPlanet's camera (`CHmsCamera`) has a *FovRect*: where its whole field of view lands relative
  to its *DrawRect*. The engine's frustum maps one onto the other, and its own tiled render uses
  it the same way. So the mod sets a FovRect larger than the DrawRect (zoom), shifted (a tile) or
  moved by a fraction of a pixel (jitter), and the engine computes the projection, the culling, the
  shadow splits and every pass's constants from it. The camera is `CGameCtnApp::GameCamera` (0x2E8)
  -> `SceneCamera` (0xF0) -> its `CHmsCamera` (0x48), each checked by class id; FovRect at 0x2F0, its
  switch at 0x30C (the setters' code is checked first: another build leaves it off). What the engine
  did is measured from its SceneV projection every frame: which way the FovRect's axes run is learnt
  from it, a tile counts only once its projection is in, and TAA takes the jitter the projection
  really has. **This writes into the game's memory** (five values of the camera; nothing else):
  not tested against ManiaPlanet's anti-cheat. Off, nothing is written and zoom and hi-res photos
  say they need it. The log: `gamecamera: the camera's FovRect found`, `gamecamera: main camera
  ..., DrawRect ...`, `gamecamera: the engine's projection now: scale ..., offset ...`,
  `gamecamera: the FovRect's x runs the other way ... turned` (once, if so),
  `photo: hi-res photo of N tiles put together`, `cinema: TAA takes the projection's jitter`.
- **Only in replays** (`CinematicOnlyInReplays`): the replay editor (`CGameCtnMediaTracker` in the
  app's Editor slot: watching, editing or exporting a replay) counts as a replay, read from the game
  every frame. The log says what the game has open (`game: editor class ..., playground class ...`).
- **Hide car** (photo mode): the cars' draws are skipped by their shaders (`Tech3/CarSkin_*`,
  `CarDetails_*`, `CarGlass_*`, the Techno3 car materials), and the shadow-map draws
  (`Engines/ZOnly`) that bind a car's vertex constants. Every car, ghosts too (as in TMNF). The log:
  `hooks: Hide car: the cars' draws skipped`, `hooks: Hide car: a shadow draw with a car's vertex
  constants skipped`.
- **Misc page**: split times at each checkpoint against your best run on the map (blue faster, red
  slower, the newest gap big for 3 s), the Session panel (runs, finishes, best, last, average, your
  best, your best sectors added up) and finish effects (confetti; *Big*: fireworks for a new best).
  The run is read from the game: `CurrentPlayground` -> `GameTerminals[0]` -> `ControlledPlayer`
  (`CTrackManiaPlayer`): its race state (0x2D0), the race's checkpoint times (0x460), respawns,
  the HUD's speed. Your best runs are in `splits.ini` (per map: name and author). Only reads, so
  allowed online (TMX allows split times). The log: `splits: map ...`, `splits: your run: read` (or
  where reading stopped, with the class there), `splits: finish ...`.

What ManiaPlanet can't do: long-range shadows (not needed: the engine's sun shadows cover the whole
map, five splits near the camera and two static shadow maps of the whole map), the TMNF mod's own
water surface (waves, far reflections: TrackMania 2 keeps the engine's surface; replacing it would
mean replacing the engine's water shader), grass detail (TMNF's draws the grass again with its own
geometry; TrackMania 2's grass is the engine's), the minimap (TMX allows it only in the replay editor
and the video export, and the mod would have to read the map's blocks from the game), resource packs
(ManiaPlanet has its own mod system, set per map and in the game's options; switching it from the
mod would need hooks in its loading code), *Auto photo mode* with the free camera (not found yet).

## Install

1. Close ManiaPlanet.
2. Run **`TM-Vibrant-Shaders-Setup.exe`** from `TM-Vibrant-Shaders.zip` (one zip for both games).
   It finds ManiaPlanet under Program Files or in Steam libraries and copies `d3d11.dll` next to `ManiaPlanet.exe`; under Program Files Windows asks for
       administrator rights. If `d3d11.dll` already exists and is not this mod (ReShade, another mod),
       the setup will offer to backup and restore it.
3. Start ManiaPlanet **64-bit**. A message at the top says the mod is running.

Uninstall: run `TM-Vibrant-Shaders-Setup.exe` again and choose *Uninstall*, or delete `d3d11.dll` from the game folder.

**If the game doesn't start:** delete `d3d11.dll` from the game folder. The mod is 64-bit only. If
the launcher starts `ManiaPlanet32.exe`, switch the launcher to 64-bit.

## Controls

| Key | |
|---|---|
| F8 | Menu |
| F5 | Effects off/on (compare with the game's own image; TMNF: F7, which is ManiaPlanet's friends list) |
| F12 | Capture one frame (for bug reports and development); in photo mode: a photo (PNG) |
| F6 | Photo mode: no interface, full quality, depth of field on a clicked point |
| Shift+F12 | Photo mode: a hi-res photo (needs *Game camera*) |
| Shift+wheel / Shift+middle click | Photo mode: zoom / zoom off (needs *Game camera*) |
| Shift+F6 / Ctrl+Shift+wheel | Photo mode: compare split (the game's own image or a preset on one side) / move its line |

| Middle click / Ctrl+middle click / Ctrl+wheel | Photo mode: focus here / no focus / aperture |

These are the defaults; the menu's *Settings* page (*Hotkeys*) rebinds them, and they are stored in the `[Keys]` section of settings.ini (see docs/settings.md).

**Compare split with a preset:** menu, *Settings* page, *Photo mode* panel, *Other side*, or the list at
the line near the bottom of the screen (the menu's `drawSplitBar`, as in TMNF): the game's image (as before) or any preset. With a preset, a second renderer (`hooks.cpp`, `g_rendererB`) runs
that preset's effects and HDR stage on the same engine inputs with its own history, and each look
draws only its side of the line (a scissor on the final passes). Photo mode only; it costs about
one more run of the effects while shown and is released when the split, photo mode or the preset
goes. Photos (F12) get both names at the line (`SplitPhotoLabels`). Offline:
`mp_preview <capture> out.bmp --hdr --compare Horizon [--split 0.4] [--swap] [--labels "Horizon|Vibrant"]`.

Otherwise the same keys as the TMNF mod. The night skies need *Real night*
(Settings page) for their dark nights: ManiaPlanet's time of day can't be changed, so the mod
brings the engine's sky light down to moonlight itself.

The F8 menu is the TMNF mod's own (src/menu.cpp, shared). It has the same presets, preset gallery,
own presets with pictures, presets per map type (day, sunset and night, from the engine's light
colour), the Studio and the settings. It shows only what ManiaPlanet can do (effects.cpp and
the stages' `supports()`). The Studio's debug views show what the effects see: depth, normals, AO,
shadows, the engine's light taken apart, light sources, light shafts, clouds, sky, focus, motion.

Settings and your presets are in `Documents\ManiaPlanet\TMVS` (`settings.ini`, `presets\`), in
the same format as in TMNF. The *Shaders* page also shares a look as one line of text (*Copy share code* / *Paste share code*, `TMVS1:...`); a code from TrackMania Nations/United loads here and the other way round ([docs/settings.md](../docs/settings.md#share-a-preset-as-text)). ManiaPlanet's own options are in `maniaplanet.ini`, on the Settings
page, panel "ManiaPlanet":
- **HDR stage:** on = the look on the engine's HDR image, off = on its finished image.
- **Light sources from the engine's draws** (`EngineLightDraws`, *Game light sources*, on by default: grass no longer glows, the road borders still do): the lamps, light
  strips, screens, halos and the car's lights glow as the engine draws them, nothing is guessed
  from colours (TMNF's EngineLights). The draws of self-illuminated materials (`TMapSelfIllum`,
  `TMapAdvert`, `TMapIllum`) and the additive ones (`Tech3_Block_TAdd`: halos) are drawn a second
  time into a float buffer of their own (a self-illuminated one twice: the second time with its
  light texture black, subtracted, so only its own light stays); later draws over them take their
  share away again. The debug view "Light sources" shows what counts as light.
- **Black hole light** (`BlackHoleMoon`, 0.25 – 2, default 1; 0 = not chosen): TrackMania 2's
  *Game moonlight* → *Black hole* (Settings page, *Game integration*; this slider, its brightness,
  shows only while it is chosen). ManiaPlanet's moon can't be moved without writing into the game,
  so *Game moonlight* has its own three choices here: *Game's* keeps the moon, *Off* takes its light
  and glint out (`EngineMoon=2`), *Black hole* does it in the shaders: on night maps under a sky with the black hole, the game's moon
  (its blue glint on chrome, glass and the ring sculptures, and its light) is taken out of the
  picture and the black hole lights the scene instead, warm, as bright as the moon was (1) or
  brighter. The engine's lighting pass (`Block_DefReadP1_p`) lights with light x N.L x shadow
  for the diffuse and light x N.L x shadow x (N.H)^n x n x MSpecular.x² x SpecScale x the light's w
  for the glint, n = MSpecular.w x SpecMaxExp + 1, all x 2 x its cloud factor; the constants are
  in SceneP (read from its upload, as the camera), the material's specular in the G-buffer. So
  the moon's glint is rebuilt exactly (up to the cloud factor, taken halfway between its darkest
  and brightest), taken out, and drawn again from the black hole's direction with the same
  formula. Shadows: the engine's shadow map is the moon's; it counts as the black hole's as far
  as the two directions agree (Horizon: 18° apart, almost fully), else only the contact shadows
  toward the black hole. Nothing in the game's memory changes. Debug view "The moon's glint" shows the rebuilt glint. Not on day or
  sunset maps, not under other skies.
- **Video export** (`VideoFps`, 30 by default): the replay editor's *Shoot video* writes a WebM
  (VP8) with ManiaPlanet's own encoder; the mod adds no encoder. With *Best export quality*
  (`VideoExportBest`, settings.ini, on) the mod notices the export from the graphics side only: a
  staging texture of picture size read back (`Map` with read access) after frame after frame, which
  is how the game must get each frame to its encoder, and a second of it clearly slower than real
  time (fewer than 0.7 x the Presents a second before the read-backs, or none). A recorder that
  reads frames back while the game runs at full speed (OBS's memory capture) is logged and left
  alone; the mod's own read-backs (captures, photos, preset pictures) don't count. TM2 has no
  replay signal to limit it to the replay editor. While that lasts the effects run on the
  video's clock (one step of 1 / `VideoFps` per video frame, spread over the renders between two
  read-backs), auto quality neither cuts nor measures, and depth of field and motion blur run as in
  a replay. Nothing the game doesn't hand to D3D11 is read: the video's frame rate isn't, so set
  `VideoFps` to the one chosen in *Shoot video*. The log says when it starts and ends (`video:`),
  the read-back's size and how many renders came per read-back and per Present. Not yet tested in
  the game; a tone map into a target not of the window's shape (an export of another aspect) gets
  no effects and is logged.
- **Placement**, and the **compare and check views**.
- **Status lines.**
- **Compare (split)** shows the game's image left and the mod's right.
- **Checks** show what the mod reads from the engine: depth, normals, motion, albedo, and
  a world grid (lines every 8 m, bright every 32 m) drawn from depth and the engine's camera. The
  grid must stay on the ground while the camera moves. Magenta means not found.
- The **status lines** say where the effects were applied, whether the camera was found, and which
  engine textures were found.

The log (`tmvs-mp.log`), LUTs (`luts\*.cube`) and captures are in `Documents\ManiaPlanet\TMVS` too.

## Online, Openplanet

- The mod changes the picture. From the game it reads the camera, the sun and the car's position,
  axes and wheels (from the constants the engine draws with), the map's comments (for Author's Shaders),
  whether the replay editor is open, and your run (checkpoint times, race state, respawns, speed) for
  the split times. It writes only the comments of the map open in the editor, when you click *Set as
  Author's Shader*, and, with *Game camera* on (off by default), the main camera's FovRect (photo
  zoom and hi-res photos, in photo mode only). With *View distance* other than Full it writes the main
  camera's ZClipEnable and ZClipValue every frame, with *Block detail* other than Game the display
  config's GeomLodScaleZ and the block meshes' distance scale (both off by default; also online, not in
  photo mode or the video export).
- *Game camera*, *View distance* and *Block detail* write into the game's memory: whether ManiaPlanet's
  anti-cheat minds that is not known. Leave them off online unless you know it is fine where you play.
  Hide car only skips draws.
- Whether servers or competitions allow a `d3d11.dll` mod is not confirmed. Check the rules of where you play.
- *Soft sun shadows* (on by default, 1°) draws the engine's sun shadow pass with the mod's own shader.
  Nothing in the game's memory changes, but whether the anti-cheat minds a replaced shader is not known.
- *Water clarity* (0.6 by default here) and *Water splash* (off by default here) draw
  the engine's water fog into the mod's own buffer (its shader, another render target and blend state
  for those draws). At 0 the engine's water draws stay alone.
- Openplanet can run at the same time (it loads as its own DLL). If something breaks with
  Openplanet, test once without it and report it with a capture.

## How it finds the right place in the frame

ManiaPlanet ships its compiled shaders in `Packs\GpuCache_D3D11_SM*.zip`.

1. `tools/gen_shaderdb.py` turns them into a table: the DXBC checksum of each of the 6419 pixel
   shaders, with its name and role (scene, tone map, post effect, 2D).
2. When the game creates a pixel shader, the mod looks it up. So it knows which draw is the tone
   map (`ToneMapGlobalFilmCurve`, ...), which are post effects (FXAA, bloom, colour grading), and
   which is the first interface draw.
3. The mod's pass runs right before that first interface draw.
4. If the interface start can't be found in a frame, the pass runs at Present instead (the
   interface is graded too, and the menu says so).

What else the mod reads from the engine:
- **Scene depth:** the last screen-sized depth buffer a scene shader used.
- **HDR image and exposure:** the tone map's two inputs.
- **G-buffer by binding name:** the table also stores, per shader, the slot it reads
  `TMapDeferredPixelNormalInC`, `TMapDeferredMDiffuse`/`MSpecular` (material colour and specular; the captures show `MDiffuse` is the albedo),
  `TMapDeferredLightMask` and `TMapMotion` at. The first lighting-read draw of a frame hands them
  over. Its second render target (R16G16 float) holds the motion vectors.
- **Camera:** the `SceneV` constant buffer (vertex slot 13, 704 bytes; layout from
  `tools/rdef.py`), copied while the engine uploads it (Map/Unmap, UpdateSubresource). It holds
  the world-to-clip matrix at 560, world-to-camera at 512, the camera projection at 432, the eye at
  624 and the sun colour at 224.

The D3D11 runtime rewrites a context's vtable when the game turns on multithread protection, and
writes the draw slots back on Present. The hooks are therefore checked and patched again around
every Present and before the game sets shaders or render targets.

## HDR stage (tone mapping and bloom)

The engine's tone map (`ToneMapGlobalFilmCurve`, disassembled with `fxc /dumpbin`):

```
x = min(hdr, 50000) * exposure            exposure = t1.z at TcAutoScale (2x2 texture, auto exposure)
f = (x(Ax + BC) + DE) / (x(Ax + B) + DF) - E/F      Hable's filmic curve, per channel
out = f * OutScale + (f.r + f.g + f.b) * Gray
```

Its input already holds the engine's bloom (`FxBloom_Final`). Per channel, Hable bleaches bright
colours toward white.

At that draw the mod runs its own passes on the same inputs, and the engine's draw is skipped:
- It reads the engine's constants directly: its cbuffer 0 is bound as `b2`, so there is no read-back.
- **Curves:**
  - *Engine:* rebuilds the engine's exactly. On a race capture it is 1.4/255 off the game's image,
    with constants fitted from that capture.
  - *TMVS:* the TMNF mod's curve, linear up to a knee, then a long shoulder, half on the brightest
    channel so lit colours keep their hue.
  - *ACES.*
- TMVS and ACES are scaled so mid grey (0.18) comes out as with the engine's curve: the game's
  overall brightness stays.
- **Bloom:** the TMNF mod's pyramid (Karis average, soft threshold, soft limit so the sun doesn't
  whiten the sky), added to the HDR image.
- With the engine's curve and nothing added, the engine's own draw runs.

## Soft sun shadows

Setting *Soft sun shadows* (Settings page, panel "ManiaPlanet"; `SoftShadows` in
`maniaplanet.ini`), **on by default (1°)**, 0 turns it off. Its value is the sun's size in the sky in degrees (the real
sun: 0.53). The shadows are then sharp where a thing touches the ground and get wider the farther
they fall from it, like real ones.

The engine's sun shadows (`Tech3/DeferredShadowPssm_p`, a full-screen pass into the light mask):
- Inputs: the linear depth (t0), two static shadow maps of the whole map (t1, t2, 4096², about 1 m
  per texel), the split atlas (t3, 6400 x 1280: five 1280² splits, the coarsest about 370 m wide,
  the finest about 11 m) and the face normal. Its constants (`ShaderP`, 11 + 5 x splits registers)
  hold the camera ray, the maps' matrices and each split's rectangle in the atlas.
- It takes the finest split that holds the pixel, with one bilinear comparison tap (a few more
  along the pixel's footprint at grazing views). No blend between splits, no bias in the shader
  (the maps are drawn with a depth bias). Outside the splits, the static maps.
- It writes lit² into the light mask. 48 variants in the GpuCache: 1 to 5 splits, with or without
  an opacity map and a sprite (cloud) map, SM5 and SM4.

The mod's shader (`shaders/softshadow.hlsli`, `src/softshadow.cpp`) draws that pass instead, with
the engine's own textures and constants, for that one draw: the engine's shader, `b5` and `s5`
are bound again right after it. Nothing in the game's memory changes.
- Outside the splits, and the opacity and sprite maps: the engine's code, unchanged.
- In the splits (PCSS): a blocker search around the pixel (8 gathers in the finest split that
  holds 40 m x the light's angle at 12 texels or less), against the receiver's plane from the face
  normal, not a fixed bias. From the blockers' mean height above it, the penumbra's radius (height
  x the light's angle). Then 12 gathered taps on a turned disc of that radius, in the finest split
  that holds it at 8 texels or less, stretched along the pixel's footprint. Deep in the shadow and
  in full light the filter is skipped.
- Only the 40 variants it knows (by DXBC checksum: the five-split one runs in races) and only if
  their constants and textures are bound as expected. Otherwise the engine's shader stays and the
  log says why, once. When it takes over, the log says
  `soft shadows: the mod's PCSS shader draws the engine's sun shadow pass (...)`. The menu's
  status line says which.
- Cost: about 1 ms at 2560 x 1440 on a GTX 1080 Ti (the engine's pass: 0.2 ms).
- Online: whether ManiaPlanet's anti-cheat minds a replaced shader is not known. It is on by default; set it to 0 to keep the engine's own shader online.

`mp_shadowtest` checks it offline on the inputs of the pass (an F12 capture now saves the atlas,
`engine_shadowsplits.dds`, and the face normal, `engine_shadownormal.dds`). The engine's shader
comes from the GpuCache. The name has 48 variants; the last argument picks the five-split one by
its DXBC checksum (without it, `--dump` takes the first):

```powershell
python -I maniaplanet/tools/gpucache.py --dump "<...>/GpuCache_D3D11_SM5.zip" Tech3/DeferredShadowPssm_p pssm.dxbc 30a64492
build-mp/Release/mp_shadowtest.exe <capture folder> <out dir> pssm.dxbc --light 0.5,1,2 [--bench 50] [--variants <dir>]
```

It draws the pass with the engine's shader and with the mod's (as the hooks do) and checks: the
mod's port of the engine's shader gives the engine's light mask (`--variants`: every variant in a
folder), the engine's shader and slots come back after the draw, and an unknown variant, constants
too small, a missing atlas or light size 0 keep the engine's shader. It writes the results as
`.f32` (width, height, RGBA floats) and prints the GPU time of each.

## Captures (F12)

Captures go to `Documents\ManiaPlanet\TMVS\captures\capture_NNN\`:

| File | Content |
|---|---|
| `trace.txt` | Every draw of the frame: shader name, role, render targets, depth, blending, inputs, viewport, scissor, depth-stencil state and stencil ref, rasterizer |
| `hdr_t*.dds` | What the engine's tone map reads |
| `input.dds/.bmp`, `view.txt` | The image before the mod, and the format it was drawn with |
| `output.dds/.bmp` | The finished frame |
| `engine_*.dds` | The engine's textures: hdr, exposure, depth, normal, albedo (diffuse), specular, light mask, motion; the sun shadow pass's linear depth, static maps, split atlas and face normal; with EngineLightDraws `engine_lights.dds` (what its light draws added, before the exposure) |
| `shadow_cb.bin`, `scenep.bin` | The sun shadow pass's constants (for `mp_shadowtest`) |
| `camera.txt`, `scenev.bin` | The engine camera, decoded and raw |
| `tonemap_cb.bin` | The engine's tone-map constants (for `mp_preview --hdr`) |
| `water_fog.dds`, `water.txt` | The water: the engine's fog draws as the mod's buffer holds them (rgb the fog, a its cover), each water volume's surface plane and the status line |
| `car.txt` | The car per frame over the last 240 frames: time, frame time, found, position, step (is the neon trail's source even?), camera, which car was taken, and every car in the camera's view (ghosts) |

`mp_preview` renders a capture through the same renderer as the game, without the game:

```powershell
build-mp/Release/mp_preview.exe <capture folder> out.bmp [--preset Punchy] [--view 6] [--set Exposure=0.5]
build-mp/Release/mp_preview.exe <capture folder> out.bmp --hdr [--set ToneCurve=1] [--set Bloom=0.3] [--tonecb file]
build-mp/Release/mp_preview.exe <capture folder> out.bmp --hdr --frames 40 --car x,y,z [--carfrom x,y,z]   # the neon trail of a car driving there
build-mp/Release/mp_preview.exe <capture folder> out.bmp --hdr --frames 120 --runs 2 --car x,y,z --carfrom x,y,z --set TrailKeepRuns=3   # restarts: earlier runs 2 m apart, dimmer
build-mp/Release/mp_preview.exe --trailtest   # the trail's recording: how evenly its end and its start behind the car move
build-mp/Release/mp_preview.exe --cartest     # which car the trail follows with a ghost around (chase, cockpit, respawn)
build-mp/Release/mp_preview.exe <capture folder> out.bmp --hdr --frames 40 --carfrom x,y,z --car x,y,z --water y   # a splash: the car drives down through water at height y
```

## Build and test

```powershell
cmake -S maniaplanet -B build-mp -A x64
cmake --build build-mp --config Release      # d3d11.dll, mp_harness.exe, mp_preview.exe
```

`mp_harness.exe` tests the proxy without the game. It draws like the engine, using the engine's
real tone-map, interface and scene pixel shaders taken from the GpuCache:

```powershell
python -I maniaplanet/tools/gpucache.py --dump "<ManiaPlanet>/Packs/GpuCache_D3D11_SM5.zip" ToneMapGlobalFilmCurve tonemap.dxbc
python -I maniaplanet/tools/gpucache.py --dump "<...>.zip" PHLSL/RasterBitmap.PHlsl ui.dxbc
python -I maniaplanet/tools/gpucache.py --dump "<...>.zip" Tech3/Block_TDSN_DefWrite_p scene.dxbc
python -I maniaplanet/tools/gpucache.py --dump "<...>.zip" Tech3/Block_DefReadP1_p defread.dxbc
$env:TMVS_MP_DATA = "$env:TEMP\mp-test"
build-mp/Release/mp_harness.exe build-mp/Release/d3d11.dll tonemap.dxbc ui.dxbc scene.dxbc defread.dxbc [--srgb]
build-mp/Release/mp_harness.exe ... --grade in.bmp out.bmp "Punchy"   # a picture through a preset
python -I maniaplanet/tools/gpucache.py --dump "<...>.zip" Tech3/DeferredDeCompFaceNormal_p decomp.dxbc
build-mp/Release/mp_harness.exe ... defread.dxbc --decomp decomp.dxbc   # also: the light mask after a map change
python -I maniaplanet/tools/gpucache.py --dump "<...>.zip" "Tech3 Block DefReadP1 SelfIllum" selfillum.dxbc
build-mp/Release/mp_harness.exe ... defread.dxbc --selfillum selfillum.dxbc   # also: EngineLightDraws' light buffer
python -I maniaplanet/tools/gpucache.py --dump "<...>.zip" Tech3/DeferredShadowPssm_p pssm.dxbc 30a64492   # the five-split variant
build-mp/Release/mp_harness.exe ... [--decomp decomp.dxbc] --shadow pssm.dxbc   # also: soft shadows
python -I maniaplanet/tools/gpucache.py --dump "<...>.zip" Tech3/DeferredWaterFog_p fog.dxbc dfb9866c   # TMapDepth at t0
build-mp/Release/mp_harness.exe ... --water fog.dxbc   # also: clear water
python -I maniaplanet/tools/gpucache.py --dump "<...>.zip" Tech3/CarSkin_DefWrite_p carskin.dxbc
build-mp/Release/mp_harness.exe ... --water fog.dxbc --car carskin.dxbc   # also: the splash; the game's b5 and b13 stay bound
python -I maniaplanet/tools/gpucache.py --dump "<...>.zip" Tech3/Sea_DefWrite_p sea.dxbc
build-mp/Release/mp_harness.exe ... --sea sea.dxbc   # also: Water look Calm (the normal map from mip 2.8, back after the draw)
python -I maniaplanet/tools/gpucache.py --dump "<...>.zip" FxBloom_Final.PHlsl bloom.dxbc
build-mp/Release/mp_harness.exe ... --bloom bloom.dxbc   # also: Turn off game FX (the engine's bloom stays: drawn with it on and off)
```

It checks that:
- the effects land between the tone map and the interface;
- the interface stays untouched;
- the depth buffer is found;
- the camera is read from a SceneV upload (with multithread protection on, like the game);
- the G-buffer and motion are found by name;
- with `--decomp`: after a map change (new engine targets, the face-normal pass first) the light mask is the new one;
- with `--selfillum`: with EngineLightDraws the engine's image stays the same and the light buffer holds the
  material's own light, not its lit surface, also for a draw with a strict depth test that writes its depth
  (the redraws let its own depth through), and the engine's depth-stencil state is bound again afterwards;
- with `--water`: the engine's water fog over a bottom 3 m under the surface: with both water settings at 0 it
  draws into the image as it is; with only *Water splash* it goes through the mod's buffer and the image
  stays the engine's; with *Water clarity* 1 there is less murk over the bottom, red taken first, the dry
  ground unchanged; the engine's target and blend state are bound again after each fog draw;
- with `--shadow`: soft shadows off, the engine's sun shadow pass draws; on, the mod's shader draws a
  penumbra at a shadow's edge and the same light and shadow elsewhere, says so in the log, and the
  engine's shader and slots are bound again after the draw; off again, the engine's light mask to the bit;
- the TMVS curve replaces the engine's tone map and matches its mid grey (UNORM and sRGB);
- the Present fallback works;
- a capture writes its files;
- ResizeBuffers still works.

## Files

| Path | What |
|---|---|
| `src/proxy.cpp`, `src/forward.asm`, `src/d3d11.def` | d3d11.dll proxy: device creation is hooked, everything else jumps to the system DLL |
| `src/hooks.cpp` | Device, context and swap chain vtable hooks; the frame logic (scene, tone map, post, interface); camera and engine textures |
| `src/engine_frame.cpp` | SceneV layout, camera decoding, readable formats |
| `tools/rdef.py` | Constant buffers and texture bindings of the engine's shaders |
| `tools/preview.cpp` | Offline previewer for captures |
| `src/shaderdb.cpp`, `src/shaderdb_table.inc` | Engine shader checksums (generated by `tools/gen_shaderdb.py`) |
| `src/renderer.cpp`, `shaders/mp.hlsl` | The passes (luma blur for clarity, grade), state save/restore |
| `src/effects_headlights.cpp`, `shaders/headlights.hlsl` | Car headlights: the lamps on the engine's car, their light on the G-buffer and in the haze |
| `src/water11.cpp`, `shaders/water.hlsl` | Clear water: the engine's water fog drawn into the mod's buffer and put into the image |
| `src/watercalm11.cpp` | Water look Calm: the water surface's normal map from softer mips for its draw |
| `src/effects_water.cpp`, `shaders/weather.hlsl` | Water splash: the surface near the car, the splash |
| `src/softshadow.cpp`, `shaders/softshadow*.hlsl*` | Soft sun shadows: the engine's shadow variants, the swap at its draw, the PCSS shader |
| `tools/shadowtest.cpp` | Offline test of the soft shadows against the engine's shadow shader |
| `src/game.cpp` | ManiaPlanet's objects (app, class checks), the replay editor, your run, the map's name |
| `src/engine_tweaks.cpp` | View distance (the main camera's ZClip) and Block detail (the block meshes' distance scale): TMNF's engine settings, written into the game's memory only while chosen |
| `src/gamecamera.cpp` | Game camera: the main camera's FovRect (zoom, hi-res tiles, TAA jitter) and what the engine did with it |
| `src/splits11.cpp` | Misc page: split times, Session panel, finish effects |
| `src/overlay.cpp` | F8 menu (ImGui, DX11) |
| `src/capture.cpp` | Frame capture (trace, DDS/BMP) |
| `src/settings.cpp` | Presets and `settings.ini` |
| `../src/lut.cpp` | `.cube` LUT reader, shared with the TMNF mod |
