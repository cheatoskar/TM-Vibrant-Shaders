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

`tools/opentmf/parity.py` on four of my captures (2560x1440: 449 day with the sun in view, 462 sunset, 463 night,
444 day without the sun). Both sides start from the same HDR image: the game's picture, linearised, with TMVS'
lighting pass cut out in a copy of `tmvs.hlsl` that only the script uses (that pass also tames the sun glare the
game bakes into the road, which no screen pass can do). "Effect" is how much the case changes TMVS' own image
(mean difference to its neutral image, 8-bit steps), the rest is TMVS against the pack, worst of the four captures.

| Case | Effect | Mean diff. | 99th pct. | Pixels off > 4 | > 16 |
|---|---|---|---|---|---|
| neutral (tone curve only) | - | 0.51 | 2 | 0.88 % | 0.58 % |
| Exposure 0.6 | 11.5 - 17.0 | 0.41 | 1 | 0.48 % | 0.34 % |
| AutoExposure 1 | 0.8 - 4.2 | 0.53 | 2 | 0.84 % | 0.55 % |
| Contrast 1.3 | 10.3 - 11.1 | 0.49 | 7 | 1.50 % | 0.13 % |
| Saturation 1.5 | 3.1 - 12.3 | 1.51 | 32 | 5.45 % | 2.80 % |
| Vibrance 0.8 | 1.4 - 4.2 | 0.58 | 4 | 0.98 % | 0.73 % |
| Temperature 0.5, Tint -0.4 | 1.9 - 3.2 | 0.55 | 2 | 0.80 % | 0.53 % |
| Lift/Gamma/Gain | 36 - 47 | 0.48 | 1 | 0.60 % | 0.44 % |
| SplitToning 1 | 1.3 - 1.5 | 0.52 | 2 | 0.86 % | 0.59 % |
| ToneKnee 0.85 | 0.6 - 1.4 | 0.36 | 1 | 0.44 % | 0.00 % |
| Bloom 0.3, BloomRadius 0.9 | 5.0 - 9.1 | 0.61 | 3 | 0.95 % | 0.72 % |
| Bloom on light above white (x16) | 10.9 - 28.9 | 0.45 | 1 | 0.60 % | 0.44 % |
| LensFlare 1 on light above white (x16) | 0 - 1.5 | 0.51 | 2 | 0.88 % | 0.58 % |
| ChromaticAberration 1 | 2.2 - 7.4 | 0.56 | 2 | 0.86 % | 0.59 % |
| Vignette 0.8 | 6.2 - 12.3 | 0.68 | 5 | 1.04 % | 0.68 % |
| FilmGrain 0.15 | 3.5 - 5.1 | 7.14 | 24 | 58 % | 8.6 % |
| Sharpen 1 | 0.03 - 0.43 | 0.52 | 3 | 0.93 % | 0.58 % |
| DepthOfField 1, focus 12 m | 7.9 - 18.6 | 0.78 | 5 | 1.23 % | 0.03 % |
| LUT (a warm test look) | 5.3 - 6.8 | 0.58 | 5 | 1.01 % | 0.45 % |
| Vibrant, Medium | 3.0 - 5.1 | 0.94 | 17 | 2.57 % | 1.06 % |
| Vibrant, Extreme | 4.8 - 7.3 | 1.18 | 22 | 2.77 % | 1.41 % |
| Realistic, Medium | 3.7 - 4.9 | 0.57 | 3 | 0.92 % | 0.63 % |
| Golden Hour, High | 4.1 - 4.9 | 0.84 | 6 | 1.07 % | 0.61 % |
| Dreamy, Medium | 6.9 - 9.3 | 0.86 | 6 | 1.15 % | 0.73 % |
| Night, Medium | 1.5 - 3.0 | 0.65 | 3 | 0.85 % | 0.54 % |
| Replay Cinema, Extreme | 5.9 - 10.7 | 1.38 | 8 | 3.78 % | 0.23 % |

On the three day and sunset captures every case except grain stays below 0.05 % of pixels off by more than 4
(depth of field and Replay Cinema: up to 1.2 and 3.8 %, the bokeh's sample noise). The worst values above are
all from the night capture 463, and there only on floodlights and neon: TMVS lifts what the game drew nearly
white on night maps when *Game light sources* is off (`NightSurfaces`), which the reference had to be (its
lamp light needs the lighting pass). With TMVS' default (on) that step does not run. Saturation 1.5 pushes these
lamps furthest. Film grain is the same noise function on a different frame clock: equally strong (the
same mean change), not the same pixels. The lens flare shows only where far light above 2.5 meets a visible sun
(449, 462); OpenTMF's scene rarely gets that bright (see above).

Not compared: `GameHdr` on (the wide shoulder needs the game's float image in the previewer), auto exposure
and auto focus over time (the pack has none), and everything the reference had cut out.
