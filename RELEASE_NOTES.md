## TM Vibrant Shaders 2.0.2 and Horizon modules 2.1.2

A fix for the map editor.

- **The map editor's 3D view is no longer black** (Nations/United Forever). With *Game HDR* on, and also with the effects off (F7) and only MSAA on, the editor showed its buttons over a black screen. The editor draws a small second view in the corner, and copying that view back covered the whole screen. Races were not affected.

Tell me what breaks (with `Documents\TrackMania\TMVS\tmvs.log`; ESWC `tmvs-eswc.log`, Sunrise `tmvs-sunrise.log`, Original `tmvs-original.log`).

---

### Which file

| You play | Download |
|---|---|
| Nations/United Forever, Nations ESWC, Sunrise, Original, TrackMania 2, without Horizon Client | `TM-Vibrant-Shaders.zip` (setup), or `TMVibrantShaders.dll` alone |
| Nations/United Forever, Nations ESWC, Sunrise, Original, with Horizon Client | `TMVS-2.1.2-horizon.zip` (four modules for Horizon's plugins folder) |

Not both in the same game: with the standalone mod and the modules installed, only one runs.

### Install (Nations & United Forever)

**With the ModLoader, updates itself:** close the ModLoader, open `%LOCALAPPDATA%\TMLoader\config.yaml` with Notepad and add this line under `servers:`:

```yaml
  - 'https://cheatoskar.github.io/TM-Vibrant-Shaders/modloader/'
```

Then tick *TM Vibrant Shaders* in your profile. New versions arrive on their own from then on.

**With the setup:** download `TM-Vibrant-Shaders.zip`, extract it and run `TM-Vibrant-Shaders-Setup.exe`. It also installs into TrackMania 2, Nations ESWC, Sunrise and Original (*Install into another game folder*).

In the game `F8` opens the menu and `F7` turns the effects on and off. Step by step: [installation guide](https://github.com/cheatoskar/TM-Vibrant-Shaders/blob/{{TAG}}/docs/install.md) ([Deutsch](https://github.com/cheatoskar/TM-Vibrant-Shaders/blob/{{TAG}}/docs/INSTALL_DE.md)).

What 2.0 brought: [2.0.0 release](https://github.com/cheatoskar/TM-Vibrant-Shaders/releases/tag/v2.0.0), fixes in [2.0.1](https://github.com/cheatoskar/TM-Vibrant-Shaders/releases/tag/v2.0.1). All changes: [changelog](https://github.com/cheatoskar/TM-Vibrant-Shaders/blob/{{TAG}}/CHANGELOG.md).
