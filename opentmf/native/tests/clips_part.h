// OpenTMF's recorder for fake_host_test.cpp (included in its unnamed namespace, before makeHostKeys), and clips over the
// real functions of opentmf_plugin.h: the state, a save with its callback, the keys and the message.
int g_clipsFake = 0; // 0: an OpenTMF without the two functions, 1: not on this system (NOT_SUPPORTED), 2: records
struct FakeSave {
    double from, to;
    std::string name;
    OtmfClipSavedCallback cb;
    void* user;
};
std::vector<FakeSave> g_clipSaves;
std::string g_clipFolder = "clips-of-the-test";
uint32_t g_clipStatus = OTMF_CLIPS_RUNNING;

template <size_t N> void put(char (&to)[N], const std::string& text) {
    std::memset(to, 0, N);
    std::memcpy(to, text.data(), std::min(N - 1, text.size()));
}

OtmfResult clipsGetState(OtmfPluginHandle, OtmfClipsState* out) {
    if (g_clipsFake != 2) return OTMF_ERR_NOT_SUPPORTED;
    if (out->size != sizeof(OtmfClipsState)) return OTMF_ERR_INVALID_ARG;
    const auto on = g_settings.find("Clips.Enabled");
    out->status = on != g_settings.end() && on->second != "0" ? g_clipStatus : OTMF_CLIPS_OFF;
    out->width = 1920;
    out->height = 1080;
    out->now_s = seconds();
    out->oldest_s = seconds() - 60.0;
    out->buffer_seconds = 60;
    out->buffer_max = 341;
    out->buffer_bytes = 90u << 20;
    out->full_bytes = 91u << 20;
    out->saves = static_cast<uint32_t>(g_clipSaves.size());
    out->sounds = 1;
    put(out->encoder, "NVENC H.264");
    put(out->message, g_clipStatus == OTMF_CLIPS_FAILED ? "no encoder" : "");
    put(out->folder, g_clipFolder);
    return OTMF_OK;
}
OtmfResult clipsSave(OtmfPluginHandle, double from, double to, const char* name, OtmfClipSavedCallback cb, void* user) {
    if (g_clipsFake != 2) return OTMF_ERR_NOT_SUPPORTED;
    if (!name || !*name || !(to > from) || to > seconds() + 60.0) return OTMF_ERR_INVALID_ARG;
    g_clipSaves.push_back({from, to, name, cb, user});
    return OTMF_OK;
}
void addClips(OtmfHostApi& a) {
    if (!g_clipsFake) return;
    a.size = sizeof(a); // photo mode's two functions stay null unless makeHostPhoto sets them
    a.clips_get_state = &clipsGetState;
    a.clips_save = &clipsSave;
}
