// Prints every built-in preset at every Intensity level as one CSV line per setting, straight from
// applyPreset / applyIntensity (src/config.cpp). tools/opentmf/make_looks.py turns it into the
// OpenTMF shader pack's looks, so the pack's presets are the mod's own numbers, not copies by hand.
//
//   tmvs_presetdump > presets.csv
//   preset,level,key,value         (colours as r;g;b, bools 0/1; level 0 Low .. 3 Extreme)
//   tmvs_presetdump --fields > fields.csv
//   key,label,category,kind,min,max (the field table: the menu's names, groups and slider ranges)
//   tmvs_presetdump --codes <empty folder> > opentmf/native/tests/tmvs_codes.txt
//   share codes, map codes and preset files as the mod writes them; opentmf/native/tests/model_test.cpp holds the
//   OpenTMF menu to them. The folder takes the mod's data (never your own one).
#include "config.h"
#include "log.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>

using namespace tmshaders;

namespace {

// A menu with the default look (Config has no public constructor; get() reads the empty folder).
Config fresh() {
    Config c = Config::get();
    c.settings = Settings();
    return c;
}

void printCodes(const Config& c, const char* name) {
    printf("case|%s\ncode|%s\ntag|%s\n", name, c.shareCode().c_str(), c.mapTag().c_str());
}

// The code read by a fresh menu and written again; and the look as a preset file.
void printRound(const Config& c, const std::wstring& folder, int number) {
    Config other = fresh();
    std::string message;
    const bool ok = other.applyShareCode(c.shareCode(), message);
    printf("again|%s\nmessage|%s\n", ok ? other.shareCode().c_str() : "", message.c_str());
    Config& mine = Config::get(); // the one with a folder
    mine.settings = c.settings;
    const std::string name = "Case " + std::to_string(number);
    if (!mine.saveUserPreset(name, "Line " + std::to_string(number))) return;
    std::ifstream file(folder + L"\\presets\\" + std::wstring(name.begin(), name.end()) + L".ini", std::ios::binary);
    std::string line;
    while (std::getline(file, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\0')) line.pop_back();
        printf("ini|%s\n", line.c_str());
    }
}

int dumpCodes(const wchar_t* folder) {
    log::setDataDir(folder);
    Config::get().load(); // finds its folder
    for (int p = 0; p < static_cast<int>(Preset::Custom); p++) {
        for (int level = 0; level < static_cast<int>(Intensity::Count); level++) {
            Config c = fresh();
            applyPreset(c.settings, static_cast<Preset>(p));
            applyIntensity(c.settings, static_cast<Preset>(p), static_cast<Intensity>(level));
            printCodes(c, (std::string(presetName(static_cast<Preset>(p))) + "|" + std::to_string(level)).c_str());
        }
    }
    // Looks with every setting moved inside its range (a fixed sequence), on top of a preset.
    unsigned seed = 20261221;
    auto next = [&seed] {
        seed = seed * 1103515245u + 12345u;
        return static_cast<float>((seed >> 16) & 0x7fff) / 32767.0f;
    };
    for (int i = 0; i < 12; i++) {
        Config c = fresh();
        const Preset base = static_cast<Preset>(i % static_cast<int>(Preset::Custom));
        applyPreset(c.settings, base);
        char* at = reinterpret_cast<char*>(&c.settings);
        std::string moved;
        for (const Field& f : fields()) {
            if (next() < 0.35f) continue; // some stay the preset's
            char v[96];
            if (f.kind == Field::Bool) {
                const bool on = next() < 0.5f;
                *reinterpret_cast<bool*>(at + f.offset) = on;
                snprintf(v, sizeof(v), "%d", on ? 1 : 0);
            } else if (f.kind == Field::Int) {
                const int n = static_cast<int>(std::lround(f.min + next() * (f.max - f.min)));
                *reinterpret_cast<int*>(at + f.offset) = n;
                snprintf(v, sizeof(v), "%d", n);
            } else if (f.kind == Field::Color) {
                float* rgb = reinterpret_cast<float*>(at + f.offset);
                for (int k = 0; k < 3; k++) rgb[k] = next();
                snprintf(v, sizeof(v), "%.9g;%.9g;%.9g", rgb[0], rgb[1], rgb[2]);
            } else {
                const float n = f.min + next() * (f.max - f.min);
                *reinterpret_cast<float*>(at + f.offset) = n;
                snprintf(v, sizeof(v), "%.9g", n);
            }
            moved += std::string("set|") + f.key + "|" + v + "\n";
        }
        printCodes(c, (std::string(presetName(base)) + "|edited").c_str());
        printf("%s", moved.c_str());
        printRound(c, folder, i);
    }
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    if (argc > 2 && !strcmp(argv[1], "--codes")) return dumpCodes(std::wstring(argv[2], argv[2] + strlen(argv[2])).c_str());
    if (argc > 1 && !strcmp(argv[1], "--fields")) {
        static const char* const kKinds[] = {"float", "bool", "color", "int"};
        printf("key,label,category,kind,min,max\n");
        for (const Field& f : fields()) {
            printf("%s,\"%s\",%s,%s,%.9g,%.9g\n", f.key, f.label, f.category, kKinds[f.kind], f.min, f.max);
        }
        // Preset fields without an ini key (no row in the field table): SkyColorDrop (Golden Hour 7, config.cpp:1803;
        // pipeline.cpp:830-838). TMVS has no slider for it, the range is OpenTMF's (tmf-shaderpack tmvs.rs, 0..30).
        printf("SkyColorDrop,\"Sky colour drop\",Sky,float,0,30\n");
        return 0;
    }
    // --kept: the fields applyPreset keeps from the settings it is applied to (the installation's), found by applying
    // a preset to settings where every field differs from its default. The OpenTMF menu (opentmf/native) keeps the same.
    if (argc > 1 && !strcmp(argv[1], "--kept")) {
        Settings s;
        char* base = reinterpret_cast<char*>(&s);
        for (const Field& f : fields()) {
            if (f.kind == Field::Bool) *reinterpret_cast<bool*>(base + f.offset) = !*reinterpret_cast<bool*>(base + f.offset);
            else if (f.kind == Field::Int) *reinterpret_cast<int*>(base + f.offset) += 1;
            else if (f.kind == Field::Color) reinterpret_cast<float*>(base + f.offset)[0] += 0.0123f;
            else *reinterpret_cast<float*>(base + f.offset) += 0.0123f;
        }
        const Settings changed = s;
        applyPreset(s, Preset::Vibrant);
        printf("key\n");
        for (const Field& f : fields()) {
            const size_t size = f.kind == Field::Bool ? sizeof(bool) : (f.kind == Field::Color ? sizeof(float) * 3 : sizeof(float));
            if (!memcmp(base + f.offset, reinterpret_cast<const char*>(&changed) + f.offset, size)) printf("%s\n", f.key);
        }
        return 0;
    }
    // --raw: applyPreset alone (no Intensity), the base of a map's code (config.cpp lookFromCompact). Level "raw".
    const bool raw = argc > 1 && !strcmp(argv[1], "--raw");
    printf("preset,level,key,value\n");
    for (int p = 0; p < static_cast<int>(Preset::Custom); p++) {
        if (raw) {
            Settings s;
            applyPreset(s, static_cast<Preset>(p));
            const char* base = reinterpret_cast<const char*>(&s);
            for (const Field& f : fields()) {
                printf("%s,raw,%s,", presetName(static_cast<Preset>(p)), f.key);
                if (f.kind == Field::Bool) printf("%d\n", *reinterpret_cast<const bool*>(base + f.offset) ? 1 : 0);
                else if (f.kind == Field::Int) printf("%d\n", *reinterpret_cast<const int*>(base + f.offset));
                else if (f.kind == Field::Color) {
                    const float* c = reinterpret_cast<const float*>(base + f.offset);
                    printf("%.9g;%.9g;%.9g\n", c[0], c[1], c[2]);
                } else printf("%.9g\n", *reinterpret_cast<const float*>(base + f.offset));
            }
            printf("%s,raw,SkyColorDrop,%.9g\n", presetName(static_cast<Preset>(p)), s.skyColorDrop);
            continue;
        }
        for (int level = 0; level < static_cast<int>(Intensity::Count); level++) {
            Settings s;
            applyPreset(s, static_cast<Preset>(p));
            applyIntensity(s, static_cast<Preset>(p), static_cast<Intensity>(level));
            const char* base = reinterpret_cast<const char*>(&s);
            for (const Field& f : fields()) {
                printf("%s,%d,%s,", presetName(static_cast<Preset>(p)), level, f.key);
                if (f.kind == Field::Bool) {
                    printf("%d\n", *reinterpret_cast<const bool*>(base + f.offset) ? 1 : 0);
                } else if (f.kind == Field::Int) {
                    printf("%d\n", *reinterpret_cast<const int*>(base + f.offset));
                } else if (f.kind == Field::Color) {
                    const float* c = reinterpret_cast<const float*>(base + f.offset);
                    printf("%.9g;%.9g;%.9g\n", c[0], c[1], c[2]);
                } else {
                    printf("%.9g\n", *reinterpret_cast<const float*>(base + f.offset));
                }
            }
            printf("%s,%d,SkyColorDrop,%.9g\n", presetName(static_cast<Preset>(p)), level, s.skyColorDrop);
        }
    }
    return 0;
}
