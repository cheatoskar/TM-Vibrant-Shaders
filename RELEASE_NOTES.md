## TM Vibrant Shaders 2.0.0 and Horizon modules 2.1.0

A cleaner picture to race with: real anti-aliasing, a solid car, calm water and roads without light bands. And better light on the older games.

Tell me what breaks (with `Documents\TrackMania\TMVS\tmvs.log`; ESWC `tmvs-eswc.log`, Sunrise `tmvs-sunrise.log`, Original `tmvs-original.log`; TrackMania 2 `Documents\ManiaPlanet\TMVS\tmvs-mp.log`).

### Cleaner picture (Nations & United Forever)

- **Real MSAA**: *Anti-aliasing* is one switch now, On by default: the game's 3D image is drawn with 4x MSAA (2x or 8x in *Image quality*), smooth at road edges, barriers and thin lines far away.
- **Your car is solid**: no more road or grates showing through the car, also with CenterSpeed.
- **Grates stay calm**: the perforated metal beside the road and on the start block no longer crawls, pops or turns solid far away.
- **No light bands on the road**: *Road sheen fix* (on) takes the bright bands along the kerbs of curves and the glare far down the road against a low sun.
- **Calm water**: the game's own water with its fine ripples smoothed (*Water look* Calm, the default).
- **Calmer shadows**: no salt-and-pepper grass and no crawling dither in the long shadows, no grain around the car.
- **Light shafts in the air**: full on the sky, faint close by, no grey veil over the road.
- **Texture filtering** (16x): road, kerbs and walls stay sharp at flat angles.

### More to set

- **Block detail** (*Game integration*): far curves stay round. 1.5x keeps the smooth block meshes to 1.5 times the distance and roads to 3 times.
- **View distance** (*Game integration*): more FPS on huge maps.
- **Intensity** (*Shaders* page): *Low*, *Medium*, *High*, *Extreme* for the built-in presets. New installations start at *Medium*; if you update, you keep *High*. Your own presets are never touched. [More](https://github.com/cheatoskar/TM-Vibrant-Shaders/blob/{{TAG}}/docs/settings.md#intensity)
- **Night**: a new night preset, calm and starry.
- **Photos and videos named after the map** (`A03-Race 2026-11-30 19-12-05.png`).

### Nations ESWC, Sunrise, Original

- Roads no longer mirror the sky: only a sheen of the track reflection (*Road gloss*, *Game integration*).
- Grass, dirt, sand, snow and rock get no reflection or wet look (*Ground materials*): no more shiny rocks in Rally.
- Snow stays white, and the scenery far around the track no longer stretches the long shadows.

### Removed

*Water look* Clear and Reflective (a saved one is read as Calm), and *Road shimmer fix*.

---

### Which file

| You play | Download |
|---|---|
| Nations/United Forever, Nations ESWC, Sunrise, Original, TrackMania 2, without Horizon Client | `TM-Vibrant-Shaders.zip` (setup), or `TMVibrantShaders.dll` alone |
| Nations/United Forever, Nations ESWC, Sunrise, Original, with Horizon Client | `TMVS-2.1.0-horizon.zip` (four modules for Horizon's plugins folder) |

Not both in the same game: with the standalone mod and the modules installed, only one runs.

### Install (Nations & United Forever)

**With the ModLoader, updates itself:** close the ModLoader, open `%LOCALAPPDATA%\TMLoader\config.yaml` with Notepad and add this line under `servers:`:

```yaml
  - 'https://cheatoskar.github.io/TM-Vibrant-Shaders/modloader/'
```

Then tick *TM Vibrant Shaders* in your profile. New versions arrive on their own from then on.

**With the setup:** download `TM-Vibrant-Shaders.zip`, extract it and run `TM-Vibrant-Shaders-Setup.exe`. It also installs into TrackMania 2, Nations ESWC, Sunrise and Original (*Install into another game folder*).

In the game `F8` opens the menu and `F7` turns the effects on and off. Step by step: [installation guide](https://github.com/cheatoskar/TM-Vibrant-Shaders/blob/{{TAG}}/docs/install.md) ([Deutsch](https://github.com/cheatoskar/TM-Vibrant-Shaders/blob/{{TAG}}/docs/INSTALL_DE.md)).

All changes: [changelog](https://github.com/cheatoskar/TM-Vibrant-Shaders/blob/{{TAG}}/CHANGELOG.md).
