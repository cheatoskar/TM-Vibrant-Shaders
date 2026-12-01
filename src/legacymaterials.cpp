#include "legacymaterials.h"

#include <algorithm>
#include <cstring>
#include <unordered_set>

namespace tmshaders {
namespace legacymaterials {
namespace {

#define TMVS_LEGACY_GENERIC
#include "legacymaterials_table.inc"
#undef TMVS_LEGACY_GENERIC

struct Row {
    const char* game;
    const char* environment;
    const char* material;
    LegacyClass cls;
    bool uncertain;
    const char* signature;
};

constexpr Row kRows[] = {
#include "legacymaterials_table.inc"
};

constexpr const char* kGames[] = {"eswc", "sunrise", "original"};

struct Material {
    const Row* row;
    std::vector<std::string> signature;
};

struct GameTable {
    std::vector<Material> materials;
    // Texture key -> the least specific reflection-free material using it (its base: the snow of the
    // snow, not of the rocks over it), for keys that only such materials use (step 2 of classify).
    std::unordered_map<std::string, const Material*> offOnly;
};

std::vector<std::string> split(const char* list) {
    std::vector<std::string> out;
    const char* start = list;
    for (const char* p = list;; p++) {
        if (*p == '|' || *p == '\0') {
            if (p > start) out.emplace_back(start, p);
            if (!*p) break;
            start = p + 1;
        }
    }
    return out;
}

const GameTable& table(int game) {
    static GameTable s_tables[3];
    static bool s_built = false;
    if (!s_built) {
        s_built = true;
        for (const Row& r : kRows) {
            for (int g = 0; g < 3; g++) {
                if (!strcmp(r.game, kGames[g])) s_tables[g].materials.push_back({&r, split(r.signature)});
            }
        }
        for (GameTable& t : s_tables) {
            std::unordered_set<std::string> kept; // keys any material that keeps the reflections uses
            for (const Material& m : t.materials) {
                if (!reflectionsOff(m.row->cls)) kept.insert(m.signature.begin(), m.signature.end());
            }
            for (const Material& m : t.materials) {
                if (!reflectionsOff(m.row->cls)) continue;
                for (const std::string& key : m.signature) {
                    if (kept.count(key)) continue;
                    const Material*& best = t.offOnly[key];
                    if (!best || m.signature.size() < best->signature.size()) best = &m;
                }
            }
        }
    }
    static const GameTable s_none;
    return game >= 0 && game < 3 ? s_tables[game] : s_none;
}

template <typename Char>
std::string keyOf(const Char* file) {
    std::string out;
    if (!file) return out;
    const Char* name = file;
    for (const Char* p = file; *p; p++) {
        if (*p == '\\' || *p == '/') name = p + 1;
    }
    for (const Char* p = name; *p && *p != '.' && *p != '?'; p++) {
        const unsigned c = static_cast<unsigned>(*p);
        if (c >= 0x80) return std::string(); // the games' files are ASCII
        out += static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c);
    }
    return out;
}

bool startsWith(const std::string& s, const char* prefix) {
    return s.compare(0, strlen(prefix), prefix) == 0;
}

bool endsWith(const std::string& s, const char* suffix) {
    const size_t n = strlen(suffix);
    return s.size() >= n && s.compare(s.size() - n, n, suffix) == 0;
}

} // namespace

const char* className(LegacyClass c) {
    switch (c) {
    case LegacyClass::Road: return "road";
    case LegacyClass::Ice: return "ice";
    case LegacyClass::Water: return "water";
    case LegacyClass::Glass: return "glass";
    case LegacyClass::Car: return "car";
    case LegacyClass::Transition: return "transition";
    case LegacyClass::Deco: return "deco";
    case LegacyClass::Grass: return "grass";
    case LegacyClass::Dirt: return "dirt";
    case LegacyClass::DirtRoad: return "dirt road";
    case LegacyClass::Sand: return "sand";
    case LegacyClass::Snow: return "snow";
    case LegacyClass::Rock: return "rock";
    default: return "unknown";
    }
}

bool reflectionsOff(LegacyClass c) {
    return c >= LegacyClass::Grass;
}

unsigned char stencilClass(LegacyClass c, bool wetDirtRoads) {
    // engine::Material::Grass for the ground, Other for the rest. Not Dirt (7) for the dirt and sand off
    // the road: the lighting pass lets puddles form on Forever's dirt class, and that ground stays dry.
    // A dirt road is a road: Dirt, as Forever's dirt track (no dry mirror, wet and puddles in the rain).
    if (c == LegacyClass::DirtRoad && wetDirtRoads) return 7;
    // The sea (2.0): Forever's water class, so the water effects find it by its material (and only there).
    if (c == LegacyClass::Water) return 5;
    return reflectionsOff(c) ? 4 : 0;
}

std::string textureKey(const wchar_t* file) {
    return keyOf(file);
}

std::string textureKey(const char* file) {
    return keyOf(file);
}

bool genericTexture(const std::string& key) {
    for (const char* p : kGenericPrefixes) {
        if (startsWith(key, p)) return true;
    }
    for (const char* s : kGenericSuffixes) {
        if (endsWith(key, s)) return true;
    }
    for (const char* part : kGenericParts) {
        if (key.find(part) != std::string::npos) return true;
    }
    for (const char* n : kGenericNames) {
        if (key == n) return true;
    }
    return false;
}

Match classify(int game, const std::vector<std::string>& keys) {
    Match out;
    const GameTable& t = table(game);
    // Before the table (2.0): what no Material.Gbx names. The sea draws with its own shader
    // (Shader\SeaTransPC2_2: SeaDuDv, SeaRenderReflection, SeaFresnel; Sunrise's Island, capture 169),
    // the cars with theirs (SportCarSkin, SportCarDetails, ...). Both keys are generic for the table
    // (seadudv) or not in it at all.
    for (const std::string& k : keys) {
        if (startsWith(k, "seadudv") || startsWith(k, "searenderreflection")) {
            out.cls = LegacyClass::Water;
            return out;
        }
    }
    for (const std::string& k : keys) {
        if (startsWith(k, "sportcar") || startsWith(k, "rallycar") || startsWith(k, "snowcar")) {
            out.cls = LegacyClass::Car;
            return out;
        }
    }
    std::unordered_set<std::string> have;
    for (const std::string& k : keys) {
        if (!k.empty() && !genericTexture(k)) have.insert(k);
    }
    if (have.empty()) return out;
    // 1. The biggest signature that is wholly there.
    const Material* best = nullptr;
    for (const Material& m : t.materials) {
        if (m.signature.empty()) continue;
        if (best && m.signature.size() < best->signature.size()) continue;
        bool all = true;
        for (const std::string& key : m.signature) {
            if (!have.count(key)) {
                all = false;
                break;
            }
        }
        if (!all) continue;
        if (best && m.signature.size() == best->signature.size() && (!reflectionsOff(best->row->cls) || reflectionsOff(m.row->cls))) continue;
        best = &m;
    }
    if (best) {
        out.cls = best->row->cls;
        out.material = best->row->material;
        out.environment = best->row->environment;
        out.uncertain = best->row->uncertain;
        return out;
    }
    // 2. Every telling texture belongs to reflection-free materials only: the class of the most specific of
    //    their bases (snow and the rocks' own texture: rock).
    const Material* most = nullptr;
    for (const std::string& k : have) {
        const auto it = t.offOnly.find(k);
        if (it == t.offOnly.end()) return out; // a texture of something else (or unknown): as without the setting
        if (!most || it->second->signature.size() > most->signature.size()) most = it->second;
    }
    out.cls = most->row->cls;
    out.environment = most->row->environment;
    out.uncertain = true;
    return out;
}

int tableSize(int game) {
    return static_cast<int>(table(game).materials.size());
}

} // namespace legacymaterials
} // namespace tmshaders
