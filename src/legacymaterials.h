#pragma once
#include <cstddef>
#include <string>
#include <unordered_map>
#include <vector>

// The materials of the 2006-engine games (TrackMania Nations ESWC, Sunrise, Original), told by their
// textures. Every block material there draws with its own copy of a shared shader file (or a copy with
// no file at all), and that copy holds the material's textures; the shader file alone doesn't tell
// grass from road, the textures do. The table (src/legacymaterials_table.inc, data/legacy-materials.csv)
// comes from the games' own Material.Gbx files (tools/legacy_materials.py).
//
// LegacyMaterials (settings): grass, dirt, sand, snow and rock get no screen-space reflection, wet sheen
// or puddles (their stencil class is engine::Material::Grass); everything else, and every material the
// table doesn't know, stays as without the setting (class Other).
//
// No Direct3D and no game memory here: engine.cpp reads the textures' file names and the shader's
// stamp, this file decides (tools/legacymaterialstest.cpp tests it).
namespace tmshaders {
namespace legacymaterials {

enum class LegacyClass : unsigned char {
    Unknown = 0, // not in the table: as without the setting
    Road, Ice, Water, Glass, Car, Transition, Deco, // as without the setting
    Grass, Dirt, DirtRoad, Sand, Snow, Rock,         // no reflections, wet sheen or puddles
};

const char* className(LegacyClass c);
bool reflectionsOff(LegacyClass c);
// The stencil class (engine::Material's value): Grass 4 for grass, dirt, sand, snow and rock (no dry
// reflection, no wet sheen, no puddles), Other 0 for the rest (roads, the transitions between road and
// ground, everything the table doesn't know: as without the setting). Dirt roads: Dirt 7 with
// wetDirtRoads (LegacyWetDirtRoads: Forever's dirt, no dry mirror but wet and puddles in the rain), else
// Grass like the rest of the ground.
unsigned char stencilClass(LegacyClass c, bool wetDirtRoads = false);

// ShadeVisualForCurrentPass: three of its callers draw a delayed visual with a pass shader of the
// engine's in the material's place (+0x10) for that call. Which shader names the material: the pass
// shader's own class when it has one (stencil class, not 0), else its tree's.
inline bool useTreeShader(unsigned char shaderClass, unsigned char treeClass) {
    return shaderClass == 0 && treeClass != 0;
}

// A texture's file as the game names it ("Texture\StadiumGrass1.Texture.gbx", a copy's "...gbx?70") ->
// its key, as the table has it ("stadiumgrass1"): the file name without folders, extension and copy
// number, lower case. Empty for no name.
std::string textureKey(const wchar_t* file);
std::string textureKey(const char* file);
// The textures that tell no material (environment maps, Fresnel ramps, cloud shadows).
bool genericTexture(const std::string& key);

struct Match {
    LegacyClass cls = LegacyClass::Unknown;
    const char* material = nullptr; // the table's material, null when told by its textures alone (or unknown)
    const char* environment = nullptr;
    bool uncertain = false;          // the table marks it so
};

// game: legacy::Game's value (0 ESWC, 1 Sunrise, 2 Original). keys: textureKey of each texture the
// shader holds (generic ones and empty keys are ignored).
//  1. The table's material of this game whose whole signature is among the keys, the biggest such
//     signature (a road over the grass textures has the grass textures and its own: the road wins);
//     on a tie one that keeps the reflections wins.
//  2. Else, when every key that tells something is a texture only reflection-free materials of this
//     game use: the class of the most specific of them (a quality level that binds fewer textures).
//  3. Else Unknown.
Match classify(int game, const std::vector<std::string>& keys);
// The table's size for a game (tests, the log).
int tableSize(int game);

// What a shader looked like when it was classified: its file node and its first texture. The engine
// reuses freed shaders' memory (a new map, back from an editor): a pointer alone can't be trusted
// (Forever's capture_147), so an answer holds while its stamp holds.
struct Stamp {
    const void* fid = nullptr;
    const void* bitmap = nullptr;
    bool operator==(const Stamp& o) const { return fid == o.fid && bitmap == o.bitmap; }
};

// shader pointer -> answer, once per shader and map (generation: a counter of map loads and closes).
// Lookups are a hash find, no strings. A shader whose stamp keeps changing keeps its answer after
// kMaxRelooks looks (each look reads its file names).
template <typename T>
class ShaderCache {
public:
    static constexpr int kMaxRelooks = 4;
    static constexpr size_t kMaxEntries = 8192;

    // The answer still valid for this shader, or null (then look it up and put() it).
    const T* find(const void* shader, const Stamp& stamp, long generation) {
        if (generation != m_generation) {
            m_known.clear();
            m_generation = generation;
        }
        const auto it = m_known.find(shader);
        if (it == m_known.end()) {
            m_misses++;
            return nullptr;
        }
        if (!(it->second.stamp == stamp) && it->second.looks < kMaxRelooks) {
            m_misses++;
            return nullptr;
        }
        m_hits++;
        return &it->second.value;
    }
    const T& put(const void* shader, const Stamp& stamp, const T& value) {
        const auto it = m_known.find(shader);
        if (it != m_known.end()) {
            it->second = Entry{stamp, value, it->second.looks + 1};
            return it->second.value;
        }
        if (m_known.size() >= kMaxEntries) m_known.clear();
        return m_known.emplace(shader, Entry{stamp, value, 1}).first->second.value;
    }
    size_t size() const { return m_known.size(); }
    unsigned hits() const { return m_hits; }
    unsigned misses() const { return m_misses; }

private:
    struct Entry {
        Stamp stamp;
        T value;
        int looks;
    };
    std::unordered_map<const void*, Entry> m_known;
    long m_generation = -1;
    unsigned m_hits = 0, m_misses = 0;
};

// The minimap's Real look by a material's shader name (its file name, lower case): ESWC's names list the
// shader's stages. "pdiff": its colour map is projected (texture coordinates from the world position, not the
// mesh's); "fence": a cut-out (the grass blades, alpha tested); "grass": grass where the table doesn't know it.
struct ShaderNameLook {
    bool projected = false, cutout = false, grass = false;
};
inline ShaderNameLook shaderNameLook(const std::wstring& lower) {
    ShaderNameLook l;
    l.projected = lower.find(L"pdiff") != std::wstring::npos;
    l.cutout = lower.find(L"fence") != std::wstring::npos;
    l.grass = lower.find(L"grass") != std::wstring::npos;
    return l;
}

} // namespace legacymaterials
} // namespace tmshaders
