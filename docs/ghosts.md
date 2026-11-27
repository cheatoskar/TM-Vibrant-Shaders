# How the game draws ghosts

What *Ghost colour* and *Ghost visibility* (`GhostColor`, `GhostVisibility`, `src/plugin.cpp`, `ghostBeforeDraw`) rely on. Addresses are link addresses (base 0x400000) of TMNF `TmForever.exe` (timestamp 4d431494, names from its map) and TMUF (4b9e8add); the TMUF ones were found with the masked byte compare of `tm-re/scripts/port.py`.

## What a ghost looks like on the device

My logs of 2026-11-27 (TMUF, D13) and capture 202 (a ghost beside my car):

- The whole ghost car, body and wheels, is drawn with `Vehicles\Media\Shader\SportCarGlassPC3`, two passes: multiplied (blend 9/1, DESTCOLOR/ZERO) and added (2/2, ONE/ONE). The brake discs (`SportCarBrakeDiscPC0`) are added too. The ghost writes no depth.
- It is the same shader instance my own car's windscreen uses. The shader, the blend and the textures can't tell the two cars apart.

## The exact signal: the scene item

Every game draw goes through one of the two functions TMVS already hooks for the material census and *Hide car* (`drawShaderDetour`, `drawPassDetour` in `src/engine.cpp`). Both get the draw's corpus (`CHmsCorpus`; the delayed pass keeps it at +0x00). The corpus knows which scene item it was made for:

| What | Where | Found in |
|---|---|---|
| A corpus's item | `CHmsCorpus +0x48` (`CHmsItem*`) | `CHmsCorpus::SetItem` TMNF 0x005476a0 / TMUF 0x00547550: `mov [esi+0x48], ebx`. Its only callers are `CHmsZoneDynamic::AddItem` (0x00547b30) and `CHmsZone::AddItem` (0x0054cc60): one corpus per item and zone. |
| A car's item | `CSceneMobil +0x28` (`CHmsItem*`), whose +0x14 is the car's one solid instance (body and wheels together) | `CSceneVehicleCar::NewSolidInstance` 0x007bf590 reads the solid at item +0x14 +0x68; `CGameCtnGhost::StartReplay_Prepare` calls `CHmsItem::SetDynamicType(mobil +0x28, 2)`. |
| A ghost's car | `CGameCtnGhost +0x90` (`CGameMobil*`) `+0x14` (`CSceneMobil*`) | `CGameCtnGhost::StartReplay_Prepare` TMNF 0x005e1620 / TMUF 0x005e16b0 (the same code over 256 bytes) makes the car with `CGameApp::CreatePlayerMobilInstance` (vtable +0x90), wraps it in a new `CGameMobil` (+0x14 the car) and keeps that at ghost +0x90. |
| The race's ghosts | `CTrackManiaRace +0x520`, `CFastBuffer<CGameCtnGhost*>` {count, data} | already used by the splits (`raceGhostTimes`) and checked by `tm-re/scripts/ghostsig.py`. |

So a draw is a ghost's exactly when its corpus's item is the item of one of the race's ghosts' cars: `race +0x520 -> ghost[i] +0x90 +0x14 +0x28 == corpus +0x48`. `engine::raceGhostItems` reads the list once per frame (all reads under SEH, nothing written), `engine::currentItem` is the item of the game draw in progress. Nothing of the game's code changes for it: the two hooks are the ones TMVS already had, they now also keep the corpus's item next to the shader.

Side notes from the same functions:

- `StartReplay_Prepare` keeps the first shader of the ghost's car tree at ghost +0x88 when its creation parameters ask for the see-through look (`SGhostCreationParams +0`). With the shared glass shader that pointer is no use as a signal.
- `CGameCtnApp::InternalFinalizeCreatePlayerMobilInstance` (TMNF 0x00603b70, TMUF 0x00603cd0) has a second ghost look: with `SPlayerMobilInstance +0x1c` set it gives every node of the car one new `CPlugShaderApply` without a file (diffuse 1, 1, 1, alpha 0.4, blending on). The item signal covers that one too.

## How it was checked

- The addresses: decompiled headless in Ghidra (`tm-re/scripts/decomp.ps1`), disassembled with `tm-re/scripts/disasm.py`, TMUF ported with `port.py fn` (confirmed over 256 bytes) and the `SetItem` store compared by hand in both exes.
- In the game, by the log: once per map, five seconds in, `tmvs.log` says `ghost: N ghost(s) in the race, M see-through draw(s) marked as a ghost's by its scene item (K of them at your car)`, and names each ghost shader and blend once (`ghost: a ghost's draw under ...`). When a map has ghosts but no draw carried a ghost's item, a second line says how many blended car draws the old position rule (within 2.5 m of a ghost, away from my car) would have taken, and nothing is tinted.
- Not tested in the game yet (2026-11-27).
