// A race for fake_host_test.cpp (included in its unnamed namespace): the car's state, checkpoint times, ghosts and events
// as OpenTMF gives them (crates/tmf-client plugin_host.rs), and what the split times, the finish effect and auto quality do.

OtmfCarState g_car = {};
std::vector<int32_t> g_cps;
struct FakeGhost {
    int32_t finish;
    std::vector<int32_t> cps;
};
std::vector<FakeGhost> g_ghosts;

OtmfResult getCar(OtmfPluginHandle, int32_t car, OtmfCarState* out) {
    if (car != 0 || !(g_car.flags & OTMF_CAR_VALID)) return OTMF_ERR_WRONG_STATE;
    const uint32_t size = out->size;
    *out = g_car;
    out->size = size;
    return OTMF_OK;
}
int32_t getCps(OtmfPluginHandle, int32_t, int32_t* out, int32_t capacity) {
    for (int32_t i = 0; i < capacity && i < static_cast<int32_t>(g_cps.size()); i++) out[i] = g_cps[i];
    return static_cast<int32_t>(g_cps.size());
}
int32_t ghostCount(OtmfPluginHandle) { return static_cast<int32_t>(g_ghosts.size()); }
OtmfResult getGhost(OtmfPluginHandle, int32_t i, OtmfGhostInfo* out) {
    if (i < 0 || i >= static_cast<int32_t>(g_ghosts.size())) return OTMF_ERR_INVALID_ARG;
    out->finish_ms = g_ghosts[i].finish;
    out->checkpoint_count = static_cast<int32_t>(g_ghosts[i].cps.size());
    return OTMF_OK;
}
int32_t getGhostCps(OtmfPluginHandle, int32_t i, int32_t* out, int32_t capacity) {
    if (i < 0 || i >= static_cast<int32_t>(g_ghosts.size())) return 0;
    const std::vector<int32_t>& cps = g_ghosts[i].cps;
    for (int32_t k = 0; k < capacity && k < static_cast<int32_t>(cps.size()); k++) out[k] = cps[k];
    return static_cast<int32_t>(cps.size());
}

void addRace(OtmfHostApi& a) {
    a.get_car_state = &getCar;
    a.get_checkpoint_times = &getCps;
    a.ghost_count = &ghostCount;
    a.get_ghost = &getGhost;
    a.get_ghost_checkpoints = &getGhostCps;
}

std::string splitField(const char* key) {
    const std::string s = ";" + misc::splits::describe();
    const std::string k = std::string(";") + key + "=";
    const size_t at = s.find(k);
    if (at == std::string::npos) return "?";
    return s.substr(at + k.size(), s.find(';', at + 1) - at - k.size());
}
void checkField(const char* key, const std::string& want, const std::string& what) {
    const std::string got = splitField(key);
    check(got == want, what + " (" + key + " " + got + (got == want ? "" : ", not " + want) + ")");
}

// The car drives until the race clock shows ms, at kmh, 60 frames a second.
void drive(const OtmfPluginCallbacks& cb, int ms, float kmh) {
    g_car.speed_kmh = kmh;
    while (g_car.race_time_ms < ms) {
        g_car.race_time_ms = std::min(ms, g_car.race_time_ms + 17);
        frame(cb);
    }
}
void restart(const OtmfPluginCallbacks& cb) {
    g_cps.clear();
    g_car.flags = OTMF_CAR_VALID;
    g_car.race_time_ms = -1500; // the countdown
    g_car.speed_kmh = 0.0f;
    g_car.respawns = 0;
    frame(cb, 10);
    g_car.race_time_ms = 0;
    g_car.flags |= OTMF_CAR_RUNNING;
    event(cb, OTMF_EVENT_RACE_START);
    frame(cb);
}
void checkpoint(const OtmfPluginCallbacks& cb, int ms, float kmh) {
    drive(cb, ms, kmh);
    g_cps.push_back(ms);
    event(cb, OTMF_EVENT_CHECKPOINT, ms);
    frame(cb);
}
// The finish's time is in the list at once, the event comes later; the car's clock runs on.
void finish(const OtmfPluginCallbacks& cb, int ms, float kmh, int late) {
    drive(cb, ms, kmh);
    g_cps.push_back(ms);
    if (late) frame(cb); // the crossing
    for (int i = 0; i < late; i++) {
        g_car.race_time_ms += 34;
        g_car.speed_kmh = kmh * 0.5f;
        frame(cb);
    }
    g_car.flags |= OTMF_CAR_FINISHED;
    g_car.flags &= ~OTMF_CAR_RUNNING;
    event(cb, OTMF_EVENT_FINISH, ms);
    frame(cb, 3);
}

void loadMap(const OtmfPluginCallbacks& cb, const char* uid) {
    setMap(uid, "Day");
    g_ghosts.clear();
    event(cb, OTMF_EVENT_MAP_LOADED);
    frame(cb);
}

// The place of the attached split times is a widget's in OpenTMF's layout (misc.cpp HostSlot).
void slotTests(const OtmfPluginCallbacks& cb) {
    std::printf("--- the split times' place\n");
    const auto widgets = [] {
        int n = 0;
        for (const OtmfPanelDef& p : g_panels) n += (p.flags & OTMF_PANEL_HUD) ? 1 : 0;
        return n;
    };
    const auto at = [](const char* window, float x, float y) {
        const ImGuiWindow* w = ImGui::FindWindowByName(window);
        return w && std::fabs(w->Pos.x - x) < 1.0f && std::fabs(w->Pos.y - y) < 1.0f;
    };
    const ImVec2 pad = ImGui::GetStyle().WindowPadding;
    const auto inWidget = [&] {
        const ImGuiWindow* split = ImGui::FindWindowByName("Split times##tmvs");
        return at("Split times##tmvs", g_widget.x + pad.x, g_widget.y + pad.y) &&
               at("Session##tmvs", g_widget.x + pad.x, g_widget.y + pad.y + split->Size.y);
    };
    frame(cb, 3);
    check(widgets() == 1, "one widget holds the place");
    check(inWidget(), "both windows are where OpenTMF put it");
    const ImGuiWindow* split = ImGui::FindWindowByName("Split times##tmvs");
    const ImGuiWindow* session = ImGui::FindWindowByName("Session##tmvs");
    const ImVec2 whole = g_widgetSize;
    check(std::fabs(whole.x - 2.0f * pad.x - split->Size.x) < 1.5f && whole.y - 2.0f * pad.y >= split->Size.y + session->Size.y - 1.0f, "it is as wide as the two, and high enough");
    check(whole.y <= ImGui::GetIO().DisplaySize.y * 0.49f + 2.0f * pad.y + 1.0f, "and takes at most half the screen");
    for (const OtmfPanelDef& p : g_panels)
        if (p.flags & OTMF_PANEL_HUD) check(p.default_x < 0.34f, "in the left column, off the game's speed and distance");
    // OpenTMF's scale and the widget's own size carry over to the text and the width.
    const float before = split->Size.x, text = split->FontWindowScale;
    const float hostScale = g_style.scale;
    g_widgetScale = 1.5f;
    frame(cb, 3);
    check(std::fabs(split->Size.x - 1.5f * before) < 2.0f && std::fabs(session->FontWindowScale - text) < 0.01f, "1.5 times as large in OpenTMF's layout: so is the window");
    g_widgetScale = 1.0f;
    frame(cb, 40);
    check(std::fabs(split->Size.x - before) < 1.5f && g_style.scale == hostScale, "and back");
    g_widget = ImVec2(300.0f, 500.0f);
    frame(cb, 2);
    check(inWidget(), "moved in OpenTMF's layout: they follow");
    g_widgetHidden = true;
    frame(cb, 2);
    check(!drawn("Split times##tmvs") && !drawn("Session##tmvs"), "hidden there: hidden");
    // OpenTMF draws a hidden widget as a tab: a line of text there, and the place on the screen stays as it was.
    const ImVec2 line = ImGui::CalcTextSize("Options: F8, Misc.");
    for (int tab : {1, 2}) {
        g_widgetTab = tab;
        g_widgetTabText = ImVec2();
        g_metrics.page_w = 900.0f;
        g_metrics.page_h = 600.0f;
        frame(cb, 3);
        const std::string where = tab == 1 ? "its tab in the Mods menu" : "its tab in the free window";
        check(std::fabs(g_widgetTabText.x - line.x) < 1.0f && std::fabs(g_widgetTabText.y - line.y) < 1.0f, where + ": the line where the options are");
        check(!drawn("Split times##tmvs") && !drawn("Session##tmvs"), where + ": the windows stay hidden");
    }
    g_widgetTab = 0;
    // page_w keeps the last page's width after the menu is closed (otmf_host.cpp:655): it says nothing about this draw call.
    g_widgetHidden = false;
    frame(cb, 2);
    check(drawn("Split times##tmvs") && drawn("Session##tmvs") && inWidget(), "back on the screen after a page was drawn in the Mods menu");
    frame(cb, 60);
    check(drawn("Split times##tmvs") && inWidget() && g_widgetSize.y > split->Size.y, "and it stays");
    tmvs_test_value("Misc.SplitX", -1.0f);
    tmvs_test_value("Misc.SplitAttached", 0.0f); // "Automatic place" off
    frame(cb, 2);
    check(widgets() == 0 && at("Split times##tmvs", 300.0f + pad.x, 500.0f + pad.y), "Automatic place off: it stays, the widget is gone");
    g_widget = ImVec2(1500.0f, 400.0f);
    frame(cb, 3);
    check(at("Split times##tmvs", 300.0f + pad.x, 500.0f + pad.y), "and nothing in OpenTMF moves it");
    tmvs_test_value("Misc.SplitAttached", 1.0f);
    frame(cb, 8);
    check(widgets() == 1 && inWidget(), "on again: back in OpenTMF's layout");
}

void raceTests() {
    std::printf("--- a race\n");
    OtmfHostApi host = makeHostKeys(true);
    addRace(host);
    OtmfPluginCallbacks cb = start(host);
    for (uint32_t e : {OTMF_EVENT_MAP_LOADED, OTMF_EVENT_RACE_START, OTMF_EVENT_RESPAWN, OTMF_EVENT_FINISH})
        check((g_subscribed & (1u << e)) != 0, "subscribed to event " + std::to_string(e));
    loadMap(cb, "RaceMap");

    restart(cb);
    checkpoint(cb, 2000, 100.0f);
    check(!drawn("Split times##tmvs"), "split times are off by default");
    tmvs_test_value("Misc.Splits", 1.0f);
    tmvs_test_value("Misc.FinishEffect", 2.0f);
    restart(cb);
    frame(cb, 2);
    checkField("attempts", "0", "no attempt before the car starts");
    checkpoint(cb, 10000, 180.0f);
    checkField("cps", "10000", "first checkpoint");
    checkField("speed", "180", "with the car's speed");
    checkField("delta", "-", "no reference yet");
    check(drawn("Split times##tmvs") && drawn("Session##tmvs"), "split times and Session panel drawn");
    slotTests(cb);
    checkpoint(cb, 20000, 250.0f);
    finish(cb, 30000, 300.0f, 25);
    checkField("cps", "10000,20000,30000", "every checkpoint and the finish, once");
    checkField("speed", "300", "the finish's speed is the crossing's");
    checkField("finished", "1", "finished with the late event, no restart seen");
    checkField("attempts", "1", "one attempt");
    checkField("finishes", "30000", "one finish");
    checkField("isbest", "1", "a first time is the best");
    check(misc::confetti::count() > 0, "Big finish effect: confetti in the air");
    check(readFile(g_data + "/splits/RaceMap.txt").find("10000 20000 30000") == 0, "best run saved in splits/RaceMap.txt");
    frame(cb, 60);
    checkField("finished", "1", "the splits stay after the finish");

    std::printf("--- a second run: slower, with a respawn\n");
    restart(cb);
    checkField("cps", "", "restart: the splits are empty");
    checkpoint(cb, 9500, 200.0f);
    checkField("delta", "-500", "500 ms ahead of my best");
    event(cb, OTMF_EVENT_RESPAWN);
    g_car.respawns = 1;
    checkpoint(cb, 21000, 200.0f);
    checkField("delta", "1000", "1000 ms behind");
    checkField("respawns", "1", "the respawn counted");
    finish(cb, 31000, 300.0f, 0);
    checkField("isbest", "0", "not the best");
    checkField("finishes", "30000,31000", "two finishes");
    checkField("best", "10000,20000,30000", "the best run stays");
    checkField("sectors", "9500,10000,10000", "best sectors from both runs");

    std::printf("--- restarted in the run, a new best, photo mode at the finish\n");
    restart(cb);
    checkpoint(cb, 9000, 200.0f);
    restart(cb);
    checkField("cps", "", "restart in the run: empty again");
    checkpoint(cb, 9400, 200.0f);
    checkpoint(cb, 19000, 200.0f);
    misc::confetti::clear();
    g_hostFlags = OTMF_HOST_FLAG_PHOTO;
    finish(cb, 28000, 300.0f, 5);
    check(!drawn("Split times##tmvs"), "photo mode: no windows");
    g_hostFlags = 0;
    frame(cb, 2);
    check(misc::confetti::count() == 0, "no finish effect later either");
    checkField("attempts", "4", "four attempts");
    checkField("best", "9400,19000,28000", "a new best");
    checkField("isbest", "1", "marked as the best");

    std::printf("--- the ghosts\n");
    tmvs_test_value("Misc.SplitCompare", 1.0f);
    frame(cb);
    checkField("ref", "best:9400,19000,28000", "no ghost: my best");
    checkField("note", "no ghost in the race", "and it says so");
    g_ghosts = {{29000, {9900, 19900, 29000}}, {-1, {5}}, {27000, {9100, 18000, 27000}}};
    checkField("ref", "ghost:9100,18000,27000", "the fastest ghost with a time");
    restart(cb);
    checkpoint(cb, 9200, 200.0f);
    checkField("delta", "100", "100 ms behind the ghost");
    tmvs_test_value("Misc.SplitCompare", 0.0f);
    frame(cb);
    checkField("note", "no record yet", "TMX record: falls back to my best");
    tmvs_test_value("Misc.SplitCompare", 2.0f);

    std::printf("--- a long run: the session grows inside its place\n");
    loadMap(cb, "LongMap");
    restart(cb);
    frame(cb, 10);
    const ImVec2 place = g_widgetSize;
    for (int run = 0; run < 3; run++) {
        restart(cb);
        for (int i = 1; i <= 14; i++) checkpoint(cb, 1000 * i, 200.0f);
        finish(cb, 15000 + run, 200.0f, 1);
        frame(cb, 40);
    }
    const ImGuiWindow* longSplit = ImGui::FindWindowByName("Split times##tmvs");
    const ImGuiWindow* longSession = ImGui::FindWindowByName("Session##tmvs");
    check(std::fabs(g_widgetSize.y - place.y) < 1.0f, "14 checkpoints, three finishes: the place is as high as before");
    check(longSplit->Size.y + longSession->Size.y <= place.y, "and the two windows fit into it (" + std::to_string(static_cast<int>(longSplit->Size.y)) + " + " +
                                                                  std::to_string(static_cast<int>(longSession->Size.y)) + " of " + std::to_string(static_cast<int>(place.y)) + ")");
    g_widgetScale = 1.45f; // 1600 x 900 on a larger monitor: as large against the window
    frame(cb, 80);
    const float most = 0.49f * ImGui::GetIO().DisplaySize.y;
    check(longSplit->Size.y + longSession->Size.y <= most + 1.0f, "large text: still no higher than that (" + std::to_string(static_cast<int>(longSplit->Size.y)) + " + " +
                                                                     std::to_string(static_cast<int>(longSession->Size.y)) + " of " + std::to_string(static_cast<int>(most)) + ")");
    g_widgetScale = 1.0f;
    loadMap(cb, "RaceMap");
    restart(cb);
    checkpoint(cb, 9200, 200.0f);

    std::printf("--- drawn in every theme, menu open and closed\n");
    checkpoint(cb, 18800, 200.0f);
    finish(cb, 29500, 210.0f, 3);
    for (uint32_t theme : {OTMF_THEME_STADIUM, OTMF_THEME_EXCHANGE, OTMF_THEME_CLASSIC}) {
        g_style.theme = theme;
        for (int open = 0; open < 2; open++) {
            g_hotkeys[1].cb(g_hotkeys[1].user);
            tmvs_test_page(7);
            for (int compare = 0; compare < 4; compare++) {
                tmvs_test_value("Misc.SplitCompare", static_cast<float>(compare));
                frame(cb, 2);
            }
            check(drawn("Split times##tmvs") && drawn("Session##tmvs"), "theme " + std::to_string(theme) + (open ? ", menu closed" : ", menu open"));
        }
    }
    g_style.theme = OTMF_THEME_STADIUM;
    tmvs_test_value("Misc.SplitCompare", 2.0f);

    std::printf("--- a replay is watched\n");
    const std::string before = splitField("finishes") + "/" + splitField("attempts");
    g_gameState = OTMF_STATE_REPLAY;
    g_car.flags = OTMF_CAR_VALID | OTMF_CAR_REPLAY;
    g_cps = {1000, 2000};
    g_car.race_time_ms = 2500;
    frame(cb, 70);
    check(splitField("finishes") + "/" + splitField("attempts") == before, "a replay is no run of mine");
    g_gameState = OTMF_STATE_SOLO_RACE;

    std::printf("--- another map, the menus, back, restart of the game\n");
    g_car.flags = OTMF_CAR_VALID;
    g_car.race_time_ms = -1500; // the new race's countdown
    g_cps.clear();
    loadMap(cb, "OtherMap");
    checkField("uid", "OtherMap", "the other map");
    checkField("best", "", "no best there");
    checkField("attempts", "0", "a new session");
    restart(cb);
    checkpoint(cb, 5000, 100.0f);
    g_inMap = false;
    g_car = OtmfCarState{};
    g_cps.clear();
    g_gameState = OTMF_STATE_MAIN_MENU;
    event(cb, OTMF_EVENT_MENU_ENTERED);
    frame(cb, 2);
    checkField("uid", "", "the menus: no map");
    check(!drawn("Split times##tmvs"), "the menus: no split times");
    g_gameState = OTMF_STATE_SOLO_RACE;
    cb.shutdown();
    cb = start(host);
    loadMap(cb, "RaceMap");
    restart(cb);
    frame(cb, 2);
    checkField("best", "9400,19000,28000", "restart of the game: the best run is read again");
    checkField("sectors", "9200,9600,9000", "and the best sectors");
    check(drawn("Split times##tmvs"), "split times are still on");
    cb.shutdown();
    g_noPanels = true; // an OpenTMF that takes no panels: TMVS' own place, 276 px down and 16 px from the edge at 1440p
    cb = start(host);
    loadMap(cb, "RaceMap");
    restart(cb);
    frame(cb, 2);
    const ImGuiWindow* own = ImGui::FindWindowByName("Split times##tmvs");
    check(own && own->Active && std::fabs(own->Pos.x - 1593.0f) < 1.0f && std::fabs(own->Pos.y - 207.0f) < 1.0f, "no panels: at TMVS' place");
    g_noPanels = false;
    cb.shutdown();
    cb = start(host);
    loadMap(cb, "RaceMap");
    restart(cb);
    frame(cb, 2);
    // the Misc page with every part open, in each look: drawing it changes nothing
    tmvs_test_value("Misc.Minimap", 1.0f);
    frame(cb, 200);
    const std::map<std::string, std::string> closed = g_settings;
    const uint32_t theme = g_style.theme;
    g_hotkeys[1].cb(g_hotkeys[1].user);
    tmvs_test_page(9);
    frame(cb, 200);
    const std::map<std::string, std::string> open = g_settings; // with the page and the window kept
    for (uint32_t look : {OTMF_THEME_STADIUM, OTMF_THEME_EXCHANGE, OTMF_THEME_CLASSIC}) {
        g_style.theme = look;
        for (int compare = 0; compare < 4; compare++) {
            tmvs_test_value("Misc.SplitCompare", static_cast<float>(compare));
            frame(cb, 3);
        }
        tmvs_test_value("Misc.SplitCompare", 2.0f);
        frame(cb, 200);
        check(g_settings == open, "the Misc page in look " + std::to_string(look) + " changes no setting");
    }
    check(closed.at("Misc.SplitCompare") == open.at("Misc.SplitCompare"), "nor does opening it");
    g_style.theme = theme;
    g_hotkeys[1].cb(g_hotkeys[1].user);
    tmvs_test_value("Misc.Minimap", 0.0f);
    cb.shutdown();
}

void autoQualityTests() {
    std::printf("--- auto quality\n");
    g_timesResult = OTMF_ERR_NOT_SUPPORTED; // first a GPU without timestamps
    OtmfHostApi host = makeHostKeys(true);
    addRace(host);
    OtmfPluginCallbacks cb = start(host);
    loadMap(cb, "QualityMap");
    tmvs_test_auto(0);
    tmvs_test_select("Vibrant");
    tmvs_test_level(static_cast<int32_t>(Intensity::High));
    frame(cb, 200);
    const std::map<std::string, std::string> saved = g_settings;
    std::map<std::string, float> full;
    for (auto& p : g_params) full[p.first] = p.second.v[0];
    const auto lower = [&] {
        int n = 0;
        for (auto& p : g_params) n += p.second.v[0] < full[p.first] ? 1 : 0;
        return n;
    };
    g_frameSeconds = 1.0 / 40.0;
    frame(cb, 40 * 16); // 19.3 s since the map loaded
    check(tmvs_test_reduced() == 0, "40 FPS, target 60: nothing in the first 20 s");
    frame(cb, 40 * 24);
    check(tmvs_test_reduced() >= 3 && lower() >= 3, std::string("then one effect after the other off: ") + tmvs_test_summary());
    check(g_settings == saved, "nothing of it is saved");
    check(stateField("preset") == "Vibrant", "the preset stays Vibrant");
    g_hotkeys[1].cb(g_hotkeys[1].user); // the header and the Performance page say it
    tmvs_test_page(4);
    frame(cb, 3);
    g_hotkeys[1].cb(g_hotkeys[1].user);
    tmvs_test_edit("AutoQuality", 0.0f);
    frame(cb, 3);
    check(tmvs_test_reduced() == 0 && lower() == 0, "auto quality off: every value back");
    tmvs_test_edit("AutoQuality", 1.0f);
    frame(cb, 40 * 30);
    check(tmvs_test_reduced() > 0, "on again: cuts again");
    g_frameSeconds = 1.0 / 144.0;
    frame(cb, 144 * 120);
    check(tmvs_test_reduced() == 0 && lower() == 0, "144 FPS: every effect back");
    tmvs_test_edit("TargetFPS", 30.0f);
    g_frameSeconds = 1.0 / 40.0;
    frame(cb, 40 * 60);
    check(tmvs_test_reduced() == 0, "target 30: 40 FPS is enough");
    g_gameState = OTMF_STATE_MAIN_MENU;
    frame(cb, 40 * 10); // as in TMVS a window counts if more than half of it was in the race: let the last one end with target 30
    tmvs_test_edit("TargetFPS", 60.0f);
    frame(cb, 40 * 60);
    check(tmvs_test_reduced() == 0, "the menus are not measured");
    g_gameState = OTMF_STATE_SOLO_RACE;
    g_frameFlags = OTMF_FRAME_BACKGROUND;
    frame(cb, 40 * 60);
    check(tmvs_test_reduced() == 0, "nor frames without focus");
    g_frameFlags = 0;
    frame(cb, 40 * 18);
    check(tmvs_test_reduced() == 0, "and 20 s of waiting after them");

    // ---- with GPU times
    static const OtmfGpuPassTime heavy[] = {{"scene/opaque", 6.0f}, {"tmvs/OcclusionShadow", 4.0f}, {"tmvs/GI", 3.0f}, {"tmvs/Reflect", 5.0f},
                                            {"tmvs/LinearDepth", 1.0f}, {"pack/tmvs-look/final", 1.0f}};
    static const OtmfGpuPassTime light[] = {{"scene/opaque", 6.0f}, {"tmvs/OcclusionShadow", 0.5f}, {"tmvs/GI", 0.5f}, {"tmvs/Reflect", 0.5f}};
    const auto fresh = [&] { // nothing off, no waiting time but the map start's
        tmvs_test_edit("AutoQuality", 0.0f);
        frame(cb, 2);
        tmvs_test_edit("AutoQuality", 1.0f);
        loadMap(cb, "QualityMap");
        g_frameSeconds = 1.0 / 40.0;
    };
    g_timesResult = OTMF_OK;
    g_times = heavy;
    g_timesCount = 0;
    fresh();
    frame(cb, 40 * 60);
    check(tmvs_test_reduced() == 0, "GPU times not there yet: nothing decided");
    g_timesCount = 6;
    fresh();
    for (int i = 0; i < 40 * 40 && !tmvs_test_reduced(); i++) frame(cb);
    check(tmvs_test_reduced() == 3 && !std::strcmp(tmvs_test_summary(), "GI, fewer samples, reflections, grass detail, water"), std::string("GPU-bound, 8.8 ms missing: just enough of the measured cost off at once: ") + tmvs_test_summary());
    frame(cb, 40 * 6);
    check(tmvs_test_reduced() == 0, "it won nothing: the effects are back");
    frame(cb, 40 * 60);
    check(tmvs_test_reduced() == 0, "... and stay on");
    g_times = light;
    g_timesCount = 4;
    fresh();
    frame(cb, 40 * 180);
    check(tmvs_test_reduced() == 0, "the CPU holds 40 FPS (effects 1.5 of 25 ms): nothing turned off in three minutes");
    g_timesCalls = 0;
    frame(cb, 40);
    check(g_timesCalls >= 39, "GPU times are asked for each frame in a race");
    tmvs_test_edit("AutoQuality", 0.0f);
    frame(cb);
    g_timesCalls = 0;
    frame(cb, 40);
    check(g_timesCalls == 0, "... not with auto quality off");
    tmvs_test_edit("AutoQuality", 1.0f);
    g_gameState = OTMF_STATE_MAIN_MENU;
    frame(cb);
    g_timesCalls = 0;
    frame(cb, 40);
    check(g_timesCalls == 0, "... not in the menus");
    g_gameState = OTMF_STATE_SOLO_RACE;
    // something off in the race, then the menus
    g_times = heavy;
    g_timesCount = 6;
    fresh();
    for (int i = 0; i < 40 * 40 && !tmvs_test_reduced(); i++) frame(cb);
    frame(cb);
    const int inRace = lower();
    g_gameState = OTMF_STATE_MAIN_MENU;
    frame(cb);
    check(inRace > 0 && tmvs_test_reduced() > 0 && lower() == 0, "in the menus the host has the full values: a video export starts there");
    g_gameState = OTMF_STATE_SOLO_RACE;
    g_times = kTimes;
    g_timesCount = 10;
    g_frameSeconds = 1.0 / 60.0;
    cb.shutdown();
}
