// The clips' runs (src/clips/race.h and the CheckpointTracker of src/clips/clips.h), pure logic: which run started and
// finished when, the last finished runs, each checkpoint's sector, and a clip's name. Seconds are the recording's clock.
#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace tmvs {
namespace clips {

struct RaceSample {
    bool valid = false;       // a race with its player was read
    unsigned race = 0;        // identifies the race (TMVS: its address)
    unsigned startClock = 0;  // the race clock at the run's start (OpenTMF does not say it: 0)
    bool started = false;
    bool finished = false;
    int time = 0;             // ms: the run's time now, the final time once finished
};

struct RunEvent {
    enum Kind { None, Start, Finish } kind = None;
    bool restart = false;     // Start: the run before was not finished (a restart or a respawn to the start)
    double runStart = 0.0;    // when the run's clock was at 0
    double finishAt = 0.0;    // Finish: when the finish was seen
    int raceTime = 0;         // Finish: the final time (ms)
};

class RunTracker {
public:
    RunEvent update(double now, const RaceSample& s);
    bool running() const { return m_running && !m_finished; }
    double runStart() const { return m_runStart; }

private:
    unsigned m_race = 0;
    unsigned m_startClock = 0;
    bool m_running = false;
    bool m_finished = false;
    bool m_aborted = false;   // a run went back to its countdown unfinished
    int m_lastTime = 0;
    int m_invalid = 0;        // reads in a row without a race
    double m_runStart = 0.0;
};

// The last finished runs, newest last: what "Save last run" saves after a restart, a respawn or a new run, and what the
// Clips page lists, as long as the buffer still holds them.
struct RunMarker {
    int id = 0;
    double runStart = 0.0;
    double finishAt = 0.0;
    int raceTime = 0;         // ms
    bool pb = false;          // a personal best when it finished
    std::string map;
    bool saved = false;       // a save of it was asked (on finish or by hand)
};

class RunLog {
public:
    static constexpr size_t kKept = 5;
    int add(RunMarker run); // keeps the newest kKept; returns the run's id
    const std::vector<RunMarker>& runs() const { return m_runs; }
    RunMarker* find(int id);
    RunMarker* last();        // the newest finished run, null none

private:
    std::vector<RunMarker> m_runs;
    int m_next = 1;
};

// How much of a span [from, to] a buffer that holds pictures from `oldest` on still has (oldest < 0: an empty buffer).
// Whole: all of it (a quarter second of slack, the cut starts at a key frame); Part: its end, not its start.
enum class InBuffer { Whole, Part, Gone };
InBuffer spanInBuffer(double from, double to, double oldest);

// Checkpoint clips: a checkpoint was passed, its sector from the checkpoint before (-1: the start) to this one.
struct SectorClip {
    int index = 0;  // 1-based checkpoint number
    int fromMs = -1;
    int toMs = 0;
};
class CheckpointTracker {
public:
    bool update(unsigned race, int passed, bool finished, int lastTime, SectorClip& out);

private:
    unsigned m_race = 0;
    int m_passed = 0;
    int m_lastTime = -1;
};

std::string formatTime(int ms);                  // "0:42.37", "1:02:03.45"
std::string stripCodes(const std::string& text); // TrackMania's formatting codes ($o, $fff, $l[...]) taken out
// A map name for a file: colour codes gone, characters Windows refuses replaced, at most 60 bytes.
std::string fileSafe(const std::string& text, size_t most = 60);
// <map>_<date>[_<race time or CPn_time>], clips.cpp clipPath. OpenTMF adds the folder, the extension and " (2)".
std::string clipName(const std::string& map, const std::string& date, const std::string& raceTime);

} // namespace clips
} // namespace tmvs
