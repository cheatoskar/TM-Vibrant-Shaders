#include "clips_host.h"

#include <cstring>

namespace tmvs {
namespace clips {

// Only with an opentmf_plugin.h that has the two functions; their place in the table comes from there alone.
#ifdef OTMF_CLIPS_RUNNING
namespace {

const OtmfHostApi* g_o = nullptr;
OtmfPluginHandle g_p = nullptr;

template <size_t N> std::string text(const char (&s)[N]) {
    const void* end = std::memchr(s, 0, N);
    return std::string(s, end ? static_cast<size_t>(static_cast<const char*>(end) - s) : N);
}

Support hostState(State& out) {
    OtmfClipsState s = {};
    s.size = sizeof(s);
    const OtmfResult r = g_o->clips_get_state(g_p, &s);
    if (r == OTMF_ERR_NOT_SUPPORTED) return Support::NotHere;
    if (r != OTMF_OK) return Support::Missing;
    switch (s.status) {
        case OTMF_CLIPS_STARTING: out.status = State::Starting; break;
        case OTMF_CLIPS_RUNNING: out.status = State::Running; break;
        case OTMF_CLIPS_PAUSED: out.status = State::Paused; break;
        case OTMF_CLIPS_FAILED: out.status = State::Failed; break;
        default: out.status = State::Off; break;
    }
    out.width = static_cast<int>(s.width);
    out.height = static_cast<int>(s.height);
    out.now = s.now_s;
    out.oldest = s.oldest_s;
    out.bufferSeconds = static_cast<int>(s.buffer_seconds);
    out.bufferMax = static_cast<int>(s.buffer_max);
    out.bytes = s.buffer_bytes;
    out.fullBytes = s.full_bytes;
    out.sounds = s.sounds;
    out.encoder = text(s.encoder);
    out.message = text(s.message);
    out.folder = text(s.folder);
    return Support::Works;
}

void saved(void* user, const OtmfClipSaved* clip) {
    const int id = static_cast<int>(reinterpret_cast<intptr_t>(user));
    onSaved(id, clip && clip->result == OTMF_OK, clip && clip->message ? clip->message : "", clip ? clip->seconds : 0.0f);
}

bool hostSave(double from, double to, const std::string& name, int id) {
    return g_o->clips_save(g_p, from, to, name.c_str(), &saved, reinterpret_cast<void*>(static_cast<intptr_t>(id))) == OTMF_OK;
}

} // namespace

Bridge hostBridge(const OtmfHostApi* host, OtmfPluginHandle plugin) {
    g_o = host;
    g_p = plugin;
    if (!OTMF_HAS(OtmfHostApi, host, clips_save) || !host->clips_get_state || !host->clips_save) return {};
    Bridge b;
    b.state = &hostState;
    b.save = &hostSave;
    return b;
}
#else
Bridge hostBridge(const OtmfHostApi*, OtmfPluginHandle) { return {}; }
#endif

} // namespace clips
} // namespace tmvs
