#include "clip_runs.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>

namespace tmvs {
namespace clips {

int RunLog::add(RunMarker run) {
    run.id = m_next++;
    m_runs.push_back(run);
    if (m_runs.size() > kKept) m_runs.erase(m_runs.begin(), m_runs.end() - static_cast<std::ptrdiff_t>(kKept));
    return run.id;
}

RunMarker* RunLog::find(int id) {
    for (RunMarker& r : m_runs) {
        if (r.id == id) return &r;
    }
    return nullptr;
}

RunMarker* RunLog::last() { return m_runs.empty() ? nullptr : &m_runs.back(); }

InBuffer spanInBuffer(double from, double to, double oldest) {
    if (oldest < 0.0 || to <= oldest) return InBuffer::Gone;
    return from >= oldest - 0.25 ? InBuffer::Whole : InBuffer::Part;
}

RunEvent RunTracker::update(double now, const RaceSample& s) {
    RunEvent e;
    if (!s.valid) {
        // No race (the menu, the editor, a replay, another map loading): what ran is over. One read alone doesn't say so:
        // two in a row do.
        if (++m_invalid < 2) return e;
        m_running = m_finished = m_aborted = false;
        m_race = 0;
        m_startClock = 0;
        return e;
    }
    m_invalid = 0;
    if (!s.started) {
        // The countdown (a new run comes): a run that didn't finish was restarted.
        if (m_running && !m_finished) m_aborted = true;
        m_running = false;
        m_startClock = 0;
        return e;
    }
    const bool newRun = !m_running || s.race != m_race || s.startClock != m_startClock || (!m_finished && !s.finished && s.time + 500 < m_lastTime);
    if (newRun) {
        const bool restart = (m_running && !m_finished && s.race == m_race) || m_aborted;
        m_race = s.race;
        m_startClock = s.startClock;
        m_running = true;
        m_finished = s.finished;
        m_aborted = false;
        m_lastTime = s.time;
        m_runStart = now - s.time / 1000.0;
        if (s.finished) return e; // first seen finished: its start was never seen
        e.kind = RunEvent::Start;
        e.restart = restart;
        e.runStart = m_runStart;
        return e;
    }
    m_lastTime = s.time;
    if (m_finished) return e;
    if (s.finished) {
        m_finished = true;
        e.kind = RunEvent::Finish;
        e.runStart = m_runStart;
        e.finishAt = now;
        e.raceTime = s.time;
        return e;
    }
    // The earliest estimate is the closest (each frame sees the clock up to a frame late); a pause stops the clock, the
    // estimate stays where it was.
    m_runStart = std::min(m_runStart, now - s.time / 1000.0);
    return e;
}

bool CheckpointTracker::update(unsigned race, int passed, bool finished, int lastTime, SectorClip& out) {
    // Another race (a new map or mode), a restart (fewer passed), or no run: start over.
    if (race != m_race || passed < m_passed) {
        m_race = race;
        m_passed = passed;
        m_lastTime = passed > 0 ? lastTime : -1;
        return false;
    }
    if (passed == m_passed) return false;
    const int previous = m_lastTime;
    m_passed = passed;
    m_lastTime = lastTime;
    // The finish's sector is in the run's clip (Save on finish); a time not read yet is skipped.
    if (finished || lastTime <= 0) return false;
    out.index = passed;
    out.fromMs = previous;
    out.toMs = lastTime;
    return true;
}

std::string formatTime(int ms) {
    if (ms < 0) ms = 0;
    const int cs = (ms / 10) % 100, s = (ms / 1000) % 60, m = (ms / 60000) % 60, h = ms / 3600000;
    char text[48];
    if (h > 0) std::snprintf(text, sizeof(text), "%d:%02d:%02d.%02d", h, m, s, cs);
    else std::snprintf(text, sizeof(text), "%d:%02d.%02d", m, s, cs);
    return text;
}

std::string stripCodes(const std::string& text) {
    std::string out;
    for (size_t i = 0; i < text.size(); i++) {
        if (text[i] != '$') {
            out += text[i];
            continue;
        }
        if (i + 1 >= text.size()) break;
        const char c = text[i + 1];
        if (c == '$') {
            out += '$';
            i++;
        } else if (isxdigit(static_cast<unsigned char>(c))) {
            size_t n = 0;
            while (n < 3 && i + 1 + n < text.size() && isxdigit(static_cast<unsigned char>(text[i + 1 + n]))) n++;
            i += n;
        } else if ((c == 'l' || c == 'L' || c == 'h' || c == 'H' || c == 'p' || c == 'P') && i + 2 < text.size() && text[i + 2] == '[') {
            const size_t close = text.find(']', i + 2);
            i = close == std::string::npos ? text.size() : close;
        } else {
            i++;
        }
    }
    return out;
}

std::string fileSafe(const std::string& text, size_t most) {
    std::string out;
    for (char c : stripCodes(text)) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (u < 32 || std::strchr("<>:\"/\\|?*", c)) out += '_';
        else out += c;
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '.')) out.pop_back();
    while (!out.empty() && out.front() == ' ') out.erase(out.begin());
    if (out.size() > most) {
        size_t cut = most;
        while (cut > 0 && (static_cast<unsigned char>(out[cut]) & 0xC0) == 0x80) cut--; // not inside a UTF-8 character
        out.resize(cut);
    }
    return out.empty() ? std::string("Clip") : out;
}

std::string clipName(const std::string& map, const std::string& date, const std::string& raceTime) {
    std::string name = fileSafe(map.empty() ? std::string("Clip") : map) + "_" + date;
    if (!raceTime.empty()) {
        std::string t = raceTime;
        std::replace(t.begin(), t.end(), ':', '-');
        name += "_" + t;
    }
    return name;
}

} // namespace clips
} // namespace tmvs
