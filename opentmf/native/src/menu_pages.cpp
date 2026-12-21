// src/menu.cpp's pages for OpenTMF, with Horizon's ck rows instead of TMVS' own panels. Texts, order, ranges and logic
// are TMVS'; menu.cpp line numbers in the comments. Groups are sections one under the other (TMVS: foldable panels).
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

namespace tmvs {

const char* const kNeedsHost = "Needs OpenTMF";
const char* const kWaitsHost = "Waits for OpenTMF";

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

float s_scale = 1.0f;

bool combo(const char* id, int* v, const char* const* items, int n, float w) {
    ImGui::SetNextItemWidth(w);
    const int cur = *v < 0 ? 0 : (*v >= n ? n - 1 : *v);
    bool changed = false;
    if (ImGui::BeginCombo(id, items[cur])) {
        for (int i = 0; i < n; i++) {
            if (ImGui::Selectable(items[i], i == cur) && i != *v) {
                *v = i;
                changed = true;
            }
        }
        ImGui::EndCombo();
    }
    return changed;
}

// A row's status: the hint OpenTMF needs, a locked state's note.
const char* statusOf(const FieldDef& f) {
    switch (support(f)) {
        case Support::NeedsHost: return kNeedsHost;
        case Support::WaitsHost: return kWaitsHost;
        case Support::Locked: return lockedNote(f);
        default: return nullptr;
    }
}

// Returns true when a setting of the look changed (the caller calls lookEdited, as menu.cpp does).
bool drawFieldRow(MenuContext& m, const FieldDef& f, const char* label, bool enabled = true) {
    if (!supported(f)) return false;
    Config& config = *m.config;
    Look& s = config.settings;
    const HorizonHostApi* h = m.h;
    const ck::Look L = ck::look(h);
    if (!label) label = f.label;
    const int fi = indexOf(f);
    const FieldId id = static_cast<FieldId>(fi);
    const bool locked = support(f) == Support::Locked;
    if (locked) {
        if (lockedValue(f) >= 0.0f) s.v[fi][0] = lockedValue(f); // < 0: the look's own value
        enabled = false;
    }
    const bool differs = !locked && !isMachineSetting(f) && differsFromBase(f, s, config.baseline());
    bool changed = false;
    ImGui::PushID(f.key);
    ck::rowBegin(h, label, f.tip, statusOf(f), enabled);
    const float fh = ImGui::GetFrameHeight();
    float w = std::min(ck::rowControlRoom(), 220.0f * s_scale);
    if (f.kind == kColor) w = fh * 1.6f;
    if (f.kind == kBool) w = 44.0f * s_scale;
    if (differs) {
        // The reset arrow of TMVS: back to the preset's value.
        const float rw = ImGui::CalcTextSize("Reset").x + 12.0f * s_scale;
        ck::rowControl(w + rw + 8.0f * s_scale, fh);
        if (ck::button(L, "Reset", ImVec2(rw, fh))) {
            for (int c = 0; c < 3; c++) s.v[fi][c] = config.baseline().v[fi][c];
            if (same(f.key, "PlanetType")) s[F_PlanetSize] = config.baseline()[F_PlanetSize];
            changed = true;
        }
        if (ImGui::IsItemHovered()) ck::tipBox(h, ("Back to " + config.basePreset() + "'s value").c_str());
    }
    ImGui::BeginDisabled(!enabled);
    const Choice* choice = nullptr;
    for (const Choice& c : kChoices) {
        if (same(c.key, f.key)) choice = &c;
    }
    if (f.kind == kBool) {
        if (ck::switchControl(h, "##sw", s.on(id), enabled)) {
            s[id] = s.on(id) ? 0.0f : 1.0f;
            changed = true;
        }
    } else if (f.kind == kColor) {
        ck::rowControl(w, fh);
        changed |= ImGui::ColorEdit3("##colour", s.v[fi], ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel);
    } else {
        ck::rowControl(w, fh);
        int v = s.i(id);
        if (same(f.key, "VideoHdr")) {
            int pick = !s.on(F_VideoOwnFrames) ? 0 : (s.on(F_VideoHdr) && s.i(F_VideoCodec) >= 2 && s.on(F_Video10Bit)) ? 2 : 1;
            if (combo("##v", &pick, kRanges, 3, w)) {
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
            if (combo("##v", &pick, kSamples, 3, w)) {
                s[id] = static_cast<float>(2 << pick);
                changed = true;
            }
        } else if (same(f.key, "WaterLook")) {
            int pick = v == 0 ? 0 : 1;
            if (combo("##v", &pick, kWaterLooks, 2, w)) {
                s[id] = pick ? 3.0f : 0.0f;
                changed = true;
            }
        } else if (same(f.key, "TextureFiltering")) {
            int pick = v >= 16 ? 4 : (v >= 8 ? 3 : (v >= 4 ? 2 : (v >= 2 ? 1 : 0)));
            if (combo("##v", &pick, kFiltering, 5, w)) {
                s[id] = pick ? static_cast<float>(1 << pick) : 0.0f;
                changed = true;
            }
        } else if (same(f.key, "SkyMode")) {
            if (combo("##v", &v, kSkyModes, 6, w)) {
                s[id] = static_cast<float>(v);
                applySkyDefaults(s, v);
                changed = true;
            }
        } else if (same(f.key, "PlanetType")) {
            int pick = s[F_PlanetSize] > 0.0f ? v + 1 : 0;
            if (combo("##v", &pick, kPlanetChoices, 5, w)) {
                if (pick == 0) {
                    s[F_PlanetSize] = 0.0f;
                } else {
                    s[id] = static_cast<float>(pick - 1);
                    if (s[F_PlanetSize] <= 0.0f) s[F_PlanetSize] = 1.0f;
                }
                changed = true;
            }
        } else if (same(f.key, "PlanetView")) {
            if (combo("##v", &v, kPlanetViews, 3, w)) {
                s[id] = static_cast<float>(v);
                if (v == 2 && s.i(F_SkyMode) == 5) applyOnTheRings(s);
                changed = true;
            }
        } else if (choice) {
            if (combo("##v", &v, choice->items, choice->n, w)) {
                s[id] = static_cast<float>(v);
                changed = true;
            }
        } else if (f.kind == kInt) {
            ImGui::SetNextItemWidth(w);
            if (ImGui::SliderInt("##v", &v, static_cast<int>(f.min), static_cast<int>(f.max), "%d")) {
                s[id] = static_cast<float>(v);
                changed = true;
            }
        } else {
            const char* format = same(f.key, "TargetFPS") || same(f.key, "VideoShutter") ? "%.0f"
                                 : same(f.key, "VideoBitrate")                          ? (s[id] <= 0.0f ? "Auto" : "%.1f")
                                                                                         : "%.2f";
            ImGui::SetNextItemWidth(w);
            changed |= ImGui::SliderFloat("##v", &s.v[fi][0], f.min, f.max, format);
        }
    }
    ImGui::EndDisabled();
    ck::rowEnd(h);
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

// menu.cpp:1979 settingsPanel: a section with the rows this game can do and the current choices use.
bool settingsSection(MenuContext& m, const char* title, const Entries& entries) {
    int rows = 0;
    for (const auto& e : entries) {
        const FieldDef* f = findField(e.first);
        if (f && supported(*f) && isRelevant(*f, m.config->settings)) rows++;
    }
    if (!rows) return false;
    ck::sectionHeading(m.h, title);
    bool look = false;
    for (const auto& e : entries) look |= drawKey(m, e.first, e.second);
    return look;
}

void edited(MenuContext& m, bool look) {
    if (look) m.config->lookEdited();
}

// A value of the other pages (photo mode, clips, misc): saved under its key, waits for OpenTMF.
bool hostSwitch(MenuContext& m, const char* key, const char* label, bool fallback, const char* tip) {
    bool v = m.config->value(key, fallback ? 1.0f : 0.0f) != 0.0f;
    if (ck::switchRow(m.h, label, &v, tip, kNeedsHost)) m.config->setValue(key, v ? 1.0f : 0.0f);
    return v;
}

void hostSlider(MenuContext& m, const char* key, const char* label, float fallback, float lo, float hi, const char* format, const char* tip) {
    float v = m.config->value(key, fallback);
    if (ck::sliderFloatRow(m.h, label, &v, lo, hi, format, tip, kNeedsHost)) m.config->setValue(key, v);
}

void hostCombo(MenuContext& m, const char* key, const char* label, int fallback, const char* const* items, int n, const char* tip) {
    int v = static_cast<int>(m.config->value(key, static_cast<float>(fallback)));
    if (ck::comboRow(m.h, label, &v, items, n, tip, kNeedsHost)) m.config->setValue(key, static_cast<float>(v));
}

// --- confirm and save dialogs (menu.cpp:1384 confirm, 1629 savePresetPopup) -----------------------------------------
bool confirm(const char* title, const std::string& question, const char* yes) {
    bool ok = false;
    if (ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted(question.c_str());
        if (ImGui::Button(yes)) {
            ok = true;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    return ok;
}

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
        // TMVS: "The current game view becomes its picture." OpenTMF has no screenshot for plugins yet.
        ImGui::TextDisabled("No picture: %s.", kNeedsHost);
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

ImU32 colour(const ImVec4& c, float a) { return ImGui::ColorConvertFloat4ToU32(ImVec4(c.x, c.y, c.z, a)); }

bool presetCard(MenuContext& m, const std::string& name, bool active, float width) {
    Config& config = *m.config;
    const ck::Palette pal = ck::palette(m.h);
    const LookInfo& info = lookInfo(m, name);
    const float imageH = width * 9.0f / 16.0f;
    const float pad = 8.0f * s_scale;
    const float textH = ImGui::GetFontSize() * 2.0f + pad * 2.0f;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const ImVec2 q(p.x + width, p.y + imageH + textH);
    ImGui::PushID(name.c_str());
    const bool clicked = ImGui::InvisibleButton("card", ImVec2(width, imageH + textH));
    const bool hovered = ImGui::IsItemHovered();
    const float rounding = 6.0f * s_scale;
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(p, q, hovered ? IM_COL32(255, 255, 255, 28) : IM_COL32(255, 255, 255, 14), rounding);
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
    draw->AddText(ImVec2(p.x + pad, imageEnd.y - ImGui::GetFontSize() - pad * 0.7f), IM_COL32_WHITE, name.c_str());
    const float dot = 3.2f * s_scale, gap = 9.0f * s_scale;
    const ImVec2 badge(q.x - pad - gap * 3.0f - 4.0f * s_scale, p.y + pad);
    draw->AddRectFilled(badge, ImVec2(q.x - pad, badge.y + gap + 6.0f * s_scale), IM_COL32(0, 0, 0, 150), gap);
    for (int i = 0; i < 3; i++) {
        const ImVec2 c(badge.x + 2.0f * s_scale + gap * (static_cast<float>(i) + 0.5f) + 2.0f * s_scale, badge.y + (gap + 6.0f * s_scale) * 0.5f);
        draw->AddCircleFilled(c, dot, i < info.cost ? colour(pal.accent, 1.0f) : IM_COL32(255, 255, 255, 85));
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
        draw->AddRectFilled(a, b, active ? colour(pal.accent, 1.0f) : IM_COL32(60, 170, 255, 230), (b.y - a.y) * 0.5f);
        draw->AddText(ImVec2(a.x + 6.0f * s_scale, a.y + 2.0f * s_scale), IM_COL32(15, 12, 8, 255), tag);
    }
    const int b = builtInIndex(name);
    const std::string line = b >= 0 ? std::string() : description(m, name);
    const char* blurb = b >= 0 ? kBuiltIn[b].blurb : (line.empty() ? "Right-click to add a description." : line.c_str());
    const ImVec4 clip(p.x + pad, imageEnd.y + pad, q.x - pad, q.y - pad * 0.5f);
    draw->AddText(nullptr, 0.0f, ImVec2(clip.x, clip.y), ImGui::GetColorU32(ImGuiCol_TextDisabled), blurb, nullptr, width - pad * 2.0f, &clip);
    if (active) draw->AddRect(p, q, colour(pal.accent, 1.0f), rounding, 0, 2.0f * s_scale);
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
            ImGui::MenuItem("Update picture", nullptr, false, false);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s: a screenshot of the game view.", kNeedsHost);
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

void addCard(MenuContext& m, float width) {
    const ck::Palette pal = ck::palette(m.h);
    const float pad = 8.0f * s_scale;
    const float h = width * 9.0f / 16.0f + ImGui::GetFontSize() * 2.0f + pad * 2.0f;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    if (ImGui::InvisibleButton("add", ImVec2(width, h))) ImGui::OpenPopup("save preset");
    const bool hovered = ImGui::IsItemHovered();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImU32 line = hovered ? colour(pal.accent, 1.0f) : IM_COL32(255, 255, 255, 70);
    draw->AddRect(p, ImVec2(p.x + width, p.y + h), line, 6.0f * s_scale, 0, 1.5f * s_scale);
    const ImVec2 c(p.x + width * 0.5f, p.y + h * 0.42f);
    const float arm = 14.0f * s_scale;
    draw->AddLine(ImVec2(c.x - arm, c.y), ImVec2(c.x + arm, c.y), line, 3.0f * s_scale);
    draw->AddLine(ImVec2(c.x, c.y - arm), ImVec2(c.x, c.y + arm), line, 3.0f * s_scale);
    const char* label = "New preset";
    const ImVec2 size = ImGui::CalcTextSize(label);
    draw->AddText(ImVec2(c.x - size.x * 0.5f, c.y + arm + 10.0f * s_scale), line, label);
}

template <typename Draw>
void cardGrid(MenuContext& m, int count, Draw drawCard) {
    const float spacing = 12.0f * s_scale;
    const float avail = ck::roomWidth(m.h);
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

bool chip(MenuContext& m, const char* label, bool on) { return ck::button(ck::look(m.h), label, ImVec2(0, 0), on); }

void pageTitle(MenuContext& m, const char* subtitle) { ck::note(m.h, "%s", subtitle); }

void copyRow(MenuContext& m, const char* label, const std::string& text, const char* tip) {
    if (ck::buttonRow(m.h, label, "Copy", tip, text.c_str())) ImGui::SetClipboardText(text.c_str());
}

// The LUT section (menu.cpp:1997 lutPanel).
void lutSection(MenuContext& m) {
    Config& config = *m.config;
    ck::sectionHeading(m.h, "Colour look (LUT)");
    const char* current = config.lutFile.empty() ? "None" : config.lutFile.c_str();
    if (ck::comboRowBegin(m.h, "Look", current, "3D .cube files in the LUT folder, applied after the preset's own colours.")) {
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
        ck::comboRowEnd(m.h);
    }
    if (!config.lutFile.empty()) {
        float amount = config.lutAmount;
        if (ck::sliderFloatRow(m.h, "Amount", &amount, 0.0f, 1.0f, "%.2f")) {
            config.lutAmount = amount;
            config.markDirty();
        }
    }
    copyRow(m, "LUT folder", m.dataFolder + "/luts", "Put .cube files here. They show up after a restart of OpenTMF.");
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
        if (ImGui::IsItemHovered()) ck::tipBox(m.h, presets[i].tip);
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
// Bound in plugin.json to keys OpenTMF builds on 21./22.12.2026 (the list of what it has to provide). A key OpenTMF has
// comes off this list, nothing else.
const char* const kWaiting[] = {"GhostTint", "GhostColor", "GhostVisibility", "DofAutofocus", "CarHeadlights", "CarHeadlightRange",
                                "CarHeadlightBeam", "NeonTrail", "TrailColor", "TrailWidth", "TrailTyres", "TrailDuration",
                                "TrailKeepRuns", "CasterAlphaTest", "GameSkyClouds", "OverlapFix", "WeatherSound", "MSAASamples",
                                "RenderScale", "FsrSharpness"};
} // namespace

Support support(const FieldDef& f) {
    if (lockedField(f)) return Support::Locked;
    for (const char* key : kWaiting) {
        if (same(key, f.key)) return Support::WaitsHost;
    }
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
    s_scale = ck::uiScale(m.h);
    static double s_scanned = -10.0;
    if (ImGui::GetTime() - s_scanned > 2.0) {
        s_scanned = ImGui::GetTime();
        config.rescanUserPresets();
    }
    pageTitle(m, "Hover to preview, click to apply, right-click for more.");
    static int s_filter = kAll;
    static const char* const kFilters[] = {"All", "Day", "Night", "Weather", "Lightweight"};
    for (int f = 0; f < kFilterCount; f++) {
        if (f) ImGui::SameLine();
        if (chip(m, kFilters[f], s_filter == f)) s_filter = f;
    }
    ImGui::SameLine(0.0f, 24.0f * s_scale);
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("Live preview");
    ImGui::SameLine();
    if (ck::toggle(ck::look(m.h), "live", ImVec2(44.0f * s_scale, 22.0f * s_scale), config.hoverPreview)) {
        config.hoverPreview = !config.hoverPreview;
        config.markDirty();
    }
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("Intensity");
    if (ImGui::IsItemHovered()) ck::tipBox(m.h, tipFor("Intensity"));
    for (int i = 0; i < static_cast<int>(Intensity::Count); i++) {
        ImGui::SameLine();
        const Intensity level = static_cast<Intensity>(i);
        if (chip(m, intensityName(level), config.intensity == level)) config.setIntensity(level);
        if (ImGui::IsItemHovered()) ck::tipBox(m.h, tipFor(intensityName(level)));
    }
    ImGui::Spacing();

    if (config.preset == kCustomPreset) {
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
        ImGui::Spacing();
    }

    std::vector<std::string> builtIn;
    for (int i = 0; i < kPresetCount; i++) {
        if (passes(s_filter, lookInfo(m, kBuiltIn[i].name))) builtIn.push_back(kBuiltIn[i].name);
    }
    const std::string current = config.mapLookActive() ? std::string() : config.preset;
    cardGrid(m, static_cast<int>(builtIn.size()), [&](int i, float width) {
        const std::string& name = builtIn[static_cast<size_t>(i)];
        if (presetCard(m, name, name == current, width)) config.selectPreset(name);
    });
    if (builtIn.empty()) ImGui::TextDisabled("No presets match this filter.");

    ck::sectionHeading(m.h, "Your presets");
    std::vector<std::string> own;
    for (const std::string& name : config.userPresets()) {
        if (passes(s_filter, lookInfo(m, name))) own.push_back(name);
    }
    cardGrid(m, static_cast<int>(own.size()) + 1, [&](int i, float width) {
        if (i == static_cast<int>(own.size())) {
            addCard(m, width);
            return;
        }
        const std::string& name = own[static_cast<size_t>(i)];
        if (presetCard(m, name, name == current, width)) config.selectPreset(name);
    });
    savePresetPopup(m);
    // TMVS: "Open presets folder" (Explorer). A plugin can't open a folder on every platform: its path to copy.
    copyRow(m, "Presets folder", config.presetDir(), "Each preset is a .ini file plus a .jpg picture. Copy both to share it.");

    static std::string s_shareStatus;
    if (ImGui::Button("Copy share code")) {
        ImGui::SetClipboardText(config.shareCode().c_str());
        s_shareStatus = "Share code copied.";
    }
    if (ImGui::IsItemHovered()) ck::tipBox(m.h, tipFor("ShareCopy"));
    ImGui::SameLine();
    if (ImGui::Button("Paste share code")) {
        const char* text = ImGui::GetClipboardText();
        config.applyShareCode(text ? text : "", s_shareStatus);
    }
    if (ImGui::IsItemHovered()) ck::tipBox(m.h, tipFor("SharePaste"));
    if (!s_shareStatus.empty()) {
        ImGui::SameLine();
        ImGui::TextDisabled("%s", s_shareStatus.c_str());
    }
}

// --- Customize (menu.cpp:2047) -------------------------------------------------------------------------------------------
void drawCustomizePage(MenuContext& m) {
    s_scale = ck::uiScale(m.h);
    Config& config = *m.config;
    pageTitle(m, "The settings most players want. Every setting is in Studio.");
    bool look = false;
    look |= settingsSection(m, "Light and shadows",
                            {{"ShadowStrength", "Shadows"}, {"LongShadows", "Long shadows"}, {"AOStrength", "Ambient occlusion"},
                             {"NeonLight", "Neon light spill"}, {"CarHeadlights", "Car headlights"}, {"GodRays", "Light shafts"}});
    look |= settingsSection(m, "Sky",
                            {{"SkyMode", "Sky"}, {"SkyRotation", "Turn the sky"}, {"StarAmount", "Stars"}, {"AuroraSpeed", "Aurora movement"},
                             {"PlanetType", "Planet"}, {"PlanetSize", "Planet size"}, {"PlanetView", "Planet view"},
                             {"PlanetAzimuth", "Planet direction"}, {"PlanetElevation", "Planet height"}, {"SkyEffectSize", "Black hole size"},
                             {"BlackHoleAzimuth", "Black hole direction"}, {"BlackHoleElevation", "Black hole height"}, {"VolumetricClouds", "Clouds"}});
    look |= settingsSection(m, "Bloom and lens",
                            {{"Bloom", "Glow"}, {"BloomRadius", "Glow radius"}, {"HighlightBoost", "Light intensity"}, {"BorderGlow", "Neon borders"},
                             {"Floodlights", "Floodlights"}, {"LensFlare", "Lens flare"}, {"ChromaticAberration", "Colour fringes"},
                             {"Vignette", "Vignette"}, {"FilmGrain", "Film grain"}});
    look |= settingsSection(m, "Colour", {{"Exposure", "Brightness"}, {"Contrast", "Contrast"}, {"Saturation", "Saturation"}});
    look |= settingsSection(m, "Weather",
                            {{"Rain", "Rain"}, {"Snow", "Snow"}, {"SnowCover", "Snow on the ground"}, {"Wetness", "Wet roads"},
                             {"Lightning", "Lightning"}, {"WeatherShelter", "Dry under roofs"}, {"LensDrops", "Drops on the lens"},
                             {"Spray", "Car spray"}, {"WeatherSound", "Weather volume"}, {"WaterSurfaces", "Water"},
                             {"WaterClarity", "Water clarity"}, {"WaterSplash", "Water splash"}, {"Reflections", "Reflections"},
                             {"ReflectionBlur", "Reflection blur"}});
    look |= settingsSection(m, "Neon trail",
                            {{"NeonTrail", "Neon trail"}, {"TrailColor", "Colour"}, {"TrailWidth", "Width (m)"}, {"TrailTyres", "Tyre lines"},
                             {"TrailDuration", "Trail fade (s)"}, {"TrailKeepRuns", "Earlier runs"}});
    look |= settingsSection(m, "Cinematic",
                            {{"MotionBlur", "Motion blur"}, {"DepthOfField", "Depth of field"}, {"DofAutofocus", "Focus on"},
                             {"CinematicOnlyInReplays", nullptr}});
    look |= settingsSection(m, "Image quality",
                            {{"AntiAliasing", "Anti-aliasing"}, {"MSAASamples", "Anti-aliasing quality"}, {"TextureFiltering", "Texture filtering"},
                             {"RoadSheenFix", "Road sheen fix"}, {"Sharpen", "Sharpening"}, {"Quality", "Effect quality"},
                             {"AutoQuality", "Auto quality"}});
    edited(m, look);
    if (config.preset == kCustomPreset) {
        ImGui::Spacing();
        if (ImGui::Button("Save as preset")) ImGui::OpenPopup("save preset");
        savePresetPopup(m);
        ImGui::SameLine();
        if (ImGui::Button("Discard changes")) ImGui::OpenPopup("Discard changes?");
        if (confirm("Discard changes?", "Discard all changes to " + config.basePreset() + "?", "Discard")) config.revertToBase();
    }
}

// --- Studio (menu.cpp:2138) ----------------------------------------------------------------------------------------------
void drawStudioPage(MenuContext& m) {
    s_scale = ck::uiScale(m.h);
    Config& config = *m.config;
    pageTitle(m, "All settings of the current preset.");
    const std::string base = config.basePreset();
    const bool changed = config.preset == kCustomPreset;
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("Preset:");
    ImGui::SameLine();
    ImGui::TextColored(ck::palette(m.h).accent, "%s", config.mapLookActive() ? kMapLookPreset : base.c_str());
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
    ImGui::SameLine();
    if (ImGui::Button("Reset preset")) ImGui::OpenPopup("Reset preset?");
    if (confirm("Reset preset?", "Reset all settings to " + config.basePreset() + "?", "Reset")) config.revertToBase();
    // Debug view (menu.cpp:2170): the renderer's buffers, OpenTMF's to show.
    static const char* const kDebugViews[] = {"Final image", "Depth", "Normals", "Ambient occlusion", "Sun shadows", "Light shafts", "Bloom",
                                              "Long shadows", "Materials (game draws)"};
    ck::comboRow(m.h, "Debug view", &m.debugView, kDebugViews, 9, nullptr, kWaitsHost);
    static char query[48] = "";
    ImGui::SetNextItemWidth(std::min(ck::columnWidth(m.h), 360.0f * s_scale));
    ImGui::InputTextWithHint("##search", "Search settings", query, sizeof(query));
    if (query[0]) {
        ImGui::SameLine();
        if (ImGui::Button("x##clearsearch")) query[0] = 0;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Clear");
    }
    const bool searching = query[0] != 0;
    if (!searching || containsNoCase("Colour look LUT", query)) lutSection(m);
    const Look& s = config.settings;
    bool look = false, any = false;
    const char* shownCategory = nullptr;
    for (const FieldDef& f : kFields) {
        if (legacyAntiAliasingField(f)) continue;
        const bool match = !searching || containsNoCase(f.label, query) || containsNoCase(f.key, query) || containsNoCase(f.category, query);
        if (!match || !supported(f) || (!searching && !isRelevant(f, s))) continue;
        if (!shownCategory || !same(shownCategory, f.category)) {
            shownCategory = f.category;
            bool marked = false; // menu.cpp: a dot on a panel with changes
            for (const FieldDef& g : kFields) {
                if (same(g.category, f.category) && supported(g) && !isMachineSetting(g) && differsFromBase(g, s, config.baseline())) marked = true;
            }
            ck::sectionHeading(m.h, marked ? (std::string(f.category) + "  *").c_str() : f.category);
        }
        const bool relevant = isRelevant(f, s);
        any = true;
        look |= drawFieldRow(m, f, nullptr, relevant);
        if (!relevant && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            ImGui::SetTooltip("%s", same(f.key, "FsrSharpness") ? "FSR runs only with Render scale (FSR) below 1.00: set that first"
                                    : same(f.key, "Sharpen")    ? "Render scale (FSR) is below 1.00: FSR sharpening sharpens instead"
                                                                : "No effect with the current settings");
        }
    }
    if (searching && !any) ImGui::TextDisabled("Nothing found.");
    edited(m, look);
}

// --- Maps (menu.cpp:2282) ------------------------------------------------------------------------------------------------
void drawMapsPage(MenuContext& m) {
    s_scale = ck::uiScale(m.h);
    Config& config = *m.config;
    pageTitle(m, "A preset for day, sunset and night maps. The type is detected from the map's lighting.");
    if (ck::switchRow(m.h, "Preset per map type", &config.autoMood, nullptr, (std::string("this map: ") + moodName(config.mood)).c_str())) {
        if (config.autoMood) config.resumeMoodPresets();
        config.markDirty();
    }
    if (config.autoMood && config.manualPick) {
        ck::note(m.h, "%s stays on this map. The next map gets its map type preset.", config.preset.c_str());
        if (ImGui::Button("Use map type presets")) config.resumeMoodPresets();
    }
    ImGui::BeginDisabled(!config.autoMood);
    static const char* const kLabels[] = {"Day maps", "Sunset maps", "Night maps"};
    const std::vector<std::string> names = config.presetNames();
    for (int i = 0; i < static_cast<int>(Mood::Count); i++) {
        std::string& mp = config.moodPreset[i];
        ImGui::PushID(i);
        const bool thisMap = static_cast<int>(config.mood) == i;
        if (ck::comboRowBegin(m.h, kLabels[i], mp.empty() ? "Keep current" : mp.c_str(), nullptr, thisMap ? "THIS MAP" : nullptr)) {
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
            ck::comboRowEnd(m.h);
        }
        ImGui::PopID();
    }
    ImGui::EndDisabled();

    ck::sectionHeading(m.h, "Author's Shader");
    ck::note(m.h, "A preset stored inside a map. Players with the mod see the map with it.");
    bool mapLooks = config.useMapLooks;
    if (ck::switchRow(m.h, "Author's Shaders", &mapLooks, nullptr, config.mapLookActive() ? "active on this map" : nullptr)) config.setUseMapLooks(mapLooks);
    // Writing the map's comments: OpenTMF's editor has no function for plugins yet.
    ck::buttonRow(m.h, "Set as Author's Shader", "Set", "Stores the current preset in the map open in the editor.", kNeedsHost, false);
    static std::string s_result;
    if (ck::buttonRow(m.h, "Map code", "Copy", "Paste it into the map's comments in the editor.", s_result.empty() ? nullptr : s_result.c_str())) {
        ImGui::SetClipboardText(config.mapTag().c_str());
        s_result = "Copied.";
    }
}

// --- Performance (menu.cpp:2392) -----------------------------------------------------------------------------------------
void drawPerformancePage(MenuContext& m) {
    s_scale = ck::uiScale(m.h);
    pageTitle(m, "Frame rate target and the cost of each effect on your GPU.");
    ck::sectionHeading(m.h, "Performance", true);
    bool look = drawKey(m, "AutoQuality");
    look |= drawKey(m, "TargetFPS");
    look |= drawKey(m, "Quality");
    look |= drawKey(m, "RenderScale");
    look |= drawKey(m, "FsrSharpness");
    edited(m, look);
    ck::sectionHeading(m.h, "Cost per effect");
    ck::note(m.h, "%s: the GPU time of each pass.", kNeedsHost);
}

// --- Video export (menu.cpp:2729) ----------------------------------------------------------------------------------------
void drawVideoPage(MenuContext& m) {
    s_scale = ck::uiScale(m.h);
    pageTitle(m, "Settings for Shoot video in the replay editor.");
    ck::note(m.h, "%s: the video export of the replay editor. The settings are kept until it can.", kNeedsHost);
    ck::sectionHeading(m.h, "For");
    videoPresetRow(m, kVideoPresets, sizeof(kVideoPresets) / sizeof(kVideoPresets[0]));
    ImGui::TextDisabled("Look");
    videoPresetRow(m, kVideoLooks, sizeof(kVideoLooks) / sizeof(kVideoLooks[0]));
    ck::sectionHeading(m.h, "Recommended dialog settings");
    ImGui::BulletText("Size 1440p or 4K, 60 fps");
    ImGui::BulletText("High quality on, 4 samples, or 9 with motion blur");
    settingsSection(m, "Format",
                    {{"VideoCodec", nullptr}, {"VideoHdr", "Dynamic range"}, {"VideoQuality", nullptr}, {"Video10Bit", nullptr}, {"VideoBitrate", nullptr},
                     {"VideoEncoder", nullptr}, {"VideoFfmpegPreset", nullptr}, {"VideoHdrPeak", nullptr}, {"VideoHdrWhite", nullptr}});
    settingsSection(m, "Rendering",
                    {{"VideoExportBest", nullptr}, {"VideoShutter", nullptr}, {"VideoLensDof", nullptr}, {"VideoGrain", nullptr},
                     {"VideoAspect", nullptr}, {"VideoSoundRender", nullptr}});
}

// --- Resource packs (menu.cpp:2494) --------------------------------------------------------------------------------------
void drawPacksPage(MenuContext& m) {
    s_scale = ck::uiScale(m.h);
    pageTitle(m, "Texture mods from Skins\\<Environment>\\Mod, on every map.");
    ck::note(m.h, "%s: texture packs for every map, per map type.", kNeedsHost);
    hostSwitch(m, "Packs.ReplaceMapMod", "Also replace a map's own mod", false, "Off: maps with their own mod keep it.");
}

// --- Misc (src/misc/misc.cpp:432) ----------------------------------------------------------------------------------------
void drawMiscPage(MenuContext& m) {
    s_scale = ck::uiScale(m.h);
    pageTitle(m, "Only the track's shape and your times: no checkpoint positions, no ghost paths. Drag and resize the windows while this menu is open.");
    ck::sectionHeading(m.h, "Minimap");
    if (hostSwitch(m, "Misc.Minimap", "Minimap", false, "In replays and exported videos, never while you drive.")) {
        hostSlider(m, "Misc.MapSize", "Size", 260.0f, 120.0f, 800.0f, "%.0f px", "At 1440p; smaller screens scale it down.");
        hostSlider(m, "Misc.MapOpacity", "Opacity", 0.85f, 0.2f, 1.0f, "%.2f", nullptr);
        hostSwitch(m, "Misc.MapAttached", "Top right", true, "Off: where you drag it. Videos keep it top right.");
        hostSwitch(m, "Misc.MapTextured", "Real look", true, "The blocks as the game draws them, seen from above. Off: plain squares.");
        if (hostSwitch(m, "Misc.MapAutoZoom", "Auto zoom", true, "Follows the car: closer when slow, wider when fast. Off: the whole map.")) {
            hostSlider(m, "Misc.MapZoom", "Zoom", 1.0f, 0.5f, 2.0f, "%.2fx", nullptr);
            hostSwitch(m, "Misc.MapRotate", "Rotate with car", true, "The car points up. Off: north up.");
        }
    }
    ck::sectionHeading(m.h, "Split times");
    if (hostSwitch(m, "Misc.Splits", "Split times", false, "Your time at each checkpoint against a reference, and each sector after the finish.")) {
        hostSlider(m, "Misc.SplitWidth", "Width", 260.0f, 160.0f, 800.0f, "%.0f px", nullptr);
        hostSlider(m, "Misc.SplitOpacity", "Opacity", 1.0f, 0.2f, 1.0f, "%.2f", "The background of the split times and the Session panel.");
        hostSwitch(m, "Misc.SplitBar", "Sector clock", true, "Time in the current sector against the reference's sector time.");
        hostSwitch(m, "Misc.SplitAttached", "Top right", true, "Off: where you drag it.");
        if (hostSwitch(m, "Misc.Session", "Session panel", true, "Attempts, best, median and last times, theoretical best, sector speeds."))
            hostSwitch(m, "Misc.SessionAttached", "Attach to split times", true, "Sits under the split times and moves with them.");
    }
    ck::sectionHeading(m.h, "Finish effects");
    static const char* const kEffects[] = {"Off", "Subtle", "Big"};
    hostCombo(m, "Misc.FinishEffect", "Finish effect", 0, kEffects, 3, "Confetti at the finish, fireworks for a new best. Never in photos or videos.");
}

// --- Clips (src/clips/clips.cpp:1072, defaults src/clips/settings.h:10) ----------------------------------------------------
void drawClipsPage(MenuContext& m) {
    s_scale = ck::uiScale(m.h);
    pageTitle(m, "Your runs saved as MP4 videos, right after the finish or on a key.");
    ck::sectionHeading(m.h, "Saving", true);
    if (hostSwitch(m, "Clips.Enabled", "Instant replay", false, "Keeps the last seconds in memory, so runs can be saved. Off: nothing is recorded.")) {
        const int onFinish = static_cast<int>(m.config->value("Clips.OnFinish", 1.0f));
        bool best = onFinish >= 1;
        if (ck::switchRow(m.h, "Save best runs", &best, "A personal best is saved from shortly before the start to shortly after the finish.", kNeedsHost))
            m.config->setValue("Clips.OnFinish", best ? 1.0f : 0.0f);
        if (best) {
            bool every = onFinish == 2;
            if (ck::switchRow(m.h, "Every finish", &every, nullptr, kNeedsHost)) m.config->setValue("Clips.OnFinish", every ? 2.0f : 1.0f);
        }
        hostSlider(m, "Clips.Before", "Before start", 3.0f, 0.0f, 10.0f, "%.0f s", nullptr);
        hostSlider(m, "Clips.After", "After finish", 3.0f, 0.0f, 10.0f, "%.0f s", nullptr);
        hostSwitch(m, "Clips.CheckpointClips", "Checkpoint clips", false,
                   "Saves each sector as its own clip when you pass a checkpoint (from the checkpoint before, to 1 s after).");
        static const char* const kSeconds[] = {"30 s", "60 s", "90 s"};
        hostCombo(m, "Clips.KeySeconds", "Last seconds", 0, kSeconds, 3, nullptr);
    }
    ck::sectionHeading(m.h, "Recording");
    if (!hostSwitch(m, "Clips.AdaptiveBuffer", "Adaptive buffer", true, "Author time x 1.5 + 10 s, at least 60 s."))
        hostSlider(m, "Clips.BufferSeconds", "Buffer", 60.0f, 15.0f, 300.0f, "%.0f s", nullptr);
    static const char* const kHeights[] = {"Game's size", "720p", "1080p", "1440p"};
    hostCombo(m, "Clips.Height", "Size", 2, kHeights, 4, nullptr);
    static const char* const kFps[] = {"30", "60"};
    hostCombo(m, "Clips.Fps", "Frame rate", 1, kFps, 2, nullptr);
    hostSlider(m, "Clips.Bitrate", "Bitrate", 12.0f, 4.0f, 50.0f, "%.0f Mbit/s", nullptr);
    static const char* const kClipEncoders[] = {"Auto", "NVIDIA", "Windows"};
    hostCombo(m, "Clips.Encoder", "Encoder", 0, kClipEncoders, 3, "Auto: NVIDIA's encoder, else the graphics card's through Windows.");
    static const char* const kSound[] = {"Game", "Game + mic", "All sound"};
    hostCombo(m, "Clips.SoundSource", "Sound", 0, kSound, 3, "Game + mic: your default microphone too. All sound: everything the PC plays.");
    hostSwitch(m, "Clips.NoHud", "Without HUD", false, nullptr);
    hostSwitch(m, "Clips.Toast", "Saved message", true, nullptr);
}

// --- Settings (menu.cpp:2881) --------------------------------------------------------------------------------------------
void drawSettingsPage(MenuContext& m) {
    s_scale = ck::uiScale(m.h);
    Config& config = *m.config;
    pageTitle(m, "General options. They are not part of presets.");
    ck::sectionHeading(m.h, "Presets and maps", true);
    if (ck::switchRow(m.h, "Preset per map type", &config.autoMood,
                      "Day, sunset and night maps each use their own preset (see Maps). Off: one preset everywhere.\n"
                      "A preset you pick stays on that map. The next map gets its type's preset.")) {
        if (config.autoMood) config.resumeMoodPresets();
        config.markDirty();
    }
    if (ck::switchRow(m.h, "Remember preset picks", &config.rememberMoodPick,
                      "On: a preset picked on a night map becomes the night preset (same for day and sunset).\nOff: only the Maps page sets them.",
                      nullptr, config.autoMood))
        config.markDirty();
    bool mapLooks = config.useMapLooks;
    if (ck::switchRow(m.h, "Author's Shaders", &mapLooks, "Use the preset a map's author stored in the map.")) config.setUseMapLooks(mapLooks);

    ck::sectionHeading(m.h, "Menu");
    ck::note(m.h, "Theme follows OpenTMF.");
    if (ck::switchRow(m.h, "Live preview", &config.hoverPreview, "Hovering over a preset shows it in the game.")) config.markDirty();
    if (ck::switchRow(m.h, "Check for updates", &config.checkUpdates, "Checks GitHub for a new version when the game starts.",
                      "OpenTMF's plugin list updates it."))
        config.markDirty();

    ck::sectionHeading(m.h, "Hotkeys");
    ck::valueRow(m.h, "Menu", m.menuKey.c_str(), "Opens this menu.");
    ck::valueRow(m.h, "Effects on/off", m.effectsKey.c_str(), "Turns every effect of the pack off and on.");
    ck::valueRow(m.h, "Photo mode", "F6", nullptr, kNeedsHost);
    ck::valueRow(m.h, "Compare split", "Shift+F6", nullptr, kNeedsHost);
    ck::valueRow(m.h, "Photo panel", "Ctrl+F6", nullptr, kNeedsHost);
    ck::valueRow(m.h, "Frame capture", "F12", nullptr, kNeedsHost);
    ck::note(m.h, "Change keys in OpenTMF's hotkey settings.");

    bool look = settingsSection(m, "Effects",
                                {{"CinematicOnlyInReplays", nullptr}, {"WeatherSound", nullptr}, {"AntiAliasing", nullptr}, {"MSAASamples", nullptr},
                                 {"TextureFiltering", nullptr}, {"RoadShimmerFix", nullptr}, {"RoadSheenFix", nullptr}});
    Entries game;
    for (const FieldDef& f : kFields) {
        if (same(f.category, "Game integration") && strncmp(f.key, "Vr", 2) != 0) game.push_back({f.key, nullptr});
    }
    look |= settingsSection(m, "Game integration", game);
    edited(m, look);

    // Photo mode (menu.cpp:2810 photoModePanel)
    ck::sectionHeading(m.h, "Photo mode");
    hostSwitch(m, "Photo.Auto", "Auto photo mode", false, "Starts with the free camera (cam 7), offline only.\nF6 toggles it anywhere.");
    hostSwitch(m, "Photo.HideHud", "Hide HUD", true, "Off: the HUD stays visible in photo mode. Photos never include it.");
    hostSwitch(m, "Photo.HideEditor", "Hide editor", true,
               "In the replay editor (MediaTracker): photo mode hides the editor's panels, as its Tab key does, and the 3D view fills the screen.");
    hostSwitch(m, "Photo.HideCar", "Hide car", false, "Hides cars and their shadows in photo mode and photos. Smoke and tyre marks stay.");
    hostSlider(m, "Photo.Tiles", "Hi-res photo", 2.0f, 2.0f, 4.0f, "%.0f x tiles",
               "Shift+F12 takes a photo this many times the screen size. Pause the replay while it renders.");
    hostSlider(m, "Photo.Dof", "Aperture", 0.0f, 0.0f, 1.0f, "%.2f",
               "f/1.4 blurs most around the focus point, f/16 keeps everything sharp. Ctrl+wheel in the game.");
    hostSwitch(m, "Photo.MapFileNames", "Map names", true, tipFor("MapFileNames"));
    hostSwitch(m, "Photo.Split", "Compare split", false, "The game's image (or another preset) on one side of a line, your look on the other (Shift+F6).");
    hostSwitch(m, "Photo.SplitLabels", "Photo labels", true, tipFor("SplitPhotoLabels"));

    ck::sectionHeading(m.h, "Files");
    copyRow(m, "TMVS folder", m.dataFolder, "Presets and LUTs. The settings are in OpenTMF's plugin settings.");
    copyRow(m, "Presets folder", config.presetDir(), nullptr);
    ck::note(m.h, "All changes are saved automatically.");
}

// --- About (menu.cpp:3000) -----------------------------------------------------------------------------------------------
void drawAboutPage(MenuContext& m) {
    s_scale = ck::uiScale(m.h);
    pageTitle(m, ("TM Vibrant Shaders " + m.version + " - updates, help and credits.").c_str());
    ck::sectionHeading(m.h, "Updates", true);
    ck::note(m.h, "OpenTMF's plugin list installs new versions.");
    ck::sectionHeading(m.h, "Help");
    const std::string repo = "https://github.com/cheatoskar/TM-Vibrant-Shaders";
    copyRow(m, "Project page", repo, nullptr);
    copyRow(m, "Report a problem", repo + "/issues", nullptr);
    copyRow(m, "All releases", repo + "/releases", nullptr);
    ck::note(m.h, "%s  menu      %s  effects on/off", m.menuKey.c_str(), m.effectsKey.c_str());
    ck::sectionHeading(m.h, "Credits");
    ck::note(m.h, "Built with Dear ImGui and stb. Sharpening: AMD FidelityFX CAS. Anti-aliasing: FXAA 3.11, SMAA (Jimenez, Echevarria, Masia, "
                  "Navarro, Gutierrez).");
    ck::note(m.h, "Licences: see THIRD_PARTY_NOTICES.txt in the download.");
}

// --- The menu window (menu.cpp:3395 drawMenu): F8 opens it over the game, as in TMVS ------------------------------------
namespace {

struct WindowPage {
    const char* key;
    const char* title;
    const char* hint;
    const char* icon; // Lucide in the host's fonts (TMVS draws its own symbols, menu.cpp pageIcon)
    void (*draw)(MenuContext&);
};
// menu.cpp:3224 kPageTable: order, titles and hints. Video, Resource packs, Misc and Clips are shown although TMVS
// hides them without their host part (videoPageShown, resourcePacks, miscPage, clipsPanel): their rows say what waits.
const WindowPage kWindowPages[] = {
    {"shaders", "Shaders", "Browse and apply presets", HZ_ICON_LAYOUT_GRID_U8, &drawShadersPage},
    {"customize", "Customize", "Main settings", HZ_ICON_SLIDERS_HORIZONTAL_U8, &drawCustomizePage},
    {"studio", "Studio", "All settings", HZ_ICON_LAYERS_U8, &drawStudioPage},
    {"maps", "Maps", "Presets for day, sunset and night maps", HZ_ICON_MAP_U8, &drawMapsPage},
    {"performance", "Performance", "Frame rate and effect costs", HZ_ICON_TIMER_U8, &drawPerformancePage},
    {"video", "Video", "Shoot video: presets, quality, the camera's look", HZ_ICON_FILM_U8, &drawVideoPage},
    {"packs", "Resource packs", "Texture mods on every map", HZ_ICON_FOLDER_OPEN_U8, &drawPacksPage},
    {"misc", "Misc", "Minimap, split times, finish effects", HZ_ICON_FLAG_U8, &drawMiscPage},
    {"clips", "Clips", "Instant replays of your runs", HZ_ICON_PLAY_U8, &drawClipsPage},
    {"settings", "Settings", "General options", HZ_ICON_SETTINGS_U8, &drawSettingsPage},
    {"about", "About", "Version, updates, help", HZ_ICON_INFO_U8, &drawAboutPage},
};
constexpr int kWindowPageCount = static_cast<int>(sizeof(kWindowPages) / sizeof(kWindowPages[0]));

ImU32 rgbaU(float r, float g, float b, float a) { return ImGui::ColorConvertFloat4ToU32(ImVec4(r, g, b, a)); }
ImU32 hcolU(const HorizonColor& c, float a = -1.0f) { return rgbaU(c.r, c.g, c.b, a < 0.0f ? c.a : a); }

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
void drawWindowHeader(MenuContext& m, const ck::Look& L, float sc) {
    Config& config = *m.config;
    ImGui::PushFont(ck::font(L, ck::kFontTitle));
    ImGui::TextColored(ImVec4(L.accent.r, L.accent.g, L.accent.b, 1.0f), "TM VIBRANT SHADERS");
    ImGui::PopFont();
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("%s", m.version.c_str());

    char fps[96];
    std::snprintf(fps, sizeof(fps), "%.0f FPS", ImGui::GetIO().Framerate);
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
    if (ck::toggle(L, "enabled", ImVec2(switchW, h), config.enabled)) {
        config.enabled = !config.enabled;
        config.markDirty();
    }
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
int drawNavigation(MenuContext& m, const ck::Look& L, int active, float sc) {
    int picked = -1;
    const float h = 38.0f * sc;
    ImDrawList* draw = ImGui::GetWindowDrawList();
    ImFont* title = ck::font(L, ck::kFontTitle);
    for (int i = 0; i < kWindowPageCount; i++) {
        const WindowPage& page = kWindowPages[i];
        const bool on = i == active;
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float w = ImGui::GetContentRegionAvail().x;
        if (ImGui::InvisibleButton(page.title, ImVec2(w, h)) && !on) picked = i;
        const bool hovered = ImGui::IsItemHovered();
        if (hovered) ImGui::SetTooltip("%s", page.hint);
        if (on || hovered) draw->AddRectFilled(p, ImVec2(p.x + w, p.y + h), on ? hcolU(L.accent, 0.16f) : IM_COL32(255, 255, 255, 14), 6.0f * sc);
        if (on) draw->AddRectFilled(ImVec2(p.x, p.y + h * 0.22f), ImVec2(p.x + 3.0f * sc, p.y + h * 0.78f), hcolU(L.accent, 1.0f), 2.0f);
        const float size = title->FontSize * 0.82f;
        draw->AddText(title, size, ImVec2(p.x + 14.0f * sc, p.y + (h - size) * 0.5f), on ? IM_COL32_WHITE : ImGui::GetColorU32(ImGuiCol_Text, 0.7f),
                      page.title);
    }
    const float lines = ImGui::GetTextLineHeightWithSpacing() * 3.0f;
    const float space = ImGui::GetContentRegionAvail().y - lines;
    if (space > 0.0f) ImGui::Dummy(ImVec2(0.0f, space));
    ImGui::TextDisabled("%s  menu", m.menuKey.c_str());
    ImGui::TextDisabled("%s  effects on/off", m.effectsKey.c_str());
    ImGui::TextDisabled("Changes save automatically");
    return picked;
}

// menu.cpp:3972 roundTabs (Stadium): a ring per page with its symbol, the name in capitals below when it fits.
int roundTabs(const ck::Look& L, int active, float sc) {
    int picked = -1;
    const float room = ImGui::GetContentRegionAvail().x;
    const int n = kWindowPageCount;
    const float tabW = std::floor(std::min(108.0f * sc, room / n));
    const float ring = std::floor(std::min(54.0f * sc, tabW * 0.6f));
    ImFont* lf = ck::font(L, ck::kFontLabel);
    const float ls = std::floor(lf->FontSize * 13.0f / 17.0f + 0.5f);
    const bool labels = tabW >= 64.0f * sc;
    const float labelH = labels ? lf->CalcTextSizeA(ls, FLT_MAX, 0.0f, "Ag").y : 0.0f;
    const float tabH = std::floor(12.0f * sc + ring + (labels ? 8.0f * sc + labelH : 0.0f) + 10.0f * sc);
    const float stroke = std::max(1.0f, std::floor(2.0f * sc));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImFont* iconFont = ck::font(L, ck::kFontBody);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float x0 = std::floor(p.x + (room - tabW * n) * 0.5f);
    for (int i = 0; i < n; i++) {
        const WindowPage& page = kWindowPages[i];
        const ImVec2 a(x0 + tabW * i, p.y), b(a.x + tabW, p.y + tabH);
        ImGui::SetCursorScreenPos(a);
        ImGui::PushID(i);
        const bool clicked = ImGui::InvisibleButton("tab", ImVec2(tabW, tabH));
        const bool hovered = ImGui::IsItemHovered();
        ImGui::PopID();
        if (clicked) picked = i;
        if (hovered) {
            if (labels) ImGui::SetTooltip("%s", page.hint);
            else ImGui::SetTooltip("%s: %s", page.title, page.hint);
        }
        const bool on = i == active;
        if (on || hovered) dl->AddRectFilled(a, b, rgbaU(1, 1, 1, on ? 0.14f : 0.07f));
        const ImVec2 c(std::floor(a.x + tabW * 0.5f), std::floor(a.y + 12.0f * sc + ring * 0.5f));
        if (on) dl->AddCircleFilled(c, ring * 0.5f, rgbaU(1, 1, 1, 1), 40);
        else dl->AddCircle(c, ring * 0.5f - stroke * 0.5f, rgbaU(1, 1, 1, hovered ? 1.0f : 0.85f), 40, stroke);
        const float is = std::floor(ring * 0.444f * 1.2f);
        const ImVec2 isz = iconFont->CalcTextSizeA(is, FLT_MAX, 0.0f, page.icon);
        dl->AddText(iconFont, is, ImVec2(std::floor(c.x - isz.x * 0.5f), std::floor(c.y - isz.y * 0.5f)),
                    on ? rgbaU(8.0f / 255, 16.0f / 255, 19.0f / 255, 1) : IM_COL32_WHITE, page.icon);
        if (labels) {
            std::string text = page.title;
            for (char& ch : text) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
            const float spacing = ls * 0.06f;
            const float w = ck::spacedWidth(lf, ls, text.c_str(), spacing);
            dl->PushClipRect(a, b, true);
            ck::spacedText(dl, lf, ls, ImVec2(std::floor(c.x - w * 0.5f), std::floor(c.y + ring * 0.5f + 8.0f * sc)),
                           hcolU(on || hovered ? L.text : L.text2, 1.0f), text.c_str(), spacing);
            dl->PopClipRect();
        }
    }
    ImGui::SetCursorScreenPos(p);
    ImGui::Dummy(ImVec2(room, tabH));
    dl->AddRectFilled(ImVec2(p.x, p.y + tabH), ImVec2(p.x + room, p.y + tabH + stroke), rgbaU(1, 1, 1, 0.5f));
    ImGui::Dummy(ImVec2(0.0f, 4.0f * sc));
    return picked;
}

// menu.cpp:4112 glass: the blurred game under the theme's tint, or the tint alone.
void glass(const HorizonHostApi* h, const ck::Look& L) {
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    const ImVec2 a = window->Pos, b(window->Pos.x + window->Size.x, window->Pos.y + window->Size.y);
    ImDrawList* dl = window->DrawList;
    dl->PushClipRect(a, b, false);
    const HorizonStyle* st = h && h->style ? h->style() : nullptr;
    if (HORIZON_STYLE_HAS(st, menu_blur) && st->menu_blur) {
        const ImVec2 d = ImGui::GetIO().DisplaySize;
        dl->AddImage(reinterpret_cast<ImTextureID>(st->menu_blur), a, b, ImVec2(a.x / d.x, a.y / d.y), ImVec2(b.x / d.x, b.y / d.y));
    }
    dl->AddRectFilled(a, b, L.menuTint.a > 0.0f ? hcolU(L.menuTint) : rgbaU(6.0f / 255, 12.0f / 255, 16.0f / 255, 0.62f));
    dl->PopClipRect();
}

} // namespace

bool drawMenuWindow(MenuContext& m) {
    if (!m.showOverlay) return false;
    Config& config = *m.config;
    const float sc = ck::uiScale(m.h);
    s_scale = sc;
    const ck::Look L = ck::look(m.h);
    const bool stadium = L.theme == HORIZON_THEME_STADIUM;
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
    if (stadium) ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    const bool open = ImGui::Begin("TM Vibrant Shaders", &m.showOverlay, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar);
    if (stadium) ImGui::PopStyleColor();
    ImGui::PopStyleVar();
    if (!open) {
        ImGui::End();
        return m.showOverlay;
    }
    if (stadium) glass(m.h, L);
    drawWindowHeader(m, L, sc);

    int page = std::clamp(static_cast<int>(config.value("General.MenuPage", 0.0f)), 0, kWindowPageCount - 1);
    int picked;
    if (stadium) {
        picked = roundTabs(L, page, sc);
    } else {
        ImGui::BeginChild("navigation", ImVec2(170.0f * sc, 0.0f));
        picked = drawNavigation(m, L, page, sc);
        ImGui::EndChild();
        ImGui::SameLine(0.0f, 14.0f * sc);
    }
    if (picked >= 0 && picked != page) {
        page = picked;
        config.setValue("General.MenuPage", static_cast<float>(page));
    }
    ImGui::BeginChild("page", ImVec2(0.0f, 0.0f));
    ImGui::PushID(kWindowPages[page].key);
    kWindowPages[page].draw(m);
    ImGui::PopID();
    ImGui::EndChild();
    // overlay.cpp:503: Esc closes the menu (a popup first, menu.cpp:1397, which closes itself). Only reaches ImGui when
    // the host gives it the keyboard (capture_keyboard).
    if (m.keyboardCaptured && ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId))
        m.showOverlay = false;
    ImGui::End();
    return m.showOverlay;
}

// The entry under Mods in OpenTMF's plugin menu: the look and a way to the window (the pages are in the window).
void drawModsPage(MenuContext& m) {
    Config& config = *m.config;
    s_scale = ck::uiScale(m.h);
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
