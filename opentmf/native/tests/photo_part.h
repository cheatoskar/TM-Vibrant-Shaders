// Photo mode for fake_host_test.cpp (included in its unnamed namespace): photo_get_state and photo_set as OpenTMF 703d949
// has them (crates/tmf-plugins photo.rs and shader.rs parse_other, crates/tmf-client photo.rs), and the plugin's panel,
// bar and rows on them.

struct PhotoCall {
    uint32_t what;
    float value;
    std::string text;
    OtmfResult result;
};
std::vector<PhotoCall> g_photoCalls;
OtmfPhotoState g_photo = {};   // what photo_get_state shows
float g_lens = 0.5f;           // the mode's own aperture: the wheel, photo_set, or the param when it changes
float g_lensParam = 0.5f, g_lensCommand = -1.0f;
int g_photoGets = 0;
bool g_refuseLook = false;

void resetPhoto() {
    g_photo = OtmfPhotoState{};
    g_photo.flags = OTMF_PHOTO_AVAILABLE;
    g_photo.zoom = 1.0f;
    g_photo.aperture = g_photo.split_at = 0.5f;
    g_photo.view_w = g_photo.view_h = 1.0f;
    g_lens = g_lensParam = 0.5f;
    g_lensCommand = -1.0f;
    g_photoGets = 0;
    g_refuseLook = false;
    g_photoCalls.clear();
}
// photo_frame: the commands, then the state for the plugins; the param is taken later in the frame, when it is drawn.
void photoPublish() {
    if (g_lensCommand >= 0.0f) g_lens = g_lensCommand;
    g_lensCommand = -1.0f;
    g_photo.aperture = g_lens;
}
void photoRender() {
    const float param = g_params["PhotoDof"].v[0];
    if (g_attached && param != g_lensParam) g_lens = g_lensParam = param;
}
void photoFlag(uint32_t flag, bool on) { g_photo.flags = on ? g_photo.flags | flag : g_photo.flags & ~flag; }

// shader.rs parse_other. "": the name of the look, else why it is refused.
std::string parseOther(const std::string& text, std::string& name) {
    if (text.find_first_of("\n=") == std::string::npos) {
        name = text;
        return lookFile(text, "medium").empty() ? "unknown look" : "";
    }
    if (text.size() > OTMF_PHOTO_LOOK_TEXT_MAX) return "too long";
    std::istringstream in(text);
    std::string line, section;
    int entries = 0, unknown = 0;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == ';' || line[0] == '#') continue;
        if (line[0] == '[' && line.back() == ']') {
            section = lower(line.substr(1, line.size() - 2));
            continue;
        }
        const size_t eq = line.find('=');
        if (eq == std::string::npos) return "a line without a value: " + line;
        const std::string key = line.substr(0, eq), value = line.substr(eq + 1);
        if (section == "info") {
            if (lower(key) == "name") name = value;
            continue;
        }
        entries++;
        const auto p = g_params.find(key);
        if (p == g_params.end()) {
            unknown++;
            continue;
        }
        float v[3];
        const int want = p->second.type == "color" || p->second.type == "vec4" ? 3 : 1;
        if (std::sscanf(value.c_str(), "%f,%f,%f", &v[0], &v[1], &v[2]) < want) return "a value that cannot be read: " + line;
    }
    if (name.empty()) return "no name";
    return entries == unknown ? "no param of the pack" : "";
}

OtmfResult photoSetNow(uint32_t what, float value, const char* text) {
    if (!std::isfinite(value)) return OTMF_ERR_INVALID_ARG;
    const bool active = (g_photo.flags & OTMF_PHOTO_ACTIVE) != 0, busy = (g_photo.flags & OTMF_PHOTO_BUSY) != 0;
    OtmfPhotoState next = g_photo;
    float lens = -1.0f;
    const auto flag = [&](uint32_t f) { next.flags = value != 0.0f ? next.flags | f : next.flags & ~f; };
    switch (what) {
        case OTMF_PHOTO_SET_ZOOM:
            if (!active) return OTMF_ERR_WRONG_STATE;
            next.zoom = std::clamp(value, 1.0f, 8.0f);
            break;
        case OTMF_PHOTO_SET_APERTURE: next.aperture = lens = std::clamp(value, 0.0f, 1.0f); break;
        case OTMF_PHOTO_SET_CLEAR_FOCUS:
            if (!active) return OTMF_ERR_WRONG_STATE;
            next.flags &= ~OTMF_PHOTO_FOCUS_SET;
            break;
        case OTMF_PHOTO_SET_SPLIT:
            if (value != 0.0f && !(g_photo.flags & (OTMF_PHOTO_ACTIVE | OTMF_PHOTO_AVAILABLE))) return OTMF_ERR_WRONG_STATE;
            flag(OTMF_PHOTO_SPLIT);
            if (value != 0.0f) next.flags |= OTMF_PHOTO_ACTIVE; // OpenTMF: with the next frame
            break;
        case OTMF_PHOTO_SET_SPLIT_AT: next.split_at = std::clamp(value, 0.0f, 1.0f); break;
        case OTMF_PHOTO_SET_SPLIT_SWAP: flag(OTMF_PHOTO_SWAP); break;
        case OTMF_PHOTO_SET_SPLIT_LOOK: {
            std::string name;
            if (text && *text) {
                const std::string why = g_refuseLook ? "refused by the test" : parseOther(text, name);
                if (!why.empty()) {
                    std::printf("     look refused: %s\n", why.c_str());
                    return OTMF_ERR_INVALID_ARG;
                }
            }
            std::snprintf(next.split_look, sizeof(next.split_look), "%s", name.c_str());
            break;
        }
        default: return OTMF_ERR_INVALID_ARG;
    }
    if (busy) return OTMF_ERR_BUSY;
    g_photo = next;
    if (lens >= 0.0f) g_lensCommand = lens;
    return OTMF_OK;
}
OtmfResult photoSet(OtmfPluginHandle, uint32_t what, float value, const char* text) {
    const OtmfResult r = photoSetNow(what, value, text);
    g_photoCalls.push_back({what, value, text ? text : "", r});
    return r;
}
OtmfResult photoGet(OtmfPluginHandle, OtmfPhotoState* out) {
    g_photoGets++;
    const uint32_t size = out->size;
    *out = g_photo;
    out->size = size;
    return OTMF_OK;
}

OtmfHostApi makeHostPhoto() {
    OtmfHostApi a = makeHostKeys(true);
    a.size = sizeof(a);
    a.photo_get_state = &photoGet;
    a.photo_set = &photoSet;
    return a;
}

int photoCallsOf(uint32_t what) {
    return static_cast<int>(std::count_if(g_photoCalls.begin(), g_photoCalls.end(), [&](const PhotoCall& c) { return c.what == what; }));
}
const PhotoCall* lastPhotoCall(uint32_t what) {
    for (size_t i = g_photoCalls.size(); i-- > 0;) {
        if (g_photoCalls[i].what == what) return &g_photoCalls[i];
    }
    return nullptr;
}
// `key=` in a look's text, "" not there.
std::string lookValue(const std::string& text, const char* key) {
    const std::string k = std::string("\n") + key + "=";
    const size_t at = text.find(k);
    return at == std::string::npos ? std::string() : text.substr(at + k.size(), text.find('\n', at + 1) - at - k.size());
}

const char* const kPhotoPanel = "##tmvsPhotoPanel";
const char* const kSplitMine = "##tmvsSplitMine";
const char* const kSplitOther = "##tmvsSplitOther";

// The pointer on a control of the panel: down it, x px from its left side, until the control is under it.
bool pointAt(const OtmfPluginCallbacks& cb, const char* label, float x = 24.0f) {
    ImGuiWindow* w = ImGui::FindWindowByName(kPhotoPanel);
    if (!w) return false;
    const ImGuiID id = w->GetID(label);
    for (float y = w->Pos.y + 2.0f; y < w->Pos.y + w->Size.y; y += 4.0f) {
        ImGui::GetIO().AddMousePosEvent(w->Pos.x + x, y);
        frame(cb);
        if (ImGui::GetCurrentContext()->HoveredId == id) return true;
    }
    return false;
}
void press(const OtmfPluginCallbacks& cb) {
    ImGui::GetIO().AddMouseButtonEvent(0, true);
    frame(cb, 2);
    ImGui::GetIO().AddMouseButtonEvent(0, false);
    frame(cb, 2);
}
void pointAway(const OtmfPluginCallbacks& cb) {
    ImGui::GetIO().AddMousePosEvent(20.0f, 700.0f);
    frame(cb, 2);
}

void photoTests() {
    std::printf("--- photo mode: an OpenTMF without photo_get_state and photo_set\n");
    g_gameState = OTMF_STATE_SOLO_RACE;
    g_hostFlags = 0;
    for (const char* key : {"General.PhotoDof", "General.PhotoHideCar", "General.SplitPhotoLabels", "General.MapFileNames", "Misc.Splits"}) g_settings.erase(key);
    resetPhoto();
    photoFlag(OTMF_PHOTO_ACTIVE | OTMF_PHOTO_SPLIT, true);
    OtmfHostApi without = makeHostPhoto();
    without.size = static_cast<uint32_t>(offsetof(OtmfHostApi, photo_get_state));
    OtmfPluginCallbacks cb = start(without);
    check(g_hotkeys.size() == 2 && !photo::present(), "no key for the panel");
    g_hotkeys[1].cb(g_hotkeys[1].user);
    for (uint32_t theme : {OTMF_THEME_STADIUM, OTMF_THEME_CLASSIC}) {
        g_style.theme = theme;
        tmvs_test_page(ui::kSettings);
        frame(cb, 3);
    }
    check(!drawn(kPhotoPanel) && !drawn(kSplitMine) && !drawn(kSplitOther), "no panel and no bar");
    photo::setSplit(true);
    photo::setOther("Neon");
    check(photo::other().empty() && g_photoCalls.empty() && g_photoGets == 0, "no call past the table");
    photo::setAperture(0.75f);
    frame(cb);
    check(near(g_params["PhotoDof"].v[0], 0.75f), "the aperture still goes over the param");
    cb.shutdown();
    // a table that ends between the two
    without.size = static_cast<uint32_t>(offsetof(OtmfHostApi, photo_set));
    cb = start(without);
    frame(cb, 2);
    check(!photo::present() && g_photoGets == 0, "photo_get_state without photo_set: neither");
    cb.shutdown();
    g_settings.erase("General.PhotoDof");

    std::printf("--- photo mode: the panel\n");
    resetPhoto();
    g_params["PhotoDof"].v[0] = 0.5f;
    g_settings["Windows.studio"] = "1,0,1,672,60,560,560,100";
    OtmfHostApi host = makeHostPhoto();
    addRace(host);
    cb = start(host);
    check(g_hotkeys.size() == 3 && g_hotkeys[2].action == "photo_panel" && g_hotkeys[2].key == "Ctrl+F6", "Ctrl+F6 for the panel");
    if (g_hotkeys.size() < 3) return;
    tmvs_test_auto(0);
    tmvs_test_select("Neon");
    tmvs_test_level(static_cast<int32_t>(Intensity::Medium));
    loadMap(cb, "PhotoMap");
    tmvs_test_value("Misc.Splits", 1.0f);
    restart(cb);
    frame(cb, 3);
    check(drawn("Split times##tmvs") && !drawn(kPhotoPanel) && !drawn(kSplitMine), "in the race: split times, no panel, no bar");
    check(g_params["SplitPhotoLabels"].v[0] == 1.0f && g_params["MapFileNames"].v[0] == 1.0f, "photo labels and map names are on");
    tmvs_test_value("General.SplitPhotoLabels", 0.0f);
    tmvs_test_value("General.MapFileNames", 0.0f);
    frame(cb);
    check(g_params["SplitPhotoLabels"].v[0] == 0.0f && g_params["MapFileNames"].v[0] == 0.0f, "... and follow their rows");
    photoFlag(OTMF_PHOTO_ACTIVE | OTMF_PHOTO_FOCUS_SET, true);
    frame(cb, 3);
    check(drawn(kPhotoPanel) && !drawn(kSplitMine) && !drawn(kSplitOther), "photo mode on: the panel, no bar");
    check(!drawn("Split times##tmvs"), "... and no split times");
    const ImGuiWindow* panel = ImGui::FindWindowByName(kPhotoPanel);
    check(panel && near(panel->Pos.x + panel->Size.x, 1904.0f) && near(panel->Pos.y, 16.0f), "16 px in from the top right");
    g_hotkeys[2].cb(g_hotkeys[2].user);
    frame(cb, 2);
    check(!drawn(kPhotoPanel), "Ctrl+F6 hides it");
    g_hotkeys[2].cb(g_hotkeys[2].user);
    frame(cb, 2);
    check(drawn(kPhotoPanel), "... and shows it again");
    pointAway(cb);
    check(g_keyboardHeld == 0, "the pointer elsewhere: the keyboard is the game's");
    check(pointAt(cb, "Zoom", 90.0f), "Zoom is in the panel"); // right of its grab, which stands at 1x
    frame(cb);
    check(g_keyboardHeld == 1, "the pointer on the panel: OpenTMF shows its pointer");
    press(cb);
    check(photoCallsOf(OTMF_PHOTO_SET_ZOOM) > 0 && g_photo.zoom > 1.0f && g_photo.zoom < 8.0f, "a click on it zooms (" + std::to_string(g_photo.zoom) + ")");
    check(pointAt(cb, "Clear focus"), "Clear focus is in the panel");
    press(cb);
    check(photoCallsOf(OTMF_PHOTO_SET_CLEAR_FOCUS) == 1 && !(g_photo.flags & OTMF_PHOTO_FOCUS_SET), "... and clears it, once");
    check(pointAt(cb, "Hide car"), "Hide car is in the panel");
    press(cb);
    check(g_params["PhotoHideCar"].v[0] == 1.0f, "... and hides it");
    const std::string editor = g_settings["General.PhotoHideEditor"];
    check(pointAt(cb, "Hide editor"), "Hide editor is in the panel");
    press(cb);
    check(g_settings["General.PhotoHideEditor"] == editor, "Hide editor stays locked (" + editor + ")");
    check(stateField("preset") == "Neon" && pointAt(cb, "Vignette", 90.0f), "Vignette is in the panel");
    press(cb);
    check(stateField("preset") == "Custom", "... and makes the look Custom");
    tmvs_test_reset();
    pointAway(cb);

    std::printf("--- photo mode: the aperture\n");
    const float before = g_params["PhotoDof"].v[0];
    for (int i = 0; i < 4; i++) { // Ctrl+wheel, a step in each frame
        g_lens += 0.05f;
        frame(cb);
    }
    frame(cb, 130); // past the frame where every param goes out again
    check(near(g_lens, 0.7f) && near(g_photo.aperture, 0.7f), "four steps of the wheel, none taken back (" + std::to_string(g_lens) + ")");
    check(near(g_params["PhotoDof"].v[0], before), "the param waits while the mode is on");
    check(photoCallsOf(OTMF_PHOTO_SET_APERTURE) == 0, "... and nothing is sent back");
    check(near(static_cast<float>(std::atof(g_settings["General.PhotoDof"].c_str())), 0.7f), "saved as the wheel left it: " + g_settings["General.PhotoDof"]);
    photo::setAperture(0.2f);
    frame(cb, 3);
    check(photoCallsOf(OTMF_PHOTO_SET_APERTURE) == 1 && near(g_lens, 0.2f), "the slider: photo_set, once");
    photoFlag(OTMF_PHOTO_ACTIVE, false);
    frame(cb, 3);
    check(!drawn(kPhotoPanel) && near(g_params["PhotoDof"].v[0], 0.2f) && near(g_lens, 0.2f), "the mode off: the param has it too");
    photo::setAperture(0.4f);
    frame(cb, 2);
    check(photoCallsOf(OTMF_PHOTO_SET_APERTURE) == 1 && near(g_lens, 0.4f), "the slider with the mode off: the param alone");
    photoFlag(OTMF_PHOTO_ACTIVE, true);
    frame(cb, 3);
    check(near(g_lens, 0.4f) && near(g_photo.aperture, 0.4f), "the mode on again: it stays");

    std::printf("--- photo mode: a photo is taken\n");
    photoFlag(OTMF_PHOTO_SPLIT, true);
    frame(cb, 3);
    const char* const kStudio = "Studio##tmvsWindow_studio";
    check(drawn(kPhotoPanel) && drawn(kSplitMine) && drawn(kSplitOther) && drawn(kStudio), "before: panel, bar and a page's own window");
    photoFlag(OTMF_PHOTO_BUSY, true);
    frame(cb, 2);
    check(!drawn(kPhotoPanel) && drawn(kSplitMine) && drawn(kStudio), "a photo: no panel, the bar and the window stay (as in TMVS)");
    photo::setAperture(0.9f);
    check(g_photoCalls.back().result == OTMF_ERR_BUSY, "photo_set answers BUSY");
    frame(cb, 2);
    check(near(g_lens, 0.4f) && near(g_photo.aperture, 0.4f), "... and the aperture stays");
    g_photo.tiles = 9;
    frame(cb, 2);
    check(!drawn(kPhotoPanel) && !drawn(kSplitMine) && !drawn(kSplitOther) && !drawn(kStudio), "a hi-res photo's tiles: nothing of ours");
    g_photo.tiles = 0;
    photoFlag(OTMF_PHOTO_BUSY, false);
    frame(cb, 2);
    check(drawn(kPhotoPanel) && drawn(kSplitMine) && drawn(kSplitOther) && drawn(kStudio), "after it: all back");

    std::printf("--- photo mode: the compare split\n");
    const ImGuiWindow *mine = ImGui::FindWindowByName(kSplitMine), *side = ImGui::FindWindowByName(kSplitOther);
    check(mine && side && near(mine->Pos.x, 968.0f) && near(side->Pos.x + side->Size.x, 952.0f) && near(mine->Pos.y + mine->Size.y, 1056.0f),
          "your look right of the line, the other side left of it, 24 px from the bottom");
    photo::setSwapped(true);
    photo::setSplitAt(0.25f);
    frame(cb, 2);
    check(mine && side && near(mine->Pos.x + mine->Size.x, 472.0f) && near(side->Pos.x, 488.0f), "swapped, the line at a quarter: the names go with it");
    photo::setSwapped(false);
    photo::setSplitAt(0.5f);
    const PhotoCall* look = lastPhotoCall(OTMF_PHOTO_SET_SPLIT_LOOK);
    check(look && look->text.empty() && look->result == OTMF_OK, "first the game's image");
    photo::setOther("Golden Hour");
    frame(cb, 2);
    look = lastPhotoCall(OTMF_PHOTO_SET_SPLIT_LOOK);
    check(look && look->result == OTMF_OK && look->text.rfind("[Info]\nName=Golden Hour\n[Preset]\n", 0) == 0, "a preset goes as a look's text with its name");
    check(std::string(g_photo.split_look) == "Golden Hour", "OpenTMF names it as the menu does");
    if (look) {
        check(near(static_cast<float>(std::atof(lookValue(look->text, "Contrast").c_str())), expected("Golden Hour", 1, F_Contrast)), "at the Intensity of the menu");
        check(look->text.size() > 1000 && look->text.size() <= OTMF_PHOTO_LOOK_TEXT_MAX, std::to_string(look->text.size()) + " bytes, at most 65536");
        for (const char* key : {"DepthOfField", "FocusDistance", "DofAutofocus", "BokehSize", "AntiAliasing", "SMAA", "ViewDistance", "NeonTrail", "PhotoDof", "Lut"})
            check(lookValue(look->text, key).empty(), std::string(key) + " is not in it: the camera's and the machine's stay");
        // every other setting of a look file is there
        std::ifstream file(std::string(TMVS_PACK) + "/looks/golden-hour-medium.ini");
        std::string line, missing;
        while (std::getline(file, line)) {
            const std::string key = line.substr(0, line.find('='));
            const int i = fieldIndex(key.c_str());
            if (i < 0 || isSystemField(kFields[i]) || support(kFields[i]) == Support::Locked || key == "DepthOfField" || key == "FocusDistance" ||
                key == "DofAutofocus" || key == "BokehSize")
                continue;
            if (lookValue(look->text, key.c_str()).empty()) missing += key + " ";
        }
        check(missing.empty(), "every other setting of the look file is in it" + (missing.empty() ? std::string() : ": " + missing));
    }
    int sent = photoCallsOf(OTMF_PHOTO_SET_SPLIT_LOOK);
    frame(cb, 150);
    check(photoCallsOf(OTMF_PHOTO_SET_SPLIT_LOOK) == sent, "sent once");
    tmvs_test_level(static_cast<int32_t>(Intensity::Extreme));
    frame(cb, 2);
    look = lastPhotoCall(OTMF_PHOTO_SET_SPLIT_LOOK);
    check(photoCallsOf(OTMF_PHOTO_SET_SPLIT_LOOK) == sent + 1 && look &&
              near(static_cast<float>(std::atof(lookValue(look->text, "Contrast").c_str())), expected("Golden Hour", 3, F_Contrast)),
          "another Intensity: sent again");
    // my own preset
    tmvs_test_edit("Contrast", 1.23f);
    check(tmvs_test_save("Split look") == 1, "a preset of my own");
    tmvs_test_select("Neon");
    photo::setOther("Split look");
    photoFlag(OTMF_PHOTO_BUSY, true);
    frame(cb, 3);
    sent = photoCallsOf(OTMF_PHOTO_SET_SPLIT_LOOK);
    photoFlag(OTMF_PHOTO_BUSY, false);
    frame(cb, 2);
    look = lastPhotoCall(OTMF_PHOTO_SET_SPLIT_LOOK);
    check(photoCallsOf(OTMF_PHOTO_SET_SPLIT_LOOK) == sent + 1 && look && look->result == OTMF_OK && look->text.rfind("[Info]\nName=Split look\n", 0) == 0 &&
              lookValue(look->text, "Contrast") == "1.2300",
          "picked during a photo: sent after it, with its name and values");
    sent = photoCallsOf(OTMF_PHOTO_SET_SPLIT_LOOK);
    frame(cb, 150);
    check(photoCallsOf(OTMF_PHOTO_SET_SPLIT_LOOK) == sent, "read again each second, sent only when it changed");
    tmvs_test_select("Split look");
    tmvs_test_edit("Contrast", 1.1f);
    tmvs_test_save("Split look");
    tmvs_test_select("Neon");
    frame(cb, 90);
    look = lastPhotoCall(OTMF_PHOTO_SET_SPLIT_LOOK);
    check(photoCallsOf(OTMF_PHOTO_SET_SPLIT_LOOK) == sent + 1 && look && lookValue(look->text, "Contrast") == "1.1000", "saved anew: sent anew");
    // refused, and dropped by OpenTMF
    g_refuseLook = true;
    photo::setOther("Aurora");
    frame(cb, 3);
    look = lastPhotoCall(OTMF_PHOTO_SET_SPLIT_LOOK);
    check(photo::other().empty() && look && look->text.empty() && look->result == OTMF_OK, "a refused look: the game's image, and the bar says so");
    g_refuseLook = false;
    photo::setOther("Aurora");
    frame(cb, 2);
    check(std::string(g_photo.split_look) == "Aurora", "Aurora on the other side");
    g_photo.split_look[0] = 0;
    frame(cb, 2);
    check(photo::other().empty(), "OpenTMF dropped the look: the bar names the game's image");
    // the rows of the Settings page with the split on, in every theme
    g_hotkeys[1].cb(g_hotkeys[1].user);
    tmvs_test_page(ui::kSettings);
    const size_t calls = g_photoCalls.size();
    for (uint32_t theme : {OTMF_THEME_STADIUM, OTMF_THEME_EXCHANGE, OTMF_THEME_CLASSIC}) {
        g_style.theme = theme;
        frame(cb, 3);
        check(drawn(kPhotoPanel) && drawn(kSplitOther), "panel and bar in theme " + std::to_string(theme));
    }
    g_style.theme = OTMF_THEME_STADIUM;
    check(g_photoCalls.size() == calls, "drawing the rows changes nothing");
    g_hotkeys[1].cb(g_hotkeys[1].user);
    // off; and on from the menu, which brings the mode on, but only on a map
    photo::setSplit(false);
    photoFlag(OTMF_PHOTO_ACTIVE, false);
    frame(cb, 2);
    check(!photo::state().split && !drawn(kSplitMine), "off");
    photoFlag(OTMF_PHOTO_AVAILABLE, false);
    photo::setSplit(true);
    frame(cb, 2);
    check(g_photoCalls.back().result == OTMF_ERR_WRONG_STATE && !photo::state().split, "not without a map");
    photoFlag(OTMF_PHOTO_AVAILABLE, true);
    photo::setSplit(true);
    frame(cb, 3);
    check(photo::state().active && drawn(kSplitMine), "on a map: the split and photo mode");
    cb.shutdown();
    check(!photo::present() && !photo::state().active, "nothing left after the shutdown");

    std::printf("--- photo mode: auto quality\n");
    resetPhoto();
    g_timesResult = OTMF_ERR_NOT_SUPPORTED;
    cb = start(host);
    loadMap(cb, "PhotoQualityMap");
    tmvs_test_auto(0);
    tmvs_test_select("Vibrant");
    tmvs_test_level(static_cast<int32_t>(Intensity::High));
    frame(cb, 200);
    std::map<std::string, float> full;
    for (auto& p : g_params) full[p.first] = p.second.v[0];
    const auto lower = [&] {
        return static_cast<int>(std::count_if(g_params.begin(), g_params.end(), [&](const auto& p) { return p.second.v[0] < full[p.first]; }));
    };
    const double seconds = g_frameSeconds;
    g_frameSeconds = 1.0 / 40.0;
    frame(cb, 40 * 40);
    const int cut = tmvs_test_reduced(), lowered = lower();
    check(cut > 0 && lowered > 0, std::string("40 FPS in the race: off are ") + tmvs_test_summary());
    photoFlag(OTMF_PHOTO_ACTIVE, true);
    frame(cb);
    check(lower() == 0, "photo mode: full quality with its first frame");
    frame(cb, 40 * 60);
    check(lower() == 0 && tmvs_test_reduced() == cut, "... and nothing is decided there");
    photoFlag(OTMF_PHOTO_ACTIVE, false);
    frame(cb);
    check(lower() == lowered && tmvs_test_reduced() == cut, "back in the race: the same effects off as before");
    g_frameSeconds = seconds;
    cb.shutdown();
    g_settings.erase("Windows.studio");
    g_settings.erase("General.PhotoDof");
    g_settings["Misc.Splits"] = "0";
    g_car = {};
    resetPhoto();
}
