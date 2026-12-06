#include "photoname11.h"
#include "config.h"
#include "game.h"
#include <windows.h>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <set>

namespace tmvs_mp {
namespace photoname {
namespace {

std::string fileSafe(const std::string& text, size_t most) {
    std::string out;
    for (char c : stripCodes(text)) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (u < 32 || strchr("<>:\"/\\|?*", c)) out += '_';
        else out += c;
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '.')) out.pop_back();
    while (!out.empty() && out.front() == ' ') out.erase(out.begin());
    if (out.size() > most) {
        size_t cut = most;
        while (cut > 0 && (static_cast<unsigned char>(out[cut]) & 0xC0) == 0x80) cut--; // not inside a UTF-8 character
        out.resize(cut);
    }
    return out;
}

std::wstring widen(const std::string& text) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
    std::wstring out(n > 0 ? n - 1 : 0, L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, &out[0], n);
    return out;
}

bool exists(const std::wstring& path) {
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

} // namespace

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

std::string stem(const std::string& map, int year, int month, int day, int hour, int minute, int second) {
    const std::string name = fileSafe(map, 80);
    if (name.find_first_not_of(" ._") == std::string::npos) return std::string();
    char time[32];
    snprintf(time, sizeof(time), " %04d-%02d-%02d %02d-%02d-%02d", year, month, day, hour, minute, second);
    return name + time;
}

std::wstring photoPath(const std::wstring& dir) {
    // Two photos in the same second: the first may not be written yet (it is saved on a thread), so
    // its name is kept back too.
    static std::mutex s_lock;
    static std::set<std::wstring> s_reserved;
    std::lock_guard<std::mutex> lock(s_lock);
    const auto taken = [](const std::wstring& p) { return s_reserved.count(p) > 0 || exists(p); };
    std::string map, key;
    if (tmshaders::Config::get().mapFileNames && game::currentMap(map, key)) {
        SYSTEMTIME t;
        GetLocalTime(&t);
        const std::string name = stem(map, t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
        if (!name.empty()) {
            const std::wstring base = dir + L"\\" + widen(name);
            std::wstring path = base + L".png";
            for (int n = 2; taken(path) && n < 1000; n++) path = base + L" (" + std::to_wstring(n) + L").png";
            s_reserved.insert(path);
            return path;
        }
    }
    wchar_t name[64];
    for (int n = 0;; n++) {
        swprintf(name, 64, L"\\photo_%03d.png", n);
        if (!taken(dir + name)) break;
    }
    s_reserved.insert(dir + name);
    return dir + name;
}

} // namespace photoname
} // namespace tmvs_mp
