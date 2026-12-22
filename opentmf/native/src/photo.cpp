#include "photo.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include "imgui.h"
#include "menu_pages.h"
#include "plugin_log.h"
#include "tmvs_ui.h"

namespace tmvs {
namespace photo {
namespace {

constexpr const char* kDof = "General.PhotoDof";
constexpr const char* kGame = "The game's image";

const OtmfHostApi* g_o = nullptr;
OtmfPluginHandle g_p = nullptr;
Config* g_config = nullptr;
State g_state;
std::string g_hostLook;    // split_look
float g_seenAperture = 0.5f;
bool g_apertureSent = false;
bool g_panel = true;       // photo.cpp g_panel, not saved
bool g_drawn = false;

std::string g_other;
// What OpenTMF got last for the other side.
struct Sent {
    bool valid = false;
    std::string name, text;
    Intensity level = Intensity::Count;
    double at = 0.0;
};
Sent g_sent;

void read() {
    g_state = State();
    g_hostLook.clear();
    if (!present()) return;
    OtmfPhotoState s = {};
    s.size = sizeof(s);
    if (g_o->photo_get_state(g_p, &s) != OTMF_OK) return;
    const auto on = [&](uint32_t flag) { return (s.flags & flag) != 0; };
    g_state.available = on(OTMF_PHOTO_AVAILABLE);
    g_state.active = on(OTMF_PHOTO_ACTIVE);
    g_state.busy = on(OTMF_PHOTO_BUSY);
    g_state.split = on(OTMF_PHOTO_SPLIT);
    g_state.swapped = on(OTMF_PHOTO_SWAP);
    g_state.zoom = s.zoom;
    g_state.aperture = s.aperture;
    g_state.splitAt = s.split_at;
    g_state.viewX = s.view_x;
    g_state.viewW = s.view_w;
    g_state.tiles = s.tiles;
    s.split_look[sizeof(s.split_look) - 1] = 0;
    g_hostLook = s.split_look;
}

// A failed call changes nothing in OpenTMF, so the control goes back to its value by itself.
bool set(uint32_t what, float value) {
    if (!present() || g_o->photo_set(g_p, what, value, nullptr) != OTMF_OK) return false;
    read(); // shown at once
    return true;
}

// The lens is the camera's, not the look's (plugin.cpp:1012).
bool lensField(const FieldDef& f) {
    for (const char* key : {"DepthOfField", "FocusDistance", "DofAutofocus", "BokehSize"}) {
        if (!std::strcmp(key, f.key)) return true;
    }
    return false;
}

// A preset as the text of a look file with its name. Your machine settings are not in it: OpenTMF keeps yours on the
// other side too, as TMVS does. The built-in ones go as text as well: at your Intensity, and named as in the menu.
bool lookText(const std::string& name, std::string& text) {
    Look look = g_config->settings;
    if (!g_config->namedSettings(name, look)) return false;
    text = "[Info]\nName=" + name + "\n[Preset]\n";
    for (int i = 0; i < kFieldCount; i++) {
        const FieldDef& f = kFields[i];
        if (!f.inPack || isSystemField(f) || legacyAntiAliasingField(f) || lensField(f) || support(f) == Support::Locked) continue;
        text += std::string(f.key) + "=" + formatValue(f, look.v[i]) + "\n";
    }
    return text.size() <= OTMF_PHOTO_LOOK_TEXT_MAX;
}

// The other side to OpenTMF while the split is on: when another one is picked, with the Intensity, and once a second
// for your own preset's file (photo.cpp:579 reads it as often).
void sendOther(double now) {
    if (!g_state.split || g_state.busy) return;
    if (g_sent.valid && !g_sent.text.empty() && g_hostLook.empty()) {
        pluginLog("photo: OpenTMF dropped the compare split's look %s", g_sent.name.c_str());
        g_other.clear();
        g_sent = Sent();
    }
    const bool own = !g_other.empty() && builtInIndex(g_other) < 0;
    if (g_sent.valid && g_sent.name == g_other && g_sent.level == g_config->intensity && !(own && now - g_sent.at > 1.0)) return;
    std::string text;
    if (!g_other.empty() && !lookText(g_other, text)) {
        g_other.clear(); // the preset is gone
        text.clear();
    }
    if (!g_sent.valid || g_sent.text != text) {
        const OtmfResult r = g_o->photo_set(g_p, OTMF_PHOTO_SET_SPLIT_LOOK, 0.0f, text.empty() ? nullptr : text.c_str());
        if (r == OTMF_ERR_BUSY || r == OTMF_ERR_NOT_SUPPORTED) return; // again in the next frame
        if (r != OTMF_OK) {
            pluginLog("photo: compare split with %s: refused (%d)", g_other.empty() ? kGame : g_other.c_str(), static_cast<int>(r));
            if (!g_other.empty()) {
                g_other.clear(); // the bar never names a look that is not there
                g_sent = Sent();
                return;
            }
        }
        read();
    }
    g_sent = {true, g_other, text, g_config->intensity, now};
}

// overlay.cpp:337.
void drawPanel(const std::string& key) {
    Config& config = *g_config;
    const float s = ui::g_scale;
    ImGui::SetNextWindowPos(ImVec2(ImGui::GetIO().DisplaySize.x - 16.0f * s, 16.0f * s), ImGuiCond_Always, ImVec2(1.0f, 0.0f));
    ImGui::SetNextWindowBgAlpha(0.7f);
    ImGui::Begin("##tmvsPhotoPanel", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove);
    ImGui::TextDisabled("Photo   %s hides this", key.c_str());
    ImGui::PushItemWidth(170.0f * s);
    // With the effects off photo mode shows the game's own image: the look has no say.
    const bool effects = config.enabled;
    if (!effects) {
        ImGui::TextDisabled("Effects are off");
        ImGui::SameLine();
        if (ImGui::SmallButton("Turn on")) {
            config.enabled = true;
            config.markDirty();
        }
    }
    const auto look = [&](const char* label, FieldId field, float lo, float hi, const char* format) {
        if (!ImGui::SliderFloat(label, &config.settings[field], lo, hi, format)) return;
        config.markDirty();
        config.lookEdited();
    };
    ImGui::BeginDisabled(!effects);
    look("Exposure", F_Exposure, -2.0f, 2.0f, "%+.1f EV");
    float dof = std::clamp(config.value(kDof, 0.5f), 0.0f, 1.0f);
    char aperture[32];
    std::snprintf(aperture, sizeof(aperture), "f/%.1f", static_cast<double>(fNumber(dof)));
    if (ImGui::SliderFloat("Aperture", &dof, 0.0f, 1.0f, aperture)) setAperture(dof);
    float zoom = g_state.zoom;
    if (ImGui::SliderFloat("Zoom", &zoom, 1.0f, 8.0f, "%.1fx", ImGuiSliderFlags_Logarithmic)) set(OTMF_PHOTO_SET_ZOOM, zoom);
    look("Vignette", F_Vignette, 0.0f, 1.0f, "%.2f");
    look("Film grain", F_FilmGrain, 0.0f, 0.15f, "%.3f");
    if (!config.lutFile.empty() && ImGui::SliderFloat("Look strength", &config.lutAmount, 0.0f, 1.0f, "%.2f")) config.markDirty();
    ImGui::EndDisabled();
    ImGui::PopItemWidth();
    if (ImGui::Button("Clear focus")) set(OTMF_PHOTO_SET_CLEAR_FOCUS, 0.0f);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Back to automatic focus. Middle click in the picture sets it.");
    const auto box = [&](const char* label, const char* setting, bool fallback) {
        bool v = config.value(setting, fallback ? 1.0f : 0.0f) != 0.0f;
        if (ImGui::Checkbox(label, &v)) config.setValue(setting, v ? 1.0f : 0.0f);
    };
    box("Hide car", "General.PhotoHideCar", false);
    ImGui::BeginDisabled(); // OpenTMF has nothing for it yet
    box("Hide editor", "General.PhotoHideEditor", false);
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("The replay editor's panels (the game's Tab key); the 3D view fills the screen.\n\n%s", kNeedsHost);
    box("Hide HUD", "General.PhotoHideHud", true);
    ImGui::End();
}

// overlay.cpp:701 and menu.cpp:4265: your look's name on its side of the line, the other side as a list. TMVS' note about
// light the preset cannot show (photo.cpp:568) is about real night, which OpenTMF does not have.
void drawBar() {
    const float s = ui::g_scale, pad = 8.0f * s;
    const ImVec2 size = ImGui::GetIO().DisplaySize;
    const float x = (g_state.viewX + g_state.splitAt * g_state.viewW) * size.x, y = size.y - 24.0f * s;
    const bool mineLeft = g_state.swapped;
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoNav |
                                   ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove;
    ImGui::SetNextWindowPos(ImVec2(mineLeft ? x - pad : x + pad, y), ImGuiCond_Always, ImVec2(mineLeft ? 1.0f : 0.0f, 1.0f));
    ImGui::SetNextWindowBgAlpha(0.6f);
    ImGui::Begin("##tmvsSplitMine", nullptr, flags | ImGuiWindowFlags_NoInputs);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(g_config->preset.empty() ? "Your look" : g_config->preset.c_str());
    ImGui::End();

    const std::vector<std::string> names = g_config->presetNames();
    float widest = ImGui::CalcTextSize(kGame).x;
    for (const std::string& name : names) widest = std::max(widest, ImGui::CalcTextSize(name.c_str()).x);
    ImGui::SetNextWindowPos(ImVec2(mineLeft ? x + pad : x - pad, y), ImGuiCond_Always, ImVec2(mineLeft ? 0.0f : 1.0f, 1.0f));
    ImGui::SetNextWindowBgAlpha(0.6f);
    ImGui::Begin("##tmvsSplitOther", nullptr, flags);
    ImGui::SetNextItemWidth(widest + ImGui::GetFrameHeight() + ImGui::GetStyle().FramePadding.x * 2.0f);
    if (ImGui::BeginCombo("##tmvsSplitOtherList", g_other.empty() ? kGame : g_other.c_str(), ImGuiComboFlags_HeightLarge)) {
        if (ImGui::Selectable(kGame, g_other.empty())) g_other.clear();
        for (const std::string& name : names) {
            if (ImGui::Selectable(name.c_str(), g_other == name)) g_other = name;
        }
        ImGui::EndCombo();
    }
    ImGui::End();
}

} // namespace

void attach(const OtmfHostApi* host, OtmfPluginHandle plugin, Config* config) {
    g_o = host;
    g_p = plugin;
    g_config = config;
    g_state = State();
    g_hostLook.clear();
    g_other.clear();
    g_sent = Sent();
    g_seenAperture = 0.5f;
    g_apertureSent = false;
    g_panel = true;
    g_drawn = false;
}

bool present() { return g_config && OTMF_HAS(OtmfHostApi, g_o, photo_set) && g_o->photo_get_state && g_o->photo_set; }
const State& state() { return g_state; }
float fNumber(float dof) { return 1.4f * std::pow(16.0f / 1.4f, 1.0f - dof); }

void setAperture(float v) {
    if (!g_config || (g_state.active && !set(OTMF_PHOTO_SET_APERTURE, v))) return;
    if (g_state.active) g_seenAperture = g_state.aperture;
    g_config->setValue(kDof, v);
}
void setSplit(bool on) { set(OTMF_PHOTO_SET_SPLIT, on ? 1.0f : 0.0f); }
void setSplitAt(float v) { set(OTMF_PHOTO_SET_SPLIT_AT, v); }
void setSwapped(bool on) { set(OTMF_PHOTO_SET_SPLIT_SWAP, on ? 1.0f : 0.0f); }
const std::string& other() { return g_other; }
void setOther(const std::string& preset) {
    if (present()) g_other = preset;
}
bool holdsAperture() { return g_state.active && g_apertureSent; }
void apertureSent() { g_apertureSent = true; }
void togglePanel() { g_panel = !g_panel; }

void update(double now) {
    if (!present()) return;
    read();
    // The wheel (or a click for the focus) moved it: saved as TMVS saves config.photoDof.
    if (g_state.active && g_state.aperture != g_seenAperture) g_config->setValue(kDof, g_state.aperture);
    g_seenAperture = g_state.aperture;
    sendOther(now);
}

void draw(const HorizonHostApi* h, const std::string& panelKey) {
    g_drawn = false;
    if (!present() || !g_state.active) return;
    const bool bar = g_state.split && g_state.tiles == 0; // overlay.cpp:1067: not over a hi-res photo's tiles
    const bool panel = g_panel && !g_state.busy;          // photo.cpp:208 panelShown
    if (!bar && !panel) return;
    g_drawn = true;
    const ui::Frame style(h, true);
    if (bar) drawBar();
    if (panel) drawPanel(panelKey);
}
bool drawn() { return g_drawn; }

} // namespace photo
} // namespace tmvs
