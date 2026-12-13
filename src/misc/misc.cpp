#include "misc/internal.h"
#include "config.h"
#include "engine.h"
#include "inifile.h"
#include "log.h"
#include "menu.h"
#include "modules/hostbridge.h"
#include "modules/modules.h"
#include "photo.h"
#include "photoauto.h"
#include "backends/imgui_impl_dx9.h"
#include <windows.h>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cwchar>

namespace tmshaders {
namespace misc {
namespace {

Settings g_settings;
const wchar_t* const kSection = L"Misc";
// The game's draws go into the minimap's picture whenever a Stadium map is open with the minimap on,
// also while you drive (nothing shows then): the replay of a run you drove has the whole track. The
// picture goes to disk per map, so this costs only on a map's first runs.
bool g_collect = false;
// The minimap on screen this frame: only in the replay editor, on the older games also a replay watched
// (never while you drive, TMX).
bool g_mapOnScreen = false;

// Once a minute while the minimap or the panels are wanted: how many frames asked for them and how many drew
// them (an owner's test: panels that flicker, a minimap that a replay showed but nobody saw), so one log tells.
struct FrameCounts {
    unsigned frames = 0;        // wantsOverlay calls (one a Present that draws our overlay)
    unsigned replay = 0;        // a replay showed (the minimap's rule)
    unsigned mapHidden = 0;     // ... but the minimap was hidden (photo mode, a capture, Horizon's menu)
    unsigned mapNoMap = 0;      // ... but no map was known to the minimap
    unsigned mapOnScreen = 0, mapDrawn = 0;
    unsigned splitsWanted = 0, splitsDrawn = 0, sessionDrawn = 0;
    unsigned overlayDrawn = 0;  // drawOverlay calls
    unsigned rendered = 0, retargeted = 0, openScene = 0, notRendered = 0; // noteRender
};
FrameCounts g_counts;
DWORD g_countsSince = 0;

void logCounts() {
    const DWORD now = GetTickCount();
    if (!g_countsSince) g_countsSince = now;
    if (now - g_countsSince < 60000) return;
    const FrameCounts& c = g_counts;
    if (c.replay || c.splitsWanted || c.mapOnScreen) {
        TMVS_LOG("misc: frames, the last %.0f s: %u presents with our overlay asked, %u drew it; minimap: a replay showed in %u (hidden by photo "
                 "mode, a capture or Horizon's menu in %u, no map in %u), on screen in %u, drawn in %u; split panel wanted in %u, drawn in %u, "
                 "session panel drawn in %u (the split panel at %s px); our windows reached the screen in %u frames (%u of them with the back "
                 "buffer bound by us: the game had left another target bound, %u into a scene already open), not in %u",
                 (now - g_countsSince) / 1000.0, c.frames, c.overlayDrawn, c.replay, c.mapHidden, c.mapNoMap, c.mapOnScreen, c.mapDrawn, c.splitsWanted,
                 c.splitsDrawn, c.sessionDrawn, splits::describePanel().c_str(), c.rendered + c.retargeted + c.openScene, c.retargeted, c.openScene,
                 c.notRendered);
    }
    const std::string panels = splits::takePanelChanges();
    if (!panels.empty()) TMVS_LOG("%s", panels.c_str());
    g_counts = FrameCounts();
    g_countsSince = now;
}

float iniFloat(const wchar_t* ini, const wchar_t* key, float fallback, float lo, float hi) {
    wchar_t text[32] = {};
    if (!GetPrivateProfileStringW(kSection, key, L"", text, 32, ini)) return fallback;
    return std::clamp(static_cast<float>(_wtof(text)), lo, hi);
}

int iniInt(const wchar_t* ini, const wchar_t* key, int fallback, int lo, int hi) {
    return std::clamp(static_cast<int>(GetPrivateProfileIntW(kSection, key, fallback, ini)), lo, hi);
}

void setFloat(IniFile& ini, const wchar_t* key, float value) {
    wchar_t text[32];
    swprintf(text, 32, L"%.4g", value);
    ini.set(kSection, key, text);
}

void setInt(IniFile& ini, const wchar_t* key, int value) {
    wchar_t text[16];
    swprintf(text, 16, L"%d", value);
    ini.set(kSection, key, text);
}

// The height of a window that follows its content (WindowPlace::autoHeight).
void contentHeightOnly(ImGuiSizeCallbackData* data) {
    const WindowPlace* place = static_cast<const WindowPlace*>(data->UserData);
    if (place->contentHeight > 0.0f) data->DesiredSize.y = place->contentHeight;
}

bool apart(ImVec2 a, ImVec2 b) {
    return fabsf(a.x - b.x) > 0.5f || fabsf(a.y - b.y) > 0.5f;
}

} // namespace

Settings& settings() {
    return g_settings;
}

void settingsChanged() {
    Config::get().markDirty();
}

float screenScale() {
    // The game window's client area against 2560 x 1440: by its height, or by its width when it is
    // narrower than 16:9 (a 4:3 or a tall window), so nothing grows past the window's edges.
    const ImVec2 size = ImGui::GetIO().DisplaySize;
    if (size.x < 100.0f || size.y < 100.0f) return 1.0f;
    return std::min(size.y / 1440.0f, size.x / 2560.0f);
}

float textScale() {
    // The menu's font is 17 px at 1080p and grows with the screen (22.7 px at 1440p).
    const float font = ImGui::GetFont() ? ImGui::GetFont()->FontSize : 0.0f;
    return font > 1.0f ? std::clamp(screenScale() * 17.0f * 1440.0f / 1080.0f / font, 0.4f, 2.0f) : 1.0f;
}

OverlayLook overlayLook() {
    OverlayLook look;
    // The F8 menu's theme; inside Horizon the host's (Classic while it can't tell: an older host, as its pages do).
    int choice = Config::get().menuTheme;
    if (modules::hosted()) {
        const int host = hostbridge::hostThemeChoice();
        choice = host >= 0 ? host : menu::kThemeClassic;
    }
    const menu::Theme t = menu::ownTheme(choice, menu::gameColourOf(engine::gameName()));
    look.kind = t.kind;
    if (!look.themed()) return look;
    const float k = screenScale();
    look.text = t.text, look.muted = t.muted, look.accent = t.accent;
    look.ahead = ImVec4(0x7a / 255.0f, 0xb8 / 255.0f, 1.0f, 1.0f); // Horizon's split colours (WR Hunter): blue faster, red slower
    look.body = t.fontBody ? t.fontBody : ImGui::GetFont();
    look.label = t.fontLabel ? t.fontLabel : look.body;
    look.title = t.fontDisplay ? t.fontDisplay : look.label;
    if (t.kind == menu::Theme::Stadium) {
        // The strip of Horizon's WR Hunter in TrackMania 2020's style: dark, see-through and square, the delta in a tab
        // leaning right on a light band.
        look.behind = ImVec4(1.0f, 0x7a / 255.0f, 0x6b / 255.0f, 1.0f);
        look.line = ImVec4(1.0f, 1.0f, 1.0f, 0.10f);
        look.bg = ImVec4(10.0f / 255.0f, 13.0f / 255.0f, 16.0f / 255.0f, 1.0f); // near-black, as WR Hunter's panel
        look.bgAlpha = 0.93f;
        look.band = ImVec4(0.0f, 0.0f, 0.0f, 0.40f);
        look.field = ImVec4(1.0f, 1.0f, 1.0f, 0.07f);
        look.headerBand = ImVec4(27.0f / 255.0f, 36.0f / 255.0f, 39.0f / 255.0f, 1.0f);
        look.skew = 0.2493f;
        look.mono = t.fontMono ? t.fontMono : look.body;
    } else {
        // Exchange: flat grey, rounded a little, the game's colour as a line along the top.
        look.behind = ImVec4(1.0f, 0x8a / 255.0f, 0x7a / 255.0f, 1.0f);
        look.line = ImVec4(1.0f, 1.0f, 1.0f, 0.12f);
        look.bg = ImVec4(0x30 / 255.0f, 0x30 / 255.0f, 0x30 / 255.0f, 1.0f);
        look.bgAlpha = 0.88f;
        look.band = ImVec4(0.0f, 0.0f, 0.0f, 0.30f);
        look.field = ImVec4(0.0f, 0.0f, 0.0f, 0.35f);
        look.radius = 6.0f * k;
        look.radiusWidget = 4.0f * k;
        look.border = 1.0f;
    }
    return look;
}

PanelStyle::PanelStyle(float opacity) {
    const OverlayLook look = overlayLook();
    if (look.themed()) {
        const float k = screenScale();
        // The theme's own numbers, not the ImGui style's (that one is whatever the menu last set): compact, like the strips.
        if (look.body) {
            ImGui::PushFont(look.body);
            font = true;
        }
        vars = 0;
        const auto pair = [&](ImGuiStyleVar id, float x, float y) {
            ImGui::PushStyleVar(id, ImVec2(x * k, y * k));
            vars++;
        };
        const auto one = [&](ImGuiStyleVar id, float v) {
            ImGui::PushStyleVar(id, v);
            vars++;
        };
        pair(ImGuiStyleVar_WindowPadding, 11.0f, 10.0f);
        pair(ImGuiStyleVar_ItemSpacing, 8.0f, 5.0f);
        pair(ImGuiStyleVar_CellPadding, look.stadium() ? 4.0f : 5.0f, 3.0f);
        pair(ImGuiStyleVar_FramePadding, 6.0f, 3.0f);
        one(ImGuiStyleVar_WindowRounding, look.radius);
        one(ImGuiStyleVar_ChildRounding, look.radiusWidget);
        one(ImGuiStyleVar_FrameRounding, look.radiusWidget);
        one(ImGuiStyleVar_WindowBorderSize, look.border);
        one(ImGuiStyleVar_ChildBorderSize, 0.0f);
        one(ImGuiStyleVar_FrameBorderSize, 0.0f);
        const auto colour = [&](ImGuiCol id, const ImVec4& c) {
            ImGui::PushStyleColor(id, c);
            colours++;
        };
        colour(ImGuiCol_Text, look.text);
        colour(ImGuiCol_TextDisabled, look.muted);
        colour(ImGuiCol_WindowBg, look.bg);
        colour(ImGuiCol_Border, look.line);
        colour(ImGuiCol_ChildBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
        const auto faded = [&](ImVec4 c) {
            c.w *= opacity;
            return c;
        };
        colour(ImGuiCol_FrameBg, faded(look.field));
        colour(ImGuiCol_PlotLines, ImVec4(look.accent.x, look.accent.y, look.accent.z, 0.9f));
        colour(ImGuiCol_PlotLinesHovered, look.accent);
        colour(ImGuiCol_TableHeaderBg, faded(look.headerBand));
        return;
    }
    const ImGuiStyle& style = ImGui::GetStyle();
    const float r = textScale();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(style.WindowPadding.x * r, style.WindowPadding.y * r));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(style.ItemSpacing.x * r, style.ItemSpacing.y * r));
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(style.CellPadding.x * r, style.CellPadding.y * r));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(style.FramePadding.x * r, style.FramePadding.y * r));
}

PanelStyle::~PanelStyle() {
    if (colours) ImGui::PopStyleColor(colours);
    ImGui::PopStyleVar(vars);
    if (font) ImGui::PopFont();
}

void WindowPlace::before(const Frame& frame, ImVec2 pos, ImVec2 size) {
    autoHeight = size.y <= 0.0f;
    // Kept on the screen (another resolution, a window dragged away).
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    pos.x = std::clamp(pos.x, 0.0f, std::max(0.0f, display.x - 40.0f));
    pos.y = std::clamp(pos.y, 0.0f, std::max(0.0f, display.y - 40.0f));
    // Placed from the settings: with the menu closed, when it opens, and when they changed (the
    // page's size slider): the window's own size never overrides a setting the slider just made.
    const bool changed = apart(pos, applied) || fabsf(size.x - appliedSize.x) > 0.5f || (!autoHeight && fabsf(size.y - appliedSize.y) > 0.5f);
    if (!frame.menuOpen || !wasOpen || changed) {
        ImGui::SetNextWindowPos(pos, ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2(size.x, autoHeight ? std::max(contentHeight, 1.0f) : size.y), ImGuiCond_Always);
        applied = pos;
        appliedSize = size;
    }
    if (autoHeight) ImGui::SetNextWindowSizeConstraints(ImVec2(80.0f, 0.0f), ImVec2(FLT_MAX, FLT_MAX), contentHeightOnly, this);
    else if (lockHeight) ImGui::SetNextWindowSizeConstraints(ImVec2(80.0f, size.y), ImVec2(FLT_MAX, size.y));
    wasOpen = frame.menuOpen;
}

bool WindowPlace::after(const Frame& frame, ImVec2& pos, ImVec2& size) {
    if (!frame.menuOpen) {
        dragging = false;
        heldPos = ImVec2(-1.0f, -1.0f);
        return false;
    }
    // A change is the player's only when the mouse was pressed on this window (its strip, its grip): a size
    // ImGui rounded or a height that followed the content is never written to the settings (my ESWC test
    // 2026-12-09: settings.ini written again and again, the panel flickering).
    if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        // Pressed on it, or it moves or changes width while the mouse is held (an edge grabbed just outside it).
        const ImVec2 nowPos = ImGui::GetWindowPos(), nowSize = ImGui::GetWindowSize();
        if ((ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
             ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)) ||
            (heldPos.x >= 0.0f && (apart(nowPos, heldPos) || fabsf(nowSize.x - heldSize.x) > 0.5f)))
            dragging = true;
        heldPos = nowPos, heldSize = nowSize;
        return false;
    }
    heldPos = ImVec2(-1.0f, -1.0f);
    const bool player = dragging;
    dragging = false;
    pos = ImGui::GetWindowPos();
    size = ImGui::GetWindowSize();
    const bool resized = fabsf(size.x - appliedSize.x) > 0.5f || (!autoHeight && fabsf(size.y - appliedSize.y) > 0.5f);
    if (!apart(pos, applied) && !resized) return false;
    if (!player) return false; // the settings' place is set again next frame (before: it differs from what ImGui has)
    applied = pos;
    appliedSize = ImVec2(size.x, autoHeight ? appliedSize.y : size.y);
    return true;
}

float steadyHeight(float shown, float measured, int& shrinkFrames, int frames) {
    if (shown <= 0.0f || measured > shown + 0.5f) {
        shrinkFrames = 0;
        return measured;
    }
    if (measured < shown - 0.5f) {
        if (++shrinkFrames >= frames) {
            shrinkFrames = 0;
            return measured;
        }
        return shown;
    }
    shrinkFrames = 0;
    return shown;
}

void WindowPlace::end() {
    if (autoHeight) {
        const float measured = ImGui::GetCursorPosY() - ImGui::GetStyle().ItemSpacing.y + ImGui::GetStyle().WindowPadding.y;
        contentHeight = steadyHeight(contentHeight, measured, shrinkFrames, 30);
    }
}

int windowFlags(const Frame& frame, bool resizable) {
    int flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoCollapse |
                ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;
    if (!frame.menuOpen) flags |= ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize;
    else if (!resizable) flags |= ImGuiWindowFlags_NoResize;
    return flags;
}

float windowChrome(const Frame& frame, const char* title, bool resizable) {
    ImGui::SetWindowFontScale(textScale());
    const OverlayLook look = overlayLook();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImVec2 wp = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize();
    // Exchange: the game's colour as a line along the top (also with the menu closed; the strip covers it when open).
    if (look.kind == menu::Theme::Exchange) {
        const float thick = std::max(1.0f, floorf(2.0f * screenScale() + 0.5f));
        draw->AddRectFilled(wp, ImVec2(wp.x + ws.x, wp.y + thick), ImGui::GetColorU32(look.accent), ImGui::GetStyle().WindowRounding, ImDrawFlags_RoundCornersTop);
    }
    if (!frame.menuOpen) return 0.0f;
    // Sizes from the text's height, so the strip keeps its proportions on every screen.
    const float t = ImGui::GetTextLineHeight(), h = t * 1.25f, w = std::max(1.0f, t * 0.08f);
    // Themed: the accent as a see-through strip, the theme's text colour and label font; Classic: orange as always.
    const ImU32 strip = look.themed() ? ImGui::GetColorU32(ImVec4(look.accent.x, look.accent.y, look.accent.z, 0.30f)) : IM_COL32(255, 160, 60, 70);
    const ImU32 line = look.themed() ? ImGui::GetColorU32(look.text) : IM_COL32(255, 210, 160, 230);
    draw->AddRectFilled(wp, ImVec2(wp.x + ws.x, wp.y + h), strip, ImGui::GetStyle().WindowRounding, ImDrawFlags_RoundCornersTop);
    // The move symbol: a cross with four arrow heads.
    const float c = h * 0.5f, r = h * 0.32f, a = h * 0.12f;
    const ImVec2 m(wp.x + t * 0.35f + r, wp.y + c);
    draw->AddLine(ImVec2(m.x - r, m.y), ImVec2(m.x + r, m.y), line, w);
    draw->AddLine(ImVec2(m.x, m.y - r), ImVec2(m.x, m.y + r), line, w);
    draw->AddTriangleFilled(ImVec2(m.x - r - a, m.y), ImVec2(m.x - r + a, m.y - a), ImVec2(m.x - r + a, m.y + a), line);
    draw->AddTriangleFilled(ImVec2(m.x + r + a, m.y), ImVec2(m.x + r - a, m.y - a), ImVec2(m.x + r - a, m.y + a), line);
    draw->AddTriangleFilled(ImVec2(m.x, m.y - r - a), ImVec2(m.x - a, m.y - r + a), ImVec2(m.x + a, m.y - r + a), line);
    draw->AddTriangleFilled(ImVec2(m.x, m.y + r + a), ImVec2(m.x - a, m.y + r - a), ImVec2(m.x + a, m.y + r - a), line);
    if (look.themed()) draw->AddText(look.label, t, ImVec2(m.x + r + t * 0.45f, wp.y + (h - t) * 0.5f), line, title);
    else draw->AddText(ImVec2(m.x + r + t * 0.45f, wp.y + (h - t) * 0.5f), line, title);
    if (resizable) {
        // The grip: three diagonal lines in the lower right corner.
        const ImVec2 e(wp.x + ws.x - t * 0.18f, wp.y + ws.y - t * 0.18f);
        for (int k = 1; k <= 3; k++) {
            const float d = k * t * 0.24f;
            draw->AddLine(ImVec2(e.x - d, e.y), ImVec2(e.x, e.y - d), line, w);
        }
    }
    ImGui::Dummy(ImVec2(0.0f, h - ImGui::GetStyle().WindowPadding.y));
    return h;
}

std::wstring dataFolder(const wchar_t* sub) {
    const std::wstring folder = log::dataDir() + L"\\" + sub;
    CreateDirectoryW(folder.c_str(), nullptr);
    return folder;
}

std::string utf8(const std::wstring& text) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    std::string out(n > 0 ? n : 0, '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), &out[0], n, nullptr, nullptr);
    return out;
}

std::wstring wide(const std::string& text) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring out(n > 0 ? n : 0, L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), &out[0], n);
    return out;
}

void boot() {
    const std::wstring path = log::dataDir() + L"\\settings.ini";
    const wchar_t* ini = path.c_str();
    Settings& s = g_settings;
    s.minimap = iniInt(ini, L"Minimap", 0, 0, 1) != 0;
    s.mapSize = iniFloat(ini, L"MinimapSize", 260.0f, 120.0f, 800.0f);
    s.mapOpacity = iniFloat(ini, L"MinimapOpacity", 0.85f, 0.2f, 1.0f);
    s.mapAutoZoom = iniInt(ini, L"MinimapAutoZoom", 1, 0, 1) != 0;
    s.mapZoom = iniFloat(ini, L"MinimapZoom", 1.0f, 0.5f, 2.0f);
    s.mapRotate = iniInt(ini, L"MinimapRotate", 1, 0, 1) != 0;
    s.mapTextured = iniInt(ini, L"MinimapTextured", 1, 0, 1) != 0;
    s.mapAttached = iniInt(ini, L"MinimapAttached", 1, 0, 1) != 0;
    s.mapX = iniFloat(ini, L"MinimapX", -1.0f, -1.0f, 16384.0f);
    s.mapY = iniFloat(ini, L"MinimapY", -1.0f, -1.0f, 16384.0f);
    s.splits = iniInt(ini, L"SplitTimes", 0, 0, 1) != 0;
    s.splitAttached = iniInt(ini, L"SplitTimesAttached", 1, 0, 1) != 0;
    s.splitX = iniFloat(ini, L"SplitTimesX", -1.0f, -1.0f, 16384.0f);
    s.splitY = iniFloat(ini, L"SplitTimesY", -1.0f, -1.0f, 16384.0f);
    s.splitWidth = iniFloat(ini, L"SplitTimesWidth", 260.0f, 160.0f, 800.0f);
    s.splitOpacity = iniFloat(ini, L"SplitTimesOpacity", 1.0f, 0.2f, 1.0f);
    s.splitCompare = iniInt(ini, L"SplitCompare", kCompareBest, 0, 3);
    s.splitBar = iniInt(ini, L"SplitBar", 1, 0, 1) != 0;
    s.session = iniInt(ini, L"SessionPanel", 1, 0, 1) != 0;
    s.sessionAttached = iniInt(ini, L"SessionAttached", 1, 0, 1) != 0;
    s.sessionX = iniFloat(ini, L"SessionX", -1.0f, -1.0f, 16384.0f);
    s.sessionY = iniFloat(ini, L"SessionY", -1.0f, -1.0f, 16384.0f);
    s.finishEffect = iniInt(ini, L"FinishEffect", 0, 0, 2);
    Config::get().saveExtra = &save;
    if (s.minimap && s.mapTextured) topview::precompile();
    TMVS_LOG("misc: minimap %s, split times %s (compare with %d), finish effect %d", s.minimap ? "on" : "off", s.splits ? "on" : "off",
             s.splitCompare, s.finishEffect);
}

void save(IniFile& ini) {
    const Settings& s = g_settings;
    setInt(ini, L"Minimap", s.minimap ? 1 : 0);
    setFloat(ini, L"MinimapSize", s.mapSize);
    setFloat(ini, L"MinimapOpacity", s.mapOpacity);
    setInt(ini, L"MinimapAutoZoom", s.mapAutoZoom ? 1 : 0);
    setFloat(ini, L"MinimapZoom", s.mapZoom);
    setInt(ini, L"MinimapRotate", s.mapRotate ? 1 : 0);
    setInt(ini, L"MinimapTextured", s.mapTextured ? 1 : 0);
    setInt(ini, L"MinimapAttached", s.mapAttached ? 1 : 0);
    setFloat(ini, L"MinimapX", s.mapX);
    setFloat(ini, L"MinimapY", s.mapY);
    setInt(ini, L"SplitTimes", s.splits ? 1 : 0);
    setInt(ini, L"SplitTimesAttached", s.splitAttached ? 1 : 0);
    setFloat(ini, L"SplitTimesX", s.splitX);
    setFloat(ini, L"SplitTimesY", s.splitY);
    setFloat(ini, L"SplitTimesWidth", s.splitWidth);
    setFloat(ini, L"SplitTimesOpacity", s.splitOpacity);
    setInt(ini, L"SplitCompare", s.splitCompare);
    setInt(ini, L"SplitBar", s.splitBar ? 1 : 0);
    setInt(ini, L"SessionPanel", s.session ? 1 : 0);
    setInt(ini, L"SessionAttached", s.sessionAttached ? 1 : 0);
    setFloat(ini, L"SessionX", s.sessionX);
    setFloat(ini, L"SessionY", s.sessionY);
    setInt(ini, L"FinishEffect", s.finishEffect);
}

void drawPage() {
    Settings& s = g_settings;
    bool changed = false;
    // Every game of this build has the minimap (TMX allows it only in replays and the video export); Real
    // look where the game's block meshes can be read (Forever, Nations ESWC, Sunrise and Original).
    ImGui::TextWrapped("Only the track's shape and your times: no checkpoint positions, no ghost paths. Drag and resize the windows while this menu is open.");
    ImGui::Spacing();

    ImGui::SeparatorText("Minimap");
    changed |= ImGui::Checkbox("Minimap", &s.minimap);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("In replays and exported videos, never while you drive.");
    if (s.minimap) {
        changed |= ImGui::SliderFloat("Size", &s.mapSize, 120.0f, 800.0f, "%.0f px");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("At 1440p; smaller screens scale it down.");
        changed |= ImGui::SliderFloat("Opacity", &s.mapOpacity, 0.2f, 1.0f, "%.2f");
        if (ImGui::Checkbox("Top right##minimap", &s.mapAttached)) {
            s.mapX = s.mapY = -1.0f; // unticked: it stays where it is
            changed = true;
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Off: where you drag it. Videos keep it top right.");
        if (blockmesh::available()) {
            changed |= ImGui::Checkbox("Real look", &s.mapTextured);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("The blocks as the game draws them, seen from above. Off: plain squares.");
        }
        changed |= ImGui::Checkbox("Auto zoom", &s.mapAutoZoom);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Follows the car: closer when slow, wider when fast. Off: the whole map.");
        if (s.mapAutoZoom) {
            changed |= ImGui::SliderFloat("Zoom", &s.mapZoom, 0.5f, 2.0f, "%.2fx");
            changed |= ImGui::Checkbox("Rotate with car", &s.mapRotate);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("The car points up. Off: north up.");
        }
        mapview::drawPageInfo();
    }

    ImGui::SeparatorText("Split times");
    changed |= ImGui::Checkbox("Split times", &s.splits);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Your time at each checkpoint against a reference, and each sector after the finish.");
    if (s.splits) {
        changed |= ImGui::SliderFloat("Width", &s.splitWidth, 160.0f, 800.0f, "%.0f px");
        changed |= ImGui::SliderFloat("Opacity##splits", &s.splitOpacity, 0.2f, 1.0f, "%.2f");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("The background of the split times and the Session panel.");
        changed |= ImGui::Checkbox("Sector clock", &s.splitBar);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Time in the current sector against the reference's sector time.");
        if (ImGui::Checkbox("Top right", &s.splitAttached)) {
            s.splitX = s.splitY = -1.0f; // unticked: it stays where it is
            changed = true;
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Off: where you drag it.");
        changed |= ImGui::Checkbox("Session panel", &s.session);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Attempts, best, median and last times, theoretical best, sector speeds.");
        if (s.session) {
            if (ImGui::Checkbox("Attach to split times", &s.sessionAttached)) {
                s.sessionX = s.sessionY = -1.0f;
                changed = true;
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Sits under the split times and moves with them.");
        }
        if (ImGui::Button("Reset position##splits")) {
            s.splitAttached = s.sessionAttached = true;
            s.splitX = s.splitY = s.sessionX = s.sessionY = -1.0f;
            changed = true;
        }
        splits::drawPage();
    }

    ImGui::SeparatorText("Finish effects");
    static const char* const kEffects[] = {"Off", "Subtle", "Big"};
    changed |= ImGui::Combo("Finish effect", &s.finishEffect, kEffects, 3);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Confetti at the finish, fireworks for a new best. Never in photos or videos.");
    if (s.finishEffect > 0) {
        ImGui::SameLine();
        if (ImGui::Button("Test")) confetti::start(s.finishEffect == 2, true);
    }
    if (changed) settingsChanged();
}

void sceneDraw(IDirect3DDevice9* device, D3DPRIMITIVETYPE type, INT base, UINT minIndex, UINT vertices, UINT start, UINT count,
               const float view[16], const float projection[16]) {
    // The older games: Sunrise's and Original's camera draws fill in what their blocks don't give (my Original test
    // 2026-12-09: 1051 of 1070 blocks without a mesh found); ESWC's blocks give theirs, its camera isn't used.
    if (g_collect && !(engine::legacy() && engine::eswc()) && blockmesh::firstPassDone())
        topview::onDraw(device, type, base, minIndex, vertices, start, count, view, projection);
}

void releaseDevice() {
    topview::releaseDevice();
}

// Forever: a replay shows. The replay editor; or a replay watched from the menu (my test 2026-12-09: no minimap
// there, unlike the older games): a map open with no race for 2 s and no editor, never after an online race
// until something says offline for sure (photoauto.h's gate, the one auto photo mode uses). A race, also the
// end-of-race replay and a server's spectator mode, is never one.
bool foreverReplayShown() {
    static photo::AutoGate s_gate;
    const engine::RaceKind race = engine::raceKind();
    photo::RaceKind kind = photo::RaceKind::Unknown;
    switch (race) {
    case engine::RaceKind::None: kind = photo::RaceKind::None; break;
    case engine::RaceKind::Solo: kind = photo::RaceKind::Solo; break;
    case engine::RaceKind::Net: kind = photo::RaceKind::Net; break;
    case engine::RaceKind::Other: kind = photo::RaceKind::Other; break;
    default: break;
    }
    const bool replayEditor = engine::replayEditorOpen();
    const bool offline = s_gate.update(GetTickCount(), engine::mapOpen(), replayEditor, kind);
    if (replayEditor) return true;
    const bool watched = offline && race == engine::RaceKind::None && !engine::editorOpen();
    static int s_last = -1, s_lines = 0;
    if (static_cast<int>(watched) != s_last && s_lines < 20) {
        s_last = watched;
        s_lines++;
        TMVS_LOG("misc: minimap: %s", watched ? "a replay watched (a map, no race for 2 s, no editor, offline)" : "no replay watched");
    }
    return watched;
}

bool wantsOverlay(const Frame& frame) {
    // Not tied to an open map: Shoot video closes and loads the map again, the picture stays.
    topview::setWanted(g_settings.minimap && g_settings.mapTextured && blockmesh::available());
    engine::legacyDrawHooks(g_settings.minimap && g_settings.mapTextured);
    g_collect = mapview::wanted();
    if (g_collect) mapview::prepare(frame.device);
    // The older games: a replay shows (their replay editor, ESWC's replay viewer) and no race's car is
    // driven (engine::legacyReplayShown, misc/minimapblocks.h legacyShown).
    // The replay rule asked every frame (also while hidden), so its log follows what the game shows.
    // Forever's gate follows every frame, the minimap on or off, so a switch on mid-session knows an online race before.
    const bool foreverShown = !engine::legacy() && foreverReplayShown();
    const bool replay = g_settings.minimap && (engine::legacy() ? engine::legacyReplayShown() : foreverShown);
    g_mapOnScreen = g_collect && !frame.hide && replay;
    logCounts();
    g_counts.frames++;
    if (replay) {
        g_counts.replay++;
        if (frame.hide) g_counts.mapHidden++;
        if (!g_collect) g_counts.mapNoMap++;
        // A replay shows but the minimap doesn't: why, on each change (at most 20 lines).
        static int s_why = -1, s_lines = 0;
        const int why = g_mapOnScreen ? 0 : !g_collect ? 1 : 2;
        if (why != s_why && s_lines < 20) {
            s_why = why;
            s_lines++;
            static const char* const kWhy[] = {"on screen", "no map known to the minimap: not on screen",
                                               "hidden (photo mode, a capture, the F12 screenshot or Horizon's menu)"};
            TMVS_LOG("misc: minimap: a replay shows: %s", kWhy[why]);
        }
    }
    if (g_mapOnScreen) g_counts.mapOnScreen++;
    // The race is followed also while nothing shows (the finish of a run, your best), but only for
    // the split times and the finish effect.
    if (g_settings.splits || g_settings.finishEffect > 0) splits::update();
    splits::noteWanted();
    int time = 0;
    bool best = false;
    // A finish while hidden (photo mode, a screenshot) has no effect later.
    if (splits::takeFinish(time, best) && g_settings.finishEffect > 0 && !frame.hide) confetti::start(g_settings.finishEffect == 2, best);
    if (frame.hide) return false;
    if (splits::wanted()) g_counts.splitsWanted++;
    return g_mapOnScreen || splits::wanted() || confetti::active();
}

void noteRender(Render how) {
    switch (how) {
    case Render::Drawn: g_counts.rendered++; break;
    case Render::Retargeted: g_counts.retargeted++; break;
    case Render::OpenScene: g_counts.openScene++; break;
    case Render::NotDrawn: g_counts.notRendered++; break;
    }
}

void drawOverlay(const Frame& frame) {
    if (frame.hide) return;
    g_counts.overlayDrawn++;
    if (g_mapOnScreen) {
        g_counts.mapDrawn++;
        // At the top right of the editor's 3D view (between its panels), else of the whole screen; with the
        // menu open it can be dragged away (the owner's wish 2026-12-09, as the split panel).
        const ImVec2 display = ImGui::GetIO().DisplaySize;
        RECT view{};
        const bool part = photo::viewArea(static_cast<UINT>(display.x), static_cast<UINT>(display.y), view);
        mapview::draw(frame, part ? ImVec2(static_cast<float>(view.left), static_cast<float>(view.top)) : ImVec2(0.0f, 0.0f),
                      part ? ImVec2(static_cast<float>(view.right), static_cast<float>(view.bottom)) : display, true);
    }
    if (splits::wanted()) {
        g_counts.splitsDrawn++;
        if (splits::draw(frame)) g_counts.sessionDrawn++;
    }
    confetti::draw(frame);
}

void drawIntoVideo(IDirect3DDevice9* device, IDirect3DSurface9* target, UINT width, UINT height, const float crop[4], float seconds) {
    if (!g_settings.minimap || !mapview::wanted() || !device || !target || width < 100 || height < 100) return;
    // An ImGui context of its own at the video's size: the screen's (the menu, the panels) has its
    // frame at Present and the window's size. It shares the screen's fonts and borrows its DirectX 9
    // drawing (the same device and font texture), only for this call.
    ImGuiContext* screen = ImGui::GetCurrentContext();
    if (!screen) return;
    ImGuiIO& screenIo = ImGui::GetIO();
    if (!screenIo.BackendRendererUserData || !screenIo.Fonts->IsBuilt()) return;
    static ImGuiContext* s_video = nullptr;
    if (!s_video) {
        s_video = ImGui::CreateContext(screenIo.Fonts);
        TMVS_LOG("misc: minimap drawn into the video's frames (%ux%u)", width, height);
        ImGui::SetCurrentContext(screen);
    }
    const ImGuiStyle style = ImGui::GetStyle();
    void* const renderer = screenIo.BackendRendererUserData;
    const ImGuiBackendFlags flags = screenIo.BackendFlags & ImGuiBackendFlags_RendererHasVtxOffset;
    ImFont* const font = screenIo.FontDefault;
    const float fontScale = screenIo.FontGlobalScale;
    ImGui::SetCurrentContext(s_video);
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.BackendRendererUserData = renderer;
    io.BackendFlags = flags;
    io.FontDefault = font;
    io.FontGlobalScale = fontScale;
    io.DisplaySize = ImVec2(static_cast<float>(width), static_cast<float>(height));
    io.DeltaTime = seconds > 0.0f ? seconds : 1.0f / 60.0f;
    ImGui::GetStyle() = style;
    ImGui::NewFrame();
    Frame frame;
    frame.device = device;
    mapview::draw(frame, ImVec2(crop[0] * width, crop[1] * height), ImVec2((crop[0] + crop[2]) * width, (crop[1] + crop[3]) * height), false);
    ImGui::Render();
    // Every 5 s of video: what it shows (I can't see the export; F12 doesn't work while it runs).
    static unsigned s_frames = 0;
    if (s_frames++ % static_cast<unsigned>(std::max(1.0f, 5.0f / io.DeltaTime)) == 0) TMVS_LOG("misc: minimap in the video: %s", mapview::describe().c_str());
    IDirect3DSurface9 *savedTarget = nullptr, *savedDepth = nullptr;
    device->GetRenderTarget(0, &savedTarget);
    device->GetDepthStencilSurface(&savedDepth);
    // Here, inside the game's frame, the device holds the pipeline's and the game's states, which
    // ImGui's DirectX 9 drawing doesn't all set (it expects a plain device at Present): a texture
    // coordinate transform or index, a second texture stage, a colour write mask or instancing left
    // on drew the minimap as a stretched texture without its window and arrow (my export test). All
    // of them plain for the drawing, and everything given back after it.
    IDirect3DStateBlock9* saved = nullptr;
    if (FAILED(device->CreateStateBlock(D3DSBT_ALL, &saved))) saved = nullptr;
    IDirect3DSurface9* savedMore[3] = {};
    for (DWORD i = 1; i < 4; i++) device->GetRenderTarget(i, &savedMore[i - 1]);
    device->SetRenderTarget(0, target);
    for (DWORD i = 1; i < 4; i++) device->SetRenderTarget(i, nullptr);
    device->SetDepthStencilSurface(nullptr); // the game's may be smaller than the video's frame
    for (DWORD stage = 0; stage < 8; stage++) {
        device->SetTextureStageState(stage, D3DTSS_TEXCOORDINDEX, stage);
        device->SetTextureStageState(stage, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
        if (stage > 0) {
            device->SetTexture(stage, nullptr);
            device->SetTextureStageState(stage, D3DTSS_COLOROP, D3DTOP_DISABLE);
            device->SetTextureStageState(stage, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
        }
    }
    device->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    device->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    device->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    device->SetSamplerState(0, D3DSAMP_MIPMAPLODBIAS, 0);
    device->SetSamplerState(0, D3DSAMP_MAXMIPLEVEL, 0);
    // The frame holds the encoded colours (as the screen's back buffer): no sRGB conversion either way.
    device->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, FALSE);
    device->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
    device->SetRenderState(D3DRS_COLORWRITEENABLE, 0xF);
    device->SetRenderState(D3DRS_WRAP0, 0);
    device->SetRenderState(D3DRS_CLIPPLANEENABLE, 0);
    device->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    device->SetRenderState(D3DRS_POINTSPRITEENABLE, FALSE);
    device->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
    device->SetRenderState(D3DRS_ANTIALIASEDLINEENABLE, FALSE);
    device->SetRenderState(D3DRS_MULTISAMPLEANTIALIAS, FALSE);
    device->SetRenderState(D3DRS_FOGENABLE, FALSE);
    device->SetRenderState(D3DRS_VERTEXBLEND, D3DVBF_DISABLE);
    device->SetRenderState(D3DRS_INDEXEDVERTEXBLENDENABLE, FALSE);
    device->SetStreamSourceFreq(0, 1);
    device->SetStreamSourceFreq(1, 1);
    ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());
    if (saved) {
        saved->Apply();
        saved->Release();
    }
    device->SetRenderTarget(0, savedTarget);
    for (DWORD i = 1; i < 4; i++) {
        device->SetRenderTarget(i, savedMore[i - 1]);
        if (savedMore[i - 1]) savedMore[i - 1]->Release();
    }
    device->SetDepthStencilSurface(savedDepth);
    if (savedTarget) savedTarget->Release();
    if (savedDepth) savedDepth->Release();
    io.BackendRendererUserData = nullptr; // the screen's, never released through this context
    ImGui::SetCurrentContext(screen);
}

} // namespace misc
} // namespace tmshaders
