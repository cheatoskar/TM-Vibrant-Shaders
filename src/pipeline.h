#pragma once
#include "casters.h"
#include "gfx.h"
#include "readback.h"
#include "settings.h"
#include <d3d9.h>
#include <string>
#include <vector>

namespace tmshaders {

// The post-processing pipeline. Device-agnostic: used by the game plugin and by the
// offline previewer (tools/preview), which feeds it recorded frames.
class Pipeline {
public:
    struct Inputs {
        IDirect3DTexture9* color = nullptr; // scene colour (sRGB, 8 bit)
        // The game's image from its float target (GameHdr): light above 1.0 kept. Null = only
        // the 8-bit one. The guesses (lamps, glow, spill) stay on `color`.
        IDirect3DTexture9* hdr = nullptr;
        // The light the game's additive draws added (glows, halos; float, already inside `hdr`).
        // With EngineLights it is the light source instead of the guess. Null = none.
        IDirect3DTexture9* added = nullptr;
        IDirect3DTexture9* depth = nullptr; // raw hardware depth in .r (INTZ or R32F)
        // The INTZ texture whose stencil holds the game's materials when `depth` is a copy of part
        // of it (RenderScale: the scene lies in its top left corner, where a target of the scene's
        // size finds it). Null = depth itself.
        IDirect3DTexture9* stencil = nullptr;
        // GameGBuffer: the normals the game's patched shaders wrote (A16B16G16R16F: world normal,
        // distance from the eye in w, 0 = none). Used with the setting on, where they belong to the
        // surface the depth shows; elsewhere the normal comes from the depth. Null = none.
        IDirect3DTexture9* gbuffer = nullptr;
        // GameLight: the light the game's patched shaders lit each surface with (A16B16G16R16F: rgb,
        // distance from the eye in w, 0 = none). With the setting on (and EngineLights) the night
        // sky's darkening and tint step back where it says the game's lamps light the surface,
        // where it belongs to the surface the depth shows. Null = none.
        IDirect3DTexture9* gameLight = nullptr;
        UINT width = 0;
        UINT height = 0;
        // RenderScale: the size of `output` when the scene came in smaller (width x height, the size
        // the game drew it at): every pass runs at the small size and the finished image goes up to
        // this one with FSR 1 at the end (EASU, then RCAS by FsrSharpness; the look's Sharpen is
        // skipped then). 0 = output is width x height.
        UINT outputWidth = 0;
        UINT outputHeight = 0;
        float lensEyeShift = 0.0f; // VR: uv.x shift putting the lens drops on a plane in front of both eyes (0 = on the lens)
        float view[16] = {};
        float projection[16] = {};
        float sunDirection[3] = {0.0f, 1.0f, 0.0f}; // world space, towards the sun
        bool sunKnown = false;
        float sunColor[3] = {1.0f, 1.0f, 1.0f};     // the game's light colour
        bool sunColorKnown = false;
        // The game's moon was moved to the black hole or taken out (EngineMoon): a night map
        // whose light the game now matches to the black hole, nothing of a sun baked anywhere.
        bool moonReplaced = false;
        float time = 0.0f;
        // false for extra cameras in the same frame (replay camera blends): they must not
        // touch temporal history (TAA, motion blur, exposure, focus).
        bool temporal = true;
        // What moves on over time with the clock (dt, exposure, fog colour, the lens' shelter, rain
        // camera, spray, water, trail, height map): -1 = the temporal frames (as before), 1 = this
        // call, 0 = not this call. VR: the left eye steps, the right one shows the same values
        // (with a history per eye they were stepped by both eyes in turn).
        int stepWorld = -1;
        bool vrEye = false; // a VR eye: no shutter smear of the rain from head turns
        // TAA jitter of this frame's projection, as the uv shift of the image content.
        float jitter[2] = {};
        // Water surfaces from the game: block water height, sea level, state 1 = known,
        // -1 = unknown (guess from the colour).
        float water[3] = {0.0f, 0.0f, -1.0f}; // lowest, highest, kind: 1 sea, 2 Stadium water blocks, 0 none reported (measured), -1 no engine (colour guess)
        // What lay under the game's water: its depth (raw, R32F) and image (the game's target's format),
        // copied just before its first water draw (WaterClarity sees the real floor). Null: guessed.
        IDirect3DTexture9* waterFloorDepth = nullptr;
        IDirect3DTexture9* waterFloorColour = nullptr;
        // The player drives (not a replay / intro): the neon trail records the car.
        bool driving = true;
        // Where the engine draws the player's car (world space, about the height of the wheel
        // centres): the neon trail follows it, also off screen. Unknown (no engine): found in
        // the depth buffer below the screen centre.
        bool carKnown = false;
        float carPosition[3] = {};
        // The car's up (its roof's way, unit length): the trail lies flat on banked curves, walls
        // and loops. The world's up when not known (the depth buffer's car).
        float carUp[3] = {0.0f, 1.0f, 0.0f};
        // The car's whole pose for the spray (engine::carPose: while driving the player's car, in
        // the replay editor and its export the car the clip's cameras show): its axes (unit, world)
        // and where its tyres touch the road in them (front axle, rear axle along forward, half
        // the track, height along up; m from carPosePosition). Unknown: the spray finds the car
        // in the depth buffer as before.
        bool carPoseKnown = false;
        float carPosePosition[3] = {};
        float carForward[3] = {0.0f, 0.0f, 1.0f};
        float carRight[3] = {1.0f, 0.0f, 0.0f};
        float carPoseUp[3] = {0.0f, 1.0f, 0.0f};
        float carWheels[4] = {1.7f, -1.2f, 0.86f, -0.35f};
        // A clip of the map plays while the player drives (driving is false then): the trail
        // records the car on.
        bool clipInRace = false;
        // The engine gave the car's position a moment ago: a frame without it records nothing
        // (no fall back to the depth search, a new line starts after the gap).
        bool carFromEngine = false;
        // DofAutofocus Car: the car the depth of field focuses on (world, as carPosition). The
        // engine's position; in the photo mode also the last one it gave (a paused game may not
        // report it, and the car stands still then). Unknown: the focus stays in the middle.
        bool focusCarKnown = false;
        float focusCar[3] = {};
        // Photo mode: effects reach 3x farther, a larger height map, no car assumed in the
        // middle of the screen.
        bool photo = false;
        // The game's video export: photo mode's depth of field (full resolution, many samples,
        // no noise) for a moving camera.
        bool video = false;
        // Development (dev.ini WaterSplashTest, the previewer's --splash): a car that is not there
        // enters the water where the middle of the lower screen meets it. x seconds since it entered (< 0 off), y its
        // speed (m/s), z entry angle (degrees), w 1 the splash, 2 the car driving through the
        // water (wake and bow wave), 3 dripping after it came out (x seconds since).
        float splashTest[4] = {-1.0f, 0.0f, 0.0f, 0.0f};
        // Another sub-pixel sample of the frame just shaded (the export's supersampling, into
        // the same target): looks like that frame, reads its history (motion blur, focus,
        // exposure) but advances none of it. temporal is false.
        bool repeat = false;
        // The video export's own frames (the plugin hands its encoder what the pipeline made, not
        // the game's 8-bit average of its samples): 0 off; 1 this sample's lit HDR scene is added
        // to the frame's float sum and nothing is written; 2 added too, then the average is graded
        // into `output` once (bloom, exposure and the grade see the frame, not one sample).
        int accumulate = 0;
        bool accumulateFirst = false; // the frame's first sample: the sum starts over
        // `output` is a float target (the export's frame): no 8-bit dither in the final pass, and
        // FXAA instead of SMAA (which reads and writes 8-bit sRGB).
        bool floatOutput = false;
        // HDR10 video (with floatOutput): the tone curve ends at this many times the game's white
        // instead of at it, and `output` holds linear light (1 = that white); 0 = SDR.
        float hdrPeak = 0.0f;
        // Accumulation depth of field (the plugin moves the camera's eye over the lens between the
        // samples): the screen-space blur stays off, the focus distance is still measured.
        bool lensDof = false;
        // Focus on this point of the screen (uv), -1 = the usual spot (the car, the road ahead).
        float focusPoint[2] = {-1.0f, -1.0f};
        // Hi-res photo tiles: exposure, focus and the haze colour keep their values (each tile
        // sees another part of the view).
        bool freeze = false;
        // Colour look-up table (setLut) mixed in after the grade: 0 = off, 1 = fully.
        float lut = 0.0f;
        // The stencil of the depth texture holds the game's material classes (the plugin
        // tagged the game's draws): lamps, cars, glass, grass are known, not guessed.
        unsigned overlayDraws = 0; // draws of other mods' code in this frame's camera (stencil kOverlayBit)
        bool materials = false;
        // F12's frame: the stencil holds each material's own id (1..255) instead of its class,
        // materialClasses[id] is that class (engine::Material; plus kSelfLitIdFlag: a booster pad). The mask is built from it and
        // readMaterialIds gives the ids (capture_NNN.mat).
        const unsigned char* materialClasses = nullptr;
        // The previewer: the mask itself (from capture_NNN.mat; r light, g car 1 / glass .5 /
        // grass .25, b water, a .5 booster pad), instead of the stencil. Needs `materials`.
        IDirect3DTexture9* materialMask = nullptr;
        // The neon strips are known by their material (class kNeonClass, from its textures): with
        // `materials`, the mask's g is 0 on them and kNotNeonG on everything else that was 0 (no
        // car, glass or grass), and their glow takes those pixels only. False: found by their
        // colour, pixel by pixel. The previewer: a capture_NNN.mat with that class.
        bool neonMaterials = false;
        // The 2006 engine's ground materials (LegacyMaterials, with `materials`): the grass class (all their
        // ground) also gets no wet sheen (u_Neon.y), not only no dry reflection and no puddles. False: as on Forever.
        bool legacyMaterials = false;
        // The 2006 engine (ESWC, Sunrise, Original): what the game drew white keeps its colour through
        // the grade (snow stays white; the final pass reads the game's image for it).
        bool legacy = false;
        // The game's sky is painted, clouds and all (every environment but Stadium): no realistic clouds over it.
        bool paintedSky = false;
        // CasterShadows: draws the game's static meshes into depth maps seen from this light
        // (towards it, world space; camera: world position), inside the pipeline's state save;
        // false while no map is complete. Null: no such maps (the previewer replays no draw calls).
        bool (*casterMap)(IDirect3DDevice9* device, const float sunWorld[3], const float camera[3], casters::Maps& out) = nullptr;
    };

    // A 3D colour look-up table (A8R8G8B8, x = red, y = green, z = blue; size 0 = none).
    // Kept on the CPU and uploaded when needed (also after a device reset).
    void setLut(const std::vector<uint32_t>& texels, int size);

    // The game's materials in the stencil: classes 1..kMaterialClasses (engine::Material) in
    // the low three bits, kAddedLightBit where the game added light on top (headlight pools,
    // glows). Debug view "Materials" shows them (lamps yellow, cars red, glass cyan, water blue,
    // added light magenta).
    static constexpr int kMaterialView = 8;
    static constexpr int kMaterialClasses = 7;
    static constexpr unsigned long kAddedLightBit = 0x08;
    // Where another mod's code drew (CenterSpeed's digits): TAA takes the current frame there.
    static constexpr unsigned long kOverlayBit = 0x10;
    // A booster pad (engine::selfLitDecal: the turbo and TurboRoulette decals over the road): the game's
    // own colour is kept there (no shadows, night darkening, relighting or reflections). Set by the decal's
    // draw with the class of the road below kept, cleared by any depth-writing draw over it. The mask's
    // alpha: kSelfLitAlpha (with added light on top: kSelfLitAddedAlpha; added light alone: 1).
    static constexpr unsigned long kSelfLitBit = 0x20;
    static constexpr unsigned char kSelfLitIdFlag = 0x80; // in Inputs::materialClasses
    static constexpr float kSelfLitAlpha = 0.5f;
    static constexpr float kSelfLitAddedAlpha = 0.75f;
    // The neon strips' class (engine::Material::Neon) and, with Inputs::neonMaterials, the mask's
    // g everywhere else that had none (28/255 = 0.11): the strip test's "no car, glass or grass"
    // (g < 0.1) is then "a neon material" at no cost in the lighting pass (at its slot limit),
    // and every other use of g reads it as before (grass .25 +- .1, car .75, debug view .125).
    static constexpr int kNeonClass = 6;
    static constexpr unsigned kNotNeonG = 28;
    // Dirt (engine::Material::Dirt): g 77/255 = 0.30, inside the lighting pass's grass test
    // (.25 +- .1: no mirror and no water) at no cost in its slots and registers; only its puddles
    // tell them apart (g < .275 grass). The debug view shows it as grass.
    static constexpr int kDirtClass = 7;
    static constexpr unsigned kDirtG = 77;
    // A class's g in the mask (0..255): car 255, glass 128, grass 64, dirt 77, else `other`.
    static constexpr unsigned classG(int c, unsigned other) {
        return c == 2 ? 255u : (c == 3 ? 128u : (c == 4 ? 64u : (c == kDirtClass ? kDirtG : other)));
    }

    // The sky replaces the game's sun (night skies, the black hole): its baked light comes out
    // on day maps and its halo is hidden.
    static bool skyReplacesSun(const Settings& s) {
        return (s.skyMode >= 2 && s.skyMode != 5) || ((s.skyMode == 3 || s.skyMode == 5) && s.skyEffectSize > 0.0f);
    }

    // The look has its own sky (Clear included) or its own clouds: the game's cloud sprites would drift in front of
    // them (GameSkyClouds keeps them).
    static bool replacesGameClouds(const Settings& s) { return !s.gameSkyClouds && (s.skyMode >= 1 || s.volumetricClouds > 0.0f); }

    // The black hole of the space skies lights the scene instead of the sun; `toward` is the
    // world direction towards it (it turns with the sky).
    static bool blackHoleLights(const Settings& s) { return (s.skyMode == 3 || s.skyMode == 5) && s.skyEffectSize > 0.0f; }
    static void blackHoleDirection(const Settings& s, float toward[3]);

    // Neon trail: start over (new map) / a new run (race restart: the earlier runs stay as
    // TrailKeepRuns says, else it starts over) / start a new line (respawn).
    void resetTrail() {
        m_trailReset = true;
        m_trailTiltLogged = false;
    }
    void newTrailRun() { m_trailNewRun = true; }
    // Photo mode's compare split: this (the preset's side) draws `from`'s trail, its points, runs
    // and clock as they are (read only), and records none (the game is paused there: its own
    // ring buffer stayed empty, the preset was compared without the trail your side has). Each
    // frame before render; nullptr: its own again.
    void shareTrail(const Pipeline* from);
    void breakTrail() {
        m_trailBreak = true;
        m_trailRespawnAt = m_trailTime;
    }

    // Restart or respawn: the height map starts over. The respawn camera shows the player's
    // car from outside the area kept out of the map, and the ground under the parked car is
    // never seen again to correct it: it would cast blotchy shadows around the car.
    void resetHeights() { m_heightReset = true; }
    // A restart or a new map: the roofs and bridges remembered for the rain are gone too.
    void resetCeilings() { m_ceilingValid = false; }
    // A new map: the sea level measured from the water material is the last map's.
    // (And the lamp glare's render targets get another try if they failed.)
    void resetSeaLevel() {
        m_lampFailed = false;
        m_seaKnown = false;
        m_waterMaterialSeen = false;
        m_waterRead.cancel();
    }

    // shaderDir: folder containing tmvs.hlsl; empty = embedded copy.
    bool init(IDirect3DDevice9* device, const std::wstring& shaderDir);
    bool ready() const { return m_ready; }
    // Whether a frame since the last call wanted the CasterShadows maps (long shadows or the
    // volumetric light, with a sun): while none does, the plugin pauses their recording.
    bool consumeCastersWanted() {
        const bool wanted = m_castersWanted;
        m_castersWanted = false;
        return wanted;
    }
    void release();
    // Before a device reset: what the reset loses (render targets, default-pool buffers, the
    // state block, queries). The shaders and vertex declarations live through a reset and are
    // kept, so init() afterwards doesn't create the passes again.
    void releaseForReset();
    bool reloadShaders(IDirect3DDevice9* device);
    const std::string& lastError() const { return m_lastError; }
    // The F8 menu's glass (Stadium theme): what the back buffer holds now, made small and soft by halving it four
    // times (StretchRect, linear), 1/16 of its size; drawn stretched over the screen behind the menu. Outside
    // BeginScene/EndScene. Null: it can't (a multisampled back buffer): the menu takes its tint alone.
    IDirect3DTexture9* menuBackdrop(IDirect3DDevice9* device);

    // Device state is saved/restored around the pipeline (render targets excluded).
    void beginStateSave(IDirect3DDevice9* device);
    void endStateSave(IDirect3DDevice9* device);

    // Writes the final image to `output` (must not be inputs.color). False: nothing was written
    // (not ready, no targets).
    bool render(IDirect3DDevice9* device, const Inputs& inputs, const Settings& settings, IDirect3DSurface9* output);

    // Video export: the finished frame `frame` (sRGB values in a float target) into the encoder's
    // planes (PS_ExportLuma, PS_ExportChroma): `luma` videoW / 4 x videoH and `chroma` videoW / 4 x
    // videoH / 2, A16B16G16R16 holding P010 codes when tenBit, else A8R8G8B8 holding NV12 bytes,
    // so a plain read of the two gives the encoder's buffer row by row. crop (uv: x, y, w, h): the
    // part of the frame the video shows. dither: the 8-bit dither in steps (0 none, 1 one step).
    // hdrWhite > 0 (tenBit only): the frame is linear light (Inputs::hdrPeak), 1.0 = that many nits,
    // and the planes are PQ in BT.2020 (HDR10).
    bool exportPlanes(IDirect3DDevice9* device, IDirect3DTexture9* frame, UINT videoW, UINT videoH, const float crop[4], bool tenBit, float dither,
                      float hdrWhite, gfx::Target& luma, gfx::Target& chroma);
    // The HDR10 frame (linear light) on the screen during the export: cut to white, in sRGB.
    bool showLinear(IDirect3DDevice9* device, IDirect3DTexture9* frame, IDirect3DSurface9* target, const RECT& area);
    // The spray since the last call (frames that drew the rain and moved its clock): how fast the
    // car went for it and how much it threw; for the export's log (my export showed none).
    struct SprayStats {
        unsigned frames = 0, throwing = 0; // throwing: above 4 m/s with an amount
        float topSpeed = 0.0f, speedSum = 0.0f, topAmount = 0.0f;
    };
    SprayStats takeSprayStats() {
        const SprayStats s = m_sprayStats;
        m_sprayStats = SprayStats();
        return s;
    }
    // The 16-bit unorm render target P010 needs (else 10 bits aren't offered).
    static bool tenBitPlanesSupported(IDirect3DDevice9* device);
    // The 1x1 R32F target with the focus distance (metres) the auto focus measured last (0 = none
    // yet), or null. The export reads it back with each frame's planes (PlaneReadback).
    const gfx::Target* focusTarget() const { return m_focus[m_focusIndex].valid() ? &m_focus[m_focusIndex] : nullptr; }

    // Capture helpers.
    bool readColor(IDirect3DDevice9* device, IDirect3DSurface9* surface, std::vector<uint32_t>& out);
    bool readDepth(IDirect3DDevice9* device, IDirect3DTexture9* depth, std::vector<float>& out);
    // Copies part of the scene depth (area in pixels) into `out` (R32F, the area's size): the
    // pipeline then runs on a camera that draws into part of the screen (MediaTracker editor).
    bool copyDepthArea(IDirect3DDevice9* device, IDirect3DTexture9* depth, const RECT& area, gfx::Target& out);
    // The same for a colour target (GameHdr's float scene, its added light): `area` of `source`
    // into `out` (the source's format, the area's size), as it is, alpha too.
    bool copyColorArea(IDirect3DDevice9* device, IDirect3DTexture9* source, const RECT& area, gfx::Target& out);
    // The game's image from its float target (GameHdr) into `target` (the game's own render
    // target, same size), cut to 0..1 as that 8-bit target would have it. Only inside `area`
    // (the camera's viewport): the rest of the game's target keeps what it had.
    bool resolveScene(IDirect3DDevice9* device, IDirect3DTexture9* scene, IDirect3DSurface9* target, const RECT& area);
    // Adds `added` (the light the game's additive draws put into a target of their own) into
    // the float scene `target`, inside `area`, as it is.
    bool addScene(IDirect3DDevice9* device, IDirect3DTexture9* added, IDirect3DSurface9* target, const RECT& area);
    // The float scene's colour no higher than kSceneCeiling inside `area` (in place, MIN blending).
    // A safety net: the game's real light stays far below it (45 captures of 2026-10: at most 3.13
    // with its added light), so the image only changes where something went wrong (a sky that
    // added up over frames reached 495 on B13-Obstacle: Bloom made white blobs of it).
    bool capScene(IDirect3DDevice9* device, IDirect3DSurface9* target, const RECT& area);
    static constexpr float kSceneCeiling = 4.0f;
    // The rows above (top) and below (bottom) a full-width `area` of `target` (the replay menu's
    // band): the area's shaded image `band` (its size) mirrored at the area's edges (rows farther
    // out than the band is high stay as they are), or black with no band.
    bool fillBars(IDirect3DDevice9* device, IDirect3DTexture9* band, IDirect3DSurface9* target, const RECT& area, bool top, bool bottom);
    // RenderScale: the part `from` of the float scene stretched over `to` of `target` (bilinear,
    // cut to 0..1 as the game's 8-bit target would have it): a scaled camera that isn't shaded
    // the scaled way (or not at all) still fills the screen.
    bool stretchScene(IDirect3DDevice9* device, IDirect3DTexture9* scene, const RECT& from, IDirect3DSurface9* target, const RECT& to);
    // `source` point sampled at w x h into `out` (format): what the game would have drawn at that
    // size (the previewer's RenderScale). depth: `source` holds raw depth in .r (out R32F).
    // offset (source uv): which of the source pixels under each output pixel is taken (the
    // previewer's --jitter: a jittered raster).
    bool downscale(IDirect3DDevice9* device, IDirect3DTexture9* source, gfx::Target& out, UINT w, UINT h, D3DFORMAT format, bool depth,
                   float offsetU = 0.0f, float offsetV = 0.0f);
    // RenderScale on: a change of size between the scaled and the full image (photo mode, an F12
    // capture, a fallback frame) keeps what belongs to the world rather than the screen: the height
    // map, the neon trail, rain, the exposure, focus and sky colour. Off: a new size starts
    // everything over, as before.
    void keepWorldOnResize(bool keep) { m_keepWorld = keep; }
    // Reads a float colour target (A16B16G16R16F) back as raw half floats, RGBA, rows top-down.
    bool readHalfColor(IDirect3DDevice9* device, IDirect3DSurface9* surface, std::vector<uint16_t>& out);
    // The material id of every pixel (one byte, rows top-down), after a frame rendered with
    // Inputs::materialClasses.
    bool readMaterialIds(IDirect3DDevice9* device, std::vector<uint8_t>& out);

    // VR (TAA in VR): each eye keeps its own history over frames (TAA, bounce light, neon spill
    // and glow, the previous camera). Before rendering an eye, select it: the other eye's set is
    // swapped in. -1: no eyes (a mono frame); entering or leaving the eyes drops the other set.
    void selectEye(IDirect3DDevice9* device, int eye);

    // Resets temporal state (exposure, TAA, motion blur, long-shadow height map).
    void resetHistory() {
        m_historyValid = false;
        m_havePrevious = false;
        m_rainCameraValid = false;
        m_carPrevValid = false;
        m_headValid = false;
        m_heightValid = false;
        m_skyValid = false;
        m_shelterValid = false;
        m_postTimeValid = false;
        m_stepValid = false;
        m_accumWeight = 0.0f;
    }

    // The HLSL the pipeline compiles while it runs (vertex shaders of the height map, trail and
    // rain, small helpers): gfx::precompile compiles them ahead, off the render thread.
    static void runtimeShaders(std::vector<gfx::ShaderSource>& out);

    // GPU timing per pass with timestamp queries (results arrive a few frames late).
    // outerDisjoint: the caller's own frame-wide TIMESTAMPDISJOINT bracket (perflog) is open
    // around the next renders: the pipeline opens none of its own inside it (two open at once
    // are untested off NVIDIA) and checks its stamps for sense instead.
    void setProfiling(bool enabled, bool outerDisjoint = false) {
        m_profiling = enabled;
        m_outerDisjoint = outerDisjoint;
    }
    void collectProfile(bool wait); // wait = block until every issued frame is resolved
    // The previewer's A/B of the neon spill over frames (--nospillhistory: each frame on its own,
    // as before 1.4.0).
    void setSpillHistory(bool on) { m_spillHistoryOn = on; }
    void setNeonHistory(bool on) { m_neonHistoryOn = on; }
    int passCount() const { return kProfileSlots; } // the passes, then the CasterShadows maps' drawing
    static const char* passName(int pass);
    float passTime(int pass) const { return m_passMs[pass]; } // smoothed milliseconds
    float totalTime() const { return m_totalMs; }

private:
    enum Pass {
        kLinearDepth,
        kPrepare,
        kDownsampleND,
        kHeightMerge,
        kHeightSplat,
        kOcclusionShadow,
        kBilateralBlur,
        kShadowHeight,
        kVolumetric,
        kGI,
        kGITemporal,
        kSkyClear, // one entry per sky mode (1..5), in mode order
        kSkyStars,
        kSkyBlackHole,
        kSkyAurora,
        kSkyRing,
        kAuroraHalf,
        kSkyAverage,
        kShelter,
        kClouds,
        kReflect,
        kSpillDown,
        kSpillBlur,
        kLighting,
        kRainDrop,
        kRainSplash,
        kSpray,
        kTrailPoint,
        kTrail,
        kSnowFlake,
        kFocus,
        kDofBlur,
        kCinematic,
        kRayMask,
        kRayBlur,
        kBloomDown,
        kBloomUp,
        kLuminance,
        kAdapt,
        kFinal,
        kFXAA,
        kTAA,
        kSharpen,
        kCopy,
        kCopyDepth,
        kWaterLevel,
        kResolve,
        kLightingEngine,
        kSpillDownEngine,
        kLightGridInit,
        kLightGridSweep,
        kPrepareGBuffer,
        kLampSource,
        kLampDown,
        kLampUp,
        kLightingGameLight,
        kFsrEasu,
        kFsrRcas,
        kSpillTemporal,
        kSpillSource,
        kSpillSourceEngine,
        kSpillDownSource,
        kSmaaEdges,
        kSmaaWeights,
        kSmaaBlend,
        kSpillSourceNeon,
        kNeonGlow,
        kNeonAdd,
        kNeonTemporal,
        kAccumulate,
        kAccumResolve,
        kExportLuma,
        kExportChroma,
        kClearWater,
        kWaterSplash,
        kHeadlights,
        kAOTemporal,
        kReflectFilter,
        kLightSurface, // the lighting's first pass (MRT into m_lit), one per entry point as kLighting*
        kLightSurfaceEngine,
        kLightSurfaceGameLight,
        kUnderwater,
        kCloudsReal,
        kCloudsKeep,
        kPassCount
    };
    // GPU time measured like a pass's: the CasterShadows maps drawn inside render() (in game).
    static constexpr int kProfileCasters = kPassCount;
    static constexpr int kProfileSlots = kPassCount + 1;

    static constexpr int kBloomLevels = 6;
    static constexpr int kLampLevels = 5; // lamp glare: an eighth down to 1/128 of the resolution

    bool compileAll(IDirect3DDevice9* device);
    bool ensureTargets(IDirect3DDevice9* device, UINT width, UINT height);
    // keepWorld: only what has the screen's size (see keepWorldOnResize).
    void destroyTargets(bool keepWorld = false);
    void upscaleOutput(IDirect3DDevice9* device, const Inputs& in, const Settings& s, IDirect3DSurface9* output);
    void setFrameConstants(IDirect3DDevice9* device, const Inputs& inputs, const Settings& settings);
    void runPass(IDirect3DDevice9* device, Pass pass, gfx::Target& target);
    void runPass(IDirect3DDevice9* device, Pass pass, IDirect3DSurface9* target, UINT width, UINT height);
    // The same into the target already bound, keeping its scissor rect (runPass binds again: the rect resets).
    void drawInScissor(IDirect3DDevice9* device, Pass pass, UINT width, UINT height);
    void bind(IDirect3DDevice9* device, int stage, IDirect3DBaseTexture9* texture, bool linear);
    void passConstants(IDirect3DDevice9* device, float a, float b, float c = 0.0f, float d = 0.0f);
    void focusOnCarConstants(IDirect3DDevice9* device, const Inputs& inputs, const Settings& settings);
    bool ensureHeightMap(IDirect3DDevice9* device);
    void updateHeightMap(IDirect3DDevice9* device, const Inputs& inputs, const Settings& settings, bool ceilings);
    bool updateLightGrid(IDirect3DDevice9* device, const Settings& settings);
    bool ensureCloudNoise(IDirect3DDevice9* device);
    bool ensureLut(IDirect3DDevice9* device);
    bool ensureSmaa(IDirect3DDevice9* device, UINT width, UINT height);
    bool buildMaterialMask(IDirect3DDevice9* device, const Inputs& in);
    bool buildOverlayMask(IDirect3DDevice9* device, const Inputs& in);
    bool ensureRain(IDirect3DDevice9* device);
    bool ensureWaterAtlas(IDirect3DDevice9* device);
    // The waves' slope texture (waterfx::buildWaves) bound to `stage`, wrapped and filtered over its
    // mips. False: none (the shaders then get no waves from it).
    bool bindWaterWaves(IDirect3DDevice9* device, int stage);
    // WaterSplash: the car's tyres against the water's height (entering, in it, leaving), once per
    // frame on the effects' clock; drawWater draws what that left (inside drawRain's pass).
    void updateWater(const Inputs& inputs, const Settings& settings, float dt);
    void drawWater(IDirect3DDevice9* device, const Inputs& inputs, const Settings& settings);
    bool waterLevelOf(const Inputs& inputs, float y, float& level) const;
    bool waterAroundCar(const Inputs& inputs) const;
    bool ensureTrail(IDirect3DDevice9* device);
    static std::string trailSource();
    void drawTrail(IDirect3DDevice9* device, const Inputs& in, const Settings& s, float dt);
    // advance: a new frame (a temporal one, or the export's finished frame): the camera's speed
    // is measured over dt.
    void drawRain(IDirect3DDevice9* device, const Inputs& inputs, const Settings& settings, float dt, bool advance, bool splashes,
                  IDirect3DSurface9* target);
    // The end of every render(): the camera kept for the next frame, nothing of ours left bound.
    void finishRender(IDirect3DDevice9* device, const Inputs& in, BOOL softwareVP);
    bool detectCameraCut(const Inputs& inputs) const;
    void keepRepeatCamera();
    void swapRepeatCamera();

    struct ProfileFrame {
        // About 70 with lamps, light grid, GI and depth of field on: room for the passes at the
        // end of the frame (else they go untimed).
        static constexpr int kMaxStamps = 128;
        IDirect3DQuery9* disjoint = nullptr;
        IDirect3DQuery9* frequency = nullptr;
        IDirect3DQuery9* stamps[kMaxStamps] = {};
        int pass[kMaxStamps] = {};
        int count = 0;
        bool pending = false;
        bool outer = false; // timed inside the caller's disjoint bracket (its own not issued)
    };
    static constexpr int kProfileFrames = 4;
    void profileBegin(IDirect3DDevice9* device);
    void profileMark(int pass);
    void profileEnd();
    bool profileResolve(ProfileFrame& frame, bool wait);
    void releaseProfile();
    // resolveScene (cut to 0..1) and addScene (added as it is, one-one blending).
    bool copyScene(IDirect3DDevice9* device, IDirect3DTexture9* source, IDirect3DSurface9* target, const RECT& area, bool add, bool srgbWrite = false);

    bool m_ready = false;
    std::wstring m_shaderDir;
    std::string m_lastError;
    gfx::Quad m_quad;
    IDirect3DPixelShader9* m_shaders[kPassCount] = {};
    // The device m_shaders belong to (they hold a reference to it, so it can't be freed and its
    // address reused while they are kept): a new device needs its own.
    IDirect3DDevice9* m_shaderDevice = nullptr;
    IDirect3DStateBlock9* m_stateBlock = nullptr;
    IDirect3DPixelShader9* m_solidPS = nullptr; // one colour (c32): the "Materials" debug view
    IDirect3DPixelShader9* m_paletteLookupPS = nullptr; // material id -> its class's colour

    UINT m_width = 0;
    UINT m_height = 0;
    gfx::Target m_linearDepth;  // full: filtered view z (R32F)
    gfx::Target m_nd;           // full: normal + view z
    gfx::Target m_ndHalf;       // half
    gfx::Target m_occlusion;    // half: AO, sun visibility
    gfx::Target m_occlusionTmp; // half
    gfx::Target m_aoHistory[2]; // half: AO and shadows over frames (rgb, view z in a), made when used
    int m_aoIndex = 0;
    bool m_aoValid = false;
    IDirect3DTexture9* m_occlusionOut = nullptr; // this frame's AO/shadow for the lighting: m_occlusion or the history
    gfx::Target m_sky;          // full: custom sky (HDR)
    gfx::Target m_gi[2];        // quarter: one-bounce global illumination, ping-pong for the blur
    gfx::Target m_giHistory[2]; // quarter: GI accumulated over frames (rgb, view z in a)
    int m_giIndex = 0;
    bool m_giValid = false;
    gfx::Target m_skyAverage[2]; // 1x1 ping-pong: fog colour, eased over time
    int m_skyIndex = 0;
    bool m_skyValid = false;
    gfx::Target m_shelter[2];    // 1x1 ping-pong: roof over the camera (lens drops dry off)
    int m_shelterIndex = 0;
    bool m_shelterValid = false;
    gfx::Target m_hdr;          // full HDR
    gfx::Target m_rays[2];      // half
    gfx::Target m_bloomDown[kBloomLevels];
    gfx::Target m_bloomUp[kBloomLevels];
    gfx::Target m_lampSource;              // quarter: the lamps' light (LampGlare, LampHaze), created when used
    bool m_lampFailed = false;             // their creation failed: off until the next map or device reset
    gfx::Target m_lampDown[kLampLevels];   // its pyramid, an eighth down
    gfx::Target m_lampUp[kLampLevels - 1];
    gfx::Target m_luminance;    // 1x1
    gfx::Target m_adapted[2];   // 1x1 ping-pong
    gfx::Target m_waterLevel[2];          // 2x1: the water material on screen (sum of heights, count, lowest, highest); water around the car
    AsyncReadback m_waterRead;            // the one drawn and not read yet, on its way to system memory
    int m_waterIndex = 0;
    unsigned m_waterDrawn = 0;            // the frame it was drawn in
    float m_seaLevel = 0.0f;              // measured (TMUF sea: the game reports none)
    bool m_seaKnown = false;
    bool m_waterMaterialSeen = false;     // this map's water was seen as the game's water material
    bool m_materialsOn = false;           // the material mask exists this frame
    void measureSeaLevel(IDirect3DDevice9* device, const Inputs& inputs);
    bool buildMaterialIds(IDirect3DDevice9* device, const Inputs& in);
    gfx::Target m_overlay;      // full: white where another mod's code drew (this frame; only built when it did)
    gfx::Target m_menuBlur[4];  // 1/2 .. 1/16: the F8 menu's blurred backdrop (menuBackdrop, only while it asks)
    bool m_overlayOn = false;
    gfx::Target m_materials;    // full: the game's material classes (r light, g car, b glass, a grass)
    gfx::Target m_materialIds;  // full: F12's material ids (r = id / 255)
    IDirect3DTexture9* m_materialTexture = nullptr; // this frame's mask: m_materials or Inputs::materialMask
    gfx::Target m_ldr;          // full LDR
    gfx::Target m_ldr2;         // full LDR
    gfx::Target m_depthCopy;    // capture helper (R32F)
    gfx::Target m_clouds;       // half: volumetric clouds (in-scatter, transmittance), a view without history
    gfx::Target m_cloudHistory[2]; // half: the clouds over frames (PS_Clouds), what the lighting uses
    gfx::Target m_cloudMarch[2];   // quarter: the realistic clouds' marched pixels, their distance (PS_CloudsReal)
    unsigned m_cloudStep = 0;      // which pixel of each 2 x 2 is marched next, per view
    float m_cloudWind = 0.0f;      // the wind's time in the last frame's clouds, per view
    int m_cloudIndex = 0;
    bool m_cloudValid = false;
    gfx::Target m_reflect;      // half: screen-space reflections
    gfx::Target m_reflectSoft;  // half: the same smoothed (PS_ReflectFilter), what the lighting reads
    gfx::Target m_lit[4];       // full: the lighting's first pass (PS_LightSurface*) for its second (PS_Lighting*)
    gfx::Target m_spill[2];     // quarter: neon light spill
    gfx::Target m_spillSource;  // full: the spill's sources pixel by pixel (Quality 2), made when first used
    gfx::Target m_neon;         // full: the neon strips' glow by their cover (Quality 2, EngineLights; its root, 8 bits), made when first used
    gfx::Target m_spillHistory[2]; // quarter: the spill over frames (rgb, view z in a), what the lighting uses
    int m_spillIndex = 0;
    bool m_spillValid = false;
    bool m_spillHistoryOn = true;
    gfx::Target m_neonHistory[2]; // full: the strips' glow over frames (its root) and depth, made when first used
    int m_neonIndex = 0;
    bool m_neonValid = false;
    bool m_neonHistoryOn = true;
    gfx::Target m_focus[2];     // 1x1 auto focus ping-pong
    gfx::Target m_dof;          // half: depth of field blur
    gfx::Target m_dofFull;      // full: the same in photo mode
    gfx::Target m_dofFull2;     // full: its second, smoothing pass
    gfx::Target m_dof2;         // half: the smoothing pass of the normal blur
    gfx::Target m_hdr2;         // full: HDR after DOF / motion blur
    // The video export's own frames (Inputs::accumulate): the float sum of the frame's samples
    // (ping-pong, A32B32G32R32F: a hundred samples of fp16 would lose their last bits), and the
    // final chain's targets in float (Inputs::floatOutput). Made when first used.
    gfx::Target m_accum[2];
    int m_accumIndex = 0;
    float m_accumWeight = 0.0f;
    gfx::Target m_ldrFloat;
    gfx::Target m_ldr2Float;
    // The grade's own clock in the export (exposure, focus): the time between two finished frames,
    // not between two samples.
    float m_postLastTime = 0.0f;
    bool m_postTimeValid = false;
    gfx::Target m_taa[2];       // full: TAA history ping-pong (rgb, view z)
    gfx::Target m_scaled;       // RenderScale: the finished image at the scene's (small) size
    gfx::Target m_fsr;          // RenderScale: EASU's image at the output's size, before RCAS
    gfx::Target m_smaaEdges;    // full: SMAA's edges (rg)
    gfx::Target m_smaaWeights;  // full: SMAA's blending weights
    IDirect3DTexture9* m_smaaArea = nullptr;   // SMAA's precomputed area texture (A8L8, 160x560)
    IDirect3DTexture9* m_smaaSearch = nullptr; // SMAA's search texture (L8, 64x16)
    bool m_smaaFailed = false;  // the textures couldn't be made: FXAA instead, not tried every frame
    bool m_keepWorld = false;   // see keepWorldOnResize
    int m_adaptIndex = 0;
    int m_focusIndex = 0;
    int m_focusOnCar = -1;      // DofAutofocus Car: the log's last word on where the car came from (-1 none yet)
    int m_focusLogs = 0;        // its lines so far (a session gets 20)
    int m_taaIndex = 0;
    bool m_taaValid = false;
    bool m_temporalValid = false; // this frame continues the previous one (no camera cut)
    bool m_stepContinued = false; // the over-time state continues its last step (Inputs::stepWorld)
    bool m_stepValid = false;
    bool m_sunKnown = false;
    bool m_castersWanted = false; // see consumeCastersWanted

    // Previous frame's camera (reprojection for TAA and motion blur).
    float m_prevView[16] = {};
    float m_prevProjection[16] = {};
    bool m_havePrevious = false;
    // The camera before the last temporal frame and whether that frame continued the one before:
    // repeats of that frame (Inputs::repeat) blur with the same motion.
    float m_repeatPrevView[16] = {};
    float m_repeatPrevProjection[16] = {};
    bool m_repeatHavePrevious = false;
    bool m_repeatTemporalValid = false;

    // Long-range shadows: world-space height map built from the depth buffer.
    UINT m_heightSize = 1024;
    float m_heightWorld = 640.0f;                    // metres covered (photo mode: 960)
    gfx::Target m_heightFrame;                       // this frame's splat
    gfx::Target m_heightMap[2];                         // accumulated, ping-pong
    gfx::Target m_ceilingMap[2];                        // undersides (roofs, bridges), kept, ping-pong
    gfx::Target m_shadowHeight;                      // volumetric light: shadow height per column
    gfx::Target m_lightGrid[2];                      // LongShadowQuality 1: height map turned to the light, swept towards it
    int m_lightGridIndex = 0;                        // which of the two holds the finished grid
    bool m_lightGridSupported = true;                // G32R32F render targets
    bool m_lightGridFilter = false;                  // ... that can be filtered
    bool m_lightGridStale = true;                    // the height map, the light or the range changed
    float m_lightGridConstants[2][4] = {};           // c47, c48 of the finished grid
    IDirect3DSurface9* m_heightDepth = nullptr;      // keeps the highest splat per texel
    IDirect3DVertexShader9* m_splatVS = nullptr;
    IDirect3DVertexDeclaration9* m_splatDecl = nullptr;
    IDirect3DVertexBuffer9* m_splatPoints = nullptr;
    UINT m_splatCount = 0;
    int m_heightIndex = 0;
    bool m_heightValid = false;
    bool m_heightReset = false;
    bool m_ceilingValid = false;
    float m_heightHoldUntil = -1.0f; // no splats until the player's camera is back (or this time)
    bool m_heightSupported = true;
    bool m_heightFilter = false;     // R32F can be filtered: the long-shadow trace reads it bilinear
    bool m_shadowHeightStale = true; // the volumetric light's shadow heights need their pass again
    float m_sunWorld[3] = {};        // this frame's sun direction (c7)
    float m_shadowHeightSun[3] = {}; // the sun the shadow heights were made for
    float m_heightOrigin[2] = {};

    IDirect3DVolumeTexture9* m_cloudNoise = nullptr;
    IDirect3DVolumeTexture9* m_lut = nullptr;
    std::vector<uint32_t> m_lutTexels;
    int m_lutSize = 0;

    // Rain particles: drops in a box around the camera, splashes on the height map.
    static constexpr UINT kRainDrops = 24000;    // at rain 2 (downpour)
    static constexpr UINT kRainSplashes = 5200;
    static constexpr UINT kRainChunk = 12000;    // quads per draw (16-bit indices)
    static constexpr UINT kSprayParticles = 700;  // borrowed from the drop quads
    static constexpr UINT kSnowFlakes = 64000;    // at snow 2 (blizzard), the same quads as the drops
    IDirect3DVertexShader9* m_dropVS = nullptr;
    IDirect3DVertexShader9* m_splashVS = nullptr;
    IDirect3DVertexShader9* m_sprayVS = nullptr;
    IDirect3DVertexShader9* m_snowVS = nullptr;
    IDirect3DVertexShader9* m_waterVS = nullptr;
    IDirect3DVertexDeclaration9* m_rainDecl = nullptr;
    IDirect3DVertexBuffer9* m_rainVB = nullptr; // drops, then splashes
    IDirect3DIndexBuffer9* m_rainIB = nullptr;
    bool m_rainSupported = true;
    // Water: the pictures (waterfx.h) and the image the lighting starts from with WaterClarity.
    IDirect3DTexture9* m_waterAtlas = nullptr;
    IDirect3DTexture9* m_waterWaves = nullptr;
    DWORD m_wavesAnisotropy = 0; // the sampler's anisotropy for them (0: plain trilinear)
    gfx::Target m_clearWater;
    bool m_underwaterLogged = false; // "water: under the water" said once a session
    // The custom sky in every direction above the horizon (stereographic, PS_Sky* with c33 x 1): what
    // the reflections mirror off screen.
    gfx::Target m_skyEnv;
    // WaterSplash: the car and the water. An entry is where the tyres went under, its velocity and
    // strength (0..1) and when (the effects' clock); the newest four are kept and drawn while young.
    struct WaterEntry {
        float position[3] = {};
        float velocity[3] = {};
        float strength = 0.0f;
        float time = -1e9f;
    };
    WaterEntry m_waterEntries[4];
    int m_waterNext = 0;
    bool m_waterIn = false;          // the tyres are under the surface
    bool m_waterValid = false;       // the last frame's car and level are known (an entry needs both)
    float m_waterPrev[3] = {};       // the car's place then, and the height of its tyres' bottom
    float m_waterPrevBottom = 0.0f;
    float m_waterLevelY = 0.0f;      // the surface the car is judged against (set with m_waterLevelKnown)
    bool m_waterLevelKnown = false;
    float m_waterWake = 0.0f;        // 0..1: how far in the water the car is (smoothed)
    float m_waterInFor = 0.0f;       // seconds in the water this time
    float m_waterExitTime = -1e9f;   // when the car came out, for the drips, and how much it carried
    float m_waterDrip = 0.0f;
    float m_waterLogTime = -1e9f;    // the log says one splash a second
    // Water around the car (PS_WaterLevel's right pixel, with the sea level's readback): when it last
    // saw water on the rings around the tyres, and when it last saw them all dry. A splash needs
    // water seen there, unless nothing around the car could be seen lately (as before then).
    float m_carWaterTime = -1e9f, m_carDryTime = -1e9f;
    float m_carProbeTime = 0.0f;     // the effects' clock of the probe being read back
    float m_carProbe[2] = {};        // its points on water, points seen
    float m_waterRefuseLogTime = -1e9f;
    int m_carAroundLogged = -1;      // what the log said last (1 water, 0 dry)
    // Neon trail: the car's positions in a ring buffer texture (xyz, time stamp; < 0 = a new
    // line starts here, 0 = no car found), drawn as a glowing ribbon.
    static constexpr UINT kTrailWidth = 128, kTrailHeight = 128;
    static constexpr UINT kTrailPoints = kTrailWidth * kTrailHeight; // 4.5 min at 60 points/s, less at speed (a point every metre: 100 s at 560 km/h)
    static constexpr float kTrailMinStep = 0.3f; // m: closer points are no line (the car shaking in place)
    gfx::Target m_trailPoints;
    IDirect3DVertexShader9* m_trailVS = nullptr;
    IDirect3DVertexDeclaration9* m_trailDecl = nullptr;
    IDirect3DVertexBuffer9* m_trailVB = nullptr;
    IDirect3DIndexBuffer9* m_trailIB = nullptr;
    bool m_trailSupported = true;
    bool m_trailReset = true;
    bool m_trailBreak = true;
    UINT m_trailHead = 0;       // next point to write
    UINT m_trailCount = 0;      // points written (up to kTrailPoints)
    float m_trailClock = 0.0f;  // time since the last point
    float m_trailKept[3] = {};  // where the last point was kept (engine positions only)
    bool m_trailKeptValid = false;
    float m_trailTime = 0.0f;   // time since the reset (s)
    // Runs (TrailKeepRuns): a restart keeps the points and starts a new run. Per run (0 this one,
    // k the k-th before it) its first time stamp and the points kept before it began; older runs
    // than the kept ones are cut off the drawn points, the kept ones drawn dimmer.
    static constexpr int kTrailRunsMax = 5;
    static constexpr float kTrailTeleport = 60.0f; // m in one frame without a respawn: a new run (a restart the hooks missed)
    float m_trailSeen[3] = {};        // the car's place last frame it was known, and when (m_trailTime)
    float m_trailSeenAt = -100.0f;
    float m_trailRunAt[3] = {};       // the first point of this run
    bool m_trailRunAtValid = false;
    // Why no point was recorded (the log tells once a pause, with its reason): 0 recording,
    // 1 not driving (replay, intro), 2 camera cut, 3 the engine lost the car.
    int m_trailPause = 0;
    float m_trailPauseAt = 0.0f;
    bool m_trailPauseLogged = false;
    int m_trailPauseLogs = 0;
    bool m_trailFirstLogged = false;  // the run's first point logged (how long after the restart)
    float m_trailRunBegan = 0.0f;     // m_trailTime when this run began
    bool m_trailTiltLogged = false;   // the car's up first tilted past 30 degrees (once per map)
    bool m_trailNewRun = false;
    const Pipeline* m_trailFrom = nullptr; // shareTrail: whose points are drawn (null: its own)
    float m_trailRespawnAt = -100.0f; // m_trailTime of the last respawn (its jump is no new run)
    UINT m_trailWritten = 0;          // points kept since the reset
    int m_trailRuns = 0;              // earlier runs kept
    float m_trailRunStart[kTrailRunsMax + 1] = {};
    UINT m_trailRunFirst[kTrailRunsMax + 1] = {};
    int m_trailLogged = 0;
    float m_cameraVelocity[3] = {};             // smoothed, world m/s (rain streaks, the spray's speed)
    float m_rainCamera[3] = {};                 // the camera at the last frame that measured it
    bool m_rainCameraValid = false;
    // The spray's car (Inputs::carPose*): its velocity from its position on the same clock (smoothed).
    float m_carVelocity[3] = {};
    float m_carPrev[3] = {};
    bool m_carPrevValid = false;
    // CarHeadlights' car: the last pose the engine gave (position, forward, right, up), how long
    // ago (s, on the effects' clock) and its velocity (m/s).
    float m_headPose[4][3] = {};
    float m_headVelocity[3] = {};
    float m_headTime = 0.0f;
    bool m_headValid = false;
    SprayStats m_sprayStats;
    int m_sprayFrom = -1;                       // the log's last spray source (1 the engine's car)
    int m_sprayLogged = 0;
    float m_prevJitter[2] = {};                 // jitter of the TAA history's frame
    // The other VR eye's history (selectEye): swapped with the members of the same names.
    struct EyeHistory {
        gfx::Target giHistory[2];
        int giIndex = 0;
        bool giValid = false;
        gfx::Target spillHistory[2];
        int spillIndex = 0;
        bool spillValid = false;
        gfx::Target cloudHistory[2];
        int cloudIndex = 0;
        bool cloudValid = false;
        unsigned cloudStep = 0;
        float cloudWind = 0.0f;
        gfx::Target neonHistory[2];
        int neonIndex = 0;
        bool neonValid = false;
        gfx::Target taa[2];
        int taaIndex = 0;
        gfx::Target aoHistory[2];
        int aoIndex = 0;
        bool aoValid = false;
        bool taaValid = false;
        bool temporalValid = false;
        float prevView[16] = {};
        float prevProjection[16] = {};
        bool havePrevious = false;
        float prevJitter[2] = {};
        bool historyValid = false;
        void destroy();
    };
    EyeHistory m_otherEye;
    int m_eye = -1;
    int m_boltSlot = -1000000;                  // lightning strike the bolt direction belongs to
    float m_boltAzimuth = 0.0f;
    bool m_historyValid = false;
    bool m_profiling = false;
    bool m_outerDisjoint = false;
    ProfileFrame m_profile[kProfileFrames];
    ProfileFrame* m_currentProfile = nullptr;
    int m_profileIndex = 0;
    float m_passMs[kProfileSlots] = {};
    float m_totalMs = 0.0f;
    float m_sunFade = 0.0f; // sun on screen (0 = shafts and flare invisible)
    float m_lastTime = 0.0f;
    unsigned m_frame = 0;
};

} // namespace tmshaders
