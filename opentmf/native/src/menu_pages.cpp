// src/menu.cpp's pages for OpenTMF, with TMVS' own widgets (tmvs_ui.h). Texts, order, ranges and logic are TMVS';
// menu.cpp line numbers in the comments.
#include "menu_pages.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cfloat>
#include <cstring>
#include <map>

#include "horizon_imgui.h"
#include "horizon_ui/ckui.h"
#include "misc.h"
#include "packs.h"
#include "photo.h"
#include "tmvs_ui.h"

namespace tmvs {


namespace {

bool same(const char* a, const char* b) { return !strcmp(a, b); }

const FieldDef* findField(const char* key) {
    const int i = fieldIndex(key);
    return i < 0 ? nullptr : &kFields[i];
}

int indexOf(const FieldDef& f) { return static_cast<int>(&f - kFields); }

bool containsNoCase(const char* text, const char* query) {
    const size_t n = strlen(query);
    if (!n) return true;
    for (; *text; text++) {
        size_t i = 0;
        while (i < n && text[i] && tolower(static_cast<unsigned char>(text[i])) == tolower(static_cast<unsigned char>(query[i]))) i++;
        if (i == n) return true;
    }
    return false;
}

// --- one field as a row (menu.cpp:951 drawFieldRow) ---------------------------------------------------------------
const char* const kSkyModes[] = {"Game sky", "Clear sky + clouds", "Starry night", "Black hole", "Aurora", "Ring world"};
const char* const kPlanetChoices[] = {"None", "Saturn", "Jupiter", "Ice giant", "Exotic"};
const char* const kPlanetViews[] = {"Distant", "Next to the rings", "On the rings"};

struct Choice {
    const char* key;
    const char* const* items;
    int n;
};
const char* const kOffOn[] = {"Off", "On"};
const char* const kSamples[] = {"2x", "4x", "8x"};
const char* const kWaterLooks[] = {"Game", "Calm"};
const char* const kFiltering[] = {"Off", "2x", "4x", "8x", "16x"};
const char* const kDistances[] = {"Full", "1500 m", "1000 m", "700 m", "500 m"};
const char* const kDetails[] = {"Game", "1.5x, roads 3x", "2x, roads 4x", "4x, roads 8x", "Max"};
const char* const kReaches[] = {"Game", "1.5x", "2x", "3x"};
const char* const kQualities[] = {"Low (fast)", "Medium", "High"};
const char* const kCodecs[] = {"Game's AVI", "MP4 (H.264)", "MP4 (HEVC)", "MP4 (AV1)"};
const char* const kEncoders[] = {"Graphics card", "ffmpeg (software)"};
const char* const kSpeeds[] = {"Fast", "Balanced", "Best (slow)"};
const char* const kAspects[] = {"As shot", "2:1", "2.39:1 (cinema)"};
const char* const kFocusModes[] = {"Middle", "Car"};
const char* const kMoons[] = {"Game's", "Black hole", "Off"};
const char* const kLongQualities[] = {"Stepped", "Every cell"};
const char* const kShadowFilters[] = {"Old", "New"};
const char* const kRanges[] = {"SDR (classic)", "SDR (HDR blend)", "HDR10"};

// The dropdowns whose stored value is the choice's index.
const Choice kChoices[] = {
    {"AntiAliasing", kOffOn, 2},      {"RoadSheenFix", kOffOn, 2},       {"ViewDistance", kDistances, 5},
    {"BlockDetail", kDetails, 5},     {"GrassReach", kReaches, 4},       {"Quality", kQualities, 3},
    {"VideoCodec", kCodecs, 4},       {"VideoEncoder", kEncoders, 2},    {"VideoFfmpegPreset", kSpeeds, 3},
    {"VideoAspect", kAspects, 3},     {"DofAutofocus", kFocusModes, 2},  {"EngineMoon", kMoons, 3},
    {"LongShadowQuality", kLongQualities, 2}, {"ShadowFilter", kShadowFilters, 2},
};

float& s_scale = ui::g_scale;

bool confirm(const char* title, const std::string& question, const char* yes) { return ui::confirm(title, question.c_str(), yes); }

// A row's status: the hint OpenTMF needs, a locked state's note.
const char* statusOf(const FieldDef& f) {
    switch (support(f)) {
        case Support::NeedsHost:
        case Support::WaitsHost: return kNeedsHost;
        case Support::Locked: return lockedNote(f);
        default: return nullptr;
    }
}

// Returns true when a setting of the look changed (the caller calls lookEdited, as menu.cpp does).
bool drawFieldRow(MenuContext& m, const FieldDef& f, const char* label, bool enabled = true) {
    if (!supported(f)) return false;
    Config& config = *m.config;
    Look& s = config.settings;
    if (!label) label = f.label;
    const int fi = indexOf(f);
    const FieldId id = static_cast<FieldId>(fi);
    const char* note = statusOf(f);
    const bool locked = support(f) == Support::Locked;
    Look fixed = s; // a locked setting shows OpenTMF's one state; the look (and its share code) keeps its own value
    if (locked) {
        if (lockedValue(f) >= 0.0f) fixed.v[fi][0] = lockedValue(f); // < 0: the look's own value
        enabled = false;
    }
    Look& shown = locked ? fixed : s;
    const bool differs = !locked && !isMachineSetting(f) && differsFromBase(f, s, config.baseline());
    const std::string base = config.basePreset();
    bool changed = false, hovered = false;
    ui::g_pickHovered = false;
    ImGui::PushID(f.key);
    auto reset = [&] {
        for (int c = 0; c < 3; c++) s.v[fi][c] = config.baseline().v[fi][c];
        if (same(f.key, "PlanetType")) s[F_PlanetSize] = config.baseline()[F_PlanetSize];
        changed = true;
    };
    const bool row = ui::stadium();
    const float fh = ImGui::GetFrameHeight();
    ui::Row r;
    if (row) {
        ui::rowBegin(r, label, note);
        if (differs) {
            ui::rowReset(r);
            if (ui::resetButton(true, base.c_str())) reset();
        }
        ui::rowControl(r, f.kind == kColor ? fh * 1.6f : 0.0f);
    } else {
        if (ui::resetButton(differs, base.c_str())) reset();
        ImGui::SetNextItemWidth(ImGui::CalcItemWidth() - fh - 4.0f);
    }
    const float w = row ? r.controlW : ImGui::CalcItemWidth();
    ImGui::BeginDisabled(!enabled);
    const bool grey = note && !row;
    if (grey) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    const Choice* choice = nullptr;
    for (const Choice& c : kChoices) {
        if (same(c.key, f.key)) choice = &c;
    }
    int v = shown.i(id);
    auto slider = [&](void* value, bool isInt, const char* format) {
        if (row || ui::exchange()) {
            const bool moved = ui::themeSlider("##v", value, isInt, f.min, f.max, format, w);
            if (!row) {
                ui::g_pickHovered |= ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled);
                ui::labelAfter(label);
            }
            return moved;
        }
        return isInt ? ImGui::SliderInt(label, static_cast<int*>(value), static_cast<int>(f.min), static_cast<int>(f.max), format)
                     : ImGui::SliderFloat(label, static_cast<float*>(value), f.min, f.max, format);
    };
    if (f.kind == kBool && !same(f.key, "VideoHdr")) { // Dynamic range is a list of three (menu.cpp:981)
        if (row) {
            v = shown.on(id) ? 1 : 0;
            if (ui::cycler("##on", &v, kOffOn, 2, ImVec2(r.controlW, fh))) {
                s[id] = v ? 1.0f : 0.0f;
                changed = true;
            }
        } else {
            bool on = shown.on(id);
            if (ui::toggle("##on", &on)) {
                s[id] = on ? 1.0f : 0.0f;
                changed = true;
            }
            hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled);
            ImGui::SameLine();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(label);
        }
    } else if (f.kind == kColor) {
        changed |= ImGui::ColorEdit3(row ? "##colour" : label, shown.v[fi],
                                     row ? ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel : ImGuiColorEditFlags_NoInputs);
    } else if (same(f.key, "VideoHdr")) {
        int pick = !s.on(F_VideoOwnFrames) ? 0 : (s.on(F_VideoHdr) && s.i(F_VideoCodec) >= 2 && s.on(F_Video10Bit)) ? 2 : 1;
        if (ui::pick(label, &pick, kRanges, 3)) {
            s[F_VideoOwnFrames] = pick > 0 ? 1.0f : 0.0f;
            s[F_VideoHdr] = pick == 2 ? 1.0f : 0.0f;
            if (pick == 2) {
                if (s.i(F_VideoCodec) < 2) s[F_VideoCodec] = 2.0f; // HDR10 needs HEVC or AV1
                s[F_Video10Bit] = 1.0f;
            }
            changed = true;
        }
    } else if (same(f.key, "MSAASamples")) {
        int pick = v >= 8 ? 2 : (v >= 4 ? 1 : 0);
        if (ui::pick(label, &pick, kSamples, 3)) {
            s[id] = static_cast<float>(2 << pick);
            changed = true;
        }
    } else if (same(f.key, "WaterLook")) {
        int pick = v == 0 ? 0 : 1;
        if (ui::pick(label, &pick, kWaterLooks, 2)) {
            s[id] = pick ? 3.0f : 0.0f;
            changed = true;
        }
    } else if (same(f.key, "TextureFiltering")) {
        int pick = v >= 16 ? 4 : (v >= 8 ? 3 : (v >= 4 ? 2 : (v >= 2 ? 1 : 0)));
        if (ui::pick(label, &pick, kFiltering, 5)) {
            s[id] = pick ? static_cast<float>(1 << pick) : 0.0f;
            changed = true;
        }
    } else if (same(f.key, "SkyMode")) {
        if (ui::pick(label, &v, kSkyModes, 6)) {
            s[id] = static_cast<float>(v);
            applySkyDefaults(s, v);
            changed = true;
        }
    } else if (same(f.key, "PlanetType")) {
        int pick = s[F_PlanetSize] > 0.0f ? v + 1 : 0;
        if (ui::pick(label, &pick, kPlanetChoices, 5)) {
            if (pick == 0) {
                s[F_PlanetSize] = 0.0f;
            } else {
                s[id] = static_cast<float>(pick - 1);
                if (s[F_PlanetSize] <= 0.0f) s[F_PlanetSize] = 1.0f;
            }
            changed = true;
        }
    } else if (same(f.key, "PlanetView")) {
        if (ui::pick(label, &v, kPlanetViews, 3)) {
            s[id] = static_cast<float>(v);
            if (v == 2 && s.i(F_SkyMode) == 5) applyOnTheRings(s);
            changed = true;
        }
    } else if (choice) {
        if (ui::pick(label, &v, choice->items, choice->n)) {
            s[id] = static_cast<float>(v);
            changed = true;
        }
    } else if (f.kind == kInt) {
        if (slider(&v, true, "%d")) {
            s[id] = static_cast<float>(v);
            changed = true;
        }
    } else {
        const char* format = same(f.key, "TargetFPS") || same(f.key, "VideoShutter") ? "%.0f"
                             : same(f.key, "VideoBitrate")                          ? (s[id] <= 0.0f ? "Auto" : "%.1f")
                                                                                     : "%.2f";
        changed |= slider(&shown.v[fi][0], false, format);
    }
    if (grey) ImGui::PopStyleColor();
    ImGui::EndDisabled();
    if (row) {
        hovered = ui::rowEnd(r, ImGui::IsItemFocused() || ImGui::IsItemActive());
    } else {
        hovered |= ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) || ui::g_pickHovered;
        ui::noteAfter(note);
    }
    if (hovered) ui::explain(f.key, label, f.tip, note);
    ImGui::PopID();
    if (!changed) return false;
    config.markDirty();
    return !isMachineSetting(f);
}

bool drawKey(MenuContext& m, const char* key, const char* label = nullptr) {
    const FieldDef* f = findField(key);
    if (!f || !isRelevant(*f, m.config->settings)) return false;
    // menu.cpp:942 drawField: the ghost's colour waits for its switch
    const bool off = (same(key, "GhostColor") || same(key, "GhostVisibility")) && !m.config->settings.on(F_GhostTint);
    return drawFieldRow(m, *f, label, !off);
}

using Entries = std::vector<std::pair<const char*, const char*>>;
using Panels = std::vector<ui::PanelDef>;

// menu.cpp:1979 settingsPanel: a panel with the rows this game can do and the current choices use.
ui::PanelDef settingsPanel(MenuContext& m, const char* title, const Entries& entries) {
    float rows = 0.0f;
    for (const auto& e : entries) {
        const FieldDef* f = findField(e.first);
        if (f && supported(*f) && isRelevant(*f, m.config->settings)) rows += 1.0f;
    }
    return {title, rows, [&m, entries] {
                bool look = false;
                for (const auto& e : entries) look |= drawKey(m, e.first, e.second);
                return look;
            }};
}
void dropEmpty(Panels& panels) {
    panels.erase(std::remove_if(panels.begin(), panels.end(), [](const ui::PanelDef& p) { return p.rows <= 0.0f; }), panels.end());
}

void edited(MenuContext& m, bool look) {
    if (look) m.config->lookEdited();
}

// A value of the Misc and Clips pages, plain widgets as there: saved under its key, needs OpenTMF.
struct Greyed {
    Greyed() { ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled)); }
    ~Greyed() { ImGui::PopStyleColor(); }
};
void hostTip(const char* tip) {
    const bool hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled);
    ui::noteAfter(kNeedsHost, "Not yet", true);
    if (hovered) ui::showTip((tip ? std::string(tip) + "\n\n" + kNeedsHost : std::string(kNeedsHost)).c_str());
}
bool hostSwitch(MenuContext& m, const char* key, const char* label, bool fallback, const char* tip) {
    bool v = m.config->value(key, fallback ? 1.0f : 0.0f) != 0.0f, changed;
    {
        Greyed grey;
        changed = ImGui::Checkbox(label, &v);
    }
    if (changed) m.config->setValue(key, v ? 1.0f : 0.0f);
    hostTip(tip);
    return v;
}

void hostSlider(MenuContext& m, const char* key, const char* label, float fallback, float lo, float hi, const char* format, const char* tip) {
    float v = m.config->value(key, fallback);
    bool changed;
    {
        Greyed grey;
        changed = ImGui::SliderFloat(label, &v, lo, hi, format);
    }
    if (changed) m.config->setValue(key, v);
    hostTip(tip);
}

void hostSliderInt(MenuContext& m, const char* key, const char* label, int fallback, int lo, int hi, const char* format, const char* tip) {
    int v = static_cast<int>(m.config->value(key, static_cast<float>(fallback)));
    bool changed;
    {
        Greyed grey;
        changed = ImGui::SliderInt(label, &v, lo, hi, format);
    }
    if (changed) m.config->setValue(key, static_cast<float>(std::clamp(v, lo, hi)));
    hostTip(tip);
}

void hostCombo(MenuContext& m, const char* key, const char* label, int fallback, const char* const* items, int n, const char* tip) {
    int v = std::clamp(static_cast<int>(m.config->value(key, static_cast<float>(fallback))), 0, n - 1);
    bool changed;
    {
        Greyed grey;
        changed = ImGui::Combo(label, &v, items, n);
    }
    if (changed) m.config->setValue(key, static_cast<float>(v));
    hostTip(tip);
}
// A list whose stored value is not the choice's index (seconds, pixels, frames per second).
void hostValues(MenuContext& m, const char* key, const char* label, int fallback, const char* const* items, const int* values, int n, const char* tip) {
    const int stored = static_cast<int>(m.config->value(key, static_cast<float>(fallback)));
    int v = n - 1;
    while (v > 0 && values[v - 1] >= stored) v--;
    bool changed;
    {
        Greyed grey;
        changed = ImGui::Combo(label, &v, items, n);
    }
    if (changed) m.config->setValue(key, static_cast<float>(values[v]));
    hostTip(tip);
}

// The same as a setting's row (the photo mode panel).
bool photoSwitch(MenuContext& m, const char* key, const char* label, bool fallback, const char* tip, const char* note = kNeedsHost) {
    bool v = m.config->value(key, fallback ? 1.0f : 0.0f) != 0.0f;
    if (ui::switchRow(label, &v, tip, note)) m.config->setValue(key, v ? 1.0f : 0.0f);
    return v;
}

// Explorer for a folder, the browser for a page (Windows, as TMVS). Elsewhere the text is copied and the tooltip says so.
void openButton(MenuContext& m, const char* label, const std::string& target, const char* tip) {
    static std::string s_copied;
    static double s_at = -10.0;
    const bool pressed = ImGui::Button(label);
    const bool hovered = ImGui::IsItemHovered();
    if (pressed && !(m.open && m.open(target))) {
        ImGui::SetClipboardText(target.c_str());
        s_copied = target;
        s_at = ImGui::GetTime();
    }
    if (!hovered) return;
    if (s_copied == target && ImGui::GetTime() - s_at < 3.0) ImGui::SetTooltip("Copied: %s", target.c_str());
    else if (!m.open) ImGui::SetTooltip("Copies %s", target.c_str());
    else if (tip) ImGui::SetTooltip("%s", tip);
}

// --- confirm and save dialogs (menu.cpp:1384 confirm, 1629 savePresetPopup) -----------------------------------------
std::map<std::string, std::string> g_descriptions; // your presets' lines, read when the card is drawn

void savePresetPopup(MenuContext& m) {
    static char name[48] = "";
    static char description[160] = "";
    static std::string s_error;
    if (ImGui::BeginPopup("save preset")) {
        ImGui::TextUnformatted("Save preset");
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(360.0f * s_scale);
        bool enter = ImGui::InputTextWithHint("##name", "name", name, sizeof(name), ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SetNextItemWidth(360.0f * s_scale);
        enter |= ImGui::InputTextWithHint("##description", "Description (optional)", description, 141, ImGuiInputTextFlags_EnterReturnsTrue);
        if (m.canPicture) ImGui::TextDisabled("The current game view becomes its picture.");
        else ImGui::TextDisabled("No picture: not in OpenTMF yet."); // an OpenTMF without capture_view
        if (ImGui::Button("Save") || enter) {
            if (m.config->saveUserPreset(name, description)) {
                g_descriptions.erase(sanitizeName(name));
                name[0] = '\0';
                description[0] = '\0';
                s_error.clear();
                ImGui::CloseCurrentPopup();
            } else {
                s_error = "Use another name.";
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
        if (!s_error.empty()) ImGui::TextDisabled("%s", s_error.c_str());
        ImGui::EndPopup();
    }
}

// --- preset cards (menu.cpp:1409-1695) --------------------------------------------------------------------------------
struct LookInfo {
    int cost = 2;
    bool night = false, weather = false;
    ImVec4 sky, sun;
};

LookInfo describeLook(const Look& s) {
    LookInfo info;
    float c = 0.0f;
    if (s[F_GodRays] > 0.0f) c += 3.0f;
    if (s[F_VolumetricLight] > 0.0f) c += 2.0f;
    if (s[F_VolumetricClouds] > 0.0f) c += 2.0f;
    if (s[F_GlobalIllumination] > 0.0f) c += 1.5f;
    if (s[F_Reflections] > 0.0f) c += 1.5f;
    if (s[F_Rain] > 0.0f || s[F_Snow] > 0.0f) c += 1.5f;
    if (s[F_LongShadows] > 0.0f) c += 1.0f;
    if (s[F_DepthOfField] > 0.0f || s[F_MotionBlur] > 0.0f) c += 1.0f;
    if (s.i(F_Quality) >= 2) c += 1.0f;
    info.cost = c < 4.0f ? 1 : (c < 8.0f ? 2 : 3);
    const int sky = s.i(F_SkyMode);
    info.night = (sky >= 2 && sky <= 5) || s[F_SkyNight] > 0.3f;
    info.weather = s[F_Rain] > 0.0f || s[F_Snow] > 0.0f || s[F_Wetness] > 0.5f;
    info.sky = ImVec4(s.v[F_SkyColor][0] * 0.6f, s.v[F_SkyColor][1] * 0.6f, s.v[F_SkyColor][2] * 0.6f, 1.0f);
    info.sun = ImVec4(s.v[F_SunColor][0] * 0.45f, s.v[F_SunColor][1] * 0.45f, s.v[F_SunColor][2] * 0.45f, 1.0f);
    if (info.night) info.sky = ImVec4(0.05f, 0.06f, 0.14f, 1.0f);
    return info;
}

std::map<std::string, std::pair<LookInfo, double>> g_looks;

const LookInfo& lookInfo(MenuContext& m, const std::string& name) {
    Config& config = *m.config;
    auto it = g_looks.find(name);
    const bool own = config.isUserPreset(name);
    if (it != g_looks.end() && (!own || ImGui::GetTime() - it->second.second < 3.0)) return it->second.first;
    Look s = config.settings;
    config.namedSettings(name, s);
    LookInfo info = describeLook(s);
    const int b = builtInIndex(name);
    if (b >= 0 && name == kBuiltIn[b].name) info.cost = kBuiltIn[b].cost;
    g_looks[name] = {info, ImGui::GetTime()};
    return g_looks[name].first;
}

const std::string& description(MenuContext& m, const std::string& name) {
    auto it = g_descriptions.find(name);
    if (it == g_descriptions.end()) it = g_descriptions.emplace(name, m.config->presetDescription(name)).first;
    return it->second;
}

struct CardState {
    std::string hovered, resting;
    double restingSince = 0.0;
};
CardState g_cards;

using ui::colour;

bool presetCard(MenuContext& m, const std::string& name, bool active, float width) {
    Config& config = *m.config;
    const LookInfo& info = lookInfo(m, name);
    const float imageH = width * 9.0f / 16.0f;
    const float pad = 8.0f * s_scale;
    const float textH = ImGui::GetFontSize() * 2.0f + pad * 2.0f;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const ImVec2 q(p.x + width, p.y + imageH + textH);
    ImGui::PushID(name.c_str());
    const bool clicked = ImGui::InvisibleButton("card", ImVec2(width, imageH + textH));
    const bool hovered = ImGui::IsItemHovered();
    const float rounding = ui::cardRounding();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(p, q, ui::cardGround(hovered), rounding);
    const ImVec2 imageEnd(q.x, p.y + imageH);
    const ImTextureID texture = m.picture ? m.picture(name) : ImTextureID{};
    if (texture) {
        draw->AddImageRounded(texture, p, imageEnd, ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, rounding, ImDrawFlags_RoundCornersTop);
    } else {
        draw->AddRectFilledMultiColor(ImVec2(p.x, p.y + rounding), imageEnd, colour(info.sky, 1.0f), colour(info.sky, 1.0f), colour(info.sun, 1.0f),
                                      colour(info.sun, 1.0f));
        draw->AddRectFilled(p, ImVec2(q.x, p.y + rounding + 1.0f), colour(info.sky, 1.0f), rounding, ImDrawFlags_RoundCornersTop);
        const char* none = "No picture yet";
        const ImVec2 size = ImGui::CalcTextSize(none);
        draw->AddText(ImVec2(p.x + (width - size.x) * 0.5f, p.y + (imageH - size.y) * 0.5f), IM_COL32(255, 255, 255, 110), none);
    }
    const float fade = imageH * 0.45f;
    draw->AddRectFilledMultiColor(ImVec2(p.x, imageEnd.y - fade), imageEnd, IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 190),
                                  IM_COL32(0, 0, 0, 190));
    ImGui::PushFont(ui::g_fontTitle);
    draw->AddText(ImVec2(p.x + pad, imageEnd.y - ImGui::GetFontSize() - pad * 0.7f), IM_COL32_WHITE, name.c_str());
    ImGui::PopFont();
    const float dot = 3.2f * s_scale, gap = 9.0f * s_scale;
    const ImVec2 badge(q.x - pad - gap * 3.0f - 4.0f * s_scale, p.y + pad);
    draw->AddRectFilled(badge, ImVec2(q.x - pad, badge.y + gap + 6.0f * s_scale), IM_COL32(0, 0, 0, 150), gap);
    for (int i = 0; i < 3; i++) {
        const ImVec2 c(badge.x + 2.0f * s_scale + gap * (static_cast<float>(i) + 0.5f) + 2.0f * s_scale, badge.y + (gap + 6.0f * s_scale) * 0.5f);
        draw->AddCircleFilled(c, dot, i < info.cost ? colour(ui::g_accent, 1.0f) : IM_COL32(255, 255, 255, 85));
    }
    if (hovered) g_cards.hovered = name;
    if (hovered && !active && config.hoverPreview && g_cards.resting == name && ImGui::GetTime() - g_cards.restingSince > 0.3) {
        config.previewPreset = name;
    }
    const bool live = config.previewPreset == name;
    if (active || live) {
        const char* tag = active ? "ACTIVE" : "PREVIEW";
        const ImVec2 size = ImGui::CalcTextSize(tag);
        const ImVec2 a(p.x + pad, p.y + pad), b(a.x + size.x + 12.0f * s_scale, a.y + size.y + 4.0f * s_scale);
        ui::cardTag(draw, a, b, active ? colour(ui::themed() ? ui::g_theme.accentDeep : ui::g_accent, 1.0f) : IM_COL32(60, 170, 255, 230), tag);
    }
    const int b = builtInIndex(name);
    const std::string line = b >= 0 ? std::string() : description(m, name);
    const char* blurb = b >= 0 ? kBuiltIn[b].blurb : (line.empty() ? "Right-click to add a description." : line.c_str());
    const ImVec4 clip(p.x + pad, imageEnd.y + pad, q.x - pad, q.y - pad * 0.5f);
    draw->AddText(nullptr, 0.0f, ImVec2(clip.x, clip.y), ImGui::GetColorU32(ImGuiCol_TextDisabled), blurb, nullptr, width - pad * 2.0f, &clip);
    if (active) draw->AddRect(p, q, colour(ui::g_accent, 1.0f), rounding, 0, 2.0f * s_scale);
    else if (hovered) draw->AddRect(p, q, IM_COL32(255, 255, 255, 90), rounding, 0, 1.5f * s_scale);

    bool editDescription = false, askDelete = false;
    if (ImGui::BeginPopupContextItem("card")) {
        static const char* const kMoods[] = {"Use on day maps", "Use on sunset maps", "Use on night maps"};
        for (int i = 0; i < static_cast<int>(Mood::Count); i++) {
            if (ImGui::MenuItem(kMoods[i], nullptr, config.moodPreset[i] == name)) {
                config.moodPreset[i] = name;
                config.autoMood = true;
                if (static_cast<int>(config.mood) == i) config.selectPreset(name);
                config.resumeMoodPresets();
                config.markDirty();
            }
        }
        if (config.isUserPreset(name)) {
            ImGui::Separator();
            if (ImGui::MenuItem("Edit description")) editDescription = true;
            if (ImGui::MenuItem("Update picture", nullptr, false, active && m.canPicture)) config.requestPicture(name);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                if (!m.canPicture) ImGui::SetTooltip("%s: a picture of the game view.", kNeedsHost);
                else if (!active) ImGui::SetTooltip("Apply the preset first to update its picture.");
            }
            if (ImGui::MenuItem("Delete")) askDelete = true;
        }
        ImGui::EndPopup();
    }
    if (askDelete) ImGui::OpenPopup("Delete preset?");
    if (confirm("Delete preset?", "Delete \"" + name + "\"? This can't be undone.", "Delete")) {
        config.deleteUserPreset(name);
        g_descriptions.erase(name);
    }
    static char s_description[160] = "";
    if (editDescription) {
        snprintf(s_description, sizeof(s_description), "%s", description(m, name).c_str());
        ImGui::OpenPopup("describe");
    }
    if (ImGui::BeginPopup("describe")) {
        ImGui::Text("Description of %s", name.c_str());
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(360.0f * s_scale);
        const bool enter = ImGui::InputTextWithHint("##description", "Description", s_description, 141, ImGuiInputTextFlags_EnterReturnsTrue);
        if (ImGui::Button("Save") || enter) {
            config.setPresetDescription(name, s_description);
            g_descriptions.erase(name);
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::PopID();
    return clicked;
}

void addCard(float width) {
    const float pad = 8.0f * s_scale;
    const float h = width * 9.0f / 16.0f + ImGui::GetFontSize() * 2.0f + pad * 2.0f;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    if (ImGui::InvisibleButton("add", ImVec2(width, h))) ImGui::OpenPopup("save preset");
    const bool hovered = ImGui::IsItemHovered();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImU32 line = hovered ? colour(ui::g_accent, 1.0f) : IM_COL32(255, 255, 255, 70);
    draw->AddRect(p, ImVec2(p.x + width, p.y + h), line, ui::cardRounding(), 0, 1.5f * s_scale);
    const ImVec2 c(p.x + width * 0.5f, p.y + h * 0.42f);
    const float arm = 14.0f * s_scale;
    draw->AddLine(ImVec2(c.x - arm, c.y), ImVec2(c.x + arm, c.y), line, 3.0f * s_scale);
    draw->AddLine(ImVec2(c.x, c.y - arm), ImVec2(c.x, c.y + arm), line, 3.0f * s_scale);
    const char* label = "New preset";
    const ImVec2 size = ImGui::CalcTextSize(label);
    draw->AddText(ImVec2(c.x - size.x * 0.5f, c.y + arm + 10.0f * s_scale), line, label);
}

template <typename Draw>
void cardGrid(int count, Draw drawCard) {
    const float spacing = 12.0f * s_scale;
    const float avail = ui::roomWidth();
    const int columns = std::max(1, static_cast<int>((avail + spacing) / (215.0f * s_scale + spacing)));
    const float width = std::floor((avail - spacing * static_cast<float>(columns - 1)) / static_cast<float>(columns));
    for (int i = 0; i < count; i++) {
        if (i % columns != 0) ImGui::SameLine(0.0f, spacing);
        drawCard(i, width);
        if (i % columns == columns - 1 || i == count - 1) ImGui::Dummy(ImVec2(0.0f, spacing * 0.25f));
    }
}

enum Filter { kAll, kDay, kNight, kWeather, kLight, kFilterCount };

bool passes(int filter, const LookInfo& info) {
    switch (filter) {
        case kDay: return !info.night;
        case kNight: return info.night;
        case kWeather: return info.weather;
        case kLight: return info.cost == 1;
        default: return true;
    }
}

bool chip(MenuContext&, const char* label, bool on) { return ui::chip(label, on); }

// The LUT panel (menu.cpp:1997 lutPanel).
ui::PanelDef lutPanel(MenuContext& m) {
    return {"Colour look (LUT)", 3.0f, [&m] {
                Config& config = *m.config;
                static const char* const kLookTip = "3D .cube files in the LUT folder, applied after the preset's own colours.";
                auto lookList = [&](const char* id) {
                    if (ImGui::BeginCombo(id, config.lutFile.empty() ? "None" : config.lutFile.c_str())) {
                        if (ImGui::Selectable("None", config.lutFile.empty())) {
                            config.lutFile.clear();
                            config.markDirty();
                        }
                        for (const std::string& name : m.luts) {
                            if (ImGui::Selectable(name.c_str(), name == config.lutFile)) {
                                config.lutFile = name;
                                config.markDirty();
                            }
                        }
                        ImGui::EndCombo();
                    }
                };
                if (ui::stadium()) {
                    ui::Row r;
                    ui::rowBegin(r, "Look");
                    ui::rowControl(r);
                    ImGui::SetNextItemWidth(r.controlW);
                    lookList("##look");
                    if (ui::rowEnd(r, ImGui::IsItemFocused())) ui::explain(nullptr, "Colour look", kLookTip);
                    if (!config.lutFile.empty()) {
                        ui::rowBegin(r, "Amount");
                        ui::rowControl(r);
                        if (ui::themeSlider("##amount", &config.lutAmount, false, 0.0f, 1.0f, "%.2f", r.controlW)) config.markDirty();
                        if (ui::rowEnd(r, ImGui::IsItemFocused() || ImGui::IsItemActive()))
                            ui::explain(nullptr, "Look amount", "How much of the colour look is applied.");
                    }
                } else {
                    lookList("Look");
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", kLookTip);
                    if (!config.lutFile.empty() && ImGui::SliderFloat("Amount", &config.lutAmount, 0.0f, 1.0f, "%.2f")) config.markDirty();
                }
                openButton(m, "Open LUT folder", m.dataFolder + "/luts", "New files show up after a restart of OpenTMF.");
                return false;
            }};
}

// --- Video export presets (menu.cpp:2631) ---------------------------------------------------------------------------------
struct VideoPreset {
    const char* name;
    const char* tip;
    void (*apply)(Look& s);
    bool (*matches)(const Look& s);
};
void videoFormat(Look& s, float codec, float quality, float tenBit, float bitrate, float grain) {
    s[F_VideoCodec] = codec;
    s[F_VideoQuality] = quality;
    s[F_Video10Bit] = tenBit;
    s[F_VideoBitrate] = bitrate;
    s[F_VideoGrain] = grain;
    s[F_VideoHdr] = 0.0f;
    s[F_VideoEncoder] = 0.0f;
}
const VideoPreset kVideoPresets[] = {
    {"YouTube", "H.264, quality 80, half grain: close to the source and clean after YouTube's encode. Shoot at 1440p or more for a higher YouTube bitrate.",
     [](Look& s) { videoFormat(s, 1, 80, 0, 0, 0.5f); },
     [](const Look& s) { return s.i(F_VideoCodec) == 1 && s.i(F_VideoQuality) == 80 && s[F_VideoBitrate] <= 0.0f && s[F_VideoGrain] == 0.5f; }},
    {"Best", "H.264, quality 92, half grain: the most detail at a sensible file size. Presets use the graphics card's encoder; with AMD or Intel set Video encoder to ffmpeg afterwards.",
     [](Look& s) { videoFormat(s, 1, 92, 0, 0, 0.5f); },
     [](const Look& s) { return s.i(F_VideoCodec) == 1 && s.i(F_VideoQuality) == 92 && s[F_VideoBitrate] <= 0.0f && s[F_VideoGrain] == 0.5f; }},
    {"Editing", "H.264, quality 92, full grain: smooth to edit and grade. Large files.", [](Look& s) { videoFormat(s, 1, 92, 0, 0, 1.0f); },
     [](const Look& s) { return s.i(F_VideoCodec) == 1 && s.i(F_VideoQuality) == 92 && s[F_VideoBitrate] <= 0.0f && s[F_VideoGrain] == 1.0f; }},
    {"Small", "HEVC 10-bit, quality 70: about two thirds of the YouTube file size, no bands in the sky. Harder to edit.",
     [](Look& s) { videoFormat(s, 2, 70, 1, 0, 0.3f); },
     [](const Look& s) {
         return s.i(F_VideoCodec) == 2 && s.on(F_Video10Bit) && s.i(F_VideoQuality) == 70 && s[F_VideoBitrate] <= 0.0f && !s.on(F_VideoHdr);
     }},
    {"Discord", "H.264 at 8 Mbit/s, little grain: 10 seconds fit Discord's 10 MB. Shoot at 1080p or less.",
     [](Look& s) { videoFormat(s, 1, 62, 0, 8.0f, 0.2f); },
     [](const Look& s) { return s.i(F_VideoCodec) == 1 && s[F_VideoBitrate] > 7.9f && s[F_VideoBitrate] < 8.1f; }},
    {"HDR10", "HEVC 10-bit HDR10, quality 85: lights above white stay bright on an HDR screen.",
     [](Look& s) {
         videoFormat(s, 2, 85, 1, 0, 0.3f);
         s[F_VideoOwnFrames] = 1.0f;
         s[F_VideoHdr] = 1.0f;
     },
     [](const Look& s) { return s.i(F_VideoCodec) >= 2 && s.on(F_Video10Bit) && s.on(F_VideoHdr) && s.on(F_VideoOwnFrames); }},
};
const VideoPreset kVideoLooks[] = {
    {"Replay", "The game's look: motion blur over the whole frame (360), no crop.",
     [](Look& s) {
         s[F_VideoShutter] = 360.0f;
         s[F_VideoAspect] = 0.0f;
     },
     [](const Look& s) { return s[F_VideoShutter] >= 359.0f && s.i(F_VideoAspect) == 0; }},
    {"Cinema", "Film shutter (180), lens depth of field and a 2.39:1 picture. Raise Depth of field in Customize for the blur.",
     [](Look& s) {
         s[F_VideoOwnFrames] = 1.0f;
         s[F_VideoShutter] = 180.0f;
         s[F_VideoLensDof] = 1.0f;
         s[F_VideoAspect] = 2.0f;
     },
     [](const Look& s) { return s[F_VideoShutter] > 179.0f && s[F_VideoShutter] < 181.0f && s.i(F_VideoAspect) == 2 && s.on(F_VideoLensDof); }},
};
void videoPresetRow(MenuContext& m, const VideoPreset* presets, size_t count) {
    for (size_t i = 0; i < count; i++) {
        if (i) ImGui::SameLine();
        if (chip(m, presets[i].name, presets[i].matches(m.config->settings))) {
            presets[i].apply(m.config->settings);
            m.config->markDirty();
        }
        if (ImGui::IsItemHovered()) ui::showTip(presets[i].tip);
    }
}

} // namespace

// --- what OpenTMF can do ----------------------------------------------------------------------------------------------

namespace {
// One state in OpenTMF (PLUGIN-API 8.6, and D3D9 hook workarounds OpenTMF does not need): value and note.
struct LockedField {
    const char* key;
    float value;
    const char* note;
};
const LockedField kLocked[] = {
    {"BlockDetail", 4.0f, "OpenTMF draws full detail."},       // Max
    {"GrassReach", 3.0f, "OpenTMF draws all grass."},          // 3x
    {"DisableGameFX", 1.0f, "OpenTMF has no game FX."},
    {"ReadableGameDepth", 1.0f, "OpenTMF reads its own depth."},
    {"DisableGameMSAA", 1.0f, "OpenTMF has no game MSAA."},
    {"GameGBuffer", 1.0f, "OpenTMF has its own normals."},
    {"CleanHighlights", 1.0f, "OpenTMF renders in HDR."},
    {"ShadeMenuBars", 0.0f, "OpenTMF's replay menu has no bars."},
    // OpenTMF keeps the TMVS default (settings.h:36); NightSurfaces only works without it (pipeline.cpp:4327).
    {"EngineLights", 1.0f, "Always on in OpenTMF."},
    {"NightSurfaces", -1.0f, "Works only without Game light sources."}, // -1: shows the look's value
};
const LockedField* lockedField(const FieldDef& f) {
    for (const LockedField& l : kLocked) {
        if (same(l.key, f.key)) return &l;
    }
    return nullptr;
}
// Bound in plugin.json to keys an OpenTMF without shader_host_key_known does not have. A newer one is asked instead.
const char* const kWaiting[] = {"NeonTrail",       "TrailColor",    "TrailWidth", "TrailTyres",  "TrailDuration", "TrailKeepRuns",
                                "CasterAlphaTest", "GameSkyClouds", "OverlapFix", "MSAASamples", "RenderScale",   "FsrSharpness"};
bool g_keyMissing[kFieldCount] = {}; // the host key is not in this OpenTMF
} // namespace

void askHostKeys(bool (*known)(const char* key)) {
    for (int i = 0; i < kFieldCount; i++) {
        const FieldDef& f = kFields[i];
        g_keyMissing[i] = false;
        if (!f.hostKey) continue;
        if (known) {
            g_keyMissing[i] = !known((std::string("tmvs.") + f.key).c_str());
            continue;
        }
        for (const char* key : kWaiting) g_keyMissing[i] |= same(key, f.key);
    }
}

Support support(const FieldDef& f) {
    if (lockedField(f)) return Support::Locked;
    if (g_keyMissing[&f - kFields]) return Support::WaitsHost;
    if (same(f.key, "AutoQuality") || same(f.key, "TargetFPS")) return Support::Works; // autoquality.cpp, no param
    return f.inPack ? Support::Works : Support::NeedsHost;
}

bool supported(const FieldDef& f) {
    if (hiddenFromMenu(f)) return false;
    // overlay.cpp:896, the TMNF host: the VR mod's settings only with it, the tone curve and Legacy* are other games'.
    return strncmp(f.key, "Vr", 2) != 0 && !same(f.key, "ToneCurve") && strncmp(f.key, "Legacy", 6) != 0 && f.line != 0;
}

float lockedValue(const FieldDef& f) {
    const LockedField* l = lockedField(f);
    return l ? l->value : 0.0f;
}

const char* lockedNote(const FieldDef& f) {
    const LockedField* l = lockedField(f);
    return l ? l->note : nullptr;
}

void endMenuFrame(MenuContext& m) {
    // The preview ends when the pointer leaves the cards (menu.cpp: g_cards).
    if (g_cards.hovered != g_cards.resting) {
        g_cards.resting = g_cards.hovered;
        g_cards.restingSince = ImGui::GetTime();
    }
    if (g_cards.hovered.empty()) m.config->previewPreset.clear();
    g_cards.hovered.clear();
}

// --- Shaders (menu.cpp:1697) ---------------------------------------------------------------------------------------------
void drawShadersPage(MenuContext& m) {
    Config& config = *m.config;
    static double s_scanned = -10.0;
    if (ImGui::GetTime() - s_scanned > 2.0) {
        s_scanned = ImGui::GetTime();
        config.rescanUserPresets();
    }
    ui::pageTitle("Shaders", "Hover to preview, click to apply, right-click for more.");
    static int s_filter = kAll;
    static const char* const kFilters[] = {"All", "Day", "Night", "Weather", "Lightweight"};
    for (int f = 0; f < kFilterCount; f++) {
        if (f) ImGui::SameLine();
        if (chip(m, kFilters[f], s_filter == f)) s_filter = f;
    }
    ImGui::SameLine(ImGui::GetContentRegionMax().x - ImGui::GetFrameHeight() * 1.8f - ImGui::CalcTextSize("Live preview").x - 12.0f * s_scale);
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("Live preview");
    ImGui::SameLine();
    if (ui::toggle("live", &config.hoverPreview)) config.markDirty();
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("Intensity");
    if (ImGui::IsItemHovered()) ui::showTip(tipFor("Intensity"));
    for (int i = 0; i < static_cast<int>(Intensity::Count); i++) {
        ImGui::SameLine();
        const Intensity level = static_cast<Intensity>(i);
        if (chip(m, intensityName(level), config.intensity == level)) config.setIntensity(level);
        if (ImGui::IsItemHovered()) ui::showTip(tipFor(intensityName(level)));
    }
    ImGui::Spacing();

    if (config.preset == kCustomPreset) {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(ui::g_accent.x, ui::g_accent.y, ui::g_accent.z, 0.12f));
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, ui::cardRounding());
        ImGui::BeginChild("custom", ImVec2(0.0f, ImGui::GetFrameHeight() + 16.0f * s_scale), ImGuiChildFlags_AlwaysUseWindowPadding);
        ImGui::AlignTextToFramePadding();
        ImGui::Text("Unsaved changes to %s.", config.basePreset().c_str());
        if (config.isUserPreset(config.basePreset())) {
            ImGui::SameLine();
            if (ImGui::Button("Save changes")) config.saveUserPreset(config.basePreset());
        }
        ImGui::SameLine();
        if (ImGui::Button("Save as preset")) ImGui::OpenPopup("save preset");
        savePresetPopup(m);
        ImGui::SameLine();
        if (ImGui::Button("Discard")) ImGui::OpenPopup("Discard changes?");
        if (confirm("Discard changes?", "Discard all changes to " + config.basePreset() + "?", "Discard")) config.revertToBase();
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
        ImGui::Spacing();
    }

    std::vector<std::string> builtIn;
    for (int i = 0; i < kPresetCount; i++) {
        if (passes(s_filter, lookInfo(m, kBuiltIn[i].name))) builtIn.push_back(kBuiltIn[i].name);
    }
    const std::string current = config.mapLookActive() ? std::string() : config.preset;
    cardGrid(static_cast<int>(builtIn.size()), [&](int i, float width) {
        const std::string& name = builtIn[static_cast<size_t>(i)];
        if (presetCard(m, name, name == current, width)) config.selectPreset(name);
    });
    if (builtIn.empty()) ImGui::TextDisabled("No presets match this filter.");

    ImGui::Spacing();
    ImGui::PushStyleColor(ImGuiCol_Text, ui::g_accent);
    ImGui::SeparatorText("Your presets");
    ImGui::PopStyleColor();
    std::vector<std::string> own;
    for (const std::string& name : config.userPresets()) {
        if (passes(s_filter, lookInfo(m, name))) own.push_back(name);
    }
    cardGrid(static_cast<int>(own.size()) + 1, [&](int i, float width) {
        if (i == static_cast<int>(own.size())) {
            addCard(width);
            return;
        }
        const std::string& name = own[static_cast<size_t>(i)];
        if (presetCard(m, name, name == current, width)) config.selectPreset(name);
    });
    savePresetPopup(m);
    openButton(m, "Open presets folder", config.presetDir(), "Opens Explorer. In fullscreen the game may minimise.");
    ImGui::SameLine();
    ImGui::TextDisabled("Each preset is a .ini file plus a .jpg picture. Copy both to share it.");

    static std::string s_shareStatus;
    static bool s_shareOk = true;
    if (ImGui::Button("Copy share code")) {
        ImGui::SetClipboardText(config.shareCode().c_str());
        s_shareOk = true;
        s_shareStatus = "Share code copied.";
    }
    if (ImGui::IsItemHovered()) ui::showTip(tipFor("ShareCopy"));
    ImGui::SameLine();
    if (ImGui::Button("Paste share code")) {
        const char* text = ImGui::GetClipboardText();
        if (text && *text) {
            s_shareOk = config.applyShareCode(text, s_shareStatus);
        } else {
            s_shareOk = false;
            s_shareStatus = "The clipboard holds no text.";
        }
    }
    if (ImGui::IsItemHovered()) ui::showTip(tipFor("SharePaste"));
    if (!s_shareStatus.empty()) {
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Text, s_shareOk ? ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled) : ImVec4(1.0f, 0.5f, 0.4f, 1.0f));
        ImGui::TextUnformatted(s_shareStatus.c_str());
        ImGui::PopStyleColor();
    }
}

// --- Customize (menu.cpp:2047) -------------------------------------------------------------------------------------------
void drawCustomizePage(MenuContext& m) {
    Config& config = *m.config;
    ui::pageTitle("Customize", "The settings most players want. Every setting is in Studio.");
    Panels panels;
    panels.push_back(settingsPanel(m, "Light and shadows",
                                   {{"ShadowStrength", "Shadows"}, {"LongShadows", "Long shadows"}, {"AOStrength", "Ambient occlusion"},
                                    {"NeonLight", "Neon light spill"}, {"CarHeadlights", "Car headlights"}, {"GodRays", "Light shafts"}}));
    panels.push_back(settingsPanel(m, "Sky",
                                   {{"SkyMode", "Sky"}, {"SkyRotation", "Turn the sky"}, {"StarAmount", "Stars"}, {"AuroraSpeed", "Aurora movement"},
                                    {"PlanetType", "Planet"}, {"PlanetSize", "Planet size"}, {"PlanetView", "Planet view"},
                                    {"PlanetAzimuth", "Planet direction"}, {"PlanetElevation", "Planet height"}, {"SkyEffectSize", "Black hole size"},
                                    {"BlackHoleAzimuth", "Black hole direction"}, {"BlackHoleElevation", "Black hole height"},
                                    {"VolumetricClouds", "Clouds"}}));
    panels.push_back(settingsPanel(m, "Bloom and lens",
                                   {{"Bloom", "Glow"}, {"BloomRadius", "Glow radius"}, {"HighlightBoost", "Light intensity"},
                                    {"BorderGlow", "Neon borders"}, {"Floodlights", "Floodlights"}, {"LensFlare", "Lens flare"},
                                    {"ChromaticAberration", "Colour fringes"}, {"Vignette", "Vignette"}, {"FilmGrain", "Film grain"}}));
    panels.push_back(settingsPanel(m, "Colour", {{"Exposure", "Brightness"}, {"Contrast", "Contrast"}, {"Saturation", "Saturation"}}));
    panels.push_back(settingsPanel(m, "Weather",
                                   {{"Rain", "Rain"}, {"Snow", "Snow"}, {"SnowCover", "Snow on the ground"}, {"Wetness", "Wet roads"},
                                    {"Lightning", "Lightning"}, {"WeatherShelter", "Dry under roofs"}, {"LensDrops", "Drops on the lens"},
                                    {"Spray", "Car spray"}, {"WeatherSound", "Weather volume"}, {"WaterSurfaces", "Water"},
                                    {"WaterClarity", "Water clarity"}, {"WaterSplash", "Water splash"}, {"Reflections", "Reflections"},
                                    {"ReflectionBlur", "Reflection blur"}}));
    panels.push_back(settingsPanel(m, "Neon trail",
                                   {{"NeonTrail", "Neon trail"}, {"TrailColor", "Colour"}, {"TrailWidth", "Width (m)"}, {"TrailTyres", "Tyre lines"},
                                    {"TrailDuration", "Trail fade (s)"}, {"TrailKeepRuns", "Earlier runs"}}));
    panels.push_back(settingsPanel(m, "Cinematic",
                                   {{"MotionBlur", "Motion blur"}, {"DepthOfField", "Depth of field"}, {"DofAutofocus", "Focus on"},
                                    {"CinematicOnlyInReplays", nullptr}}));
    panels.push_back(settingsPanel(m, "Image quality",
                                   {{"AntiAliasing", "Anti-aliasing"}, {"MSAASamples", "Anti-aliasing quality"},
                                    {"TextureFiltering", "Texture filtering"}, {"RoadSheenFix", "Road sheen fix"}, {"Sharpen", "Sharpening"},
                                    {"Quality", "Effect quality"}, {"AutoQuality", "Auto quality"}}));
    dropEmpty(panels);
    for (ui::PanelDef& p : panels) p.foldable = true; // closed at first, the title opens them
    edited(m, ui::panelColumns(panels, 330.0f));
    if (config.preset == kCustomPreset) {
        if (ImGui::Button("Save as preset")) ImGui::OpenPopup("save preset");
        savePresetPopup(m);
        ImGui::SameLine();
        if (ImGui::Button("Discard changes")) ImGui::OpenPopup("Discard changes?");
        if (confirm("Discard changes?", "Discard all changes to " + config.basePreset() + "?", "Discard")) config.revertToBase();
    }
}

// --- Studio (menu.cpp:2138) ----------------------------------------------------------------------------------------------
void drawStudioPage(MenuContext& m) {
    Config& config = *m.config;
    ui::pageTitle("Studio", "All settings of the current preset.");
    const std::string base = config.basePreset();
    const bool changed = config.preset == kCustomPreset;
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("Preset:");
    ImGui::SameLine();
    ImGui::TextColored(ui::g_accent, "%s", config.mapLookActive() ? kMapLookPreset : base.c_str());
    if (changed) {
        ImGui::SameLine();
        ImGui::TextDisabled("(unsaved changes)");
    }
    if (config.isUserPreset(base) && !config.mapLookActive()) {
        ImGui::SameLine();
        ImGui::BeginDisabled(!changed);
        if (ImGui::Button("Save changes")) config.saveUserPreset(base);
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip(changed ? "Overwrites \"%s\". Picture and description are kept." : "No changes to \"%s\" yet.", base.c_str());
    }
    if (ImGui::Button(config.isUserPreset(base) ? "Save as new preset" : "Save as preset")) ImGui::OpenPopup("save preset");
    savePresetPopup(m);
    ui::sameLineIfRoom("Reset preset");
    if (ImGui::Button("Reset preset")) ImGui::OpenPopup("Reset preset?");
    if (confirm("Reset preset?", "Reset all settings to " + config.basePreset() + "?", "Reset")) config.revertToBase();
    // Debug view (menu.cpp:2170): the renderer's buffers, OpenTMF's to show.
    ImGui::SameLine();
    if (ImGui::GetContentRegionAvail().x < 260.0f * s_scale) ImGui::NewLine();
    static const char* const kDebugViews[] = {"Final image", "Depth", "Normals", "Ambient occlusion", "Sun shadows", "Light shafts", "Bloom",
                                              "Long shadows", "Materials (game draws)"};
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Debug view");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(170.0f * s_scale);
    ImGui::Combo("##debug", &m.debugView, kDebugViews, 9);
    // The search box: on the same line when there is room, else on its own.
    static char query[48] = "";
    ImGui::SameLine();
    if (ImGui::GetContentRegionAvail().x < 220.0f * s_scale) ImGui::NewLine();
    static bool s_refocus = false; // the box keeps the keyboard after a click on its clear button
    const float clearWidth = ImGui::GetFrameHeight(), clearGap = ImGui::GetStyle().ItemInnerSpacing.x;
    ImGui::SetNextItemWidth(query[0] ? -(clearWidth + clearGap) : -1.0f);
    if (s_refocus) {
        ImGui::SetKeyboardFocusHere();
        s_refocus = false;
    }
    ImGui::InputTextWithHint("##search", "Search settings", query, sizeof(query));
    if (query[0]) {
        ImGui::SameLine(0.0f, clearGap);
        if (ImGui::Button("x##clearsearch", ImVec2(clearWidth, 0.0f))) {
            query[0] = 0;
            s_refocus = true;
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Clear");
    }
    ImGui::Spacing();

    // One panel per category. Searching shows the matches of every category; a match that does nothing with the current
    // choices is greyed out.
    const Look& s = config.settings;
    const bool searching = query[0] != 0;
    static const auto hit = [](const FieldDef& f) {
        return !query[0] || containsNoCase(f.label, query) || containsNoCase(f.key, query) || containsNoCase(f.category, query);
    };
    Panels panels;
    for (const FieldDef& f : kFields) {
        if (legacyAntiAliasingField(f) || !hit(f) || !supported(f) || (!searching && !isRelevant(f, s))) continue;
        if (panels.empty() || panels.back().title != f.category) {
            const char* category = f.category;
            bool marked = false; // changed settings in this group: a dot on its title
            for (const FieldDef& g : kFields) {
                if (same(g.category, category) && !isMachineSetting(g) && !hiddenFromMenu(g) && differsFromBase(g, s, config.baseline())) marked = true;
            }
            panels.push_back({category, 0.0f, [&m, category, searching] {
                                  bool look = false;
                                  for (const FieldDef& g : kFields) {
                                      if (!same(g.category, category) || legacyAntiAliasingField(g) || !supported(g) || !hit(g)) continue;
                                      const Look& now = m.config->settings;
                                      const bool relevant = isRelevant(g, now);
                                      if (!searching && !relevant) continue;
                                      const bool ghostOff = (same(g.key, "GhostColor") || same(g.key, "GhostVisibility")) && !now.on(F_GhostTint);
                                      look |= drawFieldRow(m, g, nullptr, relevant && !ghostOff);
                                      if (!relevant && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                                          ImGui::SetTooltip("%s", same(g.key, "FsrSharpness")
                                                                      ? "FSR runs only with Render scale (FSR) below 1.00: set that first"
                                                                  : same(g.key, "Sharpen")
                                                                      ? "Render scale (FSR) is below 1.00: FSR sharpening sharpens instead"
                                                                      : "No effect with the current settings");
                                      }
                                  }
                                  return look;
                              },
                              !searching, marked});
        }
        panels.back().rows += 1.0f;
    }
    // Searching opens the groups with matches; else they open and close on their titles.
    if (!searching && !panels.empty()) {
        bool anyOpen = false;
        for (const ui::PanelDef& d : panels) anyOpen |= ui::panelOpen(d);
        if (ImGui::Button(anyOpen ? "Collapse all" : "Expand all")) {
            for (const ui::PanelDef& d : panels) ui::g_panelOpen[d.title] = !anyOpen;
        }
        ImGui::Spacing();
    }
    if (!searching || containsNoCase("Colour look LUT", query)) {
        panels.insert(panels.begin(), lutPanel(m));
        panels.front().foldable = !searching;
    }
    if (panels.empty()) ImGui::TextDisabled("Nothing found.");
    edited(m, ui::panelColumns(panels, 360.0f));
}

// --- Maps (menu.cpp:2282) ------------------------------------------------------------------------------------------------
bool setAuthorsShader(MenuContext& m) {
    std::string comments;
    return m.mapComments && m.setMapComments && m.mapComments(comments) && m.setMapComments(Config::withMapTag(comments, m.config->mapTag()));
}

void drawMapsPage(MenuContext& m) {
    Config& config = *m.config;
    ui::pageTitle("Maps", "A preset for day, sunset and night maps. The type is detected from the map's lighting.");
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Preset per map type");
    ImGui::SameLine();
    if (ui::toggle("mood", &config.autoMood)) {
        if (config.autoMood) config.resumeMoodPresets();
        config.markDirty();
    }
    ImGui::SameLine();
    ImGui::TextDisabled("this map: %s", moodName(config.mood));
    if (config.autoMood && config.manualPick) {
        ImGui::TextWrapped("%s stays on this map. The next map gets its map type preset.", config.preset.c_str());
        if (ImGui::Button("Use map type presets")) config.resumeMoodPresets();
    }
    ImGui::Spacing();

    // The three moods as big cards side by side (one under the other when narrow).
    ImGui::BeginDisabled(!config.autoMood);
    static const char* const kLabels[] = {"Day maps", "Sunset maps", "Night maps"};
    const std::vector<std::string> names = config.presetNames();
    const float spacing = 12.0f * s_scale;
    const int columns = ui::roomWidth() >= 3.0f * 230.0f * s_scale ? 3 : 1;
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(spacing * 0.5f, spacing * 0.5f));
    if (ImGui::BeginTable("moods", columns, ImGuiTableFlags_SizingStretchSame)) {
        for (int i = 0; i < static_cast<int>(Mood::Count); i++) {
            ImGui::TableNextColumn();
            std::string& mp = config.moodPreset[i];
            ImGui::PushID(i);
            const float w = std::min(ImGui::GetContentRegionAvail().x, 420.0f * s_scale), h = w * 9.0f / 16.0f;
            const ImVec2 p = ImGui::GetCursorScreenPos(), q(p.x + w, p.y + h);
            ImGui::Dummy(ImVec2(w, h));
            ImDrawList* draw = ImGui::GetWindowDrawList();
            const float rounding = ui::cardRounding();
            const ImTextureID texture = mp.empty() || !m.picture ? ImTextureID{} : m.picture(mp);
            if (texture) {
                draw->AddImageRounded(texture, p, q, ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, rounding);
            } else {
                draw->AddRectFilled(p, q, ui::cardGround(false), rounding);
                const char* keep = "keeps the current look";
                const ImVec2 size = ImGui::CalcTextSize(keep);
                draw->AddText(ImVec2(p.x + (w - size.x) * 0.5f, p.y + (h - size.y) * 0.5f), IM_COL32(255, 255, 255, 110), keep);
            }
            draw->AddRectFilledMultiColor(ImVec2(p.x, p.y + h * 0.6f), q, IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 190),
                                          IM_COL32(0, 0, 0, 190));
            const float ts = ui::titleSize();
            draw->AddText(ui::g_fontTitle, ts, ImVec2(p.x + 10.0f * s_scale, q.y - ts - 8.0f * s_scale), IM_COL32_WHITE, kLabels[i]);
            const bool thisMap = static_cast<int>(config.mood) == i;
            if (thisMap) {
                draw->AddRect(p, q, ui::colour(ui::g_accent, 1.0f), rounding, 0, 2.0f * s_scale);
                const char* tag = "THIS MAP";
                const ImVec2 size = ImGui::CalcTextSize(tag);
                const ImVec2 a(p.x + 8.0f * s_scale, p.y + 8.0f * s_scale), b(a.x + size.x + 12.0f * s_scale, a.y + size.y + 4.0f * s_scale);
                draw->AddRectFilled(a, b, ui::colour(ui::g_accent, 1.0f), (b.y - a.y) * 0.5f);
                draw->AddText(ImVec2(a.x + 6.0f * s_scale, a.y + 2.0f * s_scale), IM_COL32(15, 12, 8, 255), tag);
            }
            ImGui::SetNextItemWidth(w);
            if (ImGui::BeginCombo("##preset", mp.empty() ? "Keep current" : mp.c_str())) {
                if (ImGui::Selectable("Keep current", mp.empty())) {
                    mp.clear();
                    config.resumeMoodPresets();
                    config.markDirty();
                }
                for (const auto& name : names) {
                    if (ImGui::Selectable(name.c_str(), mp == name)) {
                        mp = name;
                        if (thisMap) config.selectPreset(name);
                        config.resumeMoodPresets();
                        config.markDirty();
                    }
                }
                ImGui::EndCombo();
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::PopStyleVar();
    ImGui::EndDisabled();
    ImGui::Spacing();

    Panels panels;
    panels.push_back({"Author's Shader", 4.0f, [&m] {
                          Config& c = *m.config;
                          ImGui::TextWrapped("A preset stored inside a map. Players with the mod see the map with it.");
                          bool mapLooks = c.useMapLooks;
                          ImGui::AlignTextToFramePadding();
                          ImGui::TextUnformatted("Author's Shaders");
                          ImGui::SameLine();
                          if (ui::toggle("maplooks", &mapLooks)) c.setUseMapLooks(mapLooks);
                          if (c.mapLookActive()) {
                              ImGui::SameLine();
                              ImGui::TextColored(ui::sectionColour("Author's Shader"), "active on this map");
                          }
                          static std::string s_result;
                          const bool can = m.mapComments && m.setMapComments;
                          ImGui::BeginDisabled(!can);
                          if (ImGui::Button("Set as Author's Shader")) {
                              s_result = setAuthorsShader(m) ? "Set. Save the map to keep it." : "No map open in the editor.";
                          }
                          ImGui::EndDisabled();
                          if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                              if (can) {
                                  ImGui::SetTooltip("Stores the current preset in the map open in the editor.");
                              } else {
                                  ImGui::SetTooltip("Stores the current preset in the map open in the editor.\n%s: copy the code into the map's comments.", kNeedsHost);
                              }
                          }
                          ImGui::SameLine();
                          if (ImGui::Button("Copy code")) {
                              ImGui::SetClipboardText(c.mapTag().c_str());
                              s_result = "Copied.";
                          }
                          if (!s_result.empty()) ImGui::TextDisabled("%s", s_result.c_str());
                          return false;
                      }});
    ui::panelColumns(panels, 360.0f);
}

// --- Performance (menu.cpp:2392) -----------------------------------------------------------------------------------------
namespace {
// What each effect costs right now, measured on the GPU (menu.cpp:147 drawPerformance).
void drawCosts() {
    const cost::Times* times = ui::g_gpuTimes ? ui::g_gpuTimes() : nullptr;
    if (!times) {
        ImGui::TextDisabled("Not measured in this game yet.");
        return;
    }
    const float fps = ImGui::GetIO().Framerate;
    if (times->total <= 0.0f) {
        ImGui::TextDisabled("Measuring...");
        return;
    }
    const float frameMs = fps > 1.0f ? 1000.0f / fps : 0.0f;
    ImGui::Text("Effects: %.2f ms per frame", static_cast<double>(times->total));
    if (frameMs > times->total)
        ImGui::TextDisabled("Without effects: about %.0f FPS (now %.0f)", static_cast<double>(1000.0f / (frameMs - times->total)), static_cast<double>(fps));
    float most = 0.01f;
    for (float ms : times->group) most = std::max(most, ms);
    if (ImGui::BeginTable("costs", 3, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg)) {
        ImGui::TableSetupColumn("Effect", ImGuiTableColumnFlags_WidthStretch, 1.6f);
        ImGui::TableSetupColumn("ms", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableSetupColumn("off", ImGuiTableColumnFlags_WidthFixed, ImGui::CalcTextSize("+000 FPS").x);
        for (int i = 0; i < cost::kGroups; i++) {
            const float ms = times->group[i];
            if (ms < 0.005f) continue;
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(cost::kLabels[i]);
            ImGui::TableNextColumn();
            // A bar as long as its share of the most expensive effect, the time on it.
            const ImVec2 p = ImGui::GetCursorScreenPos();
            const float w = ImGui::GetContentRegionAvail().x, h = ImGui::GetTextLineHeight();
            const ImVec4& a = ui::g_accent;
            ImGui::GetWindowDrawList()->AddRectFilled(p, ImVec2(p.x + w * ms / most, p.y + h), ImGui::GetColorU32(ImVec4(a.x, a.y, a.z, 0.35f + 0.5f * ms / most)), 3.0f);
            ImGui::Text(" %.2f ms", static_cast<double>(ms));
            ImGui::TableNextColumn();
            // FPS gained by switching this off, from the current frame time.
            const float gain = frameMs > ms ? 1000.0f / (frameMs - ms) - fps : 0.0f;
            ImGui::TextDisabled("+%.0f FPS", static_cast<double>(gain));
        }
        ImGui::EndTable();
    }
    ImGui::TextDisabled("Measured on your GPU. Switching an effect off gains about its time.");
}
} // namespace

void drawPerformancePage(MenuContext& m) {
    ui::pageTitle("Performance", "Frame rate target and the cost of each effect on your GPU.");
    Panels panels;
    panels.push_back({"Performance", 6.0f, [&m] {
    bool look = drawKey(m, "AutoQuality");
    look |= drawKey(m, "TargetFPS");
    look |= drawKey(m, "Quality");
    look |= drawKey(m, "RenderScale");
    look |= drawKey(m, "FsrSharpness");
    edited(m, look);
    if (m.config->settings.on(F_AutoQuality)) {
        if (m.autoQualityReduced) ImGui::TextWrapped("Turned off by auto quality: %s", m.autoQualityReduced);
        else ImGui::TextDisabled("All effects on.");
    }
    return false;
    }});
    panels.push_back({"Cost per effect", 14.0f, [] {
                          drawCosts();
                          return false;
                      }});
    ui::panelColumns(panels, 420.0f);
}

// --- Video export (menu.cpp:2729) ----------------------------------------------------------------------------------------
void drawVideoPage(MenuContext& m) {
    ui::pageTitle("Video export", "Settings for Shoot video in the replay editor.");
    Panels panels;
    panels.push_back({"For", 4.0f, [&m] {
                          videoPresetRow(m, kVideoPresets, sizeof(kVideoPresets) / sizeof(kVideoPresets[0]));
                          ImGui::Spacing();
                          ImGui::TextDisabled("Look");
                          videoPresetRow(m, kVideoLooks, sizeof(kVideoLooks) / sizeof(kVideoLooks[0]));
                          return false;
                      }});
    panels.push_back({"Recommended dialog settings", 3.0f, [] {
                          ImGui::BulletText("Size 1440p or 4K, 60 fps");
                          ImGui::BulletText("High quality on, 4 samples, or 9 with motion blur");
                          return false;
                      }});
    panels.push_back(settingsPanel(m, "Format",
                                   {{"VideoCodec", nullptr}, {"VideoHdr", "Dynamic range"}, {"VideoQuality", nullptr}, {"Video10Bit", nullptr},
                                    {"VideoBitrate", nullptr}, {"VideoEncoder", nullptr}, {"VideoFfmpegPreset", nullptr}, {"VideoHdrPeak", nullptr},
                                    {"VideoHdrWhite", nullptr}}));
    panels.push_back(settingsPanel(m, "Rendering",
                                   {{"VideoExportBest", nullptr}, {"VideoShutter", nullptr}, {"VideoLensDof", nullptr}, {"VideoGrain", nullptr},
                                    {"VideoAspect", nullptr}, {"VideoSoundRender", nullptr}}));
    edited(m, ui::panelColumns(panels, 380.0f));
}

// --- Resource packs (menu.cpp:2494) --------------------------------------------------------------------------------------
namespace {
// One pack as a card, like a preset's (menu.cpp:2424 packCard): its name on it, a line about it underneath. The picture
// inside a ZIP (its load screen) is not read here, so a pack says "No picture".
bool packCard(const std::string& title, const std::string& line, ImTextureID texture, const char* stand, bool active, float width) {
    const float imageH = width * 9.0f / 16.0f;
    const float pad = 8.0f * s_scale;
    const float textH = ImGui::GetFontSize() * 2.0f + pad * 2.0f;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const ImVec2 q(p.x + width, p.y + imageH + textH);
    const bool clicked = ImGui::InvisibleButton("card", ImVec2(width, imageH + textH));
    const bool hovered = ImGui::IsItemHovered();
    const float rounding = ui::cardRounding();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(p, q, ui::cardGround(hovered), rounding);
    const ImVec2 imageEnd(q.x, p.y + imageH);
    if (texture) {
        draw->AddImageRounded(texture, p, imageEnd, ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, rounding, ImDrawFlags_RoundCornersTop);
    } else {
        draw->AddRectFilledMultiColor(ImVec2(p.x, p.y + rounding), imageEnd, IM_COL32(44, 48, 62, 255), IM_COL32(44, 48, 62, 255),
                                      IM_COL32(22, 24, 31, 255), IM_COL32(22, 24, 31, 255));
        draw->AddRectFilled(p, ImVec2(q.x, p.y + rounding + 1.0f), IM_COL32(44, 48, 62, 255), rounding, ImDrawFlags_RoundCornersTop);
        const ImVec2 size = ImGui::CalcTextSize(stand);
        draw->AddText(ImVec2(p.x + (width - size.x) * 0.5f, p.y + (imageH - size.y) * 0.45f), IM_COL32(255, 255, 255, 110), stand);
    }
    const float fade = imageH * 0.45f;
    draw->AddRectFilledMultiColor(ImVec2(p.x, imageEnd.y - fade), imageEnd, IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 190),
                                  IM_COL32(0, 0, 0, 190));
    const ImVec4 titleClip(p.x + pad, p.y, q.x - pad, imageEnd.y);
    draw->AddText(ui::g_fontTitle, ui::titleSize(), ImVec2(p.x + pad, imageEnd.y - ui::titleSize() - pad * 0.7f), IM_COL32_WHITE, title.c_str(), nullptr,
                  0.0f, &titleClip);
    if (active) {
        const char* tag = "IN USE";
        const ImVec2 size = ImGui::CalcTextSize(tag);
        const ImVec2 a(p.x + pad, p.y + pad), b(a.x + size.x + 12.0f * s_scale, a.y + size.y + 4.0f * s_scale);
        ui::cardTag(draw, a, b, colour(ui::themed() ? ui::g_theme.accentDeep : ui::g_accent, 1.0f), tag);
    }
    const ImVec4 clip(p.x + pad, imageEnd.y + pad, q.x - pad, q.y - pad * 0.5f);
    draw->AddText(nullptr, 0.0f, ImVec2(clip.x, clip.y), ImGui::GetColorU32(ImGuiCol_TextDisabled), line.c_str(), nullptr, width - pad * 2.0f, &clip);
    if (active) draw->AddRect(p, q, colour(ui::g_accent, 1.0f), rounding, 0, 2.0f * s_scale);
    else if (hovered) draw->AddRect(p, q, IM_COL32(255, 255, 255, 90), rounding, 0, 1.5f * s_scale);
    return clicked;
}
} // namespace

// The environment mods on every map, one choice per environment (and per map mood). OpenTMF reads our settings
// ResourcePacks.<Environment>[.PerMood, .Day, .Sunset, .Night] when a map loads (PLUGIN-API 8.6).
void drawPacksPage(MenuContext& m) {
    Config& config = *m.config;
    ui::pageTitle("Resource packs", "Texture mods from Skins\\<Environment>\\Mod, on every map.");
    static std::vector<packs::Pack> s_packs;
    static int s_frame = -2;
    const int now = ImGui::GetFrameCount();
    const bool opened = now - s_frame > 1 || now < s_frame; // not drawn in the last frame: the page opens
    s_frame = now;
    if (ImGui::Button("Refresh") || opened) {
        s_packs.clear();
        if (!m.modPacks || !m.modPacks(s_packs)) s_packs = packs::scan(m.userFolder);
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Finds new packs.");
    ImGui::SameLine(0.0f, 20.0f * s_scale);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Also replace a map's own mod");
    ImGui::SameLine();
    bool replace = config.value("ResourcePacks.ReplaceMapMod", 1.0f) != 0.0f;
    if (ui::toggle("replace", &replace)) config.setValue("ResourcePacks.ReplaceMapMod", replace ? 1.0f : 0.0f);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Off: maps with their own mod keep it.");
    ImGui::TextDisabled("A choice is used from the next map on.");
    ImGui::Spacing();

    static const char* const kSlots[] = {"All moods", "Day", "Sunset", "Night"};
    static const char* const kSlotKeys[] = {"", ".Day", ".Sunset", ".Night"};
    static std::map<std::string, int> s_slot; // per environment: the choice the cards set (-1 all moods)
    for (const std::string& env : packs::environments(s_packs)) {
        ImGui::PushID(env.c_str());
        ImGui::PushStyleColor(ImGuiCol_Text, ui::g_accent);
        ImGui::SeparatorText(env.c_str());
        ImGui::PopStyleColor();
        const std::string key = "ResourcePacks." + env;
        bool perMood = config.value((key + ".PerMood").c_str(), 0.0f) != 0.0f;
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("One per map mood");
        ImGui::SameLine();
        if (ui::toggle("permood", &perMood)) config.setValue((key + ".PerMood").c_str(), perMood ? 1.0f : 0.0f);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Separate packs for day, sunset and night maps.");
        int& slot = s_slot.emplace(env, -1).first->second;
        if (!perMood) slot = -1;
        if (perMood) {
            for (int i = -1; i < static_cast<int>(Mood::Count); i++) {
                ImGui::SameLine();
                if (ui::chip(kSlots[i + 1], slot == i)) slot = i;
            }
        }
        const std::string slotKey = key + kSlotKeys[slot + 1];
        const std::string selected = config.text(slotKey.c_str());
        std::vector<size_t> mine;
        for (size_t i = 0; i < s_packs.size(); i++) {
            if (s_packs[i].environment == env) mine.push_back(i);
        }
        cardGrid(static_cast<int>(mine.size()) + 2, [&](int i, float width) {
            std::string value, title, line;
            ImTextureID texture{};
            if (i == 0) {
                title = "Map's own";
                line = "The map's own mod.";
            } else if (i == 1) {
                value = "None";
                title = "None";
                line = "The game's textures.";
                if (m.picture) texture = m.picture("Realistic"); // the preset closest to the game's own look
            } else {
                const packs::Pack& pack = s_packs[mine[static_cast<size_t>(i) - 2]];
                value = pack.file;
                title = pack.name;
                line = pack.detail;
            }
            // With one per mood: which moods use it.
            if (perMood) {
                std::string uses;
                for (int k = 1; k <= static_cast<int>(Mood::Count); k++) {
                    if (config.text((key + kSlotKeys[k]).c_str()) == value) uses += std::string(uses.empty() ? "" : ", ") + kSlots[k];
                }
                if (!uses.empty()) line = uses + ". " + line;
            }
            ImGui::PushID(i);
            if (packCard(title, line, texture, i < 2 ? "" : "No picture", value == selected, width)) config.setText(slotKey.c_str(), value);
            ImGui::PopID();
        });
        ImGui::PopID();
        ImGui::Spacing();
    }
}

// --- Misc (src/misc/misc.cpp:432) ----------------------------------------------------------------------------------------
// A value of the minimap: saved under its key, needs OpenTMF.
bool waitingSwitch(MenuContext& m, const char* key, const char* label, bool fallback, const char* tip) {
    bool v = m.config->value(key, fallback ? 1.0f : 0.0f) != 0.0f;
    if (ui::switchRow(label, &v, tip, kNeedsHost)) m.config->setValue(key, v ? 1.0f : 0.0f);
    return v;
}
void waitingSlider(MenuContext& m, const char* key, const char* label, float fallback, float lo, float hi, const char* format, const char* tip) {
    float v = m.config->value(key, fallback);
    if (ui::sliderRow(label, &v, lo, hi, format, tip, kNeedsHost)) m.config->setValue(key, v);
}

void drawMiscPage(MenuContext& m) {
    ui::pageTitle("Misc", "Drag and resize the windows while this menu is open.");
    Panels panels;
    panels.push_back({"Split times", misc::splitsOn() ? 12.0f : 1.5f, [] {
                          misc::drawSplitsPanel();
                          return false;
                      }});
    panels.push_back({"Finish effects", 2.5f, [] {
                          misc::drawFinishPanel();
                          return false;
                      }});
    panels.push_back({"Minimap", m.config->value("Misc.Minimap", 0.0f) != 0.0f ? 9.0f : 1.5f, [&m] {
                          if (!waitingSwitch(m, "Misc.Minimap", "Minimap", false, "In replays and exported videos, never while you drive.")) return false;
                          waitingSlider(m, "Misc.MinimapSize", "Size", 260.0f, 120.0f, 800.0f, "%.0f px", "At 1440p; smaller screens scale it down.");
                          waitingSlider(m, "Misc.MinimapOpacity", "Opacity", 0.85f, 0.2f, 1.0f, "%.2f", "How solid the map is.");
                          waitingSwitch(m, "Misc.MinimapAttached", "Top right", true, "Off: where you drag it. Videos keep it top right.");
                          waitingSwitch(m, "Misc.MinimapTextured", "Real look", true, "The blocks as the game draws them, seen from above. Off: plain squares.");
                          if (waitingSwitch(m, "Misc.MinimapAutoZoom", "Auto zoom", true, "Follows the car: closer when slow, wider when fast. Off: the whole map.")) {
                              waitingSlider(m, "Misc.MinimapZoom", "Zoom", 1.0f, 0.5f, 2.0f, "%.2fx", "Closer or wider than auto zoom picks.");
                              waitingSwitch(m, "Misc.MinimapRotate", "Rotate with car", true, "The car points up. Off: north up.");
                          }
                          return false;
                      }});
    ui::panelColumns(panels, 420.0f);
}

// --- Clips (src/clips/clips.cpp:1072, defaults src/clips/settings.h:10) ----------------------------------------------------
void drawClipsPage(MenuContext& m) {
    ui::pageTitle("Clips", "Your runs saved as MP4 videos, right after the finish or on a key.");
    Panels panels;
    panels.push_back({"Saving", 18.0f, [&m] {
        Config& c = *m.config;
        const bool on = hostSwitch(m, "Clips.Enabled", "Instant replay", false, "Keeps the last seconds in memory, so runs can be saved. Off: nothing is recorded.");
        ImGui::BeginDisabled(!on);
        const int onFinish = static_cast<int>(c.value("Clips.SaveOnFinish", 1.0f));
        const float before = c.value("Clips.Before", 3.0f), after = c.value("Clips.After", 3.0f);
        bool best = onFinish > 0, every = onFinish == 2;
        {
            Greyed grey;
            if (ImGui::Checkbox("Save best runs", &best)) c.setValue("Clips.SaveOnFinish", best ? 1.0f : 0.0f);
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("A personal best is saved from %.0f s before the start to %.0f s after the finish.", before, after);
        if (onFinish > 0) {
            ImGui::SameLine();
            Greyed grey;
            if (ImGui::Checkbox("Every finish", &every)) c.setValue("Clips.SaveOnFinish", every ? 2.0f : 1.0f);
        }
        hostSlider(m, "Clips.Before", "Before start", 3.0f, 0.0f, 10.0f, "%.1f s", nullptr);
        hostSlider(m, "Clips.After", "After finish", 3.0f, 0.0f, 10.0f, "%.1f s", nullptr);
        hostSwitch(m, "Clips.CheckpointClips", "Checkpoint clips", false,
                   "Saves each sector as its own clip when you pass a checkpoint (from the checkpoint before, to 1 s after).");
        ImGui::Spacing();
        ImGui::TextDisabled("Save last run: Ctrl+F4");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Also after a restart, while the run is in the buffer.");
        ImGui::TextDisabled("Save run so far: Ctrl+Shift+F4");
        ImGui::TextDisabled("Save last seconds: F4");
        static const char* const kSeconds[] = {"30 s", "60 s", "90 s"};
        static const int kSecondValues[] = {30, 60, 90};
        hostValues(m, "Clips.KeySeconds", "Last seconds", 30, kSeconds, kSecondValues, 3, nullptr);
        ImGui::EndDisabled();
        ImGui::Spacing();
        ImGui::BeginDisabled(); // nothing recorded without OpenTMF
        ImGui::Button("Last run");
        ImGui::SameLine();
        ImGui::Button("Run so far");
        ImGui::SameLine();
        char last[32];
        std::snprintf(last, sizeof(last), "Last %d s", static_cast<int>(c.value("Clips.KeySeconds", 30.0f)));
        ImGui::Button(last);
        ImGui::SameLine();
        ImGui::Button("Open folder");
        ImGui::EndDisabled();
        return false;
    }});
    panels.push_back({"Recording", 15.0f, [&m] {
        Config& c = *m.config;
        const bool on = c.value("Clips.Enabled", 0.0f) != 0.0f;
        ImGui::TextDisabled("%s", on ? kNeedsHost : "Off");
        ImGui::BeginDisabled(!on);
        if (!hostSwitch(m, "Clips.AdaptiveBuffer", "Adaptive buffer", true, "Author time x 1.5 + 10 s, at least 60 s."))
            hostSliderInt(m, "Clips.BufferSeconds", "Buffer", 60, 10, 300, "%d s", nullptr);
        static const char* const kHeights[] = {"Game size", "720p", "1080p", "1440p"};
        static const int kHeightValues[] = {0, 720, 1080, 1440};
        hostValues(m, "Clips.Height", "Size", 1080, kHeights, kHeightValues, 4, nullptr);
        static const char* const kFps[] = {"30 fps", "60 fps"};
        static const int kFpsValues[] = {30, 60};
        hostValues(m, "Clips.Fps", "Frame rate", 60, kFps, kFpsValues, 2, nullptr);
        hostSliderInt(m, "Clips.Bitrate", "Bitrate", 12, 4, 50, "%d Mbit/s", nullptr);
        static const char* const kClipEncoders[] = {"Auto", "NVIDIA", "Media Foundation"};
        hostCombo(m, "Clips.Encoder", "Encoder", 0, kClipEncoders, 3, "Auto: NVIDIA's encoder, else the graphics card's through Windows.");
        // One list for two values, as in TMVS: Sound on or off and its source.
        static const char* const kSound[] = {"Off", "Game", "Game + mic", "All sound"};
        int sound = c.value("Clips.Sound", 1.0f) != 0.0f ? std::clamp(static_cast<int>(c.value("Clips.SoundSource", 0.0f)), 0, 2) + 1 : 0;
        bool changed;
        {
            Greyed grey;
            changed = ImGui::Combo("Sound", &sound, kSound, 4);
        }
        if (changed) {
            c.setValue("Clips.Sound", sound > 0 ? 1.0f : 0.0f);
            if (sound > 0) c.setValue("Clips.SoundSource", static_cast<float>(sound - 1));
        }
        hostTip("Game + mic: your default microphone too. All sound: everything the PC plays.");
        hostSwitch(m, "Clips.WithoutHud", "Without HUD", false, nullptr);
        hostSwitch(m, "Clips.SavedMessage", "Saved message", true, nullptr);
        ImGui::EndDisabled();
        return false;
    }});
    ui::panelColumns(panels, 380.0f);
}

// --- Settings (menu.cpp:2881) --------------------------------------------------------------------------------------------
namespace {
// The Photo mode panel (menu.cpp:2810 photoModePanel). The rows with `note` need OpenTMF's photo_get_state and photo_set.
ui::PanelDef photoModePanel(MenuContext& m) {
    return {"Photo mode", 15.0f, [&m] {
                Config& config = *m.config;
                const bool host = photo::present();
                const char* const note = host ? nullptr : kNeedsHost;
                const photo::State& mode = photo::state();
                // An indented ImGui control as TMVS has here (sliders, the list), greyed out without the two functions.
                const auto indented = [&](bool works, const char* tip, const auto& control) {
                    ui::rowIndent();
                    if (works) {
                        control();
                        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ui::showTip(tip);
                        return;
                    }
                    {
                        Greyed grey;
                        control();
                    }
                    hostTip(tip);
                };
                photoSwitch(m, "General.PhotoAuto", "Auto photo mode", false, "Starts with the free camera (cam 7), offline only.\nF6 toggles it anywhere.", nullptr);
                photoSwitch(m, "General.PhotoHideHud", "Hide HUD", true, "Off: the HUD stays visible in photo mode. Photos never include it.", nullptr);
                photoSwitch(m, "General.PhotoHideEditor", "Hide editor", false,
                            "In the replay editor (MediaTracker): photo mode hides the editor's panels, as its Tab key does, and the 3D view fills the "
                            "screen. They are back when photo mode ends.");
                photoSwitch(m, "General.PhotoHideCar", "Hide car", false, "Hides cars and their shadows in photo mode and photos. Smoke and tyre marks stay.", nullptr);
                int tiles = std::clamp(static_cast<int>(config.value("General.PhotoTiles", 2.0f)), 2, 4);
                char factor[48];
                std::snprintf(factor, sizeof(factor), "%d x %d tiles = %.1fx", tiles, tiles, static_cast<double>(tiles) * 0.84);
                indented(host, "Shift+F12 takes a photo this many times the screen size. Pause the replay while it renders.", [&] {
                    if (ImGui::SliderInt("Hi-res photo", &tiles, 2, 4, factor)) config.setValue("General.PhotoTiles", static_cast<float>(tiles));
                });
                float dof = std::clamp(config.value("General.PhotoDof", 0.5f), 0.0f, 1.0f);
                char aperture[32];
                std::snprintf(aperture, sizeof(aperture), "f/%.1f", static_cast<double>(photo::fNumber(dof)));
                indented(true, "f/1.4 blurs most around the focus point, f/16 keeps everything sharp. Ctrl+wheel in the game.", [&] {
                    if (ImGui::SliderFloat("Aperture", &dof, 0.0f, 1.0f, aperture)) photo::setAperture(dof);
                });
                photoSwitch(m, "General.MapFileNames", "Map names", true, tipFor("MapFileNames"), note);
                // Photo mode's own state, not saved (as in TMVS). It brings the mode on, so it needs a map.
                bool split = mode.split;
                const bool can = split || mode.active || mode.available;
                ImGui::BeginDisabled(host && !can);
                if (ui::switchRow("Compare split", &split,
                                  "The game's image (or another preset) on one side of a line, your look on the other (Shift+F6).\n"
                                  "Also in photos, hi-res ones too. The aperture applies to both sides. Game bloom off and real night apply to both sides.",
                                  host && !can ? "Only on a map" : note))
                    photo::setSplit(split);
                ImGui::EndDisabled();
                ImGui::BeginDisabled(!mode.split);
                const std::vector<std::string> names = config.presetNames();
                std::vector<const char*> sides = {"The game's image"};
                int side = 0;
                for (size_t i = 0; i < names.size(); i++) {
                    sides.push_back(names[i].c_str());
                    if (names[i] == photo::other()) side = static_cast<int>(i) + 1;
                }
                indented(host, "The game's image or a preset on the other side.\nA preset runs the effects twice (photo mode only).", [&] {
                    if (ImGui::Combo("Other side", &side, sides.data(), static_cast<int>(sides.size())))
                        photo::setOther(side > 0 ? names[static_cast<size_t>(side) - 1] : std::string());
                });
                photoSwitch(m, "General.SplitPhotoLabels", "Photo labels", true, tipFor("SplitPhotoLabels"), note);
                float line = mode.splitAt;
                indented(host, "Line position from the left. Ctrl+Shift+wheel in the game.", [&] {
                    if (ImGui::SliderFloat("Line", &line, 0.0f, 1.0f, "%.2f")) photo::setSplitAt(line);
                });
                bool swapped = mode.swapped;
                if (ui::switchRow("Swap sides", &swapped, "Shows the game's image on the right.", note)) photo::setSwapped(swapped);
                ImGui::EndDisabled();
                ImGui::TextDisabled("F12 photo  |  Shift+F12 hi-res  |  middle click: focus");
                ImGui::TextDisabled("Ctrl+middle click: no focus  |  Ctrl+wheel: aperture  |  Shift+wheel: zoom  |  F6: on/off");
                ImGui::TextDisabled("Shift+F6: compare split  |  Ctrl+Shift+wheel: move its line");
                if (host) ImGui::TextDisabled("%s: panel on/off", m.panelKey.c_str());
                return false;
            }};
}

// menu.cpp:1234 drawHotkeys: OpenTMF owns the keys, so they are shown here and changed there.
void drawHotkeys(MenuContext& m) {
    ImGui::TextDisabled("Set in OpenTMF's hotkey settings.");
    const bool photoKeys = photo::present();
    const struct {
        const char* label;
        const char* key;
        bool works;
    } keys[] = {
        {"Menu", m.menuKey.c_str(), true},       {"Effects on / off", m.effectsKey.c_str(), true},
        {"Photo mode", "F6", true},              {"Photo mode: compare split", "Shift+F6", photoKeys},
        {"Frame capture / photo", "F12", photoKeys}, {"Photo mode: panel on / off", m.panelKey.c_str(), photoKeys},
    };
    if (ImGui::BeginTable("hotkeys", 2, ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("a", ImGuiTableColumnFlags_WidthStretch, 3.0f);
        ImGui::TableSetupColumn("b", ImGuiTableColumnFlags_WidthStretch, 2.0f);
        for (const auto& k : keys) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            if (k.works) ImGui::TextUnformatted(k.label);
            else ImGui::TextDisabled("%s", k.label);
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            if (k.works) ImGui::TextUnformatted(k.key);
            else ImGui::TextDisabled("%s  (%s)", k.key, kNeedsHost);
        }
        ImGui::EndTable();
    }
}
} // namespace

void drawSettingsPage(MenuContext& m) {
    ui::pageTitle("Settings", "General options. They are not part of presets.");
    Panels panels;
    panels.push_back({"Presets and maps", 4.0f, [&m] {
                          Config& config = *m.config;
                          if (ui::switchRow("Preset per map type", &config.autoMood,
                                            "Day, sunset and night maps each use their own preset (see Maps). Off: one preset everywhere.\n"
                                            "A preset you pick stays on that map. The next map gets its type's preset.")) {
                              if (config.autoMood) config.resumeMoodPresets();
                              config.markDirty();
                          }
                          ImGui::BeginDisabled(!config.autoMood);
                          if (ui::switchRow("Remember preset picks", &config.rememberMoodPick,
                                            "On: a preset picked on a night map becomes the night preset (same for day and sunset).\nOff: only the Maps page sets them."))
                              config.markDirty();
                          ImGui::EndDisabled();
                          bool mapLooks = config.useMapLooks;
                          if (ui::switchRow("Author's Shaders", &mapLooks, "Use the preset a map's author stored in the map.")) config.setUseMapLooks(mapLooks);
                          return false;
                      }});
    panels.push_back({"Menu", 4.0f, [&m] {
                          Config& config = *m.config;
                          ui::rowIndent();
                          ImGui::TextDisabled("Theme follows OpenTMF.");
                          if (ui::switchRow("Live preview", &config.hoverPreview, "Hovering over a preset shows it in the game.")) config.markDirty();
                          bool full = config.value("General.MenuFull", 0.0f) != 0.0f;
                          if (ui::switchRow("Full-screen menu", &full, "Off: the right part of the game stays visible."))
                              config.setValue("General.MenuFull", full ? 1.0f : 0.0f);
                          if (ui::switchRow("Check for updates", &config.checkUpdates, "Checks GitHub for a new version when the game starts.",
                                            "OpenTMF's plugin list updates it."))
                              config.markDirty();
                          return false;
                      }});
    panels.push_back({"Hotkeys", 7.0f, [&m] {
                          drawHotkeys(m);
                          return false;
                      }});
    panels.push_back(settingsPanel(m, "Effects",
                                   {{"CinematicOnlyInReplays", nullptr}, {"WeatherSound", nullptr}, {"AntiAliasing", nullptr}, {"MSAASamples", nullptr},
                                    {"TextureFiltering", nullptr}, {"RoadShimmerFix", nullptr}, {"RoadSheenFix", nullptr}}));
    Entries game;
    for (const FieldDef& f : kFields) {
        if (same(f.category, "Game integration") && strncmp(f.key, "Vr", 2) != 0) game.push_back({f.key, nullptr});
    }
    panels.push_back(settingsPanel(m, "Game integration", game));
    panels.push_back(photoModePanel(m));
    panels.push_back({"Files", 3.0f, [&m] {
                          openButton(m, "Open TMVS folder", m.dataFolder, "Presets and LUTs. The settings are in OpenTMF's plugin settings.");
                          ImGui::SameLine();
                          openButton(m, "Open presets folder", m.config->presetDir(), nullptr);
                          ImGui::TextDisabled("All changes are saved automatically.");
                          return false;
                      }});
    dropEmpty(panels);
    edited(m, ui::panelColumns(panels, 380.0f));
}

// --- About (menu.cpp:3000) -----------------------------------------------------------------------------------------------
void drawAboutPage(MenuContext& m) {
    ui::pageTitle("About", ("TM Vibrant Shaders " + m.version + " - updates, help and credits.").c_str());
    Panels panels;
    panels.push_back({"Updates", 4.0f, [&m] {
                          ImGui::TextDisabled("Installed: %s. OpenTMF's plugin list installs new versions.", m.version.c_str());
                          return false;
                      }});
    panels.push_back({"Help", 7.0f, [&m] {
                          const std::string repo = "https://github.com/cheatoskar/TM-Vibrant-Shaders";
                          openButton(m, "Project page", repo, nullptr);
                          ImGui::SameLine();
                          openButton(m, "Report a problem", repo + "/issues", nullptr);
                          ImGui::SameLine();
                          openButton(m, "All releases", repo + "/releases", nullptr);
                          openButton(m, "Open TMVS folder", m.dataFolder, "Presets and LUTs. The log is OpenTMF's.");
                          ImGui::Spacing();
                          ImGui::TextDisabled("%s  menu      %s  effects on/off", m.menuKey.c_str(), m.effectsKey.c_str());
                          return false;
                      }});
    panels.push_back({"Credits", 6.0f, [] {
                          ImGui::TextWrapped("Built with Dear ImGui, minimp3 and stb. Sharpening: AMD FidelityFX CAS. Upscaling: AMD FidelityFX FSR 1. "
                                             "Anti-aliasing: FXAA 3.11, SMAA (Jimenez, Echevarria, Masia, Navarro, Gutierrez).");
                          ImGui::TextWrapped("Rain and thunder: CC0 recordings from freesound.org by Rubaoliva, loganzsound, seth-m, Fission9, TRP, "
                                             "Kinoton, Martineerok, kingsrow and bastipictures. The snow storm wind is made by the mod itself.");
                          ImGui::TextDisabled("Licences: see THIRD_PARTY_NOTICES.txt in the download.");
                          return false;
                      }});
    ui::panelColumns(panels, 380.0f);
}

// --- The menu window (menu.cpp:3395 drawMenu): F8 opens it over the game, as in TMVS ------------------------------------
namespace {

struct WindowPage {
    int id;            // ui::Page, saved as MenuPage
    const char* key;   // saved in Windows.<key>
    const char* title;
    const char* hint;
    void (*draw)(MenuContext&);
};
// menu.cpp:3224 kPageTable: order, titles and hints. Video, Resource packs, Misc and Clips are shown although TMVS
// hides them without their host part (videoPageShown, resourcePacks, miscPage, clipsPanel): their rows say what waits.
const WindowPage kWindowPages[] = {
    {ui::kShaders, "shaders", "Shaders", "Browse and apply presets", &drawShadersPage},
    {ui::kCustomize, "customize", "Customize", "Main settings", &drawCustomizePage},
    {ui::kStudio, "studio", "Studio", "All settings", &drawStudioPage},
    {ui::kMaps, "maps", "Maps", "Presets for day, sunset and night maps", &drawMapsPage},
    {ui::kPerformance, "performance", "Performance", "Frame rate and effect costs", &drawPerformancePage},
    {ui::kVideo, "video", "Video", "Shoot video: presets, quality, the camera's look", &drawVideoPage},
    {ui::kPacks, "packs", "Resource packs", "Texture mods on every map", &drawPacksPage},
    {ui::kMisc, "misc", "Misc", "Minimap, split times, finish effects", &drawMiscPage},
    {ui::kClips, "clips", "Clips", "Instant replays of your runs", &drawClipsPage},
    {ui::kSettings, "settings", "Settings", "General options", &drawSettingsPage},
    {ui::kAbout, "about", "About", "Version, updates, help", &drawAboutPage},
};

// The page a saved number stands for; an unknown number: Settings (menu.cpp:3267 pageFor).
const WindowPage& pageFor(int id) {
    const WindowPage* settings = nullptr;
    for (const WindowPage& page : kWindowPages) {
        if (page.id == id) return page;
        if (page.id == ui::kSettings) settings = &page;
    }
    return *settings;
}

// A page's own window (config.h MenuWindow), saved as TMVS' [Windows] line: detached,minimized,keepOpen,x,y,w,h,opacity.
struct PageWindow {
    bool detached = false, minimized = false, keepOpen = false;
    float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
    int opacity = 100;
};
PageWindow windowOf(const Config& config, const WindowPage& page) {
    PageWindow w;
    int det = 0, min = 0, keep = 0, opacity = 100;
    float x = 0, y = 0, width = 0, height = 0;
    const std::string line = config.text((std::string("Windows.") + page.key).c_str());
    if (sscanf(line.c_str(), "%d,%d,%d,%f,%f,%f,%f,%d", &det, &min, &keep, &x, &y, &width, &height, &opacity) != 8) return w;
    w.detached = det != 0;
    w.minimized = min != 0;
    w.keepOpen = keep != 0;
    w.x = x, w.y = y, w.w = width, w.h = height;
    w.opacity = std::clamp(opacity, 30, 100);
    return w;
}
void saveWindow(Config& config, const WindowPage& page, const PageWindow& w) {
    char line[160];
    std::snprintf(line, sizeof(line), "%d,%d,%d,%.0f,%.0f,%.0f,%.0f,%d", w.detached ? 1 : 0, w.minimized ? 1 : 0, w.keepOpen ? 1 : 0,
                  static_cast<double>(w.x), static_cast<double>(w.y), static_cast<double>(w.w), static_cast<double>(w.h), w.opacity);
    config.setText((std::string("Windows.") + page.key).c_str(), line);
}
bool isDetached(const Config& config, const WindowPage& page) { return windowOf(config, page).detached; }
std::string windowName(const WindowPage& page) { return std::string(page.title) + "##tmvsWindow_" + page.key; }

int menuPage(const Config& config) { return static_cast<int>(config.value("General.MenuPage", 0.0f)); }
void setMenuPage(Config& config, int id) { config.setValue("General.MenuPage", static_cast<float>(id)); }

void detachPage(Config& config, const WindowPage& page) {
    PageWindow w = windowOf(config, page);
    w.detached = true;
    saveWindow(config, page, w);
    if (menuPage(config) != page.id) return;
    int first = ui::kSettings; // the first page still in the menu
    for (const WindowPage& p : kWindowPages) {
        if (!isDetached(config, p)) {
            first = p.id;
            break;
        }
    }
    setMenuPage(config, first);
}
void attachPage(Config& config, const WindowPage& page) {
    PageWindow w = windowOf(config, page);
    w.detached = false;
    saveWindow(config, page, w);
    setMenuPage(config, page.id);
}
void showWindow(Config& config, const WindowPage& page) { // in front, and open if it was minimized
    PageWindow w = windowOf(config, page);
    w.minimized = false;
    saveWindow(config, page, w);
    ImGui::SetWindowFocus(windowName(page).c_str());
}

// menu.cpp:3086 placeWindow: 24 px from the top left; beside the game 30 % of the width (660..1500), or the whole screen.
void placeWindow(bool full, ImGuiCond cond, float sc) {
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const float margin = 24.0f * sc;
    ImVec2 size(display.x - margin * 2.0f, display.y - margin * 2.0f);
    if (!full) size.x = std::clamp(display.x * 0.3f, std::min(660.0f * sc, size.x), std::min(1500.0f * sc, size.x));
    ImGui::SetNextWindowPos(ImVec2(margin, margin), cond);
    ImGui::SetNextWindowSize(size, cond);
}

// menu.cpp:3096 layoutButton.
bool layoutButton(bool full, float sc) {
    const float h = ImGui::GetFrameHeight();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const bool clicked = ImGui::InvisibleButton("layout", ImVec2(h, h));
    const bool hovered = ImGui::IsItemHovered();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(p, ImVec2(p.x + h, p.y + h), hovered ? IM_COL32(70, 130, 230, 255) : IM_COL32(45, 95, 185, 230), 5.0f * sc);
    const ImU32 c = IM_COL32_WHITE;
    const float i = h * 0.24f;
    draw->AddRect(ImVec2(p.x + i, p.y + i), ImVec2(p.x + h - i, p.y + h - i), c, 2.0f, 0, 1.5f);
    if (full) {
        draw->AddRectFilled(ImVec2(p.x + i, p.y + i), ImVec2(p.x + h * 0.55f, p.y + h - i), c, 2.0f);
    } else {
        draw->AddRectFilled(ImVec2(p.x + i + 2.0f, p.y + i + 2.0f), ImVec2(p.x + h - i - 2.0f, p.y + h - i - 2.0f), c, 1.0f);
    }
    if (hovered) ImGui::SetTooltip(full ? "Smaller menu (game visible on the right)" : "Full-screen menu");
    return clicked;
}

// menu.cpp:3115 drawHeader: name and version, then frame rate, Effects, layout and close on the right.
void drawWindowHeader(MenuContext& m, float sc) {
    Config& config = *m.config;
    // The mod's icon left of the name, as tall as the title font, on whole pixels.
    const float iconSize = std::floor(ui::titleSize() + 0.5f);
    const ImTextureID icon = m.icon ? m.icon(static_cast<int>(iconSize)) : ImTextureID{};
    if (icon) {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const ImVec2 at(std::floor(p.x), std::floor(p.y));
        ImGui::Dummy(ImVec2(iconSize, iconSize));
        ImGui::GetWindowDrawList()->AddImageRounded(icon, at, ImVec2(at.x + iconSize, at.y + iconSize), ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f),
                                                    IM_COL32_WHITE, iconSize * 0.18f);
        ImGui::SameLine(0.0f, 8.0f * sc);
    }
    ImGui::PushFont(ui::g_fontTitle);
    ImGui::TextColored(ui::g_accent, "TM VIBRANT SHADERS");
    ImGui::PopFont();
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("%s", m.version.c_str());

    char fps[96];
    std::snprintf(fps, sizeof(fps), config.settings.on(F_AutoQuality) && m.autoQualityReduced ? "%.0f FPS  effects lowered" : "%.0f FPS", ImGui::GetIO().Framerate);
    const float h = ImGui::GetFrameHeight();
    const float right = ImGui::GetContentRegionMax().x;
    const float switchW = h * 1.8f, buttonW = h;
    char effectsLabel[48];
    std::snprintf(effectsLabel, sizeof(effectsLabel), "Effects (%s)", m.effectsKey.c_str());
    const float effectsW = ImGui::CalcTextSize(effectsLabel).x;
    ImGui::SameLine(right - buttonW * 2.0f - switchW - effectsW - ImGui::CalcTextSize(fps).x - 48.0f * sc);
    ImGui::TextDisabled("%s", fps);
    ImGui::SameLine(0.0f, 20.0f * sc);
    ImGui::TextUnformatted(effectsLabel);
    ImGui::SameLine();
    if (ui::toggle("enabled", &config.enabled)) config.markDirty();
    ImGui::SameLine(right - buttonW * 2.0f - 4.0f * sc);
    const bool full = config.value("General.MenuFull", 0.0f) != 0.0f;
    if (layoutButton(full, sc)) config.setValue("General.MenuFull", full ? 0.0f : 1.0f);
    ImGui::SameLine(right - buttonW);
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.78f, 0.20f, 0.20f, 0.90f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.92f, 0.28f, 0.26f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.65f, 0.15f, 0.15f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
    if (ImGui::Button("\xC3\x97", ImVec2(buttonW, h))) m.showOverlay = false; // U+00D7
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Close (%s)", m.menuKey.c_str());
    ImGui::PopStyleColor(4);
    if (!m.shaderAttached) ImGui::TextColored(ImVec4(1, 0.8f, 0.3f, 1), "The shader pack is not running: turn tmvs-look on in Mods.");
    ImGui::Spacing();
}

// menu.cpp:3316 drawNavigation (Exchange and Classic): the pages down the left, the keys at the bottom.
void drawNavigation(MenuContext& m, float sc) {
    Config& config = *m.config;
    const float h = 38.0f * sc;
    ImDrawList* draw = ImGui::GetWindowDrawList();
    ImFont* title = ui::g_fontTitle;
    const int current = pageFor(menuPage(config)).id;
    for (const WindowPage& page : kWindowPages) {
        const bool detached = isDetached(config, page);
        const bool active = current == page.id && !detached;
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float w = ImGui::GetContentRegionAvail().x;
        const bool clicked = ImGui::InvisibleButton(page.title, ImVec2(w, h));
        const bool hovered = ImGui::IsItemHovered();
        // The pop-out symbol at the right end of the tab: a click on it makes the page a window.
        const float iconSize = 18.0f * sc;
        const ImVec2 iconMin(p.x + w - iconSize - 8.0f * sc, p.y + (h - iconSize) * 0.5f), iconMax(iconMin.x + iconSize, iconMin.y + iconSize);
        const bool onIcon = hovered && !detached && ImGui::IsMouseHoveringRect(iconMin, iconMax);
        if (clicked) {
            if (detached) showWindow(config, page);
            else if (onIcon) detachPage(config, page);
            else if (!active) setMenuPage(config, page.id);
        }
        if (hovered) {
            if (detached) ImGui::SetTooltip("%s is in its own window. Click to bring the window to the front.", page.title);
            else if (onIcon) ImGui::SetTooltip("Open %s in its own window", page.title);
            else ImGui::SetTooltip("%s", page.hint);
        }
        if (active || hovered)
            draw->AddRectFilled(p, ImVec2(p.x + w, p.y + h), active ? ui::colour(ui::g_accent, 0.16f) : IM_COL32(255, 255, 255, 14), 6.0f * sc);
        if (active)
            draw->AddRectFilled(ImVec2(p.x, p.y + h * 0.22f), ImVec2(p.x + 3.0f * sc, p.y + h * 0.78f), ui::colour(ui::g_accent, 1.0f), 2.0f);
        const float size = ui::titleSize() * 0.82f;
        draw->AddText(title, size, ImVec2(p.x + 14.0f * sc, p.y + (h - size) * 0.5f),
                      active ? IM_COL32_WHITE : ImGui::GetColorU32(ImGuiCol_Text, detached ? 0.4f : 0.7f), page.title);
        if (detached) {
            // Right-aligned; left out where the title would run into it (the dimmed title and the tooltip say it then).
            const char* mark = "(detached)";
            const float ms = ui::titleSize() * 0.6f;
            const float markX = p.x + w - title->CalcTextSizeA(ms, FLT_MAX, 0.0f, mark).x - 10.0f * sc;
            const float titleEnd = p.x + 14.0f * sc + title->CalcTextSizeA(size, FLT_MAX, 0.0f, page.title).x;
            if (markX > titleEnd + 8.0f * sc) draw->AddText(title, ms, ImVec2(markX, p.y + (h - ms) * 0.5f), ImGui::GetColorU32(ImGuiCol_Text, 0.4f), mark);
        } else if (hovered || active) {
            ui::drawPopOutIcon(draw, iconMin, iconMax, onIcon ? ui::colour(ui::g_accent, 1.0f) : ImGui::GetColorU32(ImGuiCol_Text, 0.45f));
        }
    }
    const float lines = ImGui::GetTextLineHeightWithSpacing() * 3.0f; // TMVS: four, with its frame capture key
    const float space = ImGui::GetContentRegionAvail().y - lines;
    if (space > 0.0f) ImGui::Dummy(ImVec2(0.0f, space));
    ImGui::TextDisabled("%s  menu", m.menuKey.c_str());
    ImGui::TextDisabled("%s  effects on/off", m.effectsKey.c_str());
    ImGui::TextDisabled("Changes save automatically");
}

void drawPageBody(const WindowPage& page, MenuContext& m) {
    ImGui::PushItemWidth(std::min(ImGui::GetContentRegionAvail().x * 0.55f, 360.0f * s_scale));
    ImGui::PushID(page.key);
    page.draw(m);
    ImGui::PopID();
    ImGui::PopItemWidth();
}

// menu.cpp:3463 drawDetachedWindow: one page in a window of its own. Position, size, minimized state and the options are
// saved; closing it (X) puts the page back in the menu's tab bar.
void drawDetachedWindow(const WindowPage& page, MenuContext& m, bool menuOpen) {
    Config& config = *m.config;
    PageWindow w = windowOf(config, page);
    if (!w.detached || (!menuOpen && !w.keepOpen)) return;
    bool save = false;
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const float sc = s_scale;
    ImVec2 size(w.w * sc, w.h * sc), pos(w.x * sc, w.y * sc);
    if (w.w <= 0.0f) {
        // First time: beside the menu, each new window a step further.
        static int s_placed = 0;
        const float step = 36.0f * sc * static_cast<float>(s_placed % 6);
        size = ImVec2(std::min(560.0f * sc, display.x - 40.0f * sc), std::min(560.0f * sc, display.y - 40.0f * sc));
        pos = ImVec2(display.x * 0.35f + step, 60.0f * sc + step);
        s_placed++;
        w.x = pos.x / sc, w.y = pos.y / sc, w.w = size.x / sc, w.h = size.y / sc;
        save = true;
    }
    size.x = std::clamp(size.x, std::min(320.0f * sc, display.x), display.x);
    size.y = std::clamp(size.y, std::min(160.0f * sc, display.y), display.y);
    // Never off the screen (another resolution than when it was saved).
    pos.x = std::clamp(pos.x, 0.0f, std::max(0.0f, display.x - size.x));
    pos.y = std::clamp(pos.y, 0.0f, std::max(0.0f, display.y - std::min(size.y, 40.0f * sc)));
    ImGui::SetNextWindowPos(pos, ImGuiCond_Appearing);
    ImGui::SetNextWindowSize(size, ImGuiCond_Appearing);
    ImGui::SetNextWindowSizeConstraints(ImVec2(std::min(320.0f * sc, display.x), std::min(160.0f * sc, display.y)), ImVec2(FLT_MAX, FLT_MAX));
    ImGui::SetNextWindowCollapsed(w.minimized, ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(ImGui::GetStyle().Colors[ImGuiCol_WindowBg].w * (static_cast<float>(w.opacity) / 100.0f));
    bool open = true;
    const bool visible = ImGui::Begin(windowName(page).c_str(), &open, ImGuiWindowFlags_NoSavedSettings);
    const bool collapsed = ImGui::IsWindowCollapsed();
    // Remember where it is, once the mouse is up (a drag is many positions).
    const ImVec2 at = ImGui::GetWindowPos(), extent = ImGui::GetWindowSize();
    if (!ImGui::IsMouseDown(0) || collapsed != w.minimized) {
        const bool moved = std::fabs(at.x / sc - w.x) > 0.5f || std::fabs(at.y / sc - w.y) > 0.5f || std::fabs(extent.x / sc - w.w) > 0.5f ||
                           std::fabs(extent.y / sc - w.h) > 0.5f;
        if (collapsed != w.minimized || (!collapsed && moved)) {
            w.minimized = collapsed;
            if (!collapsed) {
                w.x = std::round(at.x / sc), w.y = std::round(at.y / sc);
                w.w = std::round(extent.x / sc), w.h = std::round(extent.y / sc);
            }
            save = true;
        }
    }
    if (visible && !collapsed) {
        if (ImGui::SmallButton("Window options")) ImGui::OpenPopup("windowOptions");
        if (ImGui::BeginPopup("windowOptions")) {
            save |= ImGui::Checkbox("Keep open when the menu closes", &w.keepOpen);
            ImGui::SetNextItemWidth(180.0f * sc);
            save |= ImGui::SliderInt("Opacity", &w.opacity, 30, 100, "%d%%");
            if (ImGui::Button("Back to menu")) {
                open = false;
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
        ImGui::Separator();
        // Its own scroll area under the options, like the menu's page area.
        ImGui::BeginChild("body", ImVec2(0.0f, 0.0f));
        ui::g_inWindow = true;
        drawPageBody(page, m);
        ui::g_inWindow = false;
        ImGui::EndChild();
    }
    ImGui::End();
    if (save) saveWindow(config, page, w);
    if (!open) attachPage(config, page);
}

// menu.cpp:3395 drawMenu.
void drawMainWindow(MenuContext& m, float sc) {
    Config& config = *m.config;
    // Placed again when the screen size or the layout changes; otherwise where you left it (menu.cpp:3397-3403).
    const bool full = config.value("General.MenuFull", 0.0f) != 0.0f;
    static ImVec2 s_display(0.0f, 0.0f);
    static bool s_full = false;
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const bool replace = display.x != s_display.x || display.y != s_display.y || full != s_full;
    s_display = display;
    s_full = full;
    placeWindow(full, replace ? ImGuiCond_Always : ImGuiCond_FirstUseEver, sc);
    ImGui::SetNextWindowSizeConstraints(ImVec2(std::min(620.0f * sc, display.x), std::min(480.0f * sc, display.y)), ImVec2(FLT_MAX, FLT_MAX));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(16.0f * sc, 14.0f * sc));
    if (ui::stadium()) ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    const bool open = ImGui::Begin("TM Vibrant Shaders", &m.showOverlay, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar);
    if (ui::stadium()) ImGui::PopStyleColor();
    ImGui::PopStyleVar();
    if (!open) {
        ImGui::End();
        return;
    }
    if (ui::stadium()) ui::glass();
    drawWindowHeader(m, sc);

    if (ui::stadium()) {
        // The pages as round tabs across the top (the ones in windows of their own are reached there).
        std::vector<ui::Tab> list;
        for (const WindowPage& page : kWindowPages) {
            if (!isDetached(config, page)) list.push_back({page.id, page.title, page.hint});
        }
        const int picked = ui::roundTabs(list, pageFor(menuPage(config)).id);
        if (picked >= 0 && picked != menuPage(config)) setMenuPage(config, picked);
    } else {
        ImGui::BeginChild("navigation", ImVec2(170.0f * sc, 0.0f));
        drawNavigation(m, sc);
        ImGui::EndChild();
        ImGui::SameLine(0.0f, 14.0f * sc);
    }

    ImGui::BeginChild("page", ImVec2(0.0f, 0.0f));
    const WindowPage& page = pageFor(menuPage(config));
    if (isDetached(config, page)) {
        ImGui::TextDisabled("%s is in its own window.", page.title);
        if (ImGui::Button("Show window")) showWindow(config, page);
        ImGui::SameLine();
        if (ImGui::Button("Move back")) attachPage(config, page);
    } else {
        ui::withHelp(page.id, page.title, page.hint, [&] { drawPageBody(page, m); });
    }
    ImGui::EndChild();
    // overlay.cpp:503: Esc closes the menu (a popup first, menu.cpp:1397, which closes itself). Only reaches ImGui when
    // the host gives it the keyboard (capture_keyboard).
    if (m.keyboardCaptured && ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId))
        m.showOverlay = false;
    ImGui::End();
}

} // namespace

void detachMenuPage(MenuContext& m, int id) { detachPage(*m.config, pageFor(id)); }

bool drawMenuWindow(MenuContext& m) {
    Config& config = *m.config;
    bool kept = false;
    for (const WindowPage& page : kWindowPages) {
        const PageWindow w = windowOf(config, page);
        kept |= w.detached && w.keepOpen;
    }
    kept &= !m.hideWindows;
    m.windowsKept = kept;
    if (!m.showOverlay && !kept) return false;
    const ui::Frame style(m.h, true); // TMVS' style for our windows, the host's back at the end
    const float sc = s_scale;
    if (m.showOverlay) drawMainWindow(m, sc);
    for (const WindowPage& page : kWindowPages) {
        if (!m.hideWindows) drawDetachedWindow(page, m, m.showOverlay);
    }
    return m.showOverlay;
}

// The entry under Mods in OpenTMF's plugin menu: the look and a way to the window (the pages are in the window).
void drawModsPage(MenuContext& m) {
    Config& config = *m.config;
    const ui::Frame look(m.h, false);
    char label[64];
    std::snprintf(label, sizeof(label), "Open (%s)", m.menuKey.c_str());
    if (ck::buttonRow(m.h, "TMVS menu", label, "All pages of TM Vibrant Shaders in their own window.")) m.showOverlay = true;
    const std::vector<std::string> names = config.presetNames();
    int current = 0;
    for (size_t i = 0; i < names.size(); i++) {
        if (names[i] == config.preset) current = static_cast<int>(i);
    }
    if (ck::comboRowBegin(m.h, "Preset", config.preset.c_str(), "The look. Presets per map type pick it on each map.")) {
        for (size_t i = 0; i < names.size(); i++) {
            if (ImGui::Selectable(names[i].c_str(), static_cast<int>(i) == current)) config.selectPreset(names[i]);
        }
        ck::comboRowEnd(m.h);
    }
    static const char* const kLevels[] = {"Low", "Medium", "High", "Extreme"};
    int level = static_cast<int>(config.intensity);
    if (ck::comboRow(m.h, "Intensity", &level, kLevels, 4, "How strong the preset's effects are.")) config.setIntensity(static_cast<Intensity>(level));
    bool autoMood = config.autoMood;
    if (ck::switchRow(m.h, "Presets per map type", &autoMood, "A preset for day, sunset and night maps.")) {
        config.autoMood = autoMood;
        if (autoMood) config.resumeMoodPresets();
        config.markDirty();
    }
    bool enabled = config.enabled;
    char effects[48];
    std::snprintf(effects, sizeof(effects), "Effects (%s)", m.effectsKey.c_str());
    if (ck::switchRow(m.h, effects, &enabled, nullptr)) {
        config.enabled = enabled;
        config.markDirty();
    }
}

} // namespace tmvs
