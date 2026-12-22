## TM Vibrant Shaders 2.3.0 and Horizon modules 2.4.0

A darker Horror, fixes for night maps and presets, and the first version for OpenTMF.

**All games**
- **Horror** is darker, and the fog is thicker and starts close to the car. The lamps stay on, weaker the higher the Intensity. If it is too much to race in, set *Intensity* to Low or Medium.

**Nations/United Forever**
- **Booster pads at night**: the fog over them was far too bright, a pale patch with a hard edge. It now matches the fog around it.
- **Discard and Reset preset** only undo your changes. They no longer switch off the presets per map type.
- **A preset you pick by hand** holds on that map only. The next map gets the preset of its type again.
- **From a night look to a day look during a map**: the menu now says that the map's shadows fit after you load the map again.

**OpenTMF 0.4.0 (new)**
- TMVS as a plugin for Windows, Linux and Android: the menu, the presets with their Intensity levels, your own presets and share codes, which also work between the mod and OpenTMF. It does not have everything the mod has yet: [what is missing](https://github.com/cheatoskar/TM-Vibrant-Shaders/blob/{{TAG}}/opentmf/README.md).

Tell me what breaks (with `Documents\TrackMania\TMVS\tmvs.log`; ESWC `tmvs-eswc.log`, Sunrise `tmvs-sunrise.log`, Original `tmvs-original.log`, TrackMania 2 `Documents\ManiaPlanet\TMVS\tmvs-mp.log`).

---

### Which file

| You play | Download |
|---|---|
| Nations/United Forever, Nations ESWC, Sunrise, Original, TrackMania 2, without Horizon Client | `TM-Vibrant-Shaders.zip` (setup), or `TMVibrantShaders.dll` alone |
| Nations/United Forever, Nations ESWC, Sunrise, Original, with Horizon Client | `TMVS-2.4.0-horizon.zip` (four modules for Horizon's plugins folder) |
| OpenTMF | `tmvs-look-2.3.0-windows-x64.zip`, `-linux-x64.zip` or `-android-arm64.zip` |

Not both in the same game: with the standalone mod and the modules installed, only one runs.

`TMVibrantShaders.dll` alone has no rendered sound (that needs `soft_oal.dll` from the zip). `openal-soft-1.25.2.tar.bz2` is the source code of OpenAL Soft (LGPL), you don't need it to play.

### Install (Nations & United Forever)

**With the ModLoader, updates itself:** close the ModLoader, open `%LOCALAPPDATA%\TMLoader\config.yaml` with Notepad and add this line under `servers:`:

```yaml
  - 'https://cheatoskar.github.io/TM-Vibrant-Shaders/modloader/'
```

Then tick *TM Vibrant Shaders* in your profile. New versions arrive on their own from then on.

**With the setup:** download `TM-Vibrant-Shaders.zip`, extract it and run `TM-Vibrant-Shaders-Setup.exe`. It also installs into TrackMania 2, Nations ESWC, Sunrise and Original (*Install into another game folder*).

In the game `F8` opens the menu and `F7` turns the effects on and off. Step by step: [installation guide](https://github.com/cheatoskar/TM-Vibrant-Shaders/blob/{{TAG}}/docs/install.md) ([Deutsch](https://github.com/cheatoskar/TM-Vibrant-Shaders/blob/{{TAG}}/docs/INSTALL_DE.md)).

What 2.2 brought: [2.2.0](https://github.com/cheatoskar/TM-Vibrant-Shaders/releases/tag/v2.2.0). All changes: [changelog](https://github.com/cheatoskar/TM-Vibrant-Shaders/blob/{{TAG}}/CHANGELOG.md).
