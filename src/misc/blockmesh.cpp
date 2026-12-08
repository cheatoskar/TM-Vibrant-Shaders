#include "misc/internal.h"
#include "engine.h"
#include "log.h"
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

// The Real look picture complete as soon as a map is open: every block's meshes read from the
// game's memory and queued for the picture (topview::addBlockMesh), with the same buffers, draw
// and place the game's renderer uses for them, so what the camera draws later is known already
// (the same placement key). Read only, inside SEH guards; nothing in the game is called or written.
//
// The chain (Ghidra, TMNF names; the same offsets in TMUF: every function used for them ported
// over 256 bytes with tools/port_address.py):
//   CGameCtnBlock +0x30 its CSceneMobil, +0x38 CFastBufferRef<CSceneMobil> (a clip's), see
//     CGameCtnBlock::SetMobilAndHelper; CSceneMobil +0x28 its CHmsItem (whose +0x40 points back),
//     +0x38 its links (CSceneMobil::AddObject), each link's object at +0x18 (the checkpoint part of a
//     gate is such a child mobil).
//   CHmsItem +0x14 CPlugSolid (CHmsItem::SetSolid), +0x34 CFastBuffer<CHmsCorpus*> (AddCorpus);
//     CPlugSolid +0x64 the CPlugTree (CHmsZoneVPacker::AddNewSolid); CHmsCorpus +0x18 its GmIso4
//     place in the world (SetLocation, GetLocation when +0x58, a CHmsDyna, is null), +0x48 its item (SetItem).
//   CPlugTree +0x28 its children (CFastBuffer, CPlugTree::GetChild), +0x5c its GmIso4 (used when
//     +0x9c has bit 4; bit 8: shown), +0x90 CPlugVisual, +0x94 CPlugShader, +0x54/+0x56 its split
//     range (CPlugTree::GetThisToRootTransfo, CHmsZoneVPacker::AddTree, RenderVisual).
//     CPlugTreeVisualMip: the levels at +0xac after the children (GetChild); level 0 is taken.
//   GmIso4: a 3 x 3 matrix by rows, then the translation: p' = R p + t; a child's world is its
//     parent's times its own (GmIso4::SetMult).
//   CPlugVisual +0x14 its CDx9VisualKeeper (RenderVisual), +0x1c flags (bit 0x20: static indices),
//     +0x64 its poly groups (12 bytes: first vertex, first index, index count).
//   CDx9VisualKeeper (CDx9VisualKeeper::LoadAndPrepareGeometry_*, LoadAndPrepareIndexation,
//     RenderVisualGeometry): +0x4 its visual, +0xc flags (bits 16..21 the primitive kind), +0x10
//     the split count, +0x14 its SStreamDecl, +0x2c the geometry loader, +0x30 + 12 p (p = +0x98, the
//     vertex processing) {CDx9VertexBuffer*, first vertex, vertex count}, +0x78 CDx9IndexBuffer*,
//     +0x88 the split table (SPackModel, 0x28 bytes: +0x18 first index, +0x1c first vertex).
//   CDx9VertexBuffer +0x0 stride, +0x14 IDirect3DVertexBuffer9* (managed: CDx9VertexBuffer::Create);
//   CDx9IndexBuffer +0x8 + 12 p {index count, bytes, IDirect3DIndexBuffer9*} (CDx9IndexBuffer::Create).
//   The declaration: CDx9VertexDeclaration::s_Declarations {SStreamDecl, SStreamDecl, IDirect3DVertexDeclaration9*}
//     (StaticSetStream01Decl), found for the keeper's SStreamDecl and none on stream 1.
// Keepers, buffers and declarations are the game's own, made when it loads the map's visuals: a
// visual it hasn't made them for is skipped (counted), the camera fills it in as before.
//
// The 2006 engine (Nations ESWC, Sunrise, Original) has the same renderer with its members elsewhere
// (meshread.h, eswcLayout and sunriseLayout, from each exe's code): the block's one mobil +0x34, the item
// +0x3c (told by its class: it doesn't point back), its solid and corpora, the keeper's loader +0x30,
// geometry +0x34, index buffer +0x7c, process +0x90, the splits in the visual. There the camera's draws
// aren't taken (their material is mostly unknown on that engine): the picture is what the blocks give.
namespace tmshaders {
namespace misc {
namespace blockmesh {
namespace {

using meshread::Counts;

constexpr size_t kInfoId = 0x24;          // Forever: the block info's name (a CMwId), for the log

constexpr int kMaxMeshes = 1024;        // per block
constexpr int kPerFrame = 300;          // meshes queued per frame at most
constexpr double kFrameMs = 1.5;        // reading time per frame at most
constexpr int kPasses = 4;              // passes over a list at most (the first and three more)
constexpr DWORD kPassMs = 5000;         // between them
constexpr int kTracedBlocks = 3;        // the 2006 engine: the first blocks' chains in the log

// All meshes of one block into r.out; false: its memory couldn't be read.
bool readBlockGuarded(meshread::Reader& r, uintptr_t block) {
    __try {
        meshread::readBlock(r, block);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool readBlockPointer(uintptr_t data, uint32_t index, uintptr_t& block) {
    __try {
        block = meshread::rd(data + 4 * index);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool readCoord(const meshread::Layout& a, uintptr_t block, int cell[3], uintptr_t& info) {
    __try {
        for (int k = 0; k < 3; k++) cell[k] = *reinterpret_cast<const int*>(block + a.blockCoord + 4 * k);
        info = meshread::rd(block + a.blockInfo);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// The 2006 engine, the first blocks of a map: what each step of the chain held (class ids, the first
// visual's keeper), so one test of mine tells where a chain ends. Plain data, read inside SEH.
struct Trace {
    uintptr_t mobil = 0, item = 0, solid = 0, tree = 0;
    uint32_t itemClass = 0, solidClass = 0, treeClass = 0, corpora = 0, links = 0;
    uintptr_t visual = 0, keeper = 0, loader = 0;
    uint32_t keeperFlags = 0, process = 0, visualFlags = 0;
};

// The first visual found under a tree (its own, else its first child's, a few levels down).
void traceVisual(const meshread::Layout& a, uintptr_t tree, Trace& t) {
    for (int depth = 0; tree && depth < 6; depth++) {
        const uintptr_t visual = meshread::rd(tree + a.treeVisual);
        if (visual) {
            t.visual = visual;
            t.keeper = meshread::rd(visual + a.visualKeeper);
            t.visualFlags = meshread::rd(visual + a.visualFlags);
            if (t.keeper) {
                t.loader = meshread::rd(t.keeper + a.keeperLoader);
                t.keeperFlags = meshread::rd(t.keeper + a.keeperFlags);
                t.process = meshread::rd(t.keeper + a.keeperProcess);
            }
            return;
        }
        const uint32_t count = meshread::rd(tree + a.treeChildren), data = meshread::rd(tree + a.treeChildren + 4);
        tree = count && data ? meshread::rd(data) : 0;
    }
}

bool traceBlock(const meshread::Layout& a, uintptr_t block, Trace& t) {
    __try {
        t.mobil = meshread::rd(block + a.blockMobil);
        if (!t.mobil) return true;
        t.links = meshread::rd(t.mobil + a.mobilLinks);
        t.item = meshread::rd(t.mobil + a.mobilItem);
        if (!t.item) return true;
        t.itemClass = meshread::classId(t.item, a.classIdSlot);
        t.corpora = meshread::rd(t.item + a.itemCorpora);
        t.solid = meshread::rd(t.item + a.itemSolid);
        if (!t.solid) return true;
        t.solidClass = meshread::classId(t.solid, a.classIdSlot);
        t.tree = meshread::rd(t.solid + a.solidTree);
        if (!t.tree) return true;
        t.treeClass = meshread::classId(t.tree, a.classIdSlot);
        traceVisual(a, t.tree, t);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

const char* loaderName(const meshread::Layout& a, uintptr_t loader) {
    if (!loader) return "none";
    if (loader == a.geometryStatic) return "Static";
    if (loader == a.geometrySplits) return "StaticVisualSplits";
    if (loader == a.geometrySubVisuals) return "StaticSubVisuals";
    return "another";
}

double now() {
    LARGE_INTEGER t, f;
    QueryPerformanceCounter(&t);
    QueryPerformanceFrequency(&f);
    return static_cast<double>(t.QuadPart) * 1000.0 / static_cast<double>(f.QuadPart);
}

struct State {
    bool layoutTried = false, layoutKnown = false;
    meshread::Layout layout{};
    uint32_t count = 0;
    uintptr_t data = 0;
    unsigned epoch = ~0u;
    uint32_t next = 0;
    bool done = false;
    bool sampleLogged = false;
    int traced = 0;
    Counts total;
    unsigned frames = 0;
    double ms = 0.0;
    DWORD doneTick = 0;
    bool hitsLogged = false;
    // Read again 5 s after a pass that met meshes the game hadn't made yet (the list is read while
    // the map loads): at most kPasses passes a list; what is in the picture already is skipped.
    int passes = 0;
    unsigned queuedAll = 0;
    std::vector<meshread::Mesh> meshes;
    std::vector<meshread::Node> stack;
};
State g;

void logDone() {
    const Counts& c = g.total;
    TMVS_LOG("misc: minimap: blocks read (pass %d): %u blocks, %u meshes queued (%u unreadable) in %u frames, %.1f ms; of %u meshes found: %u already in the "
             "picture, %u outside the map's area, %u not usable; visuals skipped: %u not loaded by the game yet, %u of other kinds, %u without the "
             "game's declaration; %u blocks without a mesh found, %u tree nodes of other classes; chains ended: %u blocks without a mobil, %u mobils "
             "without an item, %u items without a tree, %u without a corpus of theirs; %u child mobils",
             g.passes, c.blocks, c.queued, c.unreadable, g.frames, g.ms, c.meshes, c.known, c.outside, c.unusable, c.notLoaded, c.otherKind, c.noDecl, c.noMesh,
             c.otherTree, c.noMobil, c.noItem, c.noTree, c.noCorpus, c.childMobils);
}

topview::BlockMesh toTopview(const meshread::Mesh& m) {
    topview::BlockMesh b;
    b.decl = reinterpret_cast<IDirect3DVertexDeclaration9*>(m.decl);
    b.vb = reinterpret_cast<IDirect3DVertexBuffer9*>(m.vb);
    b.stride = m.stride;
    b.ib = reinterpret_cast<IDirect3DIndexBuffer9*>(m.ib);
    b.type = static_cast<D3DPRIMITIVETYPE>(m.type);
    b.base = m.base;
    b.minIndex = m.minIndex;
    b.vertices = m.vertices;
    b.start = m.start;
    b.count = m.count;
    memcpy(b.world, m.world, sizeof(b.world));
    b.shader = reinterpret_cast<const void*>(m.shader);
    return b;
}

} // namespace

bool available() {
    if (!engine::legacy()) return true;
    static int s_known = -1; // the 2006 engine: asked once (the game doesn't change)
    if (s_known < 0) {
        meshread::Layout layout;
        s_known = engine::meshLayout(layout) ? 1 : 0;
    }
    return s_known == 1;
}

bool firstPassDone() {
    return (g.layoutTried && !g.layoutKnown) || g.done || g.passes > 1;
}

void read(IDirect3DDevice9* device, uint32_t count, uintptr_t data) {
    if (!g.layoutTried) {
        g.layoutTried = true;
        g.layoutKnown = engine::meshLayout(g.layout);
        if (!g.layoutKnown) TMVS_LOG("misc: minimap: the blocks' meshes aren't read in this game (unknown build)");
        else if (engine::legacy()) TMVS_LOG("misc: minimap: Real look reads the blocks' meshes (%s's renderer)", engine::legacyName());
    }
    if (!g.layoutKnown || !device) return;
    if (count != g.count || data != g.data || topview::epoch() != g.epoch) {
        // Another list (another map, the editor's change, the list still filling while the map loads):
        // from the start, quietly (the picture keeps what it has).
        g.count = count;
        g.data = data;
        g.epoch = topview::epoch();
        g.next = 0;
        g.done = false;
        g.sampleLogged = false;
        g.traced = 0;
        g.total = Counts();
        g.frames = 0;
        g.ms = 0.0;
        g.hitsLogged = false;
        g.passes = 1;
        g.queuedAll = 0;
        topview::takeBlockHits();
    }
    if (g.done && g.passes < kPasses && g.total.notLoaded + g.total.noDecl + g.total.unreadable > 0 && GetTickCount() - g.doneTick > kPassMs) {
        g.passes++;
        g.next = 0;
        g.done = false;
        g.total = Counts();
        g.frames = 0;
        g.ms = 0.0;
    }
    if (g.done) {
        // Once, 30 s after: how many of the placements read the camera has found (the same keys
        // both ways; none while the camera saw them would mean they differ). The older games have
        // no camera path: nothing to compare.
        if (!g.hitsLogged && !engine::legacy() && GetTickCount() - g.doneTick > 30000) {
            g.hitsLogged = true;
            TMVS_LOG("misc: minimap: the camera's draws found %u of the %u placements read from the blocks", topview::takeBlockHits(), g.queuedAll);
        }
        return;
    }
    if (!data || count == 0) return;
    if (g.meshes.size() != kMaxMeshes) g.meshes.resize(kMaxMeshes);
    if (g.stack.size() != meshread::kMaxNodes) g.stack.resize(meshread::kMaxNodes);
    const double t0 = now();
    int queued = 0;
    while (g.next < count) {
        meshread::Reader r;
        r.a = g.layout;
        r.out = g.meshes.data();
        r.max = kMaxMeshes;
        r.stack = g.stack.data();
        uintptr_t block = 0;
        if (!readBlockPointer(data, g.next, block) || !block || !readBlockGuarded(r, block)) {
            g.total.unreadable++;
            g.next++;
            continue;
        }
        // The 2006 engine: the first blocks' chains, once per map (what each step held).
        if (engine::legacy() && g.passes == 1 && g.traced < kTracedBlocks) {
            g.traced++;
            Trace t;
            const std::string name = engine::legacyBlockName(block);
            if (traceBlock(g.layout, block, t)) {
                TMVS_LOG("misc: minimap: block %u (%s): mobil %p (%u links), item %p class %08x (%u corpora), solid %p class %08x, tree %p class %08x; first "
                         "visual %p flags %08x, keeper %p loader %s flags %08x process %u; %d meshes",
                         g.next, name.empty() ? "unnamed" : name.c_str(), reinterpret_cast<void*>(t.mobil), t.links, reinterpret_cast<void*>(t.item),
                         t.itemClass, t.corpora, reinterpret_cast<void*>(t.solid), t.solidClass, reinterpret_cast<void*>(t.tree), t.treeClass,
                         reinterpret_cast<void*>(t.visual), t.visualFlags, reinterpret_cast<void*>(t.keeper), loaderName(g.layout, t.loader), t.keeperFlags,
                         t.process, r.n);
            } else {
                TMVS_LOG("misc: minimap: block %u (%s): its chain is not readable", g.next, name.empty() ? "unnamed" : name.c_str());
            }
        }
        // Into the picture's queue; a full queue stops here and the block comes again next frame
        // (what of it went in is known then).
        bool full = false;
        for (int i = 0; i < r.n && !full; i++) {
            switch (topview::addBlockMesh(device, toTopview(r.out[i]))) {
            case topview::BlockMeshResult::Queued: r.counts.queued++, queued++; break;
            case topview::BlockMeshResult::Known: r.counts.known++; break;
            case topview::BlockMeshResult::Outside: r.counts.outside++; break;
            case topview::BlockMeshResult::Unusable: r.counts.unusable++; break;
            case topview::BlockMeshResult::Full: full = true; break;
            }
        }
        if (full) {
            g.total.queued += r.counts.queued; // those went in; the rest of the block next time
            break;
        }
        r.counts.blocks = 1;
        r.counts.noMesh = r.n == 0 ? 1 : 0;
        g.total.add(r.counts);
        // Once per map: the first block with a mesh, its grid cell against its first mesh's place
        // (32 x 8 x 32 m cells in Stadium: the mesh should lie in or next to the cell).
        if (!g.sampleLogged && r.n > 0) {
            g.sampleLogged = true;
            int cell[3] = {};
            uintptr_t info = 0;
            if (readCoord(g.layout, block, cell, info)) {
                const std::string name = engine::legacy() ? engine::legacyBlockName(block)
                                                          : (info ? engine::idText(reinterpret_cast<const void*>(info + kInfoId)) : std::string());
                TMVS_LOG("misc: minimap: first block read: %s at cell %d, %d, %d (%.0f, %.0f, %.0f m), %d meshes, the first at %.1f, %.1f, %.1f",
                         name.empty() ? "(unnamed)" : name.c_str(), cell[0], cell[1], cell[2], cell[0] * 32.0f, cell[1] * 8.0f, cell[2] * 32.0f, r.n,
                         r.out[0].world[3][0], r.out[0].world[3][1], r.out[0].world[3][2]);
            }
        }
        g.next++;
        if (queued >= kPerFrame || now() - t0 > kFrameMs) break;
    }
    g.frames++;
    g.ms += now() - t0;
    if (g.next >= count) {
        g.done = true;
        g.doneTick = GetTickCount();
        g.queuedAll += g.total.queued;
        logDone();
    }
}

} // namespace blockmesh
} // namespace misc
} // namespace tmshaders
