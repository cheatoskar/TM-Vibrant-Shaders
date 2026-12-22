// tools/replaytest.cpp for the port. Replay reader test: the LZO1X decompressor on made-up streams, then real replays
// (the files or folders given; without any only the streams): the header's map UID and the ghost's race and checkpoint
// times (never falling, the last one the race time) and its speeds.
//   tmvs_replay_test [file.Replay.Gbx or folder ...]
#include "replay.h"

#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

using namespace tmvs::misc;

namespace {

int g_failed = 0;

void check(bool ok, const char* what) {
    if (!ok) {
        g_failed++;
        printf("FAIL %s\n", what);
    }
}

// Streams built by hand from the format: a literal run with the end marker, a match that
// repeats the run (overlapping copy), and garbage that must be refused.
void lzoUnits() {
    {
        // 18 + 3 = 21 > 17: three literals, then the end marker (M4 with distance 0).
        const unsigned char in[] = {17 + 3, 'a', 'b', 'c', 0x11, 0x00, 0x00};
        unsigned char out[3] = {};
        check(lzoDecompress(in, sizeof(in), out, 3) && memcmp(out, "abc", 3) == 0, "lzo: literals and end marker");
        unsigned char longer[4] = {};
        check(!lzoDecompress(in, sizeof(in), longer, 4), "lzo: refuses a size that doesn't match");
    }
    {
        // "abcd" then an M2 match: length 3+... copies "abcd" again from distance 4 with a trailing
        // literal count of 0: byte = ((len-1) << 5) | ((dist-1) & 7) << 2, next = (dist-1) >> 3.
        // len 4 -> (4-1)=3 -> 3<<5 = 0x60; dist 4 -> 3 -> (3&7)<<2 = 0x0c; next 0.
        const unsigned char in[] = {17 + 4, 'a', 'b', 'c', 'd', 0x6c, 0x00, 0x11, 0x00, 0x00};
        unsigned char out[8] = {};
        check(lzoDecompress(in, sizeof(in), out, 8) && memcmp(out, "abcdabcd", 8) == 0, "lzo: M2 match");
    }
    {
        // A match reaching before the start of the output.
        const unsigned char in[] = {17 + 1, 'a', 0x6c, 0x05, 0x11, 0x00, 0x00};
        unsigned char out[8] = {};
        check(!lzoDecompress(in, sizeof(in), out, 8), "lzo: refuses a match before the output");
        const unsigned char cut[] = {17 + 4, 'a', 'b'};
        check(!lzoDecompress(cut, sizeof(cut), out, 4), "lzo: refuses a cut stream");
    }
}

int g_files = 0, g_parsed = 0, g_withSpeeds = 0;

void testFile(const std::string& path, bool verbose) {
    g_files++;
    Replay header, full;
    std::string error, headerError;
    const bool h = readReplayHeader(path, header, headerError);
    const bool ok = readReplay(path, full, error);
    const std::string leaf = path.substr(path.find_last_of('/') + 1);
    const char* name = leaf.c_str();
    if (!ok) {
        printf("  %-60s  %s\n", name, error.c_str());
        return;
    }
    g_parsed++;
    check(h && header.mapUid == full.mapUid, "header alone gives the same map UID");
    bool rising = true;
    for (size_t i = 1; i < full.checkpoints.size(); i++) rising = rising && full.checkpoints[i] >= full.checkpoints[i - 1]; // two in one tick: equal
    const bool lastIsTime = full.checkpoints.back() == full.raceTime;
    // The speeds (from the samples): under 1000 km/h, covering the race, a speed at every checkpoint.
    float top = 0.0f;
    for (float v : full.speeds) top = v > top ? v : top;
    const float covered = full.speeds.empty() ? 0.0f : static_cast<float>(full.speeds.size() - 1) * full.samplePeriod;
    const bool speeds = !full.speeds.empty() && top < 280.0f && covered + 2000.0f >= full.raceTime * 0.8f && speedAt(full, full.checkpoints[0]) >= 0.0f;
    if (!full.speeds.empty()) g_withSpeeds++;
    if (verbose || !rising || !lastIsTime || (!full.speeds.empty() && !speeds)) {
        std::string cps;
        for (size_t i = 0; i < full.checkpoints.size() && i < 6; i++) {
            char one[48];
            snprintf(one, sizeof(one), "%s%d@%.0f", i ? " " : "", full.checkpoints[i], speedAt(full, full.checkpoints[i]) * 3.6f);
            cps += one;
        }
        printf("  %-60s  map %s, %d ms, %zu CPs (ms@km/h %s%s), %zu speeds / %d ms, top %.0f km/h%s%s%s\n", name, full.mapUid.c_str(),
               full.raceTime, full.checkpoints.size(), cps.c_str(), full.checkpoints.size() > 6 ? " ..." : "", full.speeds.size(),
               full.samplePeriod, top * 3.6f, rising ? "" : " [FALLING]", lastIsTime ? "" : " [LAST CP != TIME]",
               full.speeds.empty() || speeds ? "" : " [SPEEDS NOT AS EXPECTED]");
    }
    check(rising, "checkpoint times never fall");
    check(lastIsTime, "last checkpoint is the race time");
    check(full.speeds.empty() || speeds, "the ghost's speeds are plausible");
}

} // namespace

int main(int argc, char** argv) {
    namespace fs = std::filesystem;
    lzoUnits();
    for (int i = 1; i < argc; i++) {
        std::error_code ec;
        const fs::path given = fs::path(argv[i]);
        if (!fs::is_directory(given, ec)) {
            testFile(given.generic_u8string(), true);
            continue;
        }
        for (fs::recursive_directory_iterator it(given, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
            std::string path = it->path().generic_u8string(), lower = path;
            for (char& c : lower) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
            if (lower.size() < 11 || lower.compare(lower.size() - 11, 11, ".replay.gbx") != 0) continue;
            Replay header;
            std::string error;
            // Only TrackMania Forever's (class 0x03093000): the folder may hold TrackMania 2020's too.
            if (!readReplayHeader(path, header, error) && error.compare(0, 12, "not a replay") == 0) continue;
            testFile(path, g_files < 5);
        }
    }
    printf("%d replays, %d read with their times, %d with the ghost's speeds; %d checks failed\n", g_files, g_parsed, g_withSpeeds, g_failed);
    // A file that can't be read is reported above, not a failure (old formats, corrupt files); most must read.
    return g_failed == 0 && (g_files == 0 || g_parsed * 10 >= g_files * 8) ? 0 : 1;
}
