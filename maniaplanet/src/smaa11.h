#pragma once
#include <d3d11.h>

namespace tmvs_mp {

// Anti-aliasing On in TrackMania 2: SMAA 1x at its highest quality (the TMNF mod's AntiAliasing
// without MSAA) on the finished image, in the renderer's pass before the interface (Renderer::apply).
// The engine's G-buffer can't be drawn multisampled from here, so no MSAA; no TAA either (it smeared
// moving things and needs the game camera's jitter). Three passes (shaders/smaa.hlsl), about 0.5 ms
// at 2560 x 1440 in TMNF; the log says what it costs here, once per image size.
class Smaa {
public:
    bool init(ID3D11Device* device);
    void release();
    // Size-dependent targets and the views of the renderer's copy (ResizeBuffers, a new copy).
    void releaseTargets();

    // Smooths `copy` (the renderer's typeless copy of the frame, read with `viewFormat`) into a
    // texture of its own and returns that, read with `viewFormat`; null: not done (a format SMAA
    // can't take, or a target failed), the copy stays as it is. `split` is the compare split's game
    // side (Look::split), which keeps the game's pixels. The renderer's common state is set (its
    // vertex shader, s0 linear and s1 point samplers); b0, t0-t2, the target and viewport are SMAA's.
    ID3D11ShaderResourceView* run(ID3D11DeviceContext* ctx, ID3D11Texture2D* copy, DXGI_FORMAT viewFormat, float split);

private:
    struct Impl;
    Impl* m_impl = nullptr;
};

} // namespace tmvs_mp
