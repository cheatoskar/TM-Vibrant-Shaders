## TM Vibrant Shaders 2.1.0 and Horizon modules 2.2.0

Water, booster pads and the sky on Forever, more of Forever's settings on the older games and on TrackMania 2.

**Nations/United Forever**
- **Sharper water mirror** (*Sharp mirror*, on): the stands' mirror image in pools and the sea without blocks and stairs, also with the game's own antialiasing.
- *Sharp mirror* costs some GPU time and video memory (up to about 300 MB at 4K with the game's 8x antialiasing). On a weak card turn it off: *Settings*, *Game integration*, *Sharp mirror*.
- **Calmer water**: *Water calm* no longer breaks the sharp mirror into specks, and the pool floor seen through the water is sharper.
- **Booster pads keep their glow**: no shadows or night on turbo and TurboRoulette pads, no sea showing through them, no floodlight bars on them.
- **The stadium's glass roof stays** under the mod's sky (with MSAA).
- **Smoother edges against the clear sky** (with MSAA): cables, roof edges and flagpoles without stairs or a dark fringe.
- **Sharper shadows far away**, on water most.
- **Sharpening fades with distance**: far floodlights and roof edges no longer look jagged.
- **No crash at the start with the VR mod** (TrackMania Forever OpenXR) when Windows' compatibility layer sits on Direct3D.
- **F12 captures no longer fill the disk**: only the newest 20 keep their raw files (`KeepCaptures`). Screenshots, photos and videos are never removed.

**Nations ESWC, Sunrise, Original**
- *View distance*, *Block detail* and *Turn off game FX* work there now, and *Auto photo mode* follows the free camera as on Forever (off by default).
- Water settings on Sunrise's and Original's sea.
- The video export renders its own frames (HDR blending, HDR10, shutter, lens depth of field, grain).
- Blue banners no longer glow as neon; Backspace in the menu no longer restarts the race (ESWC).

**TrackMania 2**
- **Anti-aliasing On is SMAA.** TAA is off for good: an old setting could keep it running and smear moving things.
- **Night presets with Intensity levels**: night maps keep the floodlights' light, day maps under a night sky are no longer pitch black.
- **Lamps as bright as in the game**, and **calm track reflections** without shimmer.
- *View distance*, *Block detail*, *Water look* Calm (off by default) and photos named after the map.

Tell me what breaks (with `Documents\TrackMania\TMVS\tmvs.log`; ESWC `tmvs-eswc.log`, Sunrise `tmvs-sunrise.log`, Original `tmvs-original.log`, TrackMania 2 `Documents\ManiaPlanet\TMVS\tmvs-mp.log`).

---

### Which file

| You play | Download |
|---|---|
| Nations/United Forever, Nations ESWC, Sunrise, Original, TrackMania 2, without Horizon Client | `TM-Vibrant-Shaders.zip` (setup), or `TMVibrantShaders.dll` alone |
| Nations/United Forever, Nations ESWC, Sunrise, Original, with Horizon Client | `TMVS-2.2.0-horizon.zip` (four modules for Horizon's plugins folder) |

Not both in the same game: with the standalone mod and the modules installed, only one runs.

### Install (Nations & United Forever)

**With the ModLoader, updates itself:** close the ModLoader, open `%LOCALAPPDATA%\TMLoader\config.yaml` with Notepad and add this line under `servers:`:

```yaml
  - 'https://cheatoskar.github.io/TM-Vibrant-Shaders/modloader/'
```

Then tick *TM Vibrant Shaders* in your profile. New versions arrive on their own from then on.

**With the setup:** download `TM-Vibrant-Shaders.zip`, extract it and run `TM-Vibrant-Shaders-Setup.exe`. It also installs into TrackMania 2, Nations ESWC, Sunrise and Original (*Install into another game folder*).

In the game `F8` opens the menu and `F7` turns the effects on and off. Step by step: [installation guide](https://github.com/cheatoskar/TM-Vibrant-Shaders/blob/{{TAG}}/docs/install.md) ([Deutsch](https://github.com/cheatoskar/TM-Vibrant-Shaders/blob/{{TAG}}/docs/INSTALL_DE.md)).

What 2.0 brought: [2.0.0 release](https://github.com/cheatoskar/TM-Vibrant-Shaders/releases/tag/v2.0.0), fixes in [2.0.1](https://github.com/cheatoskar/TM-Vibrant-Shaders/releases/tag/v2.0.1) and [2.0.2](https://github.com/cheatoskar/TM-Vibrant-Shaders/releases/tag/v2.0.2). All changes: [changelog](https://github.com/cheatoskar/TM-Vibrant-Shaders/blob/{{TAG}}/CHANGELOG.md).
