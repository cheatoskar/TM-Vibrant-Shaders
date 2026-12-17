// Smooth replay copies (src/misc/smoothghost.cpp) without the game or ForeverValidator: the stored
// zlib and literal-only LZO streams decode back, the sample encodings round-trip, the wheels
// interpolate the short way round, the copy's name never hits an existing file, and a small replay
// made here comes out with its new samples, no input events and validable="0".
#include "image.h"
#include "misc/replay.h"
#include "misc/smoothghost.h"
#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace tmshaders;
using namespace tmshaders::misc::smooth;

namespace {

int g_failed = 0;
void check(bool ok, const char* what) {
    if (!ok) {
        printf("FAIL: %s\n", what);
        g_failed++;
    }
}

void put32(std::vector<uint8_t>& v, uint32_t x) {
    for (int i = 0; i < 4; i++) v.push_back(static_cast<uint8_t>(x >> (8 * i)));
}
void putString(std::vector<uint8_t>& v, const std::string& s) {
    put32(v, static_cast<uint32_t>(s.size()));
    v.insert(v.end(), s.begin(), s.end());
}

void testStreams() {
    for (size_t n : {0u, 1u, 17u, 238u, 239u, 240u, 255u, 273u, 528u, 529u, 4096u, 70000u, 200000u}) {
        std::vector<uint8_t> data(n);
        for (size_t i = 0; i < n; i++) data[i] = static_cast<uint8_t>(i * 131 + (i >> 7));
        const std::vector<uint8_t> z = zlibStored(data.data(), n);
        std::vector<unsigned char> back;
        check(z.size() >= 2 && z[0] == 0x78, "zlib header");
        check(image::inflateRaw(z.data() + 2, z.size() - 6, n, back) && back == data, "stored zlib decodes back");
        if (n == 0) continue; // a GBX body is never empty
        const std::vector<uint8_t> l = lzoLiterals(data.data(), n);
        std::vector<unsigned char> out(n);
        check(misc::lzoDecompress(l.data(), l.size(), out.data(), n) && out == data, "literal LZO decodes back");
    }
}

void testEncodings() {
    // Header: position exact, rotation and speeds close after the round trip.
    const float pos[3] = {512.25f, 9.5f, -33.125f};
    const float h = 0.3f;
    const float q[4] = {0.0f, std::sin(h), 0.0f, std::cos(h)};
    const float lin[3] = {12.0f, -0.5f, 40.0f}, ang[3] = {0.0f, 0.0f, 0.0f};
    Sample s;
    encodeHeader(pos, q, lin, ang, s);
    float p2[3], q2[4], l2[3], a2[3];
    decodeHeader(s, p2, q2, l2, a2);
    check(memcmp(p2, pos, 12) == 0, "position exact");
    double dq = 0, dl = 0;
    for (int i = 0; i < 4; i++) dq += std::fabs(q2[i] - q[i]);
    for (int i = 0; i < 3; i++) dl += std::fabs(l2[i] - lin[i]);
    check(dq < 1e-3, "rotation round trip");
    check(dl < 0.5, "speed round trip");
    check(s.b[22] == 0x00 && s.b[23] == 0x80 && s.b[24] == 0 && s.b[25] == 0, "no turn speed: -32768, no direction");

    // The wheels: from 65500 to 100 goes forward through 0.
    Sample a, b;
    a.b[26 + 6] = 0xDC, a.b[26 + 7] = 0xFF; // 65500
    b.b[26 + 6] = 100, b.b[26 + 7] = 0;
    const Sample m = interpolate(a, b, 0.5f);
    const int wheel = m.b[32] | m.b[33] << 8;
    check(wheel == 32, "wheel rotation wraps the short way (65500 + 68)");

    // The simulated fields: a car standing, no inputs.
    CarState st;
    st.contact[0] = 1;
    st.surface[0] = 6;
    st.surface[1] = 255; // in the air: material 0
    st.hasDamper = true;
    Sample e;
    encodeFromState(st, e);
    check((e.b[26] | e.b[27] << 8) == 5957, "forward speed 0 packs to 5957 (of -1000..10000)");
    check(e.b[26 + 0x18] == 6 && e.b[26 + 0x1a] == 0, "wheel material, 0 in the air");
    check((e.b[26 + 0x20] & 0x80) != 0 && (e.b[26 + 0x21] & 0x02) == 0, "contact bits");
    check(e.b[26 + 0x17] == 127, "damper 0 packs to 127");
    check(e.b[26 + 0x0e] == 127, "no steer packs to 127");
}

void testNames() {
    wchar_t tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    std::wstring dir = std::wstring(tmp) + L"tmvs_smoothtest";
    CreateDirectoryW(dir.c_str(), nullptr);
    const std::wstring original = dir + L"\\Run(00'12''34).Replay.Gbx";
    const std::wstring first = copyPath(original, L"");
    check(first == dir + L"\\Run(00'12''34) (TMVS smooth).Replay.Gbx", "copy name");
    FILE* f = _wfopen(first.c_str(), L"wb");
    if (f) fclose(f);
    check(copyPath(original, L"") == dir + L"\\Run(00'12''34) (TMVS smooth 2).Replay.Gbx", "never an existing file");
    DeleteFileW(first.c_str());
    RemoveDirectoryW(dir.c_str());
}

// A replay as the game writes one, small: header chunk with the XML, a body with a ghost (race
// time, samples, input events).
std::vector<uint8_t> makeReplay(int samples, int period) {
    std::vector<uint8_t> ghostBlob;
    put32(ghostBlob, 0x0A02B000);
    put32(ghostBlob, 1);
    put32(ghostBlob, 0);
    put32(ghostBlob, static_cast<uint32_t>(period));
    put32(ghostBlob, 9);
    put32(ghostBlob, static_cast<uint32_t>(samples * kSampleSize));
    for (int k = 0; k < samples; k++) {
        Sample s;
        const float p[3] = {100.0f + k, 10.0f, 200.0f}, q[4] = {0, 0, 0, 1}, l[3] = {10.0f, 0, 0}, a[3] = {0, 0, 0};
        encodeHeader(p, q, l, a, s);
        ghostBlob.insert(ghostBlob.end(), s.b, s.b + kSampleSize);
    }
    put32(ghostBlob, static_cast<uint32_t>(samples));
    put32(ghostBlob, 0);
    put32(ghostBlob, kSampleSize);
    const std::vector<uint8_t> z = zlibStored(ghostBlob.data(), ghostBlob.size());

    const int raceTime = (samples - 3) * period;
    std::vector<uint8_t> body;
    put32(body, 0x03093002); // something before (the map), not read
    put32(body, 0);
    put32(body, 0x03092005); // race time, skippable
    put32(body, 0x534B4950);
    put32(body, 4);
    put32(body, static_cast<uint32_t>(raceTime));
    put32(body, 0x0309200B); // checkpoint times, skippable: one, the finish
    put32(body, 0x534B4950);
    put32(body, 12);
    put32(body, 1);
    put32(body, static_cast<uint32_t>(raceTime));
    put32(body, 0);
    put32(body, 0x0303F005); // the samples, skippable
    put32(body, 0x534B4950);
    put32(body, static_cast<uint32_t>(8 + z.size()));
    put32(body, static_cast<uint32_t>(ghostBlob.size()));
    put32(body, static_cast<uint32_t>(z.size()));
    body.insert(body.end(), z.begin(), z.end());
    std::vector<uint8_t> events;
    put32(events, static_cast<uint32_t>(raceTime));
    put32(events, 0);
    put32(events, 2); // names
    put32(events, 0x40000000);
    putString(events, "Accelerate");
    put32(events, 0x40000000);
    putString(events, "Steer");
    put32(events, 3); // entries
    put32(events, 0);
    for (int i = 0; i < 3; i++) {
        put32(events, 100000 + static_cast<uint32_t>(i * 100));
        events.push_back(static_cast<uint8_t>(i & 1));
        events.push_back(0);
        events.push_back(0);
        events.push_back(1);
        events.push_back(0);
    }
    putString(events, "TmForever.2.11.26");
    put32(events, 0x12345678);
    put32(events, 10);
    put32(events, 3);
    putString(events, "<laps>1</laps>");
    put32(events, 0);
    put32(body, 0x03092019);
    put32(body, 0x534B4950);
    put32(body, static_cast<uint32_t>(events.size()));
    body.insert(body.end(), events.begin(), events.end());
    put32(body, 0xFACADE01);
    put32(body, 0xFACADE01);

    std::vector<uint8_t> file = {'G', 'B', 'X', 6, 0, 'B', 'U', 'C', 'R'};
    put32(file, 0x03093000);
    // The header's chunks: one, the XML (0x03093001).
    std::vector<uint8_t> xmlChunk;
    putString(xmlChunk, "<header type=\"replay\" exever=\"2.11.26\"><challenge uid=\"TestMapUid000000000000000000\"/><times best=\"" +
                            std::to_string(raceTime) + "\" respawns=\"0\" stuntscore=\"0\" validable=\"1\"/></header>");
    std::vector<uint8_t> user;
    put32(user, 1);
    put32(user, 0x03093001);
    put32(user, static_cast<uint32_t>(xmlChunk.size()));
    user.insert(user.end(), xmlChunk.begin(), xmlChunk.end());
    put32(file, static_cast<uint32_t>(user.size()));
    file.insert(file.end(), user.begin(), user.end());
    put32(file, 2); // nodes
    put32(file, 0); // no references
    const std::vector<uint8_t> lzo = lzoLiterals(body.data(), body.size());
    put32(file, static_cast<uint32_t>(body.size()));
    put32(file, static_cast<uint32_t>(lzo.size()));
    file.insert(file.end(), lzo.begin(), lzo.end());
    return file;
}

void testCopy() {
    const std::vector<uint8_t> file = makeReplay(20, 100);
    ReplayParts parts;
    std::string error;
    const bool parsed = parseReplay(file, parts, error);
    if (!parsed) printf("  parse: %s\n", error.c_str());
    check(parsed, "a replay made here parses");
    if (!parsed) return;
    check(parts.samples.size() == 20 && parts.head[3] == 100 && parts.eventCount == 3 && parts.raceTime == 1700, "its ghost and events");

    std::vector<Sample> dense;
    for (size_t k = 0; k + 1 < parts.samples.size(); k++)
        for (int j = 0; j < 10; j++) dense.push_back(interpolate(parts.samples[k], parts.samples[k + 1], j / 10.0f));
    dense.push_back(parts.samples.back());
    std::vector<uint8_t> copy;
    check(writeCopy(parts, dense, 10, copy, error), "the copy is written");
    ReplayParts back;
    const bool reparsed = parseReplay(copy, back, error);
    if (!reparsed) printf("  copy: %s\n", error.c_str());
    check(reparsed, "the copy parses");
    if (!reparsed) return;
    check(back.samples.size() == dense.size() && back.head[3] == 10, "the copy's samples every 10 ms");
    check(back.eventCount == 0, "the copy has no input events");
    check(back.raceTime == parts.raceTime && back.mapUid == parts.mapUid, "same race time and map");
    for (size_t k = 0; k < parts.samples.size(); k++)
        check(memcmp(back.samples[k * 10].b, parts.samples[k].b, kSampleSize) == 0, "original samples kept");
    const std::string text(copy.begin(), copy.begin() + 400);
    check(text.find("validable=\"0\"") != std::string::npos && text.find("validable=\"1\"") == std::string::npos, "validable=\"0\"");
    misc::Replay info;
    check(misc::parseReplay(copy, true, info, error) && info.samplePeriod == 10 && info.speeds.size() == dense.size(),
          "TMVS's replay reader reads the copy");
}

} // namespace

int main() {
    testStreams();
    testEncodings();
    testNames();
    testCopy();
    if (g_failed) {
        printf("%d check(s) failed\n", g_failed);
        return 1;
    }
    printf("smoothtest: all checks passed\n");
    return 0;
}
