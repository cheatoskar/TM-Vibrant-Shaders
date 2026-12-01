## TM Vibrant Shaders 2.0.1 and Horizon modules 2.1.1

Fixes for 2.0.

- **ESWC, Sunrise, Original: natural colours at every Intensity.** A higher level made the colours louder there (Vibrant Extreme was far too green and saturated). Now the colours stay as on Forever and a higher level means more light, haze and glow.
- **No glare on the platform blocks** (Nations/United Forever): *Road sheen fix* now also covers A01's platforms and the other Stadium blocks that took the moving glare.
- **Road sheen fix only on Forever**: on ESWC, Sunrise and Original it only darkened the road, so it is off there.
- Correction to 2.0.0's notes: *Texture filtering* is Off by default (16x is the most it goes).

Tell me what breaks (with `Documents\TrackMania\TMVS\tmvs.log`; ESWC `tmvs-eswc.log`, Sunrise `tmvs-sunrise.log`, Original `tmvs-original.log`).

---

### Which file

| You play | Download |
|---|---|
| Nations/United Forever, Nations ESWC, Sunrise, Original, TrackMania 2, without Horizon Client | `TM-Vibrant-Shaders.zip` (setup), or `TMVibrantShaders.dll` alone |
| Nations/United Forever, Nations ESWC, Sunrise, Original, with Horizon Client | `TMVS-2.1.1-horizon.zip` (four modules for Horizon's plugins folder) |

Not both in the same game: with the standalone mod and the modules installed, only one runs.

### Install (Nations & United Forever)

**With the ModLoader, updates itself:** close the ModLoader, open `%LOCALAPPDATA%\TMLoader\config.yaml` with Notepad and add this line under `servers:`:

```yaml
  - 'https://cheatoskar.github.io/TM-Vibrant-Shaders/modloader/'
```

Then tick *TM Vibrant Shaders* in your profile. New versions arrive on their own from then on.

**With the setup:** download `TM-Vibrant-Shaders.zip`, extract it and run `TM-Vibrant-Shaders-Setup.exe`. It also installs into TrackMania 2, Nations ESWC, Sunrise and Original (*Install into another game folder*).

In the game `F8` opens the menu and `F7` turns the effects on and off. Step by step: [installation guide](https://github.com/cheatoskar/TM-Vibrant-Shaders/blob/{{TAG}}/docs/install.md) ([Deutsch](https://github.com/cheatoskar/TM-Vibrant-Shaders/blob/{{TAG}}/docs/INSTALL_DE.md)).

What 2.0 brought: [2.0.0 release](https://github.com/cheatoskar/TM-Vibrant-Shaders/releases/tag/v2.0.0). All changes: [changelog](https://github.com/cheatoskar/TM-Vibrant-Shaders/blob/{{TAG}}/CHANGELOG.md).
