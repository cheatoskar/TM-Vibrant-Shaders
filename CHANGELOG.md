# Changelog

## Unreleased

**New (Nations ESWC, Sunrise, Original)**
- **The video export renders its own frames there too**: *Blend samples in HDR*, *HDR10 video*, *Shutter angle*, *Lens depth of field* and *Video grain* (the *Video* page) work in *Shoot video* on the older games as on Forever. A frame the mod can't finish gets the game's image; `tmvs-<game>.log` at the export's end: `video export: the mod's own frames: N finished ...`.
- **Water on Sunrise's and Original's sea**: *Water*, *Water look*, *Water calm*, *Water splash*, *Clean water* and *Far water reflections* are in the menu there (the sea was already known by its shader with *Ground materials*, but the settings were hidden). Not in Nations ESWC: its Stadium has no water.
- **Block detail** (*Game integration*, `BlockDetail`) on all three: the same distance scale of the block meshes as on Forever (`CPlugTreeVisualMip::s_ScaleZ`, found in each exe), roads like the rest (Forever's road hooks have no counterpart there). `tmvs-<game>.log`: `engine (sunrise): block mesh distance scale ... BlockDetail on`, then `engine: block detail 2x: mesh distance scale 1.000 -> 0.500`.
- **View distance** (*Game integration*, `ViewDistance`) on all three: the camera's far plane at a fixed distance as on Forever (their `CHmsCamera::ZClipCompute`, the same code with other member offsets). `tmvs-<game>.log`: `engine (original): the camera's far plane hooked ... ViewDistance on`, then `engine: view distance 1000 m (the game's own far plane N m)`.
- **Turn off game FX** (`DisableGameFX`) on all three: skips their colour filter (`CSceneFxColors`); their engine has no bloom. Whether a map uses the filter at all, `tmvs-<game>.log` says once: `engine: the game's colour filter (CSceneFxColors) is on for a camera`; without that line the setting changes nothing there.
- **Auto photo mode** on all three: photo mode follows their free camera as on Forever (replay editor, solo race, a replay watched; never online). `tmvs-<game>.log`: `engine (eswc): the free camera's switch hooked ...`, then `photo: free camera on` and `photo: mode on`.

**New (TrackMania 2)**
- **Night depth** (`NightDepth`): the night skies darken as deep as on Forever (0.25 as before, 1 a real night); TrackMania 2 had the 0.25 fixed.
- **View distance** (`ViewDistance`: Full, 1500, 1000, 700, 500 m) and **Block detail** (`BlockDetail`: Game, 1.5x, 2x, 4x, Max) on TrackMania 2: the main camera's own ZClip at a fixed distance, and the game's mesh distance scale (one for all blocks; roads get no double distance there). Both write into the game's memory only while chosen. [docs/settings.md](docs/settings.md)
- **Water look Calm** (`WaterLook`, `WaterCalm`) on TrackMania 2: the game's water without its fine ripples, its normal map read from softer mip levels for the water's draw (on by default as in Forever: Calm, 0.7).
- **Intensity for the night presets in TrackMania 2**: Night, Neon, Horizon and Aurora had the same night at every level there (TrackMania 2 ignored *Night depth*). Now Low is the game's night a notch darker, Extreme a real night, as in TrackMania Nations/United. *Storm*'s haze grows toward its thicker TrackMania 2 look (5 at Extreme) instead of dropping to TMNF's values below it. The *Night* preset has its TrackMania 2 picture in the gallery. [docs/settings.md](docs/settings.md#intensity)
- **Anti-aliasing in TrackMania 2** (*Anti-aliasing*, Off / On, On): the one choice of TrackMania Nations/United, here SMAA at its highest quality on the finished image before the interface (the engine's G-buffer can't be drawn multisampled from the mod). TrackMania 2 had no anti-aliasing switch in the menu since 2.0: the TAA switch was hidden there, but a `TAA=1` from an older `settings.ini` (or an old share code) kept TAA running, smearing moving things, with no way to turn it off. TAA is off now; with it went *TAA jitter*, so *Game camera* no longer moves the camera every frame (it only zooms in photo mode and takes hi-res photos). `tmvs-mp.log`: `anti-aliasing: SMAA (ultra) on the finished image ...`, `anti-aliasing: SMAA costs ... ms ...`. [docs/settings.md](docs/settings.md#image-quality)
- **Photos named after the map in TrackMania 2** (*Map names*, `MapFileNames`, on): `A03-Race 2026-12-04 19-12-05.png` instead of `photo_003.png`, as in TrackMania Nations/United; the switch was in the menu there already but did nothing. The map's $ codes and characters Windows refuses are left out. [docs/settings.md](docs/settings.md#photo-mode)
- *Clean highlights* in TrackMania 2's menu (*Settings*, *Game integration*): it already worked there, on, without a switch to compare it with the old look.

**Fixed (TrackMania 2)**
- **Calm, cleaner reflections on the track** (*Track reflections*, *Wet roads*): the mod's reflections shimmered. Their trace starts at a point that moves every frame, made for TAA to average out; with TAA gone from TrackMania 2 nothing did, so every frame showed another grain. They are now averaged over frames on their own (half res, this frame a tenth): the history follows the mirror image (the point the reflection shows, reprojected), what moves with the camera (the car) follows the engine's motion vectors, and it is held to what the current frame shows around each pixel, so nothing smears. The reflection's normal is averaged with the surface around it (the game stores normals in 8 bits, half-degree steps that broke the reflection of a far neon strip into rows of dots), the ray starts on the exact pixel instead of the half-res pixel's centre, and *Reflection blur* and the polished track's sheen come from the reflections' mip levels instead of 8 samples turned by a noise that changed every frame. No TAA, no new setting. My captures 036 and 038 (my settings, *Track reflections* 2), two frames in a row with the camera still: road pixels that change by more than 2 levels 24% -> 6% (038; 2.6% with reflections off), by more than 8 levels 5.1% -> 0.18%; 036: 17% -> 9%, 4.3% -> 0.25%. Their cost stays about the same (2560x1440, my GPU: 0.63 against 0.70 ms in 038, 0.99 against 0.94 ms in 036). `tmvs-mp.log`: `weather: reflections 1280x720, averaged over frames ...`.
- **Lamps as bright as in the game**: with the HDR stage the stadium floodlights, the start gantry's lights and the signs looked light grey and dull next to the plain game. Two causes: the build that skipped the engine's bloom (*Turn off game FX*) took their glow away (that skip is gone again), and the TMVS curve's long shoulder (*Tone curve* 1) kept their cores below white (the game's curve makes everything above about 8 x mid grey white, the TMVS curve only above about 50 x). With *Game light sources* (`EngineLightDraws`) the light the game draws as light and the few pixels of glow around it now get the game's own curve, never darker than before; the rest keeps the TMVS look. My captures 036/037 (start gantry, my Vibrant settings, the game's bloom in): the lamps' brightness 86% -> 93% of the game's (lamp pixels near white 16% -> 81%; the rest is my vignette), the glow around them 82% -> 108%. *Floodlights* below 1 takes this back with the lamps. `tmvs-mp.log`: `renderer: lamps with the game's curve (the engine's light draws, ...)`.

**Fixed (Forever)**
- **Sharp water mirror** (*Sharp mirror*, `SharpWaterMirror`, *Game integration*, on): the water's mirror image (*Water look* Calm) was blocky with stairs along every mirrored edge (my screens 397/398). The game draws it into a 512 x 512 texture (SeaRenderReflection, my log: already filtered bilinearly) stretched over the whole screen. The mod now gives the game a bigger texture in its place, up to 4 x the side and at most the screen's shorter side (1024 at 1440p), and the game's mirror camera draws into it at that size with the screen's depth buffer; a new texture after a device reset or on the next map is swapped again. `tmvs.log`: `water: sharp mirror: ... 512x512 -> 1024x1024`. Cost: the mirror camera's pixels x 4 (the perf line's `into square targets`), 5 MB of video memory. Not tested in the game yet.
- **Booster pads keep their glow** (*Game materials*): the turbo pads and the cycling TurboRoulette pads are decals the game draws over the road without depth writes, so the effects shaded them as the road below: the floodlight mast's shadow lay over a glowing pad and the night greyed it (my screens 392/393, "47 - Weooo 4 down" at night). Their draws now mark the pad (a stencil bit of its own, the road's class kept); there the game's colour stays, without shadows, AO, relighting, reflections or the night's darkening, and the road around is as before. Told by "Turbo" in the shader's or the diffuse (first) texture's file name only, so the free-wheel zones, which carry the pad's normal map, keep their shadows (299 of my captures checked: no banner or barrier has Turbo in a file name). The pad's clear rim is left out with and without MSAA (the pad draw gets an alpha test above 1/8). `tmvs.log`: `engine: booster pad material ...`.
- **Sharper shadows far away, on water most** (*Shadow filter* New, *Caster shadows*): the shadow maps' filter took the size of a half-res pixel along its long side (seen at a flat angle up to 4 x its width) for both axes of the map, and smeared the shadows on far ground and water along the light, up to 2 m (my screens 394/395: "like 144p"). It now follows the pixel's footprint per axis. Same cost (previewer, capture 394 at 2560x1369: shadow pass 0.84 against 0.83 ms). *Water look* Calm shows the game's own mirror image, which the game draws into a small render target of its own: `tmvs.log` names its size and filter (`water: calm: stage N of the water draw is the game's render target ...`); a point-sampled one is filtered bilinearly for the water's draw (8-bit colour targets only). The game's own is already bilinear: see *Sharp mirror* for the blocks. *Water look* Game has the mod's sharper mirror image instead (about 0.7 ms more in my previewer test).

## 2.0.1 and modules 2.1.1 (2026-12-01)

**Fixed**
- **ESWC, Sunrise, Original: Intensity no longer means louder colours**: a higher level pushed contrast, saturation, vibrance, white balance and the shadows' tint up to 3 times further than on Forever, so Vibrant Extreme was far too green and saturated there (my ESWC test). The colours now stay as on Forever; haze, glow, vignette, volumetric light and the sun's light still grow with the level.
- **Road sheen fix on the platform blocks too** (Forever): A01's platforms and the other Stadium blocks with the same sky reflection still took the glare that moves with the view (my TMUF test). Every Stadium block with it gets the fix now.
- **Road sheen fix only on Forever**: on ESWC, Sunrise and Original it only made the road darker, the kerbs most; it is off and hidden there.
- 2.0.0's notes said *Texture filtering* is 16x by default; it is Off by default (16x is the most it goes).

## 2.0.0 and modules 2.1.0 (2026-12-01)

TMVS 2.0: calmer looks to race with, and the older games (Nations ESWC, Sunrise, Original) reflect and shade more like they should. Everything of the 1.7 test builds is in it (below the first block).

**New (all games)**
- **Grates no longer crawl or pop far away** (*Anti-aliasing* On): the perforated metal beside Stadium's road, on the start block, the roof grids and light frames is a 1-bit cut-out (DXT1), and every smaller mip level of it is a mask of its own. Far away the holes either closed up (the grate turned solid and dark) or vanished with the grate (less metal than holes), and in between they came and went texel by texel as the levels switched; alpha to coverage could not soften it, it only ever got 0 or 1. Such a texture now gets a copy once per map whose smaller levels keep the share of holes (and the metal's colour, not DXT1's black), read half a mip level softer; far away a grate is then the see-through mesh a supersampled image shows. The effects' depth takes the same texture. My test on the card (`tmvs_msaatest --grates`, 8x MSAA): far away 3.4/255 off a 4x supersampled reference, before 20/255 (and 35/255 for a grate with more holes than metal, which disappeared). `tmvs.log`: `msaa: coverage mips for ...`. Without MSAA nothing changes. Developers: `tools/regress.py` renders my fixed set of captures with two builds into labelled side-by-side sheets with a difference number each.
- **Photos and videos named after the map**: `A03-Race 2026-11-30 19-12-05.png` and `.mp4` instead of `photo_003.png` and `Video02.mp4` (colour codes and characters Windows refuses left out, at most 80 characters, ` (2)` when the name exists). *Map names* in the *Photo mode* panel (`MapFileNames`, on) turns it off; in the menus (no map) and for `F12` captures the old names stay. A video name you typed in the game's export dialog is kept. [docs/settings.md](docs/settings.md)
- **Your car no longer see-through with CenterSpeed** (*Anti-aliasing* On): CenterSpeed's hook runs behind ours and can change the device's state before the game's draw reaches d3d9, so the copy of the car body into the effects' depth (made with the state before it) missed the body, and the road's ambient occlusion and grates showed through it. The copy is now made by a second hook inside d3d9's DrawPrimitive and DrawIndexedPrimitive, with the state the real draw has. `tmvs.log`: `hook: second hook in ...` and `hook: LateCopy in 5 s: ...`.
- **No grey veil from the light shafts** (*Light shafts*): with a low sun behind the stands the shafts laid a grey veil and bright bands that moved with the view over the near road and the barriers (the last of the kerb glow in my capture 375). They are light in the air now, growing with the distance: full on the sky, faint close by.
- **Road sheen fix** (*Image quality*, `RoadSheenFix`: Off, On; On): the light bands along the kerbs of curves that moved with the view were the game's own sky reflection on the road at grazing angles. Its Fresnel term is held there now and the horizon of the road's reflection cube is a little darker; far down the road (the flattest angles) the reflection fades on to a tenth, so the glare against a low sun goes too. The road's relief and its other reflections stay. [docs/settings.md](docs/settings.md)
- **Block detail** (*Game integration*, `BlockDetail`: Game, 1.5x, 2x, 4x, Max; Game): far curves no longer look angular. The game swaps a block's smooth mesh for coarser ones with the distance; 1.5x, 2x and 4x keep the smooth one to that multiple of the distance and road blocks to twice that, so the track ahead stays round while the rest costs little. Drawing only, replays and validation are untouched. Not in Sunrise, Original and Nations ESWC. [docs/settings.md](docs/settings.md)
- **Texture filtering** (*Image quality*, `TextureFiltering`: Off, 2x, 4x, 8x, 16x; Off): the game's road, kerbs and walls stay sharp at flat angles and no longer shimmer in streaks far away (anisotropic filtering on the game's own textures). [docs/settings.md](docs/settings.md)
- **Your car no longer looks see-through with *Anti-aliasing* On**: in some frames the game draws your car's body opaque but without writing depth, so it was missing from the depth the effects read and the shading of the road and cockpit behind it showed through (captures 276, 279-281). That draw now goes into the effects' depth anyway, with *Anti-aliasing* On and Off (Off: drawn once more into the depth only, the picture stays the game's). `tmvs.log`: `msaa car: ...` whenever a draw of your car changes how it is drawn, and `msaa (map): of them ...` with how many such draws there were.
- **No more crawling noise without TAA**: with TAA off the ambient occlusion's noise changed every frame, and at every edge (the car, kerbs, the stands far away) it crawled while standing still. It stays put now (capture 276: pixels that change from one frame to the next by more than 2 levels 0.28% -> 0.01%). `tmvs.log` names the states each draw of your car is copied into the depth the effects read with *Anti-aliasing* On (`msaa car: ...`): the car body was missing from that depth in my A03 captures, which made the effects see the road behind it (a see-through car).
- **Calmer long shadows, no dark patch on the grass**: without TAA the long shadows' samples were moved by a fixed per-pixel pattern that nothing averaged, so distant roofs, stands, pillars and grass showed a dither that crawled with the slightest camera movement. They now take a fixed filter that widens with the pixel's size far away, step off the surface by the map's own texel and fade from the map around the camera into the whole-track map. Stadium's detail grass (the blades around the camera) counts as grass now: its blades no longer shade each other in the ambient occlusion and sun shadows (a dark octagon around the camera, 30% darker than the grass outside it, captures 311, 324/325) and they stay out of the shadow maps.
- **No more noise on walls the low sun grazes** (capture 338, the wall under the stands 250 m away at sunset): far away the normals rebuilt from the depth wavered from pixel to pixel, and the step from half to full resolution picked a different shadow sample for every pixel, which drew vertical streaks wherever the shadow there was mixed. The step now only tells surfaces apart by large angles, the normals come from neighbours 2-3 pixels apart from 80 m on, and faces the sun only grazes (or where one texel of the shadow map covers more than 4 m of the face) take little or none of the long shadows, as the game draws them nearly unlit anyway. F12 also writes the shadow maps of that frame (`capture_NNN.cst`) for the previewer.
- **No salt-and-pepper grass in the long shadows** (*Lighting*, `ShadowFilter`: Old, New; New): grass and walls lying in the stands' evening shadow flickered in dark single pixels, stronger with *Grass detail* up (captures 356, 358 with the game's own shadow maps). How much shadow a surface takes was worked out per pixel from normals that waver far away and on the grass's blades; it is now worked out before the shadow's blur, and grass is lit with the ground's normal. The long shadows stay. *Old* gives the 1.6 shadows back to compare.
- **No dotted lines along seams**: where two faces of a block or the arch meet at an angle, every pixel beside the bend came forward a little in the effects' depth, and the ambient occlusion drew a line of dark dots along the seam (capture 318, the START arch: 741 dots in a 600 x 120 crop of the AO, now 0; capture 319, an inner block edge: about half).
- **Fixes**: turbo pads were see-through with *Anti-aliasing* On (alpha to coverage now only for cut-out textures like fences and leaves, `tmvs.log`: `msaa: alpha-tested ...`). Overlapping blocks still flickered on some maps (Sonar): the passes the game draws over a block without writing depth now get the same depth step as its first pass.
- **More FPS on big maps**: *View distance* (*Game integration*, `ViewDistance`: Full, 1500, 1000, 700 or 500 m) stops your camera there, the game's own cut (launcher *ZClip*) at a fixed distance, so far blocks are not drawn at all: fewer draw calls, less GPU. Off in photo mode and the video export. *Anti-aliasing quality* (`MSAASamples`: 2x, 4x, 8x) is in the menu now and applies at once; 4x is the balance. The long-shadow recording checks far fewer of the game's draws once the map around you is recorded (its CPU time about a quarter). The perf log has a second line: what the game spends besides its 3D scene (before its camera, after the shaded image, its other cameras into cube maps and textures). [docs/settings.md](docs/settings.md)
- **TMVS menu inside the Horizon Client**: the full TMVS menu opens over the game again with its own key (*TMVS menu* in Horizon's hotkeys, F8 or your menu key; Shift+ it opens the TMVS page in Horizon's menu) and the *Open full menu* button on the TMVS page there. Esc or its close button gives the mouse and keys back to Horizon.
- **Typing in the menu no longer drives the car**: Backspace in the search box respawned the car. While a text field of the menu has the keys, the game reads no keyboard at all (also for Horizon's menu while it shows a TMVS page). The game also takes its key presses from DirectInput's buffered key events (where respawn, give up and Enter come from); those presses are held back now too, releases still reach it.
- **Anti-aliasing with the shaders off**: with the effects off (F7, `Enabled=0`) the game's image was suddenly jagged, because the mod keeps the game's own MSAA off. *Anti-aliasing* On now keeps drawing the game's image with the mod's MSAA then too, nothing else runs. `tmvs.log`: `anti-aliasing: effects off, MSAA still draws the game's image`.
- **Ghost colour** (*Game integration*, `GhostTint`, `GhostColor`, `GhostVisibility`): a switch, Off by default (the game's own ghost). On draws the race's ghost cars as translucent cars in your colour, from faint to strong. Only the ghosts' own draws change (the game tells which draw belongs to which car), never your car, nothing of the race. [docs/ghosts.md](docs/ghosts.md)
- **Anti-aliasing** (*Image quality*, `AntiAliasing`): one switch, *Off* or *On* (default), instead of Temporal AA, TAA jitter, Edge smoothing and SMAA. *On* is SMAA at its highest quality (diagonals, corners, edge threshold 0.05), one frame at a time. TAA is no longer offered: with its jitter the car shook behind CenterSpeed's digits and far cables flickered in my test, without it it smeared moving things. The old switches were still listed in *Studio* and did nothing there; they are gone from the menu. Old files: TAA or FXAA on is *On*. Lines thinner than a pixel still flicker (no post-process AA can fix that; AMD VSR or NVIDIA DSR can). TAA stays for VR (*TAA in VR*). [docs/settings.md](docs/settings.md#image-quality)
- **Real MSAA** (*Anti-aliasing* On): the game's 3D image is drawn with 4x MSAA again, as smooth at road edges, barriers and thin lines far away as the game's own MSAA without the mod; SMAA could not bring back what lies between the pixels, and in my test On and Off looked the same in the distance. The effects keep reading the same depth as before (every draw that writes depth is drawn a second time into the mod's readable depth buffer). Fences, grids and leaves get alpha to coverage. About 280 MB of video memory at 2560x1440 (560 MB with `MSAASamples=8`); the GPU time is in the game's 3D drawing, the perf line in `tmvs.log` lists it. With *Render scale* below 1.00, *Game HDR* off or a card without it, On is SMAA as before, and `tmvs.log` says why. [docs/settings.md](docs/settings.md#image-quality)
- **No more grain around the car**: the ambient occlusion and contact shadows on the ground next to the car were grainy (their noise stood still without TAA, and the blur stops at the car's edge). Their noise now turns every frame and a short history averages it, held to what the current frame shows and dropped at the car's outline, so the car's shadow doesn't trail behind it.
- **Bounce light no longer boils around the car**: without TAA nothing smoothed the bounce light (*Bounce light*, `GlobalIllumination`) after its own short history, and that history was held so close to the current frame that it barely averaged: blotches flickered on the road around the car and on the car. Without TAA its noise is now even (no blotches) and the history averages longer, held to the spread around each point; where the car moves with the camera (it has no motion vectors) its own last frame is used. In VR with TAA it is as before.
- **Device reset**: before the game resets the device (fullscreen, a new window size) the mod checks that none of its render targets is left; one still alive is named in `tmvs.log` (`Reset: N render target(s) of this mod still alive ...`) and freed, and a Reset that fails anyway is tried once more after the mod released everything again. A leftover made the game hang on the switch to fullscreen in a 2.0 test build.
- **Intensity** (*Shaders* page, `Intensity` under `[General]`): *Low*, *Medium*, *High* or *Extreme* for the built-in presets, set by hand per preset and level. *Low* is the smallest visible step from the plain game, *Extreme* the full look: the day presets exactly as before, the night presets (Night, Neon, Horizon, Aurora) a real night (very dark, floodlights at half, the car's headlights on). Rain, snow, wetness, lightning and the aurora grow with the level. The space skies (black hole, Ring World, planet) only at *Extreme*. Your own presets, your changes and map looks are never touched. New installations start at *Medium*, a `settings.ini` from before keeps *High*. [docs/settings.md](docs/settings.md#intensity)
- **Intensity on ESWC, Sunrise and Original**: the levels further apart there. Shafts, bounce light and AO find almost nothing to work on in the older games, so the grade (contrast, colour, warmth), haze, glow and vignette move further from neutral, 1.4 times the step at *Low* up to 3 times at *Extreme*. Forever and United are unchanged.
- **Trees under the mod's skies**: leaves drawn over the game's sky without depth (TMO's Rally trees) were replaced by the clear, starry or aurora sky: their crowns vanished. Where the game's sky is busy from pixel to pixel (foliage, not a smooth sky) its own picture now stays, darkened under a night sky like the ground. On day maps; on a night map the test is off (its stars are sharp too).
- **Night sky**: nearly black instead of blue-violet, a grey-white milky way, the constellation Orion with the Orion nebula and Barnard's loop (drawn in the shader). *Night depth* (`NightDepth`) sets how dark the automatic night goes; *Black hole size* sets the aurora's strength under the aurora sky.
- **Night**, a calm starry night to race in, is the new night preset (new installations; Horizon until now). Neon borders a little brighter than the game's, soft glow, no black hole.

**New (TrackMania Nations ESWC, Sunrise, Original)**
- **Road gloss** (`LegacyGloss`, *Game integration*, 0.25): the dry track reflection of a preset is only a sheen on these games' roads. At the full value every flat road and platform mirrored the sky and the start banner. 1 = as before.
- **Ground materials on by default** also on rocks: Rally's cliffs (`RallyCliff`, `RallyWarpCliff`) no longer shine.
- **The sea is water** (with *Ground materials*): Sunrise's sea gets the water effects (sky and star reflection at a flat angle, waves that fade out far away) instead of the game's own shimmering moire far out; the effects stay off everywhere else.
- **No volumetric clouds over the game's own sky**: it is a photo with clouds painted in (Original's Snow), and the round puffs looked cut off against them. The mod's own skies keep them.
- **Caster shadows** keep the backdrop around the track out of the whole-track shadow map (Sunrise's grew to 10 x 3.7 km, 2.4 m a texel): meshes more than 1500 m from the camera are left out. The car is also told by its material.

**Fixed**
- **View distance and Block detail stay set**: every start (and every preset change) put them back to the game's, although `settings.ini` kept them.
- **Water at night** (my screens 189-197, Island and Bay): the sea mirrors the sky in every direction (the mod's sky drawn once more over the whole upper half), so the screen's left and right edges and a look straight down keep their sky and stars instead of going dark; the water mirrors the sky as strongly as what it reflects (reflections no longer come and go with the camera's angle); the haze over the far water lies over the horizon too (no hard line between a pale sea and a black sky).
- **Waves**: larger and irregular (three drifting layers of one wave field of a few hundred waves, 56, 21 and 7 m) instead of four even cosines that formed a checker far out; filtered by the pixel's size, so far away the water calms down. Stars glitter in long streaks on the water.
- **The sea from high above**: no more horizontal streaks over the whole sea, grey fans around the islands or dark lines across the bay (the depth's steps far out made the water test fail row by row and the reflection hit the water itself). At night it reads as a dark sea, not as a sky full of big blurry stars: looking straight down the water mirrors little of the sky (more toward the horizon), and the stars in it are a few soft glints that drift with the waves and fade in and out slowly (no flashing points near the camera). The beach's edge is clean (it was cut into a comb).
- **Water reflections without grain**: what the water mirrors (pillars, banners, the road under a bridge) has clean edges, no dotted or frayed outlines, and fades out gradually toward the screen's edge instead of popping with the camera's angle.
- **Calm Stadium pools**: a gentle, longer swell with few fine ripples (the sea's waves looked like many small squiggles there); the open sea keeps its waves.
- **Calm water** (`WaterLook` Calm, the default, and `WaterCalm` 0.7): the game's own water (its mirror image without holes or edges, darker looking down) with its fine ripples smoothed: its normal map sampled up to 4 mip levels softer. None of the mod's water passes run on it.
- **Water follows the Intensity**: Low is close to the game's water, Extreme the full effect (it looked the same at every level).
- **Water splash on dry ground**: driving on a Stadium dirt road below the water blocks' height (Lasse Stadium Short 03) no longer throws up a splash; it needs the water material around the car, and the log says why it fired or not.
- **Road gloss on United's other environments** (Bay, Coast, Island, Desert, Rally, Snow): the dry track reflection is a sheen there too (`LegacyGloss`, 0.25), Bay's asphalt no longer mirrors the bridges like a polished floor.
- **Snow stays white on Original** (and the other older games): with *Vibrant* the snow turned cream, with *Golden Hour* orange-beige. The game draws it white; the stronger grade of these games (saturation, vibrance, warm white balance) and the warm sun pushed its faint tint up. What the game drew white and nearly grey now keeps its colour through the grade, in sun and shade; *Golden Hour* still warms sunlit snow a little. Sand, dirt, wood, stone and the sky keep the preset's look.
- **Volumetric clouds**: no more hatching along their edges and no grey smoke at night. Each frame now marches from another depth and the clouds are averaged over frames (they sit behind everything, so nothing hides them from one frame to the next); edges are sharper, the bottoms darker, and on night maps only the dim moon and the dark sky light them. No slower than before (0.23 instead of 0.28 ms in my previewer at 1440p).
- **Grey rims around the game's clouds under a night sky** (a look's real night on a sunset map, *Horror* on Celeron in my test): the edge pixels of the painted clouds were half sunset sky, and that half stayed as a thin grey outline over the stars. Kept edge pixels now keep only the dark part (the cloud or leaf in front) at its own brightness; sky between leaves is replaced too, so trees no longer have a bright halo of the old sky.
- **Smoke trails in the night sky**: on a day or sunset map under a night sky (Horizon, Night, Neon at night; B02 in my test) the edges of the game's painted clouds stayed as thin dark wisps over the stars, while the cloud bodies went. The tree test above took a cloud's edge against the bright sky for leaves. Foliage now also has to be sharp from pixel to pixel (the painted sky is soft), so the game's clouds go whole and the trees stay. The same wisps hung over Golden Hour's sky at sunset. The stadium's glass roofs show the mod's sky through them again where they are smooth, as before the tree test.
- **Headlights and neon trail on Sunrise blinked** (*Horror*): the car's location was not readable every few frames; a missed read is now bridged with the last one for up to 250 ms.
- **Horizon's menu is not the game:** the mod's draw callbacks no longer look at the draws of Horizon's own interface (between the mod's Present and Horizon's `post_present`), and a camera of the game left open by a map load is closed at the next Present.

**Removed**
- *Water look* Clear and Reflective, and with them *Water clarity* in Nations and United (TrackMania 2 keeps it): the clear water never looked right next to the game's own (my tests); *Game* and *Calm* stay, a saved Clear or Reflective is read as Calm.
- *Road shimmer fix* (`RoadShimmerFix`): it made no difference I could see; the road's light bands are the sheen *Road sheen fix* takes care of.

**Log (for my tests)**
- Every directional light the game sets is logged once (`light: directional light <index>, direction ...`); on the three older games the sun is the lowest index the map set (Forever as before).
- A map where *Caster shadows* keeps nothing says why (`casters: nothing kept on this map ...`, `casters (nothing kept yet): ...`).

## 1.7 test builds (in 2.0.0)

**New (TrackMania Nations ESWC, Sunrise, Original)**
- **Ground materials** (`LegacyMaterials`, *Game integration*, on): grass, dirt, sand, snow and rock no longer get the track's reflection, the wet sheen or puddles; road, ice, water, glass and the car keep them. The game tells the material of every draw: on these games each block material draws with its own copy of a shader that holds the material's textures, and the textures name it (`StadiumGrass1`, `CoastDirt`, `AlpineSnow1`, ...). The table of all 515 materials of the three games comes from their own material files ([data/legacy-materials.csv](data/legacy-materials.csv), `tools/legacy_materials.py`); a material that isn't in it, and every transition between road and ground, stays as before. Debug view *Materials* shows it: grass and the other ground green. Off: exactly as 1.6.
- **Wet dirt roads** (`LegacyWetDirtRoads`, *Game integration*, on; with *Ground materials*): the dirt road (Original's Rally) is a road again in the rain: wet sheen and puddles as on Forever's dirt, but no dry mirror. The ground off the road (grass, dirt, sand, snow, rock) stays dry; road-over-grass transitions stay roads. Off: dry like the grass (as in the first 1.7 test build).
- **Census mode** also logs the shaders of the game's per-pass shading (where the ground and the blocks are drawn; 1.6 logged only their class) and what *Ground materials* makes of each shader (`-> grass (IslandGrass)`), how often a pass draws with an engine shader in the material's place (`... calls with another shader than their tree's`), and once per map the game's own lamps (`census: lights: ...`: count, on, projector, which hang on the car, position, colour, range), for the lights work of 1.7.
- **Per-pass draws:** where the game draws a material in a pass with a shader of its own (three of its passes do; what they draw is not known yet), the material is now told by the drawn object's own shader, so such a pass doesn't give the grass its reflections back.

## 1.6.1 and modules 2.0.1 (2026-11-14)

The standalone mod 1.6.1 and the Horizon modules 2.0.1 (the 1.6.1 core).

**Changed**
- **The perf line in `tmvs.log` shows where the CPU's time goes**: the game's logic between frames, its rendering, the mod's own time (and the part of it blocked waiting for the GPU), the frame end with Present and the game's wait for the GPU, and the frame start, next to the GPU times; plus the game's *Cpu/Gpu synchro* setting. Details in [docs/performance.md](docs/performance.md#the-perf-line-in-the-log).
- **The game's Cpu/Gpu synchro is logged** (`perf: the game's Cpu/Gpu synchro is ...`). All five Direct3D 9 games default to *Immediate*: after every frame the CPU waits until the GPU has finished it, so the GPU time of the effects adds to the frame time in full. *1 Frame* or *Half a frame* in the game's launcher lets the two overlap ([docs/performance.md](docs/performance.md#cpugpu-synchro-the-game-waits-for-the-gpu)).

**Fixed**
- **Photo mode no longer switches itself on online**: on a server the game puts you into the free camera at the end of every round (and while spectating), and *Auto photo mode* turned photo mode on each time. It now follows the free camera only offline: the replay editor, a solo race (also the map editor's test drive) and a replay watched from the menu. The mod tells by the class of the race the game runs (a network race, the same signal Horizon Host's "online" uses), also through the second between two maps of a server; a race it can't read counts as online. `F6` works everywhere as before. Log: `photo: online (race ...): auto photo mode off, F6 still works`. Test: `tmvs_photoautotest`.
- **Short stalls on the game's thread from read-backs**: the sea level measured on the water material (4 times a second on maps whose sea the game reports no height for), the minimap's copy of its picture (every few seconds while it fills) and the once-per-map HDR numbers in the log each read a render target back right away, which made the CPU wait for the GPU's whole frame so far. They are now copied behind the GPU's work and read a frame or two later; the HDR numbers are counted on a thread of their own.

## 1.6.0 and modules 2.0.0 (2026-11-13)

One release, two forms from the same code: the standalone mod **1.6.0** for six games (TrackMania Nations Forever, United Forever, Nations ESWC, Sunrise, Original and TrackMania 2), and the same features as four **Horizon Client modules 2.0.0** for the five Direct3D 9 games. TrackMania 2 stays standalone: Horizon runs only in the 32-bit Direct3D 9 games. Which game has what: the compatibility table in the [README](README.md#compatibility).

### 1.6.0 (standalone)

The older games: TrackMania Sunrise and TrackMania Original, clips and the MP4 export on all three 2006-engine games.

**New (TrackMania Sunrise, TrackMania Original)**
- **TrackMania Sunrise and TrackMania Original** (experimental): the same DLL as `d3d9.dll`, for the Windows 10 community repack of Sunrise (`TmSunrise.exe`) and the Online Patch v2 of Original (`TMORIGINAL.EXE`), each told by its SHA-256. Everything TrackMania Nations ESWC has: the look, photo mode, F12 captures, the car and the race (neon trail, headlights, spray, long mesh shadows, Hide car, split times, the Session panel, finish effects), clips and the MP4 export. The engine is ESWC's generation; its hooks and reads were ported from ESWC (other addresses, a smaller race and player info, no race counters: a start and a respawn are read from your player's info). Not yet: water, the game's materials and light, the minimap (1.7, after a census run in each game). Details in [docs/install.md](docs/install.md#trackmania-sunrise-and-trackmania-original).
- **The game's own `d3d9.dll` stays in use** (dgVoodoo in Original, the repack's proxy in Sunrise): the setup renames it to `d3d9.chain.dll` and the mod passes Direct3D on to it; without one, Windows' own. The uninstall puts it back. `tmvs-*.log` says which one runs (`d3d9: ...`).
- **Other builds are refused cleanly**: an unknown `TmSunrise.exe` or `TMORIGINAL.EXE` gets no hook at all, the mod only passes Direct3D on and the log says why (`passive: ...`).

**New (all three older games)**
- **The game's video export is known:** the replay's *Shoot video* is read from the game (its settings, the frames being written, the game's fixed clock). *Best export quality* works there: full quality, no auto quality, TAA off when the game supersamples, rain, clouds and the other effects on the video's clock; the clips pause meanwhile.
- **MP4 export**: the game's AVI writer is hooked as on Forever, so *Shoot video* writes an MP4 with the mod's encoder (*Video format* on the *Video* page: H.264, HEVC or AV1, or the game's AVI), without the codec dialog. Its sound is the game's own, taken with WASAPI process loopback while the game's sound pass runs (the game itself records the default recording device, often a microphone). The game's frames go in, so the settings that need the mod's own frames (HDR blend, HDR10, shutter, lens depth of field, grain) are not shown there ([docs/engine-video-export.md](docs/engine-video-export.md#the-2006-engine-trackmania-nations-eswc-sunrise-original-16)).
- **Census mode** for the materials and light work in 1.7 (development, off by default: `LegacyCensus=1` under `[dev]` in `Documents\TrackMania\TMVS\dev.ini`): logs once per map each shader the game draws with (class, file, textures), the classes of its per-pass shading, and what the map object offers (blocks, their infos, the coordinates), also when an editor opens. Without the key neither draw hook is installed; in Nations/United Forever the key is ignored.

**New (TrackMania Nations ESWC)**
- **Clips.** The *Clips* page, `F4`, `Ctrl+F4` and `Ctrl+Shift+F4` and *Save on finish* now work on TrackMania Nations ESWC (1.80 patch), and on Sunrise and Original. The race (start, finish, race time), the map's name and its author time are read from the game's own objects, the same reads as the split times; nothing is hooked or written for it. These maps have no UID: the personal best of a clip is kept by the map's name. Details in [docs/clips.md](docs/clips.md#trackmania-nations-eswc).

**Changed (TrackMania Nations ESWC)**
- *Hide car* in photo mode now leaves the cars alone in network races (it writes the game's visible bit, so only in solo races and replays). The engine code for ESWC is now the shared one of the three older games; the log lines are the same.

**Fixed (all three older games)**
- **Crash at start** when the mod's DLL was loaded at another address than usual: the older games' exes have no import name table, and the mod read the addresses of the imported functions as names. It now finds `Direct3DCreate9` by its address.
- **Low frame rate in Sunrise with the shaders on** (about 15 FPS at 1440p, Upscaling slower than without): Sunrise renders a second, small view into a texture every frame (512x512 with a depth buffer of its own, before the main camera). The mod took it for a second main camera, shaded it and made all its render targets again twice a frame. Such views are now left as the game draws them, and on the older games a camera smaller than the main camera of the last frames never resizes the effects. Temporal effects (TAA, motion blur, exposure) were paused there for the same reason and run again. `tmvs.log` names the view once (`scene: a camera into 512x512 ... is a view into a texture`).

**Changed (clips, every game)**
- **Instant replay is off for new players**: the clips' background recording (the buffer behind `F3`, *Save last run* and the saved best runs) starts only once you switch on *Instant replay* at the top of the *Clips* page; then *Save best runs* is on. Off, nothing is copied or read back from the graphics card, and the clip keys only show "Instant replay is off". A `clips.ini` that already has it on keeps it. The replay editor's *Shoot video* doesn't need it.

- **The clip keys moved from F3 to F4** (`F4` last seconds, `Ctrl+F4` last run, `Ctrl+Shift+F4` run so far, `Shift+F4` TM Clips' window): Twinkie shows or hides its interface on F3 with any modifier. Keys still on the old defaults move by themselves (`clips: keys moved off F3` in the log); a key you chose stays.

**New (every game with clips)**
- **Checkpoint clips** (*Clips* page, off by default): a clip of each checkpoint's sector, from the previous checkpoint (or the start) to one second after this one, saved as `<map>_<date>_CP<n>_<time>.mp4`. Read from the game only, as the finish clips.

**Rules check (TMX moderators)**
- Checked against the moderators' rules for this release: no checkpoint or trigger display, no ideal or brake line, no camera or MediaTracker change (the old *Skip map clips* has been gone since 1.4.0), the minimap only in the replay editor and the video export, split times allowed online. Nothing new is active online beyond what 1.5 had.

### Horizon modules 2.0.0

TM Vibrant Shaders also as four modules for Horizon Client (TM Horizon's in-game menu, Horizon Host 0.3.1 / plugin ABI 1.4) ([docs/horizon-modules.md](docs/horizon-modules.md)). They carry the 1.6.0 core: the same settings, the same features.

**New**
- **Horizon modules** (TrackMania Nations/United Forever, Nations ESWC, Sunrise, Original): *TM Vibrant Shaders* (the shaders), *TMVS Capture* (photos, clips, video export), *TMVS Upscaling* (FSR render scale) and *TMVS Packs* (resource packs), each with its own page, switch and keys in the Horizon menu. Capture and Upscaling also work with the shaders off. They come as `TMVS-<version>-horizon.zip`; all four use `tmvs-core.dll` in the `tmvs` folder.
- **Only one copy runs**: with the standalone mod and the modules both installed, the one the game loads first runs and the other stays passive; `tmvs.log`, Horizon's log and the module pages say which.
- **Horizon's sizes** (plugin ABI 1.4): the pages follow Horizon's menu size and content scale (80-125 %, `Ctrl`+wheel in the menu), and put their panels in fewer columns in a narrow window (a popped-out tab, the module's own window from the top bar). Each module tells Horizon the smallest and the preferred size of its window (`plugin.json`). An older Horizon (ABI 1.2, 1.3) still loads them, at Horizon's 1080p scale.
- **TMVS Packs** is offered in Nations/United Forever only (the older games have no resource pack hook yet). **TMVS Upscaling** also scales with the effects switched off (effects key), not only with the Shaders module off. A page a game doesn't have says "Not available in this game".
- **Crash guard**: if a TMVS page fails inside Horizon's menu, Horizon switches the module off (Horizon 0.3); TMVS then gives its own menu and windows their drawing state back, so the game keeps running.
- In Horizon, photos, clips and the video export never show Horizon's interface (Horizon's capture flag).

**Changed**
- Same settings in both forms (`Documents\TrackMania\TMVS`, `Documents\TrackMania\TMClips\clips.ini`); the modules add `SettingsVersion=2` to `settings.ini`, 1.5 reads the file as before.
- In Horizon the keys are Horizon's: the modules put theirs into Horizon's *Hotkeys* list (defaults from your settings files); the menu is Horizon's (`Insert`); with ABI 1.3 or newer your old menu key (`F8`) opens the TMVS page there.
- `tmvs.log` says which form starts (`starting (standalone (d3d9.dll))`, `(standalone (ModLoader))` or `(Horizon modules (tmvs-core.dll))`); Horizon's log names the modules' and the core's version.

## 1.5.0 (not released on its own, in 1.6.0)


TrackMania Nations ESWC gets the car and the race, and TrackMania 2 catches up with TrackMania Nations/United: photo zoom, hi-res photos, TAA jitter, "only in replays", Hide car and the Misc page.

**New (TrackMania Nations ESWC)**
- **TrackMania Nations ESWC: the car and the race.** I read the race, your car and its speed from the game's own objects once a frame (only *Hide car* changes something there) and hook its map loads. That brings the *Neon trail*, *Car headlights* (also *Horror*), *Spray*, *Long mesh shadows*, *Hide car* in photo mode (the game's own visible bit of each car, and its shadow), and on the *Misc* page the split times, the Session panel and the finish effects (compared with your best; ESWC maps aren't on TMX). The trail starts over on a new map, starts a new run at the start line and a new line after a respawn. Motion blur and *Cinematic in replays only* are back: a replay you watch (or shoot as a video) and the replay editor count as watching, driving doesn't. Still not there: the video export (the game has its own, not hooked yet), water (its Stadium has none), the game's materials and light, the minimap. `tmvs-eswc.log` says what was found (`engine (eswc): ...`).

**New (TrackMania 2)**
- **Game camera** (Settings page, panel *ManiaPlanet*, off by default): photo zoom (`Shift`+wheel), hi-res photos (`Shift+F12`, tiles put together) and *TAA jitter*. I change the FovRect of the game's main camera, the engine's own way of zooming into a part of the view, so its projection, culling and shadows follow by themselves. This writes into the game's memory: not tested against ManiaPlanet's anti-cheat, so it stays off unless you switch it on. What the engine did is measured from its constants every frame (`gamecamera:` in `tmvs-mp.log`).
- **Only in replays** now knows replays: depth of field and motion blur run in the replay editor (watching, editing, *Shoot video*) and in photo mode, not while driving.
- **Hide car** in photo mode: the cars' draws are skipped, also their shadow-map draws.
- **Misc page**: split times at each checkpoint against your best run on the map, the Session panel and finish effects (confetti, fireworks for a new best). Read from the game only, so fine online. Your best runs are kept in `Documents\ManiaPlanet\TMVS\splits.ini`. No minimap in TrackMania 2.
- The photo panel has no *Auto photo mode* in TrackMania 2 (its free camera isn't hooked); the Misc tab says what it holds in each game.

**New (Clips, TrackMania Nations/United)**
- **Clips** ([docs/clips.md](docs/clips.md); TrackMania Nations/United Forever, in testing): the game is recorded into memory all the time (60 s by default), and after a finish with a personal best the run is saved as an MP4 with the game's sound: 3 s before the start to 3 s after the finish, within about a second, without saving a replay or rendering anything. `F3` saves the last 30 s. *Save on finish* can be off, personal best only or every finish; a restart starts a new run, a respawn at a checkpoint doesn't. Clips go to `Documents\TrackMania\Clips` as `<map>_<date>_<race time>.mp4`, a short "Clip saved 0:42.37" shows in the game (never in the clip). The settings are on the *Clips* page: buffer length with its memory, size (1080p or the game's own by default), 30 or 60 fps, bitrate (12 Mbit/s), encoder, sound, *Without HUD* (the picture before the HUD; the menu and the mod's windows are never recorded) and the last clips. The encoder is NVIDIA's NVENC driven directly, else the graphics card's H.264 encoder through Windows (AMD, Intel); the sound is only the game's own on Windows 10 2004 and newer. I read the race from the game's memory and write nothing (online and TMX rules), so the mod adds no hook to the game for this. `tmvs.log` says what records and with what (`clips: recording ...`), each finish and each saved clip, and every minute what it costs (`clips: last 60 s: ...`).
- **Clips page** in the menu (its own tab, next to *Misc*; the video export keeps the *Video* page): *Saving* (save on finish, the keys, the last runs, the last clips) and *Recording* (buffer, size, frame rate, bitrate, encoder, sound).
- **Save last run** (`Ctrl+F3`): saves the last finished run (3 s before its start to 3 s after its finish) also after you restarted, respawned or left the finish screen, as long as the buffer still holds it. The page lists the last five finished runs (time, PB, how long ago) with *Save* for each; a run the buffer no longer holds is greyed. **Save run so far** (`Ctrl+Shift+F3`): the run you drive now, from its start to now. `F3` still saves the last seconds, now 30, 60 or 90 s. All three keys can be changed on the page.
- **Adaptive buffer** (on): the buffer's length follows the map, the author time x 1.5 + 10 s, at least 60 s (and at least what `F3` saves), within the memory limit; the page shows the length for the loaded map. A new map's author time records again with its length (the previous map's runs are gone then).
- **Sound** for clips: *Game* (the game's own sound, as before), *Game + mic* (your default microphone mixed into the same track), *All sound* (everything the PC plays), or *Off*.
- **TM Clips**, the same clips as a mod of their own for the ModLoader (`TM-Clips.zip`, `TMClips.dll`), with a small window (`Shift+F3`) for the settings and the last clips and its own log (`Documents\TrackMania\TMClips\tmclips.log`). Both installed: TM Vibrant Shaders records and TM Clips stays idle, in either load order. They share `Documents\TrackMania\TMClips\clips.ini`, so the settings carry over.

**Fixed**
- With CenterSpeed loaded the menu and the effects never started ("no game device 30 s after the start" in `tmvs.log`): the game's Direct3D device was made past the mod's hook. The slot the mod hooks (`IDirect3D9::CreateDevice` in Direct3D's method table) does not always stay its own: in my test program Windows' compatibility layer wrote its own hook there again on every `Direct3DCreate9`, and CenterSpeed's own Direct3D start-up changes the order of these calls (the exact cause in the game is still to be confirmed by the log). The mod now checks the slot after every `Direct3DCreate9` of the game and every 50 ms until the device is there, and puts its hook in front again; should the device still go past, the mod takes it from the game's viewport after 60 frames and hooks it then. `tmvs.log` says who called `Direct3DCreate9` and `CreateDevice` and when (`hook: ...`).

## 1.4.3 (not released on its own, in 1.6.0)

Fixes for dirt, the car with TAA, water and maps where the effects stayed off, the mod works next to the VR mod TrackMania Forever OpenXR (TrackMania Nations/United), and it runs in TrackMania Nations ESWC.

**New**
- **TrackMania Nations ESWC** (only the unofficial 1.80 patch, `TmNationsESWC.exe` 0.1.7.9): the mod runs there as `d3d9.dll` with its menu, the look, photo mode and captures, the HUD left out of the effects. I hook the old engine's frame and camera functions, its view and projection, and its keyboard read (`Esc` in the menu stays out of the game). The car, map, replay and video features need more of the game than I found so far: the menu doesn't show them there. No water effect there (its Stadium has none, and without the game's materials grey road was taken for water); photo zoom finds the main camera's projection, which the old engine computes before the camera begins. Its log is `tmvs-eswc.log`. The setup installs into its folder too.
- **Works next to the VR mod** ([TrackMania Forever OpenXR](https://github.com/jiink/TrackManiaForeverOpenXR), with the ModLoader install; experimental): a VR build that hands its Direct3D device to this mod (offered to the VR mod in [a pull request](https://github.com/jiink/TrackManiaForeverOpenXR/pull/27); until it is merged, the build from [my fork](https://github.com/cheatoskar/TrackManiaForeverOpenXR-TMVS)) gets the menu (`F8`) in the headset and the hotkeys; before, the mod never saw the game's device under VR and stayed dead. The effects stay off by default, the VR image is left as it is. *Effects in VR* (in the VR section of the *Misc* page, which is called *Misc & VR* while the VR mod runs; off; takes effect after a restart) shades each eye as its own camera with its own history (experimental), with *Comfort* (no motion blur, depth of field, vignette, grain, flares or fringes in the headset), *Quality in VR* (Balanced by default: the effects run once per eye), *TAA in VR* and *Rain on the windshield* with its *Drop distance*. The hand-over is by [wial663](https://github.com/wial663).

**Fixed**
- VR: with *Game HDR* on the headset showed only black once the effects were on (jiink's test): the float target took the image away from the VR mod's eyes. *Game HDR* and *Render scale* now stay off while the VR mod draws the eyes.
- VR: with *Effects in VR* off the menu said "Depth buffer unavailable - restart the game with MSAA disabled": the mod gives the game its depth buffer back on purpose then.
- VR: the sky is found by its depth relative to the projection (a VR mod build that keeps some depth room before the far plane, against far objects vanishing for a frame, lost it otherwise). At a race's start the effects no longer switch size every other frame.
- VR: lamps and the Rain sky no longer flicker in the headset. Without *TAA in VR* the eyes are shaded without a history again (as in wial663's first hand-over); the left eye moves the clock, exposure, fog colour and rain on and the right eye shows the same, so both eyes see one picture. A head turn no longer smears the rain. Frames without eyes between frames with eyes (the race's start) are left as the game drew them instead of switching every effect's size back and forth. `tmvs.log` says every 10 s what was shaded in the headset (`vr: last 10 s: ...`).
- Opening the menu (`F8`) in the first 10 seconds after the game started could close the game (`LogCrash` in `Documents\TrackMania`; I first saw it with Competition Patch 1.5.3, it wasn't that). The version badge at the top and the menu's title draw the logo at two sizes, and making the second freed the first while it was still to be drawn. Each size now has its own.
- Dirt no longer mirrors walls and barriers after the replay editor. Back on the map (online too), the mod kept the old materials' classes for the new ones the game put at the same place in memory: half the dirt counted as "other", a dirt road as grass, and the dry track's reflection showed up on dirt in shadow. Each remembered material now carries its file and first texture and is looked at again when they change; lamps, neon, the minimap's colours and *Hide car* use the same check.
- Your car stays smooth while driving with TAA. TAA looked for the car's last frames where the road had been (the car moves with the camera), threw them away and showed the raw frame on the car: grainy, more so with *Sharpen*. It now takes them from the same place on screen. Standing still the car no longer trembles with TAA on.
- The image no longer shakes when the effects don't run. TAA moves each frame by a fraction of a pixel and takes it out again; when the effects stayed off (after an alt-tab during a replay) the game's own image kept being moved and shook. The move now waits for a shaded frame. When the effects are on but no frame is shaded for 2 seconds, `tmvs.log` says why (`scene: effects on, but no frame shaded ...`).
- The effects run on maps where `F7` changed nothing: the game's camera set no view of its own there (a TMUnlimiter map of mine), and the mod waited for one. The camera's matrices now come from the engine then (`scene: the main camera set no view of its own` in `tmvs.log`).
- Water splash: a car that sank no longer leaves foam and spray on the surface above it. The wake fades once the roof is under water.
- When no game device turns up (another mod creates or wraps it), `tmvs.log` now says so after 30 s and names the other mods in the game; before, the menu and the effects just didn't start, without a word.

## 1.4.2 (2026-10-25)

A new video export, resource packs, the Horror look with car headlights, clear water and splashes, a fix for overlapped blocks, photo mode in the MediaTracker, and the Misc page (TrackMania Nations/United); car spray, menu windows, the Horror look and car headlights also in TrackMania 2.

**New**
- **Photo mode in the replay editor's MediaTracker** (TrackMania Nations/United): the focus click lands where you click in the small 3D view (it was mapped to the whole screen), the screenshot of an F12 capture is of the view only, and clicks on the editor's panels stay the game's.
- Photo panel: with the effects off its look sliders are greyed (photo mode shows the game's own image then) with a *Turn on* button; Hide car switches the car's shadow off with the game's own item setters. The exposure, vignette and grain sliders make the preset *Custom* like the menu's (the replay editor's changing light put the preset's values back over them). Hide car also hides the car's shadow; Hide editor no longer waits for the game to call its interface switch.
- **Hide editor in photo mode** (*Hide editor*, off; TrackMania Nations/United): the replay editor's panels hidden with the game's own interface switch (its `Tab` key), the 3D view filling the screen.
- **A compact photo panel** (TrackMania Nations/United; exposure, aperture, zoom, vignette, grain, focus, hide car / HUD), `Ctrl+F6` hides it for a clean view.
- **Hide car in photo mode** (*Hide car*, off; TrackMania Nations/United): the cars (body, glass, lights) are left out of the picture and the photos.
- **Pages in windows**: every menu page (Shaders, Customize, Studio, Maps, Performance, Video, Resource packs, Settings, About) can be popped out into a window of its own with the symbol on its tab. Move, resize, minimize or close it (the page goes back to the tab bar), keep it on screen over the game when the menu is closed, set its opacity. Places and states are saved and come back after a restart (`[Windows]` in `settings.ini`). Also in the TrackMania 2 build.
- **Headlight range and beam** (*Headlight range*, 90 m; *Headlight beam*, 0.5; shown with *Car headlights*): how far the light reaches (it fades with distance, inverse square, and ends smoothly) and how strongly the cone shows in the air. The lamps sit a little closer to the car and the cone is wider (54 degrees); the glare on a lamp shrinks and fades with distance, so a car far away is a small point, not a searchlight. *Horror* has thicker haze (5).
- **Misc page** (TrackMania Nations/United): a **minimap in the replay editor and exported videos only**, never while you drive (TMX allows no minimap in the race) (the track's shape from the map's blocks and your car; with *Real look* the blocks as the game draws them, seen from above in their own colours, filling in as the camera sees them; *Auto zoom* follows the car, 150 m across standing still, 600 m at 500 km/h, never wider than the track, a small track shown whole, held at the finish and gliding back for the next run; the log says what the minimap costs; checkpoints and other special blocks look like plain road), **split times** at each checkpoint, time and speed, against the map's record from TMX (fetched by itself once per map and kept), the ghost you race against, your best run or a replay file, kept until you restart, with a sector clock, in a window of one height with five checkpoint rows that scroll, each sector after the finish against your best and the reference, and a **Session panel** (attempts, best / median / last with a graph, respawns, spread, your theoretical best from all your runs and replays of the map, kept per map, the best combined with the reference, the last run sector by sector), and **finish effects** (confetti, fireworks for a new best run). All off until switched on; the panels sit at the top right and move together; drag a panel away to detach it; everything scales with the game window; the panels are never in photos, the video export or captures. After the game starts a badge at the top centre shows the logo, the mod's version and the keys for the menu and the effects for 10 seconds.
- **Horror preset and car headlights** (*Car headlights*, 0; Horror sets 1): the Horror look is a black night with every lamp and neon strip off (floodlights, glows, spill and neon at 0, light intensity 0, the night darkens what the game baked at full), thick fog, and two spotlights from the front of your car as the only light: they light the road and walls ahead, show as beams in the fog and glare when the camera looks into them. No shadows from the headlights. Works with any preset through the setting.
- **Horror and car headlights in TrackMania 2** (*Car headlights*, *Headlight range*, *Headlight beam*): the two spotlights on the car the camera follows (read from the constants the game draws it with, as for the spray), lighting the game's own material colours, normals and shine, with beams in the haze and glare. Which way the car faces comes from its motion, until then from the chase camera. *Floodlights* there turns every light the game draws as light down or off (lamps, neon, screens); at 0 under a night sky, as in *Horror*, the lamps' light in the light maps and the moon go too, also on night maps.
- **Resource packs, Apply on the card**: the chosen card gets a small *Apply* button when the loaded map shows something else, so you don't scroll up to *Apply now*; the card says how it went. *None* shows the Realistic preset's picture (the game's own look).
- **Resource packs** (TrackMania Nations/United, a new menu page): your environment mods from `Skins\<Environment>\Mod` (DarkBlue, NEONglowSTICKS, ...) on every map you load, races, replays, online and the editor, whether or not the map has a mod. A card per pack with its load screen as picture; *Map's own* (default), *None*, or a pack per environment, optionally one per map mood (day, sunset, night), and *Also replace a map's own mod* (on). It takes effect at the next map load, or at once with *Apply now* (the engine's own path for a mod that finishes downloading during a race: every texture of the environment gets the new pack's file). The game's own mod mechanism does the swap (the one servers use to force mods), answered only while a map loads: the map's file, replays and ghosts keep the map's own mod, nothing goes to the server. `tmvs.log` says what each map used.
- **Clear water** (*Water clarity*, 0.5; Stadium pools, TMUF sea): the game's murky grey water becomes clear: depth guessed from the distance to the edge tints it from sandy shallows to blue-green deep, refracted bottom with caustics in sunlight, foam where it meets a wall or shore. The reflection stays. One pass of about 0.9 ms at 1440p in my previewer measurement with a pool on screen.
- **Clear water and water splash in TrackMania 2** (*Water clarity*, *Water splash*): the engine's murk under its water is thinner (deep water turns blue-green), the sun draws caustics on the bottom and foam forms where the bottom comes up to the surface, with the water's real depth; the game's surface and reflections stay. The car throws up the same splash, wake and drips as in TrackMania Nations/United. Nothing in the game's memory changes, no engine shader is replaced. Off by default (0) until tested in the game.
- **Water splash** (*Water splash*, 0.6; TrackMania Nations/United): the car the camera follows throws up a fountain of droplets, mist, spreading rings and foam that fades over a few seconds when it enters water (scaled by speed and angle), pushes a bow wave and a wake while it drives through, and drips when it comes out. Runs on the effects' clock, so it is in exported videos. The log says `water: splash at 23 m/s, 40 deg entry`. The droplet, foam and ripple pictures can be replaced from `TMVS/textures/water`.
- **The mod renders the video's frames itself** (*Blend samples in HDR*, on; on the Video page the dropdown *Dynamic range*: *SDR (classic)*, *SDR (HDR blend)*, *HDR10*). Every supersample and every motion blur sub-frame of *Shoot video*'s high quality is lit and summed in float; bloom, exposure and the grade then run once on the average, and the frame goes to the encoder in 10 bits or with a fine dither from the float image. Bright lights streak like on a real camera instead of a grey smear, skies and fog don't band, and the effects cost once a frame instead of once a sample. Each frame is handed over when the game writes one, so the video keeps the game's frame count and its sound stays in sync. With the effects off the game's own image goes in, as before.
- **One quality slider** (*Video quality*, 80), calibrated with VMAF on a grainy 1440p60 replay: 80 is about 96 (hard to tell from the source), 92 about 98 (for editing), 62 small. With an NVIDIA card a constant quality (80: about 61 Mbit/s at 1440p60 on that replay), with other cards an average bitrate with room for peaks (80: 70 Mbit/s at 1440p60; the old export's 44 scored 91), with ffmpeg its constant quality. *Video bitrate* still sets a fixed average.
- **NVIDIA cards encode through NVENC directly** (driver R570 or newer), not through Windows' NVENC wrapper, which takes no B-frames, no adaptive quantisation and no lookahead and spent its bits poorly: at the same 75 Mbit/s the new path scores VMAF 98.0 where x264 medium scores 97.1 and the old path needed 82 Mbit/s for 97.8, at 110 and more frames a second. HEVC 10-bit with HDR10 metadata. Older drivers, AMD and Intel use Windows' encoders as before; the log says which ran.
- **A Video page in the menu** with presets for what the video is for (*YouTube*, *Best*, *Editing*, *Small*, *Discord*, *HDR10*) and its look (*Replay*, *Cinema*), and the recommended settings for the game's own dialog (*High quality* and its samples live there).
- The video is named after the next free number (`Video03.mp4`, not `Video02_5.mp4`), and the screen shows where it went: the game's own message still names its empty `.avi`.
- **HDR10 video** (*HDR10 video*, with HEVC or AV1 in 10 bits, preset *HDR10*): the tone curve runs on above white up to *HDR peak* (1000 nits), the frame goes out as PQ in BT.2020 with HDR10 metadata. Lamps, the sun and glows stay brighter than white on an HDR screen; up to white it is the same picture as the SDR video.
- **10-bit HEVC and AV1** (*10-bit video*), **AV1** as a format (graphics cards with an AV1 encoder; else it falls back to HEVC, then H.264).
- **ffmpeg as encoder** (*Video encoder* → *ffmpeg*): x264, x265 or SVT-AV1 through your own `ffmpeg.exe` (the mod brings none), the better choice with AMD or Intel cards (on NVIDIA x264 medium scored a little below the card at the same rate); *ffmpeg preset* picks the preset. Without ffmpeg the graphics card encodes.
- **Shutter** for the game's motion blur (*Shutter*, 360): 180 gives the film look and skips the mod's work on the other half of the sub-frames.
- **Lens depth of field** (*Lens depth of field*): with 16 or more samples per frame the camera moves over a lens between them and the sum blurs like a real lens: true bokeh, no halos at edges.
- **Film grain in the video** (*Video grain*, 0.5 of the look's grain: grain costs the encoder much of its bits) and a **crop** to 2:1 or 2.39:1 (*Video crop*) (cropped, the file holds only the picture).
- With the mod's own frames the game no longer reads every video frame back from the graphics card and converts it on the CPU (its pixels went nowhere).
- The encoder runs on its own thread: the game no longer waits for it, nor for the colour conversion, which the graphics card does now.
- **Car spray from the real tyres** (*Car spray*): the water comes from all four tyres of the car the game draws (the rear ones throw most), along the car's own axes and at its own speed, so a car sliding sideways sprays from its tyres in the way it slides, not from the middle of the screen. In races the player's car, in the replay editor and the video export the car its cameras show.
- **Car spray in TrackMania 2** (*Car spray*): from all four tyres of the car the camera follows (racing, spectating, replays), along its own axes and at its own speed, as in TrackMania Nations/United; the car is read from the constants the game draws it with (nothing in the game's memory), its wheels from its bones where they lie like wheels. Without that car the rear tyres of the car below the screen's centre throw it.
- Rain splashes on the ground reach about 110 m ahead and fade out softly, in both games: they ended in a hard line about 25 m ahead.
- The mod's frames are read back from the graphics card a frame later instead of at once, so the game no longer waits for the GPU to finish each frame and the GPU no longer idles while the game prepares the next one: in my previewer test at 1440p with 2 × 2 samples 25 ms a frame instead of 41 (1 sample: 12 instead of 20).
- With NVIDIA's encoder the video stream is written to disk on a thread of its own (up to 64 MB wait in memory): a slow write no longer holds up the encoder or the game.
- **Overlapping blocks: last placed on top** (*Overlapping blocks: last placed on top*, on; TMUnlimiter maps): where two blocks overlap at the same height, the one placed last is shown instead of flickering stripes of both. The mod pulls it a few steps of the depth buffer toward the camera.

**Good to know**
- **The export's sound is the game's own sound.** After the frames the game plays the clip once more in real time and records it, until now from Windows' default recording device (a microphone gave the room's sound, no recording device gave silence). The mod hands it the game's own output instead (Windows 10 2004 and newer; older Windows: everything the PC plays), whatever recording devices there are. The mod's rain is in it too (also with the game in the background), and its thunder comes after the flashes you see in the video. The sound starts with the video's first frame, also for a clip that doesn't start at 0, and the game's sound output delay is measured at the export's start (a 50 ms tone at 17-19 kHz, -54 dB; skipped when the game mixes below 42.5 kHz) and taken out.
- The sound needs the sound button in the *Shoot video* dialog: it is off by default, and without it the game makes no sound pass at all (the log says so).
- The game's clock for the motion blur sub-frames runs in whole milliseconds: at 60 fps more than 4 × 4 samples share moments (still better edges and lens blur, no finer motion blur); at 30 fps 5 × 5.

## 1.4.1 (2026-10-18)

The first release for TrackMania 2 (ManiaPlanet 4) as well, with a new menu and the game's own light. It follows 1.4.0-preview (2026-10-12) and its release candidates (there is no plain 1.4.0); this list covers everything since 1.3.0.

**New**
- **TrackMania 2 (ManiaPlanet 4)** support (see the end of this list). One zip and one setup for both games.
- **New `F8` menu:** every preset as a card with a picture, a line about it and its GPU load. Point at one and the game shows it, click to use it, right click to use it on day, sunset or night maps. Pages *Shaders*, *Customize* (the everyday settings), *Studio* (every setting), *Maps*, *Performance*, *Settings* and *About*. Short labels with the details in tooltips, the mod's icon in the header, sized for the screen. Your own presets get a picture of the game when you save them.
- Menu: Studio's settings sorted into clearer groups (*Image* split into *Image quality* and *Game integration*, the latter last; *Haze and light shafts* out of *Sky*), the main sliders first in each group; *Customize* gets a *Colour* panel and the same order as Studio; every setting has a tooltip.
- **Share a look as text:** *Copy share code* / *Paste share code* on the *Shaders* page put a look on the clipboard as one line (`TMVS1:...`) for a chat. The same code works in TrackMania Nations/United and TrackMania 2.
- **Hotkeys can be changed** (*Settings* page, *Hotkeys*). *Reload shaders* is now `Ctrl+F9`, so the mod works next to the 100% TMX + Bingo mod: the menu under the pointer gets the mouse.
- **Photo mode** (`F6`, on by itself with the free camera): no HUD, full quality, effects reach three times as far. `F12` saves a photo without the HUD, `Shift+F12` a hi-res photo; middle click sets the focus, `Shift`+wheel zooms. Works with the effects switched off too.
- **Compare split** (`Shift+F6`): the game's image or any preset on the other side of a line, on the same frame and in photos, with both names at the line.
- **Light from the game itself:** *Game HDR* gives the mod the game's image with light brighter than white, and *Game light sources* makes lamps, floodlights, start lights and neon borders glow as the game draws them instead of guessing lamps from bright pixels: no more glowing grass, banners or car paint at night. *Neon strip glow*, *Floodlights*, *Lamp glare* and *Lamp haze glow* tune them.
- **Real night under night skies** (*Real night*): with a night sky or the black hole over a day or sunset map, the game lights the map at midnight itself (its moon, no baked sun). The map, its replays and validation stay as they are. *Game moonlight* lets the game's moon shine from the black hole, or turns it off.
- **Long mesh shadows:** long shadows from the game's own meshes, from the sun or the black hole, without popping; with *Fence shadows* fences and grids cast their lattice.
- **Render scale with AMD FSR 1** (*Image quality*, off by default): the game and the effects at a fraction of the screen's resolution, scaled up before the HUD, which stays sharp. At 0.67 the effects cost about half.
- **MP4 video export:** *Shoot video* in the replay editor writes an MP4 (H.264 or HEVC, sound as AAC), encoded by the graphics card, no codec dialog. The effects run on the video's own clock at full quality, also with the export's supersampling.
- **Colour looks from `.cube` files** (*Studio*, *Colour look (LUT)*) on top of every preset.
- **Focus on the car:** *Focus on* → *Car* keeps your car sharp in replays and photo mode.
- **Neon trail** from the car's real position in the game: no flicker at speed, no gaps, it lies along banked roads, walls and loops and keeps going through the map's clips. *Earlier runs kept* shows the last runs, dimmer.
- **Rain and snow stay outside:** nothing falls under roofs, bridges and in buildings, and the lens dries off under a wide roof.
- **Update check:** the menu says when a new release is out (nothing is downloaded; it can be switched off).
- **ModLoader update server:** with one line in the ModLoader's `config.yaml` the ModLoader installs the mod and every new version itself ([install](docs/install.md#with-the-modloaders-update-server)). The *About* page tells ModLoader users about it.
- The snowstorm's wind is a real recording.
- New settings *Haze distance*, *Highlight roll-off*, *Floodlit surfaces* and *Game sunset clouds*.
- Experimental, off: *Game normals* (the game's own shaders hand the mod their normals). *Night on game light* (their light) is not in the menu: `GameLight=1` in `settings.ini`.
- `tmvs.log` writes a performance line every 2000 frames ([performance](docs/performance.md)).
- **SMAA** edge smoothing (*Image quality*, *SMAA instead of FXAA*, on in every preset but *Performance*): smoother long edges and sharper textures than FXAA for about 0.2 ms more at 1440p. Older `settings.ini` and preset files keep FXAA.

**Changed defaults**
- On: *Game HDR*, *Game light sources*, *Clean highlights*, *Long mesh shadows*, *Fence shadows*, *Gap-free long shadows*, *Clean water*, *Replay menu shading*, *Real night*, *Game moonlight* from the black hole, *Turn off game FX* (the game's own bloom and colour filter, from the next map on), temporal AA (not in *Performance*) with *TAA jitter*, MP4 for the video export and *Best export quality*.
- *Lamp glare* 0.7 and *Lamp haze glow* 1. The night presets (Neon, Horizon, Aurora): neon borders glow at 3, the dry track has a sheen instead of a mirror. Neon's bounce light 1, Horizon's bloom 0.15, more neon light spill on Vibrant, Realistic, Competition and Performance. Snowstorm: no snow on the ground, thicker haze.
- Horizon: sky rotation 0, planet direction 20°, *Night darkening* 0.5 (was automatic). The *Ring world* sky darkens the night by 0.5; its *On the rings* view places the planet and the black hole for that view (black hole size 4.5 at 25° height, planet size 1.15 at 20° and -4°, sky rotation 150).
- *Sharpening* 0.8 (was 0.35; Competition 0.8, was 0.5). Share codes made with an earlier version keep their sharpening.
- *Picked preset applies to all maps of this type* is off: a preset you pick holds on every map until you choose presets per map type again on the *Maps* page.

**Fixed**
- *Real night* (and every look with *Game HDR*): the replay after a race is lit like the race. Its 3D view sits between the replay menu's bars, and the mod shaded that part of the screen from the game's 8-bit image instead of its light: A01's replay came out golden, the race at night. The MediaTracker editor's view gets the same.
- Neon border glow (*Game light sources*, *Neon strip glow*): which pixels glow is now decided by the game's material (the road borders' and curbs' textures), not by their colour. Blue floors outside the stadium, lane paint and the blue letters of the start banner no longer glow from far away or at some angles, and the dark bars and spots on wide blue curbs are gone; the strips glow as before. Where the mod can't read the materials, each pixel's colour decides as before.
- Neon border glow on wide blue curbs: the stretch just in front of the car glowed in patches with darker spots between them. The game's own sheen makes the curb paler there, and the worn spots in its texture fell out of the glow. The curb now glows evenly up to the car; thin strips are unchanged.
- Works together with the speedometer mod CenterSpeed: with both installed the effects never started and `F7`/`F8` did nothing (the game's Direct3D method table was rewritten under the mod's hooks). The mod now hooks the methods' code itself (inline, like CenterSpeed does), chained with CenterSpeed's hooks in either order. While *Game HDR* draws the game into the mod's own target, another mod asking which target is bound is told the game's, so CenterSpeed still finds the car. With CenterSpeed loaded the mod's menu opens with `F5`, since CenterSpeed uses `F8`.
- Night maps (*Border glow*, Quality 2): the blue glow under far neon strips no longer pulses while the camera barely moves. The game draws a strip 1-2 pixels high with whole rows coming and going from frame to frame; its glow is now averaged over a few frames (only while the view moves slowly, with no trail behind the car).
- The sun is a soft glow that blooms, as the game draws it, instead of a flat disc with an edge, on the game's sky (day presets) and the clear sky (Golden Hour); *Sun glow* now changes it on the clear sky too.
- *TAA jitter*: the image no longer trembles with the camera standing still (edges, thin masts, light rows, stars, rain and snow); edges stay smooth. The compare split (`Shift+F6`) shows its other side without the jitter.
- *Reflections*: the grass no longer mirrors the stadium like a lake in a low sun (A01 at sunset): the game's grass material is never glossy, whatever colour the light gives it.
- Day maps: the road keeps the game's concrete texture (stains, tyre marks, cracks). Taming the sun glare darkened the bright concrete more than its marks, so the road came out flat grey; it now goes by the brightness around each pixel, and the road is as bright as before. *Clean highlights* off gives the old look.
- Night maps: floodlit white comes out even instead of in frost-like patches; your car no longer counts as a lamp.
- *Game HDR*: no huge white blobs over the sky on some day maps (B13) after a while on the map.
- Water: a clear mirror instead of blotches of the ramps over it, the sky you picked in the reflection, the United Island sea gets waves; roads at Rally's sea level are no longer water.
- Water: clear water now stays clear from far away (it faded back to the game's grey beyond 230 to 350 m, e.g. looking down at a pool from high up): far out the depth is the deep average and the bottom's detail gives way to its average colour, with no line where it changes. The mirror images of stands and banners hold together: the ripples moved the half-res reflection by their full slope, which tore it into strips (now a quarter), and thin masts and banner rims fell between the steps of the far trace (the hit window now covers a step's own depth change).
- Water: no more pale streaks and wavy bands over clear water at medium distance (looking down at a pool from 25 m up, 20 to 150 m away). The test that a pixel lies on the water's plane was too tight for the depth's steps: rows of pixels failed it by a few centimetres and showed the game's grey water through (the materials already tell it is water, so the test now only keeps out the edge, with room for a pixel). The waves also fade out where they are under 3 pixels long (they used to alias), the bottom's sand fades its finest octaves, and the refraction fades with the pixel size.
- Water: the stands, floodlight masts, gates and ramps across a pool are mirrored in it (*Far water reflections*). The reflection used to end 40 to 120 m out and showed the plain sky where they stood.
- Stadium dirt (dirt roads, dirt platforms) is never water any more: on maps without water, ruts and dirt blocks at the water blocks' height got the water shader (blue ripples and a mirror). With the game's materials (*Game materials*) water now only comes from the game's water surface itself.
- Smooth dirt no longer mirrors the walls like wet glass when it lies in shadow: the dry track's reflection (*Reflections*) now knows dirt by the game's material instead of by its brown colour, which shade turned grey.
- Water with *TAA* and *TAA jitter*: the water and what it mirrors no longer tremble. Its reflection's sample pattern changed every frame, and on water TAA kept half of each new frame: the edges of the mirror images and the pool's far rim lit and went out from frame to frame. The pattern now stays put on the water, and with the camera (nearly) still TAA keeps more of the history there; driving, it is as before.
- Long shadows: no bright boxes around the car under a low light, smooth edges, no grain without TAA.
- TAA no longer leaves see-through copies behind the car; the car's bounce light no longer trails behind it.
- Neon light spill: the blue light on a wall next to a far-away neon strip no longer flickers as you drive towards it (TrackMania Nations/United, *Effect quality* high): the strips are now found pixel by pixel.
- *Neon strip glow*: the glow of far-away neon strips (and the blue light it blooms onto the wall between them) no longer pulses as you drive towards them (*Game light sources*, *Effect quality* high): a strip the game blends over two rows of pixels now counts by how much of it each row holds. About 0.25 ms more at 1440p.
- Snow: cars keep their paint with every camera, the car on the start podium no longer turns white.
- Replay menu: no leftover strips under its bars; *Replay menu shading* on mirrors the replay there, off makes them black (the mirror can look like the road reflecting the menu; it used to show leftovers when off). In the replay viewer the menu shows properly and its keys react at once.
- No hang when the effects start, after alt-tab or when the compare split shows a preset; after alt-tab the effects are back sooner.
- Big maps: *Long mesh shadows* cost about 0.5 ms of CPU a frame instead of up to 11 ms.
- Auto quality measures what each effect costs on your GPU and turns off just enough of them, keeps the light shafts, the neon light and the long shadows (cut, a stand's shadow on the road stayed light in play but was dark in photo mode), decides nothing in the first 20 s after a map start, a loading screen, alt-tab or photo mode (a map's first seconds no longer turn effects off for the whole session), and no longer switches effects off and on in a loop.
- Real night follows the look during a map (from a night to a day look and back).
- Video export with supersampling: every sample gets the effects.
- Photo mode: depth of field blurs the lamps of night maps too.
- Author's Shader: leaving the map brings your own look back at once.
- Text fields in the menu take typing.
- *Sharpening* is greyed out while *Render scale (FSR)* is below 1.00: FSR's own sharpening (*FSR sharpening*) does the job then, so the slider looked active but did nothing.
- Saving the settings (a moment after a change in the menu, and when a map switches the look) no longer stalls the game for 0.1 to 1.3 s: `settings.ini` is written in one go instead of once per setting, and never left half written.
- F12 frame capture: the game no longer freezes for half a second (on a busy disk for seconds) while the files are written; they are written in the background.

**TrackMania 2 (ManiaPlanet 4)**
- The mod as a 64-bit `d3d11.dll` for ManiaPlanet's Direct3D 11 renderer, with the same `F8` menu, presets and settings ([maniaplanet/README.md](maniaplanet/README.md)). Tested in the game on Stadium. `F5` switches the effects (`F7` is ManiaPlanet's friends list).
- Skies with real night, ambient occlusion, contact shadows, bounce light and neon light from the engine's normals, haze, light shafts and volumetric light through the engine's shadow maps, weather with sound, depth of field, motion blur and TAA with the engine's motion vectors, photo mode with the compare split (also against a preset), the neon trail from the car's position in the engine, Author's Shaders.
- *Soft sun shadows* (on, 1°): sharp where a thing touches the ground, softer the farther they fall. The mod draws the engine's sun shadow pass with its own shader; nothing in the game's memory changes, but whether ManiaPlanet's anti-cheat minds is not known. About 1 ms at 1440p; 0 turns it off.
- *Game light sources* (on, `EngineLightDraws` in `maniaplanet.ini`): lamps, light strips, screens, halos and the car's lights glow as the engine draws them; grass no longer glows.
- *Game moonlight* does what it says in TrackMania 2 (its *Game's* and *Black hole* were the same there): *Game's* keeps the moon, *Black hole* lets the black hole light night maps under it instead of the game's moon (in the mod's shaders only; its brightness, *Black hole light*, in the *ManiaPlanet* panel), *Off* takes the moon's light out. *Black hole* by default, as in TrackMania Nations/United.
- Night maps are recognised by the engine's time of day. Auto quality works as in TrackMania Nations/United and can also turn off the volumetric light.
- Neon light spill is smoothed over a few frames, as in TMNF: the coloured light a neon strip throws on a wall next to it no longer flickers when the car or the camera moves. A still image comes out as before.
- Neon trail: a frame hitch while driving fast no longer breaks the line as if the car had respawned.
- Photo mode's compare split with a preset: the preset's side shows your neon trail too, and comparing with one of your own presets no longer reads its file every frame.
- *Focus on* (`DofAutofocus`, *Cinematic* panel): *Car* keeps your car sharp while the camera moves around it, as in TMNF (the depth of field runs in photo mode in TrackMania 2).
- The preset gallery shows TrackMania 2 pictures (the Stadium start by day, rendered from a capture) instead of the TMNF ones.
- Tooltips say what *Real night*, *Game moonlight* and *Cinematic in replays only* do in TrackMania 2; *Turn off game FX*, which changed nothing there, is no longer shown.
- *Game light sources*: the engine's light draws are drawn again into the mod's light buffer with a depth test that lets their own depth through and writes nothing, so a light drawn with a strict depth test keeps its glow and stencil counts stay the game's (ManiaPlanet's own light draws in capture 034 were not affected).
- *Set as Author's Shader* in the map editor also checks that the editor is the map editor (its class: Free, Puzzle or Simple) before it writes the map's comments; with the MediaTracker or another editor open nothing is written.
- Photo mode's compare split: the list at the line (bottom of the screen) switches the other side between the game's image and any preset without the menu, as in TrackMania Nations/United; never in the photos.
- Neon trail: *Earlier runs kept* (`TrailKeepRuns`) works in TrackMania 2 too: after a restart (the car back at the run's start) the last runs stay, dimmer, as in TrackMania Nations/United; a new map clears them.
- Neon light spill: the light on a wall next to a far-away neon strip no longer pulses as you drive towards it (*Effect quality* high): the strips are now found pixel by pixel, as in TrackMania Nations/United. About 0.15 ms more at 1440p.
- `tmvs-mp.log` gets a *perf* line every 2000 frames in a race: FPS, the shaders' GPU time and their most expensive passes.
- *Best export quality* (on) for the replay editor's *Shoot video* (ManiaPlanet writes the WebM itself): while the game reads its frames back for the video, slower than real time (a recorder such as OBS's memory capture is left alone), the effects run on the video's clock (`VideoFps` in `maniaplanet.ini`, 30 by default: set it to the video's frame rate) at full quality, with depth of field and motion blur as in a replay. Seen from the graphics side only; not yet tested in the game.

## 1.3.0

**Snow**
- Falling snow (`Snow`, 2 = blizzard): flakes of different sizes that streak past the camera and drift with the wind, blurred close to the lens. Flakes also land on the lens (with *Drops and flakes on the lens*). A snow veil far away, blizzard haze.
- Snow on the ground (`SnowCover`): on grass and everything that faces up. Below full cover the wind heaps it into piles and drifts with bare ground between them (0.5 is about half the ground). It has relief, sparkles in the sun, keeps the game's shadows, stays thin on painted surfaces, gathers as streaky crusts on walls facing the wind, and stays off the water.
- Your car keeps its paint: it is found in the depth buffer, and the road around it keeps its snow.
- Powder snow thrown up behind the car (`Spray`).
- Snow storm wind: a synthesised wind sound that grows with the snowfall and the wind.
- New preset **Snowstorm**.

**Author's Shader**
- A look stored in a map's comments. Map authors set it from the menu (*Advanced → Author's Shader → Set as Author's Shader*) into the map open in the editor and save the map. Everyone with the mod gets that look on that map; on the next map your own look is back, and `settings.ini` is never touched.
- Packed into a short code (about 2 bytes per changed setting), so it fits next to the author's own text. *Copy code* puts it on the clipboard; a readable `[TMVS] Preset=Snowstorm Snow=1.5` line typed by hand works too.
- *Load Author's Shaders* switches it off. The comments are read from the map in memory, so campaign and online maps work too.

**Sky**
- The black hole lights the space skies: light shafts, shadows, lens flare and glow come from it instead of the sun.
- Black hole direction and height (both space skies), the planet's position in the black hole sky; size 0 turns the black hole or the planet off.
- Ring World: seamless planets, sharper rings, planet size in every view, a *None* planet.
- Clouds move with the wind; aurora movement speed (`AuroraSpeed`).

**Presets**
- Presets tuned. *Rainy Day* is now **Rainy** (old settings keep working). **Horizon** uses the black hole sky.
- Switching presets glides over about a second instead of jumping.

**Menu**
- Search box in the advanced view: finds any setting across all sections.
- A reset arrow next to every setting you changed: back to the preset's value.
- Coloured section headers.

**Light and surfaces**
- Long-range shadows: animated, even noise instead of a fixed pattern (it blurred into blotches that slid with the camera), and more margin under a low sun or moon.
- Reflection blur (`ReflectionBlur`): the dry track becomes a glossy sheen instead of a mirror.
- Lens flare only from distant lights. Neon light spill without blocky edges. Grass detail with tufts (off by default). Haze up to 6.
- TAA is off by default.

**Fixes**
- Water: no more stripes on pools and no "box" around the car where the water looked different from further away. Positions rebuilt from the depth were off by half a pixel (Direct3D 9 draws pixel centres there), which tilted every view ray: flat ground sank by up to 35 cm at 400 m, and far water fell out of the water mask. The water level is 8.00 m (it was measured as 7.94 with the tilted rays), the depth clean-up no longer lifts flat ground near the camera, reflections no longer hit the water itself, and waves fade their small ripples with distance instead of flickering into stripes.
- Water is at full strength (`WaterSurfaces` 1) in every preset.
- Shadows no longer pop up for a frame near walls and buildings: every ~40 m the long-shadow map moves with the car, and for one frame the shadows read it at the old place.
- Snowstorm: the fog no longer comes and goes between walls and inside buildings. Its colour comes from the sky on screen, which jumped when only a few sky pixels showed; it is now eased over time.
- Snow: no more black rectangles in the snow around the car (next to pools, on grass edges, in banked turns or with replay cameras).
- The mod no longer switches itself off on many GPUs (for example NVIDIA): two shaders had grown past the 4096 instructions those drivers accept ("shader creation failed" in the log). The build now checks every shader against that limit, and the log names the failing shader and the driver's limit.
- Other mods that create their own Direct3D device (for example Twinkie) no longer take the mod's hooks away from the game.
- Frame captures (`F12`) on maps with water saved an empty depth buffer. Captures never overwrite earlier ones.

**Known issues**
- Snow is work in progress: the snow on the ground doesn't follow the game's textures and surfaces well yet. On the start podium the car can turn white, and driving down from it can leave a rectangle in the snow.

## 1.2.1

- Storm: the dry track also reflects (1.3), so the wet road and the stadium mirror more clearly.
- Simple menu: the Sky section and the Sky choice inside it no longer share an ID (ImGui showed a conflict warning).
- Log: when the game fails to create a texture or buffer, `tmvs.log` says so, with the error (process address space or video memory) and the memory left. The free memory is also logged at every map load and device reset. TmForever.exe is 32-bit and has 2 GB of address space; when that runs out, the game draws its surfaces untextured (white).

## 1.2.0

**Game support**
- Setup: every TrackMania found (Nations and United Forever) gets its own install button, next to the ModLoader and "another game folder".
- TrackMania United Forever: its TmForever.exe is a different build than Nations Forever's, and the engine hooks only knew Nations. Both builds now have their own address table and the mod picks the one that matches. In United, the map's environment is read at load: the Stadium water heights only apply on Stadium maps, the island, bay and coast seas come from the game.
- The replay camera hook (UpdateCams) also works when the game is loaded at another base address (it never did with the ModLoader).

**Presets**
- New **Realistic** (replaces Cinematic, which looked almost like Vibrant): TrackMania's own colours and sky, no extra saturation or colour grading; only the light is new (shadows, ambient occlusion, bounce light, a little haze in the colour of the game's sun).
- Shorter names: Neon Night is now **Neon**, Event Horizon **Horizon**, Thunderstorm **Storm**. Saved settings with the old names keep working (Cinematic becomes Realistic).
- Night presets (Neon, Horizon, Aurora) show every star (3). Horizon turns the sky so Saturn and the black hole (up close, size 6) are in view from the start screen.

**Menu**
- The simple menu's sections (Sky, Look, Weather, Performance) and the preset-per-mood choice start collapsed; what you open stays open.

**Lighting**
- Volumetric light: sun shafts with real shadows in the haze, traced through the long-range height map, also with the sun off screen (~0.3 ms).
- Bounce light: one-bounce screen-space global illumination at quarter resolution (~0.25 ms).

**Weather and water**
- Lightning bolts in the sky with branches, near where you look; thunder follows after a delay that matches the distance.
- Rain and thunder sound from real CC0 recordings (freesound.org): a seamless rain loop that follows the rain amount, ten thunders in three distance groups (never the same one twice in a row, pitch, loudness and dullness vary per strike, panned to the side of the flash). Volume up to 2, default 0.45. The log shows the output device and level.
- Rain on every surface: streams running down steep wet surfaces, splash rings on the car and barrier tops.
- Rain drops on the lens: clear drops that bend the image, small ones that dry off, big ones that run down. On/off in the simple menu.
- Spray behind the car on wet roads: its own setting, off by default (0.25 in Storm). It only flies while the tyres touch the road (checked in the depth buffer beside the rear tyres, so slopes keep it and jumps stop it) and varies in gusts per tyre.
- Water: found by height instead of colour (water blocks always sit at 7.94 m; the sea level comes from the map load), so pools and rivers (and the TMUF sea) get waves, refraction and reflections and nothing else does. On by default.

**Neon trail**
- A glowing light trail behind the car (advanced menu, off by default): two lines from the rear tyres or one from the middle, colour, width, whole run or fading. Recorded on the GPU (the car is found in the depth buffer, 30 points a second, 4.5 minutes); a restart clears it, a respawn starts a new line. Not recorded in replays.

**Camera**
- Jittered TAA: the game's projection gets a sub-pixel offset each frame, TAA supersamples the edges.
- Motion blur and depth of field only in replays, intros and the video export (detected from the game), not while driving.

**Performance**
- Sky shader split per sky mode; the aurora's curtains render at half resolution with FSR 1 EASU upscaling (aurora sky about 3x cheaper).

**Fixes**
- Aurora: no moiré (grid and ring patterns) near the horizon; the curtains soften where they get smaller than a pixel.
- Advanced menu: Lighting and Sky had a second, duplicate section.
- TAA: 3x3 neighbourhood and a looser history clamp while the image stands still. The sub-pixel jitter is off by default (fine grates shimmered with it).
- Bounce light (GI) has its own history: no more blotches on the road, also with TAA off.
- Long-range shadows: the player's car no longer goes into the height map (it left blotchy shadows behind and below the car). The map also starts over on a restart or respawn: the respawn camera saw the car from outside the excluded area.
- Reflections on wet and polished tracks are softly blurred instead of speckled.

**Reflections**
- *Track reflections (dry)* goes up to 2: above 1 the dry track is polished, checkpoints and objects mirror clearly. Also in the simple menu.
- Night presets (Neon, Horizon, Aurora) mirror at 1.3; auto quality steps back to 1 first when the frame rate drops.

**Tools**
- Previewer: `--time`, `--water`, `--drive` (moving camera, for the trail), `--sound out.wav` (the rain and thunder sound as a file), `--play seconds` (plays it live), `--decode in.mp3 out.wav`.

**License**
- MIT.

## 1.1.0

**Lighting**
- Long-range shadows: a height map of the track builds up while you drive, so a low sun throws long shadows, even from objects off screen.
- Neon light: the coloured borders and signs light up the road and walls around them, far down the track too.
- Stronger shadows and light shafts in the day presets; the sun disc no longer floods the screen.

**Weather and surfaces**
- Rain as real particles: drops that streak with the camera's motion, splashes on the track, ripples in puddles. A downpour goes up to rain 2.
- Wet roads and puddles with screen-space reflections of the scenery and the lights.
- Thunderstorms with lightning that lights up the clouds and the track.
- Grass patches, mowing stripes and blades close to the camera.
- Water surfaces for TMUF (experimental).

**Sky**
- Volumetric clouds.
- Ring World sky: Saturn, Jupiter, an ice giant or an exotic planet, seen from far away, from next to the rings or right above them.
- The black hole is a light source now: white-hot disk, sharp photon ring, a wide halo and warm light on the stadium.
- Brighter stars and Milky Way, shooting stars; space skies continue below the horizon.
- Night skies on day maps: the game's baked-in sun (lit sides, glare on roofs, roads and screens) is taken out.

**Camera**
- Temporal anti-aliasing.
- Motion blur and depth of field for replays and the video export.
- Replay camera blends: both cameras of a blend get the shaders.

**Menu and performance**
- New `F8` menu: *Simple* for the everyday settings, *Advanced* for everything. Settings that do nothing with your current sky are hidden.
- Auto quality: holds a target frame rate by turning effects down and back up. It never changes your settings.
- The *Performance* panel shows what each effect costs on your GPU, live.
- Presets per map mood can be picked in the simple menu (defaults: Vibrant for day, Golden Hour for sunset, Event Horizon for night).
- Your own tweaks survive a map change.

**Presets**
- New: Rainy Day, Thunderstorm, Replay Cinema.
- Event Horizon now uses the Ring World sky; Neon Night is brighter with more neon.
- Removed: Balanced. Ring World is now a sky you can use with any preset.

## 1.0.0-beta.1

First public beta. This is a complete rewrite of the earlier colour-filter prototype as a real lighting pipeline.

- Engine-level injection before the HUD, readable scene depth (INTZ), camera and sun taken from the game
- Ambient occlusion, screen-space sun shadows, sun/sky relighting, light shafts, height fog
- HDR reconstruction of light sources, bloom, auto exposure, filmic tone mapping, FXAA, CAS sharpening
- Custom skies: clear sky with clouds, starry night, ray-traced black hole with ringed planet, aurora
- 10 presets, plus your own named presets
- Automatic preset per map mood (day / sunset / night)
- Every setting is saved automatically
- Effects also apply in replays and video export
- Setup.exe: install for the TrackMania ModLoader or straight into the game folder (d3d9.dll, no ModLoader needed), update, uninstall
