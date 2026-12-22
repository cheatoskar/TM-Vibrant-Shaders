// Our menu hides OpenTMF's widgets (TMVS: src/plugin.cpp, horizon::photoMode), for fake_host_test.cpp (included in its
// unnamed namespace). The fake host draws no widget while a photo or capture flag is on and its own menu is closed.

int g_otherDrawn = 0; // another plugin's widget, as WR Hunter's
void drawOther(void*) { g_otherDrawn++; }

void widgetTests() {
    std::printf("--- our menu hides OpenTMF's widgets\n");
    g_gameState = OTMF_STATE_SOLO_RACE;
    g_hostFlags = 0;
    g_hostMenu = 0;
    g_frameFlags = 0;
    g_widgetHidden = false;
    g_widgetTab = 0;
    g_widgetScale = 1.0f;
    g_widget = ImVec2(300.0f, 500.0f);
    g_frameSeconds = 1.0 / 60.0;
    const char* const kSplits = "Split times##tmvs";
    OtmfPluginCallbacks cb = {};
    const auto addOther = [] {
        OtmfPanelDef d = {};
        d.size = sizeof(d);
        d.key = "wr-hunter";
        d.title = "WR Hunter";
        d.flags = OTMF_PANEL_HUD;
        d.draw = &drawOther;
        g_panels.push_back(d);
    };
    const auto other = [&] { // is it on the screen in the next frame
        g_otherDrawn = 0;
        frame(cb);
        return g_otherDrawn > 0;
    };
    const auto key = [&] { g_hotkeys[1].cb(g_hotkeys[1].user); };
    const auto inPlace = [&] {
        const ImGuiWindow* w = ImGui::FindWindowByName(kSplits);
        const ImVec2 pad = ImGui::GetStyle().WindowPadding;
        return w && w->Active && std::fabs(w->Pos.x - g_widget.x - pad.x) < 1.0f && std::fabs(w->Pos.y - g_widget.y - pad.y) < 1.0f;
    };
    const auto race = [&](const char* map) {
        loadMap(cb, map);
        restart(cb);
        frame(cb, 12);
    };

    g_pluginFlags = 0;
    OtmfHostApi host = makeHostKeys(true);
    addRace(host);
    cb = start(host);
    addOther();
    tmvs_test_value("Misc.Splits", 1.0f);
    tmvs_test_value("Misc.SplitAttached", 1.0f);
    race("WidgetMap");
    check(other() && inPlace() && !g_pluginFlags, "menu closed: the widgets and the split times are there");
    key();
    check(!other(), "F8: the other plugins' widgets go in the same frame");
    check(g_pluginFlags == OTMF_HOST_FLAG_PHOTO, "with the photo flag alone");
    bool there = true, gone = true;
    for (int i = 0; i < 120; i++) {
        gone = !other() && gone;
        there = drawn(kSplits) && inPlace() && there;
    }
    check(gone, "and stay away");
    check(there, "my split times stay in their place in each of 120 frames");
    check(drawn("TM Vibrant Shaders"), "so does the menu");
    key();
    check(other() && inPlace() && !g_pluginFlags, "F8 again: the widgets are back in the same frame");
    there = true;
    for (int i = 0; i < 20; i++) {
        frame(cb);
        there = inPlace() && there;
    }
    check(there, "without a gap in the split times");
    g_widget = ImVec2(500.0f, 300.0f);
    frame(cb, 2);
    check(inPlace(), "and they follow their widget again");
    key();
    frame(cb, 2);
    g_escape = 2;
    frame(cb, 2);
    check(tmvs_test_window_open() == 0 && other() && !g_pluginFlags, "closed with Esc: back");

    std::printf("--- with OpenTMF's own menu\n");
    key();
    check(!other(), "our menu open: gone");
    g_hostMenu = 1;
    check(other() && !g_pluginFlags, "OpenTMF's menu opens: its widgets stay, as Horizon's");
    g_widget = ImVec2(620.0f, 420.0f);
    frame(cb, 2);
    check(inPlace(), "moved in it: the split times follow");
    g_widgetHidden = true;
    frame(cb, 2);
    check(!drawn(kSplits), "hidden in it: hidden");
    g_hostMenu = 0;
    frame(cb, 20);
    check(!drawn(kSplits) && g_pluginFlags, "OpenTMF's menu closed, ours open: they stay hidden");
    race("OtherWidgetMap");
    check(!drawn(kSplits) && g_pluginFlags, "on another map too, and the wait for their widget ends");
    g_hostMenu = 1;
    g_widgetHidden = false;
    frame(cb, 3);
    g_hostMenu = 0;
    frame(cb, 3);
    check(inPlace() && g_pluginFlags, "shown again there: they are back");

    std::printf("--- the menu open the whole time\n");
    event(cb, OTMF_EVENT_MENU_ENTERED);
    check(!g_pluginFlags, "leaving the map takes the flag back");
    loadMap(cb, "WidgetMap");
    restart(cb);
    frame(cb, 12);
    check(inPlace() && !other(), "another map: hidden again, the split times in their place");
    event(cb, OTMF_EVENT_MAP_LOADED);
    check(!g_pluginFlags, "a map load takes the flag back until the next frame");
    frame(cb, 12);
    tmvs_test_value("Misc.SplitAttached", 0.0f);
    frame(cb, 3);
    check(drawn(kSplits) && !other(), "Automatic place off: there, the widgets gone");
    g_widget = ImVec2(200.0f, 350.0f);
    tmvs_test_value("Misc.SplitAttached", 1.0f);
    frame(cb, 12);
    check(inPlace() && !other(), "on again with the menu open: OpenTMF gives them a place first");

    std::printf("--- photo mode, a screenshot and a video while the menu is open\n");
    for (uint32_t flag : {OTMF_HOST_FLAG_PHOTO, OTMF_HOST_FLAG_CAPTURE}) {
        const std::string name = flag == OTMF_HOST_FLAG_PHOTO ? "photo" : "capture";
        g_hostFlags = flag;
        frame(cb, 2);
        check(!drawn(kSplits), "OpenTMF's own " + name + " flag beside ours: the split times go");
        check(hostFlags() & flag, "the flag is on");
        g_hostFlags = 0;
        frame(cb, 3);
        check(inPlace() && g_pluginFlags == OTMF_HOST_FLAG_PHOTO, "and come back after it, ours still on");
    }

    std::printf("--- off, on, and the end\n");
    if (cb.set_enabled) cb.set_enabled(0);
    check(!g_pluginFlags, "switched off with the menu open: the flag is taken back");
    if (cb.set_enabled) cb.set_enabled(1);
    frame(cb, 12);
    check(other() && inPlace() && !g_pluginFlags, "on again: the menu is closed and the widgets are there");
    key();
    frame(cb, 2);
    check(g_pluginFlags != 0, "the menu again: hidden");
    cb.shutdown();
    check(!g_pluginFlags, "the plugin ends with the menu open: taken back");

    std::printf("--- an OpenTMF without set_host_flag\n");
    host.set_host_flag = nullptr;
    cb = start(host);
    addOther();
    race("WidgetMap");
    key();
    frame(cb, 3);
    check(other() && inPlace() && !g_pluginFlags, "everything stays on the screen");
    cb.shutdown();

    std::printf("--- OpenTMF's photo mode that sets no flag\n");
    resetPhoto();
    OtmfHostApi withPhoto = makeHostPhoto();
    addRace(withPhoto);
    cb = start(withPhoto);
    race("WidgetMap");
    key();
    frame(cb, 3);
    check(inPlace() && g_pluginFlags, "the menu open: the split times are there");
    photoFlag(OTMF_PHOTO_ACTIVE, true);
    frame(cb, 3);
    check(!drawn(kSplits), "in photo mode they are not");
    photoFlag(OTMF_PHOTO_ACTIVE, false);
    frame(cb, 3);
    check(inPlace(), "after it they are");
    cb.shutdown();
    resetPhoto();

    std::printf("--- auto quality with the menu open\n");
    g_timesResult = OTMF_ERR_NOT_SUPPORTED;
    host = makeHostKeys(true);
    addRace(host);
    cb = start(host);
    loadMap(cb, "QualityMap");
    tmvs_test_auto(0);
    tmvs_test_select("Vibrant");
    tmvs_test_level(static_cast<int32_t>(Intensity::High));
    tmvs_test_edit("AutoQuality", 1.0f);
    tmvs_test_edit("TargetFPS", 60.0f);
    key();
    frame(cb, 12); // the split times get their place first
    check(g_pluginFlags != 0, "the menu is open");
    g_frameSeconds = 1.0 / 40.0;
    g_hostFlags = OTMF_HOST_FLAG_PHOTO;
    frame(cb, 40 * 60);
    check(tmvs_test_reduced() == 0, "OpenTMF's photo flag beside ours: nothing is measured");
    g_hostFlags = 0;
    frame(cb, 40 * 60);
    check(tmvs_test_reduced() > 0, std::string("without it: measured, 40 of 60 FPS turns effects off: ") + tmvs_test_summary());
    key();
    cb.shutdown();
    g_timesResult = OTMF_OK;
    g_frameSeconds = 1.0 / 60.0;
    for (const char* k : {"Misc.Splits", "Misc.SplitAttached"}) g_settings.erase(k);
}
