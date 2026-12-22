## TM Vibrant Shaders 2.3.0 and Horizon modules 2.4.0

A new look for Horror, fixes for night maps, best runs and presets, no more black edges in VR, and a plugin for OpenTMF (needs OpenTMF 0.4.0).

**All games**
- **Horror** has a new look: a darker night with more fog, and lamps that stay on. Your headlights still light the road. If it is too much to race in, set *Intensity* to Low.
- **Your presets**: *Discard* and *Reset preset* work again after you deleted the preset in use. Long names with special characters no longer break.
- **Set as Author's Shader** no longer removes your own text from the map's comments when an old code in them is damaged.

**Nations/United Forever, Nations ESWC, Sunrise, Original**
- **Split times**: a run seen only from the middle is no longer saved as your best run, and a crash while saving no longer destroys the old one.

**Nations/United Forever**
- **Clouds**: Stadium's own clouds no longer drift through my clouds and skies (Vibrant from Medium on, Rainy, Storm, Snowstorm, Golden Hour, Horror and all night looks). *Game clouds* brings them back.
- **Video export**: a clip with *Keep playing* on a track (a camera shake, for example) no longer stops after one frame. That is a bug of the game, I work around it: the video ends with your last block.
- **After a video export** the game's wind sound no longer keeps running in the menu.
- **Booster pads at night**: the fog over them was far too bright. It now matches the fog around it.
- **Discard and Reset preset** no longer switch off the presets per map type.
- **A preset you pick by hand** holds on that map only. The next map gets the preset of its type again.
- **VR** (TrackMania Forever OpenXR with *Effects in VR*): no more black edges on distant surfaces. Thanks to [jiink](https://github.com/jiink), who found and fixed it.
- **From a night look to a day look during a map**: the menu now says that the map's shadows fit after you load the map again.

**OpenTMF (new, needs OpenTMF 0.4.0)**
- TMVS as a plugin for Windows, Linux and Android: the menu (`F8`), the presets with their Intensity levels, your own presets, and share codes that work in the mod and in OpenTMF.
- **Photo mode** (`F6`) with the compare split, the **video export** settings, and the **split times** with the Session panel.
- **On a phone it is slow for now**: about 18 fps on my Galaxy S24 Ultra, 60 without it, and *Low* is no faster than *Medium*. A lighter level for phones comes later.
- Not in it yet: clips, HDR10 video, lens depth of field in the video export, the fix for overlapping blocks, and the minimap.

Tell me what breaks (with `Documents\TrackMania\TMVS\tmvs.log`; ESWC `tmvs-eswc.log`, Sunrise `tmvs-sunrise.log`, Original `tmvs-original.log`, TrackMania 2 `Documents\ManiaPlanet\TMVS\tmvs-mp.log`).

---

### Which file

| You play | Download |
|---|---|
| Nations/United Forever, Nations ESWC, Sunrise, Original, TrackMania 2, without Horizon Client | `TM-Vibrant-Shaders.zip` (setup), or `TMVibrantShaders.dll` alone |
| Nations/United Forever, Nations ESWC, Sunrise, Original, with Horizon Client | `TMVS-2.4.0-horizon.zip` (four modules for Horizon's plugins folder) |
| OpenTMF (needs 0.4.0 or newer) | `tmvs-look-2.3.0-windows-x64.zip`, `-linux-x64.zip` or `-android-arm64.zip` |

Not both in the same game: with the standalone mod and the modules installed, only one runs.

`TMVibrantShaders.dll` alone has no rendered sound (that needs `soft_oal.dll` from the zip). `openal-soft-1.25.2.tar.bz2` is the source code of OpenAL Soft (LGPL), you don't need it to play.

### Install (Nations & United Forever)

**With the ModLoader, updates itself:** close the ModLoader, open `%LOCALAPPDATA%\TMLoader\config.yaml` with Notepad and add this line under `servers:`:

```yaml
  - 'https://cheatoskar.github.io/TM-Vibrant-Shaders/modloader/'
```

Then tick *TM Vibrant Shaders* in your profile. New versions arrive on their own from then on.

**With the setup:** download `TM-Vibrant-Shaders.zip`, extract it and run `TM-Vibrant-Shaders-Setup.exe`. It also installs into TrackMania 2, Nations ESWC, Sunrise and Original (*Install into another game folder*).

**In OpenTMF (needs 0.4.0 or newer, older versions have no *Mods* page):** open *Mods* in OpenTMF's launcher and install *TM Vibrant Shaders: Look*. Updates come the same way.

In the game `F8` opens the menu and `F7` turns the effects on and off. Step by step: [installation guide](https://github.com/cheatoskar/TM-Vibrant-Shaders/blob/{{TAG}}/docs/install.md) ([Deutsch](https://github.com/cheatoskar/TM-Vibrant-Shaders/blob/{{TAG}}/docs/INSTALL_DE.md)).

What 2.2 brought: [2.2.0](https://github.com/cheatoskar/TM-Vibrant-Shaders/releases/tag/v2.2.0). All changes: [changelog](https://github.com/cheatoskar/TM-Vibrant-Shaders/blob/{{TAG}}/CHANGELOG.md).
