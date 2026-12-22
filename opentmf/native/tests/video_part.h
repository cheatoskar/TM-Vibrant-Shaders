// The video export's settings for fake_host_test.cpp (included in its unnamed namespace): what the host has when the
// export starts from the menus, and which rows are free.
void videoTests() {
    std::printf("--- video export\n");
    const auto row = [](FieldId f) { return support(kFields[f]); };
    const std::vector<std::string> kept = g_unknownKeys;
    const std::map<std::string, std::string> settings = g_settings;
    const int32_t state = g_gameState;
    g_settings.clear();
    g_settings["Settings.VideoCodec"] = "0"; // "Game's AVI", from an earlier build of the menu

    g_unknownKeys.clear();
    OtmfHostApi host = makeHostKeys(true);
    OtmfPluginCallbacks cb = start(host);
    g_gameState = OTMF_STATE_MAIN_MENU;
    frame(cb, 2);
    for (FieldId f : {F_VideoCodec, F_VideoQuality, F_Video10Bit, F_VideoBitrate, F_VideoEncoder, F_VideoFfmpegPreset, F_VideoOwnFrames, F_VideoShutter,
                      F_VideoAspect, F_VideoGrain, F_VideoExportBest})
        check(row(f) == Support::Works, std::string(kFields[f].key) + " is free");
    for (FieldId f : {F_VideoLensDof, F_VideoSoundRender, F_VideoHdrPeak, F_VideoHdrWhite}) check(row(f) == Support::Locked, std::string(kFields[f].key) + " is locked");
    check(row(F_VideoHdr) != Support::Works, "no HDR10");
    check(g_params["VideoCodec"].v[0] == 1.0f && g_params["VideoQuality"].v[0] == 80.0f && g_params["VideoShutter"].v[0] == 360.0f &&
              near(g_params["VideoGrain"].v[0], 0.5f),
          "TMVS' defaults on the host, no AVI");
    tmvs_test_edit("VideoCodec", 2.0f);
    tmvs_test_edit("VideoAspect", 2.0f);
    tmvs_test_edit("VideoBitrate", 8.0f);
    tmvs_test_edit("Quality", 0.0f);
    frame(cb);
    check(g_params["VideoCodec"].v[0] == 2.0f && g_params["VideoAspect"].v[0] == 2.0f && g_params["VideoBitrate"].v[0] == 8.0f, "changes follow");
    check(g_params["VideoExportBest"].v[0] == 1.0f && g_params["Quality"].v[0] == 0.0f, "in the menus with Best export quality: your own Quality stays");
    g_gameState = OTMF_STATE_SOLO_RACE;
    frame(cb);
    check(g_params["Quality"].v[0] == 0.0f, "in a race: your own Quality");
    g_gameState = OTMF_STATE_MAIN_MENU;
    tmvs_test_edit("VideoExportBest", 0.0f);
    frame(cb);
    check(g_params["VideoExportBest"].v[0] == 0.0f && g_params["Quality"].v[0] == 0.0f, "Best export quality off: the host knows");
    cb.shutdown();

    // an OpenTMF without the keys
    g_unknownKeys = kept;
    cb = start(host);
    check(row(F_VideoCodec) == Support::WaitsHost && row(F_VideoAspect) == Support::WaitsHost && row(F_VideoExportBest) == Support::WaitsHost && row(F_VideoGrain) == Support::Works, "without the keys: they wait");
    cb.shutdown();
    g_settings = settings;
    g_gameState = state;
}

void clipsTests() {
    std::printf("--- clips\n");
    const std::map<std::string, std::string> settings = g_settings;
    g_settings["Clips.Enabled"] = "1";
    g_settings["General.MenuPage"] = "10"; // the Clips page
    const auto openMenu = [](const OtmfPluginCallbacks& cb) {
        if (!tmvs_test_window_open()) g_hotkeys[1].cb(g_hotkeys[1].user);
        frame(cb, 3);
    };

    // An OpenTMF that ends before the two functions, one without them, one that cannot record here: a page, no keys.
    for (int fake : {-1, 0, 1}) {
        g_clipsFake = std::max(fake, 0);
        OtmfHostApi host = makeHostKeys(true);
        host.size = sizeof(host);
        if (fake < 0) {
            host.size = static_cast<uint32_t>(offsetof(OtmfHostApi, clips_get_state));
            host.clips_get_state = [](OtmfPluginHandle, OtmfClipsState*) -> OtmfResult { std::abort(); }; // must not be read
        }
        addRace(host);
        OtmfPluginCallbacks cb = start(host);
        const clips::Support want = fake == 1 ? clips::Support::NotHere : clips::Support::Missing;
        check(clips::support() == want && g_hotkeys.size() == 2, fake < 0 ? "a shorter table: no clips, no keys" : fake ? "NOT_SUPPORTED: no keys" : "null functions: no keys");
        loadMap(cb, "ClipMap");
        restart(cb);
        finish(cb, 9000, 200.0f, 3);
        openMenu(cb);
        check(g_clipSaves.empty() && !drawn("##clipToast"), "nothing saved, no message");
        cb.shutdown();
    }

    g_clipsFake = 2;
    OtmfHostApi host = makeHostKeys(true);
    addRace(host);
    OtmfPluginCallbacks cb = start(host);
    check(g_hotkeys.size() == 5 && g_hotkeys[2].key == "F4" && g_hotkeys[3].key == "Ctrl+F4" && g_hotkeys[4].key == "Ctrl+Shift+F4", "it records: F4, Ctrl+F4, Ctrl+Shift+F4");
    check((g_subscribed & (1u << OTMF_EVENT_CHECKPOINT)) != 0, "subscribed to the checkpoints");
    loadMap(cb, "ClipMap2");
    restart(cb);
    checkpoint(cb, 3000, 200.0f);
    // The finish 30 frames before its event. Not finish(): its clock runs twice as fast there, the run would start earlier.
    drive(cb, 9000, 200.0f);
    g_cps.push_back(9000);
    frame(cb);
    drive(cb, 9000 + 30 * 17, 100.0f);
    g_car.flags = OTMF_CAR_VALID | OTMF_CAR_FINISHED;
    event(cb, OTMF_EVENT_FINISH, 9000);
    frame(cb);
    check(g_clipSaves.size() == 1, "a first finish is a best: saved");
    if (g_clipSaves.size() == 1) {
        const FakeSave save = g_clipSaves[0];
        g_clipSaves.clear();
        check(std::fabs(save.to - save.from - 15.0) < 0.2, "3 s before the start to 3 s after the finish (" + std::to_string(save.to - save.from) + " s)");
        check(save.name.find("_0-09.00") != std::string::npos, save.name);
        OtmfClipSaved done = {};
        done.size = sizeof(done);
        done.result = OTMF_OK;
        done.path = "x.mp4";
        done.message = "";
        done.seconds = 15.0f;
        save.cb(save.user, &done);
        frame(cb);
        check(clips::toast().text == "Clip saved 0:09.00" && drawn("##clipToast"), clips::toast().text);
    }
    g_hotkeys[2].cb(g_hotkeys[2].user);
    check(g_clipSaves.size() == 1 && near(static_cast<float>(g_clipSaves[0].to - g_clipSaves[0].from), 30.0f), "F4: the last 30 s");
    if (!g_clipSaves.empty()) {
        OtmfClipSaved failed = {};
        failed.size = sizeof(failed);
        failed.result = OTMF_ERR_FAILED;
        failed.path = "";
        failed.message = "disk full";
        g_clipSaves[0].cb(g_clipSaves[0].user, &failed);
        check(!clips::toast().ok && clips::toast().text == "Clip not saved", "a failed save says so");
    }
    const std::map<std::string, std::string> before = g_settings;
    openMenu(cb);
    frame(cb, 5);
    check(g_settings["Clips.Enabled"] == "1" && before.count("Clips.SoundSource") == g_settings.count("Clips.SoundSource"), "drawing the page changes nothing");
    cb.shutdown();
    g_clipsFake = 0;
    g_clipSaves.clear();
    g_settings = settings;
}
