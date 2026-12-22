// Rows OpenTMF cannot do, for fake_host_test.cpp (included in its unnamed namespace): the mouse clicks everything on the
// pages that have such rows, in every theme, and none of their values may change. With an OpenTMF that has it all the same
// clicks change them.

struct PageClicks {
    int items = 0, disabled = 0;
};

// Clicks each item of the open page once, a list's last entry too.
PageClicks clickPage(const OtmfPluginCallbacks& cb, int page) {
    PageClicks out;
    ImGuiIO& io = ImGui::GetIO();
    ImGuiContext& g = *ImGui::GetCurrentContext();
    const auto press = [&](ImVec2 at) {
        io.AddMousePosEvent(at.x, at.y);
        frame(cb);
        io.AddMouseButtonEvent(0, true);
        frame(cb);
        io.AddMouseButtonEvent(0, false);
        frame(cb);
    };
    tmvs_test_page(page);
    io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
    frame(cb, 4);
    std::vector<ImGuiID> seen;
    for (float y = 0.0f;;) {
        ImGuiWindow* rows = nullptr; // the part of the page that scrolls (as in takeShots)
        for (ImGuiWindow* w : g.Windows) {
            if (!w->Active || !std::strstr(w->Name, "TM Vibrant Shaders/page_")) continue;
            if (!rows || std::strstr(w->Name, "tmvsRows")) rows = w;
        }
        if (!rows) break;
        const float max = rows->ScrollMax.y;
        ImGui::SetScrollY(rows, std::min(y, max));
        frame(cb, 2);
        const ImRect r = rows->InnerRect;
        for (float py = r.Min.y + 5.0f; py < r.Max.y; py += 14.0f) {
            for (float px = r.Min.x + 6.0f; px < r.Max.x; px += 34.0f) {
                io.AddMousePosEvent(px, py);
                frame(cb);
                const ImGuiID id = g.HoveredId;
                if (!id || std::find(seen.begin(), seen.end(), id) != seen.end()) continue;
                seen.push_back(id);
                out.items++;
                out.disabled += g.HoveredIdIsDisabled ? 1 : 0;
                press(ImVec2(px, py));
                if (!g.OpenPopupStack.empty()) {
                    frame(cb);
                    if (const ImGuiWindow* list = g.OpenPopupStack.back().Window) press(ImVec2(list->Pos.x + 20.0f, list->Pos.y + list->Size.y - 14.0f));
                    if (!g.OpenPopupStack.empty()) ImGui::ClosePopupToLevel(0, false);
                }
            }
        }
        if (y >= max) break;
        y += std::max(100.0f, r.GetHeight() - 60.0f);
    }
    io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
    tmvs_test_edit("VideoSoundRender", 1.0f); // so that everything is saved
    frame(cb, 110);
    return out;
}

void lockTests() {
    std::printf("--- rows OpenTMF cannot do\n");
    const std::vector<std::string> kept = g_unknownKeys;
    const std::map<std::string, std::string> settings = g_settings;
    const OtmfStyle style = g_style;
    ImGuiPlatformIO& platform = ImGui::GetPlatformIO();
    const auto clipboard = platform.Platform_SetClipboardTextFn;
    platform.Platform_SetClipboardTextFn = [](ImGuiContext*, const char*) {}; // "Open folder" copies here: not into mine
    const struct {
        int id;
        const char* name;
    } pages[] = {{7, "Video"}, {10, "Clips"}, {9, "Misc"}, {4, "Performance"}, {5, "Settings"}};
    // What the pages save of their own, not a setting of the shaders. The minimap and Hide editor are in no OpenTMF yet.
    const std::vector<std::string> needsHost = {"General.PhotoTiles", "General.MapFileNames", "General.SplitPhotoLabels"};
    const auto starts = [](const std::string& s, const char* with) { return s.rfind(with, 0) == 0; };

    for (const bool full : {false, true}) {
        g_unknownKeys.clear();
        if (!full) {
            for (const FieldDef& f : kFields) {
                if (f.hostKey && (starts(f.key, "Video") || std::find(kept.begin(), kept.end(), f.key) != kept.end())) g_unknownKeys.push_back(f.key);
            }
        }
        g_clipsFake = full ? 2 : 0;
        g_settings = settings;
        for (auto it = g_settings.begin(); it != g_settings.end();) it = starts(it->first, "Clips.") || starts(it->first, "Misc.Minimap") ? g_settings.erase(it) : std::next(it);
        if (full) g_settings["Clips.Enabled"] = "0";
        g_settings["Misc.Minimap"] = "1"; // from an earlier build: its other rows are there too
        OtmfHostApi host = full ? makeHostPhoto() : makeHostKeys(true);
        OtmfPluginCallbacks cb = start(host);
        tmvs_test_auto(0);
        if (!tmvs_test_window_open()) g_hotkeys[1].cb(g_hotkeys[1].user);
        for (const auto& page : pages) { // a value drawn for the first time is saved as its default
            tmvs_test_page(page.id);
            frame(cb, 3);
        }
        tmvs_test_edit("VideoSoundRender", 1.0f);
        frame(cb, 110);

        std::set<std::string> moved;
        int disabled = 0;
        for (const uint32_t theme : {OTMF_THEME_STADIUM, OTMF_THEME_EXCHANGE, OTMF_THEME_CLASSIC}) {
            g_style.theme = theme;
            for (const auto& page : pages) {
                const std::map<std::string, std::string> before = g_settings;
                const PageClicks n = clickPage(cb, page.id);
                disabled += n.disabled;
                std::string wrong;
                for (const auto& kv : g_settings) {
                    const auto was = before.find(kv.first);
                    if (was != before.end() && was->second == kv.second) continue;
                    moved.insert(kv.first);
                    bool locked = starts(kv.first, "Misc.Minimap") || kv.first == "General.PhotoHideEditor" || kv.first == "General.CheckForUpdates";
                    if (!full) locked |= starts(kv.first, "Clips.") || std::find(needsHost.begin(), needsHost.end(), kv.first) != needsHost.end();
                    for (const FieldDef& f : kFields) {
                        if (supported(f) && isMachineSetting(f) && kv.first == std::string("Settings.") + f.key && support(f) != Support::Works) locked = true;
                    }
                    if (locked) wrong += " " + kv.first + "=" + kv.second;
                }
                check(n.items > 2 && wrong.empty(), std::string(full ? "all keys" : "no keys") + ", theme " + std::to_string(theme) + ", " + page.name + ": " +
                                                        std::to_string(n.items) + " items clicked, no locked value changed" + wrong);
            }
        }
        check(disabled > 0, std::to_string(disabled) + " of them locked");
        std::string still;
        std::vector<std::string> free = {"General.PhotoHideCar", "General.PhotoHideHud", "Settings.VideoGrain", "Settings.TextureFiltering"};
        if (full) {
            for (const char* k : {"General.MapFileNames", "Clips.Enabled", "Clips.Before", "Clips.Bitrate", "Clips.Height", "Settings.VideoCodec", "Settings.VideoQuality", "Settings.VideoOwnFrames",
                                  "Settings.VideoAspect", "Settings.VideoEncoder", "Settings.RenderScale", "Settings.GameNight", "Settings.EngineMoon"})
                free.push_back(k);
        }
        for (const std::string& k : free) still += moved.count(k) ? "" : " " + k;
        check(still.empty(), std::string(full ? "all keys" : "no keys") + ": what OpenTMF can do changes" + (still.empty() ? "" : ", but not" + still));
        cb.shutdown();
    }

    // clips_get_state answers NOT_SUPPORTED: a line of text, nothing to click
    g_clipsFake = 1;
    OtmfHostApi host = makeHostKeys(true);
    OtmfPluginCallbacks cb = start(host);
    if (!tmvs_test_window_open()) g_hotkeys[1].cb(g_hotkeys[1].user);
    const std::string was = g_settings["Clips.Enabled"];
    const PageClicks n = clickPage(cb, 10);
    check(clips::support() == clips::Support::NotHere && n.items == 0 && g_settings["Clips.Enabled"] == was, "NOT_SUPPORTED: nothing to click on the Clips page (" + std::to_string(n.items) + ")");
    cb.shutdown();

    g_unknownKeys = kept;
    g_settings = settings;
    g_style = style;
    platform.Platform_SetClipboardTextFn = clipboard;
    g_clipsFake = 0;
    g_clipSaves.clear();
}
