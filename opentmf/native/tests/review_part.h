// What I found reading the code on 2026-12-22, for fake_host_test.cpp (included in its unnamed namespace after
// race_part.h): each part failed before its fix.

std::string bestRunFile(const char* uid) { return readFile(g_data + "/splits/" + uid + ".txt"); }

// The plugin off and on again (Mods page). OpenTMF sends it nothing meanwhile and repeats nothing.
void switchedOffTests(const OtmfPluginCallbacks& cb) {
    std::printf("--- switched off, another map, on again\n");
    tmvs_test_value("Misc.Splits", 1.0f);
    tmvs_test_auto(0);
    tmvs_test_select("Neon");
    std::string tag = tmvs_test_share();
    tag = tag.substr(tag.find("[TMVS:"));
    tag = tag.substr(0, tag.find(']') + 1);
    tmvs_test_select("Aurora");
    g_ghosts.clear();
    setMap("ReviewA", "Day", tag.c_str());
    event(cb, OTMF_EVENT_MAP_LOADED);
    frame(cb);
    check(stateField("preset") == "Author's Shader", "map A has an Author's Shader");
    restart(cb);
    checkpoint(cb, 10000, 200.0f);
    checkpoint(cb, 20000, 200.0f);
    finish(cb, 30000, 200.0f, 0);
    const std::string before = bestRunFile("ReviewA");
    check(before.find("10000 20000 30000") == 0, "my best on map A is saved");
    cb.set_enabled(0);
    setMap("ReviewB", "Day");
    g_cps.clear();
    g_car.flags = OTMF_CAR_VALID;
    g_car.race_time_ms = -1500;
    cb.set_enabled(1);
    frame(cb);
    checkField("uid", "ReviewB", "on again: map B");
    checkField("best", "", "no best there");
    check(stateField("preset") == "Aurora", "map A's Author's Shader is gone");
    restart(cb);
    checkpoint(cb, 5000, 200.0f);
    checkpoint(cb, 10000, 200.0f);
    finish(cb, 15000, 200.0f, 0);
    check(bestRunFile("ReviewA") == before, "a faster run on map B leaves map A's best alone");
    check(bestRunFile("ReviewB").find("5000 10000 15000") == 0, "and is map B's best");

    std::printf("--- switched off in the run, on again in the next one\n");
    loadMap(cb, "ReviewC");
    restart(cb);
    checkpoint(cb, 5000, 200.0f);
    checkpoint(cb, 9000, 200.0f);
    cb.set_enabled(0);
    g_cps = {4000, 8000, 12000};
    g_car.race_time_ms = 12500;
    cb.set_enabled(1);
    frame(cb);
    checkField("cps", "", "the run before is not carried on");
    finish(cb, 16000, 200.0f, 0);
    checkField("finished", "1", "the finish is seen");
    checkField("best", "", "a run of two halves is no best");
    check(bestRunFile("ReviewC").empty(), "nor saved");

    std::printf("--- switched off, back in the menus, on again\n");
    cb.set_enabled(0);
    g_inMap = false;
    g_gameState = OTMF_STATE_MAIN_MENU;
    cb.set_enabled(1);
    frame(cb);
    checkField("uid", "", "no map");
    g_gameState = OTMF_STATE_SOLO_RACE;
}

void lateSplitsTests(const OtmfPluginCallbacks& cb) {
    std::printf("--- split times switched on in the middle of a run\n");
    tmvs_test_value("Misc.Splits", 0.0f);
    tmvs_test_value("Misc.FinishEffect", 0.0f);
    loadMap(cb, "ReviewD");
    restart(cb);
    checkpoint(cb, 3000, 200.0f);
    checkpoint(cb, 6000, 200.0f);
    tmvs_test_value("Misc.Splits", 1.0f);
    checkpoint(cb, 9000, 200.0f);
    finish(cb, 12000, 200.0f, 5);
    checkField("finishes", "12000", "its time counts for the session");
    checkField("best", "", "without its first checkpoints it is no best run");
    checkField("sectors", "", "and has no sectors");
    check(bestRunFile("ReviewD").empty(), "nothing saved");
    restart(cb);
    checkpoint(cb, 4000, 200.0f);
    checkpoint(cb, 7000, 200.0f);
    checkpoint(cb, 10000, 200.0f);
    finish(cb, 13000, 200.0f, 5);
    checkField("best", "4000,7000,10000,13000", "the next whole run is");

    // The best run's file is replaced, not written over: what still has the old one open or linked keeps it whole.
    const fs::path file = fs::u8path(g_data) / "splits" / "ReviewD.txt", link = fs::u8path(g_data) / "ReviewD-link.txt";
    std::error_code ec;
    fs::create_hard_link(file, link, ec);
    check(!ec, "a second name for the old file");
    const std::string old = readFile(link.u8string());
    restart(cb);
    checkpoint(cb, 3900, 200.0f);
    checkpoint(cb, 6900, 200.0f);
    checkpoint(cb, 9900, 200.0f);
    finish(cb, 12900, 200.0f, 5);
    check(bestRunFile("ReviewD").find("3900 6900 9900 12900") == 0 && readFile(link.u8string()) == old, "a new best replaces the file, it is never half written");
    check(!fs::exists(fs::u8path(g_data) / "splits" / "ReviewD.txt.tmp"), "no temp file left");
}

void reviewTests(const fs::path& exeDir) {
    std::error_code ec;
    OtmfHostApi host = makeHostKeys(true);
    addRace(host);
    OtmfPluginCallbacks cb = start(host);
    const size_t luts = tmvs_test_luts();
    switchedOffTests(cb);
    lateSplitsTests(cb);

    std::printf("--- a picture that throws\n");
    tmvs_test_select("My look");
    tmvs_test_request_picture("My look");
    frame(cb, 90);
    check(g_viewCb != nullptr, "the picture is asked for");
    tmvs_test_view_throws(1);
    answerView(OTMF_OK); // OpenTMF calls straight into the plugin: an exception would end this program
    tmvs_test_view_throws(0);
    const int calls = g_viewCalls;
    frame(cb, 120);
    check(g_viewCalls == calls, "given up, no exception reaches the host");

    std::printf("--- saved over in another spelling\n");
    if (fs::exists(fs::u8path(g_data) / "looks" / "MY LOOK.ini")) { // the same file: Windows
        tmvs_test_card_line("My look");
        check(tmvs_test_popup("MY LOOK", "A new line"), "it is saved");
        check(std::string(tmvs_test_card_line("My look")) == "A new line", "and its card has the new line at once");
    }
    cb.shutdown();

    std::printf("--- the Shaders page in its own window, the menu closed\n");
    g_settings["Windows.shaders"] = "1,0,1,600,60,560,560,100";
    cb = start(host);
    frame(cb, 200);
    check(drawn("Shaders##tmvsWindow_shaders") && tmvs_test_window_open() == 0, "it stays while I drive");
    std::ofstream(fs::u8path(g_data) / "looks" / "Late.ini", std::ios::binary) << "[Preset]\r\nBloom=0.5\r\n";
    frame(cb, 60 * 5);
    check(!tmvs_test_has_preset("Late"), "the presets folder is not read then");
    const double cardRead = tmvs_test_card_read("My look");
    frame(cb, 60 * 5);
    check(cardRead >= 0.0 && tmvs_test_card_read("My look") == cardRead, "nor your presets' files for their cards");
    g_hotkeys[1].cb(g_hotkeys[1].user);
    frame(cb, 60 * 3);
    check(tmvs_test_has_preset("Late"), "with the menu open it is");
    frame(cb, 60);
    check(tmvs_test_card_read("My look") > cardRead, "and they are");
    g_hotkeys[1].cb(g_hotkeys[1].user);
    frame(cb);
    cb.shutdown();
    g_settings.erase("Windows.shaders");

    std::printf("--- Android: the library runs from a copy without the package's files\n");
    static std::string plugins;
    plugins = fs::absolute(fs::u8path(g_data)).generic_u8string() + "/plugins/";
    const fs::path package = fs::u8path(plugins) / "tmvs-look";
    fs::create_directories(package, ec);
    fs::remove_all(exeDir / "thumbnails-off", ec);
    fs::rename(exeDir / "thumbnails", exeDir / "thumbnails-off", ec);
    fs::copy(exeDir / "thumbnails-off", package / "thumbnails", ec);
    std::ofstream(package / "plugin.json") << "{}";
    g_game.plugins_folder = plugins.c_str();
    cb = start(host);
    check(tmvs_test_pictures() == kPresetCount, "the preset pictures come from <data>/plugins/tmvs-look (" + std::to_string(tmvs_test_pictures()) + ")");
    cb.shutdown();
    g_game.plugins_folder = nullptr;
    fs::rename(exeDir / "thumbnails-off", exeDir / "thumbnails", ec);

    // Last: without the fix Init fails and the adapter calls the plugin no more.
    std::printf("--- a file in the LUT folder whose ending is outside Windows' code page\n");
    fs::create_directories(fs::u8path(g_data) / "luts", ec);
    std::ofstream(fs::u8path(g_data + "/luts/look.\xE7\xAB\x8B\xE6\x96\xB9")) << "x";
    std::ofstream(fs::u8path(g_data + "/luts/Mine.CUBE")) << "x";
    cb = start(host);
    check(tmvs_test_luts() == luts + 1, "the plugin starts and lists the .cube file");
    if (cb.shutdown) cb.shutdown();
}
