#include "tmvs_ui.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace tmvs {
namespace ui {

Theme g_theme;
float g_scale = 1.0f;
ImFont* g_fontTitle = nullptr;
const cost::Times* (*g_gpuTimes)() = nullptr;
float titleSize() { return g_fontTitle->FontSize * g_fontTitle->Scale; }
const ImVec4 kOrange(1.00f, 0.62f, 0.22f, 1.0f); // Classic's accent (menu.cpp)
ImVec4 g_accent = kOrange;
float g_controlW = 0.0f;
bool g_pickHovered = false;
bool g_inWindow = false;
std::map<std::string, bool> g_panelOpen; // which foldable panels are open (by title), for this game session

namespace {

// Stadium's help panel: what the setting under the pointer does (its tooltip) and its GPU cost. While a page
// shows it, the settings' tooltips go there instead.
struct Help {
    bool shown = false; // the panel is on this page
    int page = -1;
    std::string key, title, text;
};
Help g_help;

// menu.cpp setupStyle: Classic's style, at scale s.
ImGuiStyle classicStyle(float s) {
    ImGuiStyle style;
    ImGui::StyleColorsDark(&style);
    style.WindowRounding = 8.0f;
    style.FrameRounding = 4.0f;
    style.GrabRounding = 4.0f;
    style.PopupRounding = 6.0f;
    style.ScrollbarRounding = 6.0f;
    style.WindowPadding = ImVec2(12.0f, 10.0f);
    style.FramePadding = ImVec2(7.0f, 4.0f);
    style.ItemSpacing = ImVec2(8.0f, 6.0f);
    style.WindowBorderSize = 1.0f;
    style.GrabMinSize = 9.0f;
    ImVec4* colors = style.Colors;
    colors[ImGuiCol_WindowBg] = ImVec4(0.06f, 0.07f, 0.09f, 0.94f);
    colors[ImGuiCol_Border] = ImVec4(1.0f, 1.0f, 1.0f, 0.08f);
    colors[ImGuiCol_TitleBg] = ImVec4(0.08f, 0.09f, 0.11f, 1.0f);
    colors[ImGuiCol_TitleBgActive] = ImVec4(0.12f, 0.10f, 0.09f, 1.0f);
    colors[ImGuiCol_Separator] = ImVec4(1.0f, 1.0f, 1.0f, 0.10f);
    colors[ImGuiCol_FrameBgHovered] = ImVec4(0.20f, 0.21f, 0.26f, 0.95f);
    colors[ImGuiCol_FrameBgActive] = ImVec4(0.24f, 0.25f, 0.31f, 1.0f);
    colors[ImGuiCol_PopupBg] = ImVec4(0.08f, 0.09f, 0.11f, 0.98f);
    colors[ImGuiCol_Header] = ImVec4(0.85f, 0.55f, 0.20f, 0.45f);
    colors[ImGuiCol_HeaderHovered] = ImVec4(0.95f, 0.62f, 0.25f, 0.65f);
    colors[ImGuiCol_HeaderActive] = ImVec4(0.95f, 0.62f, 0.25f, 0.85f);
    colors[ImGuiCol_Button] = ImVec4(0.85f, 0.55f, 0.20f, 0.55f);
    colors[ImGuiCol_ButtonHovered] = ImVec4(0.95f, 0.62f, 0.25f, 0.80f);
    colors[ImGuiCol_FrameBg] = ImVec4(0.14f, 0.15f, 0.19f, 0.90f);
    colors[ImGuiCol_SliderGrab] = ImVec4(1.00f, 0.66f, 0.28f, 0.95f);
    colors[ImGuiCol_SliderGrabActive] = ImVec4(1.00f, 0.75f, 0.40f, 1.00f);
    colors[ImGuiCol_CheckMark] = ImVec4(1.00f, 0.70f, 0.30f, 1.00f);
    colors[ImGuiCol_ChildBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    style.ScaleAllSizes(s);
    return style;
}

ImVec4 hexColour(unsigned v, float a = 1.0f) {
    return ImVec4(((v >> 16) & 255u) / 255.0f, ((v >> 8) & 255u) / 255.0f, (v & 255u) / 255.0f, a);
}

// Horizon's ImGui style for a theme (ui_style.cpp applyStyle), at our scale.
ImGuiStyle themeStyle(const Theme& t) {
    const bool ex = t.kind == Theme::Exchange;
    const float s = g_scale;
    ImGuiStyle st;
    st.WindowPadding = ImVec2(16.0f * s, 16.0f * s);
    st.FramePadding = ImVec2(12.0f * s, 8.0f * s);
    st.CellPadding = ImVec2(12.0f * s, 8.0f * s);
    st.ItemSpacing = ImVec2(12.0f * s, 8.0f * s);
    st.ItemInnerSpacing = ImVec2(8.0f * s, 4.0f * s);
    st.IndentSpacing = 24.0f * s;
    st.ScrollbarSize = 12.0f * s;
    st.GrabMinSize = (ex ? 10.0f : 6.0f) * s;
    st.WindowBorderSize = 1.0f;
    st.ChildBorderSize = 0.0f;
    st.PopupBorderSize = 1.0f;
    st.FrameBorderSize = ex ? 1.0f : 0.0f;
    st.TabBorderSize = 0.0f;
    st.WindowRounding = t.radius;
    st.ChildRounding = t.radius;
    st.FrameRounding = t.radiusSm;
    st.PopupRounding = t.radiusSm;
    st.GrabRounding = t.radiusSm;
    st.TabRounding = t.radiusSm;
    st.ScrollbarRounding = ex ? 12.0f * s : 0.0f;
    ImVec4* c = st.Colors;
    const ImVec4 none(0.0f, 0.0f, 0.0f, 0.0f);
    c[ImGuiCol_Text] = t.text;
    c[ImGuiCol_TextDisabled] = t.muted;
    c[ImGuiCol_WindowBg] = ex ? hexColour(0x303030, 0.97f) : hexColour(0x081013, 0.97f);
    c[ImGuiCol_ChildBg] = none;
    c[ImGuiCol_PopupBg] = ex ? hexColour(0x3e3e3e, 0.98f) : hexColour(0x151d20, 0.98f);
    c[ImGuiCol_Border] = ex ? t.fieldBorder : t.line;
    c[ImGuiCol_BorderShadow] = none;
    c[ImGuiCol_FrameBg] = t.field;
    c[ImGuiCol_FrameBgHovered] = ex ? hexColour(0x494949) : ImVec4(1.0f, 1.0f, 1.0f, 0.11f);
    c[ImGuiCol_FrameBgActive] = ex ? t.surface3 : ImVec4(1.0f, 1.0f, 1.0f, 0.15f);
    c[ImGuiCol_TitleBg] = c[ImGuiCol_TitleBgActive] = ex ? hexColour(0x222222) : hexColour(0x151d20);
    c[ImGuiCol_TitleBgCollapsed] = ex ? hexColour(0x222222, 0.8f) : hexColour(0x151d20, 0.8f);
    c[ImGuiCol_MenuBarBg] = ex ? hexColour(0x3e3e3e) : hexColour(0x151d20);
    c[ImGuiCol_ScrollbarBg] = none;
    c[ImGuiCol_ScrollbarGrab] = ImVec4(1.0f, 1.0f, 1.0f, 0.14f);
    c[ImGuiCol_ScrollbarGrabHovered] = ImVec4(1.0f, 1.0f, 1.0f, 0.24f);
    c[ImGuiCol_ScrollbarGrabActive] = ImVec4(t.accent2.x, t.accent2.y, t.accent2.z, 0.85f);
    c[ImGuiCol_CheckMark] = t.accent;
    c[ImGuiCol_SliderGrab] = t.accent;
    c[ImGuiCol_SliderGrabActive] = t.accent2;
    c[ImGuiCol_Button] = t.button;
    c[ImGuiCol_ButtonHovered] = t.buttonHover;
    c[ImGuiCol_ButtonActive] = ex ? hexColour(0x5e5e5e) : ImVec4(1.0f, 1.0f, 1.0f, 0.22f);
    c[ImGuiCol_Header] = ImVec4(t.accent.x, t.accent.y, t.accent.z, 0.16f);
    c[ImGuiCol_HeaderHovered] = ex ? t.surface3 : ImVec4(1.0f, 1.0f, 1.0f, 0.09f);
    c[ImGuiCol_HeaderActive] = ImVec4(t.accent.x, t.accent.y, t.accent.z, 0.40f);
    c[ImGuiCol_Separator] = t.line;
    c[ImGuiCol_SeparatorHovered] = ImVec4(t.accent2.x, t.accent2.y, t.accent2.z, 0.6f);
    c[ImGuiCol_SeparatorActive] = t.accent2;
    c[ImGuiCol_ResizeGrip] = ImVec4(1.0f, 1.0f, 1.0f, 0.08f);
    c[ImGuiCol_ResizeGripHovered] = ImVec4(t.accent2.x, t.accent2.y, t.accent2.z, 0.6f);
    c[ImGuiCol_ResizeGripActive] = t.accent2;
    c[ImGuiCol_Tab] = ex ? hexColour(0x494949) : none;
    c[ImGuiCol_TabHovered] = ex ? t.surface3 : t.button;
    c[ImGuiCol_TabSelected] = ex ? t.surface3 : ImVec4(t.accentDeep.x, t.accentDeep.y, t.accentDeep.z, 0.85f);
    c[ImGuiCol_TabSelectedOverline] = t.accent;
    c[ImGuiCol_TableHeaderBg] = ex ? hexColour(0x494949) : hexColour(0x1b2427);
    c[ImGuiCol_TableBorderStrong] = t.line;
    c[ImGuiCol_TableBorderLight] = ImVec4(1.0f, 1.0f, 1.0f, 0.05f);
    c[ImGuiCol_TableRowBg] = none;
    c[ImGuiCol_TableRowBgAlt] = ImVec4(1.0f, 1.0f, 1.0f, 0.025f);
    c[ImGuiCol_TextSelectedBg] = ImVec4(t.accent.x, t.accent.y, t.accent.z, 0.35f);
    c[ImGuiCol_NavCursor] = ImVec4(t.accent2.x, t.accent2.y, t.accent2.z, 0.8f);
    c[ImGuiCol_ModalWindowDimBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.55f);
    return st;
}

} // namespace

// src/modules/hostbridge.cpp themeOf.
Theme themeOf(const HorizonStyle* s) {
    Theme t;
    if (!HORIZON_STYLE_HAS(s, font_small)) return t;
    if (s->theme == HORIZON_THEME_CLASSIC) return t;
    t.kind = s->theme == HORIZON_THEME_EXCHANGE ? Theme::Exchange : Theme::Stadium; // unknown: Stadium, as the host
    auto v = [](const HorizonColor& c) { return ImVec4(c.r, c.g, c.b, c.a); };
    t.accent = v(s->accent);
    t.accent2 = v(s->accent2);
    t.accentDeep = v(s->accent_deep);
    t.accentInk = v(s->accent_ink);
    t.text = v(s->text);
    t.text2 = v(s->text2);
    t.muted = v(s->muted);
    t.line = v(s->line);
    t.surface = v(s->surface);
    t.surface3 = v(s->surface3);
    t.field = v(s->field);
    t.fieldBorder = v(s->field_border);
    t.button = v(s->button);
    t.buttonHover = v(s->button_hover);
    t.radiusSm = s->radius_sm;
    t.radius = s->radius;
    t.radiusPill = s->radius_pill;
    t.fontBody = static_cast<ImFont*>(s->font_body);
    t.fontLabel = static_cast<ImFont*>(s->font_label);
    t.fontSmall = static_cast<ImFont*>(s->font_small);
    if (HORIZON_STYLE_HAS(s, menu_blur)) {
        t.tint = v(s->menu_tint);
        t.blur = reinterpret_cast<ImTextureID>(s->menu_blur);
    }
    if (HORIZON_STYLE_HAS(s, font_display)) t.fontDisplay = static_cast<ImFont*>(s->font_display);
    return t;
}

Frame::Frame(const HorizonHostApi* h, bool ownStyle) : m_style(ownStyle), m_saved(ImGui::GetStyle()) {
    const HorizonStyle* s = h && h->style ? h->style() : nullptr;
    g_scale = s && s->scale > 0.0f ? s->scale : 1.0f;
    g_theme = themeOf(s);
    g_accent = themed() ? g_theme.accent : kOrange;
    g_fontTitle = s && s->font_title ? static_cast<ImFont*>(s->font_title) : ImGui::GetFont();
    m_title = g_fontTitle;
    m_titleScale = g_fontTitle->Scale;
    // Classic: TMVS' body and title are 17 and 22 pixels (menu.cpp:3802); OpenTMF's Classic title is a lot bigger, and the
    // side bar's names ran out of it.
    if (ownStyle && !themed() && g_fontTitle != ImGui::GetFont()) g_fontTitle->Scale = ImGui::GetFontSize() * (22.0f / 17.0f) / g_fontTitle->FontSize;
    if (ownStyle) ImGui::GetStyle() = themed() ? themeStyle(g_theme) : classicStyle(g_scale);
}

Frame::~Frame() {
    m_title->Scale = m_titleScale;
    if (m_style) ImGui::GetStyle() = m_saved;
}

// The width there is for columns. Our windows are ours: OpenTMF's page_w is the room in its own menu.
float roomWidth() { return ImGui::GetContentRegionAvail().x; }

ImFont* themeFont(ImFont* f) { return f ? f : ImGui::GetFont(); }
ImFont* labelFont() { return themeFont(g_theme.fontLabel); }
ImFont* bodyFont() { return themeFont(g_theme.fontBody); }

// A tooltip that wraps instead of running off the screen.
void showTip(const char* text) {
    ImGui::BeginTooltip();
    ImGui::PushTextWrapPos(ImGui::GetFontSize() * 26.0f);
    ImGui::TextUnformatted(text);
    ImGui::PopTextWrapPos();
    ImGui::EndTooltip();
}

void explain(const char* key, const char* title, const char* text, const char* note) {
    std::string all = text ? text : "";
    if (note && *note) all += (all.empty() ? "" : "\n\n") + std::string(note);
    if (g_help.shown) {
        g_help.key = key ? key : "";
        g_help.title = title ? title : "";
        g_help.text = all;
        return;
    }
    if (!all.empty()) showTip(all.c_str());
}

// Each part of the menu has its own muted colour (header, slider grab, check mark), so you
// find your way around; the orange accent stays for everything else.
ImVec4 sectionColour(const char* name) {
    struct Entry {
        const char* name;
        ImVec4 colour;
    };
    static const Entry kColours[] = {
        {"Lighting", ImVec4(0.86f, 0.62f, 0.28f, 1.0f)},       {"Light and shadows", ImVec4(0.86f, 0.62f, 0.28f, 1.0f)},
        {"Sky", ImVec4(0.38f, 0.58f, 0.90f, 1.0f)},            {"Haze and light shafts", ImVec4(0.52f, 0.68f, 0.84f, 1.0f)},
        {"Bloom and lens", ImVec4(0.64f, 0.50f, 0.88f, 1.0f)}, {"Colour", ImVec4(0.88f, 0.48f, 0.58f, 1.0f)},
        {"Weather", ImVec4(0.30f, 0.72f, 0.68f, 1.0f)},        {"Weather and surfaces", ImVec4(0.30f, 0.72f, 0.68f, 1.0f)},
        {"Cinematic", ImVec4(0.58f, 0.62f, 0.70f, 1.0f)},      {"Image quality", ImVec4(0.50f, 0.70f, 0.50f, 1.0f)},
        {"Game integration", ImVec4(0.70f, 0.62f, 0.50f, 1.0f)}, {"Look", ImVec4(0.86f, 0.62f, 0.28f, 1.0f)},
        {"Performance", ImVec4(0.50f, 0.70f, 0.50f, 1.0f)},    {"Neon trail", ImVec4(0.26f, 0.74f, 0.90f, 1.0f)},
        {"Author's Shader", ImVec4(0.88f, 0.76f, 0.36f, 1.0f)}, {"Cost per effect", ImVec4(0.50f, 0.70f, 0.50f, 1.0f)},
        {"Updates", ImVec4(0.86f, 0.62f, 0.28f, 1.0f)},         {"Help", ImVec4(0.38f, 0.58f, 0.90f, 1.0f)},
        {"Credits", ImVec4(0.58f, 0.62f, 0.70f, 1.0f)},         {"Presets and maps", ImVec4(0.88f, 0.76f, 0.36f, 1.0f)},
        {"Menu", ImVec4(0.64f, 0.50f, 0.88f, 1.0f)},           {"Game", ImVec4(0.30f, 0.72f, 0.68f, 1.0f)},
        {"Files", ImVec4(0.58f, 0.62f, 0.70f, 1.0f)},
    };
    for (const Entry& e : kColours) {
        if (!std::strcmp(e.name, name)) return e.colour;
    }
    return ImVec4(0.85f, 0.55f, 0.20f, 1.0f);
}

struct SectionStyle {
    // In Horizon's themes the host's colours stay (one accent, no colour per part).
    explicit SectionStyle(const char* name) : pushed(!themed()) {
        if (!pushed) return;
        const ImVec4 c = sectionColour(name);
        ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(c.x, c.y, c.z, 0.28f));
        ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(c.x, c.y, c.z, 0.45f));
        ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImVec4(c.x, c.y, c.z, 0.60f));
        ImGui::PushStyleColor(ImGuiCol_SliderGrab, ImVec4(c.x, c.y, c.z, 0.90f));
        ImGui::PushStyleColor(ImGuiCol_SliderGrabActive, c);
        ImGui::PushStyleColor(ImGuiCol_CheckMark, c);
    }
    ~SectionStyle() {
        if (pushed) ImGui::PopStyleColor(6);
    }
    const bool pushed;
    SectionStyle(const SectionStyle&) = delete;
    SectionStyle& operator=(const SectionStyle&) = delete;
};

// A small round "reset" arrow in front of a setting, shown only while it differs from the
// preset it started from. Without it, the same space stays empty (the rows stay aligned).
bool resetButton(bool show, const char* tooltipPreset) {
    const float size = ImGui::GetFrameHeight();
    if (!show) {
        ImGui::Dummy(ImVec2(size, size));
        ImGui::SameLine(0.0f, 4.0f);
        return false;
    }
    const bool clicked = ImGui::InvisibleButton("reset", ImVec2(size, size));
    const bool hovered = ImGui::IsItemHovered();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImVec2 corner = ImGui::GetItemRectMin();
    const ImVec2 centre(corner.x + size * 0.5f, corner.y + size * 0.5f);
    if (hovered) draw->AddCircleFilled(centre, size * 0.46f, ImGui::GetColorU32(ImGuiCol_FrameBgHovered));
    const ImU32 colour = ImGui::GetColorU32(hovered ? ImGuiCol_Text : ImGuiCol_TextDisabled);
    // A circular arrow, turning clockwise.
    const float r = size * 0.24f, a0 = -2.2f, a1 = a0 + 4.9f;
    draw->PathArcTo(centre, r, a0, a1, 18);
    draw->PathStroke(colour, 0, 1.7f);
    const ImVec2 end(centre.x + std::cos(a1) * r, centre.y + std::sin(a1) * r);
    const ImVec2 along(-std::sin(a1), std::cos(a1)), out(std::cos(a1), std::sin(a1));
    const float head = size * 0.15f;
    draw->AddTriangleFilled(ImVec2(end.x + along.x * head, end.y + along.y * head),
                            ImVec2(end.x + out.x * head * 0.9f - along.x * head * 0.3f, end.y + out.y * head * 0.9f - along.y * head * 0.3f),
                            ImVec2(end.x - out.x * head * 0.9f - along.x * head * 0.3f, end.y - out.y * head * 0.9f - along.y * head * 0.3f), colour);
    if (hovered) ImGui::SetTooltip("Reset to %s", tooltipPreset);
    ImGui::SameLine(0.0f, 4.0f);
    return clicked;
}

// A colour from 0..255 RGB and alpha, faded like ImGui's own (BeginDisabled).
ImU32 rgba(int r, int g, int b, float a) {
    return ImGui::GetColorU32(ImVec4(r / 255.0f, g / 255.0f, b / 255.0f, a));
}

ImU32 themeColour(const ImVec4& c, float alpha) {
    return ImGui::GetColorU32(ImVec4(c.x, c.y, c.z, c.w * alpha));
}

ImU32 colour(const ImVec4& c, float alpha) {
    return ImGui::GetColorU32(ImVec4(c.x, c.y, c.z, c.w * alpha));
}

// The preset and pack cards: Stadium square and translucent, Exchange the host's grey rounded card.
float cardRounding() {
    return stadium() ? 0.0f : exchange() ? g_theme.radius : 8.0f * g_scale;
}

ImU32 cardGround(bool hovered) {
    if (stadium()) return hovered ? rgba(255, 255, 255, 0.16f) : rgba(20, 32, 38, 0.55f);
    if (exchange()) return themeColour(hovered ? g_theme.surface3 : g_theme.surface);
    return hovered ? IM_COL32(38, 40, 50, 255) : IM_COL32(26, 28, 35, 255);
}

// A tag on a card (ACTIVE, IN USE): the accent ground with dark text, a pill in our look and Exchange.
void cardTag(ImDrawList* draw, ImVec2 a, ImVec2 b, ImU32 ground, const char* tag) {
    draw->AddRectFilled(a, b, ground, stadium() ? 0.0f : (b.y - a.y) * 0.5f);
    draw->AddText(ImVec2(a.x + 6.0f * g_scale, a.y + 2.0f * g_scale), themed() ? themeColour(g_theme.accentInk) : IM_COL32(15, 12, 8, 255), tag);
}

std::string upper(const char* text) {
    std::string out = text ? text : "";
    for (char& c : out)
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 32);
    return out;
}

// Capitals with room between the letters (Stadium's labels): the width, and the text drawn.
float spacedWidth(ImFont* f, float size, const std::string& t, float spacing) {
    float w = f->CalcTextSizeA(size, FLT_MAX, 0.0f, t.c_str()).x;
    int glyphs = 0;
    for (unsigned char c : t)
        if ((c & 0xC0u) != 0x80u) glyphs++;
    if (glyphs > 1) w += spacing * static_cast<float>(glyphs - 1);
    return w;
}

void spacedText(ImDrawList* dl, ImFont* f, float size, ImVec2 p, ImU32 colour, const std::string& t, float spacing) {
    float x = p.x;
    const char* end = t.c_str() + t.size();
    for (const char* c = t.c_str(); c < end;) {
        const char* next = c + 1;
        while (next < end && (static_cast<unsigned char>(*next) & 0xC0u) == 0x80u) next++;
        dl->AddText(f, size, ImVec2(x, p.y), colour, c, next);
        x += f->CalcTextSizeA(size, FLT_MAX, 0.0f, c, next).x + spacing;
        c = next;
    }
}

// Left/Right (arrow keys, gamepad d-pad) while the last item has the keyboard or gamepad focus: -1 or +1. The
// keys are taken from ImGui's navigation while it is focused, so they change the value instead of moving on.
int arrowKeys() {
    if (!ImGui::IsItemFocused() || ImGui::IsItemActive()) return 0;
    const ImGuiID id = ImGui::GetItemID();
    static const ImGuiKey kKeys[4] = {ImGuiKey_LeftArrow, ImGuiKey_GamepadDpadLeft, ImGuiKey_RightArrow, ImGuiKey_GamepadDpadRight};
    int step = 0;
    for (int i = 0; i < 4; i++) {
        ImGui::SetKeyOwner(kKeys[i], id);
        if (ImGui::IsKeyPressed(kKeys[i], ImGuiInputFlags_Repeat, id)) step += i < 2 ? -1 : 1;
    }
    return step;
}

// < value >: Trackmania's choice from a short list, instead of a dropdown. A click on the left half goes back,
// on the value or the right arrow forward; Left/Right do the same while it has the focus. Both ends wrap round.
// As Horizon's own (ck::cycler): Stadium white triangles (the hovered one in the accent), the value in capitals, a
// dash per choice under it; Exchange a rounded field with chevrons. Returns true when the value changed.
bool cycler(const char* id, int* value, const char* const* items, int count, ImVec2 size) {
    if (count <= 0) return false;
    const float s = g_scale;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const bool clicked = ImGui::InvisibleButton(id, size);
    const bool hovered = ImGui::IsItemHovered();
    const bool usable = (ImGui::GetItemFlags() & ImGuiItemFlags_Disabled) == 0;
    const int current = std::clamp(*value, 0, count - 1);
    const float arrowW = 22.0f * s; // the left arrow's part: a click there goes back, anywhere else forward
    const float mouseX = ImGui::GetIO().MousePos.x;
    const bool overBack = hovered && mouseX < p.x + arrowW, overOn = hovered && mouseX > p.x + size.x - arrowW;
    int step = arrowKeys();
    if (clicked) step += overBack ? -1 : 1;
    const int next = ((current + step) % count + count) % count;
    if (hovered && usable) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 q(p.x + size.x, p.y + size.y);
    const char* text = items[next];
    if (stadium()) {
        const bool dots = count >= 3 && count <= 8;
        const float mid = std::floor(p.y + size.y * 0.5f - (dots ? 3.0f * s : 0.0f));
        const float tw = 8.0f * s, th = 6.0f * s, in = 2.0f * s;
        const ImU32 back = overBack && usable ? themeColour(g_theme.accent) : rgba(255, 255, 255, 1.0f);
        const ImU32 on = overOn && usable ? themeColour(g_theme.accent) : rgba(255, 255, 255, 1.0f);
        dl->AddTriangleFilled(ImVec2(p.x + in, mid), ImVec2(p.x + in + tw, mid - th), ImVec2(p.x + in + tw, mid + th), back);
        dl->AddTriangleFilled(ImVec2(q.x - in, mid), ImVec2(q.x - in - tw, mid - th), ImVec2(q.x - in - tw, mid + th), on);
        ImFont* f = labelFont();
        const float fs = std::floor(f->FontSize * 15.0f / 17.0f + 0.5f);
        const std::string shown = upper(text);
        const float sp = fs * 0.06f;
        const float w = spacedWidth(f, fs, shown, sp);
        const float h = f->CalcTextSizeA(fs, FLT_MAX, 0.0f, "Ag").y;
        dl->PushClipRect(ImVec2(p.x + in + tw + 4.0f * s, p.y), ImVec2(q.x - in - tw - 4.0f * s, q.y), true);
        spacedText(dl, f, fs, ImVec2(std::floor(p.x + (size.x - w) * 0.5f), std::floor(mid - h * 0.5f)), ImGui::GetColorU32(ImGuiCol_Text), shown, sp);
        dl->PopClipRect();
        if (dots) {
            const float dw = 14.0f * s, dh = std::max(2.0f, std::floor(3.0f * s)), gap = 5.0f * s;
            const float total = dw * count + gap * (count - 1);
            const float y = std::floor(mid + h * 0.5f + 4.0f * s);
            for (int i = 0; i < count; i++) {
                const float x = std::floor(p.x + (size.x - total) * 0.5f + (dw + gap) * i);
                dl->AddRectFilled(ImVec2(x, y), ImVec2(x + dw, y + dh), i == next ? themeColour(g_theme.accent) : rgba(255, 255, 255, 0.3f));
            }
        }
    } else {
        // Exchange (and a stand-in for our own look): a sunken field with < and >.
        const float r = g_theme.radiusSm;
        dl->AddRectFilled(p, q, themed() ? themeColour(g_theme.field) : ImGui::GetColorU32(ImGuiCol_FrameBg), r);
        if (hovered && usable) dl->AddRectFilled(p, q, rgba(255, 255, 255, 0.05f), r);
        if (g_theme.fieldBorder.w > 0.0f) dl->AddRect(p, q, themeColour(g_theme.fieldBorder), r);
        const float c = size.y * 0.5f, a = 4.0f * s, t = std::max(1.0f, 1.6f * s);
        const ImU32 back = overBack && usable ? themeColour(g_theme.accent) : ImGui::GetColorU32(ImGuiCol_Text, 0.9f);
        const ImU32 on = overOn && usable ? themeColour(g_theme.accent) : ImGui::GetColorU32(ImGuiCol_Text, 0.9f);
        const float lx = p.x + 12.0f * s, rx = q.x - 12.0f * s, cy = p.y + c;
        dl->AddLine(ImVec2(lx + a * 0.6f, cy - a), ImVec2(lx - a * 0.4f, cy), back, t);
        dl->AddLine(ImVec2(lx - a * 0.4f, cy), ImVec2(lx + a * 0.6f, cy + a), back, t);
        dl->AddLine(ImVec2(rx - a * 0.6f, cy - a), ImVec2(rx + a * 0.4f, cy), on, t);
        dl->AddLine(ImVec2(rx + a * 0.4f, cy), ImVec2(rx - a * 0.6f, cy + a), on, t);
        ImFont* f = bodyFont();
        const float fs = f->FontSize;
        const ImVec2 ts = f->CalcTextSizeA(fs, FLT_MAX, 0.0f, text);
        dl->PushClipRect(ImVec2(lx + a + 4.0f * s, p.y), ImVec2(rx - a - 4.0f * s, q.y), true);
        dl->AddText(f, fs, ImVec2(std::floor(p.x + (size.x - ts.x) * 0.5f), std::floor(cy - ts.y * 0.5f)), ImGui::GetColorU32(ImGuiCol_Text), text);
        dl->PopClipRect();
    }
    if (next == current || step == 0) return false;
    *value = next;
    return true;
}

bool themeSlider(const char* id, void* value, bool isInt, float mn, float mx, const char* format, float width) {
    const float s = g_scale;
    const float h = ImGui::GetFrameHeight();
    const float valueW = (exchange() ? 42.0f : 52.0f) * s, gap = (exchange() ? 8.0f : 12.0f) * s;
    const float trackW = std::max(40.0f * s, width - valueW - gap);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const bool typing = ImGui::TempInputIsActive(ImGui::GetID(id));
    if (!typing) {
        const ImVec4 none(0.0f, 0.0f, 0.0f, 0.0f);
        for (ImGuiCol c : {ImGuiCol_FrameBg, ImGuiCol_FrameBgHovered, ImGuiCol_FrameBgActive, ImGuiCol_SliderGrab, ImGuiCol_SliderGrabActive, ImGuiCol_Text})
            ImGui::PushStyleColor(c, none);
    }
    ImGui::SetNextItemWidth(trackW);
    bool changed = isInt ? ImGui::SliderInt(id, static_cast<int*>(value), static_cast<int>(mn), static_cast<int>(mx), format)
                         : ImGui::SliderFloat(id, static_cast<float*>(value), mn, mx, format);
    if (!typing) ImGui::PopStyleColor(6);
    const bool active = ImGui::IsItemActive(), hovered = ImGui::IsItemHovered();
    if (const int step = arrowKeys()) {
        if (isInt) {
            int& v = *static_cast<int*>(value);
            v = std::clamp(v + step, static_cast<int>(mn), static_cast<int>(mx));
        } else {
            float& v = *static_cast<float*>(value);
            v = std::clamp(v + step * (mx - mn) / 100.0f, mn, mx);
        }
        changed = true;
    }
    if (typing) {
        if (exchange()) {
            ImGui::SameLine(0.0f, 0.0f);
            ImGui::Dummy(ImVec2(width - trackW, h));
        }
        return changed;
    }
    const float v = isInt ? static_cast<float>(*static_cast<int*>(value)) : *static_cast<float*>(value);
    const float t = mx > mn ? std::clamp((v - mn) / (mx - mn), 0.0f, 1.0f) : 0.0f;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float cy = std::floor(p.y + h * 0.5f);
    if (exchange()) {
        const float r = std::floor(7.0f * s), half = std::max(1.0f, std::floor(2.0f * s + 0.5f));
        const float x0 = p.x + r, x1 = p.x + trackW - r, gx = std::floor(x0 + (x1 - x0) * t);
        dl->AddRectFilled(ImVec2(x0 - half, cy - half), ImVec2(x1 + half, cy + half), rgba(255, 255, 255, 0.16f), half);
        dl->AddRectFilled(ImVec2(x0 - half, cy - half), ImVec2(gx + half, cy + half), themeColour(hovered || active ? g_theme.accent2 : g_theme.accent), half);
        dl->AddCircleFilled(ImVec2(gx, cy), r, rgba(255, 255, 255, 1.0f), 24);
    } else {
        const float x0 = p.x + 4.0f * s, x1 = p.x + trackW - 4.0f * s;
        const float half = std::max(1.0f, std::floor(2.0f * s));
        dl->AddRectFilled(ImVec2(x0, cy - half), ImVec2(x1, cy + half), rgba(255, 255, 255, 0.25f));
        const float gx = std::floor(x0 + (x1 - x0) * t);
        dl->AddRectFilled(ImVec2(x0, cy - half), ImVec2(gx, cy + half), rgba(255, 255, 255, 1.0f));
        const float gw = std::floor(4.0f * s), gh = std::floor(9.0f * s);
        dl->AddRectFilled(ImVec2(gx - gw, cy - gh), ImVec2(gx + gw, cy + gh), active || hovered ? themeColour(g_theme.accent) : rgba(255, 255, 255, 1.0f));
    }
    char text[48];
    if (isInt) ImFormatString(text, sizeof(text), format, *static_cast<int*>(value));
    else ImFormatString(text, sizeof(text), format, v);
    ImFont* f = bodyFont();
    const ImVec2 ts = f->CalcTextSizeA(f->FontSize, FLT_MAX, 0.0f, text);
    dl->AddText(f, f->FontSize, ImVec2(std::floor(p.x + width - ts.x), std::floor(cy - ts.y * 0.5f)), ImGui::GetColorU32(ImGuiCol_Text), text);
    if (exchange()) {
        // In the flow of our layout: the value's room as an item, so the label goes after it.
        g_pickHovered = hovered;
        ImGui::SameLine(0.0f, 0.0f);
        ImGui::Dummy(ImVec2(width - trackW, h));
    }
    return changed;
}

// Stadium: a setting per row, its label on the left and its control at the right end. The row lights up under
// the pointer or with the focus. rowBegin draws the label; the control goes at rowControl (controlW wide), then
// rowEnd puts the row's ground under both and returns whether the pointer is on it.
void rowBegin(Row& r, const char* label, const char* note) {
    const float s = g_scale;
    const float w = ImGui::GetContentRegionAvail().x;
    const float h = std::max(42.0f * s, ImGui::GetFrameHeight() + 10.0f * s);
    r.min = ImGui::GetCursorScreenPos();
    r.max = ImVec2(r.min.x + w, r.min.y + h);
    r.controlW = std::floor(std::min(250.0f * s, std::max(120.0f * s, w * 0.46f)));
    g_controlW = r.controlW;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    r.split.Split(dl, 2);
    r.split.SetCurrentChannel(dl, 1);
    ImFont* f = bodyFont();
    const char* end = ImGui::FindRenderedTextEnd(label);
    const float textH = f->CalcTextSizeA(f->FontSize, FLT_MAX, 0.0f, "Ag").y;
    const float right = r.max.x - 14.0f * s - r.controlW - ImGui::GetFrameHeight() - 10.0f * s; // room for the reset arrow
    dl->PushClipRect(r.min, ImVec2(right, r.max.y), true);
    if (note && *note) {
        // OpenTMF cannot do it yet: greyed, the reason small under it.
        ImFont* sf = themeFont(g_theme.fontSmall);
        const float ns = std::floor(sf->FontSize * 0.9f), top = std::floor(r.min.y + (h - textH - ns) * 0.5f);
        dl->AddText(f, f->FontSize, ImVec2(r.min.x + 16.0f * s, top), ImGui::GetColorU32(ImGuiCol_TextDisabled), label, end);
        dl->AddText(sf, ns, ImVec2(r.min.x + 16.0f * s, top + textH), ImGui::GetColorU32(ImGuiCol_TextDisabled), note);
    } else {
        dl->AddText(f, f->FontSize, ImVec2(r.min.x + 16.0f * s, std::floor(r.min.y + (h - textH) * 0.5f)), ImGui::GetColorU32(ImGuiCol_Text), label, end);
    }
    dl->PopClipRect();
}
// The cursor where the reset arrow goes (left of the control), then where the control goes.
void rowReset(const Row& r) {
    const float s = g_scale, fh = ImGui::GetFrameHeight();
    ImGui::SetCursorScreenPos(ImVec2(r.max.x - 14.0f * s - r.controlW - fh - 8.0f * s, std::floor((r.min.y + r.max.y - fh) * 0.5f)));
}

void rowControl(const Row& r, float width) {
    const float s = g_scale, fh = ImGui::GetFrameHeight();
    const float w = width > 0.0f ? width : r.controlW;
    ImGui::SetCursorScreenPos(ImVec2(r.max.x - 14.0f * s - w, std::floor((r.min.y + r.max.y - fh) * 0.5f)));
}

bool rowEnd(Row& r, bool focused) {
    const float s = g_scale;
    const bool hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && ImGui::IsMouseHoveringRect(r.min, r.max);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    r.split.SetCurrentChannel(dl, 0);
    dl->AddRectFilled(r.min, r.max, hovered || focused ? rgba(255, 255, 255, 0.16f) : rgba(20, 32, 38, 0.55f));
    dl->AddRectFilled(r.min, ImVec2(r.max.x, r.min.y + 1.0f), rgba(255, 255, 255, 0.07f));
    r.split.Merge(dl);
    // the next row 3 px under this one (the Dummy adds an item spacing below itself)
    const float h = r.max.y - r.min.y;
    ImGui::SetCursorScreenPos(r.min);
    ImGui::Dummy(ImVec2(r.max.x - r.min.x, std::max(0.0f, h + 3.0f * s - ImGui::GetStyle().ItemSpacing.y)));
    return hovered;
}

// A short list in drawField: our dropdown, or the cycler in Horizon's themes (in Stadium's row: no label).
// Exchange: a setting's label after its control, as ImGui's own widgets have it.
void labelAfter(const char* label) {
    const char* end = ImGui::FindRenderedTextEnd(label);
    if (end == label) return;
    ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label, end);
}

// An on/off switch: a pill with a knob that slides over.
bool toggle(const char* id, bool* value) {
    const float h = ImGui::GetFrameHeight(), w = h * 1.8f;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const bool clicked = ImGui::InvisibleButton(id, ImVec2(w, h));
    if (clicked) *value = !*value;
    ImGuiStorage* storage = ImGui::GetStateStorage();
    const ImGuiID key = ImGui::GetItemID();
    float t = storage->GetFloat(key, *value ? 1.0f : 0.0f);
    t += ((*value ? 1.0f : 0.0f) - t) * std::min(1.0f, ImGui::GetIO().DeltaTime * 14.0f);
    storage->SetFloat(key, t);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const bool hovered = ImGui::IsItemHovered();
    if (stadium()) {
        // Stadium: a square frame with a square knob, filled with the accent when on (Horizon's own switch).
        const float th = std::max(1.0f, 1.5f * g_scale), in = 3.0f * g_scale + th * 0.5f, k = h - in * 2.0f;
        const ImVec4 frame(1.0f, 1.0f, 1.0f, hovered ? 0.55f : 0.38f);
        if (t > 0.0f) draw->AddRectFilled(p, ImVec2(p.x + w, p.y + h), colour(g_accent, t));
        draw->AddRect(p, ImVec2(p.x + w, p.y + h), colour(ImVec4(frame.x + (g_accent.x - frame.x) * t, frame.y + (g_accent.y - frame.y) * t,
                                                                 frame.z + (g_accent.z - frame.z) * t, frame.w + (1.0f - frame.w) * t), 1.0f),
                      0.0f, 0, th);
        const float x = p.x + in + (w - in * 2.0f - k) * t;
        draw->AddRectFilled(ImVec2(x, p.y + in), ImVec2(x + k, p.y + in + k), t > 0.5f ? colour(g_theme.accentInk, 1.0f) : IM_COL32(255, 255, 255, hovered ? 242 : 200));
        return clicked;
    }
    // Exchange's off track is lighter: it sits on its grey cards.
    const ImVec4 off = exchange() ? ImVec4(0.40f, 0.40f, 0.40f, 1.0f) : ImVec4(0.25f, 0.26f, 0.31f, 1.0f);
    const ImVec4 track(off.x + (g_accent.x - off.x) * t, off.y + (g_accent.y - off.y) * t, off.z + (g_accent.z - off.z) * t, 1.0f);
    draw->AddRectFilled(p, ImVec2(p.x + w, p.y + h), colour(track, hovered ? 1.0f : 0.85f), h * 0.5f);
    draw->AddCircleFilled(ImVec2(p.x + h * 0.5f + t * (w - h), p.y + h * 0.5f), h * 0.5f - 3.0f, IM_COL32(255, 255, 255, 240));
    return clicked;
}

// Keeps the next button on this line when it fits, else starts a new line.
void sameLineIfRoom(const char* nextLabel) {
    const float need = ImGui::CalcTextSize(nextLabel).x + ImGui::GetStyle().FramePadding.x * 2.0f + ImGui::GetStyle().ItemSpacing.x;
    ImGui::SameLine();
    if (ImGui::GetContentRegionAvail().x < need) ImGui::NewLine();
}

// A page title with a line of explanation under it (in a window of its own: the line only).
void pageTitle(const char* title, const char* hint) {
    if (!g_inWindow) {
        ImGui::PushFont(g_fontTitle);
        ImGui::TextUnformatted(title);
        ImGui::PopFont();
    }
    ImGui::TextDisabled("%s", hint);
    ImGui::Spacing();
}

// A rounded chip that is either on or off (the filters of the shader page).
bool chip(const char* label, bool on) {
    if (themed()) {
        // The host's chips: square in Stadium, its pill rounding in Exchange; the picked one in accent_deep.
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, stadium() ? 0.0f : std::min(g_theme.radiusPill, ImGui::GetFrameHeight() * 0.5f));
        ImGui::PushStyleColor(ImGuiCol_Button, on ? g_theme.accentDeep : g_theme.button);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, on ? g_theme.accent2 : g_theme.buttonHover);
        ImGui::PushStyleColor(ImGuiCol_Text, on ? g_theme.accentInk : g_theme.text);
    } else {
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, ImGui::GetFrameHeight() * 0.5f);
        ImGui::PushStyleColor(ImGuiCol_Button, on ? ImVec4(g_accent.x, g_accent.y, g_accent.z, 0.85f) : ImVec4(0.16f, 0.17f, 0.21f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, on ? g_accent : ImVec4(0.22f, 0.23f, 0.28f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_Text, on ? ImVec4(0.08f, 0.06f, 0.04f, 1.0f) : ImGui::GetStyle().Colors[ImGuiCol_Text]);
    }
    const bool clicked = ImGui::Button(label);
    ImGui::PopStyleColor(3);
    ImGui::PopStyleVar();
    return clicked;
}

// A yes/no question in the middle of the screen, opened with ImGui::OpenPopup(title).
// True when answered with `yes`.
bool confirm(const char* title, const char* question, const char* yes) {
    bool answered = false;
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(18.0f * g_scale, 14.0f * g_scale));
    if (ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove)) {
        ImGui::TextUnformatted(question);
        ImGui::Spacing();
        if (ImGui::Button(yes, ImVec2(120.0f * g_scale, 0.0f))) {
            answered = true;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.22f, 0.23f, 0.28f, 1.0f));
        if (ImGui::Button("Cancel", ImVec2(120.0f * g_scale, 0.0f)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
        ImGui::PopStyleColor();
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
    return answered;
}

// A short list: our dropdown, or the cycler in OpenTMF's themes (in Stadium's row: no label).
bool pick(const char* label, int* value, const char* const* items, int count) {
    if (stadium()) return cycler(label, value, items, count, ImVec2(g_controlW, ImGui::GetFrameHeight()));
    if (exchange()) {
        const bool changed = cycler(label, value, items, count, ImVec2(ImGui::CalcItemWidth(), ImGui::GetFrameHeight()));
        g_pickHovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled);
        labelAfter(label);
        return changed;
    }
    return ImGui::Combo(label, value, items, count);
}

void noteAfter(const char* note, const char* shorter, bool plain) {
    if (!note || !*note || (stadium() && !plain)) return;
    ImFont* f = themeFont(g_theme.fontSmall);
    const float size = std::floor(ImGui::GetFontSize() * 0.85f);
    const ImVec2 last = ImGui::GetItemRectMax();
    const float right = ImGui::GetCurrentWindow()->WorkRect.Max.x;
    const auto fits = [&](const char* t) { return last.x + 8.0f * g_scale + f->CalcTextSizeA(size, FLT_MAX, 0.0f, t).x <= right; };
    if (!fits(note)) {
        if (std::strcmp(note, kNeedsHost) || !fits(shorter)) return; // the tooltip has it
        note = shorter;
    }
    const ImVec2 at(last.x + 8.0f * g_scale, std::floor(ImGui::GetItemRectMin().y + (ImGui::GetItemRectSize().y - size) * 0.5f));
    ImGui::GetWindowDrawList()->AddText(f, size, at, ImGui::GetColorU32(ImGuiCol_TextDisabled), note);
}

// A slider or list in a panel of switch rows: behind the same empty reset column, as wide as a setting's.
void rowIndent() {
    resetButton(false, "");
    ImGui::SetNextItemWidth(ImGui::CalcItemWidth() - ImGui::GetFrameHeight() - 4.0f);
}

bool switchRow(const char* label, bool* value, const char* tip, const char* note) {
    ImGui::PushID(label);
    bool flipped = false;
    if (stadium()) {
        // A row like a setting's, Off / On on its right.
        static const char* const kOffOn[] = {"Off", "On"};
        Row r;
        rowBegin(r, label, note);
        rowControl(r);
        int v = *value ? 1 : 0;
        ImGui::BeginDisabled(note != nullptr);
        flipped = cycler("##on", &v, kOffOn, 2, ImVec2(r.controlW, ImGui::GetFrameHeight()));
        ImGui::EndDisabled();
        if (flipped) *value = v != 0;
        if (rowEnd(r, ImGui::IsItemFocused())) explain(nullptr, label, tip, note);
        ImGui::PopID();
        return flipped;
    }
    resetButton(false, ""); // the reset column of the settings' rows (empty): the switches line up
    ImGui::BeginDisabled(note != nullptr);
    flipped = toggle("switch", value);
    ImGui::EndDisabled();
    bool hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled);
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    if (note) ImGui::TextDisabled("%s", label);
    else ImGui::TextUnformatted(label);
    hovered |= ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled);
    noteAfter(note);
    if (hovered) explain(nullptr, label, tip, note);
    ImGui::PopID();
    return flipped;
}

bool choiceRow(const char* label, int* value, const char* const* items, int count, const char* tip, const char* note) {
    ImGui::PushID(label);
    bool changed = false;
    if (stadium()) {
        Row r;
        rowBegin(r, label, note);
        rowControl(r);
        ImGui::BeginDisabled(note != nullptr);
        changed = cycler("##choice", value, items, count, ImVec2(r.controlW, ImGui::GetFrameHeight()));
        ImGui::EndDisabled();
        if (rowEnd(r, ImGui::IsItemFocused())) explain(nullptr, label, tip, note);
    } else {
        rowIndent();
        g_pickHovered = false;
        if (note) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::BeginDisabled(note != nullptr);
        changed = pick(label, value, items, count);
        ImGui::EndDisabled();
        if (note) ImGui::PopStyleColor();
        const bool hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) || g_pickHovered;
        noteAfter(note);
        if (hovered) explain(nullptr, label, tip, note);
    }
    ImGui::PopID();
    return changed;
}

namespace {
bool anySlider(const char* label, void* value, bool isInt, float mn, float mx, const char* format, const char* tip, const char* note) {
    ImGui::PushID(label);
    bool changed = false;
    if (stadium()) {
        Row r;
        rowBegin(r, label, note);
        rowControl(r);
        ImGui::BeginDisabled(note != nullptr);
        changed = themeSlider("##v", value, isInt, mn, mx, format, r.controlW);
        ImGui::EndDisabled();
        if (rowEnd(r, ImGui::IsItemFocused() || ImGui::IsItemActive())) explain(nullptr, label, tip, note);
    } else {
        rowIndent();
        g_pickHovered = false;
        if (exchange()) {
            const float w = ImGui::CalcItemWidth();
            ImGui::GetCurrentContext()->NextItemData.ClearFlags();
            ImGui::BeginDisabled(note != nullptr);
            changed = themeSlider("##v", value, isInt, mn, mx, format, w);
            ImGui::EndDisabled();
            g_pickHovered |= ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled);
            if (note) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
            labelAfter(label);
            if (note) ImGui::PopStyleColor();
        } else {
            if (note) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
            ImGui::BeginDisabled(note != nullptr);
            changed = isInt ? ImGui::SliderInt(label, static_cast<int*>(value), static_cast<int>(mn), static_cast<int>(mx), format)
                            : ImGui::SliderFloat(label, static_cast<float*>(value), mn, mx, format);
            ImGui::EndDisabled();
            if (note) ImGui::PopStyleColor();
        }
        const bool hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) || g_pickHovered;
        noteAfter(note);
        if (hovered) explain(nullptr, label, tip, note);
    }
    ImGui::PopID();
    return changed;
}
} // namespace

bool sliderRow(const char* label, float* value, float mn, float mx, const char* format, const char* tip, const char* note) {
    return anySlider(label, value, false, mn, mx, format, tip, note);
}
bool sliderRowInt(const char* label, int* value, int mn, int mx, const char* format, const char* tip, const char* note) {
    return anySlider(label, value, true, static_cast<float>(mn), static_cast<float>(mx), format, tip, note);
}

bool panelOpen(const PanelDef& def) {
    if (!def.foldable) return true;
    auto it = g_panelOpen.find(def.title);
    // Stadium is one long list like Trackmania's: its sections start open.
    return it != g_panelOpen.end() ? it->second : stadium();
}

// Stadium: a section is its head (capitals over a full-width white line, a click folds it) and its rows; no box.
bool stadiumSection(const PanelDef& def) {
    const float s = g_scale;
    const bool open = panelOpen(def);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    ImGui::PushID(def.title.c_str());
    ImGui::Dummy(ImVec2(0.0f, 4.0f * s));
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x, h = 30.0f * s;
    bool hovered = false;
    if (def.foldable) {
        if (ImGui::InvisibleButton("fold", ImVec2(w, h))) g_panelOpen[def.title] = !open;
        hovered = ImGui::IsItemHovered();
    } else {
        ImGui::Dummy(ImVec2(w, h));
    }
    ImFont* f = labelFont();
    const float size = std::floor(f->FontSize * 16.0f / 17.0f + 0.5f);
    const std::string title = upper(def.title.c_str());
    const float spacing = size * 0.06f;
    const float line = std::max(1.0f, std::floor(2.0f * s + 0.5f));
    const float textH = f->CalcTextSizeA(size, FLT_MAX, 0.0f, "Ag").y;
    const float ty = std::floor(p.y + h - line - 3.0f * s - textH);
    spacedText(draw, f, size, ImVec2(p.x, ty), ImGui::GetColorU32(ImGuiCol_Text, hovered ? 1.0f : 0.92f), title, spacing);
    draw->AddRectFilled(ImVec2(p.x, p.y + h - line), ImVec2(p.x + w, p.y + h), rgba(255, 255, 255, 0.85f));
    if (def.marked) {
        // Changed settings inside: a square after the title.
        const float x = p.x + spacedWidth(f, size, title, spacing) + 8.0f * s, d = 3.0f * s, cy = ty + textH * 0.5f;
        draw->AddRectFilled(ImVec2(x, cy - d), ImVec2(x + d * 2.0f, cy + d), colour(g_accent, 1.0f));
    }
    if (def.foldable) {
        // A triangle on the right: pointing down when open.
        const ImVec2 m(p.x + w - 10.0f * s, ty + textH * 0.5f);
        const float a = 5.0f * s;
        const ImU32 c = ImGui::GetColorU32(ImGuiCol_Text, hovered ? 1.0f : 0.7f);
        if (open) draw->AddTriangleFilled(ImVec2(m.x - a, m.y - a * 0.5f), ImVec2(m.x + a, m.y - a * 0.5f), ImVec2(m.x, m.y + a * 0.6f), c);
        else draw->AddTriangleFilled(ImVec2(m.x - a * 0.5f, m.y - a), ImVec2(m.x - a * 0.5f, m.y + a), ImVec2(m.x + a * 0.6f, m.y), c);
    }
    ImGui::Dummy(ImVec2(0.0f, 0.0f));
    // Inside the section's id: the split times and the minimap both have an "Opacity", and one moved the other.
    const bool changed = open && def.body();
    ImGui::PopID();
    return changed;
}

bool panel(const PanelDef& def) {
    if (stadium()) return stadiumSection(def);
    SectionStyle style(def.title.c_str());
    // Exchange: the host's grey card and its label font over a hairline, no colour per part.
    const ImVec4 c = exchange() ? g_theme.text2 : sectionColour(def.title.c_str());
    // (Exchange: a shade darker than the host's card around it, so the groups stand apart.)
    const ImVec4 well(g_theme.surface.x * 0.86f, g_theme.surface.y * 0.86f, g_theme.surface.z * 0.86f, 1.0f);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, exchange() ? well : ImVec4(0.12f, 0.13f, 0.165f, 0.92f));
    ImGui::PushStyleColor(ImGuiCol_Border, exchange() ? ImVec4(0.0f, 0.0f, 0.0f, 0.0f) : ImVec4(1.0f, 1.0f, 1.0f, 0.07f));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, exchange() ? g_theme.radius : 8.0f * g_scale);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.0f * g_scale, 10.0f * g_scale));
    ImGui::BeginChild(def.title.c_str(), ImVec2(0.0f, 0.0f), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_Borders,
                      ImGuiWindowFlags_NoScrollWithMouse); // the wheel scrolls the page, not the (never scrolling) panel
    // Title with a short bar in the group's colour; a foldable panel opens and closes on it.
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float h = titleSize() * 0.8f;
    const bool open = panelOpen(def);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    if (def.foldable) {
        const float w = ImGui::GetContentRegionAvail().x;
        if (ImGui::InvisibleButton("fold", ImVec2(w, h + 2.0f * g_scale))) g_panelOpen[def.title] = !open;
        if (ImGui::IsItemHovered()) draw->AddRectFilled(ImVec2(p.x - 6.0f * g_scale, p.y - 3.0f * g_scale), ImVec2(p.x + w + 6.0f * g_scale, p.y + h + 5.0f * g_scale),
                                                        IM_COL32(255, 255, 255, 12), 5.0f * g_scale);
        // A chevron on the right: pointing down when open.
        const ImVec2 m(p.x + w - 8.0f * g_scale, p.y + h * 0.55f);
        const float a = 4.5f * g_scale;
        const ImU32 chevron = ImGui::GetColorU32(ImGuiCol_TextDisabled);
        if (open) {
            draw->AddTriangleFilled(ImVec2(m.x - a, m.y - a * 0.5f), ImVec2(m.x + a, m.y - a * 0.5f), ImVec2(m.x, m.y + a * 0.6f), chevron);
        } else {
            draw->AddTriangleFilled(ImVec2(m.x - a * 0.5f, m.y - a), ImVec2(m.x - a * 0.5f, m.y + a), ImVec2(m.x + a * 0.6f, m.y), chevron);
        }
    } else {
        ImGui::Dummy(ImVec2(0.0f, h + 2.0f * g_scale));
    }
    ImFont* titleFont = g_fontTitle;
    float titleSize = h, titleX = p.x + 10.0f * g_scale;
    if (exchange()) {
        titleFont = labelFont();
        titleSize = titleFont->FontSize;
        titleX = p.x;
        const float y = std::floor(p.y + h + 3.0f * g_scale) + 0.5f;
        draw->AddLine(ImVec2(p.x, y), ImVec2(p.x + ImGui::GetContentRegionAvail().x, y), colour(g_theme.line, 1.0f));
    } else {
        draw->AddRectFilled(ImVec2(p.x, p.y + h * 0.1f), ImVec2(p.x + 3.0f * g_scale, p.y + h * 0.95f), colour(c, 1.0f), 2.0f);
    }
    draw->AddText(titleFont, titleSize, ImVec2(titleX, p.y + (h - titleSize) * 0.5f), colour(c, 1.0f), def.title.c_str());
    if (def.marked) {
        // Changed settings inside: a dot after the title.
        const float tw = titleFont->CalcTextSizeA(titleSize, FLT_MAX, 0.0f, def.title.c_str()).x;
        draw->AddCircleFilled(ImVec2(titleX + tw + 8.0f * g_scale, p.y + h * 0.55f), 3.0f * g_scale, colour(g_accent, 1.0f));
    }
    bool changed = false;
    if (open) {
        ImGui::Dummy(ImVec2(0.0f, 2.0f * g_scale));
        ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x * (exchange() ? 0.64f : 0.52f)); // Exchange: room for the value beside the track
        changed = def.body();
        ImGui::PopItemWidth();
    }
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(2);
    return changed;
}

// Panels in as many columns as fit (at least `minWidth` each). Each panel goes to the column
// that is shortest so far, so the columns end at about the same height.
bool panelColumns(const std::vector<PanelDef>& panels, float minWidth) {
    if (panels.empty()) return false;
    // Stadium: one long list of rows (two side by side only on a very wide page).
    if (stadium()) minWidth = std::max(minWidth, 520.0f);
    if (exchange()) minWidth *= 1.25f; // its bigger fields and padding
    const float spacing = (stadium() ? 28.0f : 12.0f) * g_scale;
    const float avail = roomWidth();
    const int columns = std::clamp(static_cast<int>((avail + spacing) / (minWidth * g_scale + spacing)), 1, static_cast<int>(panels.size()));
    std::vector<std::vector<int>> stacks(columns);
    std::vector<float> heights(columns, 0.0f);
    for (int i = 0; i < static_cast<int>(panels.size()); i++) {
        const int c = static_cast<int>(std::min_element(heights.begin(), heights.end()) - heights.begin());
        stacks[c].push_back(i);
        heights[c] += (panelOpen(panels[i]) ? panels[i].rows : 0.0f) + 2.5f;
    }
    bool changed = false;
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(spacing * 0.5f, 0.0f));
    if (ImGui::BeginTable("panels", columns, ImGuiTableFlags_SizingStretchSame)) {
        ImGui::TableNextRow();
        for (int c = 0; c < columns; c++) {
            ImGui::TableSetColumnIndex(c);
            for (int i : stacks[c]) {
                changed |= panel(panels[i]);
                ImGui::Dummy(ImVec2(0.0f, spacing * 0.5f));
            }
        }
        ImGui::EndTable();
    }
    ImGui::PopStyleVar();
    return changed;
}

// A page's pointer-sized "pop out" symbol: a frame with an arrow leaving its corner.
void drawPopOutIcon(ImDrawList* draw, ImVec2 min, ImVec2 max, ImU32 c) {
    const float w = max.x - min.x, t = 1.5f * g_scale;
    const ImVec2 a(min.x + w * 0.12f, min.y + w * 0.30f), b(min.x + w * 0.70f, min.y + w * 0.88f);
    draw->AddRect(a, b, c, 2.0f, 0, t);
    draw->AddLine(ImVec2(min.x + w * 0.45f, min.y + w * 0.55f), ImVec2(min.x + w * 0.90f, min.y + w * 0.10f), c, t);
    draw->AddLine(ImVec2(min.x + w * 0.58f, min.y + w * 0.10f), ImVec2(min.x + w * 0.90f, min.y + w * 0.10f), c, t);
    draw->AddLine(ImVec2(min.x + w * 0.90f, min.y + w * 0.10f), ImVec2(min.x + w * 0.90f, min.y + w * 0.42f), c, t);
}

// The pages made of settings rows: Stadium shows the help panel on their right.
bool hasHelp(int id) {
    return id == kCustomize || id == kStudio || id == kPerformance || id == kSettings || id == kVideo;
}

// A page's symbol in its round tab: strokes on a 24 x 24 grid around c, `size` pixels across.
void pageIcon(ImDrawList* dl, int id, ImVec2 c, float size, ImU32 col) {
    const float u = size / 24.0f, t = std::max(1.0f, 2.0f * u);
    auto at = [&](float x, float y) { return ImVec2(c.x + (x - 12.0f) * u, c.y + (y - 12.0f) * u); };
    auto line = [&](float x0, float y0, float x1, float y1) { dl->AddLine(at(x0, y0), at(x1, y1), col, t); };
    auto ring = [&](float x, float y, float r) { dl->AddCircle(at(x, y), r * u, col, 16, t); };
    switch (id) {
        case kShaders: // four tiles: the presets
            for (float y : {3.0f, 14.0f})
                for (float x : {3.0f, 14.0f}) dl->AddRect(at(x, y), at(x + 7.0f, y + 7.0f), col, 0.0f, 0, t);
            break;
        case kCustomize: // three sliders
            line(4, 6, 14, 6), line(18, 6, 20, 6), line(4, 12, 8, 12), line(12, 12, 20, 12), line(4, 18, 16, 18);
            ring(16, 6, 2), ring(10, 12, 2), ring(18, 18, 2);
            break;
        case kStudio: // a panel layout: every setting
            dl->AddRect(at(3, 3), at(21, 21), col, 0.0f, 0, t);
            line(3, 9, 21, 9), line(9, 9, 9, 21);
            break;
        case kMaps: // hills and the sun
            for (ImVec2 v : {at(3, 20), at(9, 11), at(13, 16), at(16, 12), at(21, 20)}) dl->PathLineTo(v);
            dl->PathStroke(col, ImDrawFlags_Closed, t);
            ring(17, 6, 2);
            break;
        case kPerformance: // a gauge
            dl->PathArcTo(at(12, 18), 8.0f * u, IM_PI, 2.0f * IM_PI, 16);
            dl->PathStroke(col, 0, t);
            line(12, 18, 16, 12);
            break;
        case kMisc: // a flag
            line(5, 21, 5, 3);
            for (ImVec2 v : {at(5, 4), at(19, 4), at(15, 9), at(19, 14), at(5, 14)}) dl->PathLineTo(v);
            dl->PathStroke(col, 0, t);
            break;
        case kVideo: // a film camera
            dl->AddRect(at(2, 7), at(15, 17), col, 0.0f, 0, t);
            for (ImVec2 v : {at(15, 10), at(22, 7), at(22, 17), at(15, 14)}) dl->PathLineTo(v);
            dl->PathStroke(col, 0, t);
            break;
        case kPacks: // stacked layers: texture packs
            for (ImVec2 v : {at(12, 3), at(21, 8), at(12, 13), at(3, 8)}) dl->PathLineTo(v);
            dl->PathStroke(col, ImDrawFlags_Closed, t);
            for (ImVec2 v : {at(3, 12.5f), at(12, 17.5f), at(21, 12.5f)}) dl->PathLineTo(v);
            dl->PathStroke(col, 0, t);
            for (ImVec2 v : {at(3, 16.5f), at(12, 21.5f), at(21, 16.5f)}) dl->PathLineTo(v);
            dl->PathStroke(col, 0, t);
            break;
        case kClips: // a film strip
            dl->AddRect(at(3, 4), at(21, 20), col, 0.0f, 0, t);
            line(7, 4, 7, 20), line(17, 4, 17, 20), line(3, 12, 7, 12), line(17, 12, 21, 12);
            break;
        case kSettings: // a cog
            ring(12, 12, 3);
            line(12, 2, 12, 5), line(12, 19, 12, 22), line(2, 12, 5, 12), line(19, 12, 22, 12);
            line(4.9f, 4.9f, 7, 7), line(17, 17, 19.1f, 19.1f), line(4.9f, 19.1f, 7, 17), line(17, 7, 19.1f, 4.9f);
            break;
        default: // About: an i in a circle
            ring(12, 12, 9);
            line(12, 11, 12, 17);
            dl->AddCircleFilled(at(12, 7.5f), 1.4f * u, col, 8);
            break;
    }
}

// Stadium: pages as round icon tabs across the top with a line under them (Trackmania's graphics menu); labels
// under the rings while there is room. Returns the page clicked (-1: none).
int roundTabs(const std::vector<Tab>& list, int active) {
    if (list.empty()) return -1;
    int picked = -1;
    const float s = g_scale;
    const float room = roomWidth();
    const int n = static_cast<int>(list.size());
    const float tabW = std::floor(std::min(108.0f * s, room / n));
    const float ring = std::floor(std::min(54.0f * s, tabW * 0.6f));
    ImFont* lf = labelFont();
    const float ls = std::floor(lf->FontSize * 13.0f / 17.0f + 0.5f);
    const bool labels = tabW >= 64.0f * s;
    const float labelH = labels ? lf->CalcTextSizeA(ls, FLT_MAX, 0.0f, "Ag").y : 0.0f;
    const float tabH = std::floor(12.0f * s + ring + (labels ? 8.0f * s + labelH : 0.0f) + 10.0f * s);
    const float stroke = std::max(1.0f, std::floor(2.0f * s));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float x0 = std::floor(p.x + (room - tabW * n) * 0.5f);
    for (int i = 0; i < n; i++) {
        const Tab& page = list[static_cast<size_t>(i)];
        const ImVec2 a(x0 + tabW * i, p.y), b(a.x + tabW, p.y + tabH);
        ImGui::SetCursorScreenPos(a);
        ImGui::PushID(page.id);
        const bool clicked = ImGui::InvisibleButton("tab", ImVec2(tabW, tabH));
        const bool hovered = ImGui::IsItemHovered();
        ImGui::PopID();
        if (clicked) picked = page.id;
        if (hovered && labels) ImGui::SetTooltip("%s", page.hint);
        else if (hovered) ImGui::SetTooltip("%s: %s", page.title, page.hint);
        const bool on = page.id == active;
        if (on || hovered) dl->AddRectFilled(a, b, rgba(255, 255, 255, on ? 0.14f : 0.07f));
        const ImVec2 c(std::floor(a.x + tabW * 0.5f), std::floor(a.y + 12.0f * s + ring * 0.5f));
        if (on) dl->AddCircleFilled(c, ring * 0.5f, rgba(255, 255, 255, 1.0f), 40);
        else dl->AddCircle(c, ring * 0.5f - stroke * 0.5f, rgba(255, 255, 255, hovered ? 1.0f : 0.85f), 40, stroke);
        pageIcon(dl, page.id, c, ring * 0.444f, on ? rgba(8, 16, 19, 1.0f) : rgba(255, 255, 255, 1.0f));
        if (labels) {
            const std::string text = upper(page.title);
            const float spacing = ls * 0.06f;
            const float w = spacedWidth(lf, ls, text, spacing);
            dl->PushClipRect(a, b, true);
            spacedText(dl, lf, ls, ImVec2(std::floor(c.x - w * 0.5f), std::floor(c.y + ring * 0.5f + 8.0f * s)),
                       themeColour(on || hovered ? g_theme.text : g_theme.text2), text, spacing);
            dl->PopClipRect();
        }
    }
    ImGui::SetCursorScreenPos(p);
    ImGui::Dummy(ImVec2(room, tabH));
    dl->AddRectFilled(ImVec2(p.x, p.y + tabH), ImVec2(p.x + room, p.y + tabH + stroke), rgba(255, 255, 255, 0.5f));
    ImGui::Dummy(ImVec2(0.0f, 4.0f * s));
    return picked;
}

// Stadium's help panel, w wide at the cursor: the setting under the pointer (its name, what it does, its GPU
// cost right now), or the page's own line until one is pointed at.
void helpPanel(float w, const char* title, const char* hint) {
    const float s = g_scale;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float padX = 18.0f * s, padY = 16.0f * s, inner = w - padX * 2.0f, top = std::floor(3.0f * s);
    const bool any = !g_help.title.empty();
    const std::string head = upper(any ? g_help.title.c_str() : title);
    const std::string text = any ? g_help.text : std::string(hint) + "\n\nPoint at a setting to see what it does here.";
    ImFont* tf = g_theme.fontDisplay ? g_theme.fontDisplay : g_fontTitle ? g_fontTitle : ImGui::GetFont();
    const float ts = std::floor(24.0f * g_scale + 0.5f);
    ImFont* bf = bodyFont();
    ImFont* lf = labelFont();
    const float ls = std::floor(lf->FontSize * 12.0f / 17.0f + 0.5f);
    ImFont* sf = themeFont(g_theme.fontSmall);
    const ImVec2 headSize = tf->CalcTextSizeA(ts, FLT_MAX, inner, head.c_str());
    const ImVec2 textSize = text.empty() ? ImVec2(0.0f, 0.0f) : bf->CalcTextSizeA(bf->FontSize, FLT_MAX, inner, text.c_str());
    // What it costs: its effect's GPU time this frame (the Performance page's groups).
    const int group = any ? cost::groupOfSetting(g_help.key.c_str()) : -1;
    char costLine[96] = "";
    int level = 0;
    if (group >= 0) {
        const cost::Times* times = g_gpuTimes ? g_gpuTimes() : nullptr;
        if (!times) {
            std::snprintf(costLine, sizeof(costLine), "Not measured in this game.");
        } else if (times->total <= 0.0f) {
            std::snprintf(costLine, sizeof(costLine), "Measuring...");
        } else {
            const float ms = times->group[group];
            if (ms < 0.005f) {
                std::snprintf(costLine, sizeof(costLine), "Off right now.");
            } else {
                level = ms < 0.25f ? 1 : ms < 0.6f ? 2 : ms < 1.2f ? 3 : 4;
                std::snprintf(costLine, sizeof(costLine), "%.2f ms now at %.0fp", static_cast<double>(ms), static_cast<double>(ImGui::GetIO().DisplaySize.y));
            }
        }
    }
    const float labelH = lf->CalcTextSizeA(ls, FLT_MAX, 0.0f, "Ag").y, smallH = sf->CalcTextSizeA(sf->FontSize, FLT_MAX, 0.0f, "Ag").y;
    const float bar = std::max(3.0f, std::floor(6.0f * s));
    const float costH = group >= 0 ? 14.0f * s + labelH + 6.0f * s + bar + 6.0f * s + smallH : 0.0f;
    const float h = std::floor(top + padY + headSize.y + (text.empty() ? 0.0f : 8.0f * s + textSize.y) + costH + padY);
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), rgba(8, 16, 20, 0.6f));
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + top), themeColour(g_theme.accent));
    const float x = p.x + padX;
    float y = p.y + top + padY;
    dl->AddText(tf, ts, ImVec2(x, y), themeColour(g_theme.text), head.c_str(), nullptr, inner);
    y += headSize.y;
    if (!text.empty()) {
        y += 8.0f * s;
        dl->AddText(bf, bf->FontSize, ImVec2(x, y), themeColour(g_theme.text2), text.c_str(), nullptr, inner);
        y += textSize.y;
    }
    if (group >= 0) {
        y += 14.0f * s;
        spacedText(dl, lf, ls, ImVec2(x, y), themeColour(g_theme.muted), "GPU COST", ls * 0.06f);
        y += labelH + 6.0f * s;
        const float gap = 4.0f * s, segment = (inner - gap * 3.0f) / 4.0f;
        for (int i = 0; i < 4; i++) {
            const float sx = std::floor(x + (segment + gap) * i);
            dl->AddRectFilled(ImVec2(sx, y), ImVec2(std::floor(sx + segment), y + bar), i < level ? themeColour(g_theme.accent) : rgba(255, 255, 255, 0.2f));
        }
        y += bar + 6.0f * s;
        dl->AddText(sf, sf->FontSize, ImVec2(x, y), themeColour(g_theme.muted), costLine);
    }
    ImGui::Dummy(ImVec2(w, h));
}

constexpr float kDense = 0.97f;

// Stadium: the window over the game: the blurred game (Theme::blur) under a dark tint; without the blur, the tint alone.
void glass() {
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    const float y = window->Pos.y;
    const ImVec2 a(window->Pos.x, y), b(window->Pos.x + window->Size.x, window->Pos.y + window->Size.y);
    if (b.y <= a.y) return;
    ImDrawList* dl = window->DrawList;
    dl->PushClipRect(a, b, false);
    if (g_theme.blur) {
        const ImVec2 d = ImGui::GetIO().DisplaySize;
        dl->AddImage(g_theme.blur, a, b, ImVec2(a.x / d.x, a.y / d.y), ImVec2(b.x / d.x, b.y / d.y));
    }
    ImVec4 ground = g_theme.tint.w > 0.0f ? g_theme.tint : ImVec4(6.0f / 255.0f, 12.0f / 255.0f, 16.0f / 255.0f, 0.62f);
    // TMVS always has the blur here. Without it (OpenTMF does not make one yet) the game would show through sharp and
    // the text would be hard to read: as dense as the other themes' windows. Checked every frame.
    if (!g_theme.blur) ground.w = std::max(ground.w, kDense);
    dl->AddRectFilled(a, b, themeColour(ground));
    dl->PopClipRect();
}

// A page's body; in Stadium with room for it, the rows on the left (scrolling) and the help panel on the right.
void withHelp(int id, const char* title, const char* hint, const std::function<void()>& body) {
    const float s = g_scale;
    const float room = roomWidth();
    if (!stadium() || !hasHelp(id) || room < 820.0f * s) {
        g_help.shown = false;
        body();
        return;
    }
    if (g_help.page != id) {
        g_help = Help();
        g_help.page = id;
    }
    const float panelW = std::floor(std::min(340.0f * s, room * 0.32f)), gap = std::floor(24.0f * s);
    const float h = std::max(ImGui::GetContentRegionAvail().y, 320.0f * s);
    g_help.shown = true;
    // A scroll area per page (its own scroll position), without the host card's ground (pushed around our draw).
    ImGui::PushID(id);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    ImGui::BeginChild("tmvsRows", ImVec2(room - panelW - gap, h));
    ImGui::PopStyleColor();
    body();
    ImGui::EndChild();
    ImGui::PopID();
    g_help.shown = false;
    ImGui::SameLine(0.0f, gap);
    ImGui::BeginGroup();
    ImGui::Dummy(ImVec2(0.0f, 4.0f * s));
    helpPanel(panelW, title, hint);
    ImGui::EndGroup();
}

} // namespace ui
} // namespace tmvs
