#include "packs.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>

namespace fs = std::filesystem;

namespace packs {

std::vector<Pack> scan(const std::string& userFolder) {
    std::vector<Pack> found;
    if (userFolder.empty()) return found;
    std::error_code ec;
    for (fs::directory_iterator env(fs::u8path(userFolder) / "Skins", ec), end; !ec && env != end; env.increment(ec)) {
        std::error_code inner;
        const std::string environment = env->path().filename().u8string();
        if (environment.empty() || environment[0] == '.' || !env->is_directory(inner)) continue;
        for (fs::directory_iterator zip(env->path() / "Mod", inner); !inner && zip != end; zip.increment(inner)) {
            std::error_code one;
            if (!zip->is_regular_file(one)) continue;
            const std::string file = zip->path().filename().u8string();
            std::string tail = file.size() > 4 ? file.substr(file.size() - 4) : std::string();
            for (char& c : tail) c = c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
            if (tail != ".zip") continue;
            const double size = static_cast<double>(zip->file_size(one));
            fs::path loc = zip->path();
            loc += ".loc";
            char detail[96];
            std::snprintf(detail, sizeof(detail), "%.1f MB%s", (one ? 0.0 : size) / (1024.0 * 1024.0), fs::exists(loc, one) ? ", downloaded for a map" : "");
            found.push_back({environment, file.substr(0, file.size() - 4), file, detail});
        }
    }
    // Windows lists a folder by name; other systems do not.
    std::stable_sort(found.begin(), found.end(), [](const Pack& a, const Pack& b) { return a.environment != b.environment ? a.environment < b.environment : a.file < b.file; });
    return found;
}

std::vector<std::string> environments(const std::vector<Pack>& packs) {
    std::vector<std::string> out = {"Stadium"};
    for (const Pack& p : packs) {
        if (std::find(out.begin(), out.end(), p.environment) == out.end()) out.push_back(p.environment);
    }
    return out;
}

} // namespace packs
