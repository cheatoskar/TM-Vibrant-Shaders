#pragma once
#include "settings.h"
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace tmshaders {
class IniFile;

enum class Preset : int {
    Vibrant = 0,     // Sildur's Vibrant style: saturated, warm sun, strong shafts
    Realistic,       // the game's own colours, only the light is new (was Cinematic until 1.1)
    GoldenHour,      // procedural clear sky, low warm sun, long shafts, warm film look
    Dreamy,          // soft pastel bloom, lifted shadows, pink/teal split toning
    Neon,            // starry night: day-for-night grading, glowing neon and floodlights
    Horizon,         // IterationT black hole over a dark, cold stadium
    Aurora,          // aurora borealis night, green-teal grade
    Competition,     // clarity first: AO + contact shadows, no haze or lens effects
    Performance,     // lighter passes for weak GPUs
    RainyDay,        // overcast, wet roads, puddles and falling rain
    ReplayCinema,    // film look with motion blur and depth of field for replays
    Storm,           // dark, overcast, pouring rain, soaked track, lightning
    Snowstorm,       // blizzard: driving snow, snow fields, white-out haze
    Horror,          // black night in thick fog: the car's headlights and a little lamp light
    Night,           // 2.0: a calm starry night to race in (the default night preset; no black hole)
    Custom,
    Count
};

const char* presetName(Preset preset);
void applyPreset(Settings& settings, Preset preset);

// Intensity (TMVS 2.0): how strong the built-in presets are. Players found the looks too strong to
// race with, and not everyone wants the black hole. Low is the smallest visible step from the plain
// game, Extreme the full look (each preset as tuned up to 1.7; the night presets a real night: very
// dark, the car's headlights on). The space skies (black hole, Ring World, the planet) only at Extreme.
// Your own presets, your changes (Custom) and the looks maps bring are never touched.
enum class Intensity : int { Low = 0, Medium, High, Extreme, Count };
const char* intensityName(Intensity level);
// A built-in preset's values at this level (after applyPreset with the same preset): below Extreme every
// effect toward neutral by one formula (k 0.2 / 0.5 / 0.78), then hand-set values per preset and level
// (Vibrant, Realistic, the weather and the night presets); the night presets also at Extreme.
void applyIntensity(Settings& settings, Preset preset, Intensity level);
// On the 2006 engine (ESWC, Sunrise, Original) on top of applyIntensity: the grade, haze and glow
// further from neutral per level (the light effects find little to work on there).
void applyLegacyIntensity(Settings& settings, Preset preset, Intensity level);

// Time of day of the loaded map, read from the colour of the game's sun light.
enum class Mood : int { Unknown = -1, Day = 0, Dusk, Night, Count };
const char* moodName(Mood mood);
Mood classifyMood(const float sunColor[3]);
// The mood of a map's time of day (0..1, the engine's decoration mood).
Mood moodOfDayTime(float dayTime);

// Describes one tunable for the INI file and the overlay.
struct Field {
    const char* key;
    const char* label;
    const char* category;
    enum Kind { Float, Bool, Color, Int } kind;
    size_t offset;
    float min;
    float max;
};
const std::vector<Field>& fields();

// Share codes: a look as one line of text ("TMVS1:..."), for Discord and the like. All of the
// look's settings (not the machine's) that differ from the Settings defaults, so a code reads the
// same in TrackMania Nations/United and TrackMania 2.
struct ShareStats {
    int applied = 0; // settings taken from the code
    int unknown = 0; // keys this version doesn't have (or machine settings): ignored
    int invalid = 0; // known keys with a value that can't be read: ignored
    int clamped = 0; // values outside the setting's range, moved into it
};
std::string shareCodeFor(const Settings& settings);
// What a TMVS1 code does not mention: the Settings defaults as they were when the format came out
// (Sharpen was 0.35 then, 0.8 since 1.4), so old codes keep their look and old versions read new ones.
Settings shareCodeBase();
// `look` comes in with your machine settings and leaves with the code's look on success; on
// failure it is untouched and `error` says why in a sentence for the menu.
bool decodeShareCode(const std::string& text, Settings& look, ShareStats& stats, std::string& error);
std::string shareStatusLine(const ShareStats& stats); // "Loaded 37 settings, 2 unknown ignored"
// The Windows clipboard as Unicode text. Reading refuses text of more than 1 MB.
bool copyTextToClipboard(const std::string& ascii);
bool textFromClipboard(std::string& text, std::string& error);

// Name of the state after the user changed a value by hand.
constexpr const char* kCustomPreset = "Custom";
// Name of the state while the look comes from the map's comments.
constexpr const char* kMapLookPreset = "Author's Shader";

class Config {
public:
    static Config& get();

    void load();
    void save();
    // Every change is written to settings.ini a moment later (call tick() once per frame).
    void markDirty();
    void tick();
    // TMVS 2.0 as Horizon modules (src/modules): the Shaders module is off or not loaded. The effects are
    // off as with F7 (settings.enabled false) while settings.ini keeps your own Enabled, and they come
    // back as they were when the block ends. Never set by the standalone DLL.
    void setShadersBlocked(bool blocked);
    bool shadersBlocked() const { return m_shadersBlocked; }
    // [General] SettingsVersion of the file read: 1 = written by 1.5 or older (no key), 2 = by 2.0.
    // The 2.0 files keep every 1.5 key with the same meaning (1.5 reads them as before; keys it doesn't
    // know are left alone), so taking a 1.5 file over is reading it. load() logs the first take-over.
    static constexpr int kSettingsVersion = 2;
    int settingsVersionRead() const { return m_settingsVersionRead; }

    Settings settings;
    std::string preset = "Vibrant"; // active preset name, kCustomPreset after manual changes
    bool showOverlay = false;
    // F8 menu: the page (0 shaders, 1 customize, 2 studio, 3 maps, 4 performance).
    int menuPage = 0;
    // F8 menu: a page in a window of its own ([Windows] in settings.ini), by the page's key
    // ("maps"). Positions and sizes are at menu scale 1 (the menu multiplies by its scale).
    struct MenuWindow {
        bool detached = false;
        bool minimized = false;
        bool keepOpen = false; // stays on screen when the menu is closed
        float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f; // w = 0: not placed yet
        int opacity = 100;                           // percent, 30..100
    };
    std::map<std::string, MenuWindow> menuWindows;
    int menuSections = 0;      // F8 menu: one bit per open section (all collapsed at first)
    bool hoverPreview = true;  // F8 menu: pointing at a preset shows it in the game
    bool menuFull = false;     // F8 menu over the whole screen (else the game stays in view on the right)
    // F8 menu's look, as Horizon Host's themes (HORIZON_THEME_*): 0 Stadium, 1 Exchange, 2 Classic (the menu before
    // the themes, the default). Inside Horizon's menu the pages follow the host's theme instead.
    int menuTheme = 2;
    bool checkUpdates = true;  // ask GitHub for a newer release when the game starts
    bool hideForHorizon = true; // F8 menu and its windows hidden while Horizon Host's menu is open
    // Photo mode (not in presets): on by itself with the free camera (cam 7), tiles per side
    // of a hi-res photo (2..4, ~0.84x the screen each), depth of field on the clicked point.
    bool photoAuto = false;
    bool photoHideHud = true;
    bool photoHideEditor = false; // photo mode hides the replay editor's panels (TMNF)
    bool photoHideCar = false; // photo mode leaves the cars out (TMNF)
    int photoTiles = 2;
    int keepCaptures = 20; // F12: the raw files of the newest 20 captures kept (0: all), capwriter::pruneCaptures
    float photoDof = 0.5f;
    bool mapFileNames = true; // photos and videos named after the map (else photo_001, video_...)
    bool splitPhotoLabels = true; // the compare split's names burnt into photos (TMNF)
    // Video page: the 100 Hz replay switch shows Make 100 Hz copy (src/smoothcopy.h; not in presets).
    bool videoSmoothReplay = false;
    // Colour look-up table on top of every preset: a .cube file in TMVS\luts ("" = none)
    // and how much of it (0..1).
    std::string lutFile;
    float lutAmount = 1.0f;
    // Resource packs (TrackMania Nations/United: the environment mods in
    // Skins\<Environment>\Mod), one choice per environment, used at every map load: "" the
    // map's own mod (the game's behaviour), "None", or a zip's file name. perMood: one choice
    // per map mood (day, sunset, night) instead of `all`. Machine settings ([ResourcePacks]).
    struct PackChoice {
        std::string all;
        std::string mood[static_cast<int>(Mood::Count)];
        bool perMood = false;
    };
    std::vector<std::pair<std::string, PackChoice>> packChoices; // by environment ("Stadium")
    bool packReplaceMapMod = true; // a chosen pack also replaces a map's own mod
    PackChoice& packChoice(const std::string& environment);
    const PackChoice* findPackChoice(const std::string& environment) const;
    // Another part's own section of settings.ini, written with the rest (the Misc page's [Misc]).
    void (*saveExtra)(IniFile& ini) = nullptr;
    // Picking a preset also makes it the one for this kind of map (day / sunset / night).
    bool rememberMoodPick = false;
    // [Debug] CopyGameTarget=0 (read only): during the MSAA depth copy another mod's hook behind ours (CenterSpeed)
    // is told the render target it gets during the game's own draw, not the copy's colourless one. Off: as before.
    bool copyGameTarget = true;
    // [Debug] CopyPastMods=0 (read only): our MSAA depth copies go through other mods' hooks as the game's
    // draws do (as before), instead of straight into d3d9.
    bool copyPastMods = true;
    // [Debug] LateCopy=0 (read only): the copy into the readable depth after the draw's call again (see hook.h).
    bool lateCopy = true;
    // [Debug] RoadHorizonDamp=0 (read only): RoadSheenFix leaves the road's reflection cube as it is.
    bool roadHorizonDamp = true;
    // The preset the menu points at: shown in the game until the pointer leaves (not saved).
    std::string previewPreset;
    // The pointed-at preset's values into `s` (its machine settings stay); false = none.
    bool previewSettings(Settings& s) const { return !previewPreset.empty() && namedSettings(previewPreset, s); }
    // The built-in preset shown (the pointed-at one, else the active one), -1 for yours, Custom or a map look.
    int builtInLook() const;
    // Any preset's values (for the menu's cost estimate); false = unknown name.
    bool presetSettings(const std::string& name, Settings& s) const { return namedSettings(name, s); }
    // When your preset's file was last written (zero for a built-in one or no file): a cached
    // copy of its values is stale when this changes.
    unsigned long long presetWritten(const std::string& name) const;

    // The current look as a share code, and a code applied as your unsaved look ("Custom" on top of
    // the built-in preset it is closest to; an exact copy of a built-in preset selects it). Nothing
    // saved is touched. false = `message` is the reason, else the status line.
    std::string shareCode() const;
    bool applyShareCode(const std::string& text, std::string& message);

    // Presets: the built-in ones, then the user's own (Documents\TrackMania\TMVS\presets\*.ini).
    std::vector<std::string> presetNames() const;
    const std::vector<std::string>& userPresets() const { return m_userPresets; }
    bool isUserPreset(const std::string& name) const;
    bool selectPreset(const std::string& name); // from the menu: also becomes the current mood's preset
    // Saves the current look under your name; `description` = a line about it for the menu
    // ("" keeps the one the preset had).
    bool saveUserPreset(const std::string& name, const std::string& description = std::string());
    void deleteUserPreset(const std::string& name);
    // Your preset's line about itself, stored in its file ([Info] Description=).
    std::string presetDescription(const std::string& name) const;
    void setPresetDescription(const std::string& name, const std::string& description);
    // Documents\TrackMania\TMVS\presets: presets dropped in there show up without a restart.
    const std::wstring& presetDir() const { return m_presetDir; }
    void rescanUserPresets() { scanUserPresets(); }
    // A picture of your preset: the next frame (a moment later, once the look has settled)
    // is saved as presets\<name>.jpg for the menu.
    std::wstring presetPicture(const std::string& name) const;
    void requestPicture(const std::string& name);
    bool takePictureRequest(std::string& name); // true once the picture is due
    int pictureVersion() const { return m_pictureVersion; } // changes with every new picture
    void pictureTaken() { m_pictureVersion++; }
    // The preset your look started from (also after your own changes) and its values: the
    // menu offers to reset each setting to it.
    const Settings& baseline() const { return m_baseline; }
    const std::string& basePreset() const { return m_basePreset; }

    // How strong the built-in presets are ([General] Intensity). A new installation starts at Medium,
    // a settings.ini written before 2.0 keeps High (its look as it was, without the space skies).
    Intensity intensity = Intensity::Medium;
    // From the menu: the built-in preset you use is applied again at the new level (your changes and a
    // map's look stay as they are).
    void setIntensity(Intensity level);

    // Automatic preset per map mood (day / sunrise + sunset / night). "" = keep current. Night: the calm
    // Night preset since 2.0 (Horizon, the black hole, until then; a settings.ini keeps its choice).
    bool autoMood = true;
    std::string moodPreset[static_cast<int>(Mood::Count)] = {"Vibrant", "Golden Hour", "Night"};
    Mood mood = Mood::Unknown;
    // You picked a preset in the menu (with "Remember preset picks" off): it holds on the map it
    // was picked on (picked with no map open: on the next one), also when that map is loaded again
    // (restart, its replays, the video export: Horizon picked, the export loaded Golden Hour before
    // 1.4.0). A map with another UID ends it and gets its map type's preset again (until 2.2.0 the
    // pick held on every map until the Maps page's button: on a night map no Night look came).
    // Also ended by choosing a preset for a map type (Maps page) or resumeMoodPresets().
    bool manualPick = false;
    void resumeMoodPresets();
    void onMoodDetected(Mood m);
    // The map open now, by its UID ("" none: the menu). Called at every map load (before the look
    // for the map is decided) and when a map closes or opens again.
    void onMapOpen(const std::string& uid);
    // "Discard" / "Reset preset": back to the preset your changes started from. Not a pick: the
    // presets per map type stay as they are (on, their choice, a pick still running).
    bool revertToBase();
    // The look a map of this mood gets once loaded (its mood preset, or the current look).
    Settings lookForMood(Mood m) const;

    // Map looks: the map's author writes "[TMVS] Preset=Snowstorm Snow=1.5 ..." into the map's
    // comments (map editor). With the mod you get exactly that look on that map; on the next
    // map without one your own look is back. settings.ini always keeps your own look.
    bool useMapLooks = true;
    void onMapComments(const std::string& comments); // every map load ("" = no comments)
    void setUseMapLooks(bool use);
    bool mapLookActive() const { return m_mapLook; }
    std::string mapTag() const; // the current look, packed for a map's comments
    // The comments with the tag in place of an older one (the author's text stays).
    static std::string withMapTag(const std::string& comments, const std::string& tag);

private:
    Config() = default;
    bool applyNamed(const std::string& name);
    bool namedSettings(const std::string& name, Settings& out) const;
    Settings ownSettings() const;
    void leaveMapLook();
    void forgetBase(const std::string& name); // a preset of yours was deleted
    void scanUserPresets();
    std::wstring presetFile(const std::string& name) const;

    std::wstring m_path;
    std::wstring m_presetDir;
    std::vector<std::string> m_userPresets;
    bool m_mapLook = false;
    Settings m_ownSettings;       // your look while a map look is shown
    std::string m_ownPreset;
    std::string m_mapComments;    // of the current map, to apply its look when switched on
    std::string m_openMap;        // onMapOpen: the UID of the map open now ("" none)
    std::string m_pickMap;        // the map a hand pick holds on ("" none yet: the next map opened)
    bool m_moodRecheck = false;   // a pick ended: the next mood report applies the preset even unchanged
    void notePick();
    Settings m_baseline;
    std::string m_basePreset = "Vibrant";
    Settings m_ownBaseline;       // yours while a map look is shown
    std::string m_ownBasePreset;
    bool m_dirty = false;
    bool m_shadersBlocked = false; // setShadersBlocked
    bool m_enabledKept = true;     // your Enabled while blocked
    int m_settingsVersionRead = kSettingsVersion;
    unsigned long m_dirtySince = 0;
    std::string m_pictureRequest;
    unsigned long m_pictureRequestTick = 0;
    int m_pictureVersion = 0;
};

} // namespace tmshaders
