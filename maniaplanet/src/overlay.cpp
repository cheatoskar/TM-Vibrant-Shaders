// The F8 menu in ManiaPlanet: the TMNF mod's menu (src/menu.cpp) on ImGui's D3D11 backend.
// Window messages arrive on the game's window thread, ImGui runs on the render thread: they are
// queued and handed over at Present.
#include "overlay.h"
#include "capture.h"
#include "config.h"
#include "engine_frame.h"
#include "hooks.h"
#include "keys.h"
#include "log.h"
#include "menu.h"
#include "options.h"
#include "renderer.h"
#include "shaderdb.h"
#include "softshadow.h"
#include "water11.h"
#include "thumbnails11.h"
#include "photo11.h"
#include "maplook.h"
#include "game.h"
#include "gamecamera.h"
#include "splits11.h"
#include "shaders/PS_UiComposite.h"
#include "shaders/VS_Full.h"
#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"
#include <shellapi.h>
#include <atomic>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace tmvs_mp {
namespace overlay {
namespace {

using tmshaders::Config;

HWND g_window = nullptr;
WNDPROC g_originalProc = nullptr;
ID3D11Device* g_device = nullptr;
ID3D11DeviceContext* g_ctx = nullptr;
bool g_ready = false;
std::atomic<bool> g_open{false};
std::atomic<bool> g_wantMouse{false};
std::atomic<bool> g_wantKeyboard{false};
// The compare split's bar at the bottom (the other side switchable) is on screen: it gets the
// mouse with the menu closed too (presses only while ImGui wants them, i.e. over the bar).
std::atomic<bool> g_splitBar{false};
ULONGLONG g_toastUntil = 0;
std::string g_toast;

struct Message {
    UINT msg;
    WPARAM w;
    LPARAM l;
};

template <typename T> void safeRelease(T*& p) {
    if (p) p->Release();
    p = nullptr;
}

bool isSrgb(DXGI_FORMAT f) {
    return f == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || f == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB || f == DXGI_FORMAT_B8G8R8X8_UNORM_SRGB;
}

DXGI_FORMAT typelessOf(DXGI_FORMAT f) {
    switch (f) {
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: return DXGI_FORMAT_R8G8B8A8_TYPELESS;
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB: return DXGI_FORMAT_B8G8R8A8_TYPELESS;
    case DXGI_FORMAT_B8G8R8X8_UNORM_SRGB: return DXGI_FORMAT_B8G8R8X8_TYPELESS;
    default: return f;
    }
}

// ImGui on an sRGB back buffer (ManiaPlanet's is B8G8R8A8_UNORM_SRGB): its display-value colours
// went through the view's sRGB encoding a second time and the menu came out pale and glaring. It
// draws into this UNORM layer instead, and ui.hlsl lays the layer over the frame in display values.
struct UiLayer {
    ID3D11VertexShader* vs = nullptr;
    ID3D11PixelShader* ps = nullptr;
    ID3D11RasterizerState* rs = nullptr;
    ID3D11BlendState* blend = nullptr;
    ID3D11DepthStencilState* dss = nullptr;
    ID3D11Texture2D* layer = nullptr;
    ID3D11RenderTargetView* layerRtv = nullptr;
    ID3D11ShaderResourceView* layerSrv = nullptr;
    ID3D11Texture2D* frame = nullptr; // copy of the back buffer
    ID3D11ShaderResourceView* frameSrv = nullptr;
    UINT w = 0, h = 0;
    DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
    bool failed = false;

    void releaseTargets() {
        safeRelease(layerSrv);
        safeRelease(layerRtv);
        safeRelease(layer);
        safeRelease(frameSrv);
        safeRelease(frame);
        w = h = 0;
    }

    bool init(ID3D11Device* device) {
        if (vs) return true;
        bool ok = SUCCEEDED(device->CreateVertexShader(g_VS_Full, sizeof(g_VS_Full), nullptr, &vs));
        ok &= SUCCEEDED(device->CreatePixelShader(g_PS_UiComposite, sizeof(g_PS_UiComposite), nullptr, &ps));
        D3D11_RASTERIZER_DESC rd = {};
        rd.FillMode = D3D11_FILL_SOLID;
        rd.CullMode = D3D11_CULL_NONE;
        rd.DepthClipEnable = TRUE;
        ok &= SUCCEEDED(device->CreateRasterizerState(&rd, &rs));
        D3D11_BLEND_DESC bd = {};
        bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        ok &= SUCCEEDED(device->CreateBlendState(&bd, &blend));
        D3D11_DEPTH_STENCIL_DESC dd = {};
        dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
        dd.DepthFunc = D3D11_COMPARISON_ALWAYS;
        ok &= SUCCEEDED(device->CreateDepthStencilState(&dd, &dss));
        if (!ok) TMVS_LOG("overlay: menu layer shaders failed, the menu draws straight into the back buffer");
        failed = !ok;
        return ok;
    }

    // The layer for a back buffer of this size and format; false: draw straight into it.
    bool ensure(ID3D11Device* device, ID3D11Texture2D* backBuffer) {
        if (failed || !init(device)) return false;
        D3D11_TEXTURE2D_DESC bd;
        backBuffer->GetDesc(&bd);
        if (!isSrgb(bd.Format) || bd.SampleDesc.Count > 1) return false;
        if (layer && w == bd.Width && h == bd.Height && format == bd.Format) return true;
        releaseTargets();
        D3D11_TEXTURE2D_DESC d = {};
        d.Width = bd.Width;
        d.Height = bd.Height;
        d.MipLevels = 1;
        d.ArraySize = 1;
        d.SampleDesc.Count = 1;
        d.Usage = D3D11_USAGE_DEFAULT;
        d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        bool ok = SUCCEEDED(device->CreateTexture2D(&d, nullptr, &layer)) &&
                  SUCCEEDED(device->CreateRenderTargetView(layer, nullptr, &layerRtv)) &&
                  SUCCEEDED(device->CreateShaderResourceView(layer, nullptr, &layerSrv));
        d.Format = typelessOf(bd.Format);
        d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SHADER_RESOURCE_VIEW_DESC sv = {};
        sv.Format = bd.Format;
        sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        sv.Texture2D.MipLevels = 1;
        ok = ok && SUCCEEDED(device->CreateTexture2D(&d, nullptr, &frame)) &&
             SUCCEEDED(device->CreateShaderResourceView(frame, &sv, &frameSrv));
        if (!ok) {
            TMVS_LOG("overlay: menu layer %ux%u (format %d) failed, the menu draws straight into the back buffer", bd.Width, bd.Height,
                     bd.Format);
            releaseTargets();
            failed = true;
            return false;
        }
        w = bd.Width;
        h = bd.Height;
        format = bd.Format;
        TMVS_LOG("overlay: sRGB back buffer (format %d): the menu draws into its own layer", bd.Format);
        return true;
    }

    // The menu layer over the frame (state saved by the caller).
    void composite(ID3D11DeviceContext* ctx, ID3D11Texture2D* backBuffer, ID3D11RenderTargetView* backBufferRtv) {
        ctx->CopyResource(frame, backBuffer);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->IASetInputLayout(nullptr);
        ctx->VSSetShader(vs, nullptr, 0);
        ctx->GSSetShader(nullptr, nullptr, 0);
        ctx->HSSetShader(nullptr, nullptr, 0);
        ctx->DSSetShader(nullptr, nullptr, 0);
        ctx->PSSetShader(ps, nullptr, 0);
        ctx->RSSetState(rs);
        ctx->RSSetScissorRects(0, nullptr);
        const float factor[4] = {};
        ctx->OMSetBlendState(blend, factor, 0xffffffff);
        ctx->OMSetDepthStencilState(dss, 0);
        ctx->OMSetRenderTargets(1, &backBufferRtv, nullptr);
        D3D11_VIEWPORT vp = {0, 0, static_cast<float>(w), static_cast<float>(h), 0, 1};
        ctx->RSSetViewports(1, &vp);
        ID3D11ShaderResourceView* srvs[2] = {frameSrv, layerSrv};
        ctx->PSSetShaderResources(0, 2, srvs);
        ctx->Draw(3, 0);
        ID3D11ShaderResourceView* none[2] = {};
        ctx->PSSetShaderResources(0, 2, none);
    }
};
UiLayer g_layer;
std::mutex g_queueLock;
std::vector<Message> g_queue;

bool isMouse(UINT msg) {
    return msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST;
}

bool isKeyboard(UINT msg) {
    return (msg >= WM_KEYFIRST && msg <= WM_KEYLAST) || msg == WM_CHAR;
}

bool isHotkey(WPARAM w) {
    return tmshaders::keys::used(static_cast<unsigned>(w));
}

LRESULT CALLBACK windowProc(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    // The menu's "Change" button waits for the next key: only it sees the key (Esc cancels).
    if (tmshaders::keys::capturing() && tmshaders::keys::feed(msg, w, l)) return 0;
    // Photo mode: focus click, aperture wheel and Esc, unless the menu has the mouse or keyboard
    // (the game may read the mouse directly too: it still sees them there).
    if (!(g_open && ((isMouse(msg) && g_wantMouse) || (isKeyboard(msg) && g_wantKeyboard))) &&
        !(g_splitBar && isMouse(msg) && g_wantMouse) && photo::handleMessage(hwnd, msg, w, l))
        return 0;
    if (g_open && (isMouse(msg) || isKeyboard(msg) || msg == WM_SETFOCUS || msg == WM_KILLFOCUS)) {
        {
            std::lock_guard<std::mutex> lock(g_queueLock);
            if (g_queue.size() < 512) g_queue.push_back({msg, w, l});
        }
        // Keep clicks and typing in the menu away from the game (its window messages; the game may
        // also read the mouse directly).
        if ((isMouse(msg) && g_wantMouse) || (isKeyboard(msg) && g_wantKeyboard && !isHotkey(w))) return 0;
    } else if (g_splitBar && isMouse(msg)) {
        // The split's bar with the menu closed: the moves always (hover; the game keeps them too),
        // presses and the wheel only over the bar (or while ImGui holds a press of its own).
        {
            std::lock_guard<std::mutex> lock(g_queueLock);
            if (g_queue.size() < 512) g_queue.push_back({msg, w, l});
        }
        if (msg != WM_MOUSEMOVE && g_wantMouse) return 0;
    }
    return CallWindowProcW(g_originalProc, hwnd, msg, w, l);
}

void toast(const std::string& text, ULONGLONG ms = 3000) {
    g_toast = text;
    g_toastUntil = GetTickCount64() + ms;
}

// The keys come from tmshaders::keys (defaults: F8 menu, F5 effects on/off - ManiaPlanet's F7 is its friends list -, F6 photo
// mode, Shift+F6 its compare split, F12 capture (photo in photo mode)); the player can rebind them in the menu.
void hotkeys() {
    namespace keys = tmshaders::keys;
    // Polled every frame so the edge state stays current, also while another window has the focus.
    const bool menuKey = keys::edge(keys::Action::Menu), effectsKey = keys::edge(keys::Action::Effects);
    const bool photoKey = keys::edge(keys::Action::Photo), splitKey = keys::edge(keys::Action::PhotoSplit);
    const bool captureKey = keys::edge(keys::Action::Capture);
    if (GetForegroundWindow() != g_window) return;
    Config& config = Config::get();
    // A text field in the menu has the keyboard: only F keys count (typing must not trigger a hotkey).
    const bool typing = g_open && ImGui::GetIO().WantTextInput;
    auto allowed = [&](keys::Action a) { return !typing || (keys::get(a).vk >= VK_F1 && keys::get(a).vk <= VK_F24); };
    if (effectsKey && allowed(keys::Action::Effects)) {
        config.settings.enabled = !config.settings.enabled;
        config.markDirty();
        toast(config.settings.enabled ? "TM Vibrant Shaders: on" : "TM Vibrant Shaders: off");
    }
    if (splitKey && allowed(keys::Action::PhotoSplit)) photo::toggleSplit();
    if (photoKey && allowed(keys::Action::Photo)) photo::toggle();
    if (captureKey && allowed(keys::Action::Capture)) {
        if (photo::active()) {
            photo::request(keys::shiftHeld()); // Shift: a hi-res photo (tiles, the Game camera option)
        } else {
            capture::request();
            toast("Frame captured (Documents\\ManiaPlanet\\TMVS\\captures)");
        }
    }
    if (menuKey && allowed(keys::Action::Menu)) config.showOverlay = !config.showOverlay;
}

// What the ManiaPlanet build can do so far; the menu shows only these.
bool supports(const tmshaders::Field& f) {
    return Effects::supports(f.key);
}

const char* placedText(hooks::Placed p) {
    switch (p) {
    case hooks::Placed::BeforeHud: return "before the interface";
    case hooks::Placed::EndOfFrame: return "at the end of the frame (interface included)";
    case hooks::Placed::Fallback: return "at the end of the frame: interface start not found";
    default: return "nowhere";
    }
}

// ManiaPlanet's own options and what the mod found in the engine (Settings page).
void gamePanel() {
    Options& o = options::current();
    const hooks::Stats& st = hooks::stats();
    const ImVec4 good(0.45f, 0.85f, 0.45f, 1), warn(0.95f, 0.75f, 0.3f, 1), bad(0.95f, 0.4f, 0.35f, 1);
    bool changed = ImGui::Checkbox("HDR stage", &o.hdrStage);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("On: bright lights and sky keep colour and detail.\n"
                          "Off: the game's tone map stays and the look is applied on top.");
    int placement = static_cast<int>(o.placement);
    changed |= ImGui::RadioButton("Before HUD", &placement, 0);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("The look is applied before the HUD, which stays untouched.");
    ImGui::SameLine();
    changed |= ImGui::RadioButton("End of frame", &placement, 1);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("The look also applies to the HUD.");
    o.placement = static_cast<Placement>(placement);
    changed |= ImGui::Checkbox("Fallback: end of frame", &o.fallbackAtEnd);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Applies the look at the end of the frame if the HUD start can't be found.");
    changed |= ImGui::Checkbox("Game light sources", &o.engineLightDraws);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("On: lamps, light strips, screens, halos and car lights glow as the game draws them.\n"
                          "Off: light sources are guessed from the image. F12 saves the buffer.");
    ImGui::SetNextItemWidth(ImGui::CalcItemWidth());
    ImGui::SliderFloat("Soft sun shadows", &o.softShadows, 0.0f, 4.0f, o.softShadows > 0.0f ? "%.2f deg" : "Off");
    if (o.softShadows < 0.05f) o.softShadows = 0.0f;
    changed |= ImGui::IsItemDeactivatedAfterEdit();
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Sharp where a shadow starts, softer the farther it falls.\n"
                          "The value is the sun's size in the sky (real sun: 0.5 degrees; more is softer).\n"
                          "Off: the game's own shadows.\n"
                          "Not tested against ManiaPlanet's anti-cheat.");
    changed |= ImGui::Checkbox("Game camera", &o.gameCamera);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Photo zoom and hi-res photos.\n"
                          "Writes into the game's camera. Not tested against ManiaPlanet's anti-cheat.");
    // Only while Game moonlight is Black hole (engineMoonChoice): its brightness. Off is that choice's job.
    if (o.blackHoleMoon > 0.0f) {
        ImGui::SetNextItemWidth(ImGui::CalcItemWidth());
        ImGui::SliderFloat("Black hole light", &o.blackHoleMoon, 0.25f, 2.0f, "%.2f");
        if (o.blackHoleMoon < 0.25f) o.blackHoleMoon = 0.25f;
        changed |= ImGui::IsItemDeactivatedAfterEdit();
        if (ImGui::IsItemHovered())
            if (const char* tip = tmshaders::menu::tooltip("BlackHoleMoon")) ImGui::SetTooltip("%s", tip);
    }
    if (changed) options::save();
    int view = static_cast<int>(o.view);
    ImGui::SetNextItemWidth(ImGui::CalcItemWidth());
    if (ImGui::Combo("View", &view,
                     "The mod\0Split with the game\0Check: depth\0Check: normals\0Check: motion\0Check: albedo\0"
                     "Check: world grid\0"))
        o.view = static_cast<View>(view);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Compare with the game, or show debug views of what the mod reads.");
    if (o.view == View::Split) {
        ImGui::SetNextItemWidth(ImGui::CalcItemWidth());
        ImGui::SliderFloat("Split", &o.split, 0.0f, 1.0f);
    }
    if (ImGui::Button(("Capture (" + tmshaders::keys::name(tmshaders::keys::get(tmshaders::keys::Action::Capture)) + ")").c_str()))
        capture::request();
    if (!capture::lastFolder().empty()) {
        ImGui::SameLine();
        if (ImGui::Button("Open capture")) ShellExecuteW(nullptr, L"open", capture::lastFolder().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
    ImGui::Separator();
    if (st.toneMapSeen && st.toneMapped) ImGui::TextColored(good, "HDR stage replaces the engine's tone map");
    else if (st.toneMapSeen) ImGui::TextColored(good, "Scene found (the engine's tone map)");
    else ImGui::TextColored(warn, "No scene in this frame (menu)");
    const ImVec4 placedColour = st.placed == hooks::Placed::BeforeHud || st.placed == hooks::Placed::EndOfFrame ? good
                                : st.placed == hooks::Placed::Fallback                                         ? warn
                                                                                                              : bad;
    ImGui::TextColored(placedColour, "Finish %s", placedText(st.placed));
    if (st.cameraFound) ImGui::TextColored(good, "Camera found (eye %.0f %.0f %.0f)", st.eye[0], st.eye[1], st.eye[2]);
    else ImGui::TextDisabled("Camera not found in this frame");
    std::string found;
    for (int i = 0; i < kTexCount; i++) {
        if (!(st.textures & (1u << i))) continue;
        if (!found.empty()) found += ", ";
        found += engineTextureName(i);
    }
    ImGui::TextDisabled("Engine textures: %s", found.empty() ? "none" : found.c_str());
    ImGui::TextDisabled("Soft shadows: %s", softshadow::status());
    ImGui::TextDisabled("Water: %s", water::status());
    ImGui::TextDisabled("Game camera: %s", gamecamera::status());
    ImGui::TextDisabled("Replay editor: %s", game::replayEditor() ? "open (counts as a replay)" : "closed");
    ImGui::TextDisabled("Shaders recognised: %u of %u, %u draws, %ux%u", st.shadersKnown, st.shadersCreated, st.drawsLastFrame,
                        st.width, st.height);
}

// Game moonlight (EngineMoon) in TrackMania 2. Its moon can't be moved (TMNF's Black hole moves it
// when the map's light is built, a write into the game), so EngineMoon 0 and 1 did the same here and
// the menu's "Black hole" changed nothing. The three choices are what this build can do: Game's keeps
// the moon; Black hole is BlackHoleMoon (maniaplanet.ini: the shaders take the moon out and the black
// hole lights the scene instead, at the last brightness); Off takes the moon's light out (EngineMoon 2).
bool engineMoonChoice(tmshaders::Settings& s, const char* label) {
    Options& o = options::current();
    static float brightness = 1.0f; // the black hole's last brightness, for choosing it again
    if (o.blackHoleMoon > 0.0f) brightness = o.blackHoleMoon;
    int choice = o.blackHoleMoon > 0.0f ? 1 : (s.engineMoon == 2 ? 2 : 0);
    static const char* kMoons[] = {"Game's", "Black hole", "Off"};
    if (!ImGui::Combo(label, &choice, kMoons, IM_ARRAYSIZE(kMoons))) return false;
    s.engineMoon = choice == 2 ? 2 : 1;
    o.blackHoleMoon = choice == 1 ? brightness : 0.0f;
    options::save();
    return true;
}

} // namespace

void init(HWND window, ID3D11Device* device, ID3D11DeviceContext* ctx) {
    if (g_ready || !window) return;
    g_window = window;
    g_device = device;
    g_ctx = ctx;
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
    tmshaders::menu::setupStyle(window);
    ImGui_ImplWin32_Init(window);
    ImGui_ImplDX11_Init(device, ctx);
    g_originalProc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&windowProc)));
    g_ready = true;
    toast("TM Vibrant Shaders " TMVS_MP_VERSION ": " + tmshaders::keys::name(tmshaders::keys::get(tmshaders::keys::Action::Menu)) +
              " menu, " + tmshaders::keys::name(tmshaders::keys::get(tmshaders::keys::Action::Effects)) + " on/off",
          8000);
    TMVS_LOG("overlay: ready on window %p", static_cast<void*>(window));
}

void frame(ID3D11RenderTargetView* backBuffer) {
    if (!g_ready || !backBuffer) return;
    Config& config = Config::get();
    config.tick(); // saves settings.ini a moment after a change
    hotkeys();
    // Detached menu windows kept on screen with the menu closed (drawn at Present: never in photos).
    const bool pinned = tmshaders::menu::pinnedWindows();
    g_open = config.showOverlay || pinned;
    if (!config.showOverlay) tmshaders::keys::cancelCapture(); // the menu was closed meanwhile
    const bool showToast = GetTickCount64() < g_toastUntil;
    const char* photoLine = photo::status();
    if (!config.showOverlay) config.previewPreset.clear();
    // With photo mode's line on screen only, as TMNF's (drawn at Present: never in the photos).
    g_splitBar = photo::splitShown() && *photoLine;
    if (!g_splitBar && !pinned && !config.showOverlay) g_wantMouse = false;
    // The Misc page's split times and finish effects stay with the menu closed (not in photo mode
    // or the video export).
    const bool hideMisc = photo::active() || hooks::videoExport();
    const bool misc = splits::wantsOverlay() && !hideMisc;
    if (!config.showOverlay && !pinned && !showToast && !*photoLine && !photo::splitShown() && !misc) return;

    std::vector<Message> messages;
    {
        std::lock_guard<std::mutex> lock(g_queueLock);
        messages.swap(g_queue);
    }
    for (const auto& m : messages) ImGui_ImplWin32_WndProcHandler(g_window, m.msg, m.w, m.l);

    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGuiIO& io = ImGui::GetIO();
    // ImGui's pointer over the menu (the game hides the OS cursor), the game's elsewhere.
    io.MouseDrawCursor = (config.showOverlay || pinned || g_splitBar) && io.WantCaptureMouse;
    ImGui::NewFrame();
    splits::drawOverlay(config.showOverlay, hideMisc);
    if (config.showOverlay || pinned) {
        // The effects' GPU times for the Performance page (as TMNF's pipeline reports them).
        struct Timings : tmshaders::menu::PassTimings {
            int count() const override { return kPassCount; }
            const char* name(int pass) const override { return passName(pass); }
            float time(int pass) const override {
                const Effects* fx = hooks::effects();
                return fx ? fx->profiler().time(pass) : 0.0f;
            }
            float total() const override {
                const Effects* fx = hooks::effects();
                return fx ? fx->profiler().total() : 0.0f;
            }
        };
        static Timings timings;
        static tmshaders::menu::Host host = [] {
            tmshaders::menu::Host h;
            h.picture = [](const std::string& preset) {
                return reinterpret_cast<ImTextureID>(thumbnails::get(g_device, preset));
            };
            h.icon = [](int size) { return reinterpret_cast<ImTextureID>(thumbnails::icon(g_device, size)); };
            h.supports = supports;
            h.timings = &timings;
            h.reloadShaders = false;
            h.autoQualityReduced = [] { return hooks::autoQualityReduced(); };
            // The scene effects' debug views (scene.hlsl PS_Lighting; the stages use 20-49).
            h.debugViews = {{0, "Final image"},
                            {1, "Depth"},
                            {2, "Normals (world)"},
                            {3, "Ambient occlusion"},
                            {4, "Sun shadows (engine + contact)"},
                            {9, "Engine light: sun"},
                            {10, "Engine light: ambient"},
                            {11, "Engine light: the rest"},
                            {12, "Light sources (lamps, neon)"},
                            {13, "The moon's glint (Game moonlight: Black hole)"},
                            {20, "Light shafts"},
                            {21, "Volumetric clouds"},
                            {22, "Sky"},
                            {23, "Sky average (haze colour)"},
                            {24, "Lens flare source"},
                            {25, "Volumetric light (lit haze)"},
                            {40, "Depth of field: blur size"},
                            {41, "Motion"}};
            // What works differently here than in TMNF (the shared tooltips describe TMNF's).
            h.tips = {{"GameNight", "Day and sunset maps under a night sky (Starry night, Black hole, Aurora): darkens sky light, light maps and reflections to moonlight, since TrackMania 2 can't change the time of day. Lamps and neon stay. Night maps are unchanged (with Game moonlight Off their sky light is darkened too)."},
                      {"EngineMoon", "Night maps under a night sky (Starry night, Black hole, Aurora). Game's: the moon stays as it is. Black hole: the moon's light and blue glint are replaced by the black hole's warm light (brightness: Black hole light, ManiaPlanet panel); under other skies the moon stays. Off: the moon's light and glint go (with Real night on, the sky light dims too). Lamps and neon stay. Applies at once."},
                      {"Floodlights", "Brightness of the game's lamps, neon and screens. 0 turns them off."},
                      {"CinematicOnlyInReplays", "Motion blur and depth of field only in the replay editor, the video export and photo mode. Off: always."},
                      {"CleanHighlights", "Night skies: no sun glare on metal and white surfaces. Off: the look of 1.4.0."},
                      {"MapFileNames", "Names photos after the map and the time. Off: photo_001."},
                      {"AntiAliasing", "Smooths jagged edges (SMAA). Off: only the game's own anti-aliasing."},
                      {"DofAutofocus", "Where automatic focus sits. Middle: the screen centre. Car: your car, or the centre while it is off screen. A click in photo mode still wins."}};
            h.engineMoon = engineMoonChoice;
            h.fNumber = photo::fNumber;
            h.splitOn = &photo::splitOn();
            h.splitPosition = &photo::splitPosition();
            h.splitSwapped = &photo::splitSwapped();
            h.splitPreset = &photo::splitPreset();
            h.splitNote = "Also in photos. A preset side gets the aperture; the game's image stays sharp. "
                          "Soft shadows and light sources are the same on both sides.";
            h.photoOn = [] {
                if (!photo::active()) photo::toggle();
            };
            // Hide car: the cars' draws skipped (hooks.cpp). No Hide editor: TrackMania 2's replay
            // editor isn't hidden by the mod.
            h.photoHideCar = true;
            h.photoHideEditor = false;
            // No Auto photo mode: the game's free camera isn't hooked (photo11.cpp never reads
            // PhotoAuto). Hide HUD works (hooks.cpp, hideInterfaceDraw).
            h.photoAutoMode = false;
            // The Misc page: split times, the Session panel, finish effects (splits11.cpp); no minimap.
            h.miscPage = splits::drawPage;
            h.miscMinimap = false;
            h.mapComments = [](std::string& comments) { return maplook::editorComments(comments); };
            h.setMapComments = [](const std::string& comments) { return maplook::setEditorComments(comments); };
            h.gamePanelTitle = "ManiaPlanet";
            h.gamePanel = gamePanel;
            return h;
        }();
        // The F8 menu's theme as in TrackMania Nations/United (Settings: Stadium, Exchange, Classic); TrackMania 2
        // had none and always drew the Classic look. Exchange takes Nations' colour; the Stadium glass is the
        // tint alone (no blurred game picture here yet).
        host.themeChoice = true;
        host.theme = tmshaders::menu::ownTheme(Config::get().menuTheme, tmshaders::menu::GameColour::Nations);
        tmshaders::menu::draw(host);
    }
    if (*photoLine) {
        // Photo mode line, top left. Drawn at Present: never in the photos.
        ImGui::SetNextWindowPos(ImVec2(16.0f * tmshaders::menu::scale(), 16.0f * tmshaders::menu::scale()));
        ImGui::SetNextWindowBgAlpha(0.55f);
        ImGui::Begin("##photo", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs |
                         ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoSavedSettings);
        ImGui::TextUnformatted(photoLine);
        ImGui::End();
    }
    if (g_splitBar) {
        // The compare split: which side is which at the line near the bottom, the other side a
        // list to switch it without the menu (the menu's, shared with TMNF).
        const bool mineLeft = photo::splitSwapped();
        tmshaders::menu::drawSplitBar(photo::splitName(!mineLeft), photo::splitPreset(), photo::splitPosition(), mineLeft, std::string(),
                                      48.0f);
    }
    if (showToast) {
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, 40), ImGuiCond_Always, ImVec2(0.5f, 0));
        ImGui::SetNextWindowBgAlpha(0.8f);
        ImGui::Begin("##toast", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs |
                         ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav);
        ImGui::TextUnformatted(g_toast.c_str());
        ImGui::End();
    }
    ImGui::Render();
    g_wantMouse = io.WantCaptureMouse;
    g_wantKeyboard = io.WantCaptureKeyboard;

    StateBackup backup;
    backup.save(g_ctx);
    ID3D11Resource* res = nullptr;
    backBuffer->GetResource(&res);
    ID3D11Texture2D* bb = nullptr;
    if (res) res->QueryInterface(__uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&bb));
    if (res) res->Release();
    if (bb && g_layer.ensure(g_device, bb)) {
        const float clear[4] = {};
        g_ctx->ClearRenderTargetView(g_layer.layerRtv, clear);
        g_ctx->OMSetRenderTargets(1, &g_layer.layerRtv, nullptr);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        g_layer.composite(g_ctx, bb, backBuffer);
    } else {
        g_ctx->OMSetRenderTargets(1, &backBuffer, nullptr);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    }
    if (bb) bb->Release();
    backup.restore(g_ctx);
}

void releaseTargets() {
    g_layer.releaseTargets();
}

} // namespace overlay
} // namespace tmvs_mp
