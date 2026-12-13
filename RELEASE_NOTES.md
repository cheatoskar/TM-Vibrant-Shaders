## TM Vibrant Shaders 2.1.1 and Horizon modules 2.2.1

The minimap and calm split times on the older games, and a cleaner picture there.

**Nations ESWC, Sunrise, Original**
- **The minimap** (*Misc*, *Minimap*) in replays and the video export, as on Forever: the map's real blocks seen from above (*Real look*), the sea around Sunrise's Island, Bay and Coast maps. Never while you drive (TMX).
- **Split times no longer flicker**, and the Session panel holds still.
- **The road keeps its texture** at night and without *Game HDR*, no bright tyre-mark shapes with *Game HDR* (*Road highlight fix*, new), no washed-out ground in daylight, no light halo around pillars.
- Blue banners and boards no longer glow like neon; no mod mowing stripes over the game's own grass; no dark zone where the fine grass ends (ESWC).
- **Game shadows** (new, off by default): turns off the game's stair-stepped sun shadows, the mod's shadows do the job.

**All games**
- **The minimap can be moved**: drag it with the menu open. On Forever it also shows in replays watched from the menu.
- **Opacity** for the split times and the Session panel; both and the minimap follow the menu's theme (Stadium, Exchange, Classic).
- **Grass reach** (Forever and ESWC, *Game integration*): the fine grass around the car up to 3x as far. It costs FPS, 1.5x or 2x is the sensible range.
- **Golden Hour** looks like a late sun instead of an orange filter, **Replay Cinema** like film.
- With Horizon Client 0.4.3: Horizon's widgets (Input Display, the run widgets) in videos and photos, chosen with *Show in videos* / *Show in photos* (right-click on a widget). Not tested in my game yet.

Tell me what breaks (with `Documents\TrackMania\TMVS\tmvs.log`; ESWC `tmvs-eswc.log`, Sunrise `tmvs-sunrise.log`, Original `tmvs-original.log`, TrackMania 2 `Documents\ManiaPlanet\TMVS\tmvs-mp.log`).

---

### Which file

| You play | Download |
|---|---|
| Nations/United Forever, Nations ESWC, Sunrise, Original, TrackMania 2, without Horizon Client | `TM-Vibrant-Shaders.zip` (setup), or `TMVibrantShaders.dll` alone |
| Nations/United Forever, Nations ESWC, Sunrise, Original, with Horizon Client | `TMVS-2.2.1-horizon.zip` (four modules for Horizon's plugins folder) |

Not both in the same game: with the standalone mod and the modules installed, only one runs.

### Install (Nations & United Forever)

**With the ModLoader, updates itself:** close the ModLoader, open `%LOCALAPPDATA%\TMLoader\config.yaml` with Notepad and add this line under `servers:`:

```yaml
  - 'https://cheatoskar.github.io/TM-Vibrant-Shaders/modloader/'
```

Then tick *TM Vibrant Shaders* in your profile. New versions arrive on their own from then on.

**With the setup:** download `TM-Vibrant-Shaders.zip`, extract it and run `TM-Vibrant-Shaders-Setup.exe`. It also installs into TrackMania 2, Nations ESWC, Sunrise and Original (*Install into another game folder*).

In the game `F8` opens the menu and `F7` turns the effects on and off. Step by step: [installation guide](https://github.com/cheatoskar/TM-Vibrant-Shaders/blob/{{TAG}}/docs/install.md) ([Deutsch](https://github.com/cheatoskar/TM-Vibrant-Shaders/blob/{{TAG}}/docs/INSTALL_DE.md)).

What 2.1 brought: [2.1.0 release](https://github.com/cheatoskar/TM-Vibrant-Shaders/releases/tag/v2.1.0). All changes: [changelog](https://github.com/cheatoskar/TM-Vibrant-Shaders/blob/{{TAG}}/CHANGELOG.md).
