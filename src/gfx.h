#pragma once
#include <d3d9.h>
#include <string>
#include <vector>

// Small Direct3D 9 helpers shared by the in-game plugin and the offline previewer.
namespace tmshaders {
namespace gfx {

template <typename T>
void release(T*& p) {
    if (p) {
        p->Release();
        p = nullptr;
    }
}

// Compiles an HLSL source string. Errors go to the log; returns nullptr on failure.
IDirect3DPixelShader9* compilePixelShader(IDirect3DDevice9* device, const std::string& source, const char* entry,
                                          const char* name, std::string* errors = nullptr, const char* profile = "ps_3_0");
// vs_3_0 unless `profile` says otherwise (vs_2_0 goes with the fixed-function pixel stage and the
// game's ps_2_x shaders).
IDirect3DVertexShader9* compileVertexShader(IDirect3DDevice9* device, const std::string& source, const char* entry,
                                            const char* name, std::string* errors = nullptr, const char* profile = "vs_3_0");

// HLSL compiled once a session: compilePixelShader / compileVertexShader keep what they compiled,
// a pipeline created again (after a device reset, the compare split's second one) gets its shaders
// from there instead of compiling again (the trail's vertex shader alone took half a second).
// precompile() compiles a list ahead on a worker thread (the plugin's boot thread); a shader
// still being compiled there is waited for, not compiled twice.
struct ShaderSource {
    std::string source, entry, profile, name;
};
void precompile(const std::vector<ShaderSource>& shaders);
// The full-screen quad's vertex shader (Quad::init).
void quadShaders(std::vector<ShaderSource>& out);

// A 2D render-target texture with cached level-0 surface.
struct Target {
    IDirect3DTexture9* texture = nullptr;
    IDirect3DSurface9* surface = nullptr;
    UINT width = 0;
    UINT height = 0;
    D3DFORMAT format = D3DFMT_UNKNOWN;
    unsigned generation = 0; // releaseLiveTargets() makes every older one invalid (its texture is gone)

    bool create(IDirect3DDevice9* device, UINT w, UINT h, D3DFORMAT fmt);
    void destroy();
    bool valid() const;
};

// Every Target alive right now (D3DPOOL_DEFAULT: one alive makes a device Reset fail). Before a Reset
// all should be gone. liveTargets() writes one line per Target ("2560x1440 fmt=21 made at
// TMVibrantShaders.dll+0x1234", the code that called create) and returns the count;
// releaseLiveTargets() frees them all, whoever still holds them (their Target turns invalid, the next
// create() makes it again).
size_t liveTargets(std::string* report = nullptr);
size_t releaseLiveTargets();

// Full-screen pass helper: vs_3_0 quad (ps_3_0 requires a vs_3_0 vertex shader).
class Quad {
public:
    bool init(IDirect3DDevice9* device);
    void destroy();
    // Draws to the currently bound render target, covering it entirely.
    void draw(IDirect3DDevice9* device, UINT targetWidth, UINT targetHeight);

private:
    IDirect3DVertexShader9* m_vs = nullptr;
    IDirect3DVertexDeclaration9* m_decl = nullptr;
};

} // namespace gfx
} // namespace tmshaders
