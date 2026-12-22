// Photo mode, clips, auto quality and the video export in one host (included in fake_host_test.cpp's unnamed namespace).
void togetherTests() {
    std::printf("--- photo mode, clips and auto quality together\n");
    const std::map<std::string, std::string> settings = g_settings;
    const std::vector<std::string> unknown = g_unknownKeys;
    g_settings.clear();
    g_settings["Clips.Enabled"] = "1";
    g_unknownKeys.clear();
    resetPhoto();
    g_clipsFake = 2;
    g_clipSaves.clear();
    OtmfHostApi host = makeHostPhoto();
    addRace(host);
    OtmfPluginCallbacks cb = start(host);
    std::vector<std::string> keys;
    for (const Hotkey& k : g_hotkeys) keys.push_back(k.key);
    check(keys == std::vector<std::string>({"F7", "F8", "Ctrl+F6", "F4", "Ctrl+F4", "Ctrl+Shift+F4"}), "all six keys, each once");
    // OpenTMF's own in photo mode (photo.rs photo_key): F6, Shift+F6, and F12 with every modifier.
    check(std::none_of(keys.begin(), keys.end(), [](const std::string& k) { return k == "F6" || k == "Shift+F6" || k.find("F12") != std::string::npos; }),
          "none of them is one of OpenTMF's photo mode");
    if (keys.size() != 6) return;

    // auto quality: the race lowered, photo mode whole, the race lowered again, the menus whole
    g_timesResult = OTMF_ERR_NOT_SUPPORTED;
    tmvs_test_auto(0);
    tmvs_test_select("Vibrant");
    tmvs_test_level(static_cast<int32_t>(Intensity::High));
    tmvs_test_edit("Quality", 1.0f);
    loadMap(cb, "TogetherMap");
    restart(cb);
    frame(cb, 2);
    std::map<std::string, float> full;
    for (auto& p : g_params) full[p.first] = p.second.v[0];
    const auto lowered = [&] {
        int n = 0;
        for (auto& p : g_params) n += p.second.v[0] < full[p.first] ? 1 : 0;
        return n;
    };
    const auto same = [&] {
        for (auto& p : g_params) {
            if (p.second.v[0] != full[p.first]) return false;
        }
        return true;
    };
    g_frameSeconds = 1.0 / 40.0;
    frame(cb, 40 * 40);
    const int cut = tmvs_test_reduced(), inRace = lowered();
    check(cut > 0 && inRace > 0, "a slow race: effects off");
    photoFlag(OTMF_PHOTO_ACTIVE, true);
    frame(cb, 2);
    check(same(), "photo mode: every value whole");

    // a clip saved in photo mode: the key works, the message shows, in no tile of a hi-res photo and no screenshot
    g_hotkeys[3].cb(g_hotkeys[3].user);
    check(g_clipSaves.size() == 1, "F4 in photo mode saves a clip");
    if (!g_clipSaves.empty()) {
        OtmfClipSaved done = {};
        done.size = sizeof(done);
        done.result = OTMF_OK;
        done.path = "x.mp4";
        done.message = "";
        g_clipSaves[0].cb(g_clipSaves[0].user, &done);
    }
    frame(cb, 2);
    check(drawn("##clipToast") && drawn(kPhotoPanel), "its message beside the panel");
    g_photo.tiles = 4;
    photoFlag(OTMF_PHOTO_BUSY, true);
    frame(cb, 2);
    check(!drawn("##clipToast") && !drawn(kPhotoPanel), "neither in a hi-res photo's tiles");
    g_photo.tiles = 0;
    photoFlag(OTMF_PHOTO_BUSY, false);
    g_hotkeys[2].cb(g_hotkeys[2].user);
    frame(cb, 2);
    check(!drawn(kPhotoPanel) && g_clipSaves.size() == 1, "Ctrl+F6 hides the panel and saves nothing");
    g_hotkeys[2].cb(g_hotkeys[2].user);

    photoFlag(OTMF_PHOTO_ACTIVE, false);
    frame(cb, 2);
    check(tmvs_test_reduced() == cut && lowered() == inRace, "back in the race: the same effects off");
    g_gameState = OTMF_STATE_MAIN_MENU;
    frame(cb, 2);
    check(tmvs_test_reduced() == cut && same(), "the menus, where an export starts: every value whole");
    check(g_params["VideoExportBest"].v[0] == 1.0f && g_params["Quality"].v[0] == 1.0f, "Best export quality is on, and Quality stays as picked");
    g_gameState = OTMF_STATE_SOLO_RACE;
    g_frameSeconds = 1.0 / 60.0;
    g_timesResult = OTMF_OK;
    cb.shutdown();
    resetPhoto();
    g_clipsFake = 0;
    g_clipSaves.clear();
    g_unknownKeys = unknown;
    g_settings = settings;
}

// The plugin off and on again (Mods page) with clips on, and with photo mode open: OpenTMF sends it nothing meanwhile.
void switchedOffClipsTests() {
    std::printf("--- switched off and on with clips and photo mode\n");
    const std::map<std::string, std::string> settings = g_settings;
    g_settings.clear();
    g_settings["Clips.Enabled"] = "1";
    g_settings["Clips.SaveOnFinish"] = "2";
    g_settings["Clips.CheckpointClips"] = "1";
    resetPhoto();
    g_clipsFake = 2;
    g_clipSaves.clear();
    const auto bests = [] { return readFile(g_data + "/clip-bests.ini"); };
    const auto off = [](const OtmfPluginCallbacks& cb) {
        cb.set_enabled(0);
        g_t += 100.0;
    };
    OtmfHostApi host = makeHostPhoto();
    addRace(host);
    OtmfPluginCallbacks cb = start(host);

    loadMap(cb, "ClipsA");
    restart(cb);
    checkpoint(cb, 10000, 200.0f);
    finish(cb, 30000, 200.0f, 0);
    check(bests().find("ClipsA=30000\n") != std::string::npos, "map A's best");
    // off in a run on map A, on in one on map B
    restart(cb);
    checkpoint(cb, 9000, 200.0f);
    off(cb);
    g_clipSaves.clear();
    setMap("ClipsB", "Day");
    g_cps = {4000, 8000};
    g_car.race_time_ms = 8500;
    cb.set_enabled(1);
    frame(cb, 2);
    check(g_clipSaves.empty(), "on again on map B: no clip of sectors it did not see");
    const double started = g_t - 8.5;
    checkpoint(cb, 12000, 200.0f);
    check(g_clipSaves.size() == 1 && std::fabs(g_clipSaves[0].to - g_clipSaves[0].from - 5.0) < 0.3, "the next sector is its own, not the run from the start");
    g_clipSaves.clear();
    finish(cb, 15000, 200.0f, 0);
    check(g_clipSaves.size() == 1 && std::fabs(g_clipSaves[0].from - (started - 3.0)) < 0.5, "the clip starts with this run, not with the one before");
    check(!g_clipSaves.empty() && g_clipSaves[0].name.rfind("ClipsB_", 0) == 0, "named after map B");
    check(bests().find("ClipsA=30000\n") != std::string::npos && bests().find("ClipsB=15000\n") != std::string::npos, "map A keeps its best, map B has its own");
    check(!fs::exists(fs::u8path(g_data) / "clip-bests.ini.tmp"), "no temp file left");

    // another run on the same map while it was off
    restart(cb);
    checkpoint(cb, 5000, 200.0f);
    off(cb);
    g_cps = {4000, 8000};
    g_car.race_time_ms = 9000;
    cb.set_enabled(1);
    frame(cb);
    const double again = g_t - 9.0;
    g_clipSaves.clear();
    finish(cb, 14000, 200.0f, 0);
    check(g_clipSaves.size() == 1 && std::fabs(g_clipSaves[0].from - (again - 3.0)) < 0.5, "another run on the same map: from its own start");

    // photo mode open, off, another map without photo mode, on
    tmvs_test_value("Misc.Splits", 1.0f);
    photoFlag(OTMF_PHOTO_ACTIVE | OTMF_PHOTO_SPLIT, true);
    photo::setOther("Neon");
    frame(cb, 3);
    check(drawn(kPhotoPanel) && drawn(kSplitOther), "photo mode with the compare split");
    off(cb);
    setMap("ClipsC", "Day");
    g_cps.clear();
    photoFlag(OTMF_PHOTO_ACTIVE | OTMF_PHOTO_SPLIT, false);
    g_photo.split_look[0] = 0;
    cb.set_enabled(1);
    restart(cb);
    frame(cb, 3);
    check(!drawn(kPhotoPanel) && !drawn(kSplitOther) && !drawn(kSplitMine), "on again on another map: no panel and no bar left");
    check(drawn("Split times##tmvs"), "... and the split times are back");
    checkpoint(cb, 5000, 200.0f);
    finish(cb, 11000, 200.0f, 0);
    check(bests().find("ClipsC=11000\n") != std::string::npos && bests().find("ClipsB=14000\n") != std::string::npos, "each map its own best");
    // photo mode opened while it was off
    off(cb);
    photoFlag(OTMF_PHOTO_ACTIVE | OTMF_PHOTO_SPLIT, true);
    cb.set_enabled(1);
    frame(cb, 3);
    check(drawn(kPhotoPanel) && drawn(kSplitOther), "photo mode opened while it was off: the panel and the bar are there");

    // the split's other side is my own preset: a change of its file shows within a second or so, the card preview's cache aside
    tmvs_test_select("Neon");
    tmvs_test_save("Split mine");
    photo::setOther("Split mine");
    frame(cb, 3);
    const auto sentContrast = [] {
        const PhotoCall* c = lastPhotoCall(OTMF_PHOTO_SET_SPLIT_LOOK);
        return c ? lookValue(c->text, "Contrast") : std::string();
    };
    const std::string first = sentContrast();
    tmvs_test_edit("Contrast", 1.45f);
    tmvs_test_save("Split mine");
    frame(cb, 90);
    check(!first.empty() && sentContrast() != first && sentContrast().rfind("1.45", 0) == 0, "my preset saved again: the split follows (" + first + " to " + sentContrast() + ")");
    cb.shutdown();
    resetPhoto();
    g_clipsFake = 0;
    g_clipSaves.clear();
    std::error_code ec;
    fs::remove(fs::u8path(g_data) / "looks" / "Split mine.ini", ec);
    g_settings = settings;
}
