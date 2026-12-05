#pragma once

// The alpha of the game's image after the main camera (Game HDR and MSAA draw it into our targets and copy it back:
// Pipeline::resolveScene). Free of Direct3D so tools/scenealphatest.cpp can run it.
//
// My trace_0 of 2026-12-06 (TMUF's map editor, black 3D view with the released 2.0.0 too, fine without TMVS): after
// its cameras the editor draws its panels' shadows (RenderOverlayZones): StretchRect of its image into a 512 x 512
// texture, two blur passes that keep only the alpha (constants 0 0 0 w), then a draw of black over the image with an
// alpha test GREATER 0. The game's draws leave the 3D view's alpha at 0 there, so only the panels' edges darken.
// The copy back wrote alpha 1 everywhere: the whole 3D view turned black. Now it copies the scene's own alpha (cut to
// 0..1 by the 8-bit target, as the game's own image would have it), and the passes of the effects that write the
// finished image into the game's target write colour only, so that alpha stays.
namespace tmshaders {
namespace scenealpha {

// PS_Resolve's c33: x 1 = the colour as it is (added light), 0 = cut to 0..1; y 1 = the source's alpha, 0 = 1.
struct ResolveMode {
    float asIs = 0.0f;
    float sourceAlpha = 0.0f;
};

inline ResolveMode resolveMode(bool add, bool keepAlpha) {
    ResolveMode m;
    m.asIs = add ? 1.0f : 0.0f;
    m.sourceAlpha = keepAlpha && !add ? 1.0f : 0.0f; // added light is blended one-one: its alpha means nothing
    return m;
}

// The alpha PS_Resolve writes (before the 8-bit target cuts it).
inline float resolvedAlpha(const ResolveMode& m, float sourceAlpha) {
    return m.sourceAlpha > 0.5f ? sourceAlpha : 1.0f;
}

// COLORWRITEENABLE of a pass of the effects into `target` while `kept` is the game's target whose alpha stays.
inline unsigned long colourWrites(const void* target, const void* kept) {
    return target && target == kept ? 0x7ul : 0xFul;
}

// The editor's panel shadow over one pixel, as its RenderOverlayZones draw does it: black where the (blurred)
// alpha is above 0 (alpha test GREATER, reference 0, in the 8-bit image: alpha * 255 rounded).
inline bool editorShadowCovers(float alpha) {
    const float cut = alpha < 0.0f ? 0.0f : (alpha > 1.0f ? 1.0f : alpha);
    return static_cast<int>(cut * 255.0f + 0.5f) > 0;
}

} // namespace scenealpha
} // namespace tmshaders
