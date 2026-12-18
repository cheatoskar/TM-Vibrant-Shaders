#include "smoothcopy.h"
#include "log.h"
#include "plugin.h"
#include <windows.h>
#include <commdlg.h>
#include <atomic>
#include <mutex>
#include <string>
#include <thread>

namespace tmshaders {
namespace smoothcopy {
namespace {

std::atomic<bool> g_busy{false};
std::mutex g_lock;
std::string g_status;

void setStatus(const std::string& s) {
    std::lock_guard<std::mutex> lock(g_lock);
    g_status = s;
}

bool fileExists(const std::wstring& path) {
    const DWORD a = GetFileAttributesW(path.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

std::wstring toolPath() {
    // tmvs_smoothreplay.exe: the tool's name in my test builds before 2.2.0.
    for (const wchar_t* name : {L"tmvs_replay100hz.exe", L"tmvs_smoothreplay.exe"}) {
        const std::wstring beside = plugin::moduleDir() + L"\\" + name;
        if (fileExists(beside)) return beside;
        const std::wstring data = log::dataDir() + L"\\" + name;
        if (fileExists(data)) return data;
    }
    return std::wstring();
}

std::wstring replaysFolder() {
    std::wstring dir = log::dataDir(); // Documents\TrackMania\TMVS
    const size_t slash = dir.find_last_of(L"\\/");
    if (slash != std::wstring::npos) dir = dir.substr(0, slash);
    return dir + L"\\Tracks\\Replays";
}

std::string narrow(const std::wstring& w) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string s(n > 0 ? n - 1 : 0, '\0');
    if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, &s[0], n, nullptr, nullptr);
    return s;
}

// The tool's output (UTF-8); its last non-empty line is the result.
std::string runTool(const std::wstring& tool, const std::wstring& replay) {
    SECURITY_ATTRIBUTES sa = {sizeof(sa), nullptr, TRUE};
    HANDLE read = nullptr, write = nullptr;
    if (!CreatePipe(&read, &write, &sa, 0)) return "ERROR: no pipe for the tool";
    SetHandleInformation(read, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = write;
    si.hStdError = write;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    std::wstring cmd = L"\"" + tool + L"\" \"" + replay + L"\"";
    PROCESS_INFORMATION pi = {};
    const std::wstring dir = tool.substr(0, tool.find_last_of(L"\\/"));
    const BOOL ok = CreateProcessW(tool.c_str(), &cmd[0], nullptr, nullptr, TRUE, CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS, nullptr,
                                   dir.c_str(), &si, &pi);
    CloseHandle(write);
    if (!ok) {
        CloseHandle(read);
        return "ERROR: cannot start " + narrow(tool) + " (error " + std::to_string(GetLastError()) + ")";
    }
    std::string out;
    char buf[4096];
    DWORD n = 0;
    while (ReadFile(read, buf, sizeof(buf), &n, nullptr) && n > 0) out.append(buf, n);
    CloseHandle(read);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    TMVS_LOG("100 Hz copy: %s -> exit %lu\n%s", narrow(replay).c_str(), code, out.substr(out.size() > 3000 ? out.size() - 3000 : 0).c_str());
    // The last line.
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
    const size_t nl = out.find_last_of('\n');
    std::string last = nl == std::string::npos ? out : out.substr(nl + 1);
    if (last.empty()) last = code == 0 ? "OK" : "ERROR: the tool stopped (exit " + std::to_string(code) + ")";
    return last;
}

} // namespace

bool toolFound() {
    return !toolPath().empty();
}

bool busy() {
    return g_busy;
}

std::string status() {
    std::lock_guard<std::mutex> lock(g_lock);
    return g_status;
}

void start() {
    if (g_busy.exchange(true)) return;
    const std::wstring tool = toolPath();
    if (tool.empty()) {
        setStatus("ERROR: tmvs_replay100hz.exe is not in the TMVS folder");
        g_busy = false;
        return;
    }
    setStatus("Pick a replay");
    std::thread([tool] {
        // The picker on its own thread: the game keeps drawing.
        wchar_t file[MAX_PATH * 4] = {};
        const std::wstring folder = replaysFolder();
        OPENFILENAMEW ofn = {};
        ofn.lStructSize = sizeof(ofn);
        ofn.lpstrFilter = L"Replays (*.Replay.Gbx)\0*.Replay.Gbx\0";
        ofn.lpstrFile = file;
        ofn.nMaxFile = static_cast<DWORD>(sizeof(file) / sizeof(file[0]));
        ofn.lpstrInitialDir = folder.c_str();
        ofn.lpstrTitle = L"Make 100 Hz copy";
        ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
        if (!GetOpenFileNameW(&ofn)) {
            setStatus("");
            g_busy = false;
            return;
        }
        setStatus("Working...");
        setStatus(runTool(tool, file));
        g_busy = false;
    }).detach();
}

} // namespace smoothcopy
} // namespace tmshaders
