#include "misc/internal.h"
#include "misc/minimapblocks.h"
#include "engine.h"
#include "log.h"
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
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
// The older games: the game makes a visual's buffers when it first draws it, as the replay's camera comes
// near (my Sunrise and Original tests 2026-12-09: most blocks still without them after four passes), so the
// list is read again every 5 s for 10 minutes while some aren't; logged at the first four and when a pass
// found new meshes.
constexpr int kLegacyPasses = 120;
constexpr int kTracedGround = 2;        // the 2006 engine: the first ground blocks' chains in the log
constexpr int kTracedOther = 3;         // ... and the first others' (roads, platforms)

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

const char* loaderName(const meshread::Layout& a, uintptr_t loader) {
    if (!loader) return "none";
    if (loader == a.geometryStatic) return "Static";
    if (loader == a.geometrySplits) return "StaticVisualSplits";
    if (loader == a.geometrySubVisuals) return "StaticSubVisuals";
    if (a.geometryStreams && loader == a.geometryStreams) return "Streams";
    return "another";
}

// The 2006 engine, a few blocks of each map (the first ground blocks and the first others, a road among
// them): every step of the chain with its raw pointers, class ids and counts, each read guarded on its
// own, so one test of mine shows where a chain ends and what the memory held there.
bool peek(uintptr_t address, uint32_t& value) {
    __try {
        value = meshread::rd(address);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool peekClass(uintptr_t nod, int slot, uint32_t& id) {
    __try {
        id = meshread::classId(nod, slot);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

struct TraceLine {
    std::string text;
    bool stopped = false;
    void add(const char* fmt, ...) {
        char buf[256];
        va_list args;
        va_start(args, fmt);
        vsnprintf(buf, sizeof(buf), fmt, args);
        va_end(args);
        text += buf;
    }
    // A dword of the game's memory; false (and the line says where) when it can't be read.
    bool get(const char* what, uintptr_t address, uint32_t& value) {
        if (stopped) return false;
        if (peek(address, value)) return true;
        add(" [%s at %08x unreadable]", what, static_cast<unsigned>(address));
        stopped = true;
        return false;
    }
    uint32_t cls(const char* what, uintptr_t nod, int slot) {
        uint32_t id = 0;
        if (stopped || !nod || !slot) return 0;
        if (!peekClass(nod, slot, id)) {
            add(" [%s class unreadable]", what);
            stopped = true;
        }
        return id;
    }
};

void traceVisualChain(const meshread::Layout& a, uintptr_t root, TraceLine& t) {
    // The whole tree (children, a mip's level 0), up to 512 nodes: how many are shown, placed, hold a visual,
    // and the first visual found with its keeper.
    uintptr_t stack[64];
    int top = 0, nodes = 0, shown = 0, placed = 0, visuals = 0, depthFirst = -1;
    uintptr_t firstTree = 0, firstVisual = 0;
    uint32_t firstFlags = 0;
    float firstAt[3] = {};
    stack[top++] = root;
    while (top > 0 && nodes < 512 && !t.stopped) {
        const uintptr_t tree = stack[--top];
        nodes++;
        uint32_t flags = 0, visual = 0, count = 0, data = 0, vtable = 0, countFn = 0;
        if (!t.get("tree flags", tree + a.treeFlags, flags) || !t.get("tree visual", tree + a.treeVisual, visual) ||
            !t.get("tree children", tree + a.treeChildren, count) || !t.get("tree children", tree + a.treeChildren + 4, data) || !t.get("tree vtable", tree, vtable) ||
            !t.get("tree slot", vtable + 4 * a.treeCountSlot, countFn))
            return;
        if (flags & meshread::kTreeShown) shown++;
        if (flags & meshread::kTreeHasLocation) placed++;
        if (visual) {
            visuals++;
            if (!firstVisual) {
                firstVisual = visual, firstTree = tree, firstFlags = flags, depthFirst = nodes;
                if (flags & meshread::kTreeHasLocation) {
                    uint32_t v[3] = {};
                    for (int k = 0; k < 3; k++) t.get("tree location", tree + a.treeLocation + 0x24 + 4 * k, v[k]);
                    memcpy(firstAt, v, sizeof(firstAt));
                }
            }
        }
        if (count && data && count <= meshread::kMaxChildren) {
            for (uint32_t i = count; i-- > 0 && top < 64;) {
                uint32_t child = 0;
                if (!t.get("tree child", data + 4 * i, child)) return;
                if (child) stack[top++] = child;
            }
        }
        if (countFn == a.mipChildCount && top < 64) {
            uint32_t levels = 0, levelData = 0, level0 = 0;
            if (t.get("mip levels", tree + a.mipLevels, levels) && t.get("mip levels", tree + a.mipLevels + 4, levelData) && levels && levels < 16 && levelData &&
                t.get("mip level 0", levelData, level0) && level0)
                stack[top++] = level0;
        }
    }
    if (t.stopped) return;
    t.add("; the tree: %d nodes, %d shown, %d placed, %d with a visual", nodes, shown, placed, visuals);
    if (!firstVisual) return;
    const uintptr_t visual = firstVisual;
    uint32_t shader = 0, split = 0;
    t.get("tree shader", firstTree + a.treeShader, shader), t.get("tree split", firstTree + a.treeSplit, split);
    if (t.stopped) return;
    t.add("; first visual (node %d): tree %08x flags %08x at %.1f %.1f %.1f shader %08x split %08x visual %08x class %08x", depthFirst,
          static_cast<unsigned>(firstTree), firstFlags, firstAt[0], firstAt[1], firstAt[2], shader, split, static_cast<unsigned>(visual),
          t.cls("visual", visual, a.classIdSlot));
    uint32_t keeper = 0, visualFlags = 0;
    if (!t.get("visual keeper", visual + a.visualKeeper, keeper) || !t.get("visual flags", visual + a.visualFlags, visualFlags)) return;
    t.add(" flags %08x keeper %08x", visualFlags, keeper);
    if (!keeper) return;
    uint32_t back = 0, flags = 0, loader = 0, process = 0, lines = 0, decl = 0, vbObject = 0, ibObject = 0;
    if (!t.get("keeper visual", keeper + a.keeperVisual, back) || !t.get("keeper flags", keeper + a.keeperFlags, flags) ||
        !t.get("keeper loader", keeper + a.keeperLoader, loader) || !t.get("keeper process", keeper + a.keeperProcess, process) ||
        !t.get("keeper lines", keeper + a.keeperLines, lines) || !t.get("keeper decl", keeper + a.keeperDecl, decl) ||
        !t.get("keeper geometry", keeper + a.keeperGeometry, vbObject) || !t.get("keeper indexation", keeper + a.keeperIndexation, ibObject))
        return;
    t.add(" (its visual %08x%s) flags %08x loader %08x %s process %u lines %u decl %08x vb object %08x ib object %08x", back, back == visual ? "" : " NOT this one",
          flags, loader, loaderName(a, loader), process, lines, decl, vbObject, ibObject);
    // The loader with vertex streams: each stream's object and its format, stride, vertex count and buffer.
    if (a.geometryStreams && loader == a.geometryStreams && process <= 1) {
        for (int i = 0; i < ((flags & meshread::kKeeperTwoStreams) ? 2 : 1) && !t.stopped; i++) {
            uint32_t object = 0, format = 0, stride = 0, count = 0, d3d = 0;
            if (!t.get("keeper stream", keeper + a.keeperStreams + 4 * i, object)) return;
            const uintptr_t e = object + meshread::kStreamPerProcess * process;
            if (object && (!t.get("stream format", e + meshread::kStreamFormat, format) || !t.get("stream stride", e + meshread::kStreamStride, stride) ||
                           !t.get("stream vertices", e + meshread::kStreamVertices, count) || !t.get("stream buffer", e + meshread::kStreamD3D, d3d)))
                return;
            t.add("; stream %d %08x: format %08x stride %u, %u vertices, buffer %08x", i, object, format, stride, count, d3d);
        }
    }
}

std::string traceBlock(const meshread::Layout& a, uintptr_t block) {
    TraceLine t;
    uint32_t mobil = 0;
    uint32_t coord[3] = {};
    t.add("block %08x", static_cast<unsigned>(block));
    for (int k = 0; k < 3 && a.blockCoord; k++) t.get("block coord", block + a.blockCoord + 4 * k, coord[k]);
    if (!t.get("block mobil", block + a.blockMobil, mobil)) return t.text;
    t.add(" cell %d %d %d mobil %08x", static_cast<int>(coord[0]), static_cast<int>(coord[1]), static_cast<int>(coord[2]), mobil);
    if (!mobil) return t.text;
    uint32_t scene = 0, model = 0;
    if (!t.get("mobil scene", mobil + 0x14, scene) || !t.get("mobil model", mobil + a.mobilItem + 4, model)) return t.text;
    t.add(" class %08x (+0x14 %08x, model %08x)", t.cls("mobil", mobil, a.classIdSlot), scene, model);
    uint32_t links = 0, linkData = 0;
    if (!t.get("mobil links", mobil + a.mobilLinks, links) || !t.get("mobil links", mobil + a.mobilLinks + 4, linkData)) return t.text;
    t.add(", %u links at %08x", links, linkData);
    if (links && linkData && links <= 64) {
        for (uint32_t k = 0; k < links && k < 4 && !t.stopped; k++) {
            uint32_t link = 0, object = 0;
            if (!t.get("link", linkData + 4 * k, link) || !link || !t.get("link object", link + a.linkObject, object)) continue;
            t.add(" [link %08x object %08x class %08x]", link, object, t.cls("link object", object, a.classIdSlot));
        }
        if (t.stopped) return t.text;
    }
    uint32_t item = 0;
    if (!t.get("mobil item", mobil + a.mobilItem, item)) return t.text;
    t.add("; item %08x", item);
    if (!item) return t.text;
    t.add(" class %08x", t.cls("item", item, a.classIdSlot));
    uint32_t corpora = 0, corpusData = 0, solid = 0;
    if (!t.get("item corpora", item + a.itemCorpora, corpora) || !t.get("item corpora", item + a.itemCorpora + 4, corpusData) ||
        !t.get("item solid", item + a.itemSolid, solid))
        return t.text;
    t.add(", %u corpora at %08x", corpora, corpusData);
    if (corpora && corpusData) {
        for (uint32_t i = 0; i < corpora && i < 3 && !t.stopped; i++) {
            uint32_t corpus = 0, corpusItem = 0, dyna = 0, zone = 0;
            if (!t.get("corpus", corpusData + 4 * i, corpus) || !corpus) continue;
            if (!t.get("corpus item", corpus + a.corpusItem, corpusItem) || !t.get("corpus zone", corpus + 0x14, zone)) break;
            if (a.corpusDyna && !t.get("corpus dyna", corpus + a.corpusDyna, dyna)) break;
            uint32_t place[12] = {};
            for (int k = 0; k < 12 && !t.stopped; k++) t.get("corpus place", corpus + a.corpusLocation + 4 * k, place[k]);
            if (t.stopped) break;
            float f[12];
            memcpy(f, place, sizeof(f));
            t.add(" [corpus %08x class %08x item %08x%s zone %08x dyna %08x rows %.2f %.2f %.2f / %.2f %.2f %.2f / %.2f %.2f %.2f at %.1f %.1f %.1f]", corpus,
                  t.cls("corpus", corpus, a.classIdSlot), corpusItem, corpusItem == item ? "" : " NOT this one", zone, dyna, f[0], f[1], f[2], f[3], f[4], f[5], f[6],
                  f[7], f[8], f[9], f[10], f[11]);
        }
        if (t.stopped) return t.text;
    }
    t.add("; solid %08x", solid);
    if (!solid) return t.text;
    t.add(" class %08x", t.cls("solid", solid, a.classIdSlot));
    uint32_t tree = 0, solidModel = 0, useModel = 0;
    if (!t.get("solid tree", solid + a.solidTree, tree)) return t.text;
    const uint32_t ownTree = tree;
    if (a.solidModel && (!t.get("solid model", solid + a.solidModel, solidModel) || !t.get("solid use model", solid + a.solidUseModel, useModel))) return t.text;
    t.add(" tree %08x (model %08x, use model %u)", tree, solidModel, useModel);
    if (useModel && solidModel) {
        uint32_t modelTree = 0;
        if (!t.get("model tree", solidModel + a.solidTree, modelTree)) return t.text;
        t.add(" model class %08x tree %08x", t.cls("model", solidModel, a.classIdSlot), modelTree);
        if (modelTree) tree = modelTree;
    }
    if (!tree) return t.text;
    uint32_t vtable = 0, countFn = 0, childFn = 0, flags = 0, children = 0;
    if (!t.get("tree vtable", tree, vtable) || !t.get("tree slot", vtable + 4 * a.treeCountSlot, countFn) ||
        !t.get("tree slot", vtable + 4 * a.treeChildSlot, childFn) || !t.get("tree flags", tree + a.treeFlags, flags) ||
        !t.get("tree children", tree + a.treeChildren, children))
        return t.text;
    const char* kind = countFn == a.treeChildCount && childFn == a.treeGetChild ? "plain" : countFn == a.mipChildCount && childFn == a.mipGetChild ? "mip" : "other";
    t.add(" class %08x (%s: %08x %08x) flags %08x, %u children", t.cls("tree", tree, a.classIdSlot), kind, countFn, childFn, flags, children);
    traceVisualChain(a, tree, t);
    // The solid's own tree as well when its model's was read (my Sunrise test 2026-12-09: the model's visuals
    // had no keeper; does the instance's own copy have them?).
    if (ownTree && ownTree != tree && !t.stopped) {
        t.add("; the solid's own tree %08x", ownTree);
        traceVisualChain(a, ownTree, t);
    }
    return t.text;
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
    int tracedGround = 0, tracedOther = 0;
    uint32_t lastTraced = ~0u; // a block met again (the queue was full) isn't traced twice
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
             "without an item, %u items without a tree, %u without a corpus of theirs (%u with none, %u with more than %u; corpora skipped: %u of "
             "another item, %u moving, %u with a place that isn't one); %u child mobils, %u link objects that aren't mobils; unreadable at: %u block, "
             "%u links, %u item, %u corpus, %u tree, %u visual; %u solids by their model's tree; items without a corpus placed by their tree: %u at "
             "their block's cell, %u elsewhere (not drawn)",
             g.passes, c.blocks, c.queued, c.unreadable, g.frames, g.ms, c.meshes, c.known, c.outside, c.unusable, c.notLoaded, c.otherKind, c.noDecl, c.noMesh,
             c.otherTree, c.noMobil, c.noItem, c.noTree, c.noCorpus, c.corporaNone, c.corporaMany, meshread::kMaxCorpora, c.corpusForeign, c.corpusMoving,
             c.corpusPlace, c.childMobils, c.otherLinks, c.unreadableAt[meshread::kStageBlock], c.unreadableAt[meshread::kStageLinks],
             c.unreadableAt[meshread::kStageItem], c.unreadableAt[meshread::kStageCorpus], c.unreadableAt[meshread::kStageTree],
             c.unreadableAt[meshread::kStageVisual], c.modelTrees, c.treePlaced, c.treeElsewhere);
    // Why visuals weren't loaded (my Sunrise test 2026-12-09: 8000 that never filled in).
    TMVS_LOG("misc: minimap: not loaded (pass %d): %u visuals without a keeper, %u with another visual's keeper, %u with a keeper but without its "
             "vertex or index buffers; %u of them under a mip; %u mips drawn by another level than 0 (the one the game loaded); the solid's own tree "
             "read where its model's had visuals not loaded: %u times, %u meshes kept from it (where it wasn't kept, %u of its visuals not loaded "
             "either); %u visuals loaded with vertex streams (the pre-lit blocks' loader)",
             g.passes, c.nlNoKeeper, c.nlOtherKeeper, c.nlNoBuffers, c.nlUnderMip, c.otherLevel, c.ownTreeTried, c.ownTreeMeshes, c.ownNotLoaded,
             c.streamVisuals);
}

topview::BlockMesh toTopview(const meshread::Mesh& m) {
    topview::BlockMesh b;
    b.decl = reinterpret_cast<IDirect3DVertexDeclaration9*>(m.decl);
    b.vb = reinterpret_cast<IDirect3DVertexBuffer9*>(m.vb);
    b.stride = m.stride;
    b.vb2 = reinterpret_cast<IDirect3DVertexBuffer9*>(m.vb2);
    b.stride2 = m.stride2;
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

void read(IDirect3DDevice9* device, uint32_t count, uintptr_t data, float cellSize) {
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
        g.tracedGround = 0, g.tracedOther = 0, g.lastTraced = ~0u;
        g.total = Counts();
        g.frames = 0;
        g.ms = 0.0;
        g.hitsLogged = false;
        g.passes = 1;
        g.queuedAll = 0;
        topview::takeBlockHits();
    }
    if (g.done && g.passes < (engine::legacy() ? kLegacyPasses : kPasses) && g.total.notLoaded + g.total.noDecl + g.total.unreadable > 0 && GetTickCount() - g.doneTick > kPassMs) {
        g.passes++;
        g.next = 0;
        g.done = false;
        g.total = Counts();
        // The same blocks traced again at the last of the first passes (15 s on): did the game load their visuals?
        if (g.passes == kPasses) g.tracedGround = 0, g.tracedOther = 0, g.lastTraced = ~0u;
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
        r.cellSize = cellSize;
        uintptr_t block = 0;
        const bool pointer = readBlockPointer(data, g.next, block) && block;
        const bool readable = pointer && readBlockGuarded(r, block);
        // The 2006 engine: a few blocks' chains, once per map, read or not (each step's raw values).
        if (pointer && engine::legacy() && (g.passes == 1 || g.passes == kPasses) && g.next != g.lastTraced && (g.tracedGround < kTracedGround || g.tracedOther < kTracedOther)) {
            const std::string name = engine::legacyBlockName(block);
            const bool ground = minimap::legacyKindOf(name) == minimap::kGround;
            int& traced = ground ? g.tracedGround : g.tracedOther;
            if (traced < (ground ? kTracedGround : kTracedOther)) {
                traced++;
                g.lastTraced = g.next;
                char result[96];
                if (readable) snprintf(result, sizeof(result), "%d meshes", r.n);
                else snprintf(result, sizeof(result), "unreadable at the %s step", meshread::stageName(r.stage));
                TMVS_LOG("misc: minimap: block %u (%s, pass %d), %s: %s", g.next, name.empty() ? "unnamed" : name.c_str(), g.passes, result,
                         traceBlock(g.layout, block).c_str());
            }
        }
        if (!readable) {
            g.total.unreadable++;
            if (pointer && r.stage >= 0 && r.stage < meshread::kStageCount) g.total.unreadableAt[r.stage]++;
            g.next++;
            continue;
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
        if (g.passes <= kPasses || g.total.queued > 0) logDone();
    }
}

} // namespace blockmesh
} // namespace misc
} // namespace tmshaders
