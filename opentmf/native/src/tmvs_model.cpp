// src/config.cpp and the menu's field rules (src/menu.cpp) for OpenTMF. Line numbers in comments are of those files.
#include "tmvs_model.h"

#include "files.h"

#include <algorithm>
#include <cctype>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>

namespace fs = std::filesystem;

namespace tmvs {

namespace {

bool same(const char* a, const char* b) { return !strcmp(a, b); }
bool starts(const char* a, const char* prefix) { return !strncmp(a, prefix, strlen(prefix)); }

int icmp(const std::string& a, const std::string& b) {
    for (size_t i = 0;; i++) {
        const int x = i < a.size() ? tolower(static_cast<unsigned char>(a[i])) : -1;
        const int y = i < b.size() ? tolower(static_cast<unsigned char>(b[i])) : -1;
        if (x != y) return x < y ? -1 : 1;
        if (x < 0) return 0;
    }
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    return s;
}

int width(const FieldDef& f) { return f.kind == kColor ? 3 : 1; }

void copyField(Look& to, const Look& from, int i) {
    for (int c = 0; c < 3; c++) to.v[i][c] = from.v[i][c];
}

const char* const kPresetNames[kPresetCount] = {"Vibrant", "Realistic", "Golden Hour", "Dreamy", "Neon", "Horizon", "Aurora", "Competition",
                                                "Performance", "Rainy", "Replay Cinema", "Storm", "Snowstorm", "Horror", "Night"};

// applyPreset (config.cpp:1659): the installation's settings stay, the rest is the preset's (no Intensity).
void applyPreset(Look& s, int preset) {
    for (int i = 0; i < kFieldCount; i++) {
        if (kFields[i].kept) continue;
        for (int c = 0; c < 3; c++) s.v[i][c] = kPresetRaw[preset][i][c];
    }
}

// applyPreset + applyIntensity.
void applyPresetAt(Look& s, int preset, Intensity level) {
    for (int i = 0; i < kFieldCount; i++) {
        if (kFields[i].kept) continue;
        for (int c = 0; c < 3; c++) s.v[i][c] = kPresetValues[preset][static_cast<int>(level)][i][c];
    }
}

float clampTo(const FieldDef& f, float v) {
    if (!std::isfinite(v)) return f.min;
    return v < f.min ? f.min : (v > f.max ? f.max : v);
}

// sameValue (config.cpp:683)
bool sameValue(const FieldDef& f, const Look& a, const Look& b, int i) {
    if (f.kind == kBool || f.kind == kInt) return a.v[i][0] == b.v[i][0];
    for (int c = 0; c < width(f); c++) {
        if (fabsf(a.v[i][c] - b.v[i][c]) > 5e-4f) return false;
    }
    return true;
}

bool sameExactly(const FieldDef& f, const Look& a, const Look& b, int i) {
    for (int c = 0; c < width(f); c++) {
        if (a.v[i][c] != b.v[i][c]) return false;
    }
    return true;
}

// parseValue (config.cpp:704): a map's value, clamped.
void parseValue(const FieldDef& f, const std::string& value, Look& s, int i) {
    switch (f.kind) {
        case kBool: s.v[i][0] = atoi(value.c_str()) != 0 ? 1.0f : 0.0f; break;
        case kInt: s.v[i][0] = static_cast<float>(static_cast<int>(clampTo(f, static_cast<float>(atoi(value.c_str()))))); break;
        case kColor: {
            float c[3] = {};
            if (sscanf(value.c_str(), "%f,%f,%f", &c[0], &c[1], &c[2]) != 3) break;
            if (!std::isfinite(c[0]) || !std::isfinite(c[1]) || !std::isfinite(c[2])) break;
            for (int k = 0; k < 3; k++) s.v[i][k] = c[k] < 0.0f ? 0.0f : (c[k] > 1.0f ? 1.0f : c[k]);
            break;
        }
        default: {
            const float v = static_cast<float>(atof(value.c_str()));
            if (std::isfinite(v)) s.v[i][0] = clampTo(f, v);
            break;
        }
    }
}

// readFields (config.cpp:607) from a preset file's [Preset].
void readFields(Look& s, const IniFile& ini, const char* section, bool includeSystem) {
    for (int i = 0; i < kFieldCount; i++) {
        const FieldDef& f = kFields[i];
        if (!includeSystem && isSystemField(f)) continue;
        if (const std::string* value = ini.find(section, f.key)) parseStored(f, *value, s.v[i]);
    }
    // A file from before SMAA (FXAA, no SMAA) keeps its FXAA: SMAA is only the new default.
    if (ini.find(section, "FXAA") && !ini.find(section, "SMAA")) s[F_SMAA] = 0.0f;
}

// --- Compact map tags (config.cpp:736-915) ----------------------------------------------------------------------------
const char* const kTagKeys[] = {
    "AOStrength", "AORadius", "ShadowStrength", "ShadowLength", "LongShadows", "LongShadowRange", "NeonLight",
    "GlobalIllumination", "SunLight", "AmbientTint", "SunColor", "GameSunColor", "SkyColor", "SunElevation", "SunAzimuth",
    "SkyMode", "SkyNight", "NightDepth", "SkyRotation", "SkyBrightness", "CloudAmount", "StarAmount", "SkyEffectSize", "PlanetSize",
    "PlanetType", "PlanetView", "PlanetAzimuth", "PlanetElevation", "VolumetricClouds", "CloudCoverage", "CloudHeight",
    "SkyEnhance", "SunGlow", "FogDensity", "FogHeightFalloff", "FogSunScatter", "GodRays", "VolumetricLight", "GodRayDecay",
    "Bloom", "BloomRadius", "HighlightBoost", "LensFlare", "ChromaticAberration", "Vignette", "FilmGrain", "Exposure",
    "AutoExposure", "Contrast", "Saturation", "Vibrance", "Temperature", "Tint", "Lift", "Gamma", "Gain", "SplitToning",
    "Wetness", "Rain", "Snow", "SnowCover", "Puddles", "Lightning", "LensDrops", "WaterSurfaces", "Reflections",
    "GrassDetail", "MowingStripes", "Wind", "Spray", "MotionBlur", "DepthOfField", "FocusDistance", "BokehSize", "FXAA",
    "TAA", "Sharpen", "Quality", "BlackHoleAzimuth", "BlackHoleElevation", "AuroraSpeed", "ReflectionBlur",
    "WeatherShelter", "HazeDistance", "BorderGlow", "DofAutofocus", "LampGlare", "LampHaze", "LampSkyHalos", "Floodlights",
    "SMAA", "WaterSplash", "WaterClarity", "CarHeadlights",
    "CarHeadlightRange", "CarHeadlightBeam",
};
constexpr int kTagKeyCount = static_cast<int>(sizeof(kTagKeys) / sizeof(kTagKeys[0]));
constexpr unsigned char kTagVersion = 1;
const char kBase64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

int fieldByKeyNoCase(const char* key) {
    for (int i = 0; i < kFieldCount; i++) {
        if (!icmp(kFields[i].key, key)) return i;
    }
    return -1;
}

unsigned char quantize(float v, float lo, float hi) {
    const float t = hi > lo ? (v - lo) / (hi - lo) : 0.0f;
    return static_cast<unsigned char>(lroundf((t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t)) * 255.0f));
}

float dequantize(unsigned char q, float lo, float hi) { return lo + (hi - lo) * (q / 255.0f); }

std::string encodeBase64(const std::vector<unsigned char>& bytes) {
    std::string out;
    for (size_t i = 0; i < bytes.size(); i += 3) {
        const unsigned v = (bytes[i] << 16) | ((i + 1 < bytes.size() ? bytes[i + 1] : 0) << 8) | (i + 2 < bytes.size() ? bytes[i + 2] : 0);
        const size_t chars = i + 2 < bytes.size() ? 4 : (i + 1 < bytes.size() ? 3 : 2);
        for (size_t k = 0; k < chars; k++) out += kBase64[(v >> (18 - 6 * k)) & 63];
    }
    return out;
}

bool decodeBase64(const std::string& text, std::vector<unsigned char>& bytes) {
    unsigned v = 0;
    int bits = 0;
    for (char ch : text) {
        const char* at = strchr(kBase64, ch);
        if (!at || !ch) return false;
        v = (v << 6) | static_cast<unsigned>(at - kBase64);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            bytes.push_back(static_cast<unsigned char>((v >> bits) & 0xff));
        }
    }
    return true;
}

std::string compactTag(int presetIndex, const Look& base, const Look& s) {
    std::vector<unsigned char> bytes = {kTagVersion, static_cast<unsigned char>(presetIndex)};
    for (int k = 0; k < kTagKeyCount; k++) {
        const int i = fieldIndex(kTagKeys[k]);
        if (i < 0) continue;
        const FieldDef& f = kFields[i];
        if (isSystemField(f) || sameValue(f, base, s, i)) continue;
        bytes.push_back(static_cast<unsigned char>(k));
        switch (f.kind) {
            case kBool: bytes.push_back(s.v[i][0] != 0.0f ? 1 : 0); break;
            case kInt: bytes.push_back(static_cast<unsigned char>(static_cast<int>(s.v[i][0]) - static_cast<int>(f.min))); break;
            case kColor:
                for (int c = 0; c < 3; c++) bytes.push_back(quantize(s.v[i][c], 0.0f, 1.0f));
                break;
            default: bytes.push_back(quantize(s.v[i][0], f.min, f.max)); break;
        }
    }
    return "[TMVS:" + encodeBase64(bytes) + "]";
}

bool lookFromCompact(const std::string& text, Look& look, std::string& base) {
    std::vector<unsigned char> b;
    if (!decodeBase64(text, b) || b.size() < 2 || b[0] != kTagVersion) return false;
    base = b[1] < kPresetCount ? kPresetNames[b[1]] : "Vibrant";
    applyPreset(look, builtInIndex(base) < 0 ? 0 : builtInIndex(base));
    for (size_t i = 2; i < b.size();) {
        const size_t k = b[i++];
        if (k >= static_cast<size_t>(kTagKeyCount)) return true; // a newer setting: the rest can't be read
        const int fi = fieldIndex(kTagKeys[k]);
        if (fi < 0) return true;
        const FieldDef& f = kFields[fi];
        const size_t need = f.kind == kColor ? 3 : 1;
        if (i + need > b.size()) return true;
        if (!isSystemField(f)) {
            switch (f.kind) {
                case kBool: look.v[fi][0] = b[i] != 0 ? 1.0f : 0.0f; break;
                case kInt: look.v[fi][0] = clampTo(f, f.min + b[i]); break;
                case kColor:
                    for (int c = 0; c < 3; c++) look.v[fi][c] = dequantize(b[i + c], 0.0f, 1.0f);
                    break;
                default: look.v[fi][0] = dequantize(b[i], f.min, f.max); break;
            }
        }
        i += need;
    }
    return true;
}

// config.cpp:851
bool lookFromComments(const std::string& comments, Look& look, std::string& base) {
    const std::string low = lower(comments);
    const size_t compact = low.find("[tmvs:");
    if (compact != std::string::npos) {
        const size_t end = comments.find(']', compact);
        std::string code;
        for (size_t i = compact + 6; end != std::string::npos && i < end; i++) {
            if (!isspace(static_cast<unsigned char>(comments[i]))) code += comments[i];
        }
        if (end != std::string::npos && lookFromCompact(code, look, base)) return true;
    }
    const size_t at = low.find("[tmvs]");
    if (at == std::string::npos) return false;
    const size_t start = at + 6;
    const size_t end = comments.find_first_of("\r\n", at);
    const std::string line = comments.substr(start, end == std::string::npos ? std::string::npos : end - start);
    std::vector<std::pair<std::string, std::string>> pairs;
    size_t i = 0;
    while (i < line.size()) {
        while (i < line.size() && (isspace(static_cast<unsigned char>(line[i])) || line[i] == ';')) i++;
        const size_t from = i;
        while (i < line.size() && !isspace(static_cast<unsigned char>(line[i])) && line[i] != ';') i++;
        const std::string token = line.substr(from, i - from);
        const size_t eq = token.find('=');
        if (eq != std::string::npos && eq > 0) pairs.emplace_back(token.substr(0, eq), token.substr(eq + 1));
    }
    base = "Vibrant";
    for (const auto& kv : pairs) {
        if (icmp(kv.first, "Preset") != 0) continue;
        std::string name = kv.second;
        for (char& ch : name) {
            if (ch == '_') ch = ' ';
        }
        const int index = builtInIndex(name);
        if (index >= 0) base = kPresetNames[index];
    }
    applyPreset(look, builtInIndex(base));
    for (const auto& kv : pairs) {
        for (int k = 0; k < kFieldCount; k++) {
            if (!icmp(kv.first, kFields[k].key) && !isSystemField(kFields[k])) parseValue(kFields[k], kv.second, look, k);
        }
    }
    return true;
}

// --- Share codes (config.cpp:917-1270) --------------------------------------------------------------------------------
constexpr size_t kShareMaxBody = 12000;
constexpr size_t kShareMaxText = 1u << 20;

std::string shortestFloat(float v) {
    char text[40];
    for (int digits = 1; digits <= 9; digits++) {
        snprintf(text, sizeof(text), "%.*g", digits, static_cast<double>(v));
        if (strtof(text, nullptr) == v) break;
    }
    return text;
}

bool finiteFloats(const FieldDef& f, const Look& s, int i) {
    if (f.kind == kBool || f.kind == kInt) return true;
    for (int c = 0; c < width(f); c++) {
        if (!std::isfinite(s.v[i][c])) return false;
    }
    return true;
}

bool wholeFloat(const std::string& text, float& out) {
    if (text.empty() || text.size() > 24) return false;
    char* end = nullptr;
    const double v = strtod(text.c_str(), &end);
    if (end != text.c_str() + text.size() || !std::isfinite(v) || fabs(v) > 1e9) return false;
    out = static_cast<float>(v);
    return true;
}

bool shareValue(const FieldDef& f, const std::string& value, Look& s, int i, bool& clamped) {
    clamped = false;
    switch (f.kind) {
        case kBool:
            if (value != "0" && value != "1") return false;
            s.v[i][0] = value == "1" ? 1.0f : 0.0f;
            return true;
        case kInt: {
            float v;
            if (!wholeFloat(value, v) || v != floorf(v)) return false;
            const float c = clampTo(f, v);
            clamped = c != v;
            s.v[i][0] = static_cast<float>(static_cast<int>(c));
            return true;
        }
        case kColor: {
            float c[3];
            size_t from = 0;
            for (int k = 0; k < 3; k++) {
                const size_t comma = value.find(',', from);
                if ((k < 2) != (comma != std::string::npos)) return false;
                if (!wholeFloat(value.substr(from, comma == std::string::npos ? std::string::npos : comma - from), c[k])) return false;
                from = comma + 1;
            }
            for (int k = 0; k < 3; k++) {
                const float v = c[k] < f.min ? f.min : (c[k] > f.max ? f.max : c[k]);
                clamped |= v != c[k];
                s.v[i][k] = v;
            }
            return true;
        }
        default: {
            float v;
            if (!wholeFloat(value, v)) return false;
            const float c = clampTo(f, v);
            clamped = c != v;
            s.v[i][0] = c;
            return true;
        }
    }
}

void resetLookFields(Look& s) {
    const Look defaults = shareCodeBase();
    for (int i = 0; i < kFieldCount; i++) {
        if (kFields[i].line != 0 && !isSystemField(kFields[i])) copyField(s, defaults, i);
    }
}

std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && isspace(static_cast<unsigned char>(s[a]))) a++;
    while (b > a && isspace(static_cast<unsigned char>(s[b - 1]))) b--;
    return s.substr(a, b - a);
}

} // namespace

// --- Fields -----------------------------------------------------------------------------------------------------------

Look defaultLook() {
    Look s;
    for (int i = 0; i < kFieldCount; i++) {
        for (int c = 0; c < 3; c++) s.v[i][c] = kFields[i].def[c];
    }
    return s;
}

const char* intensityName(Intensity level) {
    switch (level) {
        case Intensity::Low: return "Low";
        case Intensity::Medium: return "Medium";
        case Intensity::High: return "High";
        case Intensity::Extreme: return "Extreme";
        default: return "?";
    }
}

const char* intensitySlug(Intensity level) {
    switch (level) {
        case Intensity::Low: return "low";
        case Intensity::Medium: return "medium";
        case Intensity::High: return "high";
        default: return "extreme";
    }
}

const char* moodName(Mood mood) {
    switch (mood) {
        case Mood::Day: return "Day";
        case Mood::Dusk: return "Sunrise / Sunset";
        case Mood::Night: return "Night";
        default: return "Unknown";
    }
}

Mood moodFromHost(const char* mood) {
    if (!mood) return Mood::Unknown;
    if (!icmp(mood, "Day")) return Mood::Day;
    if (!icmp(mood, "Sunrise") || !icmp(mood, "Sunset")) return Mood::Dusk;
    if (!icmp(mood, "Night")) return Mood::Night;
    return Mood::Unknown;
}

int fieldIndex(const char* key) {
    for (int i = 0; i < kFieldCount; i++) {
        if (same(kFields[i].key, key)) return i;
    }
    return -1;
}

bool isSystemField(const FieldDef& f) {
    const char* k = f.key;
    return same(k, "NeonTrail") || starts(k, "Trail") || same(k, "DisableGameMSAA") || same(k, "ReadableGameDepth") || same(k, "AutoQuality") ||
           same(k, "DisableGameFX") || same(k, "GameMaterials") || same(k, "TargetFPS") || same(k, "WeatherSound") || same(k, "CinematicOnlyInReplays") ||
           starts(k, "Video") || same(k, "TAAJitter") || same(k, "AntiAliasing") || starts(k, "MSAA") || same(k, "TextureFiltering") ||
           same(k, "RoadSheenFix") || same(k, "ViewDistance") || same(k, "BlockDetail") || same(k, "GrassReach") || (starts(k, "TAA") && !same(k, "TAA")) ||
           same(k, "GameNight") || same(k, "EngineMoon") || same(k, "GameSkyClouds") || same(k, "CleanHighlights") || same(k, "GameHdr") ||
           same(k, "EngineLights") || same(k, "CasterShadows") || same(k, "CasterAlphaTest") || same(k, "ShadowFilter") || same(k, "CleanWater") ||
           same(k, "WaterFarReflections") || same(k, "SharpWaterMirror") || same(k, "OverlapFix") || same(k, "EvenBlockLight") || same(k, "RealisticClouds") || same(k, "GameGBuffer") || same(k, "GameLight") ||
           same(k, "ShadeMenuBars") || same(k, "RenderScale") || same(k, "FsrSharpness") || starts(k, "Legacy") || starts(k, "Vr") || starts(k, "Ghost");
}

bool isMachineSetting(const FieldDef& f) {
    const char* k = f.key;
    return same(k, "NeonTrail") || starts(k, "Trail") || same(k, "AutoQuality") || same(k, "TargetFPS") || same(k, "DisableGameMSAA") ||
           same(k, "ReadableGameDepth") || same(k, "DisableGameFX") || same(k, "GameMaterials") || same(k, "WeatherSound") || same(k, "CinematicOnlyInReplays") ||
           starts(k, "Video") || same(k, "TAAJitter") || same(k, "AntiAliasing") || starts(k, "MSAA") || same(k, "ViewDistance") || same(k, "BlockDetail") ||
           same(k, "GrassReach") || (starts(k, "TAA") && !same(k, "TAA")) || same(k, "GameNight") || same(k, "EngineMoon") || same(k, "GameSkyClouds") ||
           same(k, "CleanHighlights") || same(k, "GameHdr") || same(k, "EngineLights") || same(k, "CasterShadows") || same(k, "CasterAlphaTest") ||
           same(k, "CleanWater") || same(k, "WaterFarReflections") || same(k, "SharpWaterMirror") || same(k, "OverlapFix") || same(k, "EvenBlockLight") || same(k, "RealisticClouds") || same(k, "GameGBuffer") ||
           same(k, "GameLight") || same(k, "ShadeMenuBars") || same(k, "RenderScale") || same(k, "FsrSharpness") || starts(k, "Legacy") ||
           starts(k, "Vr") || starts(k, "Ghost");
}

bool legacyAntiAliasingField(const FieldDef& f) { return same(f.key, "FXAA") || same(f.key, "SMAA") || starts(f.key, "TAA"); }

bool hiddenFromMenu(const FieldDef& f) { return same(f.key, "GameLight") || legacyAntiAliasingField(f); }

bool isRelevant(const FieldDef& f, const Look& s) {
    auto is = [&f](const char* key) { return same(f.key, key); };
    const int sky = s.i(F_SkyMode);
    if (is("SkyRotation")) return sky >= 2;
    if (is("MSAASamples")) return s.i(F_AntiAliasing) >= 1;
    if (is("CloudAmount")) return sky == 1;
    if (is("StarAmount")) return sky >= 1;
    if (is("SkyBrightness")) return sky >= 1;
    if (is("SkyEnhance")) return sky == 0;
    if (is("SkyEffectSize")) return sky == 3 || sky == 4 || sky == 5;
    if (is("NightDepth")) return sky >= 2 && sky <= 4;
    if (is("BlackHoleAzimuth") || is("BlackHoleElevation")) return (sky == 3 || sky == 5) && s[F_SkyEffectSize] > 0.0f;
    if (is("AuroraSpeed")) return sky == 4;
    if (is("PlanetType")) return sky == 2 || sky == 3 || sky == 5;
    if (is("PlanetSize")) return (sky == 2 || sky == 3 || sky == 5) && s[F_PlanetSize] > 0.0f;
    if (is("PlanetAzimuth") || is("PlanetElevation")) return (sky == 3 || sky == 5) && s[F_PlanetSize] > 0.0f;
    if (is("PlanetView")) return sky == 5 && s[F_PlanetSize] > 0.0f;
    if (is("CloudCoverage") || is("CloudHeight")) return s[F_VolumetricClouds] > 0.0f;
    if (is("LongShadowRange") || is("LongShadowQuality")) return s[F_LongShadows] > 0.0f;
    if (is("ShadowFilter")) return s[F_LongShadows] > 0.0f || s[F_ShadowStrength] > 0.0f;
    if (is("ShadowLength")) return s[F_ShadowStrength] > 0.0f;
    if (is("GodRayDecay")) return s[F_GodRays] > 0.0f;
    if (is("Puddles")) return s[F_Wetness] > 0.0f;
    if (is("Spray")) return s[F_Wetness] > 0.0f || s[F_SnowCover] > 0.0f;
    if (is("LensDrops")) return s[F_Rain] > 0.0f || s[F_Snow] > 0.0f;
    if (is("ReflectionBlur")) return s[F_Reflections] > 0.0f;
    if (is("WaterFarReflections")) return s.on(F_CleanWater) && s[F_WaterSurfaces] > 0.0f;
    // TrackMania 2 only (it has no Water setting): OpenTMF has WaterSurfaces, as Nations/United.
    if (is("WaterClarity")) return false;
    if (is("CarHeadlightRange") || is("CarHeadlightBeam")) return s[F_CarHeadlights] > 0.0f;
    if (is("FocusDistance") || is("BokehSize")) return s[F_DepthOfField] > 0.0f;
    if (is("DofAutofocus")) return s[F_DepthOfField] > 0.0f && s[F_FocusDistance] <= 0.0f;
    const bool mp4 = s.i(F_VideoCodec) >= 1;
    if (is("VideoQuality")) return mp4 && s[F_VideoBitrate] <= 0.0f;
    if (is("Video10Bit")) return s.i(F_VideoCodec) >= 2;
    if (is("VideoEncoder") || is("VideoBitrate") || is("VideoAspect") || is("VideoOwnFrames")) return mp4;
    if (is("VideoFfmpegPreset")) return mp4 && s.i(F_VideoEncoder) == 1;
    if (is("VideoShutter") || is("VideoLensDof") || is("VideoGrain")) return mp4 && s.on(F_VideoOwnFrames);
    if (is("VideoHdr")) return mp4;
    if (is("VideoSoundRender")) return mp4;
    if (is("VideoHdrPeak") || is("VideoHdrWhite")) return s.i(F_VideoCodec) >= 2 && s.on(F_Video10Bit) && s.on(F_VideoOwnFrames) && s.on(F_VideoHdr);
    if (is("TargetFPS")) return s.on(F_AutoQuality);
    if (is("FsrSharpness")) return s[F_RenderScale] < 0.99f;
    if (is("Sharpen")) return s[F_RenderScale] >= 0.99f;
    if (is("TAAJitter") || is("TAAOverlayFix") || is("TAANoFXAA") || is("TAARawSamples") || is("TAASharpen") || is("TAACrisp")) return s.on(F_TAA);
    if (is("SMAA")) return s.on(F_FXAA);
    if (starts(f.key, "Trail")) return s[F_NeonTrail] > 0.0f;
    if (is("WeatherSound")) return s[F_Rain] > 0.0f || s[F_Lightning] > 0.0f || s[F_Snow] > 0.0f;
    if (is("SunAzimuth")) return s[F_SunElevation] >= 0.0f;
    return true;
}

void applySkyDefaults(Look& s, int sky) {
    if (sky == 3 || sky == 5) {
        s[F_SkyEffectSize] = 3.0f;
        s[F_GodRays] = 1.35f;
        s[F_GodRayDecay] = 0.9f;
        if (s[F_PlanetSize] <= 0.0f) s[F_PlanetSize] = 1.0f;
        if (sky == 5) {
            s[F_PlanetView] = 1.0f;
            s[F_SkyNight] = 0.5f;
        }
    } else if (sky == 2) {
        s[F_SkyNight] = 0.5f;
        s[F_SkyBrightness] = 1.0f;
        s[F_Reflections] = 1.1f;
    } else if (sky == 4) {
        s[F_SkyRotation] = 150.0f;
    }
}

void applyOnTheRings(Look& s) {
    s[F_SkyEffectSize] = 4.5f;
    s[F_PlanetSize] = 1.15f;
    s[F_PlanetAzimuth] = 20.0f;
    s[F_PlanetElevation] = -4.0f;
    s[F_SkyRotation] = 150.0f;
    s[F_BlackHoleElevation] = 25.0f;
    s[F_SkyNight] = 0.5f;
}

bool differsFromBase(const FieldDef& f, const Look& s, const Look& base) {
    const int i = static_cast<int>(&f - kFields);
    if (same(f.key, "PlanetType") && (s[F_PlanetSize] > 0.0f) != (base[F_PlanetSize] > 0.0f)) return true;
    if (f.kind == kFloat || f.kind == kColor) {
        for (int c = 0; c < width(f); c++) {
            const float x = s.v[i][c], y = base.v[i][c];
            if (fabsf(x - y) > 1e-4f * (fabsf(y) + 1.0f)) return true;
        }
        return false;
    }
    return s.v[i][0] != base.v[i][0];
}

void applyAntiAliasing(Look& s) {
    s[F_TAA] = 0.0f;
    s[F_TAAJitter] = 0.0f;
    s[F_TAARawSamples] = 0.0f;
    s[F_TAANoFXAA] = 1.0f;
    s[F_TAAOverlayFix] = 1.0f;
    s[F_TAASharpen] = 0.5f;
    s[F_TAACrisp] = 0.0f;
    s[F_FXAA] = s.i(F_AntiAliasing) >= 1 ? 1.0f : 0.0f;
    s[F_SMAA] = 1.0f;
}

int builtInIndex(const std::string& name) {
    for (int i = 0; i < kPresetCount; i++) {
        if (!icmp(name, kPresetNames[i])) return i;
    }
    if (!icmp(name, "Rainy Day")) return 9; // renamed in 1.3
    return -1;
}

bool isBuiltIn(const std::string& name) {
    for (int i = 0; i < kPresetCount; i++) {
        if (!icmp(name, kPresetNames[i])) return true;
    }
    return !icmp(name, kCustomPreset);
}

std::string sanitizeName(const std::string& name) {
    std::string out;
    for (char ch : name) {
        if (strchr("\\/:*?\"<>|", ch) || static_cast<unsigned char>(ch) < 32) continue;
        out += ch;
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '.')) out.pop_back();
    while (!out.empty() && out.front() == ' ') out.erase(out.begin());
    return cutUtf8(out, 40); // half a character is no file name on Windows and no setting for the host
}

const char* tipFor(const char* key) {
    const int i = fieldIndex(key);
    if (i >= 0) return kFields[i].tip;
    for (int k = 0; k < kOtherTipCount; k++) {
        if (same(kOtherTips[k][0], key)) return kOtherTips[k][1];
    }
    return nullptr;
}

std::string formatValue(const FieldDef& f, const float* v) {
    char text[96];
    if (f.kind == kBool) snprintf(text, sizeof(text), "%d", v[0] != 0.0f ? 1 : 0);
    else if (f.kind == kInt) snprintf(text, sizeof(text), "%d", static_cast<int>(v[0]));
    else if (f.kind == kColor) snprintf(text, sizeof(text), "%.3f,%.3f,%.3f", v[0], v[1], v[2]);
    else snprintf(text, sizeof(text), "%.4f", v[0]);
    return text;
}

bool parseStored(const FieldDef& f, const std::string& text, float* v) {
    if (f.kind == kBool) {
        v[0] = atoi(text.c_str()) != 0 ? 1.0f : 0.0f;
    } else if (f.kind == kInt) {
        v[0] = static_cast<float>(atoi(text.c_str()));
    } else if (f.kind == kColor) {
        float c[3] = {};
        if (sscanf(text.c_str(), "%f,%f,%f", &c[0], &c[1], &c[2]) != 3 || !std::isfinite(c[0]) || !std::isfinite(c[1]) || !std::isfinite(c[2])) return false;
        for (int k = 0; k < 3; k++) v[k] = c[k];
    } else {
        const float x = static_cast<float>(atof(text.c_str()));
        if (!std::isfinite(x)) return false;
        v[0] = x;
    }
    return true;
}

// --- Share codes -------------------------------------------------------------------------------------------------------

Look shareCodeBase() {
    Look s = defaultLook();
    s[F_Sharpen] = 0.35f; // the default until 1.4
    s[F_TAA] = 1.0f;      // the default until 2.0
    return s;
}

std::string shareCodeFor(const Look& s) {
    const Look defaults = shareCodeBase();
    std::string text = "V=1";
    for (int i = 0; i < kFieldCount; i++) {
        const FieldDef& f = kFields[i];
        if (f.line == 0) continue; // SkyColorDrop: no ini key in TMVS, so no share code key either
        if (isSystemField(f) || sameExactly(f, s, defaults, i) || !finiteFloats(f, s, i)) continue;
        text += ';';
        text += f.key;
        text += '=';
        switch (f.kind) {
            case kBool: text += s.v[i][0] != 0.0f ? "1" : "0"; break;
            case kInt: text += std::to_string(static_cast<int>(s.v[i][0])); break;
            case kColor:
                for (int c = 0; c < 3; c++) text += (c ? "," : "") + shortestFloat(s.v[i][c]);
                break;
            default: text += shortestFloat(s.v[i][0]); break;
        }
    }
    return "TMVS1:" + encodeBase64(std::vector<unsigned char>(text.begin(), text.end()));
}

bool decodeShareCode(const std::string& text, Look& look, ShareStats& stats, std::string& error) {
    stats = ShareStats();
    error.clear();
    if (text.empty()) {
        error = "The clipboard is empty.";
        return false;
    }
    if (text.size() > kShareMaxText) {
        error = "The clipboard text is far too long for a share code.";
        return false;
    }
    const std::string low = lower(text);
    size_t body = std::string::npos;
    int version = 0;
    for (size_t at = low.find("tmvs"); at != std::string::npos; at = low.find("tmvs", at + 1)) {
        size_t i = at + 4;
        int v = 0, digits = 0;
        for (; i < low.size() && isdigit(static_cast<unsigned char>(low[i])) && digits < 4; i++, digits++) v = v * 10 + (low[i] - '0');
        if (digits && i < low.size() && low[i] == ':') {
            version = v;
            body = i + 1;
            break;
        }
    }
    if (body == std::string::npos) {
        error = "That is not a share code (it starts with TMVS1:).";
        return false;
    }
    if (version != 1) {
        error = "This code is from another version of the mod (TMVS" + std::to_string(version) + ", this one reads TMVS1).";
        return false;
    }
    std::string code;
    for (size_t i = body; i < text.size() && code.size() <= kShareMaxBody; i++) {
        const char ch = text[i];
        if (ch == '\r' || ch == '\n') continue;
        if (!ch || !strchr(kBase64, ch)) break;
        code += ch;
    }
    if (code.empty()) {
        error = "The code is empty.";
        return false;
    }
    if (code.size() > kShareMaxBody) {
        error = "The code is too long to be a share code.";
        return false;
    }
    std::vector<unsigned char> bytes;
    if (!decodeBase64(code, bytes) || bytes.empty()) {
        error = "The code is damaged (not valid Base64). Copy it again, all of it.";
        return false;
    }
    std::string data;
    for (unsigned char b : bytes) {
        if (b < 0x20 || b > 0x7e) {
            error = "The code is damaged (unreadable content). Copy it again, all of it.";
            return false;
        }
        data += static_cast<char>(b);
    }
    Look work = look;
    resetLookFields(work);
    std::vector<bool> seen(kFieldCount, false);
    bool marker = false;
    for (size_t i = 0; i <= data.size();) {
        size_t end = data.find(';', i);
        if (end == std::string::npos) end = data.size();
        const std::string token = data.substr(i, end - i);
        i = end + 1;
        if (token.empty()) continue;
        const size_t eq = token.find('=');
        const std::string key = token.substr(0, eq == std::string::npos ? token.size() : eq);
        const std::string value = eq == std::string::npos ? std::string() : token.substr(eq + 1);
        if (eq == std::string::npos || key.empty()) {
            stats.unknown++;
            continue;
        }
        if (!icmp(key, "V")) {
            marker = true;
            continue;
        }
        const int fi = fieldByKeyNoCase(key.c_str());
        if (fi < 0 || kFields[fi].line == 0 || isSystemField(kFields[fi])) {
            stats.unknown++;
            continue;
        }
        bool clamped = false;
        if (!shareValue(kFields[fi], value, work, fi, clamped)) {
            stats.invalid++;
            continue;
        }
        if (!seen[fi]) {
            seen[fi] = true;
            stats.applied++;
        }
        if (clamped) stats.clamped++;
    }
    if (!marker && stats.applied == 0) {
        error = "No setting I know in that code (" + std::to_string(stats.unknown + stats.invalid) + " unreadable). Copy it again, all of it.";
        return false;
    }
    look = work;
    return true;
}

std::string shareStatusLine(const ShareStats& stats) {
    std::string line = "Loaded " + std::to_string(stats.applied) + " settings";
    if (stats.unknown) line += ", " + std::to_string(stats.unknown) + " unknown ignored";
    if (stats.invalid) line += ", " + std::to_string(stats.invalid) + " unreadable ignored";
    if (stats.clamped) line += ", " + std::to_string(stats.clamped) + " out of range";
    return line;
}

// --- INI ----------------------------------------------------------------------------------------------------------------

namespace {

void appendUtf8(std::string& out, uint32_t c) {
    if (c < 0x80u) {
        out += static_cast<char>(c);
    } else if (c < 0x800u) {
        out += static_cast<char>(0xC0u | (c >> 6));
        out += static_cast<char>(0x80u | (c & 0x3Fu));
    } else if (c < 0x10000u) {
        out += static_cast<char>(0xE0u | (c >> 12));
        out += static_cast<char>(0x80u | ((c >> 6) & 0x3Fu));
        out += static_cast<char>(0x80u | (c & 0x3Fu));
    } else {
        out += static_cast<char>(0xF0u | (c >> 18));
        out += static_cast<char>(0x80u | ((c >> 12) & 0x3Fu));
        out += static_cast<char>(0x80u | ((c >> 6) & 0x3Fu));
        out += static_cast<char>(0x80u | (c & 0x3Fu));
    }
}

bool isUtf8(const std::string& s) {
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        const size_t more = c < 0x80 ? 0 : (c >= 0xC2 && c < 0xE0) ? 1 : (c >= 0xE0 && c < 0xF0) ? 2 : (c >= 0xF0 && c < 0xF5) ? 3 : 9;
        if (more == 9 || i + more >= s.size() + (more ? 0 : 1)) return false;
        for (size_t k = 1; k <= more; k++) {
            if ((static_cast<unsigned char>(s[i + k]) & 0xC0) != 0x80) return false;
        }
        i += more + 1;
    }
    return true;
}

// TMVS writes its preset files in Windows' code page, or UTF-16 when the file was that (inifile.cpp). OpenTMF reads
// UTF-8 only. true: s was not UTF-8 and now is.
bool toUtf8(std::string& s) {
    std::string out;
    if (s.size() >= 2 && static_cast<unsigned char>(s[0]) == 0xFF && static_cast<unsigned char>(s[1]) == 0xFE) {
        for (size_t i = 2; i + 1 < s.size(); i += 2) {
            auto unit = [&](size_t at) { return static_cast<uint32_t>(static_cast<unsigned char>(s[at]) | (static_cast<unsigned char>(s[at + 1]) << 8)); };
            uint32_t c = unit(i);
            if (c >= 0xD800u && c < 0xDC00u && i + 3 < s.size() && unit(i + 2) >= 0xDC00u && unit(i + 2) < 0xE000u) {
                c = 0x10000u + ((c - 0xD800u) << 10) + (unit(i + 2) - 0xDC00u);
                i += 2;
            } else if (c >= 0xD800u && c < 0xE000u) {
                c = '?';
            }
            if (c) appendUtf8(out, c);
        }
    } else if (!isUtf8(s)) {
        // 0x80..0x9F of code page 1252, the rest is Latin-1
        static const uint16_t kHigh[32] = {0x20AC, 0x81,   0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160,
                                           0x2039, 0x0152, 0x8D,   0x017D, 0x8F,   0x90,   0x2018, 0x2019, 0x201C, 0x201D, 0x2022,
                                           0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x9D,   0x017E, 0x0178};
        for (char ch : s) {
            const unsigned char c = static_cast<unsigned char>(ch);
            appendUtf8(out, c >= 0x80 && c < 0xA0 ? kHigh[c - 0x80] : c);
        }
    } else {
        return false;
    }
    s = out;
    return true;
}

// A preset file copied over from TMVS: OpenTMF can only load it as UTF-8.
void makeUtf8(const std::string& path) {
    std::ifstream in(pathOf(path), std::ios::binary);
    if (!in) return;
    std::string all((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (in.bad()) return;
    in.close();
    if (toUtf8(all)) replaceFile(path, all);
}

} // namespace

bool IniFile::read(const std::string& path) {
    sections.clear();
    std::ifstream in(pathOf(path), std::ios::binary);
    if (!in) return false;
    std::string all((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    toUtf8(all);
    std::istringstream text(all);
    std::string line, section;
    bool first = true;
    while (std::getline(text, line)) {
        if (first && line.size() >= 3 && static_cast<unsigned char>(line[0]) == 0xEF && static_cast<unsigned char>(line[1]) == 0xBB &&
            static_cast<unsigned char>(line[2]) == 0xBF)
            line.erase(0, 3);
        first = false;
        line = trim(line);
        if (line.empty() || line[0] == ';' || line[0] == '#') continue;
        if (line.front() == '[' && line.back() == ']') {
            section = trim(line.substr(1, line.size() - 2));
            continue;
        }
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        set(section.c_str(), trim(line.substr(0, eq)).c_str(), trim(line.substr(eq + 1)));
    }
    return true;
}

bool IniFile::write(const std::string& path) const {
    std::string out;
    for (const auto& s : sections) {
        out += "[" + s.first + "]\r\n";
        for (const auto& kv : s.second) out += kv.first + "=" + kv.second + "\r\n";
    }
    return replaceFile(path, out);
}

const std::string* IniFile::find(const char* section, const char* key) const {
    for (const auto& s : sections) {
        if (icmp(s.first, section) != 0) continue;
        for (const auto& kv : s.second) {
            if (!icmp(kv.first, key)) return &kv.second;
        }
    }
    return nullptr;
}

void IniFile::set(const char* section, const char* key, const std::string& value) {
    for (auto& s : sections) {
        if (icmp(s.first, section) != 0) continue;
        for (auto& kv : s.second) {
            if (!icmp(kv.first, key)) {
                kv.second = value;
                return;
            }
        }
        s.second.emplace_back(key, value);
        return;
    }
    sections.push_back({section, {{key, value}}});
}

void IniFile::erase(const char* section, const char* key) {
    for (auto& s : sections) {
        if (icmp(s.first, section) != 0) continue;
        s.second.erase(std::remove_if(s.second.begin(), s.second.end(), [key](const std::pair<std::string, std::string>& kv) { return !icmp(kv.first, key); }),
                       s.second.end());
    }
}

// --- Config -------------------------------------------------------------------------------------------------------------

Config::Config() {
    settings = defaultLook();
    applyPresetAt(settings, 0, intensity);
    m_baseline = settings;
}

std::vector<std::string> Config::presetNames() const {
    std::vector<std::string> names(kPresetNames, kPresetNames + kPresetCount);
    names.insert(names.end(), m_userPresets.begin(), m_userPresets.end());
    return names;
}

bool Config::isUserPreset(const std::string& name) const {
    for (const auto& user : m_userPresets) {
        if (user == name) return true;
    }
    return false;
}

void Config::scanUserPresets() {
    m_userPresets.clear();
    std::error_code ec;
    for (fs::directory_iterator it(pathOf(presetDir()), ec), end; !ec && it != end; it.increment(ec)) {
        const fs::path p = it->path();
#if defined(_WIN32)
        if (lower(p.extension().u8string()) != ".ini") continue; // string() throws on a name outside the code page
#else
        if (lower(p.extension().string()) != ".ini") continue;
#endif
#if defined(_WIN32)
        makeUtf8(p.u8string());
        const std::string name = p.stem().u8string();
#else
        makeUtf8(p.string());
        const std::string name = p.stem().string();
#endif
        if (!name.empty() && !isBuiltIn(name)) m_userPresets.push_back(name);
    }
    // FindFirstFile's order on NTFS: by name, case ignored.
    std::sort(m_userPresets.begin(), m_userPresets.end(), [](const std::string& a, const std::string& b) { return icmp(a, b) < 0; });
}

bool Config::namedSettings(const std::string& name, Look& out) const {
    for (int i = 0; i < kPresetCount; i++) {
        if (name == kPresetNames[i]) {
            applyPresetAt(out, i, intensity); // built-in presets only: yours stay as you saved them
            return true;
        }
    }
    if (!isUserPreset(name)) return false;
    applyPreset(out, 0); // anything the file doesn't set
    IniFile ini;
    ini.read(presetFile(name));
    readFields(out, ini, "Preset", false);
    return true;
}

bool Config::applyNamed(const std::string& name) {
    Look out = settings;
    if (!namedSettings(name, out)) return false;
    settings = out;
    m_baseline = out;
    m_basePreset = name;
    return true;
}

bool Config::selectPreset(const std::string& name) {
    if (!applyNamed(name)) return false;
    m_mapLook = false;
    preset = name;
    if (autoMood && rememberMoodPick && mood != Mood::Unknown) moodPreset[static_cast<int>(mood)] = name;
    else if (autoMood) notePick();
    markDirty();
    return true;
}

void Config::setIntensity(Intensity level) {
    if (level < Intensity::Low || level >= Intensity::Count || level == intensity) return;
    intensity = level;
    markDirty();
    if (m_mapLook || preset == kCustomPreset || isUserPreset(preset)) return;
    applyNamed(preset);
}

void Config::notePick() {
    manualPick = true;
    m_pickMap = m_openMap;
    m_moodRecheck = false;
}

bool Config::revertToBase() {
    if (m_basePreset == kMapLookPreset) {
        settings = m_baseline;
        preset = kMapLookPreset;
        markDirty();
        return true;
    }
    if (!applyNamed(m_basePreset)) return false;
    m_mapLook = false;
    preset = m_basePreset;
    markDirty();
    return true;
}

void Config::onMapOpen(const std::string& uid) {
    if (uid == m_openMap) return;
    m_openMap = uid;
    if (uid.empty() || !manualPick) return;
    if (m_pickMap.empty()) {
        m_pickMap = uid;
        return;
    }
    if (m_pickMap == uid) return;
    manualPick = false;
    m_pickMap.clear();
    m_moodRecheck = true;
    markDirty();
}

void Config::resumeMoodPresets() {
    if (!manualPick) return;
    manualPick = false;
    m_pickMap.clear();
    markDirty();
    if (m_mapLook || preset == kCustomPreset || !autoMood || mood == Mood::Unknown) return;
    const std::string& p = moodPreset[static_cast<int>(mood)];
    if (!p.empty() && p != preset && applyNamed(p)) preset = p;
}

void Config::onMoodDetected(Mood m) {
    if (m == Mood::Unknown || (m == mood && !m_moodRecheck)) return;
    m_moodRecheck = false;
    if (m != mood) {
        mood = m;
        markDirty();
    }
    if (m_mapLook || preset == kCustomPreset) return;
    if (manualPick) return;
    const std::string& p = moodPreset[static_cast<int>(m)];
    if (!autoMood || p.empty() || p == preset) return;
    if (applyNamed(p)) preset = p;
}

Look Config::ownSettings() const {
    if (!m_mapLook) return settings;
    Look own = m_ownSettings;
    for (int i = 0; i < kFieldCount; i++) {
        if (isSystemField(kFields[i])) copyField(own, settings, i);
    }
    return own;
}

void Config::leaveMapLook() {
    if (!m_mapLook) return;
    settings = ownSettings();
    preset = m_ownPreset;
    m_baseline = m_ownBaseline;
    m_basePreset = m_ownBasePreset;
    m_mapLook = false;
}

void Config::onMapComments(const std::string& comments) {
    m_mapComments = comments;
    Look look = m_mapLook ? ownSettings() : settings;
    std::string base;
    if (!useMapLooks || !lookFromComments(comments, look, base)) {
        leaveMapLook();
        return;
    }
    if (!m_mapLook) {
        m_ownSettings = settings;
        m_ownPreset = preset;
        m_ownBaseline = m_baseline;
        m_ownBasePreset = m_basePreset;
    }
    settings = look;
    m_baseline = look;
    m_basePreset = kMapLookPreset;
    preset = kMapLookPreset;
    m_mapLook = true;
    m_mapBase = base;
}

void Config::setUseMapLooks(bool use) {
    if (use == useMapLooks) return;
    useMapLooks = use;
    markDirty();
    if (use) onMapComments(m_mapComments);
    else leaveMapLook();
}

std::string Config::mapTag() const {
    int best = 0;
    size_t fewest = SIZE_MAX;
    for (int p = 0; p < kPresetCount; p++) {
        Look base = settings;
        applyPreset(base, p);
        size_t differing = 0;
        for (int i = 0; i < kFieldCount; i++) {
            if (kFields[i].line != 0 && !isSystemField(kFields[i]) && !sameValue(kFields[i], base, settings, i)) differing++;
        }
        if (differing < fewest) {
            fewest = differing;
            best = p;
        }
    }
    Look base = settings;
    applyPreset(base, best);
    return compactTag(best, base, settings); // kTagPresets is the preset order
}

namespace {
// config.cpp's: after the code's ], with the line breaks pasting puts into it. Without one (cut off or edited by hand)
// only its first piece goes: what follows is the author's text.
size_t compactTagEnd(const std::string& text, size_t from) {
    const auto codeEnd = [&](bool spaces) {
        size_t i = from;
        while (i < text.size() && (isalnum(static_cast<unsigned char>(text[i])) || text[i] == '-' || text[i] == '_' ||
                                   (spaces && isspace(static_cast<unsigned char>(text[i]))))) i++;
        return i;
    };
    const size_t closed = codeEnd(true);
    return closed < text.size() && text[closed] == ']' ? closed + 1 : codeEnd(false);
}
} // namespace

std::string Config::withMapTag(const std::string& comments, const std::string& tag) {
    std::string out = comments;
    std::string low = lower(out);
    size_t at;
    while ((at = low.find("[tmvs")) != std::string::npos) {
        const bool compact = at + 5 < low.size() && low[at + 5] == ':';
        size_t end = compact ? compactTagEnd(low, at + 6) : low.find_first_of("\r\n", at);
        if (end == std::string::npos) end = low.size();
        out.erase(at, end - at);
        low.erase(at, end - at);
    }
    while (!out.empty() && isspace(static_cast<unsigned char>(out.back()))) out.pop_back();
    return out.empty() ? tag : out + " " + tag;
}

bool Config::saveUserPreset(const std::string& requested, const std::string& description) {
    std::string name = sanitizeName(requested);
    if (name.empty() || isBuiltIn(name)) return false;
    std::error_code ec;
    // "sunny" where Windows and Android already have a "Sunny": the same file, so it keeps its name and its line.
    if (!isUserPreset(name)) {
        for (const std::string& user : m_userPresets) {
            if (!fs::equivalent(pathOf(presetFile(user)), pathOf(presetFile(name)), ec) || ec) continue;
            name = user;
            break;
        }
    }
    // The host's looks folder: a name that is a built-in look's file name would hide it (golden-hour).
    for (int i = 0; i < kPresetCount; i++) {
        if (!icmp(name, kBuiltIn[i].slug)) return false;
    }
    std::string keep = description;
    if (keep.empty() && isUserPreset(name)) {
        IniFile old;
        if (!old.read(presetFile(name)) && fs::exists(pathOf(presetFile(name)), ec)) return false; // its line would be lost
        if (const std::string* line = old.find("Info", "Description")) keep = *line;
    }
    IniFile ini;
    for (int i = 0; i < kFieldCount; i++) {
        const FieldDef& f = kFields[i];
        if (isSystemField(f) || f.line == 0) continue;
        ini.set("Preset", f.key, formatValue(f, settings.v[i]));
    }
    if (!keep.empty()) ini.set("Info", "Description", keep);
    if (!ini.write(presetFile(name))) return false;
    scanUserPresets();
    // A new preset gets its picture; saving changes keeps the one it has.
    if (!fs::exists(pathOf(presetPicture(name)), ec)) requestPicture(name);
    m_mapLook = false;
    preset = name;
    m_baseline = settings;
    m_basePreset = name;
    if (autoMood && rememberMoodPick && mood != Mood::Unknown) moodPreset[static_cast<int>(mood)] = name;
    else if (autoMood) notePick();
    markDirty();
    return true;
}

void Config::requestPicture(const std::string& name) {
    if (!isUserPreset(name)) return;
    m_pictureRequest = name;
    m_pictureAt = m_now;
}

// config.cpp:1498: the look glides to new values for a moment. Only that preset's own look, with the effects on: not
// another card's preview, not a preset picked meanwhile.
bool Config::pictureDue() const {
    return !m_pictureRequest.empty() && m_now - m_pictureAt >= 0.9 && enabled && preset == m_pictureRequest && previewPreset.empty();
}

void Config::deleteUserPreset(const std::string& name) {
    if (!isUserPreset(name)) return;
    if (m_pictureRequest == name) m_pictureRequest.clear();
    std::error_code ec;
    fs::remove(pathOf(presetFile(name)), ec);
    fs::remove(pathOf(presetPicture(name)), ec);
    scanUserPresets();
    if (preset == name) preset = kCustomPreset;
    forgetBase(name);
    for (auto& mp : moodPreset) {
        if (mp == name) mp.clear();
    }
    markDirty();
}

// The look stays as Custom, but there is nothing to go back to: Vibrant is its base from now on, as after a restart.
void Config::forgetBase(const std::string& name) {
    if (m_ownPreset == name) m_ownPreset = kCustomPreset;
    if (m_ownBasePreset == name) {
        m_ownBasePreset = kPresetNames[0];
        namedSettings(m_ownBasePreset, m_ownBaseline);
    }
    if (m_basePreset == name) {
        m_basePreset = kPresetNames[0];
        namedSettings(m_basePreset, m_baseline);
    }
}

std::string Config::presetDescription(const std::string& name) const {
    if (!isUserPreset(name)) return {};
    IniFile ini;
    ini.read(presetFile(name));
    const std::string* d = ini.find("Info", "Description");
    return d ? cutUtf8(*d, 255) : std::string();
}

void Config::setPresetDescription(const std::string& name, const std::string& description) {
    if (!isUserPreset(name)) return;
    std::string line;
    for (char ch : description) line += (ch == '\r' || ch == '\n' || ch == '\t') ? ' ' : ch;
    line = cutUtf8(line, 140);
    IniFile ini;
    if (!ini.read(presetFile(name))) return; // written now, it would hold this line and no setting
    if (line.empty()) ini.erase("Info", "Description");
    else ini.set("Info", "Description", line);
    ini.write(presetFile(name));
}

void Config::lookEdited() {
    preset = kCustomPreset;
    for (int i = 0; i < kFieldCount; i++) {
        const FieldDef& f = kFields[i];
        if (f.line != 0 && !isMachineSetting(f) && differsFromBase(f, settings, m_baseline)) return;
    }
    preset = m_basePreset; // every setting reset by hand: it is the preset again
}

bool Config::applyShareCode(const std::string& text, std::string& message) {
    Look look = settings;
    ShareStats stats;
    if (!decodeShareCode(text, look, stats, message)) return false;
    int best = 0;
    size_t fewest = SIZE_MAX;
    for (int p = 0; p < kPresetCount; p++) {
        Look base = look;
        applyPresetAt(base, p, intensity);
        size_t differing = 0;
        for (int i = 0; i < kFieldCount; i++) {
            if (!isSystemField(kFields[i]) && kFields[i].line != 0 && !sameExactly(kFields[i], base, look, i)) differing++;
        }
        if (differing < fewest) {
            fewest = differing;
            best = p;
        }
    }
    const std::string base = kPresetNames[best];
    if (fewest == 0) {
        selectPreset(base);
    } else {
        Look baseline = look;
        applyPresetAt(baseline, best, intensity);
        settings = look;
        m_baseline = baseline;
        m_basePreset = base;
        preset = kCustomPreset;
        m_mapLook = false;
        markDirty();
    }
    message = shareStatusLine(stats);
    return true;
}

Look Config::shownLook() const {
    if (previewPreset.empty() || previewPreset == preset) {
        m_previewName.clear();
        return settings;
    }
    Look l = settings;
    if (!isUserPreset(previewPreset)) return namedSettings(previewPreset, l) ? l : settings;
    // Asked for every frame while the pointer rests on the card: the file is read once.
    if (m_previewName != previewPreset) {
        m_previewFile.read(presetFile(previewPreset));
        m_previewName = previewPreset;
    }
    applyPreset(l, 0);
    readFields(l, m_previewFile, "Preset", false);
    return l;
}

std::string Config::shownLookName() const {
    std::string name = previewPreset;
    if (name.empty()) {
        name = m_mapLook ? m_mapBase : (preset == kCustomPreset ? m_basePreset : preset);
        if (name == kMapLookPreset) name = m_mapBase;
    }
    const int b = builtInIndex(name);
    if (b >= 0) return kBuiltIn[b].slug;
    if (isUserPreset(name)) return name;
    return kBuiltIn[0].slug;
}

float Config::value(const char* key, float fallback) const {
    for (const auto& kv : m_values) {
        if (kv.first == key) return kv.second;
    }
    std::string text;
    float v = fallback;
    if (m_store && m_store->get(key, text) && !text.empty()) {
        const float x = static_cast<float>(atof(text.c_str()));
        if (std::isfinite(x)) v = x;
    }
    m_values.emplace_back(key, v);
    return v;
}

std::string Config::text(const char* key) const {
    for (const auto& kv : m_texts) {
        if (kv.first == key) return kv.second;
    }
    std::string v;
    if (!m_store || !m_store->get(key, v)) v.clear();
    m_texts.emplace_back(key, v);
    return v;
}

void Config::setText(const char* key, const std::string& v) {
    if (text(key) == v) return;
    for (auto& kv : m_texts) {
        if (kv.first == key) kv.second = v;
    }
    markDirty();
}

void Config::setValue(const char* key, float v) {
    value(key, v);
    for (auto& kv : m_values) {
        if (kv.first == key) {
            if (kv.second != v) markDirty();
            kv.second = v;
            return;
        }
    }
    m_values.emplace_back(key, v);
    markDirty();
}

// --- Saved settings: TMVS' settings.ini keys as "General.<Key>" and "Settings.<Key>" (config.cpp:2254-2600) ------------

namespace {

const char* const kMoodKeys[] = {"General.PresetDay", "General.PresetDusk", "General.PresetNight"};

std::string presetFromText(const std::string& text, const std::string& fallback) {
    if (text.empty()) return fallback;
    if (isdigit(static_cast<unsigned char>(text[0]))) {
        const int i = atoi(text.c_str());
        // Index 10 was "Custom" before more presets were added.
        if (i >= 10 || i >= kPresetCount) return kCustomPreset;
        return i >= 0 ? kPresetNames[i] : fallback;
    }
    if (!icmp(text, "Keep")) return {};
    if (!icmp(text, "Neon Night")) return "Neon";
    if (!icmp(text, "Event Horizon")) return "Horizon";
    if (!icmp(text, "Thunderstorm")) return "Storm";
    if (!icmp(text, "Cinematic")) return "Realistic";
    if (!icmp(text, "Rainy Day")) return "Rainy";
    return text;
}

int intOf(Store& store, const char* key, int fallback) {
    std::string t;
    return store.get(key, t) && !t.empty() ? atoi(t.c_str()) : fallback;
}

float floatOf(Store& store, const char* key, float fallback) {
    std::string t;
    if (!store.get(key, t) || t.empty()) return fallback;
    const float v = static_cast<float>(atof(t.c_str()));
    return std::isfinite(v) ? v : fallback;
}

} // namespace

namespace {
// The installation's settings are held to what they can be (config.cpp:2379-2465); the look's own values are read as they are.
void clampSystem(Look& s) {
    auto reset = [&s](FieldId id, float lo, float hi, float fallback) { // out of range: the default
        if (s[id] < lo || s[id] > hi) s[id] = fallback;
    };
    auto hold = [&s](FieldId id, float lo, float hi) { s[id] = std::clamp(s[id], lo, hi); };
    reset(F_EngineMoon, 0, 2, 1);
    reset(F_VideoCodec, 1, 3, 1); // no 0: OpenTMF has no "Game's AVI"
    s[F_AntiAliasing] = s[F_AntiAliasing] > 0.0f ? 1.0f : 0.0f;
    hold(F_VideoQuality, 0, 100);
    hold(F_VideoEncoder, 0, 1);
    hold(F_VideoFfmpegPreset, 0, 2);
    hold(F_VideoShutter, 45, 360);
    hold(F_VideoGrain, 0, 1);
    hold(F_VideoAspect, 0, 2);
    hold(F_VideoHdrPeak, 400, 4000);
    hold(F_VideoHdrWhite, 100, 400);
    hold(F_MSAASamples, 0, 8);
    hold(F_TextureFiltering, 0, 16);
    hold(F_RoadSheenFix, 0, 1);
    hold(F_ViewDistance, 0, 4);
    hold(F_BlockDetail, 0, 4);
    hold(F_GrassReach, 0, 3);
    hold(F_RenderScale, 0.5f, 1);
    hold(F_FsrSharpness, 0, 1);
}
} // namespace

void Config::load(Store& store) {
    m_folder = store.dataFolder();
    m_store = &store;
    scanUserPresets();
    std::string text;
    preset = presetFromText(store.get("General.Preset", text) ? text : std::string(), "Vibrant");
    autoMood = intOf(store, "General.AutoMoodPresets", 1) != 0;
    const int level = intOf(store, "General.Intensity", 1);
    intensity = level >= 0 && level < static_cast<int>(Intensity::Count) ? static_cast<Intensity>(level) : Intensity::Medium;
    useMapLooks = intOf(store, "General.UseMapLooks", 1) != 0;
    hoverPreview = intOf(store, "General.HoverPreview", 1) != 0;
    checkUpdates = intOf(store, "General.CheckForUpdates", 1) != 0;
    lutFile = store.get("General.Lut", text) ? text : std::string();
    lutAmount = std::clamp(floatOf(store, "General.LutAmount", 1.0f), 0.0f, 1.0f);
    rememberMoodPick = intOf(store, "General.RememberMoodPick", 0) != 0;
    manualPick = intOf(store, "General.ManualPick", 0) != 0;
    for (int i = 0; i < 3; i++) {
        if (store.get(kMoodKeys[i], text)) moodPreset[i] = presetFromText(text, moodPreset[i]);
    }
    const int lastMood = intOf(store, "General.LastMood", -1);
    mood = lastMood >= 0 && lastMood < 3 ? static_cast<Mood>(lastMood) : Mood::Unknown;
    enabled = intOf(store, "General.Enabled", 1) != 0;

    // The installation's settings (read one by one in TMVS, with these defaults).
    settings = defaultLook();
    for (int i = 0; i < kFieldCount; i++) {
        const FieldDef& f = kFields[i];
        if (!isSystemField(f)) continue;
        const std::string key = std::string("Settings.") + f.key;
        if (store.get(key.c_str(), text)) parseStored(f, text, settings.v[i]);
    }
    // Anti-aliasing from before the one choice: On with TAA or FXAA. The ghost's colour from before its switch.
    if (!store.get("Settings.AntiAliasing", text) && (store.get("Settings.TAA", text) || store.get("Settings.FXAA", text)))
        settings[F_AntiAliasing] = intOf(store, "Settings.TAA", 0) || intOf(store, "Settings.FXAA", 0) ? 1.0f : 0.0f;
    if (!store.get("Settings.GhostTint", text)) {
        const bool had = store.get("Settings.GhostColor", text) && !text.empty();
        const float* c = settings.v[F_GhostColor];
        const bool white = c[0] >= 0.999f && c[1] >= 0.999f && c[2] >= 0.999f;
        settings[F_GhostTint] = had && !white && settings[F_GhostVisibility] > 0.0f ? 1.0f : 0.0f;
        if (had && (white || settings[F_GhostVisibility] <= 0.0f)) {
            const Look defaults = defaultLook();
            for (int k = 0; k < 3; k++) settings.v[F_GhostColor][k] = defaults.v[F_GhostColor][k];
            settings[F_GhostVisibility] = defaults[F_GhostVisibility];
        }
    }
    clampSystem(settings);
    if (preset == kCustomPreset) {
        m_basePreset = presetFromText(store.get("General.BasePreset", text) ? text : std::string(), "Vibrant");
        applyPreset(settings, 0);
        m_baseline = settings;
        if (!namedSettings(m_basePreset, m_baseline)) m_basePreset = "Vibrant";
        settings = m_baseline;
        for (int i = 0; i < kFieldCount; i++) {
            const FieldDef& f = kFields[i];
            if (isSystemField(f)) continue;
            const std::string key = std::string("Settings.") + f.key;
            if (store.get(key.c_str(), text)) parseStored(f, text, settings.v[i]);
        }
        // A file from before SMAA keeps its FXAA (config.cpp readFields).
        if (store.get("Settings.FXAA", text) && !store.get("Settings.SMAA", text)) settings[F_SMAA] = 0.0f;
    } else if (!applyNamed(preset)) {
        preset = "Vibrant";
        applyNamed(preset);
    }
    m_values.clear();
    m_texts.clear();
    m_written.clear();
    m_dirty = false;
}

void Config::save(Store& store) {
    std::vector<std::pair<std::string, std::string>> all;
    auto put = [&all](const std::string& key, const std::string& value) { all.emplace_back(key, value); };
    const Look own = ownSettings();
    put("General.Preset", m_mapLook ? m_ownPreset : preset);
    put("General.BasePreset", m_mapLook ? m_ownBasePreset : m_basePreset);
    put("General.AutoMoodPresets", autoMood ? "1" : "0");
    put("General.Intensity", std::to_string(static_cast<int>(intensity)));
    put("General.UseMapLooks", useMapLooks ? "1" : "0");
    put("General.HoverPreview", hoverPreview ? "1" : "0");
    put("General.CheckForUpdates", checkUpdates ? "1" : "0");
    put("General.Lut", lutFile);
    char amount[32];
    snprintf(amount, sizeof(amount), "%.2f", lutAmount);
    put("General.LutAmount", amount);
    put("General.RememberMoodPick", rememberMoodPick ? "1" : "0");
    put("General.ManualPick", manualPick ? "1" : "0");
    for (int i = 0; i < 3; i++) put(kMoodKeys[i], moodPreset[i].empty() ? "Keep" : moodPreset[i]);
    put("General.LastMood", std::to_string(static_cast<int>(mood)));
    put("General.Enabled", enabled ? "1" : "0");
    for (int i = 0; i < kFieldCount; i++) put(std::string("Settings.") + kFields[i].key, formatValue(kFields[i], own.v[i]));
    for (const auto& kv : m_values) {
        char v[48];
        // Whole numbers as TMVS writes them (OpenTMF reads ResourcePacks.* as whole numbers).
        if (kv.second == std::floor(kv.second) && std::fabs(kv.second) < 1e6f) snprintf(v, sizeof(v), "%d", static_cast<int>(kv.second));
        else snprintf(v, sizeof(v), "%.4f", kv.second);
        put(kv.first, v);
    }
    for (const auto& kv : m_texts) {
        std::string stored;
        if (!kv.second.empty() || (store.get(kv.first.c_str(), stored) && !stored.empty())) put(kv.first, kv.second); // "" clears it
    }
    for (const auto& kv : all) {
        bool unchanged = false;
        for (const auto& w : m_written) {
            if (w.first == kv.first) {
                unchanged = w.second == kv.second;
                break;
            }
        }
        if (!unchanged) store.set(kv.first.c_str(), kv.second);
    }
    m_written = all;
    m_dirty = false;
}

void Config::markDirty() {
    if (!m_dirty) m_dirtySince = m_now;
    m_dirty = true;
}

void Config::tick(Store& store, double now) {
    m_now = now;
    if (m_dirty && now - m_dirtySince > 1.5) save(store);
}

} // namespace tmvs
