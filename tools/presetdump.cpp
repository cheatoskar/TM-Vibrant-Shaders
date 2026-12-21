// Prints every built-in preset at every Intensity level as one CSV line per setting, straight from
// applyPreset / applyIntensity (src/config.cpp). tools/opentmf/make_looks.py turns it into the
// OpenTMF shader pack's looks, so the pack's presets are the mod's own numbers, not copies by hand.
//
//   tmvs_presetdump > presets.csv
//   preset,level,key,value         (colours as r;g;b, bools 0/1; level 0 Low .. 3 Extreme)
//   tmvs_presetdump --fields > fields.csv
//   key,label,category,kind,min,max (the field table: the menu's names, groups and slider ranges)
#include "config.h"
#include <cstdio>
#include <cstring>

using namespace tmshaders;

int main(int argc, char** argv) {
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
