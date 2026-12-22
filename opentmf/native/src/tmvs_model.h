// The TMVS menu's state for OpenTMF: src/config.cpp's Config ported without Win32 (presets, Intensity, presets per map
// type and picks, your own presets, share codes, Author's Shaders). No ImGui here: the tests drive it directly.
#pragma once

#include <string>
#include <utility>
#include <vector>

#include "tmvs_tables.h"

namespace tmvs {

// Every field's value; bools and ints as floats (0/1, whole numbers), colours in all three.
struct Look {
    float v[kFieldCount][3] = {};
    float& operator[](FieldId f) { return v[f][0]; }
    float operator[](FieldId f) const { return v[f][0]; }
    bool on(FieldId f) const { return v[f][0] != 0.0f; }
    int i(FieldId f) const { return static_cast<int>(v[f][0]); }
};

Look defaultLook(); // src/settings.h's Settings()

enum class Intensity { Low, Medium, High, Extreme, Count };
enum class Mood { Day, Dusk, Night, Count, Unknown = -1 };

const char* intensityName(Intensity level);
const char* intensitySlug(Intensity level); // the pack's level names: low, medium, high, extreme
const char* moodName(Mood mood);
Mood moodFromHost(const char* mood); // OtmfMapInfo.mood: Sunrise and Sunset are Dusk (config.cpp kMoodKeys)

constexpr const char* kCustomPreset = "Custom";
constexpr const char* kMapLookPreset = "Author's Shader";

int fieldIndex(const char* key); // -1: none
bool isSystemField(const FieldDef& f);    // config.cpp:597
bool isMachineSetting(const FieldDef& f); // menu.cpp:281
bool legacyAntiAliasingField(const FieldDef& f);
bool hiddenFromMenu(const FieldDef& f);   // menu.cpp:66-71 (GameLight, FXAA, SMAA, TAA*)
bool isRelevant(const FieldDef& f, const Look& s); // menu.cpp:293
void applySkyDefaults(Look& s, int sky);  // menu.cpp:351
void applyOnTheRings(Look& s);            // menu.cpp:372
bool differsFromBase(const FieldDef& f, const Look& s, const Look& base); // menu.cpp:387
void applyAntiAliasing(Look& s);          // settings.h:262 (the copy the frame renders with)
int builtInIndex(const std::string& name);
bool isBuiltIn(const std::string& name);
std::string sanitizeName(const std::string& name); // config.cpp:658
const char* tipFor(const char* key);      // menu.cpp tooltipFor, nullptr: none
std::string formatValue(const FieldDef& f, const float* v); // the ini form (config.cpp writeFields)
bool parseStored(const FieldDef& f, const std::string& text, float* v); // the ini form back (config.cpp readFields)

// Where the state is kept: the plugin's settings (OpenTMF: <data>/plugins/settings/tmvs-look.json) and its data folder.
class Store {
public:
    virtual ~Store() = default;
    virtual bool get(const char* key, std::string& out) = 0;
    virtual void set(const char* key, const std::string& value) = 0;
    virtual std::string dataFolder() = 0; // without a trailing separator
};

struct ShareStats {
    int applied = 0, unknown = 0, invalid = 0, clamped = 0;
};
Look shareCodeBase(); // config.cpp:1006
std::string shareCodeFor(const Look& s);
bool decodeShareCode(const std::string& text, Look& look, ShareStats& stats, std::string& error);
std::string shareStatusLine(const ShareStats& stats);

// Minimal INI for preset files ([Preset] Key=Value, [Info] Description=): TMVS' format and the host's looks.
struct IniFile {
    std::vector<std::pair<std::string, std::vector<std::pair<std::string, std::string>>>> sections;
    bool read(const std::string& path);
    bool write(const std::string& path) const;
    const std::string* find(const char* section, const char* key) const;
    void set(const char* section, const char* key, const std::string& value);
    void erase(const char* section, const char* key);
};

class Config {
public:
    // config.h's members, same names and defaults
    Look settings;
    std::string preset = "Vibrant";
    Intensity intensity = Intensity::Medium;
    bool autoMood = true;
    std::string moodPreset[3] = {"Vibrant", "Golden Hour", "Night"};
    bool rememberMoodPick = false;
    bool manualPick = false;
    bool useMapLooks = true;
    bool hoverPreview = true;
    bool checkUpdates = true;
    bool enabled = true; // Effects on / off (F7)
    Mood mood = Mood::Unknown;
    std::string previewPreset; // the card the pointer rests on (Live preview); not saved
    std::string lutFile;       // "" none
    float lutAmount = 1.0f;

    Config();
    void load(Store& store);
    void save(Store& store); // writes what changed since the last save
    void markDirty();
    bool dirty() const { return m_dirty; }
    void tick(Store& store, double now); // once a frame, now in seconds: saves 1.5 s after the first change (config.cpp:1639)

    std::vector<std::string> presetNames() const;
    const std::vector<std::string>& userPresets() const { return m_userPresets; }
    bool isUserPreset(const std::string& name) const;
    void rescanUserPresets() { scanUserPresets(); }
    std::string presetDir() const { return m_folder + "/looks"; }
    std::string presetFile(const std::string& name) const { return presetDir() + "/" + name + ".ini"; }
    std::string presetPicture(const std::string& name) const { return presetDir() + "/" + name + ".jpg"; }

    bool namedSettings(const std::string& name, Look& out) const;
    bool selectPreset(const std::string& name);
    void setIntensity(Intensity level);
    bool revertToBase();
    void onMapOpen(const std::string& uid);
    void onMoodDetected(Mood m);
    void resumeMoodPresets();
    void onMapComments(const std::string& comments);
    void setUseMapLooks(bool use);
    bool saveUserPreset(const std::string& name, const std::string& description = std::string());
    void deleteUserPreset(const std::string& name);
    // Its picture is taken from the game (config.cpp:1492): asked for here, taken by opentmf_main.cpp once the look has
    // been on for a moment.
    void requestPicture(const std::string& name);
    const std::string& pictureRequest() const { return m_pictureRequest; }
    bool pictureDue() const;
    void pictureTaken() { m_pictureRequest.clear(); }
    std::string presetDescription(const std::string& name) const;
    void setPresetDescription(const std::string& name, const std::string& description);
    void lookEdited(); // menu.cpp:3539: a setting of the look changed by hand

    std::string shareCode() const { return shareCodeFor(ownSettings()); }
    bool applyShareCode(const std::string& text, std::string& message);
    std::string mapTag() const;
    static std::string withMapTag(const std::string& comments, const std::string& tag);

    const Look& baseline() const { return m_baseline; }
    const std::string& basePreset() const { return m_basePreset; }
    bool mapLookActive() const { return m_mapLook; }
    Look ownSettings() const;

    // What the game shows: the preview's look while a card is hovered, else the settings.
    Look shownLook() const;
    // The look file the host gets for it: a built-in preset's slug, your preset's name, a map look's base preset.
    std::string shownLookName() const;

    // The machine settings of the other pages (photo mode, clips, misc, resource packs), saved under their key.
    float value(const char* key, float fallback) const;
    std::string text(const char* key) const; // the same for a text ("": none)
    void setText(const char* key, const std::string& v);
    void setValue(const char* key, float v);

    std::string folder() const { return m_folder; }

private:
    bool applyNamed(const std::string& name);
    void forgetBase(const std::string& name);
    void notePick();
    void leaveMapLook();
    void scanUserPresets();

    std::string m_folder;
    std::vector<std::string> m_userPresets;
    Look m_baseline;
    std::string m_basePreset = "Vibrant";
    std::string m_pickMap, m_openMap;
    std::string m_pictureRequest;
    double m_pictureAt = 0.0;
    bool m_moodRecheck = false;
    bool m_mapLook = false;
    std::string m_mapBase;
    Look m_ownSettings, m_ownBaseline;
    std::string m_ownPreset, m_ownBasePreset;
    std::string m_mapComments;
    mutable std::string m_previewName; // your preset under the pointer and its file, read once
    mutable IniFile m_previewFile;
    bool m_dirty = false;
    double m_dirtySince = 0.0, m_now = 0.0;
    mutable std::vector<std::pair<std::string, std::string>> m_texts;
    mutable std::vector<std::pair<std::string, float>> m_values; // read from the store when first asked
    Store* m_store = nullptr;
    std::vector<std::pair<std::string, std::string>> m_written; // what save() wrote last
};

} // namespace tmvs
