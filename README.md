# TM Vibrant Shaders

**Real-time lighting, weather and skies for TrackMania Nations Forever, United Forever, TrackMania 2 (ManiaPlanet), and experimentally Nations ESWC, Sunrise and Original.**

[![Latest release](https://img.shields.io/github/v/release/cheatoskar/TM-Vibrant-Shaders?label=download)](https://github.com/cheatoskar/TM-Vibrant-Shaders/releases/latest)
[![Build](https://github.com/cheatoskar/TM-Vibrant-Shaders/actions/workflows/build.yml/badge.svg)](https://github.com/cheatoskar/TM-Vibrant-Shaders/actions/workflows/build.yml)
![Game](https://img.shields.io/badge/game-TMNF%20%7C%20TMUF%20%7C%20TM2%20%7C%20ESWC%20%7C%20Sunrise%20%7C%20Original-orange)
![Platform](https://img.shields.io/badge/platform-Windows%2010%20%7C%2011-blue)
[![License](https://img.shields.io/badge/license-MIT-green)](LICENSE)

![Horizon: the black hole lights the stadium through the haze](docs/images/black-hole-loop.jpg)

![Storm: rain on a wet Stadium track, the checkpoint mirrored in the road](docs/images/storm-checkpoint.jpg)

![Realistic: the start line in the late sun, with haze and soft shadows](docs/images/realistic-start.jpg)

A mod for Direct3D 9 (TrackMania Nations / United Forever, Nations ESWC, Sunrise and Original) and Direct3D 11 (TrackMania 2, ManiaPlanet 4) that lights the game again: shadows, ambient occlusion, light shafts, bounce light, glowing neon, rain with sound and lightning, snow, wet roads with reflections, water, volumetric clouds and new skies. It draws inside the game's renderer, before the HUD, so the interface stays sharp. It works while driving, in replays and in the video export.

**[Download the latest release](https://github.com/cheatoskar/TM-Vibrant-Shaders/releases/latest)** · [Install](#install) · [Features](#features) · [Presets](#presets) · [Share a look](#your-own-presets-and-sharing-them) · [Author's Shader](#authors-shader) · [Controls](#controls) · [Known issues](#known-issues) · [Documentation](#documentation) · [TM Horizon family](#tm-horizon-family)

**New in 2.0: a cleaner picture to race with.** Real MSAA, a solid car (also with CenterSpeed), calm grates and water, no light bands on the road, calmer shadows, Block detail for round far curves, and Intensity levels for the presets. Also as four modules for [Horizon Client](https://github.com/cheatoskar/horizon-client)'s in-game menu, for the five Direct3D 9 games ([docs/horizon-modules.md](docs/horizon-modules.md)). TrackMania 2 stays standalone. Details in the [changelog](CHANGELOG.md).

**New in 1.4.2: a new video export** (Nations / United). *Shoot video* in the replay editor renders its frames through the mod (every sample and motion blur sub-frame summed in float, then graded once), encodes them with NVENC directly on NVIDIA cards at a quality I measured with VMAF, can write HDR10, and records the game's own sound. Presets for YouTube, editing, Discord and HDR on the menu's *Video* page. Details in the [changelog](CHANGELOG.md).

**New in 1.4.1: TrackMania 2 (ManiaPlanet 4).** The same mod for ManiaPlanet's Direct3D 11 renderer: download `TM-Vibrant-Shaders.zip` from the [release](https://github.com/cheatoskar/TM-Vibrant-Shaders/releases) (one zip for both games), close the game, run `TM-Vibrant-Shaders-Setup.exe`. `F8` menu, `F5` on/off. Details in [maniaplanet/README.md](maniaplanet/README.md).

![TrackMania 2 Stadium, photo mode's compare split: left the game, right with the mod and the black hole sky](docs/images/tm2-black-hole-split.jpg)

**New in 1.5.0: Clips** (TrackMania Nations/United). The game is recorded into memory all the time, and after a finish the run is saved as an MP4 with the game's sound, or the last seconds on `F3`. It is the *Clips* page in the menu, and also a mod of its own for the ModLoader (TM Clips). Details in [docs/clips.md](docs/clips.md). The same release brings the car and the race to TrackMania Nations ESWC and photo zoom, hi-res photos, Hide car and the Misc page to TrackMania 2.

**New in 1.4.3: TrackMania Nations ESWC** (experimental). The same DLL as `d3d9.dll` next to the unofficial 1.80 patch's `TmNationsESWC.exe`: the look, photo mode and captures. Details in [docs/install.md](docs/install.md#trackmania-nations-eswc).

![TrackMania Nations ESWC, photo mode's compare split: left the game, right Golden Hour](docs/images/eswc-golden-hour-split.jpg)

---

## Install

**Full installation guide: [docs/install.md](docs/install.md)**: ModLoader, setup, by hand, updating, uninstalling.

### With the ModLoader: installs and updates itself

If you start TrackMania Nations/United Forever through the [ModLoader (TMLoader)](https://tomashu.dev/software/tmloader/), let it install the mod and every update:

1. Close the ModLoader. Open `%LOCALAPPDATA%\TMLoader\config.yaml` with Notepad (paste the path into the Explorer address bar).
2. Add this line under `servers:` (two spaces in front, like the lines there) and save:

   ```yaml
     - 'https://cheatoskar.github.io/TM-Vibrant-Shaders/modloader/'
   ```

3. Start the ModLoader, tick *TM Vibrant Shaders* in your profile and start the game.

New versions then come through the ModLoader's auto update; nothing to download. For pre-releases use `https://cheatoskar.github.io/TM-Vibrant-Shaders/modloader/beta/` instead (one of the two, not both). TrackMania 2 has no ModLoader: use the setup.

### With the setup

1. Download **`TM-Vibrant-Shaders.zip`** from the [latest release](https://github.com/cheatoskar/TM-Vibrant-Shaders/releases/latest) and extract the whole zip.
2. Close TrackMania and run **`TM-Vibrant-Shaders-Setup.exe`**.
3. Choose where to install:

   | Button | When to pick it |
   |---|---|
   | **Install for the TrackMania ModLoader** | You use the [ModLoader (TMLoader)](https://tomashu.dev/software/tmloader/). Afterwards tick *TM Vibrant Shaders* in your ModLoader profile. |
   | **Install into TrackMania Nations Forever** / **United Forever** | No ModLoader. The setup lists every TrackMania it finds, each with its own button, and puts a `d3d9.dll` next to `TmForever.exe`. |
   | **Install into TrackMania 2 (ManiaPlanet)** | The setup puts a 64-bit `d3d11.dll` next to `ManiaPlanet.exe`. Details: [maniaplanet/README.md](maniaplanet/README.md). |
   | **Install into another game folder** | Your game isn't in the list. Pick the folder that contains `TmForever.exe` or `ManiaPlanet.exe`. |

4. Start the game. Press **`F8`** for the menu.

By hand, TrackMania 2 needs only the `d3d11.dll` from the zip, copied next to `ManiaPlanet.exe` (start ManiaPlanet 64-bit). Run the setup again to update or uninstall; your settings stay. Windows SmartScreen may warn because the setup isn't code-signed: *More info → Run anyway*, or install by hand. Manual install, updating and the recommended game settings: **[docs/install.md](docs/install.md)**. Deutsche Anleitung: **[docs/INSTALL_DE.md](docs/INSTALL_DE.md)**.

### With TM Horizon

The [TM Horizon](https://github.com/cheatoskar/tm-horizon) launcher installs and updates the mod for you on Nations/United Forever (through the ModLoader servers, in your TMLoader profile) and on Nations ESWC (`d3d9.dll`, from this repo's release). For the other games use the setup, and for the Horizon modules the zip below ([docs/horizon-modules.md](docs/horizon-modules.md)).

### As Horizon modules

With [Horizon Client](https://github.com/cheatoskar/horizon-client) installed, download `TMVS-2.4.1-horizon.zip` from the [latest release](https://github.com/cheatoskar/TM-Vibrant-Shaders/releases/latest) and copy its four folders into Horizon's `plugins` folder ([docs/horizon-modules.md](docs/horizon-modules.md#install-horizon)). Use either the standalone mod or the modules in one game, not both.

---

## Features

| | |
|---|---|
| **Light and shadow** | Ambient occlusion. Sun shadows, plus long-range shadows from a height map of the track that builds up while you drive, so a low sun casts long shadows from objects off screen too. Light shafts, volumetric light with shadows in the haze, bounce light (one bounce of coloured light), neon borders that light up the road around them. |
| **Weather** | Rain as particles that streak with the camera, splashes, ripples, streams down walls, drops on the lens. Wet roads and puddles with reflections. Thunderstorms with lightning bolts and flashes. Spray behind the car. |
| **Snow** | Falling snow up to a blizzard, flakes on the lens, snow on the ground in piles and drifts or as a closed blanket, sparkling in the sun. Your car keeps its paint and throws up powder snow. A wind sound for the storm. |
| **Sound** | Rain and thunder from real recordings, wind in a snow storm: a rain loop that follows the rain amount and ten different thunders, from close cracks to far rumbles. Each strike sounds a little different and comes from the side of the flash. |
| **Water** | Pools, rivers and the TMUF seas get waves, refraction and reflections, with the stands and ramps around a pool mirrored in it. The mod knows water by the game's own water surface, so dirt, grass or roads at the same height stay what they are. |
| **Sky** | Volumetric clouds. Clear sky, starry night with shooting stars, aurora, a black hole that bends light and lights the scene, and the Ring World: Saturn, Jupiter, an ice giant or an exotic planet, seen from far away, next to the rings or right above them. Night skies work on day maps. |
| **Camera** | HDR bloom, auto exposure, filmic tone curve, colour looks from `.cube` LUT files. SMAA anti-aliasing, AMD CAS sharpening, a render scale with AMD FSR 1 upscaling. Motion blur and depth of field that switch on by themselves in replays and the video export. |
| **Video** | MP4 export from the replay editor's *Shoot video* (Nations / United): the mod renders and sums every sample and motion blur sub-frame, H.264, HEVC or AV1 on the graphics card (NVENC driven directly on NVIDIA) or through your own ffmpeg, 10 bits and HDR10, film shutter, lens depth of field and cinema crop, the game's own sound mixed while the frames render (OpenAL Soft), in step at any render speed. |
| **Extras** | A neon light trail behind your car for the whole run. Track reflections up to a mirror finish. Grass detail and mowing stripes. |
| **Comfort** | `F8` menu with a gallery of every preset: a picture of each, its GPU load, and a live preview in the game while you point at it. *Customize* for the main settings, *Studio* for every setting in panels side by side, with a search box and a reset arrow for every changed setting. The menu tells you when a new version is out (one request to GitHub per game start, can be switched off). Auto quality holds your frame rate. A live per-effect cost panel. A preset per map mood (day, sunset, night). Your own presets as files, or any look as one line of text to paste into a chat (*Copy share code*). Map authors can ship a look inside their map ([Author's Shader](#authors-shader)). |

![Day: original and Golden Hour](docs/images/compare-day.jpg)

---

## Presets

| Preset | Look |
|---|---|
| **Vibrant** | The default. Warm sun, rich colours, glowing borders, light shafts. |
| **Realistic** | TrackMania's own colours and sky, with realistic clouds in Stadium. Only the light is new: shadows, ambient occlusion, bounce light, a little haze. |
| **Golden Hour** | Clear sky, low warm sun, long light shafts. |
| **Dreamy** | Soft pastel bloom, pink and teal. |
| **Neon** | Starry night, bright neon that lights up the whole track. |
| **Horizon** | A glowing black hole and a ringed planet over a dark stadium; the black hole lights the scene. |
| **Aurora** | Northern lights, green and teal. |
| **Rainy** | Overcast, wet track, puddles, rain. |
| **Storm** | Low clouds, pouring rain, deep puddles, lightning and thunder. |
| **Snowstorm** | A blizzard: driving snow, thick haze close around you and the howl of the wind. Snow on the ground is off (*Snow on the ground* in the menu; a snow texture pack looks better on the road). |
| **Horror** | Black night in thick fog: your car's two headlights light the road (beams in the fog, glare when you look into them), the lamps and neon strips only glow faintly. Both games (TrackMania 2: not tested in the game yet). |
| **Replay Cinema** | Film look with motion blur and depth of field, for replays and the video export. |
| **Competition** | Clarity first: AO and contact shadows, no haze or lens effects. |
| **Performance** | Vibrant with the expensive parts off. |

By default the mod picks **Vibrant** on day maps, **Golden Hour** on sunset maps and **Horizon** on night maps. Change it on the *Maps* page of the menu, or right-click a preset. Every sky works with every preset.

### Your own presets and sharing them

**Make one:** start from the preset closest to what you want and change it in *Customize* or *Studio* (it shows as *Custom* now). Then click the **+** card under *Your presets* and give it a name. The game behind the menu becomes its picture. Right-click your card to edit the description, update the picture or delete it.

**Share it:**

- **As text:** on the *Shaders* page, **Copy share code** puts the look on the clipboard as one line starting with `TMVS1:`. Post it in Discord or wherever. The other person copies the message and presses **Paste share code**; the look is then active as *Custom*, and the **+** card saves it. The code works between Nations/United and TrackMania 2.
- **As files:** a preset is `<Name>.ini` plus `<Name>.jpg` in `Documents\TrackMania\TMVS\presets\` (**Open the presets folder** in the menu takes you there). Send both files; dropped into the same folder, they show up in the list straight away.
- **In a map:** the look travels with the map, see [Author's Shader](#authors-shader).

Settings that belong to your PC (render scale, auto quality, TAA jitter, video export, hotkeys) are never part of a shared look; everyone keeps their own. More in [docs/settings.md](docs/settings.md#share-a-preset-as-text).

---

## Author's Shader

A map can bring its own look. When a map author stores a look in the map, everyone with the mod sees the map exactly that way. On the next map without one, your own look is back. Your `settings.ini` is never changed.

**As a player** there is nothing to do: the look loads with the map, takes priority over your preset per map mood, and the menu shows *Author's Shader* as the preset. Change any value and it becomes *Custom*; *Reset preset* brings the author's look back. To always keep your own look, switch off *Author's Shaders* (*Settings* page).

**As a map author:**

1. Open your map in the map editor.
2. Build the look you want with the `F8` menu: start from a preset and change values.
3. On the *Maps* page, under *Author's Shader*, press **Set as Author's Shader**.
4. Save the map. The look is now part of the map file and goes wherever the map goes.

The look is stored in the map's comments as a short code, `[TMVS:` followed by a few letters and digits per changed setting and `]`. Whatever else you wrote in the comments stays; pressing the button again replaces only the old code. *Copy code* puts the code on the clipboard, so you can also paste it into the comments yourself.

You can also write a readable line by hand into the comments, with the preset and the [setting keys](docs/settings.md#all-settings):

```
[TMVS] Preset=Snowstorm Snow=1.5 SnowCover=0.8 SkyMode=3
```

Preset names with spaces take an underscore (`Golden_Hour`). Machine settings (auto quality, target FPS, sound volume, the neon trail, *Cinematic in replays only*, TAA jitter, the MSAA and depth options) are never taken from a map.

---

## Controls

Default keys; every one can be changed in the menu (*Settings* → *Hotkeys*, [details](docs/settings.md#hotkeys)).

| Key | Action |
|---|---|
| `F8` | Open or close the menu (`F5` when CenterSpeed is loaded) |
| `F7` | Shaders on or off, for a before/after look |
| `F12` | Save a screenshot and a frame capture (attach both to bug reports) |
| `Ctrl+F9` | Reload the shaders (development). Not `F9`: that opens the menu of the 100% TMX mod. Hotkeys only react while the game window is in front |
| `F11` | Trace the next frame (development) |
| `F4` | Save the last 30 s as a clip (TrackMania Nations/United; 30, 60 or 90 s; the keys are on the *Clips* page, not under *Hotkeys*; [details](docs/clips.md)) |
| `Ctrl+F4` | Save the last finished run as a clip, also after a restart |
| `Ctrl+Shift+F4` | Save the run you drive now, from its start |
| `F6` | [Photo mode](docs/settings.md#photo-mode) on or off (on by itself with the free camera, cam 7): no HUD, full quality. `F12` saves a photo without the HUD, `Shift+F12` a larger one, middle click sets the focus, `Shift`+wheel zooms, `Shift+F6` splits the screen: the game without and with the mod |

![The F8 menu: every preset as a card with a picture](docs/images/menu.jpg)

Settings, presets and the log live in `Documents\TrackMania\TMVS\`. Everything is saved automatically.

---

## Performance

The shaders cost real GPU time. Measured on a GTX 1080 Ti at 2560×1440: the game alone runs at ~240 FPS, with the shaders at 70 – 90 FPS.

- **Minimum:** GTX 1050, Radeon 780M or Intel Arc 140V at 1080p, with the *Performance* preset and *Render scale (FSR)* 0.67.
- **60 FPS and more at 1080p:** GTX 1060, RX 580.
- **1440p:** GTX 1080 Ti, RTX 3060 (70 – 90 FPS); 120 FPS and more from an RTX 4070 Ti on.

**Auto quality** is on by default. When your frame rate drops below the target it turns off the effects that cost the most on your GPU, only as many as it has to, and brings them back when there is room. Your settings stay as they are. On a weak GPU, *Render scale (FSR)* at 0.77 or 0.67 is another way to more FPS. The *Performance* section in the menu shows what each effect costs on your GPU, live. What each preset costs, estimates for other cards and the most expensive settings: **[docs/performance.md](docs/performance.md)**.

---

## Compatibility

| Game | Standalone (2.3.1) | Horizon modules (2.4.1) |
|---|---|---|
| TrackMania Nations Forever | Yes, ModLoader product or `d3d9.dll` | Yes (Horizon Client through TMLoader) |
| TrackMania United Forever | Yes (the mod detects the game build and the map's environment) | Yes (Horizon Client through TMLoader) |
| TrackMania 2 (ManiaPlanet 4) | Yes, as `d3d11.dll` ([maniaplanet/README.md](maniaplanet/README.md)) | No: Horizon runs only in the 32-bit Direct3D 9 games |
| TrackMania Nations ESWC | Experimental, only the unofficial 1.80 patch (`TmNationsESWC.exe` 0.1.7.9), as `d3d9.dll` ([docs/install.md](docs/install.md#trackmania-nations-eswc)) | Yes (Horizon's own loader), without TMVS Packs |
| TrackMania Sunrise | Experimental, only the Windows 10 repack (`TmSunrise.exe`), as `d3d9.dll` with the repack's `d3d9.dll` chained as `d3d9.chain.dll` ([docs/install.md](docs/install.md#trackmania-sunrise-and-trackmania-original)) | Yes (Horizon's own loader), without TMVS Packs, not tested in the game yet |
| TrackMania Original | Experimental, only the Online Patch v2 (`TMORIGINAL.EXE`), as `d3d9.dll` with dgVoodoo chained as `d3d9.chain.dll` | Yes (Horizon's own loader), without TMVS Packs, not tested in the game yet |
| Trackmania (2020) | No | No |
| [OpenTMF](https://github.com/cheatoskar/OpenTMF) | Needs OpenTMF 0.4.0 or newer. A plugin of its own, `tmvs-look-2.3.1-<platform>.zip` (Windows, Linux, Android), installed on the *Mods* page of OpenTMF's launcher ([opentmf/README.md](opentmf/README.md)) | No |

In ESWC, Sunrise and Original: the look, photos and F12 captures, clips, the MP4 video export with the game's sound, neon trail, headlights, spray, long mesh shadows, Hide car, split times. Since 1.7 the ground materials: no reflections on grass, dirt, sand and snow (*Ground materials*). Since 2.1 the video export's own frames (HDR10, shutter, lens depth of field, grain), *View distance*, *Block detail*, *Turn off game FX* (colour filter), auto photo mode, and water on Sunrise's and Original's sea. Since 2.1.1 the minimap (replays and the video export only, with *Real look* from the blocks' meshes). Not yet: the other game materials and light (lamps, real night), resource packs.

| Together with | |
|---|---|
| TrackMania ModLoader (TMLoader) | Yes, or without it as `d3d9.dll` |
| [Horizon Client](https://github.com/cheatoskar/horizon-client) | Standalone or modules, not both: with both installed, the one the game loads first runs and the other stays off ([docs/horizon-modules.md](docs/horizon-modules.md)) |
| CenterSpeed (speedometer) | Yes. With both loaded, this mod's menu opens with `F5` (CenterSpeed uses `F8`) |
| TrackMania Forever OpenXR (VR) | With the ModLoader install and a VR build that hands over its device: the menu in the headset; the effects with *Effects in VR* (experimental) |
| Competition Patch | Works (1.5.3 and 2.0). If the menu and the effects don't start, `tmvs.log` says so after 30 s and lists the other mods in the game: turn them off one by one |
| Other `d3d9.dll` mods (ReShade and similar) | Not as `d3d9.dll` in the same game folder. Together with the ModLoader install: untested |
| Windows | 10 and 11 |

## Known issues

- **Snow on the ground** (*Snow on the ground*, off in every preset) doesn't follow the game's textures and surfaces well (it can lie across markings, kerbs and edges). For snowy roads a snow texture pack looks better.
- **Headlights on very bright blocks** (United Forever Island at night): the game itself draws the light pool pure white, so there is no texture left under it.
- **Floodlit stadiums at night** keep part of the game's burned-out white (*Floodlit surfaces* sets how much).
- **Shaders off with the game's FX post-processing** was reported once (TMNF, shadows *High*). *Turn off game FX* (on by default) should prevent it; if not, switch FX off in the launcher.
- **Bloom costs ~3 ms on integrated GPUs**; *Performance* preset or auto quality help.
- If something flickers or looks wrong, press `F12` there and attach the screenshot and the capture to an [issue](https://github.com/cheatoskar/TM-Vibrant-Shaders/issues).

---

## Documentation

| Page | Contents |
|---|---|
| [Installation](docs/install.md) | Setup, manual install, ModLoader or game folder, updating, uninstalling, recommended game settings |
| [Settings](docs/settings.md) | Every setting in the menu, mood presets, your own presets |
| [Clips](docs/clips.md) | Instant replay clips of your runs as MP4: keys, buffer, sound, settings, the standalone TM Clips |
| [Horizon modules](docs/horizon-modules.md) | TM Vibrant Shaders in Horizon Client's menu: the four modules, install, keys, sizes |
| [Performance](docs/performance.md) | Hardware, measured costs, what to turn off for more FPS |
| [Troubleshooting](docs/troubleshooting.md) | No effects, no sound, low FPS, HUD problems, how to report a bug |
| [How it works](docs/how-it-works.md) | Hooks, depth buffer, the render passes, the two game builds |
| [Building](docs/building.md) | Build from source, the offline previewer, project layout |
| [Installation (Deutsch)](docs/INSTALL_DE.md) | Installation und Bedienung auf Deutsch |
| [Changelog](CHANGELOG.md) | What changed in each version |

---

## TM Horizon family

Six projects, built to work together. TM Horizon installs and updates the others where it can; each one also works without it.

| Project | What it is | Games | How to get it | Repo |
|---|---|---|---|---|
| **TM Horizon** | Launcher for every TrackMania game on Windows: library, mods, maps, servers, statistics. Installs and updates Horizon Client, Legacy Essentials and TM Vibrant Shaders. | All, from TrackMania (2003) to Trackmania (2020) | Installer from the releases (0.5.3, Launcher Preview) | [cheatoskar/tm-horizon](https://github.com/cheatoskar/tm-horizon) |
| **Horizon Client** | In-game menu and mod loader with modules: Legacy Essentials, TMX Browser, TMX Upload, WR Hunter, Input Display, Horizon Performance, Horizon Scripts. | ESWC, Sunrise, Original; TMNF and TMUF through TMLoader (experimental) | TM Horizon (game page), or a zip per game (0.3.2) | [cheatoskar/horizon-client](https://github.com/cheatoskar/horizon-client) |
| **Legacy Essentials** | Autosave, controller fix, login fix and game settings. A standalone `dinput8.dll` mod with its own menu (`Ctrl+F2`). The same features are the "Legacy Essentials" group in Horizon Client. | ESWC, Sunrise, Original | A zip per game (1.3.1); TM Horizon installs it on ESWC | [cheatoskar/legacy-essentials](https://github.com/cheatoskar/legacy-essentials) |
| **Legacy Randomizer** | Random Map Challenge with maps from TMX, inside the game. A Horizon Client module. | ESWC, Sunrise, Original (solo) | A zip with Horizon Client, or the plugin alone (0.3.1) | [cheatoskar/legacy-randomizer](https://github.com/cheatoskar/legacy-randomizer) |
| **TM Vibrant Shaders** (this repo) | Lighting, weather, skies, photos, clips and video export. Standalone, or as four Horizon Client modules. | TMNF, TMUF, TM2; ESWC, Sunrise, Original experimental | Setup or ModLoader server (1.6.1), Horizon modules zip (2.0.1); TM Horizon installs it on TMNF, TMUF and ESWC | [cheatoskar/TM-Vibrant-Shaders](https://github.com/cheatoskar/TM-Vibrant-Shaders) |
| ***For developers*** | | | | |
| **trackmania-internals** | Notes for mod developers: addresses, structures, file formats and physics of the games. | TMNF, TMUF, ESWC, Sunrise, Original, ManiaPlanet | Read it on GitHub | [cheatoskar/trackmania-internals](https://github.com/cheatoskar/trackmania-internals) |

TMNF/TMUF = TrackMania Nations/United Forever, ESWC = TrackMania Nations ESWC, TM2 = TrackMania 2 (ManiaPlanet).

- **Legacy Essentials or Horizon Client:** one is enough. Horizon Client has the same features in its "Legacy Essentials" group. With both in one game, the standalone keeps the autosave (the client's Autosave module pauses itself and logs `standalone ESWC Autosave found (eswc_autosave.dll): module paused`), and the login fix, controller fix, game settings and menu are the client's.
- **TM Vibrant Shaders standalone or as Horizon modules:** one of the two. With both installed, the one the game loads first runs and the other stays off.

---

## Development Note

This mod was developed with the help of [Claude Code](https://claude.com/claude-code). The ideas, presets, design and testing are my own, with AI assisting throughout the development process. If you find a bug, please report it in the [issues](https://github.com/cheatoskar/TM-Vibrant-Shaders/issues).

---

## Credits

- [Dear ImGui](https://github.com/ocornut/imgui) (MIT) for the menu, [minimp3](https://github.com/lieff/minimp3) (CC0) for the sound, [OpenAL Soft](https://openal-soft.org) (LGPL, a separate DLL) for the video export's sound. See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
- Rain and thunder recordings from [freesound.org](https://freesound.org) (CC0) by Rubaoliva, loganzsound, seth-m, Fission9, TRP, Kinoton, Martineerok, kingsrow and bastipictures. See [sounds/CREDITS.md](sounds/CREDITS.md).
- Anti-aliasing and sharpening: SMAA (Jorge Jimenez, Jose I. Echevarria, Belen Masia, Fernando Navarro, Diego Gutierrez; the reference shader and its area and search textures), FXAA 3.11 (Timothy Lottes) and AMD FidelityFX CAS; the render scale's upscaling is AMD FidelityFX FSR 1. The look is inspired by the Minecraft shader packs Sildur's Vibrant, BSL and IterationT; no code from them is used.
- TrackMania is a trademark of Ubisoft / Nadeo. This is a fan project and has nothing to do with them.

## License

© 2026 cheatoskar. [MIT License](LICENSE). Third-party parts keep their own licenses ([THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)).

---

## How my projects fit together

[![How my TrackMania projects fit together: games, loaders, mods, OpenTMF and the launcher](https://raw.githubusercontent.com/cheatoskar/tm-horizon/main/docs/images/ecosystem.png)](https://github.com/cheatoskar/tm-horizon/blob/main/docs/ecosystem.md)

What runs where, and what runs together: [overview](https://github.com/cheatoskar/tm-horizon/blob/main/docs/ecosystem.md).
