## TM Vibrant Shaders 2.2.0 and Horizon modules 2.3.0

The video export renders the game's sound with the frames, and the hotkeys work next to RivaTuner.

**Nations/United Forever**
- **Rendered sound** (*Video* page, *Render sound*, on by default): the game's sound is mixed while the video's frames render, in step at any render speed, with no sound pass after the frames. The mod's rain and thunder are in it too.
- For this the game's sound plays through OpenAL Soft (`soft_oal.dll`, comes with the setup, the ModLoader and the Horizon modules). You may hear the game's reverb, which Windows' default sound device never played. It takes effect at the next game start; switch it off for the game's own sound output.

**All Direct3D 9 games (Forever, ESWC, Sunrise, Original)**
- **Hotkeys with RivaTuner / MSI Afterburner**: F8, F7 and the other keys work while RivaTuner's overlay runs.
- **No drop-outs next to RivaTuner and Horizon Host**: the menu and the keys no longer stop a few seconds after the start, and the video export no longer hangs.

Tell me what breaks (with `Documents\TrackMania\TMVS\tmvs.log`; ESWC `tmvs-eswc.log`, Sunrise `tmvs-sunrise.log`, Original `tmvs-original.log`, TrackMania 2 `Documents\ManiaPlanet\TMVS\tmvs-mp.log`).

---

### Which file

| You play | Download |
|---|---|
| Nations/United Forever, Nations ESWC, Sunrise, Original, TrackMania 2, without Horizon Client | `TM-Vibrant-Shaders.zip` (setup), or `TMVibrantShaders.dll` alone |
| Nations/United Forever, Nations ESWC, Sunrise, Original, with Horizon Client | `TMVS-2.3.0-horizon.zip` (four modules for Horizon's plugins folder) |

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

What 2.1 brought: [2.1.0](https://github.com/cheatoskar/TM-Vibrant-Shaders/releases/tag/v2.1.0) and [2.1.1](https://github.com/cheatoskar/TM-Vibrant-Shaders/releases/tag/v2.1.1). All changes: [changelog](https://github.com/cheatoskar/TM-Vibrant-Shaders/blob/{{TAG}}/CHANGELOG.md).
