// The Clips page (src/clips/clips.cpp:1072 drawSaving, :1150 drawRecording) and the message in the game (:1220 drawToast).
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <vector>

#include "clips.h"
#include "imgui.h"

#include "horizon_imgui.h"
#include "menu_pages.h"
#include "plugin_log.h"
#include "race.h"
#include "tmvs_ui.h"

namespace fs = std::filesystem;

namespace tmvs {
namespace {

// Plain widgets on a saved value. An OpenTMF without the recorder: locked, with a note. OpenTMF reads Clips.Enabled itself:
// a click saved today would make a later one record without being asked.
bool works() { return clips::support() == clips::Support::Works; }

struct Grey {
    bool on = !works();
    Grey() {
        ImGui::BeginDisabled(on);
        if (on) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    }
    ~Grey() {
        if (on) ImGui::PopStyleColor();
        ImGui::EndDisabled();
    }
    Grey(const Grey&) = delete;
    Grey& operator=(const Grey&) = delete;
};

void after(const char* tip) {
    const bool hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled);
    const bool missing = clips::support() == clips::Support::Missing;
    if (missing) ui::noteAfter(kNeedsHost, "Not yet", true);
    if (!hovered || (!tip && !missing)) return;
    std::string text = tip ? tip : "";
    if (missing) text += (text.empty() ? "" : "\n\n") + std::string(kNeedsHost);
    ui::showTip(text.c_str());
}

bool switchValue(MenuContext& m, const char* key, const char* label, bool fallback, const char* tip) {
    bool v = m.config->value(key, fallback ? 1.0f : 0.0f) != 0.0f, changed;
    {
        const Grey grey;
        changed = ImGui::Checkbox(label, &v);
    }
    if (changed) m.config->setValue(key, v ? 1.0f : 0.0f);
    after(tip);
    return v;
}

void sliderValue(MenuContext& m, const char* key, const char* label, float fallback, float lo, float hi, const char* format) {
    float v = m.config->value(key, fallback);
    bool changed;
    {
        const Grey grey;
        changed = ImGui::SliderFloat(label, &v, lo, hi, format);
    }
    if (changed) m.config->setValue(key, std::clamp(v, lo, hi));
    after(nullptr);
}

void sliderInt(MenuContext& m, const char* key, const char* label, int fallback, int lo, int hi, const char* format) {
    int v = std::min(static_cast<int>(m.config->value(key, static_cast<float>(fallback))), hi);
    bool changed;
    {
        const Grey grey;
        changed = ImGui::SliderInt(label, &v, lo, hi, format);
    }
    if (changed) m.config->setValue(key, static_cast<float>(std::clamp(v, lo, hi)));
    after(nullptr);
}

// A list whose stored value is values[choice] (seconds, pixels, frames per second); without values the choice itself.
void listValue(MenuContext& m, const char* key, const char* label, int fallback, const char* const* items, const int* values, int n, const char* tip) {
    const int stored = static_cast<int>(m.config->value(key, static_cast<float>(fallback)));
    int v = n - 1;
    while (v > 0 && (values ? values[v - 1] : v - 1) >= stored) v--;
    bool changed;
    {
        const Grey grey;
        changed = ImGui::Combo(label, &v, items, n);
    }
    if (changed) m.config->setValue(key, static_cast<float>(values ? values[v] : v));
    after(tip);
}

// One list for two values, as in TMVS: Sound on or off, and its source. A source OpenTMF cannot record is in the list but
// not to pick; a stored one of those records the game's sound (OpenTMF does), so that is what the list shows.
void soundList(MenuContext& m) {
    static const char* const kSound[] = {"Off", "Game", "Game + mic", "All sound"};
    Config& c = *m.config;
    const bool asked = works();
    const uint32_t sounds = clips::state().sounds | 1u;
    const auto can = [&](int i) { return i == 0 || !asked || (sounds & (1u << (i - 1))) != 0; };
    int now = c.value("Clips.Sound", 1.0f) != 0.0f ? std::clamp(static_cast<int>(c.value("Clips.SoundSource", 0.0f)), 0, 2) + 1 : 0;
    if (!can(now)) now = 1;
    int pick = now;
    {
        const Grey grey;
        if (ImGui::BeginCombo("Sound", kSound[now])) {
            for (int i = 0; i < 4; i++) {
                const std::string label = std::string(kSound[i]) + (can(i) ? "" : " (not yet)");
                if (ImGui::Selectable(label.c_str(), i == now, can(i) ? 0 : ImGuiSelectableFlags_Disabled)) pick = i;
            }
            ImGui::EndCombo();
        }
    }
    after("Game + mic: your default microphone too. All sound: everything the PC plays.");
    if (pick == now) return;
    c.setValue("Clips.Sound", pick > 0 ? 1.0f : 0.0f);
    if (pick > 0) c.setValue("Clips.SoundSource", static_cast<float>(pick - 1));
}

// A key's row; OpenTMF's own settings change it.
void keyRow(const char* label, const std::string& key) { ImGui::TextDisabled("%s: %s", label, key.c_str()); }

void drawRuns() {
    const std::vector<clips::RunMarker>& runs = clips::runs().runs();
    if (runs.empty()) return;
    ImGui::Spacing();
    ImGui::TextDisabled("Last runs");
    const clips::Settings s = clips::settings();
    const double oldest = clips::state().oldest, now = clips::state().now;
    int pressed = 0;
    // Newest first.
    for (size_t k = runs.size(); k-- > 0;) {
        const clips::RunMarker& run = runs[k];
        ImGui::PushID(run.id);
        const clips::InBuffer in = clips::spanInBuffer(run.runStart - s.before, run.finishAt + s.after, oldest);
        if (run.saved) {
            ImGui::TextDisabled("Saved");
        } else {
            ImGui::BeginDisabled(in == clips::InBuffer::Gone);
            if (ImGui::SmallButton("Save")) pressed = run.id;
            ImGui::EndDisabled();
            if (in == clips::InBuffer::Part && ImGui::IsItemHovered()) ImGui::SetTooltip("Its start is no longer in the buffer.");
        }
        ImGui::SameLine();
        const int ago = std::max(0, static_cast<int>(now - run.finishAt));
        char when[32];
        if (ago < 60) std::snprintf(when, sizeof(when), "%d s ago", ago);
        else std::snprintf(when, sizeof(when), "%d min ago", ago / 60);
        ImGui::Text("%s%s", clips::formatTime(run.raceTime).c_str(), run.pb ? "  PB" : "");
        ImGui::SameLine();
        ImGui::TextDisabled("%s%s", when, in == clips::InBuffer::Gone ? ", gone" : "");
        ImGui::PopID();
    }
    if (pressed) clips::saveRun(pressed);
}

struct ClipFile {
    std::string path, name;
    double megabytes = 0.0;
    fs::file_time_type time;
};

std::vector<ClipFile> listClips(const std::string& folder) {
    std::vector<ClipFile> out;
    std::error_code ec;
    for (fs::directory_iterator it(fs::u8path(folder), ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e;
        ClipFile f;
        f.name = it->path().filename().u8string();
        const auto endsWith = [&f](const std::string& tail) { return f.name.size() > tail.size() && !f.name.compare(f.name.size() - tail.size(), tail.size(), tail); };
        if (!endsWith(".mp4") || endsWith(".part.mp4") || !it->is_regular_file(e)) continue;
        f.path = it->path().u8string();
        const auto size = it->file_size(e);
        f.megabytes = e ? 0.0 : static_cast<double>(size) / 1048576.0;
        f.time = it->last_write_time(e);
        out.push_back(f);
    }
    std::sort(out.begin(), out.end(), [](const ClipFile& a, const ClipFile& b) { return a.time > b.time; });
    return out;
}

void drawClipFiles(MenuContext& m) {
    static std::vector<ClipFile> s_files;
    static std::string s_folder;
    static double s_listed = -10.0;
    const std::string& folder = clips::state().folder;
    if (folder.empty()) return;
    if (folder != s_folder || seconds() - s_listed > 2.0 || seconds() < s_listed) {
        s_files = listClips(folder);
        s_folder = folder;
        s_listed = seconds();
    }
    if (s_files.empty()) return;
    ImGui::Spacing();
    ImGui::TextDisabled("Last clips");
    const size_t shown = std::min<size_t>(s_files.size(), 6);
    for (size_t i = 0; i < shown; i++) {
        ImGui::PushID(static_cast<int>(i));
        std::error_code ec;
        // Asked again: deleted since the list was made, opening it would make a folder of its name.
        if (ImGui::SmallButton("Play") && m.open && fs::is_regular_file(fs::u8path(s_files[i].path), ec)) m.open(s_files[i].path);
        ImGui::SameLine();
        ImGui::Text("%s  (%.1f MB)", s_files[i].name.c_str(), s_files[i].megabytes);
        ImGui::PopID();
    }
}

bool drawSaving(MenuContext& m) {
    Config& c = *m.config;
    const clips::Support support = clips::support();
    if (support == clips::Support::NotHere) {
        ImGui::TextWrapped("Clips don't work on this system yet.");
        return false;
    }
    const bool on = switchValue(m, "Clips.Enabled", "Instant replay", false, "Keeps the last seconds in memory, so runs can be saved. Off: nothing is recorded.");
    ImGui::BeginDisabled(!on);
    const int onFinish = static_cast<int>(c.value("Clips.SaveOnFinish", 1.0f));
    const float before = c.value("Clips.Before", 3.0f), afterFinish = c.value("Clips.After", 3.0f);
    bool best = onFinish > 0, every = onFinish == 2;
    {
        const Grey grey;
        if (ImGui::Checkbox("Save best runs", &best)) c.setValue("Clips.SaveOnFinish", best ? 1.0f : 0.0f);
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("A personal best is saved from %.0f s before the start to %.0f s after the finish.", before, afterFinish);
    if (onFinish > 0) {
        ImGui::SameLine();
        const Grey grey;
        if (ImGui::Checkbox("Every finish", &every)) c.setValue("Clips.SaveOnFinish", every ? 2.0f : 1.0f);
    }
    sliderValue(m, "Clips.Before", "Before start", 3.0f, 0.0f, 10.0f, "%.1f s");
    sliderValue(m, "Clips.After", "After finish", 3.0f, 0.0f, 10.0f, "%.1f s");
    switchValue(m, "Clips.CheckpointClips", "Checkpoint clips", false,
                "Saves each sector as its own clip when you pass a checkpoint (from the checkpoint before, to 1 s after).");
    ImGui::Spacing();
    keyRow("Save last run", m.lastRunKey);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Also after a restart, while the run is in the buffer.");
    keyRow("Save run so far", m.runSoFarKey);
    keyRow("Save last seconds", m.saveKey);
    static const char* const kSeconds[] = {"30 s", "60 s", "90 s"};
    static const int kSecondValues[] = {30, 60, 90};
    listValue(m, "Clips.KeySeconds", "Last seconds", 30, kSeconds, kSecondValues, 3, nullptr);
    ImGui::EndDisabled();
    ImGui::Spacing();
    ImGui::BeginDisabled(!on || support != clips::Support::Works);
    ImGui::BeginDisabled(clips::runs().runs().empty());
    if (ImGui::Button("Last run")) clips::run(clips::Action::SaveLastRun);
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!clips::running());
    if (ImGui::Button("Run so far")) clips::run(clips::Action::SaveRunSoFar);
    ImGui::EndDisabled();
    ImGui::SameLine();
    char last[32];
    std::snprintf(last, sizeof(last), "Last %d s", static_cast<int>(c.value("Clips.KeySeconds", 30.0f)));
    if (ImGui::Button(last)) clips::run(clips::Action::SaveLast);
    ImGui::EndDisabled();
    ImGui::SameLine();
    const std::string& folder = clips::state().folder;
    ImGui::BeginDisabled(folder.empty());
    if (ImGui::Button("Open folder") && !(m.open && m.open(folder))) ImGui::SetClipboardText(folder.c_str());
    ImGui::EndDisabled();
    if (!folder.empty() && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", folder.c_str());
    if (support == clips::Support::Works) {
        drawRuns();
        drawClipFiles(m);
    }
    return false;
}

bool drawRecording(MenuContext& m) {
    Config& c = *m.config;
    const bool on = c.value("Clips.Enabled", 0.0f) != 0.0f;
    const clips::State& state = clips::state();
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("%s", !on ? "Off" : works() ? clips::statusText().c_str() : kNeedsHost);
    ImGui::PopStyleColor();
    ImGui::BeginDisabled(!on);
    const bool adaptive = switchValue(m, "Clips.AdaptiveBuffer", "Adaptive buffer", true, "Author time x 1.5 + 10 s, at least 60 s.");
    // Held to what fits OpenTMF's memory limit at the bitrate.
    const int longest = state.bufferMax > 0 ? std::clamp(state.bufferMax, 10, 300) : 300;
    const double megabytes = static_cast<double>(state.fullBytes) / 1048576.0;
    if (adaptive) {
        if (on && state.bufferSeconds > 0) {
            ImGui::SameLine();
            ImGui::TextDisabled("%d s%s (%.0f MB)", state.bufferSeconds, race::currentMapAuthorTime() > 0 ? " for this map" : "", megabytes);
        }
    } else {
        sliderInt(m, "Clips.BufferSeconds", "Buffer", 60, 10, longest, "%d s");
        if (on && state.fullBytes > 0) {
            ImGui::SameLine();
            ImGui::TextDisabled("about %.0f MB", megabytes);
        }
    }
    if (longest < 300) ImGui::TextDisabled("At most %d s at %d Mbit/s (memory)", longest, static_cast<int>(c.value("Clips.Bitrate", 12.0f)));
    static const char* const kHeights[] = {"Game size", "720p", "1080p", "1440p"};
    static const int kHeightValues[] = {0, 720, 1080, 1440};
    listValue(m, "Clips.Height", "Size", 1080, kHeights, kHeightValues, 4, nullptr);
    static const char* const kFps[] = {"30 fps", "60 fps"};
    static const int kFpsValues[] = {30, 60};
    listValue(m, "Clips.Fps", "Frame rate", 60, kFps, kFpsValues, 2, nullptr);
    sliderInt(m, "Clips.Bitrate", "Bitrate", 12, 4, 50, "%d Mbit/s");
    static const char* const kEncoders[] = {"Auto", "NVIDIA", "Media Foundation"};
    listValue(m, "Clips.Encoder", "Encoder", 0, kEncoders, nullptr, 3, "Auto: NVIDIA's encoder, else the graphics card's through Windows.");
    soundList(m);
    switchValue(m, "Clips.WithoutHud", "Without HUD", false, nullptr);
    switchValue(m, "Clips.SavedMessage", "Saved message", true, nullptr);
    ImGui::EndDisabled();
    return false;
}

} // namespace

void drawClipsPage(MenuContext& m) {
    ui::pageTitle("Clips", "Your runs saved as MP4 videos, right after the finish or on a key.");
    std::vector<ui::PanelDef> panels;
    panels.push_back({"Saving", 18.0f, [&m] { return drawSaving(m); }});
    if (clips::support() != clips::Support::NotHere) panels.push_back({"Recording", 15.0f, [&m] { return drawRecording(m); }});
    ui::panelColumns(panels, 380.0f);
}

void drawClipToast() {
    const clips::Toast& toast = clips::toast();
    const double age = seconds() - toast.start;
    if (toast.text.empty() || age < 0.0 || age >= 3.0) return;
    const float alpha = age < 2.0 ? 1.0f : static_cast<float>(3.0 - age);
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(display.x * 0.5f, display.y * 0.08f), ImGuiCond_Always, ImVec2(0.5f, 0.0f));
    ImGui::SetNextWindowBgAlpha(0.65f * alpha);
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);
    ImGui::Begin("##clipToast", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav |
                     ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoSavedSettings);
    if (toast.ok) ImGui::TextUnformatted(toast.text.c_str());
    else ImGui::TextColored(ImVec4(1.0f, 0.55f, 0.45f, 1.0f), "%s", toast.text.c_str());
    ImGui::End();
    ImGui::PopStyleVar();
}

} // namespace tmvs
