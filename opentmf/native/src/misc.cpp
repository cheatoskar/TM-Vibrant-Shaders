// src/misc/misc.cpp for OpenTMF: the split times' and finish effects' settings, page, window placing and dispatch. The
// minimap is not here (OpenTMF gives plugins no map geometry, and TMX allows no minimap in the race).
#include "misc.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <filesystem>

#include "misc_internal.h" // with imgui.h, before the next one
#include "horizon_imgui.h"
#include "horizon_ui/ckui.h"
#include "plugin_log.h"
#include "race.h"
#include "tmvs_ui.h"

namespace tmvs {
namespace misc {
namespace {

Settings g_settings;
Config* g_config = nullptr;
const HorizonHostApi* g_h = nullptr;
std::string g_data;

// The settings are the menu's values ("Misc.<Name>" in the plugin's settings), with misc.cpp boot()'s limits.
// The table's four columns need this much at OpenTMF's text size (TMVS: 260, with smaller text).
constexpr float kMinWidth = 420.0f;

float valueOf(const char* key, float fallback, float lo, float hi) {
    return std::clamp(g_config->value(key, fallback), lo, hi);
}

bool on(const char* key, bool fallback) {
    return g_config->value(key, fallback ? 1.0f : 0.0f) != 0.0f;
}

void readSettings() {
    Settings& s = g_settings;
    s.splits = on("Misc.Splits", false);
    s.splitAttached = on("Misc.SplitAttached", true);
    s.splitX = valueOf("Misc.SplitX", -1.0f, -1.0f, 16384.0f);
    s.splitY = valueOf("Misc.SplitY", -1.0f, -1.0f, 16384.0f);
    s.splitWidth = valueOf("Misc.SplitWidth", kMinWidth, kMinWidth, 800.0f);
    s.splitOpacity = valueOf("Misc.SplitOpacity", 1.0f, 0.2f, 1.0f);
    s.splitCompare = static_cast<int>(valueOf("Misc.SplitCompare", static_cast<float>(kCompareBest), 0.0f, 3.0f));
    s.splitBar = on("Misc.SplitBar", true);
    s.session = on("Misc.Session", true);
    s.sessionAttached = on("Misc.SessionAttached", true);
    s.sessionX = valueOf("Misc.SessionX", -1.0f, -1.0f, 16384.0f);
    s.sessionY = valueOf("Misc.SessionY", -1.0f, -1.0f, 16384.0f);
    s.finishEffect = static_cast<int>(valueOf("Misc.FinishEffect", 0.0f, 0.0f, 2.0f));
}

// The height of a window that follows its content (WindowPlace::autoHeight).
void contentHeightOnly(ImGuiSizeCallbackData* data) {
    const WindowPlace* place = static_cast<const WindowPlace*>(data->UserData);
    if (place->contentHeight > 0.0f) data->DesiredSize.y = place->contentHeight;
}

// "Automatic place": TMVS puts the split times at a fixed place at the top right (src/misc/splits.cpp:708), where another
// plugin's widget may be. OpenTMF places widgets itself, below each other: an empty one as large as the split times and
// the Session panel can get holds their place, and the two windows are drawn over it. Moving it in OpenTMF's layout moves
// them. It is in the left column: at the right, under WR Hunter, it covered the game's speed and distance (OpenTMF does
// not report the game's own displays, get_hud_rects).
constexpr char kSlotKey[] = "split-times"; // "splits" was at the right for one test build: its saved place is not taken over
constexpr int kSlotWait = 8; // more than it needs; hidden in OpenTMF's layout it never comes
constexpr int kSlotFrames = 4; // OpenTMF knows its size, and so its place, after 3 (horizon-ui-core panels.cpp, slotFrames)
struct HostSlot {
    bool registered = false, refused = false;
    bool seen = false;  // OpenTMF drew it since the last frame
    bool shown = false; // ... in the frame before this one
    int frames = 0;     // drawn so far
    bool placed = false;
    int wait = 0;       // frames our menu leaves OpenTMF's widgets on the screen for it: registered or a map loaded with the menu open
    float scale = 0.0f; // the menu's scale times the widget's own size in OpenTMF's layout
    ImVec2 pos, size;
};
HostSlot g_slot;

void HORIZON_CALL drawSlot(void*) {
    if (!g_config) return;
    // Hidden, OpenTMF draws it as a tab instead, in its Mods menu or the plugin's free window. Its page_w does not tell the
    // two apart: it keeps the last page's width after the menu is closed, and the split times were gone from then on.
    if (ImGui::GetCurrentContext()->CurrentTabBar) {
        ImGui::TextDisabled("Options: F8, Misc.");
        return;
    }
    const ImVec2 at = ImGui::GetCursorScreenPos();
    g_slot.pos = ImVec2(floorf(at.x), floorf(at.y));
    const HorizonStyle* style = g_h && g_h->style ? g_h->style() : nullptr;
    if (style) g_slot.scale = style->scale;
    g_slot.seen = true;
    if (g_slot.frames < kSlotFrames) g_slot.frames++;
    g_slot.placed = g_slot.frames >= kSlotFrames;
    ImGui::Dummy(g_slot.size);
}

// Once a frame, before the windows: the widget while the split times are on and attached.
void followSlot(bool widgetsOff) {
    const bool want = g_settings.splits && g_settings.splitAttached;
    if (g_slot.registered && !want) {
        g_h->unregister_panel(g_h->plugin, kSlotKey); // dragged away: another widget may have the place
        g_slot.registered = false;
    }
    if (want && !g_slot.registered && !g_slot.refused && splits::wanted()) {
        HorizonPanelDef d = {};
        d.size = sizeof(d);
        d.key = kSlotKey;
        d.title = "Split times";
        d.flags = HORIZON_PANEL_HUD | HORIZON_PANEL_NO_BACKGROUND | HORIZON_PANEL_ON_MAP;
        d.draw = &drawSlot;
        d.default_x = 0.05f; // the left column's middle, below what is there
        d.default_y = 0.5f;
        g_slot = HostSlot();
        // The first place is chosen before the windows were drawn once: about the split times' height without a session.
        const float k = panelScale();
        g_slot.size = ImVec2(g_settings.splitWidth * k, g_settings.session && g_settings.sessionAttached ? attachedHeight() : 330.0f * k);
        g_slot.registered = ck::abiAtLeast(g_h, 2) && g_h->register_panel && g_h->register_panel(g_h->plugin, &d) == HORIZON_OK;
        g_slot.refused = !g_slot.registered;
        g_slot.wait = kSlotWait;
    }
    if (g_slot.seen || !widgetsOff) g_slot.shown = g_slot.seen; // hidden by our own menu: as it was before
    g_slot.seen = false;
    if (g_slot.wait > 0 && splits::wanted()) g_slot.wait--; // only where OpenTMF draws it: on a map
}

// Not while its widget has no place yet, or is hidden or minimised in OpenTMF.
bool slotOpen() { return !g_slot.registered || (g_slot.shown && g_slot.placed); }

bool apart(ImVec2 a, ImVec2 b) {
    return fabsf(a.x - b.x) > 0.5f || fabsf(a.y - b.y) > 0.5f;
}

} // namespace

Settings& settings() {
    return g_settings;
}

void settingsChanged() {
    if (!g_config) return;
    const Settings& s = g_settings;
    const auto flag = [](const char* key, bool v) { g_config->setValue(key, v ? 1.0f : 0.0f); };
    flag("Misc.Splits", s.splits);
    flag("Misc.SplitAttached", s.splitAttached);
    g_config->setValue("Misc.SplitX", s.splitX);
    g_config->setValue("Misc.SplitY", s.splitY);
    g_config->setValue("Misc.SplitWidth", s.splitWidth);
    g_config->setValue("Misc.SplitOpacity", s.splitOpacity);
    g_config->setValue("Misc.SplitCompare", static_cast<float>(s.splitCompare));
    flag("Misc.SplitBar", s.splitBar);
    flag("Misc.Session", s.session);
    flag("Misc.SessionAttached", s.sessionAttached);
    g_config->setValue("Misc.SessionX", s.sessionX);
    g_config->setValue("Misc.SessionY", s.sessionY);
    g_config->setValue("Misc.FinishEffect", static_cast<float>(s.finishEffect));
}

ImVec2 attachedPlace(float width) {
    if (g_slot.placed) return g_slot.pos;
    // TMVS' place: at the top right, where it sat under the minimap (260 px down at 1440p), below the game's map name
    // and author; right at the top it covered them (my test).
    const float k = panelScale(), margin = 16.0f * k;
    return ImVec2(ImGui::GetIO().DisplaySize.x - width - margin, margin + 260.0f * k);
}

float screenScale() {
    // The game window's client area against 2560 x 1440: by its height, or by its width when it is
    // narrower than 16:9 (a 4:3 or a tall window), so nothing grows past the window's edges.
    const ImVec2 size = ImGui::GetIO().DisplaySize;
    if (size.x < 100.0f || size.y < 100.0f) return 1.0f;
    return std::min(size.y / 1440.0f, size.x / 2560.0f);
}

float textScale() {
    // The menu's font has the size of OpenTMF's scale already; only the widget's own size in its layout is left.
    const HorizonStyle* style = g_h && g_h->style ? g_h->style() : nullptr;
    if (!g_slot.registered || g_slot.scale <= 0.0f || !style || style->scale <= 0.0f) return 1.0f;
    return std::clamp(g_slot.scale / style->scale, 0.4f, 2.5f);
}

float panelScale() {
    const HorizonStyle* style = g_h && g_h->style ? g_h->style() : nullptr;
    if (!style || style->scale <= 0.0f) return screenScale();
    return style->scale * textScale() * 1080.0f / 1440.0f;
}

float attachedHeight() {
    return floorf(std::min(620.0f * panelScale() * 1440.0f / 1080.0f, 0.49f * ImGui::GetIO().DisplaySize.y));
}

// Inside Horizon TMVS takes the host's theme (hostbridge.cpp): here OpenTMF's, from its style. The panels' own numbers are
// TMVS'.
OverlayLook overlayLook() {
    OverlayLook look;
    const HorizonStyle* style = g_h && g_h->style ? g_h->style() : nullptr;
    const ck::Look t = ck::look(style);
    if (t.legacy) return look; // Classic
    look.kind = t.theme == HORIZON_THEME_EXCHANGE ? kExchange : kStadium;
    const float k = panelScale();
    const auto colour = [](const HorizonColor& c) { return ImVec4(c.r, c.g, c.b, c.a); };
    look.text = colour(t.text), look.muted = colour(t.muted), look.accent = colour(t.accent);
    look.ahead = ImVec4(0x7a / 255.0f, 0xb8 / 255.0f, 1.0f, 1.0f); // Horizon's split colours (WR Hunter): blue faster, red slower
    look.body = t.fontBody ? static_cast<ImFont*>(t.fontBody) : ImGui::GetFont();
    look.label = t.fontLabel ? static_cast<ImFont*>(t.fontLabel) : look.body;
    look.title = t.fontDisplay ? static_cast<ImFont*>(t.fontDisplay) : look.label;
    if (look.kind == kStadium) {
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
        look.mono = t.fontMono ? static_cast<ImFont*>(t.fontMono) : look.body;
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
        const float k = panelScale();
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
    if (look.kind == kExchange) {
        const float thick = std::max(1.0f, floorf(2.0f * panelScale() + 0.5f));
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

FILE* openFile(const std::string& path, const char* mode) {
#if defined(_WIN32)
    wchar_t wide[8] = {};
    for (int i = 0; i < 7 && mode[i]; i++) wide[i] = static_cast<wchar_t>(mode[i]);
    return _wfopen(std::filesystem::u8path(path).c_str(), wide);
#else
    return std::fopen(path.c_str(), mode);
#endif
}

std::string dataFolder(const char* sub) {
    const std::string folder = g_data + "/" + sub;
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::u8path(folder), ec);
    return folder;
}

void boot(Config& config, const HorizonHostApi* h) {
    g_config = &config;
    g_h = h;
    g_data = config.folder();
    g_settings = Settings();
    confetti::clear();
    splits::reset();
    g_slot = HostSlot();
    readSettings();
    pluginLog("misc: split times %s (compare with %d), finish effect %d", g_settings.splits ? "on" : "off", g_settings.splitCompare,
              g_settings.finishEffect);
}

void shutdown() {
    splits::stop();
    confetti::clear();
    g_config = nullptr;
    g_h = nullptr;
}

// misc.cpp wantsOverlay and drawOverlay.
void draw(const Frame& frame) {
    if (!g_config) return;
    readSettings();
    // The race is followed also while nothing shows (the finish of a run, your best), but only for
    // the split times and the finish effect.
    if (g_settings.splits || g_settings.finishEffect > 0) splits::update();
    int time = 0;
    bool best = false;
    // A finish while hidden (photo mode, a screenshot) has no effect later.
    if (splits::takeFinish(time, best) && g_settings.finishEffect > 0 && !frame.hide) confetti::start(g_settings.finishEffect == 2, best);
    if (frame.hide) return;
    followSlot(frame.widgetsOff);
    if (splits::wanted() && slotOpen()) {
        ImVec2 size;
        splits::draw(frame, size);
        // With the session its height is the most the two may take: the place never changes while the session grows.
        if (g_slot.registered) g_slot.size = ImVec2(size.x, g_settings.session && g_settings.sessionAttached ? std::max(size.y, attachedHeight()) : size.y);
    }
    confetti::draw(frame);
}

void mapLoaded() { g_slot.wait = kSlotWait; }
bool needsWidget() { return g_config && g_slot.registered && g_slot.wait > 0 && !(g_slot.shown && g_slot.placed) && splits::wanted(); }

// misc.cpp:466 drawPage from "Split times" on, with the rows of TMVS' other pages.
bool splitsOn() { return g_config && on("Misc.Splits", false); }

void drawSplitsPanel() {
    if (!g_config) return;
    readSettings();
    Settings& s = g_settings;
    bool changed = ui::switchRow("Split times", &s.splits, "Your time at each checkpoint against a reference, and each sector after the finish.");
    if (s.splits) {
        changed |= splits::drawPage();
        changed |= ui::switchRow("Sector clock", &s.splitBar, "Time in the current sector against the reference's sector time.");
        changed |= ui::switchRow("Session panel", &s.session, "Attempts, best, median and last times, theoretical best, sector speeds.");
        if (s.session && ui::switchRow("Attach to split times", &s.sessionAttached, "Sits under the split times and moves with them.")) {
            s.sessionX = s.sessionY = -1.0f;
            changed = true;
        }
        if (ui::switchRow("Automatic place", &s.splitAttached, "Off: where you drag it.")) {
            s.splitX = s.splitY = -1.0f; // unticked: it stays where it is
            changed = true;
        }
        changed |= ui::sliderRow("Width", &s.splitWidth, kMinWidth, 800.0f, "%.0f px", "At 1440p; follows the menu's size.");
        changed |= ui::sliderRow("Opacity", &s.splitOpacity, 0.2f, 1.0f, "%.2f", "The background of the split times and the Session panel.");
        if (!ui::stadium()) ui::rowIndent();
        if (ImGui::Button("Reset position")) {
            s.splitAttached = s.sessionAttached = true;
            s.splitX = s.splitY = s.sessionX = s.sessionY = -1.0f;
            changed = true;
        }
    }
    if (changed) settingsChanged();
}

void drawFinishPanel() {
    if (!g_config) return;
    readSettings();
    Settings& s = g_settings;
    static const char* const kEffects[] = {"Off", "Subtle", "Big"};
    if (ui::choiceRow("Finish effect", &s.finishEffect, kEffects, 3, "Confetti at the finish, fireworks for a new best. Never in photos or videos.")) settingsChanged();
    if (s.finishEffect > 0) {
        if (!ui::stadium()) ui::rowIndent();
        if (ImGui::Button("Test")) confetti::start(s.finishEffect == 2, true);
    }
}

} // namespace misc
} // namespace tmvs
