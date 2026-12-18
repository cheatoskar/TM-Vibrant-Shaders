// Offline test of the export's rendered sound (src/oalsoft.h, src/oalrender.h): OpenAL Soft's
// loopback device driven the way the export drives it, without the game and without anything audible.
//
//   tmvs_oalrendertest [soft_oal.dll] [--mp4 out.mp4] [--no-device]
//
// 1. The loopback context's attributes (the game's own list merged in).
// 2. A click started at a stepped frame lands on the sample the video's clock says, for 60 fps,
//    motion blur's 540 sub-frames a second, 29.97 and 24 fps; the totals never drift.
// 3. A looped 1 kHz tone mixed in 1/540 s pieces has its pitch and no seams.
// 4. The output thread (WASAPI) started in export mode: it only ever sends silence to the playback
//    device while the test mixes on its own clock from another thread; then live with no source
//    playing (silence again) for its pace (--no-device skips both).
// 5. --mp4: a short MP4 (moving bars, the click every second) written like the export writes it.
//
// Exit code 0 = passed.
#include "oalsoft.h"
#include "videoencoder.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

using namespace tmshaders;

namespace {

int g_failed = 0;

void expect(bool ok, const char* what) {
    printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) g_failed++;
}

constexpr int AL_BUFFER = 0x1009, AL_LOOPING = 0x1007, AL_SOURCE_RELATIVE = 0x202, AL_FORMAT_MONO16 = 0x1101;
constexpr int AL_SOURCE_STATE = 0x1010, AL_PLAYING = 0x1012;

struct Al {
    void(__cdecl* genBuffers)(int, unsigned*) = nullptr;
    void(__cdecl* bufferData)(unsigned, int, const void*, int, int) = nullptr;
    void(__cdecl* genSources)(int, unsigned*) = nullptr;
    void(__cdecl* sourcei)(unsigned, int, int) = nullptr;
    void(__cdecl* sourcePlay)(unsigned) = nullptr;
    void(__cdecl* sourceStop)(unsigned) = nullptr;
    void(__cdecl* deleteSources)(int, const unsigned*) = nullptr;
    void(__cdecl* deleteBuffers)(int, const unsigned*) = nullptr;
    int(__cdecl* getError)() = nullptr;
    bool load(const oalsoft::Api& api) {
        genBuffers = reinterpret_cast<decltype(genBuffers)>(api.proc("alGenBuffers"));
        bufferData = reinterpret_cast<decltype(bufferData)>(api.proc("alBufferData"));
        genSources = reinterpret_cast<decltype(genSources)>(api.proc("alGenSources"));
        sourcei = reinterpret_cast<decltype(sourcei)>(api.proc("alSourcei"));
        sourcePlay = reinterpret_cast<decltype(sourcePlay)>(api.proc("alSourcePlay"));
        sourceStop = reinterpret_cast<decltype(sourceStop)>(api.proc("alSourceStop"));
        deleteSources = reinterpret_cast<decltype(deleteSources)>(api.proc("alDeleteSources"));
        deleteBuffers = reinterpret_cast<decltype(deleteBuffers)>(api.proc("alDeleteBuffers"));
        getError = reinterpret_cast<decltype(getError)>(api.proc("alGetError"));
        return genBuffers && bufferData && genSources && sourcei && sourcePlay && sourceStop && deleteSources && deleteBuffers && getError;
    }
};

void attributesTest() {
    int out[32];
    const int game[] = {0x1007, 44100, 0x1008, 50, 0}; // ALC_FREQUENCY 44100, ALC_REFRESH 50
    const int n = oalsoft::loopbackAttributes(game, out, 32);
    bool hasRate48 = false, has44 = false, hasRefresh = false;
    for (int i = 0; i + 1 < n; i += 2) {
        if (out[i] == 0x1007 && out[i + 1] == oalsoft::kRate) hasRate48 = true;
        if (out[i + 1] == 44100) has44 = true;
        if (out[i] == 0x1008 && out[i + 1] == 50) hasRefresh = true;
    }
    expect(n == 9 && out[n - 1] == 0, "attributes: three of the loopback's, the game's refresh, the end");
    expect(hasRate48 && !has44 && hasRefresh, "attributes: 48 kHz instead of the game's rate, its other entries kept");
    expect(oalsoft::loopbackAttributes(game, out, 6) == 0, "attributes: too small a list is refused");
    expect(oalsoft::loopbackAttributes(nullptr, out, 32) == 7, "attributes: no list of the game's");
}

// The first sample (either channel) louder than a threshold, from `from`.
int64_t onset(const std::vector<short>& pcm, int64_t from = 0) {
    for (size_t i = static_cast<size_t>(from) * 2; i < pcm.size(); i++) {
        if (std::abs(pcm[i]) > 2000) return static_cast<int64_t>(i / 2);
    }
    return -1;
}

struct ClickCase {
    const char* name;
    double step;
    int steps;    // stepped frames in the run
    int clickAt;  // the stepped frame whose update starts the click
};

void clickTest(const oalsoft::Api& api, void* device, const Al& al, int64_t& latency) {
    // A click: 2 ms of a loud square, then silence (mono: OpenAL Soft pans it to the middle).
    std::vector<short> click(oalsoft::kRate / 10, 0);
    for (int i = 0; i < oalsoft::kRate / 500; i++) click[static_cast<size_t>(i)] = (i / 12) % 2 ? -20000 : 20000;
    unsigned buffer = 0, source = 0;
    al.genBuffers(1, &buffer);
    al.bufferData(buffer, AL_FORMAT_MONO16, click.data(), static_cast<int>(click.size() * sizeof(short)), oalsoft::kRate);
    al.genSources(1, &source);
    al.sourcei(source, AL_BUFFER, static_cast<int>(buffer));
    al.sourcei(source, AL_SOURCE_RELATIVE, 1);
    expect(al.getError() == 0, "click: buffer and source made");
    const ClickCase cases[] = {
        {"60 fps", 1.0 / 60.0, 600, 137},
        {"motion blur 9 sub-frames at 60 fps", 1.0 / 540.0, 5400, 1234},
        {"29.97 fps", 1001.0 / 30000.0, 600, 299},
        {"24 fps", 1.0 / 24.0, 240, 101},
        {"motion blur 25 sub-frames at 30 fps", 1.0 / 750.0, 7500, 4321},
    };
    latency = -1;
    for (const ClickCase& c : cases) {
        oalsoft::StepClock clock;
        std::vector<short> pcm;
        int64_t expected = 0;
        for (int i = 0; i < c.steps; i++) {
            // The game's update of frame i: the click starts in it.
            if (i == c.clickAt) {
                al.sourceStop(source);
                al.sourcePlay(source);
                expected = clock.frames;
            }
            const int n = clock.advance(c.step);
            const size_t at = pcm.size();
            pcm.resize(at + static_cast<size_t>(n) * 2);
            api.renderSamples(device, pcm.data() + at, n);
        }
        const int64_t total = static_cast<int64_t>(c.steps * c.step * oalsoft::kRate + 0.5);
        const int64_t found = onset(pcm);
        char line[256];
        snprintf(line, sizeof(line), "%s: %lld sound frames for %d steps (expected %lld), the click at frame %lld (its step starts at %lld)", c.name,
                 static_cast<long long>(pcm.size() / 2), c.steps, static_cast<long long>(total), static_cast<long long>(found),
                 static_cast<long long>(expected));
        expect(static_cast<int64_t>(pcm.size() / 2) == total, line);
        // OpenAL Soft's own delay (its output limiter looks ahead) is the same in every case.
        const int64_t delay = found - expected;
        if (latency < 0) latency = delay;
        snprintf(line, sizeof(line), "%s: the click %lld frames after its step's start (the first case: %lld)", c.name, static_cast<long long>(delay),
                 static_cast<long long>(latency));
        expect(found >= 0 && delay >= 0 && delay <= 96 && delay == latency, line);
    }
    al.sourceStop(source);
    al.deleteSources(1, &source);
    al.deleteBuffers(1, &buffer);
}

void toneTest(const oalsoft::Api& api, void* device, const Al& al) {
    // 1 kHz, 48 samples a period: a looped buffer of 480 frames (10 periods).
    std::vector<short> tone(480);
    for (size_t i = 0; i < tone.size(); i++) tone[i] = static_cast<short>(12000.0 * std::sin(2.0 * 3.14159265358979 * 1000.0 * i / oalsoft::kRate));
    unsigned buffer = 0, source = 0;
    al.genBuffers(1, &buffer);
    al.bufferData(buffer, AL_FORMAT_MONO16, tone.data(), static_cast<int>(tone.size() * sizeof(short)), oalsoft::kRate);
    al.genSources(1, &source);
    al.sourcei(source, AL_BUFFER, static_cast<int>(buffer));
    al.sourcei(source, AL_SOURCE_RELATIVE, 1);
    al.sourcei(source, AL_LOOPING, 1);
    al.sourcePlay(source);
    oalsoft::StepClock clock;
    std::vector<short> pcm;
    for (int i = 0; i < 540 * 2; i++) {
        const int n = clock.advance(1.0 / 540.0);
        const size_t at = pcm.size();
        pcm.resize(at + static_cast<size_t>(n) * 2);
        api.renderSamples(device, pcm.data() + at, n);
    }
    al.sourceStop(source);
    // The second second (the first has the limiter settling): crossings upwards and the largest step.
    int crossings = 0, biggest = 0;
    const size_t from = oalsoft::kRate, to = 2 * oalsoft::kRate;
    for (size_t i = from + 1; i < to; i++) {
        const int a = pcm[(i - 1) * 2], b = pcm[i * 2];
        if (a < 0 && b >= 0) crossings++;
        biggest = (std::max)(biggest, std::abs(b - a));
    }
    char line[160];
    snprintf(line, sizeof(line), "tone: %d periods in a second of 1/540 s pieces (expected 1000)", crossings);
    expect(crossings >= 999 && crossings <= 1001, line);
    // A sine of amplitude A changes by at most A * 2 pi f / rate a sample (here about 0.13 A).
    int peak = 0;
    for (size_t i = from; i < to; i++) peak = (std::max)(peak, std::abs(static_cast<int>(pcm[i * 2])));
    snprintf(line, sizeof(line), "tone: no seams between the pieces (largest step %d, peak %d)", biggest, peak);
    expect(peak > 1000 && biggest <= peak * 0.14 + 2, line);
    al.deleteSources(1, &source);
    al.deleteBuffers(1, &buffer);
}

void outputTest(const oalsoft::Api& api, void* device) {
    oalsoft::Output output;
    output.setExporting(true); // from the start: the device only ever gets silence
    expect(output.start(api, device), "output: thread started in export mode");
    // Mix 2 s on our own clock, faster than real time, while the thread runs.
    oalsoft::StepClock clock;
    std::vector<short> pcm(4096);
    bool ok = true;
    for (int i = 0; i < 540 * 2; i++) {
        const int n = clock.advance(1.0 / 540.0);
        ok = output.render(pcm.data(), n) && ok;
        if (i % 100 == 0) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    output.stop();
    const oalsoft::Output::Stats st = output.stats();
    printf("      output: device \"%s\", buffer %.1f ms, opens %u (failed %u), played %llu, exported %llu frames\n", output.deviceName().c_str(),
           st.bufferMs, st.opens, st.failedOpens, static_cast<unsigned long long>(st.framesPlayed), static_cast<unsigned long long>(st.framesExported));
    expect(ok && st.framesExported == static_cast<uint64_t>(clock.frames), "output: every mixed frame went to the export");
    expect(st.framesPlayed == 0 && st.framesDropped == 0, "output: nothing mixed for the device while exporting (silence only)");
    oalsoft::Output idle;
    std::vector<short> one(64);
    expect(!idle.render(one.data(), 32), "output: render refused outside an export");
    // Live, with no source playing (every source of the tests is gone): the mixer's silence goes to the
    // device on the device's clock, about a second of it in a second.
    oalsoft::Output live;
    expect(live.start(api, device), "output: thread started live (no source plays: silence)");
    std::this_thread::sleep_for(std::chrono::milliseconds(1000));
    live.stop();
    const oalsoft::Output::Stats ls = live.stats();
    const double played = static_cast<double>(ls.framesPlayed + ls.framesDropped) / oalsoft::kRate;
    printf("      live: %.3f s mixed in 1 s (played %llu, dropped %llu frames), %u underruns\n", played,
           static_cast<unsigned long long>(ls.framesPlayed), static_cast<unsigned long long>(ls.framesDropped), ls.underruns);
    expect(played > 0.9 && played < 1.15, "output: live mixing keeps the device's pace");
}

// The MP4: bars moving one step a frame, the click at each full second, 3 s at 60 fps with 9 sub-frames.
bool mp4Test(const oalsoft::Api& api, void* device, const Al& al, const std::wstring& path) {
    std::vector<short> click(oalsoft::kRate / 20, 0);
    for (int i = 0; i < oalsoft::kRate / 100; i++) click[static_cast<size_t>(i)] = static_cast<short>(16000.0 * std::sin(i * 0.2));
    unsigned buffer = 0, source = 0;
    al.genBuffers(1, &buffer);
    al.bufferData(buffer, AL_FORMAT_MONO16, click.data(), static_cast<int>(click.size() * sizeof(short)), oalsoft::kRate);
    al.genSources(1, &source);
    al.sourcei(source, AL_BUFFER, static_cast<int>(buffer));
    al.sourcei(source, AL_SOURCE_RELATIVE, 1);
    venc::Encoder enc;
    venc::Options o;
    o.width = 320;
    o.height = 180;
    o.fps = 60.0;
    o.codec = venc::Codec::H264;
    o.quality = 70;
    std::string error;
    if (!enc.open(path, o, error)) {
        printf("FAIL: mp4: %s\n", error.c_str());
        g_failed++;
        return false;
    }
    WAVEFORMATEX f{};
    f.wFormatTag = WAVE_FORMAT_PCM;
    f.nChannels = 2;
    f.nSamplesPerSec = oalsoft::kRate;
    f.wBitsPerSample = 16;
    f.nBlockAlign = 4;
    f.nAvgBytesPerSec = oalsoft::kRate * 4;
    enc.openAudio(f);
    std::vector<uint8_t> bgr(static_cast<size_t>(o.width) * o.height * 3);
    oalsoft::StepClock clock;
    std::vector<short> pending;
    int64_t written = 0;
    const int sub = 9, videoFrames = 180;
    for (int v = 0; v < videoFrames; v++) {
        for (int s = 0; s < sub; s++) {
            if (s == 0 && v % 60 == 0) {
                al.sourceStop(source);
                al.sourcePlay(source);
            }
            const int n = clock.advance(1.0 / (60.0 * sub));
            const size_t at = pending.size();
            pending.resize(at + static_cast<size_t>(n) * 2);
            api.renderSamples(device, pending.data() + at, n);
        }
        // White on the frames with a click, else dark bars.
        for (int y = 0; y < o.height; y++) {
            for (int x = 0; x < o.width; x++) {
                const uint8_t c = v % 60 == 0 ? 255 : (((x + v * 4) / 20) % 2 ? 90 : 20);
                uint8_t* p = &bgr[(static_cast<size_t>(y) * o.width + x) * 3];
                p[0] = p[1] = p[2] = c;
            }
        }
        enc.pushBgr(bgr.data(), 3);
        // As videofile.cpp: the sound up to the end of the frames written.
        const int64_t due = oalsoft::framesCovering(v + 1, o.fps) - written;
        const int64_t n = (std::min)(due, static_cast<int64_t>(pending.size() / 2));
        if (n > 0) {
            enc.writeAudio(pending.data(), static_cast<size_t>(n) * 4);
            pending.erase(pending.begin(), pending.begin() + static_cast<ptrdiff_t>(n * 2));
            written += n;
        }
    }
    std::string report;
    const bool ok = enc.close(report);
    printf("      mp4: %s\n", report.c_str());
    char line[160];
    snprintf(line, sizeof(line), "mp4: written, sound %lld frames for %d video frames (expected %lld)", static_cast<long long>(written), videoFrames,
             static_cast<long long>(oalsoft::framesCovering(videoFrames, 60.0)));
    expect(ok && written == oalsoft::framesCovering(videoFrames, 60.0), line);
    al.deleteSources(1, &source);
    al.deleteBuffers(1, &buffer);
    return ok;
}

} // namespace

int main(int argc, char** argv) {
    std::wstring dll;
    std::wstring mp4;
    bool device = true;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--mp4") && i + 1 < argc) {
            const std::string a = argv[++i];
            mp4.assign(a.begin(), a.end());
        } else if (!strcmp(argv[i], "--no-device")) {
            device = false;
        } else {
            const std::string a = argv[i];
            dll.assign(a.begin(), a.end());
        }
    }
    if (dll.empty()) {
        wchar_t self[MAX_PATH];
        GetModuleFileNameW(nullptr, self, MAX_PATH);
        dll = self;
        dll = dll.substr(0, dll.find_last_of(L"\\/")) + L"\\soft_oal.dll";
    }
    attributesTest();
    oalsoft::Api api;
    std::string why;
    if (!api.load(dll, why)) {
        printf("FAIL: OpenAL Soft: %s\n", why.c_str());
        return 1;
    }
    expect(true, "OpenAL Soft loaded, the loopback functions there");
    void* dev = api.loopbackOpenDevice(nullptr);
    expect(dev != nullptr, "loopback device opened");
    if (!dev) return 1;
    expect(api.isRenderFormatSupported(dev, oalsoft::kRate, 0x1501, 0x1402) != 0, "16-bit stereo at 48 kHz supported");
    int attrs[16];
    oalsoft::loopbackAttributes(nullptr, attrs, 16);
    void* context = api.createContext(dev, attrs);
    expect(context != nullptr && api.makeContextCurrent(context), "context made current");
    Al al;
    expect(al.load(api), "AL functions found");
    const char* version = api.alGetString(0xB002);
    printf("      %s %s, EFX %s\n", api.alGetString(0xB003), version ? version : "?", api.isExtensionPresent(dev, "ALC_EXT_EFX") ? "yes" : "no");
    int64_t latency = -1;
    clickTest(api, dev, al, latency);
    printf("      OpenAL Soft's own delay: %lld frames (%.2f ms), the same for every frame rate\n", static_cast<long long>(latency),
           latency * 1000.0 / oalsoft::kRate);
    toneTest(api, dev, al);
    if (!mp4.empty()) mp4Test(api, dev, al, mp4);
    if (device) outputTest(api, dev);
    api.makeContextCurrent(nullptr);
    api.destroyContext(context);
    api.closeDevice(dev);
    if (g_failed) {
        printf("%d check(s) failed\n", g_failed);
        return 1;
    }
    printf("oalrendertest: all checks passed\n");
    return 0;
}
