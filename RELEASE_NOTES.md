## TM Vibrant Shaders 2.3.1 and Horizon modules 2.4.1

New clouds for Vibrant and Realistic, and even light on platforms at sunset and night.

**Nations/United Forever**
- **Realistic clouds** in Vibrant and Realistic, from Medium on: clouds of different sizes with frayed edges, and thin streaks high above them. The game's own clouds go while they are on. They cost some FPS; *Realistic clouds* (Game integration) brings the plain, faster clouds back.
- **Even light on platforms**: on sunset and night maps some platforms were about twice as bright as the ones next to them (A01, for example). That is a flaw in the game's own lighting. The mod evens it out when the map loads, with the shaders off too, and does not touch the game's files.

If you still see the game's clouds next to the new ones, set *Game clouds* (Game integration) to Off.

**OpenTMF**
- The plugin has the new values of Vibrant and Realistic, so share codes still work in both. OpenTMF 0.4.0 shows the plain clouds.

Nothing new for TrackMania 2, Nations ESWC, Sunrise and Original.

Tell me what breaks (with `Documents\TrackMania\TMVS\tmvs.log`; ESWC `tmvs-eswc.log`, Sunrise `tmvs-sunrise.log`, Original `tmvs-original.log`, TrackMania 2 `Documents\ManiaPlanet\TMVS\tmvs-mp.log`).

---

### Which file

| You play | Download |
|---|---|
| Nations/United Forever, Nations ESWC, Sunrise, Original, TrackMania 2, without Horizon Client | `TM-Vibrant-Shaders.zip` (setup), or `TMVibrantShaders.dll` alone |
| Nations/United Forever, Nations ESWC, Sunrise, Original, with Horizon Client | `TMVS-2.4.1-horizon.zip` (four modules for Horizon's plugins folder) |
| OpenTMF (needs 0.4.0 or newer) | `tmvs-look-2.3.1-windows-x64.zip`, `-linux-x64.zip` or `-android-arm64.zip` |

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
