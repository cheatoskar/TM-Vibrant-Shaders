#include "capwriter.h"
#include "log.h"
#include <algorithm>
#include <deque>
#include <map>
#include <vector>
#include <exception>
#include <new>
#include <utility>

namespace tmshaders {
namespace capwriter {
namespace {

// Plain Win32 objects, no destructors: a std::thread still running at the game's exit would end
// the process with std::terminate when the DLL's statics are destroyed.
SRWLOCK g_lock = SRWLOCK_INIT;
CONDITION_VARIABLE g_work = CONDITION_VARIABLE_INIT; // a task was posted
CONDITION_VARIABLE g_idle = CONDITION_VARIABLE_INIT; // the queue ran empty
std::deque<std::function<void()>>* g_queue = nullptr; // never freed (see above)
bool g_running = false;                                // a task is being run
HANDLE g_thread = nullptr;

DWORD WINAPI writerThread(LPVOID) {
    AcquireSRWLockExclusive(&g_lock);
    for (;;) {
        while (g_queue->empty()) SleepConditionVariableSRW(&g_work, &g_lock, INFINITE, 0);
        std::function<void()> task = std::move(g_queue->front());
        g_queue->pop_front();
        g_running = true;
        ReleaseSRWLockExclusive(&g_lock);
        try {
            task();
        } catch (const std::bad_alloc&) {
            TMVS_LOG("capture: the writer ran out of memory, this capture is incomplete");
        } catch (...) {
            TMVS_LOG("capture: the writer failed, this capture is incomplete");
        }
        task = nullptr; // the capture's copies are freed here, not on the game's thread
        AcquireSRWLockExclusive(&g_lock);
        g_running = false;
        if (g_queue->empty()) WakeAllConditionVariable(&g_idle);
    }
}

} // namespace

void post(std::function<void()> task) {
    AcquireSRWLockExclusive(&g_lock);
    if (!g_queue) g_queue = new std::deque<std::function<void()>>();
    if (!g_thread) g_thread = CreateThread(nullptr, 0, writerThread, nullptr, 0, nullptr);
    if (!g_thread) {
        // No thread: written here, as before.
        ReleaseSRWLockExclusive(&g_lock);
        TMVS_LOG("capture: no writer thread, writing on the game's thread");
        task();
        return;
    }
    g_queue->push_back(std::move(task));
    ReleaseSRWLockExclusive(&g_lock);
    WakeConditionVariable(&g_work);
}

bool busy() {
    AcquireSRWLockShared(&g_lock);
    const bool result = g_running || (g_queue && !g_queue->empty());
    ReleaseSRWLockShared(&g_lock);
    return result;
}

bool drain(DWORD timeoutMs) {
    const DWORD start = GetTickCount();
    AcquireSRWLockExclusive(&g_lock);
    bool idle;
    for (;;) {
        idle = !g_running && (!g_queue || g_queue->empty());
        if (idle) break;
        const DWORD spent = GetTickCount() - start;
        if (spent >= timeoutMs) break;
        SleepConditionVariableSRW(&g_idle, &g_lock, timeoutMs - spent, 0);
    }
    ReleaseSRWLockExclusive(&g_lock);
    return idle;
}

bool writeVia(const std::wstring& path, const std::function<bool(const std::wstring& temporary)>& write) {
    const std::wstring temporary = path + L".part";
    if (!write(temporary)) {
        DeleteFileW(temporary.c_str());
        return false;
    }
    return MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != FALSE;
}

int removeUnfinished(const std::wstring& dir, const wchar_t* pattern) {
    int removed = 0;
    WIN32_FIND_DATAW found{};
    HANDLE find = FindFirstFileW((dir + L"\\" + pattern).c_str(), &found);
    if (find == INVALID_HANDLE_VALUE) return 0;
    do {
        if (!(found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && DeleteFileW((dir + L"\\" + found.cFileName).c_str())) removed++;
    } while (FindNextFileW(find, &found));
    FindClose(find);
    return removed;
}

const wchar_t* const kCaptureExtensions[9] = {L".tmcap", L".hdr16", L".add16", L".nrm16", L".lit16", L".flc16", L".flz", L".mat", L".cst"};

int pruneCaptures(const std::wstring& dir, int keep, int current, int* files, unsigned long long* bytes) {
    if (files) *files = 0;
    if (bytes) *bytes = 0;
    if (keep <= 0) return 0;
    struct Capture {
        unsigned long long newest = 0;
        std::vector<std::wstring> names;
        std::vector<unsigned long long> sizes;
    };
    std::map<unsigned, Capture> captures;
    WIN32_FIND_DATAW found{};
    HANDLE find = FindFirstFileW((dir + L"\\capture_*.*").c_str(), &found);
    if (find == INVALID_HANDLE_VALUE) return 0;
    do {
        if (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        // capture_<digits>.<one of the raw extensions>; not .part (still being written or cut off).
        const wchar_t* name = found.cFileName;
        if (_wcsnicmp(name, L"capture_", 8)) continue;
        const wchar_t* c = name + 8;
        unsigned number = 0;
        int digits = 0;
        for (; *c >= L'0' && *c <= L'9' && digits < 9; c++, digits++) number = number * 10 + static_cast<unsigned>(*c - L'0');
        if (!digits || *c != L'.') continue;
        bool raw = false; // only the raw files the mod writes: a capture_012.png or .txt of yours stays
        for (const wchar_t* extension : kCaptureExtensions) raw |= !_wcsicmp(c, extension);
        if (!raw) continue;
        Capture& capture = captures[number];
        const unsigned long long time = (static_cast<unsigned long long>(found.ftLastWriteTime.dwHighDateTime) << 32) | found.ftLastWriteTime.dwLowDateTime;
        capture.newest = std::max(capture.newest, time);
        capture.names.push_back(name);
        capture.sizes.push_back((static_cast<unsigned long long>(found.nFileSizeHigh) << 32) | found.nFileSizeLow);
    } while (FindNextFileW(find, &found));
    FindClose(find);
    if (static_cast<int>(captures.size()) <= keep) return 0;
    std::vector<std::pair<unsigned long long, unsigned>> order; // (time, number), newest first
    for (const auto& [number, capture] : captures) order.push_back({capture.newest, number});
    // The capture just written first, whatever its files' time; then newest by time, then by number.
    const auto isCurrent = [current](unsigned number) { return current >= 0 && number == static_cast<unsigned>(current); };
    std::sort(order.begin(), order.end(), [&isCurrent](const auto& a, const auto& b) {
        if (isCurrent(a.second) != isCurrent(b.second)) return isCurrent(a.second);
        return a.first != b.first ? a.first > b.first : a.second > b.second;
    });
    int removed = 0;
    for (size_t i = static_cast<size_t>(keep); i < order.size(); i++) {
        const Capture& capture = captures[order[i].second];
        bool any = false;
        for (size_t f = 0; f < capture.names.size(); f++) {
            if (!DeleteFileW((dir + L"\\" + capture.names[f]).c_str())) continue;
            any = true;
            if (files) (*files)++;
            if (bytes) *bytes += capture.sizes[f];
        }
        if (any) removed++;
    }
    return removed;
}

void shutdown() {
    // At the game's exit the thread is gone already (signalled): nothing to wait for, and the
    // log could be held by it. Only a DLL unload with the thread alive waits.
    if (!g_thread || WaitForSingleObject(g_thread, 0) != WAIT_TIMEOUT) return;
    drain(10000);
}

} // namespace capwriter
} // namespace tmshaders
