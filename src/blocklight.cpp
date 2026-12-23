#include "blocklight.h"

#include "engine.h"
#include "evenlight.h"
#include "log.h"
#include "misc/meshread.h"

#include <d3d9.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

// Where things are (TmForever.map's names, read from the exe 2026-12-23; TMUF: UpdateMapping, BlockAdd,
// CacheLoadLightMap and the two Alloc functions are the same instructions, so the same members):
//   CHmsPackLightMap +0x34 its CHmsPackLightMapAlloc, +0x3c CFastBuffer<SBlock> (UpdateMapping), +0x90 the
//     CPlugBitmap of the lightmap (CacheLoadLightMap gives it LightMap0.dds; while the game bakes, a render target).
//   SBlock, 0x30 bytes: +0x0 column, +0x4 row (-1: none), +0x8 cells, +0xc CHmsCorpus, +0x10 its CPlugTree,
//     +0x14 its box, +0x2c 1 for the stadium's shell ("Warp") (BlockAdd, AllocBlock).
//   CHmsPackLightMapAlloc +0x20, +0x24 the size, +0x3c, +0x40 the shell's cells, and four CFastBuffer<ulong>:
//     +0x44 the columns' and +0x50 the rows' first texel, +0x5c and +0x68 their sizes (Reset).
//   A vertex's place in the atlas (ComputeUv01ToLM): u = (first + 1 + uv1.u * (size - 2) / cells) / width, v the same
//     without cells. The DDS is turned upside down when it is loaded (CPlugFileImg::DDS_InvertY), so the texture in
//     memory has row 0 where the grid has it.
//   The meshes come from the models' own data, not from Direct3D: a block the game packs with others into one mesh
//   has no buffers of its own (A01: 91 of the 126 platform blocks; the first version found nothing there, my test
//   2026-12-23). CPlugVisualIndexedTriangles (class 0x0901e000): +0x5c its texture coordinate sets {count, data} of
//   {flags, float2*}, +0x78 its vertices {count, data} of 40 bytes (position, normal, colour), +0x98 its
//   CPlugIndexBuffer, that +0x1c its 16 bit indices {count, data}.
//   Which set is the lightmap's: the material's sampler of the lightmap (CPlugShaderApply +0x94 {count, data} of
//   CPlugBitmapApply*, +0x1c the bitmap: the one of the CHmsPackLightMap) says so in its +0x30, bits 15 to 19.
namespace tmshaders {
namespace blocklight {
namespace {

using misc::meshread::Iso;
using misc::meshread::rd;

constexpr size_t kAlloc = 0x34, kBlocks = 0x3c, kBitmap = 0x90;
constexpr size_t kBlockSize = 0x30, kBlockColumn = 0x0, kBlockRow = 0x4, kBlockCells = 0x8, kBlockCorpus = 0xc, kBlockTree = 0x10, kBlockShell = 0x2c;
constexpr size_t kAllocWidth = 0x20, kAllocHeight = 0x24, kAllocColumnAt = 0x44, kAllocRowAt = 0x50, kAllocColumnSize = 0x5c, kAllocRowSize = 0x68;
constexpr size_t kVisualSets = 0x5c, kVisualVertices = 0x78, kVisualIndices = 0x98, kIndicesData = 0x1c, kVertexSize = 40;
constexpr int kClassIdSlot = 3;
constexpr uint32_t kIndexedTriangles = 0x0901e000;
constexpr size_t kShaderSamplers = 0x94, kSamplerBitmap = 0x1c, kSamplerAddress = 0x30;
constexpr size_t kCorpusLocation = 0x18, kBitmapKeeper = 0x14, kKeeperTexture = 0xc;
constexpr float kMargin = 1.0f; // texels around a cell

constexpr uint32_t kMaxBlocks = 20000;
constexpr int kMaxMeshes = 1024;    // per block
constexpr DWORD kPollMs = 250;      // looks for the texture and for one the game made anew
constexpr DWORD kAgainMs = 3000;    // reads the blocks again while the game hasn't loaded all their meshes,
constexpr int kTries = 5;           // this often

struct Change {
    int mip;
    uint32_t at; // the BC1 block's offset in the packed level
    uint8_t game[8], even[8];
};

struct State {
    uintptr_t map = 0, vtable = 0;
    bool fresh = false;       // a map load since the last look
    DWORD nextLook = 0, nextTry = 0;
    int tries = 0;
    bool done = false;        // this texture has been looked at
    uintptr_t texture = 0;
    std::vector<Change> changes;
    bool shown = false;       // `even` is in the texture
};
State g;
std::atomic<uintptr_t> g_loaded{0};

// The lightmap's texture, 0: none now. The game frees these objects with the map: every step is guarded, and a freed
// CHmsPackLightMap no longer has its vtable.
uintptr_t textureOf(uintptr_t map, uintptr_t vtable) {
    __try {
        if (!map || rd(map) != vtable || !rd(map + kAlloc)) return 0;
        const uintptr_t bitmap = rd(map + kBitmap);
        const uintptr_t keeper = bitmap ? rd(bitmap + kBitmapKeeper) : 0;
        return keeper ? rd(keeper + kKeeperTexture) : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

// The lightmap's CPlugBitmap, as the materials name it.
uintptr_t bitmapOf(uintptr_t map) {
    __try {
        return rd(map + kBitmap);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

bool vtableOf(uintptr_t object, uintptr_t& vtable) {
    __try {
        vtable = rd(object);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

struct Block {
    uintptr_t tree = 0;
    Iso place{};
    float scale[2] = {}, offset[2] = {}; // uv1 -> atlas
};

bool plainBuffer(uintptr_t buffer, uint32_t index, uint32_t& value) {
    if (index >= rd(buffer)) return false;
    value = rd(rd(buffer + 4) + 4 * index);
    return true;
}

// Block i's cell; false: it has none, or its memory isn't what it should be.
bool readBlock(uintptr_t map, uint32_t i, Block& out) {
    __try {
        const uintptr_t alloc = rd(map + kAlloc), b = rd(map + kBlocks + 4) + kBlockSize * i;
        const uint32_t column = rd(b + kBlockColumn), row = rd(b + kBlockRow), cells = rd(b + kBlockCells);
        if (rd(b + kBlockShell) || column == ~0u || row == ~0u || cells == 0 || cells > 64) return false;
        const uint32_t width = rd(alloc + kAllocWidth), height = rd(alloc + kAllocHeight);
        uint32_t x = 0, y = 0, h = 0, w = 0;
        if (!width || !height || !plainBuffer(alloc + kAllocColumnAt, column, x) || !plainBuffer(alloc + kAllocRowAt, row, y) ||
            !plainBuffer(alloc + kAllocRowSize, row, h))
            return false;
        for (uint32_t k = 0; k < cells; k++) {
            uint32_t one = 0;
            if (!plainBuffer(alloc + kAllocColumnSize, column + k, one)) return false;
            w += one;
        }
        out.scale[0] = (w - 2.0f * kMargin) / width / cells;
        out.scale[1] = (h - 2.0f * kMargin) / height;
        out.offset[0] = (x + kMargin) / width;
        out.offset[1] = (y + kMargin) / height;
        const uintptr_t corpus = rd(b + kBlockCorpus);
        out.tree = rd(b + kBlockTree);
        if (!corpus || !out.tree) return false;
        memcpy(&out.place, reinterpret_cast<const void*>(corpus + kCorpusLocation), sizeof(out.place));
        return misc::meshread::sane(out.place);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool walk(misc::meshread::Reader& r, const Block& b) {
    __try {
        misc::meshread::walkTree(r, b.tree, b.place);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// A model in its own space: corners three by three, with their place in the block's cell of the lightmap.
struct Corner { float p[3], uv[2]; };

// The coordinate set a material takes from the lightmap `bitmap`; -1: it doesn't use it.
int lightSet(uintptr_t shader, uintptr_t bitmap) {
    __try {
        const uint32_t count = rd(shader + kShaderSamplers), data = rd(shader + kShaderSamplers + 4);
        if (!bitmap || !data || count > 16) return -1;
        for (uint32_t i = 0; i < count; i++) {
            const uintptr_t sampler = rd(data + 4 * i);
            if (sampler && rd(sampler + kSamplerBitmap) == bitmap) return evenlight::coordinateSet(rd(sampler + kSamplerAddress));
        }
        return -1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

// The size of a model's data; false: another kind of visual, or without that set.
bool modelSize(uintptr_t visual, int set, uint32_t& vertices, uint32_t& indices) {
    __try {
        const uintptr_t buffer = rd(visual + kVisualIndices);
        if (misc::meshread::classId(visual, kClassIdSlot) != kIndexedTriangles || !buffer || static_cast<uint32_t>(set) >= rd(visual + kVisualSets)) return false;
        vertices = rd(visual + kVisualVertices);
        indices = rd(buffer + kIndicesData);
        return vertices > 0 && vertices <= 0x10000 && indices >= 3 && indices <= 3u << 20 && indices % 3 == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool copyModel(uintptr_t visual, int set, uint32_t vertices, uint32_t indices, Corner* out) {
    __try {
        const uintptr_t at = rd(visual + kVisualVertices + 4), uv = rd(rd(visual + kVisualSets + 4) + 8 * set + 4);
        const uintptr_t index = rd(rd(visual + kVisualIndices) + kIndicesData + 4);
        if (!at || !uv || !index) return false;
        for (uint32_t i = 0; i < indices; i++) {
            const uint32_t v = misc::meshread::rd16(index + 2 * i);
            if (v >= vertices) return false;
            memcpy(out[i].p, reinterpret_cast<const void*>(at + kVertexSize * v), 12);
            memcpy(out[i].uv, reinterpret_cast<const void*>(uv + 8 * v), 8);
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// A model's triangles, from the game's own data. False: not readable.
bool readModel(uintptr_t visual, int set, std::vector<Corner>& out) {
    uint32_t vertices = 0, indices = 0;
    if (!modelSize(visual, set, vertices, indices)) return false;
    out.resize(indices);
    if (copyModel(visual, set, vertices, indices, out.data())) return true;
    out.clear();
    return false;
}

// The texture's levels, packed. False: not a BC1 texture that can be read (the game still bakes into it).
bool readTexture(IDirect3DTexture9* texture, evenlight::Atlas& out) {
    D3DSURFACE_DESC d{};
    if (texture->GetType() != D3DRTYPE_TEXTURE || FAILED(texture->GetLevelDesc(0, &d)) || d.Format != D3DFMT_DXT1 || d.Pool != D3DPOOL_MANAGED) return false;
    out.width = static_cast<int>(d.Width);
    out.height = static_cast<int>(d.Height);
    const DWORD levels = texture->GetLevelCount();
    out.mips.assign(levels, {});
    for (DWORD l = 0; l < levels; l++) {
        D3DSURFACE_DESC s{};
        D3DLOCKED_RECT r{};
        if (FAILED(texture->GetLevelDesc(l, &s)) || FAILED(texture->LockRect(l, &r, nullptr, D3DLOCK_READONLY | D3DLOCK_NOSYSLOCK))) return false;
        const size_t row = (s.Width + 3) / 4 * 8, rows = (s.Height + 3) / 4;
        out.mips[l].resize(row * rows);
        for (size_t y = 0; y < rows; y++) memcpy(&out.mips[l][y * row], static_cast<const uint8_t*>(r.pBits) + y * r.Pitch, row);
        texture->UnlockRect(l);
    }
    return true;
}

// Puts the game's light or the evened one into the texture.
void write(IDirect3DTexture9* texture, bool even) {
    for (DWORD l = 0; l < texture->GetLevelCount(); l++) {
        if (std::none_of(g.changes.begin(), g.changes.end(), [&](const Change& c) { return c.mip == static_cast<int>(l); })) continue;
        D3DSURFACE_DESC s{};
        D3DLOCKED_RECT r{};
        if (FAILED(texture->GetLevelDesc(l, &s)) || FAILED(texture->LockRect(l, &r, nullptr, D3DLOCK_NOSYSLOCK))) return;
        const uint32_t row = (s.Width + 3) / 4 * 8;
        for (const Change& c : g.changes) {
            if (c.mip == static_cast<int>(l)) memcpy(static_cast<uint8_t*>(r.pBits) + c.at / row * r.Pitch + c.at % row, even ? c.even : c.game, 8);
        }
        texture->UnlockRect(l);
    }
    g.shown = even;
}

// Whether the texture still holds what was written: the game may have loaded it anew at the same address.
bool stillOurs(IDirect3DTexture9* texture) {
    if (g.changes.empty()) return true;
    const Change& c = g.changes.front();
    D3DSURFACE_DESC s{};
    if (texture->GetType() != D3DRTYPE_TEXTURE || FAILED(texture->GetLevelDesc(c.mip, &s)) || s.Format != D3DFMT_DXT1) return false;
    const LONG row = static_cast<LONG>((s.Width + 3) / 4 * 8), x = static_cast<LONG>(c.at) % row / 8 * 4, y = static_cast<LONG>(c.at) / row * 4;
    const RECT rect = {x, y, x + 4, y + 4};
    D3DLOCKED_RECT r{};
    if (static_cast<UINT>(rect.right) > s.Width || static_cast<UINT>(rect.bottom) > s.Height || FAILED(texture->LockRect(c.mip, &r, &rect, D3DLOCK_READONLY | D3DLOCK_NOSYSLOCK))) return false;
    const bool same = !memcmp(r.pBits, g.shown ? c.even : c.game, 8);
    texture->UnlockRect(c.mip);
    return same;
}

double now() {
    LARGE_INTEGER t, f;
    QueryPerformanceCounter(&t);
    QueryPerformanceFrequency(&f);
    return static_cast<double>(t.QuadPart) * 1000.0 / static_cast<double>(f.QuadPart);
}

uint32_t blockCount(uintptr_t map) {
    __try {
        const uint32_t n = rd(map + kBlocks);
        return n <= kMaxBlocks && rd(map + kBlocks + 4) ? n : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

// Reads the map's blocks and works out what changes in the texture.
enum class Outcome { Done, MeshesMissing, StillBaking };
Outcome compute(IDirect3DTexture9* texture) {
    misc::meshread::Layout layout;
    evenlight::Atlas atlas;
    if (!engine::meshLayout(layout)) return Outcome::Done;
    const double t0 = now();
    if (!readTexture(texture, atlas)) return Outcome::StillBaking; // a map without a saved lightmap: minutes, maybe
    // Computed from the game's own light, also when an earlier try is in the texture.
    if (g.shown) {
        for (const Change& c : g.changes) memcpy(&atlas.mips[c.mip][c.at], c.game, 8);
    }
    if (evenlight::isOcclusion(atlas)) {
        TMVS_LOG("block light: this map's lightmap holds only shading (day or sunrise), nothing to even out");
        return Outcome::Done;
    }
    std::vector<misc::meshread::Mesh> found(kMaxMeshes);
    std::vector<misc::meshread::Node> stack(misc::meshread::kMaxNodes);
    std::vector<evenlight::Tri> tris;
    std::vector<bool> platform;
    std::map<std::wstring, uint32_t> names;                                   // the materials' files, lower case
    std::unordered_map<uintptr_t, uint32_t> materials;                        // shader -> material
    std::unordered_map<uint32_t, int> sets;                                   // material -> its lightmap coordinates, -1 none
    std::map<std::pair<uintptr_t, int>, std::vector<Corner>> meshes;          // each read once
    const uintptr_t lightMap = bitmapOf(g.map);
    const auto materialOf = [&](uintptr_t shader) {
        const auto known = materials.find(shader);
        if (known != materials.end()) return known->second;
        // By its textures: the file is only the shared shader's ("TDiff_Spec_Nrm TLight ..."), the same for many materials.
        wchar_t file[2048] = {};
        if (!engine::materialTextures(reinterpret_cast<const void*>(shader), file, 2048)) engine::materialFile(reinterpret_cast<const void*>(shader), file, 2048);
        std::wstring name = file;
        for (wchar_t& c : name) c = static_cast<wchar_t>(towlower(c));
        const uint32_t id = names.emplace(name, static_cast<uint32_t>(names.size())).first->second;
        if (id >= platform.size()) platform.push_back(evenlight::isPlatform(name.c_str()));
        materials[shader] = id;
        sets.emplace(id, lightSet(shader, lightMap));
        return id;
    };
    unsigned blocks = 0, unread = 0;
    const uint32_t count = blockCount(g.map);
    for (uint32_t i = 0; i < count; i++) {
        Block b;
        if (!readBlock(g.map, i, b)) continue;
        misc::meshread::Reader r;
        r.a = layout;
        r.out = found.data();
        r.max = kMaxMeshes;
        r.stack = stack.data();
        r.allLevels = true;
        r.visuals = true;
        if (!walk(r, b)) continue;
        blocks++;
        // What evenOut needs: everything of a block with several levels of a platform, else its finest platforms.
        bool levels = false;
        for (int k = 0; k < r.n; k++) levels = levels || (found[k].level > 0 && platform[materialOf(found[k].shader)]);
        for (int k = 0; k < r.n; k++) {
            const misc::meshread::Mesh& m = found[k];
            const uint32_t material = materialOf(m.shader);
            if (!levels && (m.level > 0 || !platform[material])) continue;
            const int set = sets[material];
            if (set < 0) continue; // not lit by it
            auto mesh = meshes.find({m.vb, set});
            if (mesh == meshes.end()) {
                mesh = meshes.emplace(std::make_pair(m.vb, set), std::vector<Corner>()).first;
                if (!readModel(m.vb, set, mesh->second)) unread++;
            }
            const std::vector<Corner>& c = mesh->second;
            for (size_t t = 0; t + 2 < c.size(); t += 3) {
                evenlight::Tri tri;
                for (int j = 0; j < 3; j++) {
                    const Corner& from = c[t + j];
                    float p[3];
                    for (int a = 0; a < 3; a++) p[a] = from.p[0] * m.world[0][a] + from.p[1] * m.world[1][a] + from.p[2] * m.world[2][a] + m.world[3][a];
                    tri.p[j] = {p[0], p[1], p[2]};
                    tri.uv[j] = {from.uv[0] * b.scale[0] + b.offset[0], from.uv[1] * b.scale[1] + b.offset[1]};
                }
                tri.block = i;
                tri.material = material;
                tri.level = static_cast<uint32_t>(m.level);
                tris.push_back(tri);
            }
        }
    }
    const double t1 = now();
    const evenlight::Atlas game = atlas;
    const evenlight::Result result = evenlight::evenOut(tris, platform, atlas);
    std::vector<Change> changes;
    for (size_t l = 0; l < atlas.mips.size(); l++) {
        for (size_t at = 0; at + 8 <= atlas.mips[l].size(); at += 8) {
            if (!memcmp(&atlas.mips[l][at], &game.mips[l][at], 8)) continue;
            Change c{static_cast<int>(l), static_cast<uint32_t>(at), {}, {}};
            memcpy(c.game, &game.mips[l][at], 8);
            memcpy(c.even, &atlas.mips[l][at], 8);
            changes.push_back(c);
        }
    }
    if (g.shown) write(texture, false);
    g.changes = std::move(changes);
    TMVS_LOG("block light: %d of %d platform floors with several levels of detail had their light twice, evened out (%u texture blocks of %dx%d); %u of %u map "
             "blocks and %u triangles of %u models read, %u not readable; %.1f ms reading, %.1f ms computing",
             result.evened, result.floors, static_cast<unsigned>(g.changes.size()), atlas.width, atlas.height, blocks, count, static_cast<unsigned>(tris.size()),
             static_cast<unsigned>(meshes.size()), unread, t1 - t0, now() - t1);
    return tris.empty() || unread ? Outcome::MeshesMissing : Outcome::Done;
}

} // namespace

void setLightMap(const void* packLightMap) {
    g_loaded = reinterpret_cast<uintptr_t>(packLightMap);
}

void frame(IDirect3DDevice9* device, bool on) {
    if (!device || engine::legacy()) return;
    if (const uintptr_t loaded = g_loaded.exchange(0)) {
        g.map = loaded;
        if (!vtableOf(loaded, g.vtable)) g.map = 0;
        g.fresh = true;
        g.nextLook = GetTickCount();
    }
    const DWORD tick = GetTickCount();
    if (!g.map || static_cast<LONG>(tick - g.nextLook) < 0) return;
    g.nextLook = tick + kPollMs;
    if (!on && !g.shown) return;
    const uintptr_t address = textureOf(g.map, g.vtable);
    if (!address) return;
    auto* texture = reinterpret_cast<IDirect3DTexture9*>(address);
    if (address != g.texture || !stillOurs(texture)) {
        // Another texture, or this one with the game's own light again.
        g.texture = address;
        g.changes.clear();
        g.shown = false;
        g.done = false;
        g.tries = 0;
        g.nextTry = tick;
    } else if (g.fresh) {
        g.done = false; // the same texture for the next load: its blocks may be others
        g.tries = 0;
        g.nextTry = tick;
    }
    g.fresh = false;
    if (on && !g.done && static_cast<LONG>(tick - g.nextTry) >= 0) {
        const Outcome outcome = compute(texture);
        g.done = outcome == Outcome::Done || (outcome == Outcome::MeshesMissing && ++g.tries >= kTries);
        g.nextTry = tick + kAgainMs;
    }
    if (g.shown != on && !g.changes.empty()) write(texture, on);
}

} // namespace blocklight
} // namespace tmshaders
