#pragma once
#include <d3d9.h>

// MSAA for the game's 3D image (AntiAliasing On).
//
// With GameHdr the main camera draws into the mod's float target. Here that target, the target of
// the light the game adds on top (GameHdr's added light) and a depth-stencil are multisampled
// instead; at the camera's end both colour targets are resolved (StretchRect) into GameHdr's
// single-sample ones and everything after it runs as before.
//
// The effects read the scene depth from the single-sample INTZ texture (depth.cpp). Direct3D 9 can't
// read or resolve a multisampled depth buffer (no RESZ on NVIDIA), so every draw of the camera that
// writes depth or stencil into the multisampled targets is drawn a second time, with the same states,
// into the INTZ texture behind a colourless target (beginDepthCopy / endDepthCopy). The INTZ texture
// then holds exactly the depth and stencil it held without MSAA: every effect that reads it (lighting,
// AO, shadows, reflections, fog, water, the neon trail, photo mode, the video export) reads the same
// numbers as before. Draws that don't write depth or stencil (glass, glows, particles) only go into
// the multisampled targets, tested against their depth.
//
// The plugin binds these targets (plugin.cpp: beginHdr, onSetRenderTarget, onSetDepthStencil, the
// draw and clear callbacks); this file owns them and the calls that work on them, so a test can
// drive the same code without the game (tools/msaatest.cpp).
namespace tmshaders {
namespace msaa {

// NVIDIA's alpha to coverage switch (D3DRS_ADAPTIVETESS_Y), and off again.
constexpr DWORD kAlphaToCoverage = MAKEFOURCC('A', 'T', 'O', 'C');
constexpr D3DFORMAT kNullTarget = static_cast<D3DFORMAT>(MAKEFOURCC('N', 'U', 'L', 'L'));

// The sample count `wanted` (2, 4 or 8) or the highest one below it that the float scene
// (A16B16G16R16F) and a D24S8 depth buffer can both have, NONE if none. `why`: what is missing.
D3DMULTISAMPLE_TYPE samplesFor(IDirect3DDevice9* device, int wanted, const char** why = nullptr);
// Alpha to coverage (NVIDIA's ATOC): alpha-tested draws (fences, grids, leaves) get soft edges.
bool alphaToCoverageSupported(IDirect3DDevice9* device);

// Whether a texture's alpha is a cut-out mask, so alpha to coverage only softens its edges. ATOC turns
// the alpha of every pixel that passes the alpha test into coverage: a texture whose alpha means
// something else (TMUF's turbo pads: alpha well below 1 on the whole pad, the alpha test only cuts
// what is near 0) came out see-through, the checkpoint lines and lamps behind showing (capture 237).
// A cut-out keeps nearly all texels that pass the test opaque; only its edges are in between.
// Counts, among the texels of one mip level whose alpha passes `ref` (D3DCMP_GREATER(EQUAL)), those
// below kOpaqueAlpha. False: a format it can't read (then no ATOC).
constexpr unsigned kOpaqueAlpha = 230;
constexpr double kMaxSoftShare = 0.15; // more of the visible texels in between: not a cut-out
bool alphaCounts(D3DFORMAT format, const BYTE* data, UINT pitch, UINT width, UINT height, DWORD ref, unsigned& visible, unsigned& soft);
// The same for a texture (its first mip level of at most 256 texels a side, locked read-only; a
// texture that can't be locked: false).
bool cutoutTexture(IDirect3DBaseTexture9* texture, DWORD ref, double* softShare = nullptr);

// Coverage mips for alpha to coverage (the grates beside Stadium's road, roof grids, light frames).
// The game's cut-outs are 1-bit alpha (DXT1): every mip level is a mask of its own, thresholded, so
// far away a grate's holes either vanish (the level came out solid) or come back at another level,
// and in between they crawl texel by texel. Alpha to coverage can't soften that: it gets 0 or 1. The
// copy keeps the game's level 0 (decoded, the same texels) and builds every smaller level from it
// with the holes averaged in: alpha the share of the level-0 texels it covers that are opaque, colour
// the mean of those opaque texels. Far away the grate is then its real coverage, a steady see-through
// mesh, as a supersampled image shows it.
// One level of a texture into A8R8G8B8 texels (B, G, R, A bytes; DXT1-5, A8R8G8B8, A1R5G5B5, A4R4G4B4).
bool decodeLevel(D3DFORMAT format, const BYTE* data, UINT pitch, UINT width, UINT height, DWORD* out);
// The level below `src` (w x h texels, A8R8G8B8 as floats: premultiplied r, g, b and a per texel):
// every 2x2 summed and halved twice; odd sizes take their last row or column once more.
void coverageDown(const float* src, UINT w, UINT h, float* dst);
// The copy of a 2D cut-out texture with coverage mips (managed, A8R8G8B8, the same size and levels),
// null with `why` set when it isn't made (no mips, too big, a format or pool it can't read).
IDirect3DTexture9* makeCoverageTexture(IDirect3DDevice9* device, IDirect3DBaseTexture9* source, const char** why = nullptr);

// The multisampled stand-ins of one main camera, all of the same size and sample count.
struct Targets {
    IDirect3DSurface9* scene = nullptr;  // A16B16G16R16F: the camera's image
    IDirect3DSurface9* added = nullptr;  // A16B16G16R16F: the light the game adds on top (null: not made)
    IDirect3DSurface9* depth = nullptr;  // D24S8
    IDirect3DSurface9* colourless = nullptr; // single-sample, the size of the others: render target 0 of the depth copies
    bool colourlessIsNull = false;       // the NULL format (no memory); else an 8-bit target with colour writes off
    UINT width = 0, height = 0;
    D3DMULTISAMPLE_TYPE samples = D3DMULTISAMPLE_NONE;
};

// Makes (or keeps) the targets. False with `why` set on a failure (video memory): everything is
// released then.
bool ensure(IDirect3DDevice9* device, UINT width, UINT height, D3DMULTISAMPLE_TYPE samples, bool added, const char** why = nullptr);
const Targets& targets();
// Video memory of the targets that exist now, MB (the multisampled ones count samples x bytes).
double megabytes();
double megabytesFor(UINT width, UINT height, D3DMULTISAMPLE_TYPE samples, bool added);
// Device reset or shutdown: every target goes (D3DPOOL_DEFAULT; one alive makes Reset fail).
void releaseDevice();

// Whether the draw about to be made changes the depth or the stencil buffer (depth test and depth
// writes on, or the stencil test on with a write mask).
bool writesDepthOrStencil(IDirect3DDevice9* device);

// The second draw into the readable depth: render target 0 and the depth-stencil switched, the
// draw's viewport and scissor rect kept (colour writes off with the 8-bit stand-in). Every other state stays.
struct DepthCopy {
    IDirect3DSurface9* target = nullptr; // render target 0 before (AddRef'd until endDepthCopy)
    D3DVIEWPORT9 viewport{};
    RECT scissor{};
    DWORD colourWrite = 0; // the game's, while the copy turned them off (0: untouched)
    // Sampler stages that held the readable depth itself (its texture) during the copy: unbound for the
    // copy and put back after it. A depth texture bound while it is the depth buffer is undefined in
    // Direct3D 9; drivers may keep the depth read-only then (the stencil still written).
    IDirect3DBaseTexture9* unbound[16] = {};
    unsigned unboundMask = 0;
    DWORD zwrite = 0;      // the game's depth writes, while forceDepthWrite turned them on
    bool zwriteForced = false;
    bool active = false;
};
// forceDepthWrite: the copy writes depth even where the game's draw doesn't (an opaque draw with its
// depth writes off: the player's car body in some frames), put back by endDepthCopy.
bool beginDepthCopy(IDirect3DDevice9* device, IDirect3DSurface9* readableDepth, DepthCopy& copy, bool forceDepthWrite = false);
void endDepthCopy(IDirect3DDevice9* device, DepthCopy& copy);

// Without MSAA: a draw made once more into the depth bound now with colour writes off and depth writes
// on (the player's car body drawn opaque without depth writes: the game's own depth, which the effects
// read, lacked it). The game's image stays as the game drew it.
struct DepthOnlyPass {
    DWORD colourWrite = 0, zwrite = 0;
    bool active = false;
};
void beginDepthOnly(IDirect3DDevice9* device, DepthOnlyPass& pass);
void endDepthOnly(IDirect3DDevice9* device, DepthOnlyPass& pass);

// A depth or stencil Clear of the multisampled depth, repeated on the readable one (the same rects,
// viewport and scissor rect).
bool mirrorClear(IDirect3DDevice9* device, IDirect3DSurface9* readableDepth, DWORD count, const D3DRECT* rects, DWORD flags, float z,
                 DWORD stencil);

// The camera's end: the multisampled images into the single-sample ones (added: null to skip).
bool resolve(IDirect3DDevice9* device, IDirect3DSurface9* scene, IDirect3DSurface9* added);

} // namespace msaa
} // namespace tmshaders
