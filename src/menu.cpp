// The F8 menu: presets, the gallery, every setting, maps, performance, about. Game-neutral: what
// depends on the game (preset pictures, GPU timings, map comments, photo mode, which settings it
// can do) comes in through menu::Host. The platform part (window messages, the ImGui renderer)
// is overlay.cpp for TMNF and maniaplanet/src/overlay.cpp for ManiaPlanet.
#include "menu.h"
#include "config.h"
#include "keys.h"
#include "log.h"
#include "lut.h"
#include "modules/modules.h"
#include "update.h"
#include "imgui_internal.h"
#include "tm_shaders_version.h"
#include <windows.h>
#include <shellapi.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace tmshaders {
namespace menu {
namespace {

const Host* g_host = nullptr;
bool g_reloadRequested = false;
ImFont* g_fontTitle = nullptr; // headings, preset names
float g_scale = 1.0f;          // 1 at 1080p, more on larger screens
float g_room = 0.0f;           // Horizon (ABI 1.4): the width of the container a page is drawn in, 0 unknown
// The menu's orange; Horizon's theme accent while a page is drawn in its menu (drawPageForHost).
const ImVec4 kOrange(1.00f, 0.62f, 0.22f, 1.0f);
ImVec4 g_accent = kOrange;

// Horizon Host's theme (plugin ABI 1.8) for one drawPageForHost; kind None: our own look (the F8 menu, older hosts).
Theme g_theme;
bool stadium() { return g_theme.kind == Theme::Stadium; }
bool exchange() { return g_theme.kind == Theme::Exchange; }
bool themed() { return g_theme.kind != Theme::None; }

// The width there is for columns: the content region, or less when the host says its container is
// narrower (a popped-out panel, a free plugin window; its page_w is never wider than the region).
float roomWidth() {
    const float avail = ImGui::GetContentRegionAvail().x;
    return g_room > 0.0f && g_room < avail ? g_room : avail;
}

const char* kSkyModes[] = {"Game sky", "Clear sky + clouds", "Starry night", "Black hole", "Aurora", "Ring world"};
const char* kPlanetChoices[] = {"None", "Saturn", "Jupiter", "Ice giant", "Exotic"};
const char* kPlanetViews[] = {"Distant", "Next to the rings", "On the rings"};
const char* kDebugViews[] = {"Final image", "Depth", "Normals", "Ambient occlusion", "Sun shadows", "Light shafts", "Bloom", "Long shadows", "Materials (game draws)"};

ImTextureID picture(const std::string& preset) {
    return g_host->picture ? g_host->picture(preset) : ImTextureID{};
}

// Settings that work from settings.ini but are not in the menu (no page, no search): Night on
// game light is an experiment that needs a game restart and changes little, and players took it
// for a switch for the night presets. GameLight=1 in settings.ini still turns it on.
// The switches behind the one Anti-aliasing choice (applyAntiAliasing): kept for old files, not shown.
// (Studio's Image quality panel still listed them: a Temporal AA switch that did nothing.)
bool legacyAntiAliasingField(const Field& f) {
    return !strcmp(f.key, "FXAA") || !strcmp(f.key, "SMAA") || !strncmp(f.key, "TAA", 3);
}

bool hiddenFromMenu(const Field& f) {
    return !strcmp(f.key, "GameLight") || legacyAntiAliasingField(f);
}

bool supported(const Field& f) {
    if (hiddenFromMenu(f)) return false;
    return !g_host || !g_host->supports || g_host->supports(f);
}

// The effects as the Performance page lists them, with the GPU passes each one runs ("Name*": every pass
// starting with Name).
struct CostGroup {
    const char* label;
    const char* passes[4];
};
const CostGroup kCostGroups[] = {
    {"Depth & normals", {"LinearDepth", "Prepare*", "DownsampleND"}},
    {"AO & sun shadows", {"OcclusionShadow", "BilateralBlur", nullptr}},
    {"Long-range shadows / rain map", {"HeightSplat", "HeightMerge", "LightGrid*", "Casters"}},
    {"Volumetric light", {"ShadowHeight", "Volumetric", nullptr}},
    {"Bounce light (GI)", {"GI", "GITemporal", nullptr}},
    {"Neon trail", {"TrailPoint", "Trail", nullptr}},
    {"Custom sky", {"Sky*", "AuroraHalf", nullptr}},
    {"Volumetric clouds", {"Clouds", nullptr, nullptr}},
    {"Reflections", {"Reflect", nullptr, nullptr}},
    {"Neon light", {"Spill*", nullptr, nullptr}},
    {"Lamp glare and haze", {"Lamp*", nullptr, nullptr}},
    {"Lighting, grass, weather, fog", {"Lighting*", nullptr, nullptr}},
    {"Rain and snow particles", {"RainDrop", "RainSplash", "SnowFlake", "WaterSplash"}},
    {"Clear water", {"ClearWater", nullptr, nullptr}},
    {"Depth of field, motion blur", {"Focus", "DofBlur", "Cinematic"}},
    {"Light shafts", {"RayMask", "RayBlur", nullptr}},
    {"Bloom", {"BloomDown", "BloomUp", nullptr}},
    {"Exposure, colour grading", {"Luminance", "Adapt", "Final"}},
    {"Anti-aliasing", {"FXAA", "Smaa*", "TAA"}},
    {"Sharpening", {"Sharpen", "Copy", nullptr}},
};
constexpr int kCostGroupCount = static_cast<int>(sizeof(kCostGroups) / sizeof(kCostGroups[0]));

// A group's GPU time this frame (ms).
float groupTime(const PassTimings* pipeline, int group) {
    float ms = 0.0f;
    for (const char* name : kCostGroups[group].passes) {
        if (!name) continue;
        const size_t n = strlen(name);
        for (int p = 0; p < pipeline->count(); p++) {
            const bool match = name[n - 1] == '*' ? !strncmp(pipeline->name(p), name, n - 1) : !strcmp(pipeline->name(p), name);
            if (match) ms += pipeline->time(p);
        }
    }
    return ms;
}

// The group a setting's cost is measured in (kCostGroups), -1: none of its own. "Key*": every key starting
// with Key; the first match counts.
int costGroupOf(const char* key) {
    static const struct {
        const char* key;
        int group;
    } kMap[] = {
        {"AOStrength", 1}, {"AORadius", 1}, {"ShadowStrength", 1}, {"ShadowLength", 1}, {"LongShadow*", 2}, {"VolumetricLight", 3},
        {"GlobalIllumination", 4}, {"NeonTrail", 5}, {"Trail*", 5}, {"SkyMode", 6}, {"CloudAmount", 6}, {"Star*", 6}, {"Planet*", 6},
        {"BlackHole*", 6}, {"SkyEffectSize", 6}, {"AuroraSpeed", 6}, {"VolumetricClouds", 7}, {"Cloud*", 7}, {"Reflection*", 8},
        {"NeonLight", 9}, {"Floodlights", 10}, {"Lamp*", 10}, {"CarHeadlight*", 11}, {"Fog*", 11}, {"Haze*", 11}, {"Wetness", 11},
        {"Puddles", 11}, {"SnowCover", 11}, {"GrassDetail", 11}, {"Rain", 12}, {"Snow", 12}, {"WaterSplash", 12}, {"Water*", 13},
        {"MotionBlur", 14}, {"DepthOfField", 14}, {"FocusDistance", 14}, {"BokehSize", 14}, {"DofAutofocus", 14}, {"GodRay*", 15},
        {"Bloom*", 16}, {"Exposure", 17}, {"Contrast", 17}, {"Saturation", 17}, {"Vibrance", 17}, {"AntiAliasing", 18}, {"MSAASamples", 18}, {"TextureFiltering", 18}, {"RoadShimmerFix", 18}, {"RoadSheenFix", 18}, {"Sharpen", 19},
    };
    if (!key || !*key) return -1;
    for (const auto& m : kMap) {
        const size_t n = strlen(m.key);
        if (m.key[n - 1] == '*' ? !strncmp(key, m.key, n - 1) : !strcmp(key, m.key)) return m.group;
    }
    return -1;
}

// What each effect costs right now, measured on the GPU (timestamp queries).
void drawPerformance() {
    const PassTimings* pipeline = g_host->timings;
    if (!pipeline) {
        ImGui::TextDisabled("Not measured in this game yet.");
        return;
    }
    const auto& kGroups = kCostGroups;
    const float total = pipeline->total();
    const float fps = ImGui::GetIO().Framerate;
    if (total <= 0.0f) {
        ImGui::TextDisabled("Measuring...");
        return;
    }
    const float frameMs = fps > 1.0f ? 1000.0f / fps : 0.0f;
    ImGui::Text("Effects: %.2f ms per frame", total);
    if (frameMs > total) ImGui::TextDisabled("Without effects: about %.0f FPS (now %.0f)", 1000.0f / (frameMs - total), fps);
    float times[kCostGroupCount] = {};
    float most = 0.01f;
    for (int i = 0; i < kCostGroupCount; i++) {
        times[i] = groupTime(pipeline, i);
        most = std::max(most, times[i]);
    }
    if (ImGui::BeginTable("costs", 3, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg)) {
        ImGui::TableSetupColumn("Effect", ImGuiTableColumnFlags_WidthStretch, 1.6f);
        ImGui::TableSetupColumn("ms", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableSetupColumn("off", ImGuiTableColumnFlags_WidthFixed, ImGui::CalcTextSize("+000 FPS").x);
        for (int i = 0; i < kCostGroupCount; i++) {
            const float ms = times[i];
            if (ms < 0.005f) continue;
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(kGroups[i].label);
            ImGui::TableNextColumn();
            // A bar as long as its share of the most expensive effect, the time on it.
            const ImVec2 p = ImGui::GetCursorScreenPos();
            const float w = ImGui::GetContentRegionAvail().x, h = ImGui::GetTextLineHeight();
            ImGui::GetWindowDrawList()->AddRectFilled(p, ImVec2(p.x + w * ms / most, p.y + h), ImGui::GetColorU32(ImVec4(g_accent.x, g_accent.y, g_accent.z, 0.35f + 0.5f * ms / most)), 3.0f);
            ImGui::Text(" %.2f ms", ms);
            ImGui::TableNextColumn();
            // FPS gained by switching this off, from the current frame time.
            const float gain = frameMs > ms ? 1000.0f / (frameMs - ms) - fps : 0.0f;
            ImGui::TextDisabled("+%.0f FPS", gain);
        }
        ImGui::EndTable();
    }
    ImGui::TextDisabled("Measured on your GPU. Switching an effect off gains about its time.");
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
        if (!strcmp(e.name, name)) return e.colour;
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
    const ImVec2 end(centre.x + cosf(a1) * r, centre.y + sinf(a1) * r);
    const ImVec2 along(-sinf(a1), cosf(a1)), out(cosf(a1), sinf(a1));
    const float head = size * 0.15f;
    draw->AddTriangleFilled(ImVec2(end.x + along.x * head, end.y + along.y * head),
                            ImVec2(end.x + out.x * head * 0.9f - along.x * head * 0.3f, end.y + out.y * head * 0.9f - along.y * head * 0.3f),
                            ImVec2(end.x - out.x * head * 0.9f - along.x * head * 0.3f, end.y - out.y * head * 0.9f - along.y * head * 0.3f), colour);
    if (hovered) ImGui::SetTooltip("Reset to %s", tooltipPreset);
    ImGui::SameLine(0.0f, 4.0f);
    return clicked;
}

const Field* findField(const char* key) {
    for (const Field& f : fields()) {
        if (!strcmp(f.key, key)) return &f;
    }
    return nullptr;
}

// Settings of the installation (not of a look): changing them keeps the preset.
bool isMachineSetting(const Field& f) {
    return !strcmp(f.key, "NeonTrail") || !strncmp(f.key, "Trail", 5) || !strcmp(f.key, "AutoQuality") || !strcmp(f.key, "TargetFPS") || !strcmp(f.key, "DisableGameMSAA") ||
           !strcmp(f.key, "ReadableGameDepth") || !strcmp(f.key, "DisableGameFX") || !strcmp(f.key, "GameMaterials") || !strcmp(f.key, "WeatherSound") || !strcmp(f.key, "CinematicOnlyInReplays") ||
           !strncmp(f.key, "Video", 5) || !strcmp(f.key, "TAAJitter") || !strcmp(f.key, "AntiAliasing") || !strncmp(f.key, "MSAA", 4) || !strcmp(f.key, "ViewDistance") || !strcmp(f.key, "BlockDetail") || !strcmp(f.key, "GrassReach") || (!strncmp(f.key, "TAA", 3) && strcmp(f.key, "TAA")) || !strcmp(f.key, "GameNight") || !strcmp(f.key, "EngineMoon") || !strcmp(f.key, "GameSkyClouds") ||
           !strcmp(f.key, "CleanHighlights") || !strcmp(f.key, "GameHdr") || !strcmp(f.key, "EngineLights") ||
           !strcmp(f.key, "CasterShadows") || !strcmp(f.key, "CasterAlphaTest") || !strcmp(f.key, "CleanWater") || !strcmp(f.key, "WaterFarReflections") || !strcmp(f.key, "SharpWaterMirror") || !strcmp(f.key, "OverlapFix") || !strcmp(f.key, "EvenBlockLight") || !strcmp(f.key, "RealisticClouds") || !strcmp(f.key, "GameGBuffer") ||
           !strcmp(f.key, "GameLight") || !strcmp(f.key, "ShadeMenuBars") || !strcmp(f.key, "RenderScale") ||
           !strcmp(f.key, "FsrSharpness") || !strncmp(f.key, "Legacy", 6) || !strncmp(f.key, "Vr", 2) || !strncmp(f.key, "Ghost", 5);
}

// Only show what does something with the current choices (planet settings only for the
// skies that have a planet, cloud settings only with clouds on, ...).
bool isRelevant(const Field& f, const Settings& s) {
    auto is = [&f](const char* key) { return !strcmp(f.key, key); };
    const int sky = s.skyMode;
    if (is("SkyRotation")) return sky >= 2;
    if (is("MSAASamples")) return s.antiAliasing >= 1;
    if (is("CloudAmount")) return sky == 1;
    if (is("StarAmount")) return sky >= 1;
    if (is("SkyBrightness")) return sky >= 1;
    if (is("SkyEnhance")) return sky == 0;
    if (is("SkyEffectSize")) return sky == 3 || sky == 4 || sky == 5;
    if (is("NightDepth")) return sky >= 2 && sky <= 4;
    if (is("BlackHoleAzimuth") || is("BlackHoleElevation")) return (sky == 3 || sky == 5) && s.skyEffectSize > 0.0f;
    if (is("AuroraSpeed")) return sky == 4;
    if (is("PlanetType")) return sky == 2 || sky == 3 || sky == 5; // "None" switches the planet off
    if (is("PlanetSize")) return (sky == 2 || sky == 3 || sky == 5) && s.planetSize > 0.0f;
    if (is("PlanetAzimuth") || is("PlanetElevation")) return (sky == 3 || sky == 5) && s.planetSize > 0.0f;
    if (is("PlanetView")) return sky == 5 && s.planetSize > 0.0f;
    if (is("CloudCoverage") || is("CloudHeight")) return s.volumetricClouds > 0.0f;
    if (is("LongShadowRange") || is("LongShadowQuality")) return s.longShadows > 0.0f;
    if (is("ShadowFilter")) return s.longShadows > 0.0f || s.shadowStrength > 0.0f;
    if (is("ShadowLength")) return s.shadowStrength > 0.0f;
    if (is("GodRayDecay")) return s.godRays > 0.0f;
    if (is("Puddles")) return s.wetness > 0.0f;
    if (is("Spray")) return s.wetness > 0.0f || s.snowCover > 0.0f;
    if (is("LensDrops")) return s.rain > 0.0f || s.snow > 0.0f;
    if (is("ReflectionBlur")) return s.reflections > 0.0f;
    if (is("WaterFarReflections")) return s.cleanWater && s.waterSurfaces > 0.0f;
    if (is("WaterClarity")) {
        // TrackMania 2 only (it has no Water setting); Nations/United's clear water went with WaterLook Clear (2.0).
        const Field* surfaces = findField("WaterSurfaces");
        return !surfaces || !supported(*surfaces);
    }
    if (is("CarHeadlightRange") || is("CarHeadlightBeam")) return s.carHeadlights > 0.0f;
    if (is("FocusDistance") || is("BokehSize")) return s.depthOfField > 0.0f;
    if (is("DofAutofocus")) return s.depthOfField > 0.0f && s.focusDistance <= 0.0f; // a set distance overrides it
    // The video export: what the chosen format and encoder use (the game's AVI: none of it).
    const bool mp4 = s.videoCodec >= 1;
    if (is("VideoQuality")) return mp4 && s.videoBitrate <= 0.0f;
    if (is("Video10Bit")) return s.videoCodec >= 2;
    if (is("VideoEncoder") || is("VideoBitrate") || is("VideoAspect") || is("VideoOwnFrames")) return mp4;
    if (is("VideoFfmpegPreset")) return mp4 && s.videoEncoder == 1;
    if (is("VideoShutter") || is("VideoLensDof") || is("VideoGrain")) return mp4 && s.videoOwnFrames;
    if (is("VideoHdr")) return mp4; // the Dynamic range dropdown (with Blend samples in HDR)
    if (is("VideoSoundRender")) return mp4; // the game's AVI keeps its own sound pass
    if (is("VideoHdrPeak") || is("VideoHdrWhite")) return s.videoCodec >= 2 && s.video10Bit && s.videoOwnFrames && s.videoHdr;
    if (is("TargetFPS")) return s.autoQuality;
    if (is("FsrSharpness")) return s.renderScale < 0.99f;
    if (is("Sharpen")) return s.renderScale >= 0.99f; // FSR sharpening takes its place while scaled
    if (is("TAAJitter") || is("TAAOverlayFix") || is("TAANoFXAA") || is("TAARawSamples") || is("TAASharpen") || is("TAACrisp")) return s.taa;
    if (is("SMAA")) return s.fxaa;
    if (!strncmp(f.key, "Trail", 5)) return s.neonTrail > 0.0f;
    if (is("WeatherSound")) return s.rain > 0.0f || s.lightning > 0.0f || s.snow > 0.0f;
    if (is("SunAzimuth")) return s.sunElevationOverride >= 0.0f;
    return true;
}

// Choosing a sky brings the settings that make it look right (the planet with the space
// skies, the black hole's light, a darker night for the stars).
void applySkyDefaults(Settings& s, int sky) {
    if (sky == 3 || sky == 5) {
        s.skyEffectSize = 3.0f;
        s.godRays = 1.35f;
        s.godRayDecay = 0.9f;
        if (s.planetSize <= 0.0f) s.planetSize = 1.0f;
        if (sky == 5) {
            s.planetView = 1; // next to the rings
            s.skyNight = 0.5f;
        }
    } else if (sky == 2) {
        s.skyNight = 0.5f;
        s.skyBrightness = 1.0f;
        s.reflections = 1.1f;
    } else if (sky == 4) {
        s.skyRotation = 150.0f;
    }
}

// Ring world seen from on the rings: the planet and the black hole placed for that view (my test,
// 2026-10-17).
void applyOnTheRings(Settings& s) {
    s.skyEffectSize = 4.5f;
    s.planetSize = 1.15f;
    s.planetAzimuth = 20.0f;
    s.planetElevation = -4.0f;
    s.skyRotation = 150.0f;
    s.blackHoleElevation = 25.0f;
    s.skyNight = 0.5f;
}

size_t fieldSize(const Field& f) {
    return f.kind == Field::Bool ? sizeof(bool) : (f.kind == Field::Color ? sizeof(float) * 3 : sizeof(float));
}

// Whether a setting differs from the preset it started from.
bool differsFromBase(const Field& f, const Settings& s, const Settings& base) {
    const char* a = reinterpret_cast<const char*>(&s) + f.offset;
    const char* b = reinterpret_cast<const char*>(&base) + f.offset;
    if (!strcmp(f.key, "PlanetType") && (s.planetSize > 0.0f) != (base.planetSize > 0.0f)) return true;
    if (f.kind == Field::Float || f.kind == Field::Color) {
        for (int i = 0; i < (f.kind == Field::Color ? 3 : 1); i++) {
            const float x = reinterpret_cast<const float*>(a)[i], y = reinterpret_cast<const float*>(b)[i];
            if (fabsf(x - y) > 1e-4f * (fabsf(y) + 1.0f)) return true;
        }
        return false;
    }
    return memcmp(a, b, fieldSize(f)) != 0;
}

bool toggle(const char* id, bool* value); // below, with the other widgets

// What a setting does, shown when the mouse rests on it: the labels stay short, the detail is here.
// "(restart)" / "(next map)" say when a change takes effect.
const char* tooltipFor(const char* key) {
    if (g_host)
        for (const auto& t : g_host->tips)
            if (!strcmp(t.first, key)) return t.second;
    static const struct {
        const char* key;
        const char* tip;
    } kTips[] = {
        {"AOStrength", "Darkens corners and creases where light would not reach."},
        {"AORadius", "Reach of the occlusion. Large values darken whole areas, small ones only tight corners."},
        {"SunLight", "How strongly sunlit surfaces take on the sun colour."},
        {"AmbientTint", "How strongly surfaces in shade take on the sky colour."},
        {"SunColor", "The colour of the sunlight."},
        {"SkyColor", "The colour of shade and ambient light."},
        {"SkyBrightness", "Brightness of the custom sky."},
        {"CloudCoverage", "How much of the sky the clouds cover."},
        {"CloudHeight", "Height of the cloud layer. Lower clouds look bigger and closer."},
        {"SkyEnhance", "A richer colour gradient on the game's own sky."},
        {"SunGlow", "The glow and disc around the sun."},
        {"FogDensity", "How thick the haze is."},
        {"FogHeightFalloff", "How fast the haze thins out with height. 0 is the same everywhere."},
        {"FogSunScatter", "How much the haze glows around the sun."},
        {"HazeDistance", "Where the haze closes in. 1 is the default, lower brings it nearer."},
        {"GodRayDecay", "How far the light shafts reach from the sun."},
        {"AutoExposure", "How much the brightness adapts to the scene, like an eye. 0 keeps it fixed."},
        {"ToneCurve", "How bright colours roll off to white."},
        {"Vibrance", "Boosts weak colours more than strong ones. Below 0 mutes them."},
        {"Temperature", "Warmer (orange) or cooler (blue) image."},
        {"Tint", "Shifts the image towards green or magenta."},
        {"Lift", "Brightness of the darkest parts."},
        {"Gamma", "Brightness of the mid-tones."},
        {"Gain", "Brightness of the highlights."},
        {"SplitToning", "Cool shadows, warm highlights."},
        {"Puddles", "Standing water on flat ground. Needs wet roads."},
        {"GrassDetail", "Grass patches and blades close to the camera."},
        {"MowingStripes", "Light and dark mowing stripes on grass."},
        {"Wind", "Slant of the rain, movement of grass and clouds."},
        {"BokehSize", "The largest blur size of depth of field, at 1080p."},
        {"ShadowStrength", "Strength of the added sun shadows. 0 keeps the game's own."},
        {"ShadowLength", "How far shadows reach from each point. Longer is more accurate but slower."},
        {"LongShadows", "Shadows from far-away objects, such as hills and buildings."},
        {"LongShadowRange", "How far the long shadows reach, in metres."},
        {"LongShadowQuality", "Stepped is fast. Every cell is slower but leaves no gaps behind thin walls."},
        {"ShadowFilter", "New keeps far shadows and grass calm. Old is the 1.6 look, to compare."},
        {"NeonLight", "Neon blocks light the road and walls around them."},
        {"GlobalIllumination", "Sunlit surfaces light their surroundings."},
        {"GameSunColor", "How much of the sun's colour comes from the map instead of the preset."},
        {"SunElevation", "Overrides the sun's height in degrees. -1 uses the game's sun."},
        {"SunAzimuth", "Overrides the compass direction of the sun. -1 keeps the game's."},
        {"SkyNight", "How dark the sky gets at night. -1 picks it from the map."},
        {"SkyEffectSize", "0 turns the black hole off. Above 3 the camera is close to it. With the aurora: how strong it shines."},
        {"NightDepth", "How dark the night gets when Night darkening is automatic. 1 is a real night."},
        {"PlanetSize", "0 turns the planet off."},
        {"PlanetView", "Where the camera sits relative to the planet's rings."},
        {"CloudAmount", "Clouds in the clear sky."},
        {"VolumetricLight", "Haze that shows the sun's shadows as beams."},
        {"HighlightBoost", "How strongly lamps and bright spots glow."},
        {"BorderGlow", "Glow of the neon strips along the road. Needs Game light sources."},
        {"CarHeadlights", "Two spotlights on the front of your car that light the road and show as beams in haze. 1 is full, 0 is off. Works in races and replays."},
        {"CarHeadlightRange", "How far the headlights reach."},
        {"CarHeadlightBeam", "How strongly the light cone shows in the air."},
        {"LampGlare", "Soft glare around lamps. 0 is off. Needs Game light sources."},
        {"LampHaze", "Lamps glow in the haze around them, more with more haze. 1 is full, 0 is off. Needs Game light sources."},
        {"LampSkyHalos", "Lamp halos also shine over the sky at night. Needs Game light sources."},
        {"Floodlights", "Brightness and glow of stadium floodlights, start lights and other lamps. 1 is the default. Needs Game light sources."},
        {"ToneKnee", "Where bright colours start to roll off instead of clipping."},
        {"NightSurfaces", "How bright floodlit surfaces get at night. 1 keeps the game's white."},
        {"Rain", "0 is dry, 2 is a downpour."},
        {"Snow", "0 is none, 2 is a blizzard."},
        {"LensDrops", "Drops and flakes run down the camera lens."},
        {"WeatherShelter", "No rain or snow under roofs and bridges."},
        {"WeatherSound", "Volume of rain and thunder."},
        {"WaterSurfaces", "Reflections on pools and the sea."},
        {"WaterSplash", "Spray, ripples and foam where the car enters water, plus a bow wave and drips. 0 is off."},
        {"Reflections", "Reflections on the dry track. Above 1 it turns into a mirror."},
        {"Spray", "Spray from the car's tyres on wet roads and snow."},
        {"CinematicOnlyInReplays", "Motion blur and depth of field only in replays and video export."},
        {"VideoExportBest", "During export: full effect quality, no auto quality, and effects timed to the video so rain and exposure match the picture."},
        {"VideoCodec", "File format of Shoot video. H.264 plays everywhere; HEVC and AV1 make smaller files but are harder to edit. Falls back to H.264 if the encoder is missing."},
        {"VideoQuality", "Picture quality. 80 is close to the source, 92 suits editing, 62 is small. Ignored when a bitrate is set."},
        {"Video10Bit", "10-bit HEVC and AV1 avoid colour bands in skies, fog and glows. H.264 stays 8-bit and gets a fine dither."},
        {"VideoBitrate", "Fixed average bitrate in Mbit/s, for upload limits (Discord: 8 Mbit/s fits 10 s in 10 MB). 0 lets Video quality decide (recommended)."},
        {"VideoEncoder", "Graphics card: fast, and on NVIDIA (driver R570 or newer) the best quality per megabyte. ffmpeg: software encoding, better on AMD or Intel; needs ffmpeg.exe in your TMVS folder or on PATH and can slow the export."},
        {"VideoFfmpegPreset", "Encoder effort. Fast keeps up with any export; Best (slow) packs the most quality per megabyte but the export waits for it."},
        {"VideoOwnFrames", "Blends the export's samples in HDR before tone curve, bloom and grading. Lights streak like on a real camera and the file gets 10 bits or dither. Needed for HDR10 and lens depth of field. Off: the game blends 8-bit frames."},
        {"VideoShutter", "How much of each frame the motion blur covers. 360 blurs the whole frame (smoothest); 180 is the film look, crisper and faster to export. Needs motion blur in Shoot video."},
        {"VideoSoundRender", "Mixes the game's sound while the frames render, in sync at any speed. No real-time sound pass at the end. Takes effect after a game restart."},
        {"VideoLensDof", "Depth of field from the samples themselves: true bokeh, no halos at edges. Needs 16 or more samples per frame (high quality 4x4 or more in Shoot video); with fewer, a normal blur."},
        {"VideoGrain", "How much film grain goes into the video (1 = as on screen). Grain costs file size: 0.5 keeps the feel, 0 is smallest."},
        {"VideoAspect", "Crops the video to a wider picture from the centre; the file has no black bars. Pick a larger size in Shoot video for the width you want."},
        {"VideoHdr", "SDR (classic): the game blends the samples itself.\nSDR (HDR blend): the mod blends them before colours are finished: cleaner light streaks, no colour bands. Recommended.\nHDR10: for HDR screens; lights stay brighter than white. Uses 10-bit HEVC. YouTube makes an SDR copy."},
        {"VideoHdrPeak", "Brightest light in nits. 1000 suits most HDR monitors and YouTube."},
        {"VideoHdrWhite", "Brightness of the normal picture's white on an HDR screen, in nits. 203 is the broadcast reference. If the video looks darker than the game, raise it towards your Windows SDR brightness (often 250-300)."},

        {"FocusDistance", "Metres to the sharp point. 0 focuses automatically."},
        {"DofAutofocus", "Where automatic focus sits. Middle: the screen centre. Car: your car, or the centre while it is off screen. A click in photo mode still wins."},
        {"AntiAliasing", "Smooths jagged edges. Uses MSAA where the card can, else SMAA."},
        {"MSAASamples", "Higher is smoother but slower. 4x is the best balance."},
        {"TextureFiltering", "Sharper road and kerbs far away. Higher values can show more fine lines on the road."},
        {"RoadSheenFix", "Removes the light bands along the kerbs that move with the view."},
        {"LegacyGameShadows", "The game's own sun shadows. Ours replace them."},
        {"LegacyHdrClamp", "Stops bright tyre-mark shapes on the road with Game HDR."},
        {"ViewDistance", "Draws less of huge maps for more FPS. Far blocks disappear. Not in photo mode or video export."},
        {"BlockDetail", "Keeps curves round further away. Roads get twice the distance, Max keeps everything round."},
        {"GrassReach", "Draws the grass blades further from the camera."},
        {"TAA", "Smooths edges by blending frames. Costs a little sharpness."},
        {"TAAJitter", "Shifts the image by sub-pixels each frame for finer edges."},
        {"TAAOverlayFix", "Keeps changing digits on the car (CenterSpeed) from smearing."},
        {"TAANoFXAA", "Skips FXAA and SMAA while TAA and its jitter run, so the image is not blurred twice."},
        {"TAARawSamples", "Averages the jittered frames without blurring each one first: much crisper."},
        {"TAASharpen", "Extra sharpening that only runs with TAA on. 0 is off."},
        {"TAACrisp", "Takes more of each new frame: crisper, a little less calm. 0 is the softest."},
        {"Sharpen", "Contrast-adaptive sharpening (CAS). Replaced by FSR sharpening when Render scale is below 1.00."},
        {"AutoQuality", "Switches off the costliest effects when FPS falls below the target, and back on when there is room. Light shafts, neon light and long shadows stay. Your settings are kept."},
        {"TargetFPS", "The frame rate auto quality aims for."},
        {"RenderScale", "Renders at this fraction of your screen resolution and scales up with AMD FSR 1; the HUD stays sharp. 1.00 is off. 0.77 costs a little sharpness, 0.67 more, for clearly more FPS. Photos, captures and video export use full resolution. Needs Game HDR."},
        {"FsrSharpness", "FSR sharpening of the scaled image: 0 none, 1 strongest. Replaces Sharpening while Render scale is below 1."},
        {"DisableGameMSAA", "Turns off the game's own MSAA, which the effects don't need. (restart)"},
        {"ReadableGameDepth", "Lets effects work in replays and video export. (restart)"},
        {"GameMaterials", "Reads the game's material ids, for the TMUF sea and the debug view."},
        {"LegacyMaterials", "Grass, dirt, sand and snow get no reflections or wet look."},
        {"LegacyWetDirtRoads", "Dirt roads get wet and puddles in rain, like roads. Off: dry like the grass."},
        {"Intensity", "How strong the built-in presets are. Your own presets stay as saved."},
        {"Low", "Light touches only. Closest to the game."},
        {"Medium", "Calmer light, haze and colours. Good for racing."},
        {"High", "The presets as made, without the space skies."},
        {"Extreme", "Everything, with the black hole and Ring World skies."},
        {"LegacyGloss", "How much the roads of the older games reflect. Low: a sheen. 1: a mirror, as before."},
        {"DisableGameFX", "Turns off the game's own bloom and colour filter. (next map)"},
        {"GameNight", "Lights day maps like midnight under night skies."},
        {"EngineMoon", "Moonlight under the black hole sky: from the black hole, the game's own, or off. (next map)"},
        {"GameSkyClouds", "Keeps the game's own clouds when the look has its own sky or clouds. Under night skies also the sunset in the sea."},
        {"GameHdr", "Draws in high dynamic range so bright lights keep detail. Captures include it."},
        {"CleanHighlights", "Evens out floodlit white at night. Off: the old look with patchy highlights."},
        {"EngineLights", "Lamps and glows use the game's own light sources. Needs Game HDR."},
        {"CasterShadows", "Long shadows from the game's own models, lit by the sun or black hole. Needs Long shadows."},
        {"CasterAlphaTest", "Fences, grids and lattice towers cast patterned shadows. Off: they cast none."},
        {"CleanWater", "Sharp reflections in pools. Off: blotchy ramp reflections."},
        {"WaterClarity", "Clear water: you see the bottom, deeper water turns blue-green. 0 is the game's murky water."},
        {"WaterLook", "Calm: the game's water without ripples. Game: the game's water with the mod's waves."},
        {"WaterCalm", "How smooth the water is with Calm."},
        {"WaterFarReflections", "Pools and the sea also mirror distant stands and masts. Off: near objects only."},
        {"SharpWaterMirror", "The game's mirror image in the water at up to four times its resolution. Off: the game's blocky mirror."},
        {"OverlapFix", "TMUnlimiter maps: overlapping blocks at the same height no longer flicker. Engine off shows on top, then boosters, then start, finish and checkpoints, then the block placed last. Works with shaders off too."},
        {"RealisticClouds", "Realistic clouds in fair weather. Off: simpler clouds that cost fewer FPS."},
        {"EvenBlockLight", "Sunset and night maps: some platforms are too bright in the game's own lighting. This evens them out. Works with shaders off too."},
        {"GameGBuffer", "Real surface normals, so AO, shadows and reflections follow bump maps and the car's shape. Needs Game HDR. (restart the first time)"},
        {"GameLight", "Darkens night by dimming the game's own lighting, not the whole image: paint keeps its colour and lamp-lit areas stay bright. Needs Game HDR and Game light sources. (restart the first time)"},
        {"ShadeMenuBars", "Shows the mirrored replay under the replay menu bars. Off: black bars."},
        {"VrEffects", "Shows the effects in the VR headset. Off: only this menu. Experimental. (restart)"},
        {"VrComfort", "In the headset: no motion blur, depth of field, vignette, film grain, lens flares or colour fringes."},
        {"VrQuality", "The effects run once per eye. Balanced leaves out volumetric light and bounce light, Fast also long shadows, clouds and light shafts."},
        {"VrTaa", "Smooths edges and noise over frames, each eye on its own. Experimental: may flicker."},
        {"VrLensDrops", "Rain drops and snow flakes in front of your eyes, like on a windshield or a visor."},
        {"VrLensDistance", "How far in front of your eyes the drops sit, in metres. 0: on each eye's lens."},
        {"NeonTrail", "A glowing trail behind the car. 0 is off."},
        {"TrailTyres", "Two lines from the rear tyres instead of one."},
        {"TrailDuration", "Seconds until the trail fades. 0 keeps the whole run."},
        {"TrailKeepRuns", "How many earlier runs' trails stay after a restart, dimmer the older they are. 0 clears the trail on every restart."},
        // The plainer ones too, so every setting says something when the pointer rests on it.
        {"SkyMode", "Game sky keeps the game's own sky, the others replace it. Picking one also sets what suits it (planet, black hole light, night darkness)."},
        {"SkyRotation", "Turns stars, black hole, planet and aurora around you."},
        {"StarAmount", "Number and brightness of the stars, and how often shooting stars cross."},
        {"AuroraSpeed", "How fast the aurora's curtains move."},
        {"BlackHoleAzimuth", "Compass direction of the black hole in the sky."},
        {"BlackHoleElevation", "Height of the black hole in the sky."},
        {"PlanetType", "Which planet the sky shows. None turns it off."},
        {"PlanetAzimuth", "Compass direction of the planet in the sky."},
        {"PlanetElevation", "Height of the planet in the sky."},
        {"VolumetricClouds", "3D clouds over any sky, lit by the sun. 0 is off."},
        {"GodRays", "Rays of light around the visible sun."},
        {"Bloom", "Soft glow around the bright parts of the image."},
        {"BloomRadius", "Wider or tighter glow."},
        {"LensFlare", "Ghost reflections of the sun, as in a camera lens."},
        {"ChromaticAberration", "Colour fringes towards the edges of the screen."},
        {"Vignette", "Darker corners."},
        {"FilmGrain", "Fine film noise."},
        {"Exposure", "Overall brightness, in camera stops (EV)."},
        {"Contrast", "The difference between dark and bright parts."},
        {"Saturation", "Strength of all colours. 0 takes them out."},
        {"Wetness", "A darker, glossy, reflective track, as after rain."},
        {"SnowCover", "Snow on everything that faces up. Cars keep their paint."},
        {"Lightning", "How often lightning strikes: a bolt, a flash over the track, thunder."},
        {"ReflectionBlur", "Blurs the dry track's reflection into a soft sheen."},
        {"TrailColor", "The colour of the neon trail."},
        {"GhostTint", "Off: the game's own ghost. On: ghost cars in your colour."},
        {"GhostColor", "The ghost cars' colour (Ghost colour On)."},
        {"GhostVisibility", "From faint to strong. 0.5 is about the game's brightness."},
        {"TrailWidth", "Width of the trail, in metres."},
        {"MotionBlur", "Blur from camera movement. 1 is one full frame of movement."},
        {"DepthOfField", "Blurs what is in front of and behind the point in focus."},
        {"FXAA", "Smooths edges within one frame: SMAA, or FXAA (a little softer, a little faster)."},
        {"SMAA", "Smoother long edges and sharper textures than FXAA. About 0.2 ms more at 1440p. Off: FXAA."},
        {"Quality", "Samples for AO, shadows, clouds, volumetric light and bounce light. Low is clearly faster."},
        // Sharing presets as text (Shaders page).
        {"ShareCopy", "Copies the current look as a line of text (TMVS1:...) to share. Machine settings (auto quality, sound volume, neon trail) are not included. Works in TrackMania Nations/United and TrackMania 2."},
        {"SharePaste", "Applies a share code from the clipboard as an unsaved look; Save as preset keeps it. Saved presets are not changed. Unknown settings are ignored, out-of-range values are clamped."},
        // Photo mode (General, not a look setting).
        {"SplitPhotoLabels", "Adds both sides' names to the bottom of split photos."},
        {"MapFileNames", "Names photos and videos after the map and the time. Off: photo_001, video_001."},
        // TrackMania 2 (maniaplanet.ini, the host's own panel).
        {"BlackHoleMoon", "Brightness of the black hole's light on night maps, with Game moonlight set to Black hole. 1 is as bright as the moon was. Shadows: the game's moon shadows where the black hole stands near the moon, otherwise only short contact shadows."},
    };
    for (const auto& t : kTips)
        if (!strcmp(t.key, key)) return t.tip;
    return nullptr;
}

// A tooltip that wraps instead of running off the screen.
void showTip(const char* text) {
    ImGui::BeginTooltip();
    ImGui::PushTextWrapPos(ImGui::GetFontSize() * 26.0f);
    ImGui::TextUnformatted(text);
    ImGui::PopTextWrapPos();
    ImGui::EndTooltip();
}

// --- Horizon's themes: the shapes ------------------------------------------------------------
// Pages drawn in Horizon Host's menu take its theme (plugin ABI 1.8). Stadium is Trackmania's graphics menu:
// a setting per translucent row, choices as < value > cyclers, thin white sliders, section heads underlined
// in white, a help panel on the right with what the setting under the pointer does and costs. Exchange keeps
// our layout in the host's grey rounded cards, with the cyclers. Our own F8 menu and older hosts: kind None.

ImFont* themeFont(ImFont* f) { return f ? f : ImGui::GetFont(); }
ImFont* labelFont() { return themeFont(g_theme.fontLabel); }
ImFont* bodyFont() { return themeFont(g_theme.fontBody); }

// A colour from 0..255 RGB and alpha, faded like ImGui's own (BeginDisabled).
ImU32 rgba(int r, int g, int b, float a) {
    return ImGui::GetColorU32(ImVec4(r / 255.0f, g / 255.0f, b / 255.0f, a));
}
ImU32 themeColour(const ImVec4& c, float alpha = 1.0f) {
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

// The themes' slider, as Horizon's own (ck::slider), the value on the right of the track. Stadium: a thin white line
// filled up to the value and a white rectangular grab; Exchange: a rounded track filled with the accent and a round
// knob. It is ImGui's slider underneath (drag, Ctrl+click to type, navigation), drawn over; Left/Right step it by
// a hundredth (an int by one) while it has the focus. Returns true when the value changed.
bool g_pickHovered = false; // Exchange: the control was under the pointer (its label is the last item)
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
    bool changed = isInt ? ImGui::SliderInt(id, static_cast<int*>(value), static_cast<int>(mn), static_cast<int>(mx))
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
    if (isInt) ImFormatString(text, sizeof(text), "%d", *static_cast<int*>(value));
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
struct Row {
    ImVec2 min, max;
    float controlW = 0.0f;
    ImDrawListSplitter split;
};
float g_controlW = 0.0f; // the open row's control width (for drawField's controls)

void rowBegin(Row& r, const char* label) {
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
    dl->AddText(f, f->FontSize, ImVec2(r.min.x + 16.0f * s, std::floor(r.min.y + (h - textH) * 0.5f)), ImGui::GetColorU32(ImGuiCol_Text), label, end);
    dl->PopClipRect();
}
// The cursor where the reset arrow goes (left of the control), then where the control goes.
void rowReset(const Row& r) {
    const float s = g_scale, fh = ImGui::GetFrameHeight();
    ImGui::SetCursorScreenPos(ImVec2(r.max.x - 14.0f * s - r.controlW - fh - 8.0f * s, std::floor((r.min.y + r.max.y - fh) * 0.5f)));
}
void rowControl(const Row& r, float width = 0.0f) {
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

// Stadium's help panel: what the setting under the pointer does (its tooltip) and its GPU cost. While a page
// shows it, the settings' tooltips go there instead.
struct Help {
    bool shown = false; // the panel is on this page
    int page = -1;
    std::string key, title, text;
};
Help g_help;

// A setting's explanation: into the help panel while one is shown, else a tooltip.
void explain(const char* key, const char* title, const char* text) {
    if (g_help.shown) {
        g_help.key = key ? key : "";
        g_help.title = title ? title : "";
        g_help.text = text ? text : "";
        return;
    }
    if (text) showTip(text);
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

bool pick(const char* label, int* value, const char* const* items, int count) {
    if (stadium()) return cycler(label, value, items, count, ImVec2(g_controlW, ImGui::GetFrameHeight()));
    if (exchange()) {
        const bool changed = cycler(label, value, items, count, ImVec2(ImGui::CalcItemWidth(), ImGui::GetFrameHeight()));
        g_pickHovered = ImGui::IsItemHovered();
        labelAfter(label);
        return changed;
    }
    return ImGui::Combo(label, value, items, count);
}

// One setting as a widget. Returns true when the look changed (-> preset becomes Custom). Stadium: a row with the
// label on the left and the control on the right (bools as Off/On); else the control with its label after it.
bool drawFieldRow(const Field& f, Settings& s, const char* label);

// A row; Ghost colour's colour and visibility greyed out while it is off (they do nothing then).
bool drawField(const Field& f, Settings& s, const char* label = nullptr) {
    const bool off = (!strcmp(f.key, "GhostColor") || !strcmp(f.key, "GhostVisibility")) && !s.ghostTint;
    if (!off) return drawFieldRow(f, s, label);
    ImGui::BeginDisabled();
    const bool changed = drawFieldRow(f, s, label);
    ImGui::EndDisabled();
    return changed;
}

bool drawFieldRow(const Field& f, Settings& s, const char* label) {
    if (!supported(f)) return false;
    char* base = reinterpret_cast<char*>(&s);
    if (!label) label = f.label;
    bool changed = false;
    g_pickHovered = false;
    ImGui::PushID(f.key);
    // Machine settings (FPS target, sound volume, ...) are not part of a preset: no reset.
    const Config& config = Config::get();
    const bool differs = !isMachineSetting(f) && differsFromBase(f, s, config.baseline());
    auto reset = [&] {
        memcpy(base + f.offset, reinterpret_cast<const char*>(&config.baseline()) + f.offset, fieldSize(f));
        if (!strcmp(f.key, "PlanetType")) s.planetSize = config.baseline().planetSize;
        changed = true;
    };
    const bool row = stadium();
    Row r;
    if (row) {
        rowBegin(r, label);
        if (differs) {
            rowReset(r);
            if (resetButton(true, config.basePreset().c_str())) reset();
        }
        rowControl(r);
    } else {
        if (resetButton(differs, config.basePreset().c_str())) reset();
        ImGui::SetNextItemWidth(ImGui::CalcItemWidth() - ImGui::GetFrameHeight() - 4.0f);
    }
    bool hovered = false;
    switch (!strcmp(f.key, "VideoHdr") ? Field::Int : f.kind) {
        case Field::Bool:
            if (row) {
                // Off / On, as in Trackmania's own menu.
                static const char* kOffOn[] = {"Off", "On"};
                bool& on = *reinterpret_cast<bool*>(base + f.offset);
                int v = on ? 1 : 0;
                if (cycler("##on", &v, kOffOn, 2, ImVec2(r.controlW, ImGui::GetFrameHeight()))) {
                    on = v != 0;
                    changed = true;
                }
                break;
            }
            // A switch, like the rest of the menu.
            changed |= toggle("##on", reinterpret_cast<bool*>(base + f.offset));
            hovered = ImGui::IsItemHovered();
            ImGui::SameLine();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(label);
            hovered |= ImGui::IsItemHovered();
            break;
        case Field::Int: {
            int* value = reinterpret_cast<int*>(base + f.offset);
            if (!strcmp(f.key, "VideoHdr")) {
                // One list for two switches (Blend samples in HDR, HDR10 video): which picture the file gets.
                static const char* kRanges[] = {"SDR (classic)", "SDR (HDR blend)", "HDR10"};
                int choice = !s.videoOwnFrames ? 0 : (s.videoHdr && s.videoCodec >= 2 && s.video10Bit) ? 2 : 1;
                if (pick(label, &choice, kRanges, IM_ARRAYSIZE(kRanges))) {
                    s.videoOwnFrames = choice > 0;
                    s.videoHdr = choice == 2;
                    if (choice == 2) {
                        if (s.videoCodec < 2) s.videoCodec = 2; // HDR10 needs HEVC or AV1
                        s.video10Bit = true;
                    }
                    changed = true;
                }
            } else if (!strcmp(f.key, "VrQuality")) {
                static const char* kVrQualities[] = {"Full", "Balanced", "Fast"};
                changed |= pick(label, value, kVrQualities, IM_ARRAYSIZE(kVrQualities));
            } else if (!strcmp(f.key, "AntiAliasing")) {
                static const char* kAntiAliasing[] = {"Off", "On"};
                changed |= pick(label, value, kAntiAliasing, IM_ARRAYSIZE(kAntiAliasing));
            } else if (!strcmp(f.key, "MSAASamples")) {
                static const char* kSamples[] = {"2x", "4x", "8x"};
                int choice = *value >= 8 ? 2 : (*value >= 4 ? 1 : 0);
                if (pick(label, &choice, kSamples, IM_ARRAYSIZE(kSamples))) {
                    *value = 2 << choice;
                    changed = true;
                }
            } else if (!strcmp(f.key, "WaterLook")) {
                // Stored as before: 0 Game, 3 Calm (Clear and Reflective are gone; settings.ini's 1 and 2 read as Calm).
                static const char* kLooks[] = {"Game", "Calm"};
                int choice = *value == 0 ? 0 : 1;
                if (pick(label, &choice, kLooks, IM_ARRAYSIZE(kLooks))) {
                    *value = choice ? 3 : 0;
                    changed = true;
                }
            } else if (!strcmp(f.key, "RoadSheenFix")) {
                static const char* kOnOff[] = {"Off", "On"};
                changed |= pick(label, value, kOnOff, IM_ARRAYSIZE(kOnOff));
            } else if (!strcmp(f.key, "TextureFiltering")) {
                static const char* kFiltering[] = {"Off", "2x", "4x", "8x", "16x"};
                int choice = *value >= 16 ? 4 : (*value >= 8 ? 3 : (*value >= 4 ? 2 : (*value >= 2 ? 1 : 0)));
                if (pick(label, &choice, kFiltering, IM_ARRAYSIZE(kFiltering))) {
                    *value = choice ? 1 << choice : 0;
                    changed = true;
                }
            } else if (!strcmp(f.key, "ViewDistance")) {
                static const char* kDistances[] = {"Full", "1500 m", "1000 m", "700 m", "500 m"};
                changed |= pick(label, value, kDistances, IM_ARRAYSIZE(kDistances));
            } else if (!strcmp(f.key, "BlockDetail")) {
                static const char* kDetails[] = {"Game", "1.5x, roads 3x", "2x, roads 4x", "4x, roads 8x", "Max"};
                changed |= pick(label, value, kDetails, IM_ARRAYSIZE(kDetails));
            } else if (!strcmp(f.key, "GrassReach")) {
                static const char* kReaches[] = {"Game", "1.5x", "2x", "3x"};
                changed |= pick(label, value, kReaches, IM_ARRAYSIZE(kReaches));
            } else if (!strcmp(f.key, "Quality")) {
                static const char* kQualities[] = {"Low (fast)", "Medium", "High"};
                changed |= pick(label, value, kQualities, IM_ARRAYSIZE(kQualities));
            } else if (!strcmp(f.key, "SkyMode")) {
                if (pick(label, value, kSkyModes, IM_ARRAYSIZE(kSkyModes))) {
                    applySkyDefaults(s, *value);
                    changed = true;
                }
            } else if (!strcmp(f.key, "PlanetType")) {
                int choice = s.planetSize > 0.0f ? *value + 1 : 0;
                if (pick(label, &choice, kPlanetChoices, IM_ARRAYSIZE(kPlanetChoices))) {
                    if (choice == 0) {
                        s.planetSize = 0.0f;
                    } else {
                        *value = choice - 1;
                        if (s.planetSize <= 0.0f) s.planetSize = 1.0f;
                    }
                    changed = true;
                }
            } else if (!strcmp(f.key, "ToneCurve")) {
                static const char* kCurves[] = {"The game's", "TMVS (keeps hue)", "ACES (film)"};
                changed |= pick(label, value, kCurves, IM_ARRAYSIZE(kCurves));
            } else if (!strcmp(f.key, "VideoCodec")) {
                static const char* kCodecs[] = {"Game's AVI", "MP4 (H.264)", "MP4 (HEVC)", "MP4 (AV1)"};
                changed |= pick(label, value, kCodecs, IM_ARRAYSIZE(kCodecs));
            } else if (!strcmp(f.key, "VideoEncoder")) {
                static const char* kEncoders[] = {"Graphics card", "ffmpeg (software)"};
                changed |= pick(label, value, kEncoders, IM_ARRAYSIZE(kEncoders));
            } else if (!strcmp(f.key, "VideoFfmpegPreset")) {
                static const char* kSpeeds[] = {"Fast", "Balanced", "Best (slow)"};
                changed |= pick(label, value, kSpeeds, IM_ARRAYSIZE(kSpeeds));
            } else if (!strcmp(f.key, "VideoAspect")) {
                static const char* kAspects[] = {"As shot", "2:1", "2.39:1 (cinema)"};
                changed |= pick(label, value, kAspects, IM_ARRAYSIZE(kAspects));
            } else if (!strcmp(f.key, "DofAutofocus")) {
                static const char* kFocusModes[] = {"Middle", "Car"};
                changed |= pick(label, value, kFocusModes, IM_ARRAYSIZE(kFocusModes));
            } else if (!strcmp(f.key, "EngineMoon") && g_host && g_host->engineMoon) {
                // TrackMania 2: what its choices can do there (maniaplanet/src/overlay.cpp).
                changed |= g_host->engineMoon(s, label);
            } else if (!strcmp(f.key, "EngineMoon")) {
                static const char* kMoons[] = {"Game's", "Black hole", "Off"};
                changed |= pick(label, value, kMoons, IM_ARRAYSIZE(kMoons));
            } else if (!strcmp(f.key, "LongShadowQuality")) {
                static const char* kLongQualities[] = {"Stepped", "Every cell"};
                changed |= pick(label, value, kLongQualities, IM_ARRAYSIZE(kLongQualities));
            } else if (!strcmp(f.key, "ShadowFilter")) {
                static const char* kShadowFilters[] = {"Old", "New"};
                changed |= pick(label, value, kShadowFilters, IM_ARRAYSIZE(kShadowFilters));
            } else if (!strcmp(f.key, "PlanetView")) {
                const bool picked = pick(label, value, kPlanetViews, IM_ARRAYSIZE(kPlanetViews));
                if (picked && *value == 2 && s.skyMode == 5) applyOnTheRings(s);
                changed |= picked;
            } else if (row) {
                changed |= themeSlider("##v", value, true, f.min, f.max, "%d", r.controlW);
            } else if (exchange()) {
                changed |= themeSlider("##v", value, true, f.min, f.max, "%d", ImGui::CalcItemWidth());
                labelAfter(label);
            } else {
                changed |= ImGui::SliderInt(label, value, static_cast<int>(f.min), static_cast<int>(f.max));
            }
            break;
        }
        case Field::Color:
            if (row) {
                rowControl(r, ImGui::GetFrameHeight() * 1.6f);
                changed |= ImGui::ColorEdit3("##colour", reinterpret_cast<float*>(base + f.offset), ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel);
            } else {
                changed |= ImGui::ColorEdit3(label, reinterpret_cast<float*>(base + f.offset), ImGuiColorEditFlags_NoInputs);
            }
            break;
        default:
        {
            const float value = *reinterpret_cast<const float*>(base + f.offset);
            const char* format = !strcmp(f.key, "TargetFPS") || !strcmp(f.key, "VideoShutter") ? "%.0f"
                                 : !strcmp(f.key, "VideoBitrate")                                ? (value <= 0.0f ? "Auto" : "%.1f")
                                                                                                 : "%.2f";
            if (row) {
                changed |= themeSlider("##v", base + f.offset, false, f.min, f.max, format, r.controlW);
            } else if (exchange()) {
                changed |= themeSlider("##v", base + f.offset, false, f.min, f.max, format, ImGui::CalcItemWidth());
                labelAfter(label);
            } else
                changed |= ImGui::SliderFloat(label, reinterpret_cast<float*>(base + f.offset), f.min, f.max, format);
        }
            break;
    }
    if (row) hovered = rowEnd(r, ImGui::IsItemFocused() || ImGui::IsItemActive());
    else if (f.kind != Field::Bool || !strcmp(f.key, "VideoHdr")) hovered = ImGui::IsItemHovered() || g_pickHovered;
    if (hovered) explain(f.key, label, tooltipFor(f.key));
    ImGui::PopID();
    if (!changed) return false;
    Config::get().markDirty();
    return !isMachineSetting(f);
}

bool drawKey(Settings& s, const char* key, const char* label = nullptr) {
    const Field* f = findField(key);
    return f && isRelevant(*f, s) && drawField(*f, s, label);
}

bool containsNoCase(const char* text, const char* query) {
    for (; *text; text++) {
        size_t i = 0;
        while (query[i] && text[i] && tolower(static_cast<unsigned char>(text[i])) == tolower(static_cast<unsigned char>(query[i]))) i++;
        if (!query[i]) return true;
    }
    return false;
}

// --- Widgets -------------------------------------------------------------------

// New pages last: the page's number is saved (MenuPage); the bar shows Video and Resource packs
// before Settings.
enum Page { kShaders, kCustomize, kStudio, kMaps, kPerformance, kSettings, kAbout, kVideo, kPacks, kMisc, kClips, kPageCount };
static_assert(kShaders == pages::kShaders && kCustomize == pages::kCustomize && kStudio == pages::kStudio && kMaps == pages::kMaps &&
                  kPerformance == pages::kPerformance && kSettings == pages::kSettings && kAbout == pages::kAbout && kVideo == pages::kVideo &&
                  kPacks == pages::kPacks && kMisc == pages::kMisc && kClips == pages::kClips && pages::kCaptureSettings >= kPageCount,
              "menu.h pages:: must match Page");


ImU32 colour(const ImVec4& c, float alpha) {
    return ImGui::GetColorU32(ImVec4(c.x, c.y, c.z, c.w * alpha));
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

// A switch with its label in front and a tooltip. Returns true when flipped.
// A hotkey's current name for texts ("F8", "Shift+F6"), "no key" if the player turned it off.
std::string keyText(keys::Action a) {
    const keys::Binding b = keys::get(a);
    return b.vk ? keys::name(b) : std::string("no key");
}

// Set while the Hotkeys panel is drawn: a key capture whose panel is gone (other page, menu
// closed) is cancelled at the end of the frame, else the keyboard would stay captured.
bool g_keysShown = false;

// The Hotkeys panel: one row per action, Change waits for the next key press (Esc cancels).
void drawHotkeys() {
    g_keysShown = true;
    if (keys::hostOwned()) {
        ImGui::TextDisabled("Set in the Horizon menu (Hotkeys).");
        return;
    }
    ImGui::TextDisabled("Press the new key (Esc cancels). Letters need Ctrl or Alt.");
    if (ImGui::BeginTable("hotkeys", 3, ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("a", ImGuiTableColumnFlags_WidthStretch, 3.0f);
        ImGui::TableSetupColumn("b", ImGuiTableColumnFlags_WidthStretch, 2.0f);
        ImGui::TableSetupColumn("c", ImGuiTableColumnFlags_WidthFixed, 80.0f * g_scale);
        for (int i = 0; i < static_cast<int>(keys::Action::Count); i++) {
            const keys::Action a = static_cast<keys::Action>(i);
            if (!keys::info(a).available) continue;
            const bool mine = keys::capturing() && keys::captureTarget() == a;
            ImGui::PushID(i);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(keys::info(a).label);
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            if (mine) ImGui::TextColored(g_accent, "Press a key...");
            else ImGui::TextUnformatted(keyText(a).c_str());
            ImGui::TableNextColumn();
            if (!mine) {
                // Horizon's themes: its plain button; our look: a dark one beside the orange.
                ImGui::PushStyleColor(ImGuiCol_Button, themed() ? g_theme.button : ImVec4(0.16f, 0.17f, 0.21f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, themed() ? g_theme.buttonHover : ImVec4(0.22f, 0.23f, 0.28f, 1.0f));
            }
            const bool pressed = ImGui::Button(mine ? "Cancel" : "Change", ImVec2(-FLT_MIN, 0.0f));
            if (!mine) ImGui::PopStyleColor(2);
            if (pressed) {
                if (mine) keys::cancelCapture();
                else keys::beginCapture(a);
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if (!keys::note().empty()) ImGui::TextColored(ImVec4(0.95f, 0.75f, 0.3f, 1), "%s", keys::note().c_str());
    ImGui::BeginDisabled(keys::capturing());
    if (ImGui::Button("Reset to defaults")) keys::resetDefaults();
    ImGui::EndDisabled();
}

bool switchRow(const char* label, bool* value, const char* tooltip) {
    ImGui::PushID(label);
    if (stadium()) {
        // A row like a setting's, Off / On on its right.
        static const char* kOffOn[] = {"Off", "On"};
        Row r;
        rowBegin(r, label);
        rowControl(r);
        int v = *value ? 1 : 0;
        const bool flipped = cycler("##on", &v, kOffOn, 2, ImVec2(r.controlW, ImGui::GetFrameHeight()));
        if (flipped) *value = v != 0;
        if (rowEnd(r, ImGui::IsItemFocused()) && tooltip) explain(nullptr, label, tooltip);
        ImGui::PopID();
        if (flipped) Config::get().markDirty();
        return flipped;
    }
    resetButton(false, ""); // the reset column of the settings' rows (empty): the switches line up
    const bool flipped = toggle("switch", value);
    bool hovered = ImGui::IsItemHovered();
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
    hovered |= ImGui::IsItemHovered();
    if (tooltip && hovered) explain(nullptr, label, tooltip);
    ImGui::PopID();
    if (flipped) Config::get().markDirty();
    return flipped;
}

// A slider or list in a panel of switch rows: behind the same empty reset column, as wide as a setting's.
void rowIndent() {
    resetButton(false, "");
    ImGui::SetNextItemWidth(ImGui::CalcItemWidth() - ImGui::GetFrameHeight() - 4.0f);
}

// A short list in a panel of switch rows (not a setting of a look): Stadium's row with a cycler, else the list
// behind the reset column. Returns true when it changed.
bool choiceRow(const char* label, int* value, const char* const* items, int count, const char* tooltip) {
    ImGui::PushID(label);
    bool changed = false;
    if (stadium()) {
        Row r;
        rowBegin(r, label);
        rowControl(r);
        changed = cycler("##choice", value, items, count, ImVec2(r.controlW, ImGui::GetFrameHeight()));
        if (rowEnd(r, ImGui::IsItemFocused()) && tooltip) explain(nullptr, label, tooltip);
    } else {
        rowIndent();
        g_pickHovered = false;
        changed = pick(label, value, items, count);
        if ((ImGui::IsItemHovered() || g_pickHovered) && tooltip) explain(nullptr, label, tooltip);
    }
    ImGui::PopID();
    if (changed) Config::get().markDirty();
    return changed;
}

// A page drawn in a window of its own: the window's title bar names it already.
bool g_inWindow = false;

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

// The open map's shadows are from the other time of day (a look with or without a night sky picked
// during the map): one line, until the map is loaded again.
void mapLightLine() {
    const char* note = g_host && g_host->mapLightNote ? g_host->mapLightNote() : nullptr;
    if (!note) return;
    ImGui::PushStyleColor(ImGuiCol_Text, g_accent);
    ImGui::TextWrapped("%s", note);
    ImGui::PopStyleColor();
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

// --- Presets as a gallery --------------------------------------------------------

// What the menu shows about a preset: its look's GPU load and what kind of look it is,
// worked out from its values (works for your own presets too).
struct LookInfo {
    int cost = 2; // 1 light, 2 medium, 3 heavy
    bool night = false;
    bool weather = false;
    ImVec4 sky, sun; // the picture's stand-in when there is none
    std::string description; // your preset's own line ("" = none)
    DWORD read = 0;          // when it was worked out
};

LookInfo describeLook(const Settings& s) {
    LookInfo info;
    // Your own presets: the expensive effects, roughly by what they cost (light shafts and
    // the volumetrics most). The built-in presets have their measured load.
    float c = 0.0f;
    if (s.godRays > 0.0f) c += 3.0f;
    if (s.volumetricLight > 0.0f) c += 2.0f;
    if (s.volumetricClouds > 0.0f) c += 2.0f;
    if (s.globalIllumination > 0.0f) c += 1.5f;
    if (s.reflections > 0.0f) c += 1.5f;
    if (s.rain > 0.0f || s.snow > 0.0f) c += 1.5f;
    if (s.longShadows > 0.0f) c += 1.0f;
    if (s.depthOfField > 0.0f || s.motionBlur > 0.0f) c += 1.0f;
    if (s.quality >= 2) c += 1.0f;
    info.cost = c < 4.0f ? 1 : (c < 8.0f ? 2 : 3);
    info.night = (s.skyMode >= 2 && s.skyMode <= 5) || s.skyNight > 0.3f;
    info.weather = s.rain > 0.0f || s.snow > 0.0f || s.wetness > 0.5f;
    info.sky = ImVec4(s.skyColor[0] * 0.6f, s.skyColor[1] * 0.6f, s.skyColor[2] * 0.6f, 1.0f);
    info.sun = ImVec4(s.sunColor[0] * 0.45f, s.sunColor[1] * 0.45f, s.sunColor[2] * 0.45f, 1.0f);
    if (info.night) info.sky = ImVec4(0.05f, 0.06f, 0.14f, 1.0f);
    return info;
}

// The built-in presets: a line about each, and its GPU load as measured with the previewer
// (--bench, two race captures at 2560x1440 on a GTX 1080 Ti, 1.4.1: light < 5 ms, medium < 6.3 ms,
// heavy above; docs/performance.md).
struct BuiltInInfo {
    const char* name;
    const char* blurb;
    int cost;
};
const BuiltInInfo kBuiltIn[] = {
    {"Vibrant", "The default. Warm sun, rich colours, glowing borders, light shafts.", 2},
    {"Realistic", "The game's own colours and sky; only the light is new.", 2},
    {"Golden Hour", "Clear sky, low warm sun, long light shafts.", 3},
    {"Dreamy", "Soft pastel bloom, pink and teal.", 2},
    {"Neon", "Starry night, bright neon that lights up the whole track.", 2},
    {"Horizon", "A black hole and a ringed planet on Extreme, a starry night below.", 3},
    {"Aurora", "Northern lights over the track, green and teal.", 3},
    {"Competition", "Clarity first: shadows and depth, no haze or lens effects.", 1},
    {"Performance", "The Vibrant look for weaker GPUs: fewer samples, no shafts.", 1},
    {"Rainy", "Overcast, wet track, puddles and rain.", 3},
    {"Replay Cinema", "Film look with motion blur and depth of field, for replays.", 3},
    {"Storm", "Low clouds, pouring rain, deep puddles, lightning and thunder.", 3},
    {"Snowstorm", "A blizzard: driving snow and thick haze close around you.", 2},
    {"Horror", "Black night in thick fog. Your headlights and a little lamp light.", 2},
    {"Night", "A calm starry night to race in. Soft glow, no black hole.", 2},
};

const BuiltInInfo* builtInInfo(const std::string& name) {
    for (const BuiltInInfo& b : kBuiltIn) {
        if (name == b.name) return &b;
    }
    return nullptr;
}

const char* presetBlurb(const std::string& name, const std::string& description) {
    if (const BuiltInInfo* b = builtInInfo(name)) return b->blurb;
    return description.empty() ? "Right-click to add a description." : description.c_str();
}

// Looks of the presets, worked out once. Your presets are read from their files again every
// few seconds: they can be changed or dropped into the folder while the game runs.
std::map<std::string, LookInfo> g_looks;

const LookInfo& lookInfo(const std::string& name) {
    Config& config = Config::get();
    auto it = g_looks.find(name);
    const bool own = config.isUserPreset(name);
    if (it != g_looks.end() && (!own || GetTickCount() - it->second.read < 3000)) return it->second;
    Settings s = config.settings;
    config.presetSettings(name, s);
    LookInfo info = describeLook(s);
    if (const BuiltInInfo* b = builtInInfo(name)) info.cost = b->cost;
    info.description = config.presetDescription(name);
    info.read = GetTickCount();
    return g_looks[name] = info;
}

struct CardState {
    std::string hovered;   // the card under the pointer this frame
    std::string resting;   // ... and since when it has been there
    double restingSince = 0.0;
};
CardState g_cards;

// One preset as a card: its picture with the name on it, a line about it underneath.
// Returns true when clicked.
bool presetCard(const std::string& name, bool active, float width) {
    Config& config = Config::get();
    const LookInfo& info = lookInfo(name);
    ImGuiStyle& style = ImGui::GetStyle();
    const float imageH = width * 9.0f / 16.0f;
    const float pad = 8.0f * g_scale;
    const float textH = ImGui::GetFontSize() * 2.0f + pad * 2.0f;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const ImVec2 q(p.x + width, p.y + imageH + textH);
    ImGui::PushID(name.c_str());
    const bool clicked = ImGui::InvisibleButton("card", ImVec2(width, imageH + textH));
    const bool hovered = ImGui::IsItemHovered();
    const float rounding = cardRounding();
    ImDrawList* draw = ImGui::GetWindowDrawList();

    draw->AddRectFilled(p, q, cardGround(hovered), rounding);
    const ImVec2 imageEnd(q.x, p.y + imageH);
    if (const ImTextureID texture = picture(name)) {
        draw->AddImageRounded(texture, p, imageEnd, ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, rounding,
                              ImDrawFlags_RoundCornersTop);
    } else {
        // No picture (your preset before its first one): its sky over its sun light.
        draw->AddRectFilledMultiColor(ImVec2(p.x, p.y + rounding), imageEnd, colour(info.sky, 1.0f), colour(info.sky, 1.0f),
                                      colour(info.sun, 1.0f), colour(info.sun, 1.0f));
        draw->AddRectFilled(p, ImVec2(q.x, p.y + rounding + 1.0f), colour(info.sky, 1.0f), rounding, ImDrawFlags_RoundCornersTop);
        const char* none = "No picture yet";
        const ImVec2 size = ImGui::CalcTextSize(none);
        draw->AddText(ImVec2(p.x + (width - size.x) * 0.5f, p.y + (imageH - size.y) * 0.5f), IM_COL32(255, 255, 255, 110), none);
    }
    // The name on a dark fade at the bottom of the picture.
    const float fade = imageH * 0.45f;
    draw->AddRectFilledMultiColor(ImVec2(p.x, imageEnd.y - fade), imageEnd, IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 190),
                                  IM_COL32(0, 0, 0, 190));
    ImGui::PushFont(g_fontTitle);
    draw->AddText(ImVec2(p.x + pad, imageEnd.y - ImGui::GetFontSize() - pad * 0.7f), IM_COL32_WHITE, name.c_str());
    ImGui::PopFont();

    // GPU load: three dots in the top right corner.
    const float dot = 3.2f * g_scale, gap = 9.0f * g_scale;
    const ImVec2 badge(q.x - pad - gap * 3.0f - 4.0f * g_scale, p.y + pad);
    draw->AddRectFilled(badge, ImVec2(q.x - pad, badge.y + gap + 6.0f * g_scale), IM_COL32(0, 0, 0, 150), gap);
    for (int i = 0; i < 3; i++) {
        const ImVec2 c(badge.x + 2.0f * g_scale + gap * (i + 0.5f) + 2.0f * g_scale, badge.y + (gap + 6.0f * g_scale) * 0.5f);
        draw->AddCircleFilled(c, dot, i < info.cost ? colour(g_accent, 1.0f) : IM_COL32(255, 255, 255, 85));
    }

    if (hovered) g_cards.hovered = name;
    // Resting on a card for a moment shows it in the game (passing over doesn't flicker).
    if (hovered && !active && config.hoverPreview && g_cards.resting == name && ImGui::GetTime() - g_cards.restingSince > 0.3) {
        config.previewPreset = name;
    }

    // Active, or shown in the game right now.
    const bool live = config.previewPreset == name;
    if (active || live) {
        const char* tag = active ? "ACTIVE" : "PREVIEW";
        const ImVec2 size = ImGui::CalcTextSize(tag);
        const ImVec2 a(p.x + pad, p.y + pad), b(a.x + size.x + 12.0f * g_scale, a.y + size.y + 4.0f * g_scale);
        cardTag(draw, a, b, active ? colour(themed() ? g_theme.accentDeep : g_accent, 1.0f) : IM_COL32(60, 170, 255, 230), tag);
    }

    // Two lines about it.
    const ImVec4 clip(p.x + pad, imageEnd.y + pad, q.x - pad, q.y - pad * 0.5f);
    draw->AddText(nullptr, 0.0f, ImVec2(clip.x, clip.y), ImGui::GetColorU32(ImGuiCol_TextDisabled), presetBlurb(name, info.description), nullptr,
                  width - pad * 2.0f, &clip);

    if (active) {
        draw->AddRect(p, q, colour(g_accent, 1.0f), rounding, 0, 2.0f * g_scale);
    } else if (hovered) {
        draw->AddRect(p, q, IM_COL32(255, 255, 255, 90), rounding, 0, 1.5f * g_scale);
    }
    (void)style;

    // Right click: which maps it is for, and your preset's line and picture.
    bool editDescription = false, askDelete = false;
    if (ImGui::BeginPopupContextItem("card")) {
        static const char* const kMoods[] = {"Use on day maps", "Use on sunset maps", "Use on night maps"};
        for (int m = 0; m < static_cast<int>(Mood::Count); m++) {
            if (ImGui::MenuItem(kMoods[m], nullptr, config.moodPreset[m] == name)) {
                config.moodPreset[m] = name;
                config.autoMood = true;
                if (static_cast<int>(config.mood) == m) config.selectPreset(name);
                config.resumeMoodPresets();
                config.markDirty();
            }
        }
        if (config.isUserPreset(name)) {
            ImGui::Separator();
            if (ImGui::MenuItem("Edit description")) editDescription = true;
            if (ImGui::MenuItem("Update picture", nullptr, false, active)) config.requestPicture(name);
            if (!active && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Apply the preset first to update its picture.");
            if (ImGui::MenuItem("Delete")) askDelete = true;
        }
        ImGui::EndPopup();
    }
    if (askDelete) ImGui::OpenPopup("Delete preset?");
    if (confirm("Delete preset?", ("Delete \"" + name + "\"? This can't be undone.").c_str(), "Delete")) config.deleteUserPreset(name);
    // Opened after the context menu closed (a popup opened from inside it would close with it).
    static char s_description[160] = "";
    if (editDescription) {
        snprintf(s_description, sizeof(s_description), "%s", info.description.c_str());
        ImGui::OpenPopup("describe");
    }
    if (ImGui::BeginPopup("describe")) {
        ImGui::Text("Description of %s", name.c_str());
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(360.0f * g_scale);
        const bool enter = ImGui::InputTextWithHint("##description", "Description", s_description, 141,
                                                    ImGuiInputTextFlags_EnterReturnsTrue);
        if (ImGui::Button("Save") || enter) {
            config.setPresetDescription(name, s_description);
            g_looks.erase(name);
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::PopID();
    return clicked;
}

// "Save the current look as a preset": the name, then saved (the picture follows).
void savePresetPopup(Config& config) {
    static char name[48] = "";
    static char description[160] = "";
    if (ImGui::BeginPopup("save preset")) {
        ImGui::TextUnformatted("Save preset");
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(360.0f * g_scale);
        bool enter = ImGui::InputTextWithHint("##name", "name", name, sizeof(name), ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SetNextItemWidth(360.0f * g_scale);
        enter |= ImGui::InputTextWithHint("##description", "Description (optional)", description, 141, ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::TextDisabled("The current game view becomes its picture.");
        if ((ImGui::Button("Save") || enter) && config.saveUserPreset(name, description)) {
            g_looks.erase(name);
            name[0] = '\0';
            description[0] = '\0';
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

// The "+" card at the end of your presets.
void addCard(float width) {
    const float pad = 8.0f * g_scale;
    const float h = width * 9.0f / 16.0f + ImGui::GetFontSize() * 2.0f + pad * 2.0f;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    if (ImGui::InvisibleButton("add", ImVec2(width, h))) ImGui::OpenPopup("save preset");
    const bool hovered = ImGui::IsItemHovered();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImU32 line = hovered ? colour(g_accent, 1.0f) : IM_COL32(255, 255, 255, 70);
    draw->AddRect(p, ImVec2(p.x + width, p.y + h), line, cardRounding(), 0, 1.5f * g_scale);
    const ImVec2 c(p.x + width * 0.5f, p.y + h * 0.42f);
    const float arm = 14.0f * g_scale;
    draw->AddLine(ImVec2(c.x - arm, c.y), ImVec2(c.x + arm, c.y), line, 3.0f * g_scale);
    draw->AddLine(ImVec2(c.x, c.y - arm), ImVec2(c.x, c.y + arm), line, 3.0f * g_scale);
    const char* label = "New preset";
    const ImVec2 size = ImGui::CalcTextSize(label);
    draw->AddText(ImVec2(c.x - size.x * 0.5f, c.y + arm + 10.0f * g_scale), line, label);
}

// Cards in rows that fill the page.
template <typename Draw>
void cardGrid(int count, Draw drawCard) {
    const float spacing = 12.0f * g_scale;
    const float avail = roomWidth();
    const int columns = std::max(1, static_cast<int>((avail + spacing) / (215.0f * g_scale + spacing)));
    const float width = std::floor((avail - spacing * (columns - 1)) / columns);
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

void drawShaders(Config& config) {
    // Presets put into the folder (or deleted there) show up while the menu is open.
    static DWORD s_scanned = 0;
    if (GetTickCount() - s_scanned > 2000) {
        s_scanned = GetTickCount();
        config.rescanUserPresets();
    }
    pageTitle("Shaders", "Hover to preview, click to apply, right-click for more.");
    static int s_filter = kAll;
    static const char* const kFilters[] = {"All", "Day", "Night", "Weather", "Lightweight"};
    for (int f = 0; f < kFilterCount; f++) {
        if (f) ImGui::SameLine();
        if (chip(kFilters[f], s_filter == f)) s_filter = f;
    }
    ImGui::SameLine(ImGui::GetContentRegionMax().x - ImGui::GetFrameHeight() * 1.8f - ImGui::CalcTextSize("Live preview").x - 12.0f * g_scale);
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("Live preview");
    ImGui::SameLine();
    if (toggle("live", &config.hoverPreview)) config.markDirty();
    // Intensity (2.0): how strong the built-in presets are; Extreme adds the space skies.
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("Intensity");
    if (ImGui::IsItemHovered()) showTip(tooltipFor("Intensity"));
    for (int i = 0; i < static_cast<int>(Intensity::Count); i++) {
        ImGui::SameLine();
        const Intensity level = static_cast<Intensity>(i);
        if (chip(intensityName(level), config.intensity == level)) config.setIntensity(level);
        if (ImGui::IsItemHovered()) showTip(tooltipFor(intensityName(level)));
    }
    ImGui::Spacing();
    mapLightLine();

    // Your changes on top of a preset: offer to keep them.
    if (config.preset == kCustomPreset) {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(g_accent.x, g_accent.y, g_accent.z, 0.12f));
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, cardRounding());
        ImGui::BeginChild("custom", ImVec2(0.0f, ImGui::GetFrameHeight() + 16.0f * g_scale), ImGuiChildFlags_AlwaysUseWindowPadding);
        ImGui::AlignTextToFramePadding();
        ImGui::Text("Unsaved changes to %s.", config.basePreset().c_str());
        if (config.isUserPreset(config.basePreset())) {
            ImGui::SameLine();
            if (ImGui::Button("Save changes")) config.saveUserPreset(config.basePreset());
        }
        ImGui::SameLine();
        if (ImGui::Button("Save as preset")) ImGui::OpenPopup("save preset");
        savePresetPopup(config);
        ImGui::SameLine();
        if (ImGui::Button("Discard")) ImGui::OpenPopup("Discard changes?");
        if (confirm("Discard changes?", ("Discard all changes to " + config.basePreset() + "?").c_str(), "Discard")) {
            config.revertToBase(); // not a pick: the presets per map type stay
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
        ImGui::Spacing();
    }

    std::vector<std::string> builtIn;
    for (int i = 0; i < static_cast<int>(Preset::Custom); i++) {
        const std::string name = presetName(static_cast<Preset>(i));
        if (passes(s_filter, lookInfo(name))) builtIn.push_back(name);
    }
    const std::string current = config.mapLookActive() ? std::string() : config.preset;
    cardGrid(static_cast<int>(builtIn.size()), [&](int i, float width) {
        if (presetCard(builtIn[i], builtIn[i] == current, width)) config.selectPreset(builtIn[i]);
    });
    if (builtIn.empty()) ImGui::TextDisabled("No presets match this filter.");

    ImGui::Spacing();
    ImGui::PushStyleColor(ImGuiCol_Text, g_accent);
    ImGui::SeparatorText("Your presets");
    ImGui::PopStyleColor();
    std::vector<std::string> own;
    for (const std::string& name : config.userPresets()) {
        if (passes(s_filter, lookInfo(name))) own.push_back(name);
    }
    cardGrid(static_cast<int>(own.size()) + 1, [&](int i, float width) {
        if (i == static_cast<int>(own.size())) {
            addCard(width);
        } else if (presetCard(own[i], own[i] == current, width)) {
            config.selectPreset(own[i]);
        }
    });
    savePresetPopup(config);
    // Sharing: a preset is its .ini (and .jpg) in this folder; dropped-in ones appear by themselves.
    if (ImGui::Button("Open presets folder")) {
        CreateDirectoryW(config.presetDir().c_str(), nullptr);
        ShellExecuteW(nullptr, L"open", config.presetDir().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Opens Explorer. In fullscreen the game may minimise.");
    ImGui::SameLine();
    ImGui::TextDisabled("Each preset is a .ini file plus a .jpg picture. Copy both to share it.");

    // Sharing as text: one line to paste into a chat (the same code reads in both games).
    static std::string s_shareStatus;
    static bool s_shareOk = true;
    if (ImGui::Button("Copy share code")) {
        s_shareOk = copyTextToClipboard(config.shareCode());
        s_shareStatus = s_shareOk ? "Share code copied." : "The clipboard is busy. Try again.";
    }
    if (ImGui::IsItemHovered()) showTip(tooltipFor("ShareCopy"));
    ImGui::SameLine();
    if (ImGui::Button("Paste share code")) {
        std::string text;
        s_shareOk = textFromClipboard(text, s_shareStatus) && config.applyShareCode(text, s_shareStatus);
    }
    if (ImGui::IsItemHovered()) showTip(tooltipFor("SharePaste"));
    if (!s_shareStatus.empty()) {
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Text, s_shareOk ? ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled) : ImVec4(1.0f, 0.5f, 0.4f, 1.0f));
        ImGui::TextUnformatted(s_shareStatus.c_str());
        ImGui::PopStyleColor();
    }
}

// --- Panels: settings side by side ---------------------------------------------------

// A group of settings in a rounded box with its title in the group's colour. Returns
// whether the look changed. `rows` = about how many settings it shows (for the layout).
struct PanelDef {
    std::string title;
    float rows;
    std::function<bool()> body;
    bool foldable = false; // the title opens and closes it (closed at first)
    bool marked = false;   // something in it differs from the preset (a dot on the title)
};

// Which foldable panels are open (by title), for this game session.
std::map<std::string, bool> g_panelOpen;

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
    ImGui::PopID();
    ImGui::Dummy(ImVec2(0.0f, 0.0f));
    return open && def.body();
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
    const float h = g_fontTitle->FontSize * 0.8f;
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

// A panel of settings by key, with the menu's own labels; only what the current choices use.
using Entries = std::vector<std::pair<const char*, const char*>>;

PanelDef settingsPanel(const char* title, Settings& s, const Entries& entries) {
    float rows = 0.0f;
    for (const auto& e : entries) {
        const Field* f = findField(e.first);
        // Only what this game can do (ManiaPlanet has no long shadows, FXAA, water ...): the
        // panel's height had room for rows that were never drawn.
        if (f && supported(*f) && isRelevant(*f, s)) rows += 1.0f;
    }
    return {title, rows, [&s, entries] {
                bool l = false;
                for (const auto& e : entries) l |= drawKey(s, e.first, e.second);
                return l;
            }};
}

// --- The other pages ---------------------------------------------------------------

// On top of every preset (not part of one): a colour look from Resolve, Lightroom, ...
PanelDef lutPanel(Config& config) {
    return {"Colour look (LUT)", 3.0f, [&config] {
                          static const char* kLookTip = "3D .cube files in the LUT folder, applied after the preset's own colours.";
                          // A long list that grows with the folder: a dropdown in every look (Stadium: in a row).
                          auto lookList = [&config](const char* id) {
                              if (ImGui::BeginCombo(id, config.lutFile.empty() ? "None" : config.lutFile.c_str())) {
                                  if (ImGui::Selectable("None", config.lutFile.empty())) {
                                      config.lutFile.clear();
                                      config.markDirty();
                                  }
                                  for (const std::string& name : lut::list()) {
                                      if (ImGui::Selectable(name.c_str(), name == config.lutFile)) {
                                          config.lutFile = name;
                                          config.markDirty();
                                      }
                                  }
                                  ImGui::EndCombo();
                              }
                          };
                          if (stadium()) {
                              Row r;
                              rowBegin(r, "Look");
                              rowControl(r);
                              ImGui::SetNextItemWidth(r.controlW);
                              lookList("##look");
                              if (rowEnd(r, ImGui::IsItemFocused())) explain(nullptr, "Colour look", kLookTip);
                              if (!config.lutFile.empty()) {
                                  rowBegin(r, "Amount");
                                  rowControl(r);
                                  if (themeSlider("##amount", &config.lutAmount, false, 0.0f, 1.0f, "%.2f", r.controlW)) config.markDirty();
                                  if (rowEnd(r, ImGui::IsItemFocused() || ImGui::IsItemActive())) explain(nullptr, "Look amount", "How much of the colour look is applied.");
                              }
                          } else {
                              ImGui::SetNextItemWidth(ImGui::CalcItemWidth());
                              lookList("Look");
                              if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", kLookTip);
                              if (!config.lutFile.empty()) {
                                  ImGui::SetNextItemWidth(ImGui::CalcItemWidth());
                                  if (ImGui::SliderFloat("Amount", &config.lutAmount, 0.0f, 1.0f, "%.2f")) config.markDirty();
                              }
                          }
                          if (ImGui::Button("Open LUT folder")) {
                              CreateDirectoryW(lut::folder().c_str(), nullptr);
                              ShellExecuteW(nullptr, L"open", lut::folder().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                          }
                          return false;
                      }};
}

// What a player wants to change; every setting is in Studio.
bool drawCustomize(Config& config, Settings& s) {
    pageTitle("Customize", "The settings most players want. Every setting is in Studio.");
    std::vector<PanelDef> panels;
    // In the order of Studio's groups, so the two pages read alike.
    panels.push_back(settingsPanel("Light and shadows", s,
                                   {{"ShadowStrength", "Shadows"},
                                    {"LongShadows", "Long shadows"},
                                    {"AOStrength", "Ambient occlusion"},
                                    {"NeonLight", "Neon light spill"},
                                    {"CarHeadlights", "Car headlights"},
                                    {"GodRays", "Light shafts"}}));
    panels.push_back(settingsPanel("Sky", s,
                                   {{"SkyMode", "Sky"},
                                    {"SkyRotation", "Turn the sky"},
                                    {"StarAmount", "Stars"},
                                    {"AuroraSpeed", "Aurora movement"},
                                    {"PlanetType", "Planet"},
                                    {"PlanetSize", "Planet size"},
                                    {"PlanetView", "Planet view"},
                                    {"PlanetAzimuth", "Planet direction"},
                                    {"PlanetElevation", "Planet height"},
                                    {"SkyEffectSize", "Black hole size"},
                                    {"BlackHoleAzimuth", "Black hole direction"},
                                    {"BlackHoleElevation", "Black hole height"},
                                    {"VolumetricClouds", "Clouds"}}));
    panels.push_back(settingsPanel("Bloom and lens", s,
                                   {{"Bloom", "Glow"},
                                    {"BloomRadius", "Glow radius"},
                                    {"HighlightBoost", "Light intensity"},
                                    {"BorderGlow", "Neon borders"},
                                    {"Floodlights", "Floodlights"},
                                    {"LensFlare", "Lens flare"},
                                    {"ChromaticAberration", "Colour fringes"},
                                    {"Vignette", "Vignette"},
                                    {"FilmGrain", "Film grain"}}));
    panels.push_back(settingsPanel("Colour", s,
                                   {{"Exposure", "Brightness"},
                                    {"Contrast", "Contrast"},
                                    {"Saturation", "Saturation"}}));
    panels.push_back(settingsPanel("Weather", s,
                                   {{"Rain", "Rain"},
                                    {"Snow", "Snow"},
                                    {"SnowCover", "Snow on the ground"},
                                    {"Wetness", "Wet roads"},
                                    {"Lightning", "Lightning"},
                                    {"WeatherShelter", "Dry under roofs"},
                                    {"LensDrops", "Drops on the lens"},
                                    {"Spray", "Car spray"},
                                    {"WeatherSound", "Weather volume"},
                                    {"WaterSurfaces", "Water"},
                                    {"WaterClarity", "Water clarity"},
                                    {"WaterSplash", "Water splash"},
                                    {"Reflections", "Reflections"},
                                    {"ReflectionBlur", "Reflection blur"}}));
    panels.push_back(settingsPanel("Neon trail", s,
                                   {{"NeonTrail", "Neon trail"},
                                    {"TrailColor", "Colour"},
                                    {"TrailWidth", "Width (m)"},
                                    {"TrailTyres", "Tyre lines"},
                                    {"TrailDuration", "Trail fade (s)"},
                                    {"TrailKeepRuns", "Earlier runs"}}));
    panels.push_back(settingsPanel("Cinematic", s,
                                   {{"MotionBlur", "Motion blur"},
                                    {"DepthOfField", "Depth of field"},
                                    {"DofAutofocus", "Focus on"},
                                    {"CinematicOnlyInReplays", nullptr}}));
    panels.push_back(settingsPanel("Image quality", s,
                                   {{"AntiAliasing", "Anti-aliasing"},
                                    {"MSAASamples", "Anti-aliasing quality"},
                                    {"TextureFiltering", "Texture filtering"},
                                    {"RoadSheenFix", "Road sheen fix"},
                                    {"Sharpen", "Sharpening"},
                                    {"Quality", "Effect quality"},
                                    {"AutoQuality", "Auto quality"}}));
    // A panel with nothing this game can do (or nothing the current choices use) is left out.
    panels.erase(std::remove_if(panels.begin(), panels.end(), [](const PanelDef& p) { return p.rows <= 0.0f; }), panels.end());
    for (PanelDef& p : panels) p.foldable = true; // closed at first, the title opens them
    const bool look = panelColumns(panels, 330.0f);
    if (config.preset == kCustomPreset) {
        if (ImGui::Button("Save as preset")) ImGui::OpenPopup("save preset");
        savePresetPopup(config);
        ImGui::SameLine();
        if (ImGui::Button("Discard changes")) ImGui::OpenPopup("Discard changes?");
        if (confirm("Discard changes?", ("Discard all changes to " + config.basePreset() + "?").c_str(), "Discard")) {
            config.revertToBase(); // not a pick: the presets per map type stay
        }
    }
    return look;
}

// Everything: every setting, your own presets, debug views, shader reload.
bool drawStudio(Config& config, Settings& s) {
    pageTitle("Studio", "All settings of the current preset.");
    // What you are working on.
    const std::string& base = config.basePreset();
    const bool changed = config.preset == kCustomPreset;
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("Preset:");
    ImGui::SameLine();
    ImGui::TextColored(g_accent, "%s", config.mapLookActive() ? "Author's Shader" : base.c_str());
    if (changed) {
        ImGui::SameLine();
        ImGui::TextDisabled("(unsaved changes)");
    }
    if (config.isUserPreset(base) && !config.mapLookActive()) {
        ImGui::SameLine();
        ImGui::BeginDisabled(!changed);
        if (ImGui::Button("Save changes")) config.saveUserPreset(base);
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            ImGui::SetTooltip(changed ? "Overwrites \"%s\". Picture and description are kept." : "No changes to \"%s\" yet.", base.c_str());
        }
    }
    if (ImGui::Button(config.isUserPreset(base) ? "Save as new preset" : "Save as preset")) ImGui::OpenPopup("save preset");
    savePresetPopup(config);
    sameLineIfRoom("Reset preset");
    if (ImGui::Button("Reset preset")) ImGui::OpenPopup("Reset preset?");
    if (confirm("Reset preset?", ("Reset all settings to " + config.basePreset() + "?").c_str(), "Reset")) {
        // Back to the preset your changes started from (a map's look: its own look again; `s` is
        // config.settings). Not a pick: the presets per map type stay as they are.
        config.revertToBase();
    }
    if (g_host->reloadShaders) {
        const std::string reload = "Reload shaders (" + keyText(keys::Action::Reload) + ")";
        sameLineIfRoom(reload.c_str());
        if (ImGui::Button(reload.c_str())) g_reloadRequested = true;
    }
    ImGui::SameLine();
    if (ImGui::GetContentRegionAvail().x < 260.0f * g_scale) ImGui::NewLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Debug view");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(170.0f * g_scale);
    if (g_host->debugViews.empty()) {
        ImGui::Combo("##debug", &s.debugView, kDebugViews, IM_ARRAYSIZE(kDebugViews));
    } else {
        // The game's own list: (value, name) pairs.
        const char* current = "Final image";
        for (const auto& v : g_host->debugViews)
            if (v.first == s.debugView) current = v.second;
        if (ImGui::BeginCombo("##debug", current)) {
            for (const auto& v : g_host->debugViews)
                if (ImGui::Selectable(v.second, v.first == s.debugView)) s.debugView = v.first;
            ImGui::EndCombo();
        }
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Debug view");
    // The search box: on the same line when there is room, else on its own.
    static char query[48] = "";
    ImGui::SameLine();
    if (ImGui::GetContentRegionAvail().x < 220.0f * g_scale) ImGui::NewLine();
    // With text in it, a clear button at its end; the box keeps the keyboard after a click on it.
    static bool s_refocus = false;
    const float clearWidth = ImGui::GetFrameHeight();
    ImGui::SetNextItemWidth(query[0] ? -(clearWidth + ImGui::GetStyle().ItemInnerSpacing.x) : -1.0f);
    if (s_refocus) {
        ImGui::SetKeyboardFocusHere();
        s_refocus = false;
    }
    ImGui::InputTextWithHint("##search", "Search settings", query, sizeof(query));
    if (query[0]) {
        ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
        if (ImGui::Button("x##clearsearch", ImVec2(clearWidth, 0.0f))) {
            query[0] = 0;
            s_refocus = true;
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Clear");
    }
    // For working on the shaders, not for players: only while a debug view is on, and only
    // where the game reports the sun (TrackMania 2 doesn't pass it to the menu).
    if (s.debugView != 0 && g_host->sunKnown) {
        ImGui::TextDisabled("Sun: from game (%.2f %.2f %.2f)", g_host->sunDirection[0], g_host->sunDirection[1], g_host->sunDirection[2]);
    }
    ImGui::Spacing();

    // One panel per category. Searching shows the matches of every category; a match that
    // does nothing with the current choices is greyed out.
    std::vector<PanelDef> panels;
    const bool searching = query[0] != 0;
    for (const Field& f : fields()) {
        if (legacyAntiAliasingField(f)) continue; // TAA, FXAA and the rest follow the one choice
        const bool match = !searching || containsNoCase(f.label, query) || containsNoCase(f.key, query) || containsNoCase(f.category, query);
        // A hidden setting found by the search would open an empty panel (so would one this game
        // can't do: "FSR" in TrackMania 2).
        if (!match || !supported(f) || (!searching && !isRelevant(f, s))) continue;
        if (panels.empty() || panels.back().title != f.category) {
            const char* category = f.category;
            // Changed settings in this group (a dot on its title).
            bool marked = false;
            for (const Field& g : fields()) {
                if (!strcmp(g.category, category) && !isMachineSetting(g) && !hiddenFromMenu(g) && differsFromBase(g, s, config.baseline())) marked = true;
            }
            panels.push_back({category, 0.0f, [&s, category, searching] {
                                  bool l = false;
                                  for (const Field& g : fields()) {
                                      if (strcmp(g.category, category) != 0 || hiddenFromMenu(g)) continue;
                                      const bool hit = !searching || containsNoCase(g.label, query) || containsNoCase(g.key, query) ||
                                                       containsNoCase(g.category, query);
                                      const bool relevant = isRelevant(g, s);
                                      if (!hit || (!searching && !relevant)) continue;
                                      ImGui::BeginDisabled(!relevant);
                                      l |= drawField(g, s);
                                      ImGui::EndDisabled();
                                      if (!relevant && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                                          ImGui::SetTooltip("%s", !strcmp(g.key, "FsrSharpness")
                                                                      ? "FSR runs only with Render scale (FSR) below 1.00: set that first"
                                                                  : !strcmp(g.key, "Sharpen")
                                                                      ? "Render scale (FSR) is below 1.00: FSR sharpening sharpens instead"
                                                                      : "No effect with the current settings");
                                      }
                                  }
                                  return l;
                              },
                              !searching, marked});
        }
        panels.back().rows += 1.0f;
    }
    // Searching opens the groups with matches; else they open and close on their titles.
    if (!searching && !panels.empty()) {
        bool anyOpen = false;
        for (const PanelDef& d : panels) anyOpen |= panelOpen(d);
        if (ImGui::Button(anyOpen ? "Collapse all" : "Expand all")) {
            for (const PanelDef& d : panels) g_panelOpen[d.title] = !anyOpen;
        }
        ImGui::Spacing();
    }
    if (!searching || containsNoCase("Colour look LUT", query)) {
        panels.insert(panels.begin(), lutPanel(config));
        panels.front().foldable = !searching;
    }
    if (panels.empty()) ImGui::TextDisabled("Nothing found.");
    return panelColumns(panels, 360.0f);
}

// Which look on which map: a preset per map mood, and the looks map authors ship.
void drawMaps(Config& config, const std::vector<std::string>& names) {
    pageTitle("Maps", "A preset for day, sunset and night maps. The type is detected from the map's lighting.");
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Preset per map type");
    ImGui::SameLine();
    if (toggle("mood", &config.autoMood)) {
        if (config.autoMood) config.resumeMoodPresets();
        config.markDirty();
    }
    ImGui::SameLine();
    ImGui::TextDisabled("this map: %s", moodName(config.mood));
    mapLightLine();
    if (config.autoMood && config.manualPick) {
        ImGui::TextWrapped("%s stays on this map. The next map gets its map type preset.", config.preset.c_str());
        if (ImGui::Button("Use map type presets")) config.resumeMoodPresets();
    }
    ImGui::Spacing();

    // The three moods as big cards side by side (one under the other when narrow).
    ImGui::BeginDisabled(!config.autoMood);
    static const char* const kLabels[] = {"Day maps", "Sunset maps", "Night maps"};
    const float spacing = 12.0f * g_scale;
    const int columns = roomWidth() >= 3.0f * 230.0f * g_scale ? 3 : 1;
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(spacing * 0.5f, spacing * 0.5f));
    if (ImGui::BeginTable("moods", columns, ImGuiTableFlags_SizingStretchSame)) {
        for (int m = 0; m < static_cast<int>(Mood::Count); m++) {
            ImGui::TableNextColumn();
            std::string& mp = config.moodPreset[m];
            ImGui::PushID(m);
            const float w = std::min(ImGui::GetContentRegionAvail().x, 420.0f * g_scale), h = w * 9.0f / 16.0f;
            const ImVec2 p = ImGui::GetCursorScreenPos();
            ImGui::Dummy(ImVec2(w, h));
            ImDrawList* draw = ImGui::GetWindowDrawList();
            if (const ImTextureID texture = mp.empty() ? ImTextureID{} : picture(mp)) {
                draw->AddImageRounded(texture, p, ImVec2(p.x + w, p.y + h), ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, cardRounding());
            } else {
                draw->AddRectFilled(p, ImVec2(p.x + w, p.y + h), cardGround(false), cardRounding());
                const char* keep = "keeps the current look";
                const ImVec2 size = ImGui::CalcTextSize(keep);
                draw->AddText(ImVec2(p.x + (w - size.x) * 0.5f, p.y + (h - size.y) * 0.5f), IM_COL32(255, 255, 255, 110), keep);
            }
            draw->AddRectFilledMultiColor(ImVec2(p.x, p.y + h * 0.6f), ImVec2(p.x + w, p.y + h), IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 0),
                                          IM_COL32(0, 0, 0, 190), IM_COL32(0, 0, 0, 190));
            draw->AddText(g_fontTitle, g_fontTitle->FontSize, ImVec2(p.x + 10.0f * g_scale, p.y + h - g_fontTitle->FontSize - 8.0f * g_scale), IM_COL32_WHITE,
                          kLabels[m]);
            if (static_cast<int>(config.mood) == m) {
                draw->AddRect(p, ImVec2(p.x + w, p.y + h), colour(g_accent, 1.0f), cardRounding(), 0, 2.0f * g_scale);
                const char* tag = "THIS MAP";
                const ImVec2 size = ImGui::CalcTextSize(tag);
                const ImVec2 a(p.x + 8.0f * g_scale, p.y + 8.0f * g_scale), b(a.x + size.x + 12.0f * g_scale, a.y + size.y + 4.0f * g_scale);
                draw->AddRectFilled(a, b, colour(g_accent, 1.0f), (b.y - a.y) * 0.5f);
                draw->AddText(ImVec2(a.x + 6.0f * g_scale, a.y + 2.0f * g_scale), IM_COL32(15, 12, 8, 255), tag);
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
                        if (static_cast<int>(config.mood) == m) config.selectPreset(name);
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

    // Author's Shader: a look stored in a map (its comments), for everyone with the mod.
    std::vector<PanelDef> panels;
    panels.push_back({"Author's Shader", 4.0f, [&config] {
                          ImGui::TextWrapped("A preset stored inside a map. Players with the mod see the map with it.");
                          bool mapLooks = config.useMapLooks;
                          ImGui::AlignTextToFramePadding();
                          ImGui::TextUnformatted("Author's Shaders");
                          ImGui::SameLine();
                          if (toggle("maplooks", &mapLooks)) config.setUseMapLooks(mapLooks);
                          if (config.mapLookActive()) {
                              ImGui::SameLine();
                              ImGui::TextColored(sectionColour("Author's Shader"), "active on this map");
                          }
                          static std::string result;
                          if (ImGui::Button("Set as Author's Shader")) {
                              std::string comments;
                              const bool ok = g_host->mapComments && g_host->setMapComments && g_host->mapComments(comments) &&
                                              g_host->setMapComments(Config::withMapTag(comments, config.mapTag()));
                              result = ok ? "Set. Save the map to keep it." : "No map open in the editor.";
                          }
                          if (ImGui::IsItemHovered()) ImGui::SetTooltip("Stores the current preset in the map open in the editor.");
                          ImGui::SameLine();
                          if (ImGui::Button("Copy code")) {
                              ImGui::SetClipboardText(config.mapTag().c_str());
                              result = "Copied.";
                          }
                          if (!result.empty()) ImGui::TextDisabled("%s", result.c_str());
                          return false;
                      }});
    panelColumns(panels, 360.0f);
}

bool drawPerformancePage(Settings& s) {
    pageTitle("Performance", "Frame rate target and the cost of each effect on your GPU.");
    std::vector<PanelDef> panels;
    panels.push_back({"Performance", 6.0f, [&s] {
                          bool l = drawKey(s, "AutoQuality");
                          l |= drawKey(s, "TargetFPS");
                          l |= drawKey(s, "Quality");
                          if (!modules::hosted()) { // TMVS 2.0 as Horizon modules: on the Upscaling module's page
                              l |= drawKey(s, "RenderScale");
                              l |= drawKey(s, "FsrSharpness");
                          }
                          if (s.autoQuality && g_host->autoQualityReduced) {
                              if (const char* reduced = g_host->autoQualityReduced()) {
                                  ImGui::TextWrapped("Turned off by auto quality: %s", reduced);
                              } else {
                                  ImGui::TextDisabled("All effects on.");
                              }
                          }
                          return l;
                      }});
    panels.push_back({"Cost per effect", 14.0f, [] {
                          drawPerformance();
                          return false;
                      }});
    return panelColumns(panels, 420.0f);
}

// --- Resource packs -----------------------------------------------------------------

// One pack as a card, like a preset's: its picture (the mod's load screen) with its name on it,
// a line about it underneath. Returns true when clicked. With `action` a small button sits on the
// picture's corner (a click on it sets `*actionClicked`, not the card's).
bool packCard(const std::string& title, const std::string& line, ImTextureID texture, int texW, int texH, const char* stand, bool active,
              bool usable, float width, const char* action = nullptr, bool* actionClicked = nullptr) {
    const float imageH = width * 9.0f / 16.0f;
    const float pad = 8.0f * g_scale;
    const float textH = ImGui::GetFontSize() * 2.0f + pad * 2.0f;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const ImVec2 q(p.x + width, p.y + imageH + textH);
    bool clicked = ImGui::InvisibleButton("card", ImVec2(width, imageH + textH));
    const bool hovered = ImGui::IsItemHovered();
    const float rounding = cardRounding();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(p, q, cardGround(hovered), rounding);
    const ImVec2 imageEnd(q.x, p.y + imageH);
    if (texture && texW > 0 && texH > 0) {
        // A load screen is stretched over the screen by the game (most are square): so here too.
        // Only pictures wider than 16:9 or taller than square are cropped around the middle.
        const float aspect = static_cast<float>(texW) / static_cast<float>(texH), wide = 16.0f / 9.0f;
        ImVec2 uv0(0.0f, 0.0f), uv1(1.0f, 1.0f);
        if (aspect > wide) {
            uv0.x = (1.0f - wide / aspect) * 0.5f;
            uv1.x = 1.0f - uv0.x;
        } else if (aspect < 1.0f) {
            uv0.y = (1.0f - aspect) * 0.5f;
            uv1.y = 1.0f - uv0.y;
        }
        draw->AddImageRounded(texture, p, imageEnd, uv0, uv1, usable ? IM_COL32_WHITE : IM_COL32(255, 255, 255, 90), rounding,
                              ImDrawFlags_RoundCornersTop);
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
    ImGui::PushFont(g_fontTitle);
    const ImVec4 titleClip(p.x + pad, p.y, q.x - pad, imageEnd.y);
    draw->AddText(g_fontTitle, g_fontTitle->FontSize, ImVec2(p.x + pad, imageEnd.y - ImGui::GetFontSize() - pad * 0.7f), IM_COL32_WHITE, title.c_str(),
                  nullptr, 0.0f, &titleClip);
    ImGui::PopFont();
    if (active) {
        const char* tag = "IN USE";
        const ImVec2 size = ImGui::CalcTextSize(tag);
        const ImVec2 a(p.x + pad, p.y + pad), b(a.x + size.x + 12.0f * g_scale, a.y + size.y + 4.0f * g_scale);
        cardTag(draw, a, b, colour(themed() ? g_theme.accentDeep : g_accent, 1.0f), tag);
    }
    if (action) {
        const ImVec2 size = ImGui::CalcTextSize(action);
        const ImVec2 b(q.x - pad, p.y + pad + size.y + 8.0f * g_scale), a(b.x - size.x - 20.0f * g_scale, p.y + pad);
        const bool over = hovered && ImGui::IsMouseHoveringRect(a, b);
        draw->AddRectFilled(a, b, over ? colour(g_accent, 1.0f) : IM_COL32(15, 12, 8, 235), (b.y - a.y) * 0.5f);
        draw->AddRect(a, b, colour(g_accent, 1.0f), (b.y - a.y) * 0.5f, 0, 1.5f * g_scale);
        draw->AddText(ImVec2(a.x + 10.0f * g_scale, a.y + 4.0f * g_scale), over ? IM_COL32(15, 12, 8, 255) : IM_COL32_WHITE, action);
        if (over && clicked) {
            clicked = false;
            if (actionClicked) *actionClicked = true;
        }
    }
    const ImVec4 clip(p.x + pad, imageEnd.y + pad, q.x - pad, q.y - pad * 0.5f);
    draw->AddText(nullptr, 0.0f, ImVec2(clip.x, clip.y), ImGui::GetColorU32(ImGuiCol_TextDisabled), line.c_str(), nullptr, width - pad * 2.0f, &clip);
    if (active) {
        draw->AddRect(p, q, colour(g_accent, 1.0f), rounding, 0, 2.0f * g_scale);
    } else if (hovered) {
        draw->AddRect(p, q, IM_COL32(255, 255, 255, 90), rounding, 0, 1.5f * g_scale);
    }
    return clicked;
}

// Resource packs: the game's environment mods on every map, one choice per environment (and per
// map mood). The choice is used when a map loads; nothing of it goes into maps, replays or online.
void drawPacks(Config& config) {
    ResourcePacks* rp = g_host->resourcePacks;
    pageTitle("Resource packs", "Texture mods from Skins\\<Environment>\\Mod, on every map.");
    if (!rp->hooked()) ImGui::TextColored(ImVec4(1, 0.8f, 0.3f, 1), "This game build can't use them (tmvs.log says why).");
    if (ImGui::Button("Refresh")) rp->refresh();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Finds new packs. New ones work after a restart.");
    ImGui::SameLine(0.0f, 20.0f * g_scale);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Also replace a map's own mod");
    ImGui::SameLine();
    if (toggle("replace", &config.packReplaceMapMod)) config.markDirty();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Off: maps with their own mod keep it.");
    const std::string status = rp->status();
    ImGui::TextDisabled("Last map: %s", status.empty() ? "none loaded yet" : status.c_str());
    // The loaded map: switch its textures now instead of at the next map.
    static std::string s_applied, s_appliedEnv;
    const ResourcePacks::Live live = rp->live();
    if (live.possible) {
        ImGui::BeginDisabled(!live.differs);
        if (ImGui::Button("Apply now")) {
            s_appliedEnv = live.environment;
            s_applied = rp->applyNow();
        }
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("Switches the textures on this map.");
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        if (live.differs) {
            ImGui::TextColored(g_accent, "Shown: %s. Selected: %s.", live.shown.c_str(), live.wanted.c_str());
        } else {
            ImGui::TextDisabled("Shown: %s.", live.shown.c_str());
        }
    }
    ImGui::Spacing();

    static const char* const kSlots[] = {"All moods", "Day", "Sunset", "Night"};
    static std::map<std::string, int> s_slot; // per environment: the choice the cards set (-1 all moods)
    const std::vector<ResourcePacks::Pack>& packs = rp->packs();
    for (const std::string& env : rp->environments()) {
        ImGui::PushID(env.c_str());
        ImGui::PushStyleColor(ImGuiCol_Text, g_accent);
        ImGui::SeparatorText(env.c_str());
        ImGui::PopStyleColor();
        const Config::PackChoice* found = config.findPackChoice(env);
        const Config::PackChoice choice = found ? *found : Config::PackChoice();
        bool perMood = choice.perMood;
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("One per map mood");
        ImGui::SameLine();
        if (toggle("permood", &perMood)) {
            config.packChoice(env).perMood = perMood;
            config.markDirty();
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Separate packs for day, sunset and night maps.");
        int& slot = s_slot.emplace(env, -1).first->second;
        if (!perMood) slot = -1;
        if (perMood) {
            for (int i = -1; i < static_cast<int>(Mood::Count); i++) {
                ImGui::SameLine();
                if (chip(kSlots[i + 1], slot == i)) slot = i;
            }
        }
        ImGui::SameLine(0.0f, 20.0f * g_scale);
        if (ImGui::SmallButton("Open folder")) rp->openFolder(env);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Opens Skins\\%s\\Mod.", env.c_str());
        const std::string& selected = slot < 0 ? choice.all : choice.mood[slot];

        std::vector<size_t> mine;
        for (size_t i = 0; i < packs.size(); i++) {
            if (packs[i].environment == env) mine.push_back(i);
        }
        cardGrid(static_cast<int>(mine.size()) + 2, [&](int i, float width) {
            std::string value, title, line;
            ImTextureID texture{};
            int tw = 0, th = 0;
            bool usable = true;
            if (i == 0) {
                title = "Map's own";
                line = "The map's own mod.";
            } else if (i == 1) {
                value = "None";
                title = "None";
                line = "The game's textures.";
                texture = picture("Realistic"); // the preset closest to the game's own look
                tw = 16;
                th = 9;
            } else {
                const ResourcePacks::Pack& pack = packs[mine[i - 2]];
                value = pack.file;
                title = pack.name;
                usable = pack.usable;
                line = usable ? pack.detail : "Restart TrackMania to use it.";
                texture = rp->preview(mine[i - 2], tw, th);
            }
            // With one per mood: which moods use it.
            if (perMood) {
                std::string uses;
                for (int m = 0; m < static_cast<int>(Mood::Count); m++) {
                    if (choice.mood[m] == value) uses += std::string(uses.empty() ? "" : ", ") + kSlots[m + 1];
                }
                if (!uses.empty()) line = uses + ". " + line;
            }
            // The chosen card: an Apply button when the loaded map shows something else, afterwards how it went.
            const bool chosen = value == selected;
            const bool offer = chosen && live.possible && live.differs && live.environment == env;
            if (chosen && !offer && !s_applied.empty() && s_appliedEnv == env) line = s_applied;
            bool apply = false;
            ImGui::PushID(i);
            if (packCard(title, line, texture, tw, th, i < 2 ? "" : "No picture", chosen, usable, width, offer ? "Apply" : nullptr, &apply)) {
                Config::PackChoice& c = config.packChoice(env);
                (slot < 0 ? c.all : c.mood[slot]) = value;
                config.markDirty();
                s_applied.clear();
            }
            if (apply) {
                s_appliedEnv = env;
                s_applied = rp->applyNow();
            }
            ImGui::PopID();
        });
        ImGui::PopID();
        ImGui::Spacing();
    }
}

// The replay editor's Shoot video: presets for what the video is for, the game's own dialog in a
// few lines, then every setting. Only where the game can export (not TrackMania 2).
bool videoPageShown() {
    const Field* f = findField("VideoCodec");
    return f && supported(*f);
}

struct VideoPreset {
    const char* name;
    const char* tip;
    void (*apply)(Settings& s);
    bool (*matches)(const Settings& s);
    const char* needs = nullptr; // a setting this preset is about; not shown where the game has none (the 2006 engine: no HDR10)
};

const VideoPreset kVideoPresets[] = {
    {"YouTube", "H.264, quality 80, half grain: close to the source and clean after YouTube's encode. Shoot at 1440p or more for a higher YouTube bitrate.",
     [](Settings& s) {
         s.videoCodec = 1;
         s.videoQuality = 80;
         s.video10Bit = false;
         s.videoBitrate = 0.0f;
         s.videoGrain = 0.5f;
         s.videoHdr = false;
         s.videoEncoder = 0;
     },
     [](const Settings& s) { return s.videoCodec == 1 && s.videoQuality == 80 && s.videoBitrate <= 0.0f && s.videoGrain == 0.5f; }},
    {"Best", "H.264, quality 92, half grain: the most detail at a sensible file size. Presets use the graphics card's encoder; with AMD or Intel set Video encoder to ffmpeg afterwards.",
     [](Settings& s) {
         s.videoCodec = 1;
         s.videoQuality = 92;
         s.video10Bit = false;
         s.videoBitrate = 0.0f;
         s.videoGrain = 0.5f;
         s.videoHdr = false;
         s.videoEncoder = 0;
     },
     [](const Settings& s) { return s.videoCodec == 1 && s.videoQuality == 92 && s.videoBitrate <= 0.0f && s.videoGrain == 0.5f; }},
    {"Editing", "H.264, quality 92, full grain: smooth to edit and grade. Large files.",
     [](Settings& s) {
         s.videoCodec = 1;
         s.videoQuality = 92;
         s.video10Bit = false;
         s.videoBitrate = 0.0f;
         s.videoGrain = 1.0f;
         s.videoHdr = false;
         s.videoEncoder = 0;
     },
     [](const Settings& s) { return s.videoCodec == 1 && s.videoQuality == 92 && s.videoBitrate <= 0.0f && s.videoGrain == 1.0f; }},
    {"Small", "HEVC 10-bit, quality 70: about two thirds of the YouTube file size, no bands in the sky. Harder to edit.",
     [](Settings& s) {
         s.videoCodec = 2;
         s.videoQuality = 70;
         s.video10Bit = true;
         s.videoBitrate = 0.0f;
         s.videoGrain = 0.3f;
         s.videoHdr = false;
         s.videoEncoder = 0;
     },
     [](const Settings& s) { return s.videoCodec == 2 && s.video10Bit && s.videoQuality == 70 && s.videoBitrate <= 0.0f && !s.videoHdr; }},
    {"Discord", "H.264 at 8 Mbit/s, little grain: 10 seconds fit Discord's 10 MB. Shoot at 1080p or less.",
     [](Settings& s) {
         s.videoCodec = 1;
         s.videoQuality = 62;
         s.video10Bit = false;
         s.videoBitrate = 8.0f;
         s.videoGrain = 0.2f;
         s.videoHdr = false;
         s.videoEncoder = 0;
     },
     [](const Settings& s) { return s.videoCodec == 1 && s.videoBitrate > 7.9f && s.videoBitrate < 8.1f; }},
    {"HDR10", "HEVC 10-bit HDR10, quality 85: lights above white stay bright on an HDR screen.",
     [](Settings& s) {
         s.videoCodec = 2;
         s.videoQuality = 85;
         s.video10Bit = true;
         s.videoBitrate = 0.0f;
         s.videoGrain = 0.3f;
         s.videoOwnFrames = true;
         s.videoHdr = true;
         s.videoEncoder = 0;
     },
     [](const Settings& s) { return s.videoCodec >= 2 && s.video10Bit && s.videoHdr && s.videoOwnFrames; }, "VideoHdr"},
};

const VideoPreset kVideoLooks[] = {
    {"Replay", "The game's look: motion blur over the whole frame (360), no crop.",
     [](Settings& s) {
         s.videoShutter = 360.0f;
         s.videoAspect = 0;
     },
     [](const Settings& s) { return s.videoShutter >= 359.0f && s.videoAspect == 0; }},
    {"Cinema", "Film shutter (180), lens depth of field and a 2.39:1 picture. Raise Depth of field in Customize for the blur.",
     [](Settings& s) {
         s.videoOwnFrames = true;
         s.videoShutter = 180.0f;
         s.videoLensDof = true;
         s.videoAspect = 2;
     },
     [](const Settings& s) { return s.videoShutter > 179.0f && s.videoShutter < 181.0f && s.videoAspect == 2 && s.videoLensDof; }},
};

// A row of preset buttons; the one the settings match is lit.
void videoPresetRow(Config& config, Settings& s, const VideoPreset* presets, size_t count) {
    bool first = true;
    for (size_t i = 0; i < count; i++) {
        const Field* needs = presets[i].needs ? findField(presets[i].needs) : nullptr;
        if (needs && !supported(*needs)) continue;
        if (!first) ImGui::SameLine();
        first = false;
        if (chip(presets[i].name, presets[i].matches(s))) {
            presets[i].apply(s);
            config.markDirty();
        }
        if (ImGui::IsItemHovered()) showTip(presets[i].tip);
    }
}

bool drawVideoPage(Config& config, Settings& s) {
    pageTitle("Video export", "Settings for Shoot video in the replay editor.");
    std::vector<PanelDef> panels;
    panels.push_back({"For", 4.0f, [&config, &s] {
                          videoPresetRow(config, s, kVideoPresets, sizeof(kVideoPresets) / sizeof(kVideoPresets[0]));
                          // The looks are the mod's own frames (shutter, lens depth of field): not on the 2006 engine.
                          const Field* shutter = findField("VideoShutter");
                          if (!shutter || supported(*shutter)) {
                              ImGui::Spacing();
                              ImGui::TextDisabled("Look");
                              videoPresetRow(config, s, kVideoLooks, sizeof(kVideoLooks) / sizeof(kVideoLooks[0]));
                          }
                          return false;
                      }});
    panels.push_back({"Recommended dialog settings", 3.0f, [] {
                          ImGui::BulletText("Size 1440p or 4K, 60 fps");
                          ImGui::BulletText("High quality on, 4 samples, or 9 with motion blur");
                          return false;
                      }});
    panels.push_back(settingsPanel("Format", s,
                                   {{"VideoCodec", nullptr}, {"VideoHdr", "Dynamic range"}, {"VideoQuality", nullptr}, {"Video10Bit", nullptr},
                                    {"VideoBitrate", nullptr}, {"VideoEncoder", nullptr}, {"VideoFfmpegPreset", nullptr}, {"VideoHdrPeak", nullptr},
                                    {"VideoHdrWhite", nullptr}}));
    panels.push_back(settingsPanel("Rendering", s,
                                   {{"VideoExportBest", nullptr}, {"VideoShutter", nullptr}, {"VideoLensDof", nullptr},
                                    {"VideoGrain", nullptr}, {"VideoAspect", nullptr}, {"VideoSoundRender", nullptr}}));
    // 100 Hz replay copies (src/smoothcopy.h): Forever only, and only with the tool beside the mod (it is
    // not in the release: it needs ForeverValidator's fv_shim.dll and a United Forever install).
    if (g_host->smoothCopyStart && g_host->smoothCopyTool && g_host->smoothCopyTool()) {
        panels.push_back({"Replays", config.videoSmoothReplay ? 4.0f : 1.0f, [&config] {
                              switchRow("100 Hz replay", &config.videoSmoothReplay,
                                        "Copies a replay with the car every 10 ms instead of 100 ms. For slow motion and high frame rates.");
                              if (!config.videoSmoothReplay) return false;
                              rowIndent();
                              const bool busy = g_host->smoothCopyBusy && g_host->smoothCopyBusy();
                              const bool tool = g_host->smoothCopyTool && g_host->smoothCopyTool();
                              ImGui::BeginDisabled(busy || !tool);
                              if (ImGui::Button("Make 100 Hz copy")) g_host->smoothCopyStart();
                              ImGui::EndDisabled();
                              if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                                  showTip(tool ? "Pick a replay. The copy is saved next to it, the original stays as it is."
                                               : "Needs tmvs_replay100hz.exe in the TMVS folder.");
                              const std::string status = g_host->smoothCopyStatus ? g_host->smoothCopyStatus() : std::string();
                              if (!status.empty()) {
                                  rowIndent();
                                  ImGui::TextWrapped("%s", status.c_str());
                              }
                              return false;
                          }});
    }
    return panelColumns(panels, 380.0f);
}

// Instant replays (src/clips): the game is recorded into memory all the time, a run or the last
// seconds are saved as an MP4. Its own page, apart from the replay editor's video export.
bool drawClipsPage() {
    pageTitle("Clips", "Your runs saved as MP4 videos, right after the finish or on a key.");
    std::vector<PanelDef> panels;
    panels.push_back({"Saving", 18.0f, [] {
                          if (g_host->clipsSaving) g_host->clipsSaving();
                          return false;
                      }});
    panels.push_back({"Recording", 15.0f, [] {
                          g_host->clipsPanel();
                          return false;
                      }});
    return panelColumns(panels, 380.0f);
}

// The Photo mode panel: on the Settings page, and (TMVS 2.0 as Horizon modules) on the Capture module's page.
PanelDef photoModePanel(Config& config) {
    return PanelDef{"Photo mode", (g_host->splitOn ? (g_host->splitPreset ? 13.0f : 11.0f) : 8.0f) +
                                        (g_host->photoHideCar ? (g_host->photoHideEditor ? 2.0f : 1.0f) : 0.0f) - (g_host->photoAutoMode ? 0.0f : 1.0f) -
                                        (g_host->photoHideHud ? 0.0f : 1.0f),
                      [&config] {
                          const std::string capKey = keyText(keys::Action::Capture), photoKey = keyText(keys::Action::Photo);
                          const std::string splitKey = keyText(keys::Action::PhotoSplit);
                          if (g_host->photoAutoMode) {
                              switchRow("Auto photo mode", &config.photoAuto,
                                        ("Starts with the free camera (cam 7), offline only.\n" + photoKey + " toggles it anywhere.").c_str());
                          }
                          if (g_host->photoHideHud)
                              switchRow("Hide HUD", &config.photoHideHud, "Off: the HUD stays visible in photo mode. Photos never include it.");
                          if (g_host->photoHideCar && g_host->photoHideEditor)
                              switchRow("Hide editor", &config.photoHideEditor, "In the replay editor (MediaTracker): photo mode hides the editor's panels, as its Tab key does, and the 3D view fills the screen. They are back when photo mode ends.");
                          if (g_host->photoHideCar)
                              switchRow("Hide car", &config.photoHideCar, "Hides cars and their shadows in photo mode and photos. Smoke and tyre marks stay.");
                          rowIndent();
                          char factor[48];
                          snprintf(factor, sizeof(factor), "%d x %d tiles = %.1fx", config.photoTiles, config.photoTiles, config.photoTiles * 0.84f);
                          if (ImGui::SliderInt("Hi-res photo", &config.photoTiles, 2, 4, factor)) config.markDirty();
                          if (ImGui::IsItemHovered()) ImGui::SetTooltip("Shift+%s takes a photo this many times the screen size. Pause the replay while it renders.", capKey.c_str());
                          rowIndent();
                          char aperture[32];
                          snprintf(aperture, sizeof(aperture), "f/%.1f", (g_host->fNumber ? g_host->fNumber(config.photoDof) : 0.0f));
                          if (ImGui::SliderFloat("Aperture", &config.photoDof, 0.0f, 1.0f, aperture)) config.markDirty();
                          if (ImGui::IsItemHovered()) ImGui::SetTooltip("f/1.4 blurs most around the focus point, f/16 keeps everything sharp. Ctrl+wheel in the game.");
                          switchRow("Map names", &config.mapFileNames, tooltipFor("MapFileNames"));
                          if (g_host->splitOn) {
                              bool& split = *g_host->splitOn;
                              if (switchRow("Compare split", &split,
                                            ("The game's image (or another preset) on one side of a line, your look on the other (" + splitKey +
                                             ").\n" +
                                             (g_host->splitNote ? std::string(g_host->splitNote)
                                                                // TMNF (the one with a preset side): hi-res photos and the aperture on both sides too.
                                                                : std::string(g_host->splitPreset ? "Also in photos, hi-res ones too. The aperture applies to both sides."
                                                                                                  : "Also in photos, not in hi-res ones.") +
                                                                      " Game bloom off and real night apply to both sides.")).c_str())) {
                                  if (split && g_host->photoOn) g_host->photoOn();
                              }
                              ImGui::BeginDisabled(!split);
                              if (std::string* other = g_host->splitPreset) {
                                  // The other side: the game's image or a preset (your look stays on the mod's side;
                                  // to compare two presets, pick one as your look and the other here).
                                  rowIndent();
                                  if (ImGui::BeginCombo("Other side", other->empty() ? "The game's image" : other->c_str())) {
                                      if (ImGui::Selectable("The game's image", other->empty())) other->clear();
                                      for (const std::string& name : config.presetNames()) {
                                          if (ImGui::Selectable(name.c_str(), *other == name)) *other = name;
                                      }
                                      ImGui::EndCombo();
                                  }
                                  if (ImGui::IsItemHovered())
                                      ImGui::SetTooltip("The game's image or a preset on the other side.\n"
                                                        "A preset runs the effects twice (photo mode only).");
                                  switchRow("Photo labels", &config.splitPhotoLabels, tooltipFor("SplitPhotoLabels"));
                              }
                              rowIndent();
                              ImGui::SliderFloat("Line", g_host->splitPosition, 0.0f, 1.0f, "%.2f");
                              if (ImGui::IsItemHovered()) ImGui::SetTooltip("Line position from the left. Ctrl+Shift+wheel in the game.");
                              switchRow("Swap sides", g_host->splitSwapped, "Shows the game's image on the right.");
                              ImGui::EndDisabled();
                          }
                          ImGui::TextDisabled("%s photo  |  Shift+%s hi-res  |  middle click: focus", capKey.c_str(), capKey.c_str());
                          ImGui::TextDisabled("Ctrl+middle click: no focus  |  Ctrl+wheel: aperture  |  Shift+wheel: zoom  |  %s: on/off", photoKey.c_str());
                          if (g_host->splitOn) ImGui::TextDisabled("%s: compare split  |  Ctrl+Shift+wheel: move its line", splitKey.c_str());
                          return false;
                      }};
}

// How the mod behaves: switches that aren't part of a look.
bool drawSettings(Config& config, Settings& s) {
    pageTitle("Settings", "General options. They are not part of presets.");
    std::vector<PanelDef> panels;
    if (g_host->gamePanel) {
        panels.push_back({g_host->gamePanelTitle ? g_host->gamePanelTitle : "Game", 6.0f, [] {
                              g_host->gamePanel();
                              return false;
                          }});
    }
    panels.push_back({"Presets and maps", 4.0f, [&config] {
                          if (switchRow("Preset per map type", &config.autoMood,
                                        "Day, sunset and night maps each use their own preset (see Maps). Off: one preset everywhere.\n"
                                        "A preset you pick stays on that map. The next map gets its type's preset.") &&
                              config.autoMood)
                              config.resumeMoodPresets();
                          ImGui::BeginDisabled(!config.autoMood);
                          switchRow("Remember preset picks", &config.rememberMoodPick,
                                    "On: a preset picked on a night map becomes the night preset (same for day and sunset).\nOff: only the Maps page sets them.");
                          ImGui::EndDisabled();
                          bool mapLooks = config.useMapLooks;
                          if (switchRow("Author's Shaders", &mapLooks, "Use the preset a map's author stored in the map.")) {
                              config.setUseMapLooks(mapLooks);
                          }
                          return false;
                      }});
    const bool hosted = modules::hosted(); // TMVS 2.0 as Horizon modules: no F8 menu of ours
    panels.push_back({"Menu", hosted ? 3.0f : (g_host->horizon ? 5.0f : 4.0f), [&config, hosted] {
                          if (hosted) {
                              // Inside Horizon's menu the pages take its theme.
                              rowIndent();
                              ImGui::TextDisabled("Theme follows Horizon: General > Display.");
                          } else if (g_host->themeChoice) {
                              // Stored as Horizon's theme numbers; shown in the order of Horizon's choice.
                              static const char* kThemes[] = {"Stadium", "Exchange", "Classic"};
                              choiceRow("Theme", &config.menuTheme, kThemes, 3,
                                        "Stadium and Exchange look like TM Horizon's menu. Classic is the menu as it was.");
                          }
                          switchRow("Live preview", &config.hoverPreview, "Hovering over a preset shows it in the game.");
                          if (!hosted) switchRow("Full-screen menu", &config.menuFull, "Off: the right part of the game stays visible.");
                          switchRow("Check for updates", &config.checkUpdates, "Checks GitHub for a new version when the game starts.");
                          if (g_host->horizon && !hosted)
                              switchRow("Hide when Horizon is open", &config.hideForHorizon,
                                        "Hides this menu and its windows while the Horizon menu is open. They come back when it closes.");
                          return false;
                      }});
    panels.push_back({"Hotkeys", 11.0f, [] {
                          drawHotkeys();
                          return false;
                      }});
    // The video export has its own page; TrackMania 2 (no page) keeps its one switch here.
    if (!videoPageShown()) {
        panels.push_back(settingsPanel("Video export", s, {{"VideoExportBest", nullptr}}));
        if (panels.back().rows <= 0.0f) panels.pop_back();
    }
    panels.push_back(settingsPanel("Effects", s, {{"CinematicOnlyInReplays", nullptr}, {"WeatherSound", nullptr}, {"AntiAliasing", nullptr}, {"MSAASamples", nullptr}, {"TextureFiltering", nullptr}, {"RoadShimmerFix", nullptr}, {"RoadSheenFix", nullptr}}));
    // How the mod works with the game itself, as in Studio's group of the same name (same order).
    Entries game;
    for (const Field& f : fields()) {
        if (!strcmp(f.category, "Game integration") && strncmp(f.key, "Vr", 2) != 0) game.push_back({f.key, nullptr}); // VR: on Misc & VR
    }
    panels.push_back(settingsPanel("Game integration", s, game));
    if (!hosted) panels.push_back(photoModePanel(config)); // hosted: on the Capture module's page
    panels.push_back({"Files", 3.0f, [&config] {
                          if (ImGui::Button("Open TMVS folder")) ShellExecuteW(nullptr, L"open", log::dataDir().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                          if (ImGui::IsItemHovered()) ImGui::SetTooltip("settings.ini, tmvs.log, the F12 captures and the photos.");
                          ImGui::SameLine();
                          if (ImGui::Button("Open presets folder")) {
                              CreateDirectoryW(config.presetDir().c_str(), nullptr);
                              ShellExecuteW(nullptr, L"open", config.presetDir().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                          }
                          ImGui::TextDisabled("All changes are saved automatically.");
                          return false;
                      }});
    // A settings panel with nothing this game can do is left out.
    panels.erase(std::remove_if(panels.begin(), panels.end(), [](const PanelDef& p) { return p.rows <= 0.0f; }), panels.end());
    return panelColumns(panels, 380.0f);
}

// Release notes (Markdown) as menu text: headings in the accent colour, list items as bullets.
void markdown(const std::string& text) {
    size_t start = 0;
    while (start < text.size()) {
        size_t end = text.find('\n', start);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(start, end - start);
        start = end + 1;
        for (const char* mark : {"**", "`"}) {
            for (size_t at; (at = line.find(mark)) != std::string::npos;) line.erase(at, strlen(mark));
        }
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.rfind("![", 0) == 0) continue; // pictures: only on the release page
        // HTML (<details>), tables (the file hashes) and rules: only on the release page too.
        if (line.rfind("<", 0) == 0 || line.rfind("|", 0) == 0 || line.rfind("---", 0) == 0) continue;
        // Links: [text](url) -> text.
        for (size_t open; (open = line.find('[')) != std::string::npos;) {
            const size_t close = line.find("](", open);
            const size_t shut = close == std::string::npos ? std::string::npos : line.find(')', close);
            if (shut == std::string::npos) break;
            line = line.substr(0, open) + line.substr(open + 1, close - open - 1) + line.substr(shut + 1);
        }
        if (line.empty()) {
            ImGui::Spacing();
        } else if (line[0] == '#') {
            const size_t title = line.find_first_not_of("# ");
            if (title != std::string::npos) ImGui::TextColored(g_accent, "%s", line.c_str() + title);
        } else if (line.rfind("- ", 0) == 0 || line.rfind("* ", 0) == 0) {
            ImGui::Bullet();
            ImGui::TextWrapped("%s", line.c_str() + 2);
        } else {
            ImGui::TextWrapped("%s", line.c_str());
        }
    }
}

void openLink(const std::string& url) {
    ShellExecuteA(nullptr, "open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

// Version, updates, help and credits.
void drawAbout(Config& config) {
    pageTitle("About", "TM Vibrant Shaders " TM_SHADERS_VERSION_A " - updates, help and credits.");
    const update::Info info = update::latest();
    std::vector<PanelDef> panels;
    const update::Install install = update::install();
    const float updatesHeight =
        info.state != update::State::Available ? 4.0f : (install == update::Install::ModLoader ? 16.0f : 14.0f);
    panels.push_back({"Updates", updatesHeight, [&config, info, install] {
                          switch (info.state) {
                              case update::State::Checking: ImGui::TextDisabled("Checking for updates..."); break;
                              case update::State::UpToDate: ImGui::Text("You're up to date (%s).", TM_SHADERS_VERSION_A); break;
                              case update::State::Failed: ImGui::TextDisabled("Couldn't check for updates. Are you offline?"); break;
                              case update::State::Off: ImGui::TextDisabled("Not checked."); break;
                              case update::State::Available: {
                                  ImGui::PushFont(g_fontTitle);
                                  ImGui::TextColored(g_accent, "Update available: %s", info.version.c_str());
                                  ImGui::PopFont();
                                  if (install == update::Install::ModLoaderServer) {
                                      // The ModLoader's own auto update fetches it from our server.
                                      ImGui::TextDisabled("Installed: %s. The ModLoader installs the update by itself.", TM_SHADERS_VERSION_A);
                                      if (ImGui::Button("Release page")) openLink(info.url);
                                  } else {
                                      ImGui::TextDisabled("Installed: %s. Download the new version and run its Setup.", TM_SHADERS_VERSION_A);
                                      if (ImGui::Button("Download")) openLink(info.url);
                                  }
                                  if (ImGui::IsItemHovered()) ImGui::SetTooltip("Opens the release page in your browser. In fullscreen the game may minimise.");
                                  if (install == update::Install::ModLoader) {
                                      ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
                                      ImGui::TextWrapped("To update through the ModLoader, add our server under servers: in its config.yaml.");
                                      ImGui::PopStyleColor();
                                      if (ImGui::Button("Copy server address")) ImGui::SetClipboardText(update::kModLoaderServer);
                                      if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", update::kModLoaderServer);
                                  }
                                  if (!info.notes.empty()) {
                                      ImGui::Spacing();
                                      ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.0f, 0.0f, 0.0f, 0.25f));
                                      ImGui::BeginChild("notes", ImVec2(0.0f, 260.0f * g_scale), ImGuiChildFlags_AlwaysUseWindowPadding);
                                      markdown(info.notes);
                                      ImGui::EndChild();
                                      ImGui::PopStyleColor();
                                  }
                                  break;
                              }
                          }
                          if (info.state != update::State::Checking && ImGui::Button("Check now")) update::check();
                          ImGui::AlignTextToFramePadding();
                          ImGui::TextUnformatted("Check on startup");
                          ImGui::SameLine();
                          if (toggle("autocheck", &config.checkUpdates)) config.markDirty();
                          if (ImGui::IsItemHovered()) ImGui::SetTooltip("One request to api.github.com per game start. No personal data is sent.");
                          return false;
                      }});
    panels.push_back({"Help", 7.0f, [] {
                          const std::string repo = std::string("https://github.com/") + update::kRepository;
                          if (ImGui::Button("Project page")) openLink(repo);
                          ImGui::SameLine();
                          if (ImGui::Button("Report a problem")) openLink(repo + "/issues");
                          ImGui::SameLine();
                          if (ImGui::Button("All releases")) openLink(repo + "/releases");
                          if (ImGui::Button("Open TMVS folder")) {
                              ShellExecuteW(nullptr, L"open", log::dataDir().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                          }
                          if (ImGui::IsItemHovered()) ImGui::SetTooltip("Settings, presets, tmvs.log and F12 captures. Attach tmvs.log to bug reports.");
                          ImGui::Spacing();
                          ImGui::TextDisabled("%s  menu      %s  effects on/off", keyText(keys::Action::Menu).c_str(), keyText(keys::Action::Effects).c_str());
                          if (g_host->reloadShaders)
                              ImGui::TextDisabled("%s  reload shaders      %s  frame capture", keyText(keys::Action::Reload).c_str(),
                                                  keyText(keys::Action::Capture).c_str());
                          else ImGui::TextDisabled("%s  frame capture", keyText(keys::Action::Capture).c_str());
                          return false;
                      }});
    panels.push_back({"Credits", 6.0f, [] {
                          ImGui::TextWrapped("Built with Dear ImGui, minimp3 and stb. Sharpening: AMD FidelityFX CAS. Upscaling: AMD FidelityFX FSR 1. Anti-aliasing: FXAA 3.11, SMAA (Jimenez, Echevarria, Masia, Navarro, Gutierrez).");
                          ImGui::TextWrapped("Rain and thunder: CC0 recordings from freesound.org by Rubaoliva, loganzsound, seth-m, Fission9, TRP, "
                                             "Kinoton, Martineerok, kingsrow and bastipictures. The snow storm wind is made by the mod itself.");
                          ImGui::TextDisabled("Licences: see THIRD_PARTY_NOTICES.txt in the download.");
                          return false;
                      }});
    panelColumns(panels, 380.0f);
}

// --- The window ---------------------------------------------------------------------

// The window's size: most of the screen's height and as narrow as the navigation and one
// column of settings allow, leaving most of the game in view (the live preview). Full: the
// whole screen.
void placeWindow(bool full, ImGuiCond cond) {
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const float margin = 24.0f * g_scale;
    ImVec2 size(display.x - margin * 2.0f, display.y - margin * 2.0f);
    if (!full) size.x = std::clamp(display.x * 0.3f, std::min(660.0f * g_scale, size.x), std::min(1500.0f * g_scale, size.x));
    ImGui::SetNextWindowPos(ImVec2(margin, margin), cond);
    ImGui::SetNextWindowSize(size, cond);
}

// The full screen / side button: a frame with a smaller one inside (side) or filling it.
bool layoutButton(bool full) {
    const float h = ImGui::GetFrameHeight();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const bool clicked = ImGui::InvisibleButton("layout", ImVec2(h, h));
    const bool hovered = ImGui::IsItemHovered();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(p, ImVec2(p.x + h, p.y + h), hovered ? IM_COL32(70, 130, 230, 255) : IM_COL32(45, 95, 185, 230), 5.0f * g_scale);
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

void drawHeader(Config& config, Settings& s) {
    // The mod's icon left of the name, as tall as the title font. It is made at exactly that many
    // pixels and drawn on whole pixels, texel for pixel: sharp at every menu size.
    const int iconSize = static_cast<int>(g_fontTitle->FontSize + 0.5f);
    const ImTextureID icon = g_host->icon ? g_host->icon(iconSize) : ImTextureID{};
    if (icon) {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const ImVec2 at(std::floor(p.x), std::floor(p.y));
        ImGui::Dummy(ImVec2(static_cast<float>(iconSize), static_cast<float>(iconSize)));
        ImGui::GetWindowDrawList()->AddImageRounded(icon, at, ImVec2(at.x + iconSize, at.y + iconSize), ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f),
                                                    IM_COL32_WHITE, iconSize * 0.18f);
        ImGui::SameLine(0.0f, 8.0f * g_scale);
    }
    ImGui::PushFont(g_fontTitle);
    ImGui::TextColored(g_accent, "TM VIBRANT SHADERS");
    ImGui::PopFont();
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("%s", TM_SHADERS_VERSION_A);
    const update::Info info = update::latest();
    if (info.state == update::State::Available) {
        ImGui::SameLine();
        char label[64];
        snprintf(label, sizeof(label), "Update: %s", info.version.c_str());
        if (chip(label, true)) config.menuPage = kAbout;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("A new version is available. Click for details.");
    }

    // Right side: frame rate, the on/off switch, layout, close.
    char fps[96];
    const char* reduced = g_host->autoQualityReduced ? g_host->autoQualityReduced() : nullptr;
    if (s.autoQuality && reduced) {
        snprintf(fps, sizeof(fps), "%.0f FPS  effects lowered", ImGui::GetIO().Framerate);
    } else {
        snprintf(fps, sizeof(fps), "%.0f FPS", ImGui::GetIO().Framerate);
    }
    const float h = ImGui::GetFrameHeight();
    const float right = ImGui::GetContentRegionMax().x;
    const float switchW = h * 1.8f, buttonW = h;
    char effectsLabel[32];
    snprintf(effectsLabel, sizeof(effectsLabel), "Effects (%s)", keyText(keys::Action::Effects).c_str());
    const float effectsW = ImGui::CalcTextSize(effectsLabel).x;
    ImGui::SameLine(right - buttonW * 2.0f - switchW - effectsW - ImGui::CalcTextSize(fps).x - 48.0f * g_scale);
    ImGui::TextDisabled("%s", fps);
    if (reduced && ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Turned off by auto quality: %s", reduced);
    }
    ImGui::SameLine(0.0f, 20.0f * g_scale);
    ImGui::TextUnformatted(effectsLabel);
    ImGui::SameLine();
    if (toggle("enabled", &s.enabled)) config.markDirty();
    ImGui::SameLine(right - buttonW * 2.0f - 4.0f * g_scale);
    if (layoutButton(config.menuFull)) {
        config.menuFull = !config.menuFull;
        config.markDirty();
    }
    ImGui::SameLine(right - buttonW);
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.78f, 0.20f, 0.20f, 0.90f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.92f, 0.28f, 0.26f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.65f, 0.15f, 0.15f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
    if (ImGui::Button("\xC3\x97", ImVec2(buttonW, h))) config.showOverlay = false; // U+00D7
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Close (%s)", keyText(keys::Action::Menu).c_str());
    ImGui::PopStyleColor(4);

    if (!g_host->depthAvailable) {
        ImGui::TextColored(ImVec4(1, 0.4f, 0.3f, 1), "Depth buffer unavailable - restart the game with MSAA disabled.");
    }
    if (!g_host->engineHooks) ImGui::TextColored(ImVec4(1, 0.8f, 0.3f, 1), "Unknown game build: effects also apply to the HUD.");
    if (g_host->shaderError) ImGui::TextColored(ImVec4(1, 0.4f, 0.3f, 1), "Shader error, see tmvs.log");
    ImGui::Spacing();
}

// --- The pages: one table for the tab bar and for detached windows -------------------

using Names = std::vector<std::string>;

// A page of the menu. Every page is in the table below, in the order of the tab bar; that is all a
// new page needs: it gets its tab, its window ("detach") and its saved state ([Windows], by `key`).
struct PageDef {
    int id;            // the Page enum (saved as MenuPage)
    const char* key;   // saved in [Windows]; never change it
    const char* title;
    const char* hint;
    bool (*available)(); // null: always; false: not shown (e.g. a page this game doesn't have)
    // Draws the page's body (no window of its own, no heading) in the menu or in a window; true:
    // a look setting changed (the preset becomes Custom).
    bool (*draw)(Config&, Settings&, const Names&);
};

// The VR section of Misc (then "Misc & VR"), only while the VR mod runs: it hands over its device at the game's start, and the
// effects in the eyes are decided then (Effects in VR).
void drawVrSection(Settings& s) {
    const int state = g_host->vrState ? g_host->vrState() : 0;
    if (state == 0) return; // no VR mod: the page is plain Misc
    ImGui::Spacing();
    ImGui::SeparatorText("VR");
    if (const Field* f = findField("VrEffects")) drawField(*f, s);
    if (s.vrEffects != (state == 2)) ImGui::TextDisabled("Restart the game to apply.");
    else ImGui::TextDisabled(state == 2 ? "Effects in the headset. Game HDR and Render scale stay off there." : "Only this menu in the headset.");
    if (!s.vrEffects && state != 2) return;
    for (const char* key : {"VrComfort", "VrQuality", "VrTaa", "VrLensDrops"}) {
        if (const Field* f = findField(key)) drawField(*f, s);
    }
    if (s.vrLensDrops) {
        if (const Field* f = findField("VrLensDistance")) drawField(*f, s);
    }
}

const PageDef kPageTable[] = {
    {kShaders, "shaders", "Shaders", "Browse and apply presets", nullptr, [](Config& c, Settings&, const Names&) { drawShaders(c); return false; }},
    {kCustomize, "customize", "Customize", "Main settings", nullptr, [](Config& c, Settings& s, const Names&) { return drawCustomize(c, s); }},
    {kStudio, "studio", "Studio", "All settings", nullptr, [](Config& c, Settings& s, const Names&) { return drawStudio(c, s); }},
    {kMaps, "maps", "Maps", "Presets for day, sunset and night maps", nullptr, [](Config& c, Settings&, const Names& n) { drawMaps(c, n); return false; }},
    {kPerformance, "performance", "Performance", "Frame rate and effect costs", nullptr, [](Config&, Settings& s, const Names&) { return drawPerformancePage(s); }},
    {kVideo, "video", "Video", "Shoot video: presets, quality, the camera's look", videoPageShown, [](Config& c, Settings& s, const Names&) { return drawVideoPage(c, s); }},
    {kPacks, "packs", "Resource packs", "Texture mods on every map", [] { return g_host->resourcePacks != nullptr; }, [](Config& c, Settings&, const Names&) { drawPacks(c); return false; }},
    {kMisc, "misc", "Misc", "Minimap, split times, finish effects", [] { return static_cast<bool>(g_host->miscPage); }, [](Config&, Settings& s, const Names&) {
         g_host->miscPage();
         drawVrSection(s);
         return false;
     }},
    {kClips, "clips", "Clips", "Instant replays of your runs", [] { return static_cast<bool>(g_host->clipsPanel); }, [](Config&, Settings&, const Names&) { return drawClipsPage(); }},
    {kSettings, "settings", "Settings", "General options", nullptr, [](Config& c, Settings& s, const Names&) { return drawSettings(c, s); }},
    {kAbout, "about", "About", "Version, updates, help", nullptr, [](Config& c, Settings&, const Names&) { drawAbout(c); return false; }},
};

bool pageShown(const PageDef& page) {
    return !page.available || page.available();
}

// Misc is "Misc & VR" while the VR mod runs (it has a VR section then).
const char* pageTitle(const PageDef& page) {
    if (page.id == kMisc && g_host->vrState && g_host->vrState() != 0) return "Misc & VR";
    return page.title;
}

// The tab's tooltip; Misc names what this game's page has (no minimap in TrackMania 2).
const char* pageHint(const PageDef& page) {
    if (page.id == kMisc && !g_host->miscMinimap) return "Split times, finish effects";
    return page.hint;
}

const PageDef* findPage(int id) {
    for (const PageDef& page : kPageTable) {
        if (page.id == id) return &page;
    }
    return nullptr;
}

// The page a saved number stands for; one this game doesn't have (or an unknown number): Settings.
const PageDef& pageFor(int id) {
    const PageDef* page = findPage(id);
    if (page && pageShown(*page)) return *page;
    return *findPage(kSettings);
}

Config::MenuWindow& windowOf(Config& config, const PageDef& page) {
    return config.menuWindows[page.key];
}

bool isDetached(Config& config, const PageDef& page) {
    const auto it = config.menuWindows.find(page.key);
    return it != config.menuWindows.end() && it->second.detached;
}

std::string windowName(const PageDef& page) {
    return std::string(pageTitle(page)) + "##tmvsWindow_" + page.key;
}

// The first page in the bar that is shown and still in the menu (the Settings page if none).
int firstAttached(Config& config) {
    for (const PageDef& page : kPageTable) {
        if (pageShown(page) && !isDetached(config, page)) return page.id;
    }
    return kSettings;
}

void detachPage(Config& config, const PageDef& page) {
    Config::MenuWindow& w = windowOf(config, page);
    w.detached = true;
    if (config.menuPage == page.id) config.menuPage = firstAttached(config);
    config.markDirty();
}

void attachPage(Config& config, const PageDef& page) {
    windowOf(config, page).detached = false;
    config.menuPage = page.id;
    config.markDirty();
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

void drawNavigation(Config& config) {
    const bool updateOut = update::latest().state == update::State::Available;
    const float h = 38.0f * g_scale;
    ImDrawList* draw = ImGui::GetWindowDrawList();
    for (const PageDef& page : kPageTable) {
        if (!pageShown(page)) continue;
        const bool detached = isDetached(config, page);
        const bool active = config.menuPage == page.id && !detached;
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float w = ImGui::GetContentRegionAvail().x;
        const bool clicked = ImGui::InvisibleButton(pageTitle(page), ImVec2(w, h));
        const bool hovered = ImGui::IsItemHovered();
        // The pop-out symbol at the right end of the tab: a click on it makes the page a window.
        const float iconSize = 18.0f * g_scale;
        const ImVec2 iconMin(p.x + w - iconSize - 8.0f * g_scale, p.y + (h - iconSize) * 0.5f), iconMax(iconMin.x + iconSize, iconMin.y + iconSize);
        const bool onIcon = hovered && !detached && ImGui::IsMouseHoveringRect(iconMin, iconMax);
        if (clicked) {
            if (detached) {
                // Its window: in front (and open if it was minimized).
                windowOf(config, page).minimized = false;
                ImGui::SetWindowFocus(windowName(page).c_str());
            } else if (onIcon) {
                detachPage(config, page);
            } else if (!active) {
                config.menuPage = page.id;
                config.markDirty();
            }
        }
        if (hovered) {
            if (detached) ImGui::SetTooltip("%s is in its own window. Click to bring the window to the front.", pageTitle(page));
            else if (onIcon) ImGui::SetTooltip("Open %s in its own window", pageTitle(page));
            else ImGui::SetTooltip("%s", pageHint(page));
        }
        if (active || hovered) draw->AddRectFilled(p, ImVec2(p.x + w, p.y + h), active ? colour(g_accent, 0.16f) : IM_COL32(255, 255, 255, 14), 6.0f * g_scale);
        if (active) draw->AddRectFilled(ImVec2(p.x, p.y + h * 0.22f), ImVec2(p.x + 3.0f * g_scale, p.y + h * 0.78f), colour(g_accent, 1.0f), 2.0f);
        const float size = g_fontTitle->FontSize * 0.82f;
        draw->AddText(g_fontTitle, size, ImVec2(p.x + 14.0f * g_scale, p.y + (h - size) * 0.5f),
                      active ? IM_COL32_WHITE : ImGui::GetColorU32(ImGuiCol_Text, detached ? 0.4f : 0.7f), pageTitle(page));
        if (detached) {
            // Right-aligned, measured in its own size; left out where the title would run into it (the
            // dimmed title and the tooltip say it then).
            const char* mark = "(detached)";
            const float ms = g_fontTitle->FontSize * 0.6f;
            const float markX = p.x + w - g_fontTitle->CalcTextSizeA(ms, FLT_MAX, 0.0f, mark).x - 10.0f * g_scale;
            const float titleEnd = p.x + 14.0f * g_scale + g_fontTitle->CalcTextSizeA(size, FLT_MAX, 0.0f, pageTitle(page)).x;
            if (markX > titleEnd + 8.0f * g_scale)
                draw->AddText(g_fontTitle, ms, ImVec2(markX, p.y + (h - ms) * 0.5f), ImGui::GetColorU32(ImGuiCol_Text, 0.4f), mark);
        } else if (hovered || active) {
            drawPopOutIcon(draw, iconMin, iconMax, onIcon ? colour(g_accent, 1.0f) : ImGui::GetColorU32(ImGuiCol_Text, 0.45f));
        }
        // A new version: a dot on About, left of the pop-out symbol.
        if (page.id == kAbout && updateOut) draw->AddCircleFilled(ImVec2(p.x + w - 36.0f * g_scale, p.y + h * 0.5f), 4.0f * g_scale, colour(g_accent, 1.0f));
    }
    // Keys at the bottom of the bar.
    const float lines = ImGui::GetTextLineHeightWithSpacing() * 4.0f;
    const float space = ImGui::GetContentRegionAvail().y - lines;
    if (space > 0.0f) ImGui::Dummy(ImVec2(0.0f, space));
    ImGui::TextDisabled("%s  menu", keyText(keys::Action::Menu).c_str());
    ImGui::TextDisabled("%s  effects on/off", keyText(keys::Action::Effects).c_str());
    ImGui::TextDisabled("%s  frame capture", keyText(keys::Action::Capture).c_str());
    ImGui::TextDisabled("Changes save automatically");
}

// A page's body where it is shown: in the menu's page area or in a window of its own. The look
// settings it changed make the preset Custom (or the base preset again when all are back).
void drawPageBody(const PageDef& page, Config& config, Settings& s, const Names& names) {
    ImGui::PushItemWidth(std::min(ImGui::GetContentRegionAvail().x * 0.55f, 360.0f * g_scale));
    const bool look = page.draw(config, s, names);
    ImGui::PopItemWidth();
    if (look) lookEdited(config, s);
}

// Stadium's frame (below, with the pages for Horizon's menu).
int roundTabs(const std::vector<const PageDef*>& list, int active);
void glass(bool fromTop);
void withHelp(int id, const char* title, const char* hint, const std::function<void()>& body);

void drawMenu() {
    Config& config = Config::get();
    Settings& s = config.settings;
    // Placed again when the screen size or the layout changes; otherwise where you left it.
    static ImVec2 s_display(0.0f, 0.0f);
    static bool s_full = false;
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const bool replace = display.x != s_display.x || display.y != s_display.y || config.menuFull != s_full;
    s_display = display;
    s_full = config.menuFull;
    placeWindow(config.menuFull, replace ? ImGuiCond_Always : ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSizeConstraints(ImVec2(std::min(620.0f * g_scale, display.x), std::min(480.0f * g_scale, display.y)), ImVec2(FLT_MAX, FLT_MAX));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(16.0f * g_scale, 14.0f * g_scale));
    // Stadium: no ground of the window's own, the blurred game under the tint instead (glass).
    if (stadium()) ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    const bool open = ImGui::Begin("TM Vibrant Shaders", &config.showOverlay, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar);
    if (stadium()) ImGui::PopStyleColor();
    ImGui::PopStyleVar();
    if (!open) {
        ImGui::End();
        return;
    }
    if (stadium()) glass(true);
    drawHeader(config, s);

    if (stadium()) {
        // The pages as round tabs across the top (the ones in windows of their own are reached there).
        std::vector<const PageDef*> list;
        for (const PageDef& page : kPageTable)
            if (pageShown(page) && !isDetached(config, page)) list.push_back(&page);
        const int picked = roundTabs(list, pageFor(config.menuPage).id);
        if (picked >= 0 && picked != config.menuPage) {
            config.menuPage = picked;
            config.markDirty();
        }
    } else {
        ImGui::BeginChild("navigation", ImVec2(170.0f * g_scale, 0.0f));
        drawNavigation(config);
        ImGui::EndChild();
        ImGui::SameLine(0.0f, 14.0f * g_scale);
    }

    ImGui::BeginChild("page", ImVec2(0.0f, 0.0f));
    const PageDef& page = pageFor(config.menuPage);
    if (isDetached(config, page)) {
        // The page is in a window (it was the open one when saved, or About from the update note).
        ImGui::TextDisabled("%s is in its own window.", pageTitle(page));
        if (ImGui::Button("Show window")) {
            windowOf(config, page).minimized = false;
            ImGui::SetWindowFocus(windowName(page).c_str());
        }
        ImGui::SameLine();
        if (ImGui::Button("Move back")) attachPage(config, page);
    } else {
        withHelp(page.id, pageTitle(page), pageHint(page), [&] { drawPageBody(page, config, s, config.presetNames()); });
    }
    ImGui::EndChild();
    ImGui::End();
}

// --- Detached windows ----------------------------------------------------------------

bool windowKept(const Config::MenuWindow& w) {
    return w.detached && w.keepOpen;
}

// One page in a window of its own. Position, size, minimized state and the options are saved
// ([Windows]); closing it (X) puts the page back in the menu's tab bar.
void drawDetachedWindow(const PageDef& page, Config& config, bool menuOpen) {
    Config::MenuWindow& w = windowOf(config, page);
    if (!menuOpen && !w.keepOpen) return;
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const float sc = g_scale;
    ImVec2 size(w.w * sc, w.h * sc), pos(w.x * sc, w.y * sc);
    if (w.w <= 0.0f) {
        // First time: beside the menu, each new window a step further.
        static int s_placed = 0;
        size = ImVec2(std::min(560.0f * sc, display.x - 40.0f * sc), std::min(560.0f * sc, display.y - 40.0f * sc));
        pos = ImVec2(display.x * 0.35f + 36.0f * sc * (s_placed % 6), 60.0f * sc + 36.0f * sc * (s_placed % 6));
        s_placed++;
        w.x = pos.x / sc, w.y = pos.y / sc, w.w = size.x / sc, w.h = size.y / sc;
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
    const std::string name = windowName(page);
    const bool visible = ImGui::Begin(name.c_str(), &open, ImGuiWindowFlags_NoSavedSettings);
    const bool collapsed = ImGui::IsWindowCollapsed();
    // Remember where it is, once the mouse is up (a drag is many positions).
    const ImVec2 at = ImGui::GetWindowPos(), extent = ImGui::GetWindowSize();
    if (!ImGui::IsMouseDown(0) || collapsed != w.minimized) {
        const bool changed = collapsed != w.minimized || (!collapsed && (std::fabs(at.x / sc - w.x) > 0.5f || std::fabs(at.y / sc - w.y) > 0.5f ||
                                                                          std::fabs(extent.x / sc - w.w) > 0.5f || std::fabs(extent.y / sc - w.h) > 0.5f));
        if (changed) {
            w.minimized = collapsed;
            if (!collapsed) {
                w.x = std::round(at.x / sc), w.y = std::round(at.y / sc);
                w.w = std::round(extent.x / sc), w.h = std::round(extent.y / sc);
            }
            config.markDirty();
        }
    }
    if (visible && !collapsed) {
        if (ImGui::SmallButton("Window options")) ImGui::OpenPopup("windowOptions");
        if (ImGui::BeginPopup("windowOptions")) {
            if (ImGui::Checkbox("Keep open when the menu closes", &w.keepOpen)) config.markDirty();
            ImGui::SetNextItemWidth(180.0f * sc);
            if (ImGui::SliderInt("Opacity", &w.opacity, 30, 100, "%d%%")) config.markDirty();
            if (ImGui::Button("Back to menu")) {
                open = false;
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
        ImGui::Separator();
        // Its own scroll area under the options, like the menu's page area.
        ImGui::BeginChild("body", ImVec2(0.0f, 0.0f));
        g_inWindow = true;
        drawPageBody(page, config, config.settings, config.presetNames());
        g_inWindow = false;
        ImGui::EndChild();
    }
    ImGui::End();
    if (!open) attachPage(config, page);
}

void drawDetachedWindows(Config& config, bool menuOpen) {
    for (const PageDef& page : kPageTable) {
        if (pageShown(page) && isDetached(config, page)) drawDetachedWindow(page, config, menuOpen);
    }
}

} // namespace

const char* tooltip(const char* key) {
    return tooltipFor(key);
}

void lookEdited(Config& config, Settings& s) {
    config.preset = kCustomPreset;
    // Every setting reset by hand: it is the preset again.
    bool same = true;
    for (const Field& f : fields()) {
        if (!isMachineSetting(f) && differsFromBase(f, s, config.baseline())) {
            same = false;
            break;
        }
    }
    if (same) config.preset = config.basePreset();
}

// --- The F8 menu's own themes ---------------------------------------------------------------
// Without Horizon's menu (the ModLoader install, our F8 menu) the player picks the theme on the Settings page:
// Stadium and Exchange as Horizon Host draws them (its ui_theme.h tokens, its fonts: Barlow embedded from
// third_party/fonts, Segoe UI), or Classic, the menu as it was. setupStyle loads every font once; draw() swaps
// the style and fonts when the theme changes.

namespace {

constexpr int kFontResourceBase = 300; // third_party/fonts/fonts.rc: Barlow Regular, Medium, Condensed Bold, Condensed ExtraBold Italic

struct ThemeFonts {
    ImFont* body = nullptr;
    ImFont* title = nullptr;
    ImFont* label = nullptr;
    ImFont* smallFont = nullptr;
    ImFont* display = nullptr;
    ImFont* mono = nullptr;
};
ThemeFonts g_stadiumFonts, g_exchangeFonts;
ImGuiStyle g_classicStyle; // setupStyle's
ImFont* g_classicTitle = nullptr;
ImFont* g_classicBody = nullptr;
int g_ownKind = Theme::None; // the look the style and fonts are set for

ImVec4 hexColour(uint32_t v, float a = 1.0f) {
    return ImVec4(((v >> 16) & 255u) / 255.0f, ((v >> 8) & 255u) / 255.0f, (v & 255u) / 255.0f, a);
}

// An embedded font (fonts.rc) at px pixels; null when this module has none (the ManiaPlanet build).
ImFont* embeddedFont(int index, float px) {
    static const int s_anchor = 0; // any address inside this module
    HMODULE module = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&s_anchor), &module);
    HRSRC resource = FindResourceW(module, MAKEINTRESOURCEW(kFontResourceBase + index), MAKEINTRESOURCEW(10)); // RT_RCDATA
    HGLOBAL handle = resource ? LoadResource(module, resource) : nullptr;
    void* data = handle ? LockResource(handle) : nullptr;
    if (!data) return nullptr;
    ImFontConfig config;
    config.FontDataOwnedByAtlas = false; // the module's own memory
    return ImGui::GetIO().Fonts->AddFontFromMemoryTTF(data, static_cast<int>(SizeofResource(module, resource)), px, &config);
}

ImFont* systemFont(const char* file, float px) {
    char folder[MAX_PATH] = {};
    GetWindowsDirectoryA(folder, MAX_PATH);
    const std::string path = std::string(folder) + "\\Fonts\\" + file;
    return GetFileAttributesA(path.c_str()) != INVALID_FILE_ATTRIBUTES ? ImGui::GetIO().Fonts->AddFontFromFileTTF(path.c_str(), px) : nullptr;
}

// Horizon's sizes (ui_style.cpp addFonts) at our scale.
void loadThemeFonts(float s) {
    auto first = [](ImFont* a, ImFont* b) { return a ? a : b; };
    g_stadiumFonts.body = first(embeddedFont(0, 16.0f * s), systemFont("segoeui.ttf", 16.0f * s));
    g_stadiumFonts.smallFont = first(embeddedFont(1, 13.5f * s), systemFont("segoeui.ttf", 13.5f * s));
    g_stadiumFonts.label = first(embeddedFont(2, 17.0f * s), systemFont("seguisb.ttf", 17.0f * s));
    g_stadiumFonts.title = first(embeddedFont(3, 30.0f * s), systemFont("seguisb.ttf", 30.0f * s));
    g_stadiumFonts.display = first(embeddedFont(3, 44.0f * s), g_stadiumFonts.title);
    g_stadiumFonts.mono = systemFont("consola.ttf", 16.0f * s);
    g_exchangeFonts.body = systemFont("segoeui.ttf", 16.0f * s);
    g_exchangeFonts.smallFont = systemFont("segoeui.ttf", 13.0f * s);
    g_exchangeFonts.label = first(systemFont("seguisb.ttf", 15.0f * s), g_exchangeFonts.body);
    g_exchangeFonts.title = first(systemFont("segoeuib.ttf", 26.0f * s), g_exchangeFonts.label);
    g_exchangeFonts.display = first(systemFont("segoeuib.ttf", 30.0f * s), g_exchangeFonts.title);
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

// Our own context's style and fonts for the F8 menu's theme (the menu, its windows, photo mode's panel).
void applyOwnLook(const Theme& t) {
    if (t.kind == g_ownKind) return;
    g_ownKind = t.kind;
    ImGuiIO& io = ImGui::GetIO();
    if (t.kind == Theme::None) {
        ImGui::GetStyle() = g_classicStyle;
        g_fontTitle = g_classicTitle;
        io.FontDefault = g_classicBody;
        return;
    }
    ImGui::GetStyle() = themeStyle(t);
    const ThemeFonts& f = t.kind == Theme::Stadium ? g_stadiumFonts : g_exchangeFonts;
    g_fontTitle = f.title ? f.title : g_classicTitle;
    io.FontDefault = f.body ? f.body : g_classicBody;
}

} // namespace

GameColour gameColourOf(const char* name) {
    if (strstr(name, "United")) return GameColour::United;
    if (strstr(name, "ESWC")) return GameColour::Eswc;
    if (strstr(name, "Sunrise")) return GameColour::Sunrise;
    if (strstr(name, "Original")) return GameColour::Original;
    return GameColour::Nations;
}

Theme ownTheme(int choice, GameColour game) {
    Theme t;
    const float s = g_scale;
    if (choice == kThemeExchange) {
        // The game's colour, as on the Exchange website (Horizon's exchangeAccent): bright for lines, deep for fills.
        uint32_t bright = 0xd92828, deep = 0xaa1c1c;
        switch (game) {
            case GameColour::United: bright = 0x3987e5, deep = 0x1d5f96; break;
            case GameColour::Eswc: bright = 0xc98500, deep = 0x8a5c00; break;
            case GameColour::Sunrise: bright = 0xd95926, deep = 0xa03d16; break;
            case GameColour::Original: bright = 0x9085e9, deep = 0x5d4fc2; break;
            default: break;
        }
        t.kind = Theme::Exchange;
        t.accent = hexColour(bright);
        t.accent2 = ImVec4(t.accent.x + (1.0f - t.accent.x) * 0.18f, t.accent.y + (1.0f - t.accent.y) * 0.18f, t.accent.z + (1.0f - t.accent.z) * 0.18f, 1.0f);
        t.accentDeep = hexColour(deep);
        t.accentInk = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
        t.text = hexColour(0xeeeeee), t.text2 = hexColour(0xdddddd), t.muted = hexColour(0xa8aaae);
        t.line = ImVec4(1.0f, 1.0f, 1.0f, 0.08f);
        t.surface = hexColour(0x3e3e3e), t.surface3 = hexColour(0x525252);
        t.field = hexColour(0x2a2a2a), t.fieldBorder = hexColour(0x585858);
        t.button = hexColour(0x4a4a4a), t.buttonHover = hexColour(0x555555);
        t.radiusSm = 6.0f * s, t.radius = 10.0f * s, t.radiusPill = 15.0f * s;
        t.tint = ImVec4(20.0f / 255.0f, 20.0f / 255.0f, 20.0f / 255.0f, 0.60f);
        t.fontBody = g_exchangeFonts.body, t.fontLabel = g_exchangeFonts.label, t.fontSmall = g_exchangeFonts.smallFont, t.fontDisplay = g_exchangeFonts.display;
    } else if (choice == kThemeStadium) {
        t.kind = Theme::Stadium;
        t.accent = hexColour(0x40e894), t.accent2 = hexColour(0x74f0b2), t.accentDeep = t.accent, t.accentInk = hexColour(0x06120d);
        t.text = hexColour(0xeef6f2), t.text2 = hexColour(0xcfdcd6), t.muted = hexColour(0xa9bdb5);
        t.line = ImVec4(1.0f, 1.0f, 1.0f, 0.08f);
        t.surface = hexColour(0x151d20), t.surface3 = hexColour(0x222c2f);
        t.field = ImVec4(1.0f, 1.0f, 1.0f, 0.07f), t.fieldBorder = ImVec4(1.0f, 1.0f, 1.0f, 0.0f);
        t.button = ImVec4(1.0f, 1.0f, 1.0f, 0.10f), t.buttonHover = ImVec4(1.0f, 1.0f, 1.0f, 0.16f);
        t.tint = ImVec4(6.0f / 255.0f, 12.0f / 255.0f, 16.0f / 255.0f, 0.62f);
        t.fontBody = g_stadiumFonts.body, t.fontLabel = g_stadiumFonts.label, t.fontSmall = g_stadiumFonts.smallFont, t.fontDisplay = g_stadiumFonts.display, t.fontMono = g_stadiumFonts.mono;
    }
    return t;
}

void setupStyle(HWND window) {
    ImGuiIO& io = ImGui::GetIO();
    ImGui::StyleColorsDark();
    ImGuiStyle& style = ImGui::GetStyle();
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

    // Segoe UI (every Windows has it) reads much better than the built-in pixel font; sizes
    // grow with the screen.
    RECT client{};
    GetClientRect(window, &client);
    g_scale = std::clamp(static_cast<float>(client.bottom - client.top) / 1080.0f, 1.0f, 2.0f);
    style.ScaleAllSizes(g_scale);
    char fonts[MAX_PATH] = {};
    GetWindowsDirectoryA(fonts, MAX_PATH);
    const std::string regular = std::string(fonts) + "\\Fonts\\segoeui.ttf", semibold = std::string(fonts) + "\\Fonts\\seguisb.ttf";
    if (GetFileAttributesA(regular.c_str()) != INVALID_FILE_ATTRIBUTES) {
        io.Fonts->AddFontFromFileTTF(regular.c_str(), 17.0f * g_scale);
        g_fontTitle = io.Fonts->AddFontFromFileTTF(GetFileAttributesA(semibold.c_str()) != INVALID_FILE_ATTRIBUTES ? semibold.c_str() : regular.c_str(),
                                                   22.0f * g_scale);
    }
    if (!g_fontTitle) g_fontTitle = io.Fonts->AddFontDefault();
    // The themes' fonts too (the atlas is built once); Classic is what was set up above.
    {
        // Only where the themes can be picked: the module that has Barlow (not the ManiaPlanet build).
        static const int s_anchor = 0;
        HMODULE module = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&s_anchor), &module);
        if (FindResourceW(module, MAKEINTRESOURCEW(kFontResourceBase), MAKEINTRESOURCEW(10))) loadThemeFonts(g_scale);
    }
    g_classicStyle = style;
    g_classicTitle = g_fontTitle;
    g_classicBody = io.Fonts->Fonts[0];
    io.FontDefault = g_classicBody;
    g_ownKind = Theme::None;
}

float scale() {
    return g_scale;
}

ImFont* titleFont() {
    return g_fontTitle;
}

void draw(const Host& host) {
    g_host = &host;
    g_keysShown = false;
    // The F8 menu's theme (Settings): our context's style and fonts follow it, the pages its colours.
    applyOwnLook(host.theme);
    g_theme = host.theme;
    g_accent = themed() ? g_theme.accent : kOrange;
    Config& config = Config::get();
    // Shown in the game only while the pointer rests on a card (set again by the card).
    config.previewPreset.clear();
    if (g_cards.hovered != g_cards.resting) {
        g_cards.resting = g_cards.hovered;
        g_cards.restingSince = ImGui::GetTime();
    }
    g_cards.hovered.clear();
    const bool menuOpen = config.showOverlay;
    if (menuOpen) drawMenu();
    // After the menu: in front of it.
    if (!host.hideDetached) drawDetachedWindows(config, menuOpen);
    if (keys::capturing() && !g_keysShown) keys::cancelCapture();
    g_theme = Theme();
    g_accent = kOrange;
    g_host = nullptr;
}

// TMVS 2.0 as Horizon modules: the Capture module's own settings (photo mode, the folders).
bool drawCaptureSettings(Config& config, Settings&, const Names&) {
    pageTitle("Capture", "Photos, clips and the video export. Photos and clips never show Horizon's interface.");
    std::vector<PanelDef> panels;
    panels.push_back(photoModePanel(config));
    panels.push_back({"Files", 3.0f, [] {
                          if (ImGui::Button("Open TMVS folder")) ShellExecuteW(nullptr, L"open", log::dataDir().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                          if (ImGui::IsItemHovered()) ImGui::SetTooltip("The photos and the F12 captures.");
                          ImGui::TextDisabled("Clips: the Clips tab. Videos: next to the game's.");
                          return false;
                      }});
    panels.erase(std::remove_if(panels.begin(), panels.end(), [](const PanelDef& p) { return p.rows <= 0.0f; }), panels.end());
    return panelColumns(panels, 380.0f);
}

// TMVS 2.0 as Horizon modules: the Upscaling module's page (Render scale and FSR, also without the shaders).
bool drawUpscalingPage(Config&, Settings& s, const Names&) {
    pageTitle("Upscaling", "The game drawn at a lower resolution and brought back up with AMD FSR 1.");
    std::vector<PanelDef> panels;
    panels.push_back({"Upscaling", 5.0f, [&s] {
                          bool l = drawKey(s, "RenderScale");
                          l |= drawKey(s, "FsrSharpness");
                          if (s.renderScale >= 0.99f) ImGui::TextDisabled("Off at 1.00: the full resolution.");
                          else if (!s.gameHdr) ImGui::TextWrapped("Needs Game HDR (TM Vibrant Shaders, Settings, Game integration).");
                          else if (!modules::on(modules::kShaders) || !s.enabled) ImGui::TextDisabled("Without the shaders: the game's own image, scaled with FSR.");
                          else ImGui::TextDisabled("The shaders run at the lower resolution too.");
                          ImGui::TextDisabled("Photos, F12 and the video export use the full resolution.");
                          return l;
                      }});
    return panelColumns(panels, 380.0f);
}

/// --- Horizon's Stadium theme: the frame around a page -----------------------------------------

namespace {

// The TMVS module's pages in Horizon's menu, in the order of its tabs: Stadium's round tabs.
const int kModulePages[] = {kShaders, kCustomize, kStudio, kMaps, kPerformance, kMisc, kSettings, kAbout};

bool isModulePage(int id) {
    for (int page : kModulePages)
        if (page == id) return true;
    return false;
}

// The pages made of settings rows: Stadium shows the help panel on their right.
bool hasHelp(int id) {
    return id == kCustomize || id == kStudio || id == kPerformance || id == kSettings || id == kVideo || id == pages::kCaptureSettings ||
           id == pages::kUpscaling;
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
int roundTabs(const std::vector<const PageDef*>& list, int active) {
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
        const PageDef& page = *list[i];
        const ImVec2 a(x0 + tabW * i, p.y), b(a.x + tabW, p.y + tabH);
        ImGui::SetCursorScreenPos(a);
        ImGui::PushID(page.id);
        const bool clicked = ImGui::InvisibleButton("tab", ImVec2(tabW, tabH));
        const bool hovered = ImGui::IsItemHovered();
        ImGui::PopID();
        if (clicked) picked = page.id;
        if (hovered) ImGui::SetTooltip(labels ? "%s" : "%s: %s", labels ? pageHint(page) : pageTitle(page), pageHint(page));
        const bool on = page.id == active;
        if (on || hovered) dl->AddRectFilled(a, b, rgba(255, 255, 255, on ? 0.14f : 0.07f));
        const ImVec2 c(std::floor(a.x + tabW * 0.5f), std::floor(a.y + 12.0f * s + ring * 0.5f));
        if (on) dl->AddCircleFilled(c, ring * 0.5f, rgba(255, 255, 255, 1.0f), 40);
        else dl->AddCircle(c, ring * 0.5f - stroke * 0.5f, rgba(255, 255, 255, hovered ? 1.0f : 0.85f), 40, stroke);
        pageIcon(dl, page.id, c, ring * 0.444f, on ? rgba(8, 16, 19, 1.0f) : rgba(255, 255, 255, 1.0f));
        if (labels) {
            const std::string text = upper(pageTitle(page));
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

// The round tabs on a page in Horizon's menu: the TMVS module's pages. Returns the page to show: the host's tab, or
// the one picked here. Host::selectPage switches the host's own panel (ABI 1.9); without it the page changes
// inside the host's tab until the host shows another one (or this page was away).
int stadiumTabs(int hostId) {
    static int s_hostId = -1, s_shown = -1, s_frame = -10;
    const int frame = ImGui::GetFrameCount();
    if (hostId != s_hostId || frame - s_frame > 1) s_shown = hostId;
    s_hostId = hostId;
    s_frame = frame;
    std::vector<const PageDef*> list;
    for (int id : kModulePages) {
        const PageDef* page = findPage(id);
        if (page && pageShown(*page)) list.push_back(page);
    }
    if (list.empty()) return hostId;
    const int picked = roundTabs(list, s_shown);
    if (picked >= 0 && picked != s_shown && !(g_host->selectPage && g_host->selectPage(picked))) s_shown = picked;
    return s_shown;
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
    const int group = any ? costGroupOf(g_help.key.c_str()) : -1;
    char cost[96] = "";
    int level = 0;
    if (group >= 0) {
        const PassTimings* timings = g_host->timings;
        if (!timings) {
            snprintf(cost, sizeof(cost), "Not measured in this game.");
        } else if (timings->total() <= 0.0f) {
            snprintf(cost, sizeof(cost), "Measuring...");
        } else {
            const float ms = groupTime(timings, group);
            if (ms < 0.005f) {
                snprintf(cost, sizeof(cost), "Off right now.");
            } else {
                level = ms < 0.25f ? 1 : ms < 0.6f ? 2 : ms < 1.2f ? 3 : 4;
                snprintf(cost, sizeof(cost), "%.2f ms now at %.0fp", ms, ImGui::GetIO().DisplaySize.y);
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
        dl->AddText(sf, sf->FontSize, ImVec2(x, y), themeColour(g_theme.muted), cost);
    }
    ImGui::Dummy(ImVec2(w, h));
}

// Stadium: the page over the game. The blurred game (Theme::blur) under a dark tint, from here (or the window's
// top) to its bottom (the host's tabs above stay as they are); without the blur, the tint alone.
void glass(bool fromTop) {
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    const float y = fromTop ? window->Pos.y : std::max(window->Pos.y, ImGui::GetCursorScreenPos().y - 4.0f * g_scale);
    const ImVec2 a(window->Pos.x, y), b(window->Pos.x + window->Size.x, window->Pos.y + window->Size.y);
    if (b.y <= a.y) return;
    ImDrawList* dl = window->DrawList;
    dl->PushClipRect(a, b, false);
    if (g_theme.blur) {
        const ImVec2 d = ImGui::GetIO().DisplaySize;
        dl->AddImage(g_theme.blur, a, b, ImVec2(a.x / d.x, a.y / d.y), ImVec2(b.x / d.x, b.y / d.y));
    }
    dl->AddRectFilled(a, b, g_theme.tint.w > 0.0f ? themeColour(g_theme.tint) : rgba(6, 12, 16, 0.62f));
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
    const float outerRoom = g_room;
    g_room = 0.0f; // the child's own width
    body();
    g_room = outerRoom;
    ImGui::EndChild();
    ImGui::PopID();
    g_help.shown = false;
    ImGui::SameLine(0.0f, gap);
    ImGui::BeginGroup();
    ImGui::Dummy(ImVec2(0.0f, 4.0f * s));
    helpPanel(panelW, title, hint);
    ImGui::EndGroup();
}

// One page for the host: ours, or one of the module pages only Horizon shows.
void drawHostPage(int id, Config& config) {
    bool (*hostPage)(Config&, Settings&, const Names&) = nullptr;
    const char* title = nullptr;
    const char* hint = nullptr;
    if (id == pages::kCaptureSettings) {
        hostPage = drawCaptureSettings;
        title = "Capture", hint = "Photo mode and the folders.";
    } else if (id == pages::kUpscaling) {
        hostPage = drawUpscalingPage;
        title = "Upscaling", hint = "The game at a lower resolution, brought back up with FSR.";
    }
    const PageDef* page = hostPage ? nullptr : findPage(id);
    if (!hostPage && !page) return;
    if (page) title = pageTitle(*page), hint = pageHint(*page);
    withHelp(id, title, hint, [&] {
        if (hostPage) {
            ImGui::PushItemWidth(std::min(ImGui::GetContentRegionAvail().x * 0.55f, 360.0f * g_scale));
            const bool look = hostPage(config, config.settings, config.presetNames());
            ImGui::PopItemWidth();
            if (look) lookEdited(config, config.settings);
        } else {
            drawPageBody(*page, config, config.settings, config.presetNames());
        }
    });
}

} // namespace

// What drawPageForHost changes for its draw, kept so abortHostDraw can put it back.
struct HostDraw {
    bool active = false;
    ImFont* title = nullptr;
    float scale = 1.0f;
} g_hostDraw;

void abortHostDraw() {
    if (!g_hostDraw.active) return;
    g_fontTitle = g_hostDraw.title;
    g_scale = g_hostDraw.scale;
    g_room = 0.0f;
    g_theme = Theme();
    g_accent = kOrange;
    g_help.shown = false;
    g_inWindow = false;
    g_host = nullptr;
    g_hostDraw.active = false;
}

bool drawPageForHost(int id, const Host& host, ImFont* titleFont) {
    g_host = &host;
    // The headings in the host's own title font (or its current one): a font of our atlas can't be drawn
    // into the host's draw lists by ImDrawList::AddText (it samples the host's font texture: garbled).
    ImFont* const ownTitle = g_fontTitle;
    const float ownScale = g_scale;
    g_hostDraw.active = true;
    g_hostDraw.title = ownTitle;
    g_hostDraw.scale = ownScale;
    g_fontTitle = titleFont ? titleFont : ImGui::GetFont();
    // Horizon's sizes (ABI 1.4): its scale includes the player's content scale (80-125 %), its fonts
    // are built for it; our sizes follow so the page matches the menu around it.
    if (host.uiScale > 0.0f) g_scale = std::clamp(host.uiScale, 0.5f, 3.0f);
    g_room = host.uiRoom > 0.0f ? host.uiRoom : 0.0f;
    // Horizon's theme (ABI 1.8): its accent and shapes; an older host keeps our look.
    g_theme = host.theme;
    g_accent = themed() ? g_theme.accent : kOrange;
    Config& config = Config::get();
    const PageDef* page = findPage(id);
    const bool shown = id == pages::kCaptureSettings || id == pages::kUpscaling || (page && pageShown(*page));
    if (shown) {
        g_inWindow = true; // the host's tab names it: no heading of ours
        int showId = id;
        if (stadium()) {
            glass(false);
            if (isModulePage(id)) showId = stadiumTabs(id);
        }
        drawHostPage(showId, config);
        g_inWindow = false;
    }
    g_fontTitle = ownTitle;
    g_scale = ownScale;
    g_room = 0.0f;
    g_theme = Theme();
    g_accent = kOrange;
    g_help.shown = false;
    g_host = nullptr;
    g_hostDraw.active = false;
    return shown;
}

bool pinnedWindows() {
    for (const auto& entry : Config::get().menuWindows) {
        if (windowKept(entry.second)) return true;
    }
    return false;
}

bool consumeReloadRequest() {
    const bool requested = g_reloadRequested;
    g_reloadRequested = false;
    return requested;
}

void drawSplitBar(const std::string& mine, std::string& other, float position, bool mineLeft, const std::string& note, float bottom) {
    Config& config = Config::get();
    const ImVec2 size = ImGui::GetIO().DisplaySize;
    const float x = position * size.x, y = size.y - bottom * g_scale, pad = 8.0f * g_scale;
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoNav |
                                   ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove;
    const char* kGame = "The game's image";
    // Your side.
    ImGui::SetNextWindowPos(ImVec2(mineLeft ? x - pad : x + pad, y), ImGuiCond_Always, ImVec2(mineLeft ? 1.0f : 0.0f, 1.0f));
    ImGui::SetNextWindowBgAlpha(0.6f);
    ImGui::Begin("##splitMine", nullptr, flags | ImGuiWindowFlags_NoInputs);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(mine.c_str());
    ImGui::End();
    // The other side.
    const std::vector<std::string> names = config.presetNames();
    float widest = ImGui::CalcTextSize(kGame).x;
    for (const std::string& name : names) widest = std::max(widest, ImGui::CalcTextSize(name.c_str()).x);
    ImGui::SetNextWindowPos(ImVec2(mineLeft ? x + pad : x - pad, y), ImGuiCond_Always, ImVec2(mineLeft ? 0.0f : 1.0f, 1.0f));
    ImGui::SetNextWindowBgAlpha(0.6f);
    ImGui::Begin("##splitOther", nullptr, flags);
    if (!note.empty()) ImGui::TextDisabled("%s", note.c_str());
    ImGui::SetNextItemWidth(widest + ImGui::GetFrameHeight() + ImGui::GetStyle().FramePadding.x * 2.0f);
    if (ImGui::BeginCombo("##splitOtherList", other.empty() ? kGame : other.c_str(), ImGuiComboFlags_HeightLarge)) {
        if (ImGui::Selectable(kGame, other.empty())) other.clear();
        for (const std::string& name : names) {
            if (ImGui::Selectable(name.c_str(), other == name)) other = name;
        }
        ImGui::EndCombo();
    }
    ImGui::End();
}

} // namespace menu
} // namespace tmshaders
