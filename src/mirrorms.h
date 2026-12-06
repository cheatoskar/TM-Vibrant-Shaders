#pragma once
#include <d3d9.h>

// SharpWaterMirror (plugin.cpp): the rules that need neither the game nor a device, so that
// tools/mirrormstest.cpp can check them.
namespace tmshaders {
namespace mirrorms {

// The game's resolve of its mirror camera: a StretchRect from a multisampled square surface smaller
// than the bigger mirror texture (side) into that texture. Its target and depth are then swapped for
// ones of `side` (my log 2026-12-05: 256x256 with 4 samples, resolved into a 1024 texture).
inline bool isGameMirrorResolve(UINT width, UINT height, D3DMULTISAMPLE_TYPE samples, UINT side) {
    return samples != D3DMULTISAMPLE_NONE && width == height && width > 0 && width < side;
}

// ... only with a depth buffer of the same size and samples bound (the game's own for that camera).
inline bool depthFitsMirrorResolve(UINT colourWidth, UINT colourHeight, D3DMULTISAMPLE_TYPE colourSamples, UINT depthWidth, UINT depthHeight,
                                   D3DMULTISAMPLE_TYPE depthSamples) {
    return depthWidth == colourWidth && depthHeight == colourHeight && depthSamples == colourSamples;
}

// The game's viewport (in its target's numbers, gameSide) in ours (side): edges to edges, never empty,
// never past the target.
inline D3DVIEWPORT9 scaleViewport(const D3DVIEWPORT9& game, UINT gameSide, UINT side) {
    const double f = static_cast<double>(side) / gameSide;
    const DWORD x0 = static_cast<DWORD>(game.X * f + 0.5), y0 = static_cast<DWORD>(game.Y * f + 0.5);
    DWORD x1 = static_cast<DWORD>((game.X + game.Width) * f + 0.5), y1 = static_cast<DWORD>((game.Y + game.Height) * f + 0.5);
    if (x1 > side) x1 = side;
    if (y1 > side) y1 = side;
    return {x0, y0, x1 > x0 ? x1 - x0 : 1, y1 > y0 ? y1 - y0 : 1, game.MinZ, game.MaxZ};
}

// Ours back in the game's numbers (a viewport the device set itself: SetRenderTarget, the whole target).
inline D3DVIEWPORT9 unscaleViewport(const D3DVIEWPORT9& ours, UINT gameSide, UINT side) {
    const double f = static_cast<double>(gameSide) / side;
    return {static_cast<DWORD>(ours.X * f + 0.5), static_cast<DWORD>(ours.Y * f + 0.5), static_cast<DWORD>(ours.Width * f + 0.5),
            static_cast<DWORD>(ours.Height * f + 0.5), ours.MinZ, ours.MaxZ};
}

// The mip chain of the bigger mirror texture when the game's own was not made through the hooks (made
// before them, or the game's size put back by the mod with the effects off): an automatic chain reports
// one level and must stay automatic (my log 2026-12-05: after F7 off and on, "levels 1, usage 0x1").
// levelUsage: the texture's level 0 usage; remembered*: the texture the mod put back last (side 0: none).
inline void chainWithoutCreation(DWORD levelUsage, UINT width, D3DFORMAT format, UINT rememberedSide, D3DFORMAT rememberedFormat,
                                 DWORD rememberedUsage, UINT* levels, DWORD* usage) {
    const bool autogen = (levelUsage & D3DUSAGE_AUTOGENMIPMAP) ||
                         (rememberedSide == width && rememberedFormat == format && (rememberedUsage & D3DUSAGE_AUTOGENMIPMAP));
    if (!autogen) return;
    *usage |= D3DUSAGE_AUTOGENMIPMAP;
    *levels = 0;
}

// Water calm, the ripples' share kept in the copy of the water's normal map (plugin: calmNormalCopy):
// 1 - 0.6 x calm (calm clamped to 0..1), half of it with the sharp mirror on: its picture is 4 times finer
// than the game's 256 and shows every bend (my screen 421 at 44 %: the stands' mirror in specks).
inline float calmRippleShare(float calm, bool sharpMirror) {
    const float c = calm < 0.0f ? 0.0f : (calm > 1.0f ? 1.0f : calm);
    const float share = 1.0f - 0.6f * c;
    return sharpMirror ? share * 0.5f : share;
}

// The game's water normal map is signed (SeaSxSySzPC3: Q8W8V8U8, format 63, my log 2026-12-06): its
// slopes go both ways around 0. A copy drawn into an 8-bit render target (unsigned) cut every negative
// slope to 0, so the bend went one way only and broke off at the zero line: hard-edged islands in the
// mirror. Such a map is copied on the CPU in its own format: each byte, signed, drawn towards the
// map's average (`mean`, `channels` bytes a texel) by `share`.
inline bool signedNormalFormat(D3DFORMAT format, unsigned* bytesPerTexel) {
    const unsigned b = format == D3DFMT_Q8W8V8U8 ? 4u : (format == D3DFMT_V8U8 ? 2u : 0u);
    if (bytesPerTexel) *bytesPerTexel = b;
    return b != 0;
}

inline void calmSignedTexels(const signed char* src, signed char* dst, size_t bytes, unsigned channels, const signed char* mean, float share) {
    for (size_t i = 0; i < bytes; i++) {
        const float m = mean[i % channels];
        const float v = m + (static_cast<float>(src[i]) - m) * share;
        const float r = v < 0.0f ? v - 0.5f : v + 0.5f;
        const int q = static_cast<int>(r);
        dst[i] = static_cast<signed char>(q < -128 ? -128 : (q > 127 ? 127 : q));
    }
}

// The bigger texture the mod put into the game's slot (`ours`) at a water draw that shows the slot holding
// `slot` (`slotSide` its width). Forget: the slot holds another texture, the game made its own anew (or a new
// map's keeper): ours went with the old one, so no target may be compared with it any more (a new texture can
// get its address). Readopt: after a map change (`previous`, ours then) the slot still holds ours at its
// side: the keeper kept it. Keep: as it was.
enum class OursCheck { Keep, Readopt, Forget };
inline OursCheck checkOurs(const void* ours, const void* previous, const void* slot, UINT slotSide, UINT side) {
    if (ours) return slot == ours ? OursCheck::Keep : OursCheck::Forget;
    // A texture of the game's own at a freed one's address never has our side: the game makes 256 or 512.
    return previous && slot == previous && slotSide == side ? OursCheck::Readopt : OursCheck::Keep;
}

} // namespace mirrorms
} // namespace tmshaders
