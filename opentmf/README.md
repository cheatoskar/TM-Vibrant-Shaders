# TMVS for OpenTMF: the shader pack `tmvs-look`

OpenTMF (the Rust rebuild of TrackMania Nations/United Forever, wgpu) takes shader packs in WGSL instead of a
Direct3D 9 proxy (OpenTMF `docs/PLUGIN-API.md`, section 8, draft rev. 2). This folder is my port of the TMVS screen
passes to that format: the same look, the same setting names, the same presets at the same Intensity levels.
Nothing here is published, and the D3D9 mod is not touched by it.

## What is in the pack

| TMVS (settings) | Pass(es) | Slot |
|---|---|---|
| Depth of field: `DepthOfField`, `FocusDistance` (0 = auto focus), `BokehSize`, `CinematicOnlyInReplays` | `dof-blur`, `dof-smooth`, `dof-composite` (PS_DofBlur, PS_Cinematic) | hdr |
| Bloom: `Bloom`, `BloomRadius` | `bloom-down-1..6`, `bloom-up-5..1` (PS_BloomDown, PS_BloomUp) | hdr |
| Auto exposure: `AutoExposure` (meter) | `exposure-meter` (PS_Luminance) | hdr |
| Chromatic aberration, lens flare, exposure, white balance, contrast, lift/gamma/gain, vibrance, saturation, split toning, tone curve (`ToneKnee`, `GameHdr`), vignette: `ChromaticAberration`, `LensFlare`, `Exposure`, `Temperature`, `Tint`, `Contrast`, `Lift`, `Gamma`, `Gain`, `Vibrance`, `Saturation`, `SplitToning`, `SunColor`, `SkyColor`, `GameSunColor`, `Vignette` | `final` (PS_Final up to the vignette) | hdr |
| Colour look (LUT): `Lut`, `LutAmount`; film grain and dither: `FilmGrain` | `display` | after-scene |
| Sharpen (CAS): `Sharpen` | `sharpen` (PS_Sharpen) | after-scene |

`GodRays`, `GodRayDecay` and `AOStrength` are params bound to the host's improved look (`host: improved.*`):
OpenTMF already has TMVS' light shafts and ambient occlusion there, the pack does not draw them a second time.

Looks: `looks/<preset>.ini` is the preset at Intensity Medium (the default of a new TMVS installation),
`looks/<preset>-low|-medium|-high|-extreme.ini` the four levels, all 15 built-in presets, in TMVS' preset format
(`[Preset]`, `[Info] Description=`). They hold only the keys the pack has. `per_mood` picks Vibrant by day,
Golden Hour at sunrise and sunset, Night at night.

## What is not in it

Everything of TMVS that needs more than the image and its depth: haze and fog (height fog needs the world's up
direction and the camera's height), shadows, light, the sun glare tame on the road, neon and lamp light, sky
modes, weather, water and reflections, the neon trail, motion blur, TAA, anti-aliasing. Some of it OpenTMF
already draws itself (its improved look), the rest needs host functions. Differences inside the ported passes:

- **Auto exposure** is measured every frame and not eased over 0.6 s (packs keep nothing between frames):
  after a cut the exposure jumps at once. The same for the auto focus of the depth of field (0.25 s in TMVS).
- **Depth of field with `CinematicOnlyInReplays`** (on by default) stays off until the host tells the pack that a
  replay or the video export runs. No focus on the car and no click focus (photo mode).
- **Lens flare** comes only from light above 2.5 on 1/8 resolution. In TMVS that is the sun's disc and lamps with
  the game's float image; OpenTMF's scene rarely goes above white, so the ghosts mostly stay away.
- **LUT:** the pack binds `luts/neutral.cube` until the host can bind the one `Lut` picks (TMVS' `luts` folder).
- **Grain** is the same hash as TMVS, but the frame clock differs, so the noise is not the same pixels.

The host requirements are in my hand-off list for the OpenTMF side (not in this repo).

## Files and tools

- `tmvs-look/plugin.json`: written by `tools/opentmf/make_manifest.py` (params with TMVS' ranges and labels from
  `tools/opentmf/fields.csv`, defaults = Vibrant at Medium).
- `tmvs-look/looks/*.ini`: written by `tools/opentmf/make_looks.py` from the mod's own preset code
  (`tools/presetdump.cpp`, `tmvs_presetdump`: applyPreset + applyIntensity for every preset and level).
- `tools/opentmf/wgsl-check`: Rust, wgpu 31 and naga 31 (the versions OpenTMF uses). `validate` checks every pass
  with the host's prelude, `run` runs the pack headless on a frame, `compare` measures two images.
- `tools/opentmf/tmcap.py`: a TMVS capture (F12, `.tmcap`) as the runner's input (image, OpenTMF depth, frame values).
- `tools/opentmf/parity.py`: the pack against the mod's HLSL (`tmvs_preview`), effect by effect.
- `tools/opentmf/package.py`: the ZIP and its index entry (`2.3.0+any`) for OpenTMF's plugin index, locally.

```
cmake --build <build> --config Release --target tmvs_presetdump tmvs_preview
python tools/opentmf/make_looks.py <build>/Release/tmvs_presetdump.exe      (also writes plugin.json)
cargo build --release --offline --manifest-path tools/opentmf/wgsl-check/Cargo.toml
tmvs-wgsl-check validate opentmf/tmvs-look
python tools/opentmf/parity.py <build>/Release/tmvs_preview.exe tmvs-wgsl-check.exe <work dir> capture_449.tmcap ...
```

## How close it is

RESULTS
