// TMVS' own widgets (src/menu.cpp) for the menu in OpenTMF: the setting rows, cyclers, sliders, switches, foldable
// panels, the help panel, the page symbols and the round tabs, in the three looks TMVS has. OpenTMF's theme picks the
// look, as Horizon's does for TMVS' pages there (src/modules/hostbridge.cpp themeOf). The shapes are menu.cpp's code;
// what is new is the note of a row OpenTMF cannot do yet.
#pragma once

#include "cost.h"

#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "horizon_plugin.h"
#include "imgui.h"
#include "imgui_internal.h"

namespace tmvs {

// The note of a row OpenTMF has no function or host key for yet.
inline constexpr const char* kNeedsHost = "Not in OpenTMF yet";

namespace ui {

// menu.h Theme. None is Classic: TMVS' menu as it was before the themes.
struct Theme {
    enum Kind : int { None = 0, Stadium = 1, Exchange = 2 };
    int kind = None;
    ImVec4 accent{}, accent2{}, accentDeep{}, accentInk{};
    ImVec4 text{}, text2{}, muted{}, line{};
    ImVec4 surface{}, surface3{}, field{}, fieldBorder{}, button{}, buttonHover{};
    float radiusSm = 0.0f, radius = 0.0f, radiusPill = 0.0f;
    ImFont* fontBody = nullptr;
    ImFont* fontLabel = nullptr;
    ImFont* fontSmall = nullptr;
    ImFont* fontDisplay = nullptr;
    ImTextureID blur = 0;
    ImVec4 tint{};
};

extern Theme g_theme;
extern float g_scale;        // OpenTMF's UI scale (1 at 1080p)
extern ImFont* g_fontTitle;  // headings, preset names
float titleSize();           // its size as drawn (Classic: TMVS' own size, see Frame)
extern const cost::Times* (*g_gpuTimes)(); // this frame's GPU costs; null or returns null: not measured
extern ImVec4 g_accent;      // the theme's accent, TMVS' orange in Classic
extern float g_controlW;     // the open Stadium row's control width
extern bool g_pickHovered;   // the control was under the pointer (its label is the last item)
extern bool g_inWindow;      // the page is in a window of its own: no title

inline bool stadium() { return g_theme.kind == Theme::Stadium; }
inline bool exchange() { return g_theme.kind == Theme::Exchange; }
inline bool themed() { return g_theme.kind != Theme::None; }

// OpenTMF's theme for one draw; with ownStyle also TMVS' ImGui style (menu.cpp themeStyle, setupStyle) while it lives.
// The host's style is back afterwards.
class Frame {
public:
    Frame(const HorizonHostApi* h, bool ownStyle);
    ~Frame();
    Frame(const Frame&) = delete;
    Frame& operator=(const Frame&) = delete;

private:
    bool m_style;
    ImFont* m_title = nullptr;
    float m_titleScale = 1.0f;
    ImGuiStyle m_saved;
};
Theme themeOf(const HorizonStyle* s);

float roomWidth();
ImU32 rgba(int r, int g, int b, float a);
ImU32 colour(const ImVec4& c, float alpha);
ImU32 themeColour(const ImVec4& c, float alpha = 1.0f);
ImVec4 sectionColour(const char* name);
float cardRounding();
ImU32 cardGround(bool hovered);
void cardTag(ImDrawList* draw, ImVec2 a, ImVec2 b, ImU32 ground, const char* tag);
std::string upper(const char* text);

void showTip(const char* text); // a tooltip that wraps
bool resetButton(bool show, const char* tooltipPreset);
bool toggle(const char* id, bool* value);
bool cycler(const char* id, int* value, const char* const* items, int count, ImVec2 size);
bool themeSlider(const char* id, void* value, bool isInt, float mn, float mx, const char* format, float width);
bool pick(const char* label, int* value, const char* const* items, int count);
bool chip(const char* label, bool on);
void sameLineIfRoom(const char* nextLabel);
void labelAfter(const char* label);
void pageTitle(const char* title, const char* hint);
bool confirm(const char* title, const char* question, const char* yes);

// Stadium's setting row. note: what OpenTMF still needs for it, small under the label (nullptr: nothing).
struct Row {
    ImVec2 min, max;
    float controlW = 0.0f;
    ImDrawListSplitter split;
};
void rowBegin(Row& r, const char* label, const char* note = nullptr);
void rowReset(const Row& r);
void rowControl(const Row& r, float width = 0.0f);
bool rowEnd(Row& r, bool focused);
void rowIndent();
// The note after a control in Classic and Exchange, where there is room (the tooltip has it always).
// shorter: taken where the note itself has no room. plain: a plain widget, which has no note of its own in Stadium.
void noteAfter(const char* note, const char* shorter = "Not yet", bool plain = false);

// A setting's explanation: into the help panel while one is shown, else a tooltip.
void explain(const char* key, const char* title, const char* text, const char* note = nullptr);

// Rows of the pages that are not a field of the look. True: changed.
bool switchRow(const char* label, bool* value, const char* tip, const char* note = nullptr);
bool choiceRow(const char* label, int* value, const char* const* items, int count, const char* tip, const char* note = nullptr);
bool sliderRow(const char* label, float* value, float mn, float mx, const char* format, const char* tip, const char* note = nullptr);
bool sliderRowInt(const char* label, int* value, int mn, int mx, const char* format, const char* tip, const char* note = nullptr);

struct PanelDef {
    std::string title;
    float rows;
    std::function<bool()> body;
    bool foldable = false;
    bool marked = false;
};
extern std::map<std::string, bool> g_panelOpen;
bool panelOpen(const PanelDef& def);
bool panelColumns(const std::vector<PanelDef>& panels, float minWidth);

// The Page enum of menu.cpp:1171: these numbers are saved (MenuPage).
enum Page { kShaders, kCustomize, kStudio, kMaps, kPerformance, kSettings, kAbout, kVideo, kPacks, kMisc, kClips, kPageCount };
struct Tab {
    int id;
    const char* title;
    const char* hint;
};
bool hasHelp(int id);
void pageIcon(ImDrawList* dl, int id, ImVec2 c, float size, ImU32 col);
int roundTabs(const std::vector<Tab>& list, int active);
void drawPopOutIcon(ImDrawList* draw, ImVec2 min, ImVec2 max, ImU32 c);
void glass();
void withHelp(int id, const char* title, const char* hint, const std::function<void()>& body);

} // namespace ui
} // namespace tmvs
