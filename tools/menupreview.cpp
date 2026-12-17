// Renders the F8 menu (src/menu.cpp) outside the game into PNGs, one per page and scroll position, on a
// hidden window's Direct3D 9 device: for checking layout, texts and contrast at a screen size (the menu's
// scale follows the height: 1080 -> 1.0, 1440 -> 1.33). Settings start from the defaults in a folder of
// its own (never the game's settings.ini). What needs the game is stood in for: the preset pictures come
// from thumbnails/, the GPU timings and resource packs are made up, the Misc page (minimap, split times)
// is left out.
//   tmvs_menupreview.exe <out folder> [--size 1920x1080] [--tag name] [--background file.jpg]
//                        [--repo <repo folder>] [--detached]
//                        [--theme stadium|exchange] [--fonts <folder>] [--mouse x,y] [--click x,y ...]
//                        [--overlay stadium|exchange|classic|all]
// Files: <out>\<tag>_<nn>_<page>[_<scroll>].png
// --theme: the pages inside a Horizon Host menu card in that theme (ABI 1.8), as drawPageForHost draws them there;
// --fonts: the Barlow fonts (default: horizon-host-theme/assets/fonts beside the repo's folder); --mouse: where the
// pointer rests (a row lit and explained in Stadium's help panel). Files: <out>\<tag>_<theme>_<nn>_<page>[_<scroll>].png
// --overlay (with --size 2560x1440): the split times panel, the Session panel and the minimap's window in that theme,
// the top right corner as split-<theme>[-finished|-menu].png (made-up race and map: src/misc previewState/previewPicture).
#include "clips/clips.h"
#include "config.h"
#include "image.h"
#include "log.h"
#include "menu.h"
#ifdef TMVS_OVERLAY_PREVIEW
#include "misc/internal.h"
#endif
#include "imgui.h"
#include "imgui_internal.h"
#include "backends/imgui_impl_dx9.h"
#include "backends/imgui_impl_win32.h"
#include <windows.h>
#include <d3d9.h>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

using namespace tmshaders;

namespace {

IDirect3DDevice9* g_device = nullptr;
std::wstring g_repo;
std::map<std::string, IDirect3DTexture9*> g_pictures;

IDirect3DTexture9* texture(const std::vector<uint32_t>& pixels, int w, int h) {
    IDirect3DTexture9* t = nullptr;
    if (FAILED(g_device->CreateTexture(static_cast<UINT>(w), static_cast<UINT>(h), 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &t, nullptr))) return nullptr;
    D3DLOCKED_RECT r{};
    if (SUCCEEDED(t->LockRect(0, &r, nullptr, 0))) {
        for (int y = 0; y < h; y++) memcpy(static_cast<BYTE*>(r.pBits) + static_cast<size_t>(r.Pitch) * y, &pixels[static_cast<size_t>(w) * y], w * 4u);
        t->UnlockRect(0);
    }
    return t;
}

IDirect3DTexture9* load(const std::wstring& path) {
    std::vector<uint32_t> pixels;
    int w = 0, h = 0;
    if (!image::readRgba(path, pixels, w, h)) return nullptr;
    return texture(pixels, w, h);
}

// A built-in preset's picture: thumbnails/<name, lower case, spaces as _>.jpg.
ImTextureID picture(const std::string& preset) {
    auto it = g_pictures.find(preset);
    if (it == g_pictures.end()) {
        std::wstring file;
        for (char c : preset) file += static_cast<wchar_t>(c == ' ' ? '_' : std::tolower(static_cast<unsigned char>(c)));
        it = g_pictures.emplace(preset, load(g_repo + L"\\thumbnails\\" + file + L".jpg")).first;
    }
    return static_cast<ImTextureID>(reinterpret_cast<intptr_t>(it->second));
}

struct FakeTimings : menu::PassTimings {
    // The pipeline's own pass names (pipeline.cpp kEntryPoints), so the cost groups find them.
    int count() const override { return 8; }
    const char* name(int pass) const override {
        static const char* const kNames[] = {"LinearDepth", "OcclusionShadow", "BilateralBlur", "HeightSplat", "BloomDown", "BloomUp", "Final", "SmaaBlend"};
        return kNames[pass];
    }
    float time(int pass) const override {
        static const float kMs[] = {0.29f, 0.52f, 0.10f, 0.81f, 0.21f, 0.12f, 0.18f, 0.21f};
        return kMs[pass];
    }
    float total() const override { return 2.44f; }
};

struct FakePacks : menu::ResourcePacks {
    std::vector<Pack> list{{"Stadium", "Stadium Clean", "StadiumClean.zip", "4.0 MB", true},
                           {"Stadium", "Night Lights HD", "NightLightsHD.zip", "12.6 MB", true}};
    const std::vector<Pack>& packs() override { return list; }
    std::vector<std::string> environments() override { return {"Stadium", "Island", "Coast"}; }
    void refresh() override {}
    ImTextureID preview(size_t, int& width, int& height) override {
        width = height = 0;
        return 0;
    }
    void openFolder(const std::string&) override {}
    std::string status() override { return "Stadium: the map's own textures"; }
    bool hooked() override { return true; }
    Live live() override { return Live(); }
    std::string applyNow() override { return std::string(); }
};

LRESULT CALLBACK windowProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

// cx, cy, cw, ch: only that part of the picture (cw < 0: all of it).
bool savePng(const std::wstring& path, int w, int h, int cx = 0, int cy = 0, int cw = -1, int ch = -1) {
    IDirect3DSurface9* back = nullptr;
    IDirect3DSurface9* mem = nullptr;
    bool ok = SUCCEEDED(g_device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back)) &&
              SUCCEEDED(g_device->CreateOffscreenPlainSurface(static_cast<UINT>(w), static_cast<UINT>(h), D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM, &mem, nullptr)) &&
              SUCCEEDED(g_device->GetRenderTargetData(back, mem));
    D3DLOCKED_RECT r{};
    if (ok && SUCCEEDED(mem->LockRect(&r, nullptr, D3DLOCK_READONLY))) {
        if (cw < 0) cw = w, ch = h;
        cw = std::min(cw, w - cx), ch = std::min(ch, h - cy);
        std::vector<unsigned char> rgb(static_cast<size_t>(cw) * ch * 3);
        for (int y = 0; y < ch; y++) {
            const BYTE* row = static_cast<const BYTE*>(r.pBits) + static_cast<size_t>(r.Pitch) * (y + cy) + static_cast<size_t>(cx) * 4;
            for (int x = 0; x < cw; x++) {
                unsigned char* d = &rgb[(static_cast<size_t>(y) * cw + x) * 3];
                d[0] = row[x * 4 + 2];
                d[1] = row[x * 4 + 1];
                d[2] = row[x * 4 + 0];
            }
        }
        mem->UnlockRect();
        ok = image::writePng(path, rgb.data(), cw, ch);
    } else {
        ok = false;
    }
    if (mem) mem->Release();
    if (back) back->Release();
    return ok;
}

// --theme stadium|exchange: the pages as Horizon Host's menu shows them in its theme (plugin ABI 1.8): its fonts
// (Barlow from a horizon-host checkout's assets\fonts for Stadium, Segoe UI for Exchange), its ImGui style and
// colours (horizon-host src/host/ui/ui_theme.h and ui_style.cpp), a card like the plugin page's, and the game
// blurred behind it (what the host's back-buffer copy will give; TMVS draws it under its tint).
ImVec4 hex(uint32_t v, float a = 1.0f) {
    return ImVec4(((v >> 16) & 255u) / 255.0f, ((v >> 8) & 255u) / 255.0f, (v & 255u) / 255.0f, a);
}

struct PreviewTheme {
    menu::Theme theme;
    ImFont* title = nullptr;
    ImVec4 bg, card;
};

ImFont* addFont(const std::wstring& file, float px) {
    if (GetFileAttributesW(file.c_str()) == INVALID_FILE_ATTRIBUTES) return nullptr;
    char path[MAX_PATH * 3] = {};
    WideCharToMultiByte(CP_UTF8, 0, file.c_str(), -1, path, sizeof(path), nullptr, nullptr);
    return ImGui::GetIO().Fonts->AddFontFromFileTTF(path, px);
}

PreviewTheme makeTheme(bool exchange, float s, const std::wstring& fonts) {
    wchar_t windows[MAX_PATH] = {};
    GetWindowsDirectoryW(windows, MAX_PATH);
    const std::wstring system = std::wstring(windows) + L"\\Fonts\\";
    auto font = [&](const wchar_t* own, const wchar_t* fallback, float px) {
        ImFont* f = own ? addFont(fonts + L"\\" + own, px) : nullptr;
        return f ? f : addFont(system + fallback, px);
    };
    PreviewTheme p;
    menu::Theme& t = p.theme;
    if (exchange) {
        t.kind = menu::Theme::Exchange;
        t.fontBody = font(nullptr, L"segoeui.ttf", 16.0f * s);
        p.title = font(nullptr, L"segoeuib.ttf", 26.0f * s);
        t.fontSmall = font(nullptr, L"segoeui.ttf", 13.0f * s);
        t.fontLabel = font(nullptr, L"seguisb.ttf", 15.0f * s);
        // TMNF's red
        t.accent = hex(0xd92828);
        t.accent2 = ImVec4(t.accent.x + (1.0f - t.accent.x) * 0.18f, t.accent.y + (1.0f - t.accent.y) * 0.18f, t.accent.z + (1.0f - t.accent.z) * 0.18f, 1.0f);
        t.accentDeep = hex(0xaa1c1c);
        t.accentInk = ImVec4(1, 1, 1, 1);
        t.text = hex(0xeeeeee), t.text2 = hex(0xdddddd), t.muted = hex(0xa8aaae);
        t.line = ImVec4(1, 1, 1, 0.08f);
        t.surface = hex(0x3e3e3e), t.surface3 = hex(0x525252);
        t.field = hex(0x2a2a2a), t.fieldBorder = hex(0x585858);
        t.button = hex(0x4a4a4a), t.buttonHover = hex(0x555555);
        t.radiusSm = 6.0f * s, t.radius = 10.0f * s, t.radiusPill = 15.0f * s;
        p.bg = hex(0x303030, 0.97f);
        p.card = hex(0x3e3e3e);
    } else {
        t.kind = menu::Theme::Stadium;
        t.fontBody = font(L"Barlow-Regular.ttf", L"segoeui.ttf", 16.0f * s);
        p.title = font(L"BarlowCondensed-ExtraBoldItalic.ttf", L"seguisb.ttf", 30.0f * s);
        t.fontSmall = font(L"Barlow-Medium.ttf", L"segoeui.ttf", 13.5f * s);
        t.fontLabel = font(L"BarlowCondensed-Bold.ttf", L"seguisb.ttf", 17.0f * s);
        t.accent = hex(0x40e894), t.accent2 = hex(0x74f0b2), t.accentDeep = t.accent, t.accentInk = hex(0x06120d);
        t.text = hex(0xeef6f2), t.text2 = hex(0xcfdcd6), t.muted = hex(0xa9bdb5);
        t.line = ImVec4(1, 1, 1, 0.08f);
        t.surface = hex(0x151d20), t.surface3 = hex(0x222c2f);
        t.field = ImVec4(1, 1, 1, 0.07f), t.fieldBorder = ImVec4(1, 1, 1, 0.0f);
        t.button = ImVec4(1, 1, 1, 0.10f), t.buttonHover = ImVec4(1, 1, 1, 0.16f);
        p.bg = hex(0x081013, 0.97f);
        p.card = ImVec4(1, 1, 1, 0.055f);
    }
    // ABI 1.9: big titles and the tint over the blurred game.
    t.fontDisplay = exchange ? font(nullptr, L"segoeuib.ttf", 30.0f * s) : font(L"BarlowCondensed-ExtraBoldItalic.ttf", L"seguisb.ttf", 44.0f * s);
    t.tint = exchange ? ImVec4(20 / 255.0f, 20 / 255.0f, 20 / 255.0f, 0.60f) : ImVec4(6 / 255.0f, 12 / 255.0f, 16 / 255.0f, 0.62f);
    if (t.fontBody) ImGui::GetIO().FontDefault = t.fontBody;
    // The host's ImGui style (ui_style.cpp applyStyle), the parts a plugin page sees.
    ImGuiStyle& st = ImGui::GetStyle();
    st = ImGuiStyle();
    st.WindowPadding = ImVec2(16.0f * s, 16.0f * s);
    st.FramePadding = ImVec2(12.0f * s, 8.0f * s);
    st.CellPadding = ImVec2(12.0f * s, 8.0f * s);
    st.ItemSpacing = ImVec2(12.0f * s, 8.0f * s);
    st.ItemInnerSpacing = ImVec2(8.0f * s, 4.0f * s);
    st.IndentSpacing = 24.0f * s;
    st.ScrollbarSize = 12.0f * s;
    st.GrabMinSize = (exchange ? 10.0f : 6.0f) * s;
    st.ChildBorderSize = 0.0f;
    st.FrameBorderSize = exchange ? 1.0f : 0.0f;
    st.WindowRounding = t.radius, st.ChildRounding = t.radius, st.FrameRounding = t.radiusSm, st.PopupRounding = t.radiusSm;
    st.GrabRounding = t.radiusSm, st.TabRounding = t.radiusSm, st.ScrollbarRounding = exchange ? 12.0f * s : 0.0f;
    ImVec4* c = st.Colors;
    c[ImGuiCol_Text] = t.text;
    c[ImGuiCol_TextDisabled] = t.muted;
    c[ImGuiCol_WindowBg] = p.bg;
    c[ImGuiCol_ChildBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_PopupBg] = exchange ? hex(0x3e3e3e, 0.98f) : hex(0x151d20, 0.98f);
    c[ImGuiCol_Border] = exchange ? t.fieldBorder : t.line;
    c[ImGuiCol_FrameBg] = t.field;
    c[ImGuiCol_FrameBgHovered] = exchange ? hex(0x494949) : ImVec4(1, 1, 1, 0.11f);
    c[ImGuiCol_FrameBgActive] = exchange ? t.surface3 : ImVec4(1, 1, 1, 0.15f);
    c[ImGuiCol_CheckMark] = t.accent;
    c[ImGuiCol_SliderGrab] = t.accent;
    c[ImGuiCol_SliderGrabActive] = t.accent2;
    c[ImGuiCol_Button] = t.button;
    c[ImGuiCol_ButtonHovered] = t.buttonHover;
    c[ImGuiCol_ButtonActive] = exchange ? hex(0x5e5e5e) : ImVec4(1, 1, 1, 0.22f);
    c[ImGuiCol_Header] = ImVec4(t.accent.x, t.accent.y, t.accent.z, 0.16f);
    c[ImGuiCol_HeaderHovered] = exchange ? t.surface3 : ImVec4(1, 1, 1, 0.09f);
    c[ImGuiCol_HeaderActive] = ImVec4(t.accent.x, t.accent.y, t.accent.z, 0.40f);
    c[ImGuiCol_Separator] = t.line;
    c[ImGuiCol_ScrollbarBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_ScrollbarGrab] = ImVec4(1, 1, 1, 0.14f);
    c[ImGuiCol_TableHeaderBg] = exchange ? hex(0x494949) : hex(0x1b2427);
    c[ImGuiCol_TableRowBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_TableRowBgAlt] = ImVec4(1, 1, 1, 0.025f);
    c[ImGuiCol_TextSelectedBg] = ImVec4(t.accent.x, t.accent.y, t.accent.z, 0.35f);
    c[ImGuiCol_NavCursor] = t.accent2;
    return p;
}

// The backdrop made small and soft: the blurred game the host will hand out (bilinear does the rest).
IDirect3DTexture9* blurred(const std::wstring& path) {
    std::vector<uint32_t> pixels;
    int w = 0, h = 0;
    if (!image::readRgba(path, pixels, w, h) || w < 64 || h < 64) return nullptr;
    const int f = 16, bw = w / f, bh = h / f;
    std::vector<float> rgb(static_cast<size_t>(bw) * bh * 3, 0.0f);
    for (int y = 0; y < bh * f; y++)
        for (int x = 0; x < bw * f; x++) {
            const uint32_t v = pixels[static_cast<size_t>(y) * w + x];
            float* d = &rgb[(static_cast<size_t>(y / f) * bw + x / f) * 3];
            d[0] += ((v >> 16) & 255u), d[1] += ((v >> 8) & 255u), d[2] += (v & 255u);
        }
    for (float& v : rgb) v /= static_cast<float>(f * f);
    for (int pass = 0; pass < 3; pass++) {
        std::vector<float> out(rgb.size());
        for (int y = 0; y < bh; y++)
            for (int x = 0; x < bw; x++)
                for (int k = 0; k < 3; k++) {
                    float sum = 0.0f;
                    int n = 0;
                    for (int dy = -1; dy <= 1; dy++)
                        for (int dx = -1; dx <= 1; dx++) {
                            const int sx = std::clamp(x + dx, 0, bw - 1), sy = std::clamp(y + dy, 0, bh - 1);
                            sum += rgb[(static_cast<size_t>(sy) * bw + sx) * 3 + k];
                            n++;
                        }
                    out[(static_cast<size_t>(y) * bw + x) * 3 + k] = sum / n;
                }
        rgb.swap(out);
    }
    std::vector<uint32_t> soft(static_cast<size_t>(bw) * bh);
    for (size_t i = 0; i < soft.size(); i++)
        soft[i] = 0xFF000000u | (static_cast<uint32_t>(rgb[i * 3]) << 16) | (static_cast<uint32_t>(rgb[i * 3 + 1]) << 8) | static_cast<uint32_t>(rgb[i * 3 + 2]);
    return texture(soft, bw, bh);
}

// The scrolling rows of a Stadium page with the help panel ("tmvsRows"), else the card.
ImGuiWindow* themedScroller() {
    ImGuiWindow* card = nullptr;
    for (ImGuiWindow* w : ImGui::GetCurrentContext()->Windows) {
        if (strstr(w->Name, "tmvsRows")) return w;
        if (strstr(w->Name, "hzcard")) card = w;
    }
    return card;
}

// The menu's page child (scrolls), found by its name ("TM Vibrant Shaders/page_XXXXXXXX").
ImGuiWindow* pageChild() {
    ImGuiWindow* page = nullptr;
    for (ImGuiWindow* w : ImGui::GetCurrentContext()->Windows) {
        if (!strstr(w->Name, "TM Vibrant Shaders/page_")) continue;
        if (strstr(w->Name, "tmvsRows") && w->Active) return w; // Stadium: the rows beside the help panel scroll
        if (!strstr(w->Name, "tmvsRows")) page = w;
    }
    return page;
}

#ifdef TMVS_OVERLAY_PREVIEW
// --overlay classic|stadium|exchange|all: the split times panel, the Session panel and the minimap's window (src/misc) in
// the F8 menu's themes over the backdrop, as at 2560x1440 (the sizes' reference), the top right corner cut out:
// split-<theme>.png (a run under way), split-<theme>-finished.png, split-<theme>-menu.png (the menu open: the windows'
// strips and grips). Their place is the attached one, as the game draws them.
void overlayScene(ImGuiIO& io, const std::wstring& out, int width, int height, const std::string& which, IDirect3DTexture9* backdrop) {
    struct Look {
        const char* name;
        int choice;
    };
    const Look looks[] = {{"stadium", menu::kThemeStadium}, {"exchange", menu::kThemeExchange}, {"classic", menu::kThemeClassic}};
    misc::Settings& s = misc::settings();
    s.splits = s.session = s.minimap = true;
    s.mapAutoZoom = false;
    s.mapTextured = false;
    int written = 0;
    for (const Look& look : looks) {
        if (which != "all" && which != look.name) continue;
        Config::get().menuTheme = look.choice;
        for (int variant = 0; variant < 3; variant++) {
            const bool finished = variant == 1, menuOpen = variant == 2;
            misc::splits::previewState(finished);
            misc::Frame frame;
            frame.device = g_device;
            frame.menuOpen = menuOpen;
            std::string settled;
            // 40 frames: a window's height only shrinks after 30 (the one before this look may have been taller)
            for (int i = 0; i < 40; i++) {
                io.DeltaTime = i < 39 ? 1.0f / 60.0f : 1.0f;
                ImGui_ImplDX9_NewFrame();
                ImGui_ImplWin32_NewFrame();
                io.DeltaTime = i < 39 ? 1.0f / 60.0f : 1.0f;
                ImGui::NewFrame();
                if (backdrop) ImGui::GetBackgroundDrawList()->AddImage(static_cast<ImTextureID>(reinterpret_cast<intptr_t>(backdrop)), ImVec2(0, 0), io.DisplaySize);
                misc::mapview::previewPicture();
                misc::mapview::draw(frame, ImVec2(0.0f, 0.0f), io.DisplaySize, true);
                misc::splits::draw(frame);
                // The panel's place and size must not change from one frame to the next once it has settled.
                if (i >= 34) {
                    const std::string now = misc::splits::describePanel();
                    if (i > 34 && now != settled) printf("%s %s: the split panel changed from %s to %s\n", look.name, variant == 0 ? "running" : (variant == 1 ? "finished" : "menu"), settled.c_str(), now.c_str());
                    settled = now;
                }
                ImGui::EndFrame();
                g_device->Clear(0, nullptr, D3DCLEAR_TARGET, D3DCOLOR_XRGB(40, 44, 52), 1.0f, 0);
                if (SUCCEEDED(g_device->BeginScene())) {
                    ImGui::Render();
                    ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());
                    g_device->EndScene();
                }
            }
            wchar_t name[160];
            swprintf(name, 160, L"\\split-%hs%ls.png", look.name, finished ? L"-finished" : (menuOpen ? L"-menu" : L""));
            const int cx = width - 800, cy = 0;
            if (savePng(out + name, width, height, cx, cy, 800, std::min(height, 1300))) written++;
            else printf("could not write %ls\n", name);
        }
    }
    printf("%d pictures in %ls\n", written, out.c_str());
}
#endif

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        printf("tmvs_menupreview <out folder> [--size 1920x1080] [--tag name] [--background file.jpg] [--repo folder] [--detached]\n");
        return 2;
    }
    auto wide = [](const char* s) {
        wchar_t w[MAX_PATH] = {};
        MultiByteToWideChar(CP_UTF8, 0, s, -1, w, MAX_PATH);
        return std::wstring(w);
    };
    const std::wstring out = wide(argv[1]);
    int width = 1920, height = 1080;
    std::string tag = "1080p";
    std::wstring background;
    bool detached = false;
    std::string themeName, ownName, overlayName;
    bool full = false; // --full: the F8 menu over the whole screen
    std::wstring fontDir;
    ImVec2 mouse(-FLT_MAX, -FLT_MAX);
    std::vector<ImVec2> clicks;
    {
        wchar_t exe[MAX_PATH] = {};
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        g_repo = exe;
        for (int up = 0; up < 3; up++) g_repo = g_repo.substr(0, g_repo.find_last_of(L"\\/")); // build\Release\x.exe -> repo
    }
    for (int i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "--size") && i + 1 < argc) sscanf_s(argv[++i], "%dx%d", &width, &height);
        else if (!strcmp(argv[i], "--tag") && i + 1 < argc) tag = argv[++i];
        else if (!strcmp(argv[i], "--background") && i + 1 < argc) background = wide(argv[++i]);
        else if (!strcmp(argv[i], "--repo") && i + 1 < argc) g_repo = wide(argv[++i]);
        else if (!strcmp(argv[i], "--detached")) detached = true;
        else if (!strcmp(argv[i], "--theme") && i + 1 < argc) themeName = argv[++i];
        else if (!strcmp(argv[i], "--own") && i + 1 < argc) ownName = argv[++i];
        else if (!strcmp(argv[i], "--overlay") && i + 1 < argc) overlayName = argv[++i];
        else if (!strcmp(argv[i], "--full")) full = true;
        else if (!strcmp(argv[i], "--fonts") && i + 1 < argc) fontDir = wide(argv[++i]);
        else if (!strcmp(argv[i], "--mouse") && i + 1 < argc) sscanf_s(argv[++i], "%f,%f", &mouse.x, &mouse.y);
        else if (!strcmp(argv[i], "--click") && i + 1 < argc) {
            ImVec2 c;
            if (sscanf_s(argv[++i], "%f,%f", &c.x, &c.y) == 2) clicks.push_back(c);
        }
    }
    if (fontDir.empty()) fontDir = g_repo + L"\\..\\..\\horizon-host-theme\\assets\\fonts";
    const bool themedRun = themeName == "stadium" || themeName == "exchange" || themeName == "classic";
    if (background.empty()) background = g_repo + L"\\docs\\images\\realistic-start.jpg";
    CreateDirectoryW(out.c_str(), nullptr);
    // Settings from the defaults, in a folder of its own.
    const std::wstring data = out + L"\\_settings";
    CreateDirectoryW(data.c_str(), nullptr);
    DeleteFileW((data + L"\\settings.ini").c_str());
    log::setDataDir(data);
    log::setFileName(L"tmvs_menupreview.log");

    WNDCLASSW wc{};
    wc.lpfnWndProc = windowProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"TmvsMenuPreview";
    RegisterClassW(&wc);
    HWND window = CreateWindowExW(0, wc.lpszClassName, L"menupreview", WS_POPUP, 0, 0, width, height, nullptr, nullptr, wc.hInstance, nullptr);
    IDirect3D9* d3d = Direct3DCreate9(D3D_SDK_VERSION);
    D3DPRESENT_PARAMETERS pp{};
    pp.Windowed = TRUE;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.hDeviceWindow = window;
    pp.BackBufferWidth = static_cast<UINT>(width);
    pp.BackBufferHeight = static_cast<UINT>(height);
    pp.BackBufferFormat = D3DFMT_X8R8G8B8;
    pp.PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
    if (!d3d || FAILED(d3d->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, window, D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE, &pp,
                                         &g_device))) {
        printf("no Direct3D 9 device\n");
        return 1;
    }

    Config& config = Config::get();
    config.checkUpdates = false;
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
    menu::setupStyle(window);
    ImGui_ImplWin32_Init(window);
    ImGui_ImplDX9_Init(g_device);
    IDirect3DTexture9* backdrop = load(background);
    IDirect3DTexture9* logo = load(g_repo + L"\\packaging\\icons\\icon_a_64.png");

#ifdef TMVS_OVERLAY_PREVIEW
    if (!overlayName.empty()) {
        overlayScene(io, out, width, height, overlayName, backdrop);
        ImGui_ImplDX9_Shutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
        if (backdrop) backdrop->Release();
        g_device->Release();
        d3d->Release();
        DestroyWindow(window);
        return 0;
    }
#endif
    FakeTimings timings;
    FakePacks packs;
    menu::Host host;
    host.depthAvailable = true;
    host.engineHooks = true;
    host.sunKnown = true;
    host.sunDirection[1] = 1.0f;
    host.timings = &timings;
    host.picture = picture;
    host.icon = [logo](int) { return static_cast<ImTextureID>(reinterpret_cast<intptr_t>(logo)); };
    host.autoQualityReduced = [] { return static_cast<const char*>(nullptr); };
    host.mapComments = [](std::string&) { return false; };
    host.setMapComments = [](const std::string&) { return false; };
    host.fNumber = [](float dof) { return 1.4f * powf(16.0f / 1.4f, 1.0f - dof); };
    static bool splitOn = false, splitSwapped = false;
    static float splitPosition = 0.5f;
    static std::string splitPreset;
    host.splitOn = &splitOn;
    host.splitPosition = &splitPosition;
    host.splitSwapped = &splitSwapped;
    host.splitPreset = &splitPreset;
    host.photoHideCar = true;
    host.photoOn = [] {};
    host.supports = [](const Field& f) { return strncmp(f.key, "Vr", 2) != 0 && strcmp(f.key, "ToneCurve") != 0; };
    host.resourcePacks = &packs;
    host.clipsPanel = [] { clips::drawRecording(); };
    host.clipsSaving = [] { clips::drawSaving(); };
    // The Video page's smooth replay panel, switched on, after a copy was made.
    config.videoSmoothReplay = true;
    host.smoothCopyStart = [] {};
    host.smoothCopyBusy = [] { return false; };
    host.smoothCopyStatus = [] { return std::string("OK: A01-Race_driver(00'24''12) (TMVS smooth).Replay.Gbx"); };
    host.smoothCopyTool = [] { return true; };
    host.horizon = true;

    if (themedRun) {
        const float s = menu::scale();
        // Classic: the host's look before its themes, which our pages meet as an older host's (kind None).
        PreviewTheme pt;
        if (themeName == "classic") {
            pt.title = menu::titleFont();
            pt.bg = ImVec4(0.06f, 0.07f, 0.09f, 0.94f);
            pt.card = ImVec4(1.0f, 1.0f, 1.0f, 0.03f);
        } else {
            pt = makeTheme(themeName == "exchange", s, fontDir);
        }
        IDirect3DTexture9* blur = blurred(background);
        host.theme = pt.theme;
        host.theme.blur = static_cast<ImTextureID>(reinterpret_cast<intptr_t>(blur));
        host.uiScale = s;
        ImVec2 at = mouse; // the pointer this frame; button: 1 pressed, 0 released, -1 nothing new
        int button = -1;
        auto themedFrame = [&](float dt, int id) {
            io.DeltaTime = dt;
            ImGui_ImplDX9_NewFrame();
            ImGui_ImplWin32_NewFrame();
            io.DeltaTime = dt;
            io.AddMousePosEvent(at.x, at.y);
            if (button >= 0) io.AddMouseButtonEvent(0, button == 1);
            ImGui::NewFrame();
            if (backdrop) ImGui::GetBackgroundDrawList()->AddImage(static_cast<ImTextureID>(reinterpret_cast<intptr_t>(backdrop)), ImVec2(0, 0), io.DisplaySize);
            // Horizon's menu, as far as a plugin page sees it: its window, a heading, the page's card.
            const float m = 40.0f * s;
            ImGui::SetNextWindowPos(ImVec2(m, m));
            ImGui::SetNextWindowSize(ImVec2(io.DisplaySize.x - m * 2.0f, io.DisplaySize.y - m * 2.0f));
            ImGui::Begin("Horizon (preview)", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
            if (pt.title) ImGui::PushFont(pt.title);
            ImGui::TextUnformatted(themeName == "exchange" ? "TM Vibrant Shaders" : "TM VIBRANT SHADERS");
            if (pt.title) ImGui::PopFont();
            ImGui::TextDisabled("Horizon Host menu stand-in, %s theme", themeName.c_str());
            ImGui::PushStyleColor(ImGuiCol_ChildBg, pt.card);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(20.0f * s, 16.0f * s));
            ImGui::BeginChild("hzcard", ImVec2(0.0f, 0.0f), ImGuiChildFlags_AlwaysUseWindowPadding);
            ImGui::PopStyleVar();
            menu::drawPageForHost(id, host, pt.title);
            ImGui::EndChild();
            ImGui::PopStyleColor();
            ImGui::End();
            ImGui::EndFrame();
            g_device->Clear(0, nullptr, D3DCLEAR_TARGET, D3DCOLOR_XRGB(40, 44, 52), 1.0f, 0);
            if (SUCCEEDED(g_device->BeginScene())) {
                ImGui::Render();
                ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());
                g_device->EndScene();
            }
        };
        struct Shot {
            int id;
            const char* name;
        };
        const Shot shots[] = {{0, "shaders"}, {1, "customize"}, {2, "studio"}, {4, "performance"}, {5, "settings"}};
        int written = 0, n = 0;
        for (const Shot& shot : shots) {
            for (int i = 0; i < 6; i++) themedFrame(i < 5 ? 1.0f / 60.0f : 1.0f, shot.id);
            // --click: a click there (e.g. a section head that opens), then the pointer back where --mouse put it.
            for (const ImVec2& c : clicks) {
                at = c;
                for (int b : {1, 0}) {
                    button = b;
                    themedFrame(1.0f / 60.0f, shot.id);
                }
                button = -1;
            }
            at = mouse;
            for (int i = 0; i < 3; i++) themedFrame(i < 2 ? 1.0f / 60.0f : 1.0f, shot.id);
            ImGuiWindow* scroller = themedScroller();
            const float max = scroller ? scroller->ScrollMax.y : 0.0f;
            const float step = scroller ? std::max(100.0f, scroller->InnerRect.GetHeight() - 60.0f) : 1.0f;
            int part = 0;
            for (float y = 0.0f;; y += step, part++) {
                if (scroller) ImGui::SetScrollY(scroller, std::min(y, max));
                themedFrame(1.0f / 60.0f, shot.id);
                themedFrame(1.0f / 60.0f, shot.id);
                wchar_t name[160];
                if (part == 0) swprintf(name, 160, L"\\%hs_%hs_%02d_%hs.png", tag.c_str(), themeName.c_str(), n, shot.name);
                else swprintf(name, 160, L"\\%hs_%hs_%02d_%hs_%d.png", tag.c_str(), themeName.c_str(), n, shot.name, part);
                if (savePng(out + name, width, height)) written++;
                else printf("could not write %ls\n", name);
                if (!scroller || y >= max || part >= 3) break;
                scroller = themedScroller();
            }
            n++;
        }
        printf("%d pictures in %ls\n", written, out.c_str());
        ImGui_ImplDX9_Shutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
        if (blur) blur->Release();
        for (auto& p : g_pictures)
            if (p.second) p.second->Release();
        if (backdrop) backdrop->Release();
        if (logo) logo->Release();
        g_device->Release();
        d3d->Release();
        DestroyWindow(window);
        return 0;
    }

    // --own stadium|exchange|classic: the F8 menu in its own theme (Settings' Theme), Stadium over the backdrop blurred.
    IDirect3DTexture9* ownBlur = nullptr;
    if (!ownName.empty()) {
        config.menuTheme = ownName == "stadium" ? menu::kThemeStadium : ownName == "exchange" ? menu::kThemeExchange : menu::kThemeClassic;
        host.themeChoice = true;
        host.theme = menu::ownTheme(config.menuTheme, menu::GameColour::Nations);
        ownBlur = blurred(background);
        host.theme.blur = static_cast<ImTextureID>(reinterpret_cast<intptr_t>(ownBlur));
        tag += "_own-" + ownName + (full ? "-full" : "");
        config.menuFull = full;
    }
    auto frame = [&](float dt) {
        io.DeltaTime = dt;
        ImGui_ImplDX9_NewFrame();
        ImGui_ImplWin32_NewFrame();
        io.DeltaTime = dt;
        io.AddMousePosEvent(mouse.x, mouse.y);
        ImGui::NewFrame();
        if (backdrop) ImGui::GetBackgroundDrawList()->AddImage(static_cast<ImTextureID>(reinterpret_cast<intptr_t>(backdrop)), ImVec2(0, 0), io.DisplaySize);
        menu::draw(host);
        ImGui::EndFrame();
        g_device->Clear(0, nullptr, D3DCLEAR_TARGET, D3DCOLOR_XRGB(40, 44, 52), 1.0f, 0);
        if (SUCCEEDED(g_device->BeginScene())) {
            ImGui::Render();
            ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());
            g_device->EndScene();
        }
    };

    // The page ids of src/menu.cpp (enum Page): every page but Misc (needs the game).
    struct Shot {
        int id;
        const char* name;
    };
    const Shot shots[] = {{0, "shaders"}, {1, "customize"}, {2, "studio"},   {3, "maps"},  {4, "performance"}, {7, "video"},
                          {8, "packs"},   {10, "clips"},    {5, "settings"}, {6, "about"}};
    int written = 0, n = 0;
    for (const Shot& shot : shots) {
        config.showOverlay = true;
        config.menuPage = shot.id;
        for (int i = 0; i < 6; i++) frame(i < 5 ? 1.0f / 60.0f : 1.0f); // layout settles; the switches' animations end
        ImGuiWindow* child = pageChild();
        const float max = child ? child->ScrollMax.y : 0.0f;
        const float step = child ? std::max(100.0f, child->InnerRect.GetHeight() - 60.0f) : 1.0f;
        int part = 0;
        for (float y = 0.0f;; y += step, part++) {
            if (child) ImGui::SetScrollY(child, std::min(y, max));
            frame(1.0f / 60.0f);
            frame(1.0f / 60.0f);
            wchar_t name[160];
            if (part == 0) swprintf(name, 160, L"\\%hs_%02d_%hs.png", tag.c_str(), n, shot.name);
            else swprintf(name, 160, L"\\%hs_%02d_%hs_%d.png", tag.c_str(), n, shot.name, part);
            if (savePng(out + name, width, height)) written++;
            else printf("could not write %ls\n", name);
            if (!child || y >= max || part >= 5) break;
            child = pageChild();
        }
        n++;
    }
    if (detached) {
        // Two pages in windows of their own beside the menu.
        config.menuPage = 0;
        config.menuWindows["maps"].detached = true;
        config.menuWindows["clips"].detached = true;
        for (int i = 0; i < 6; i++) frame(i < 5 ? 1.0f / 60.0f : 1.0f);
        wchar_t name[160];
        swprintf(name, 160, L"\\%hs_%02d_detached.png", tag.c_str(), n);
        if (savePng(out + name, width, height)) written++;
    }
    printf("%d pictures in %ls\n", written, out.c_str());
    ImGui_ImplDX9_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    for (auto& p : g_pictures)
        if (p.second) p.second->Release();
    if (backdrop) backdrop->Release();
    if (ownBlur) ownBlur->Release();
    if (logo) logo->Release();
    g_device->Release();
    d3d->Release();
    DestroyWindow(window);
    return 0;
}
