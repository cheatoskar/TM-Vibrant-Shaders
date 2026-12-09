// Tests the minimap's rules that need no game (src/misc/minimapblocks.h): what a block is for the picture on
// Forever / Nations ESWC and on Sunrise / Original, that no checkpoint, start, finish or booster block is told
// apart from its road, block names from their info's file, and that the older games never show the minimap
// while a car is driven; and the Real look's block reading (src/misc/meshread.h) on fake objects laid out as
// each game's (Forever, Nations ESWC): the mesh comes out with the game's buffers, draw and place, and every
// break in the chain is skipped and counted. Exit code 0 = all passed.
#include "misc/minimapblocks.h"
#include "misc/meshread.h"
#include <cstdio>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

using namespace tmshaders::misc::minimap;

static int g_failed = 0;
#define CHECK(...) \
    do { \
        if (!(__VA_ARGS__)) { \
            printf("FAIL line %d: %s\n", __LINE__, #__VA_ARGS__); \
            g_failed++; \
        } \
    } while (0)

// The name without its waypoint words: what the block is apart from being a checkpoint, start, finish or booster.
static std::string withoutWaypoint(std::string name) {
    static const char* const kWords[] = {"StartFinishLine", "FinishLine", "StartLine", "CheckPoint", "Checkpoint", "Finish", "Start", "Turbo2",
                                         "Turbo", "SpeedUp"};
    for (const char* w : kWords) {
        for (size_t at; (at = name.find(w)) != std::string::npos;) name.erase(at, std::string(w).size());
    }
    return name;
}


// --- Fake game objects for the block reading ---------------------------------------------------------
namespace mr = tmshaders::misc::meshread;

// Zeroed memory blocks that live until the end of the test, written by offset.
struct Heap {
    std::deque<std::vector<uint32_t>> blocks;
    uintptr_t alloc(size_t bytes) {
        blocks.emplace_back((bytes + 3) / 4 + 4, 0u);
        return reinterpret_cast<uintptr_t>(blocks.back().data());
    }
};
static void put(uintptr_t at, size_t offset, uint32_t value) {
    memcpy(reinterpret_cast<void*>(at + offset), &value, 4);
}
static void put16(uintptr_t at, size_t offset, uint16_t value) {
    memcpy(reinterpret_cast<void*>(at + offset), &value, 2);
}
static void putIso(uintptr_t at, size_t offset, const float m[9], float x, float y, float z) {
    float iso[12];
    memcpy(iso, m, sizeof(float) * 9);
    iso[9] = x, iso[10] = y, iso[11] = z;
    memcpy(reinterpret_cast<void*>(at + offset), iso, sizeof(iso));
}
static uint32_t u(uintptr_t p) {
    return static_cast<uint32_t>(p);
}

static const float kIdentity[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
static const float kTurn90[9] = {0, 0, 1, 0, 1, 0, -1, 0, 0}; // a quarter turn about y (rows)

// One block with one mobil, its item, solid, a mip tree whose level 0 is a tree with a visual drawn by
// the StaticVisualSplits loader as a triangle list with the split range [1, 2). `game` 0 Forever, 1 ESWC, 2 Sunrise.
struct FakeBlock {
    uintptr_t block, mobil, item, solid, corpus, mip, level, visual, keeper, vbObject, ibObject, splits, shader, declarations;
    uintptr_t treeVtable, mipVtable;
};
static const uintptr_t kVb = 0x0aaa0000, kIb = 0x0bbb0000, kDecl = 0x0ddd0000, kVb2 = 0x0aab0000, kDecl2 = 0x0dde0000;
static const uint32_t kFormat = 0x1234, kFormat2 = 0x0801;

static mr::Layout testLayout(int game, Heap& h, uintptr_t& treeVtable, uintptr_t& mipVtable) {
    mr::Layout l = game == 0 ? mr::foreverLayout() : game == 1 ? mr::eswcLayout() : mr::sunriseLayout(false);
    // The code addresses only compared: tokens of this test's own.
    l.treeChildCount = 0x1001, l.treeGetChild = 0x1002, l.mipChildCount = 0x1003, l.mipGetChild = 0x1004;
    l.geometryStatic = 0x2001, l.geometrySplits = 0x2002, l.geometrySubVisuals = 0x2003;
    if (l.geometryStreams) l.geometryStreams = 0x2004;
    treeVtable = h.alloc(64 * 4);
    mipVtable = h.alloc(64 * 4);
    put(treeVtable, 4 * l.treeCountSlot, u(l.treeChildCount));
    put(treeVtable, 4 * l.treeChildSlot, u(l.treeGetChild));
    put(mipVtable, 4 * l.treeCountSlot, u(l.mipChildCount));
    put(mipVtable, 4 * l.treeChildSlot, u(l.mipGetChild));
    // The declarations: another format first, then the mesh's (stream 0 alone), then two streams'.
    l.declarations = h.alloc(8);
    const uintptr_t entries = h.alloc(36);
    put(entries, 0, 0x9999), put(entries, 8, 0x0eee0000);
    put(entries, 12, kFormat), put(entries, 16, 0), put(entries, 20, u(kDecl));
    put(entries, 24, kFormat), put(entries, 28, kFormat2), put(entries, 32, u(kDecl2));
    put(l.declarations, 0, 3), put(l.declarations, 4, u(entries));
    return l;
}

// `mov eax, id; ret` and a vtable whose slot 2 points at it (the 2006 engine's class ids).
static uintptr_t classVtable(Heap& h, uint32_t id) {
    const uintptr_t code = h.alloc(8);
    unsigned char bytes[6] = {0xb8, 0, 0, 0, 0, 0xc3};
    memcpy(bytes + 1, &id, 4);
    memcpy(reinterpret_cast<void*>(code), bytes, 6);
    const uintptr_t vtable = h.alloc(16);
    put(vtable, 8, u(code));
    return vtable;
}

static FakeBlock makeBlock(const mr::Layout& l, int game, Heap& h, uintptr_t treeVtable, uintptr_t mipVtable) {
    FakeBlock f{};
    f.treeVtable = treeVtable, f.mipVtable = mipVtable;
    f.block = h.alloc(0x100), f.mobil = h.alloc(0x100), f.item = h.alloc(0x100), f.solid = h.alloc(0x100), f.corpus = h.alloc(0x100);
    f.mip = h.alloc(0x100), f.level = h.alloc(0x100), f.visual = h.alloc(0x100), f.keeper = h.alloc(0x100);
    f.vbObject = h.alloc(0x40), f.ibObject = h.alloc(0x40), f.splits = h.alloc(3 * mr::kSplitSize), f.shader = h.alloc(0x40);
    put(f.block, l.blockMobil, u(f.mobil));
    put(f.mobil, l.mobilItem, u(f.item));
    if (game >= 1) {
        put(f.item, 0, u(classVtable(h, l.itemClass)));
        put(f.solid, 0, u(classVtable(h, l.solidClass)));
    } else {
        put(f.item, l.itemMobil, u(f.mobil));
    }
    put(f.item, l.itemSolid, u(f.solid));
    const uintptr_t corpora = h.alloc(4);
    put(corpora, 0, u(f.corpus));
    put(f.item, l.itemCorpora, 1), put(f.item, l.itemCorpora + 4, u(corpora));
    put(f.solid, l.solidTree, u(f.mip));
    put(f.corpus, l.corpusItem, u(f.item));
    putIso(f.corpus, l.corpusLocation, kIdentity, 100.0f, 9.0f, 200.0f);
    // The mip: shown, no children of its own, level 0 the tree with the mesh.
    put(f.mip, 0, u(mipVtable));
    put(f.mip, l.treeFlags, mr::kTreeShown);
    const uintptr_t levels = h.alloc(4);
    put(levels, 0, u(f.level));
    put(f.mip, l.mipLevels, 1), put(f.mip, l.mipLevels + 4, u(levels));
    put(f.level, 0, u(treeVtable));
    put(f.level, l.treeFlags, mr::kTreeShown | mr::kTreeHasLocation);
    putIso(f.level, l.treeLocation, kIdentity, 1.0f, 2.0f, 3.0f);
    put(f.level, l.treeVisual, u(f.visual));
    put(f.level, l.treeShader, u(f.shader));
    put16(f.level, l.treeSplit, 1), put16(f.level, l.treeSplit + 2, 1);
    // The visual and its keeper: StaticVisualSplits, a list (kind 2), static indices, three splits.
    put(f.visual, l.visualKeeper, u(f.keeper));
    put(f.visual, l.visualFlags, mr::kVisualStaticIndices);
    put(f.keeper, l.keeperVisual, u(f.visual));
    put(f.keeper, l.keeperFlags, (2u << 16) | 0x400000u);
    put16(f.keeper, l.keeperSplits, 3);
    put(f.keeper, l.keeperDecl, kFormat);
    put(f.keeper, l.keeperLoader, u(l.geometrySplits));
    put(f.keeper, l.keeperGeometry, u(f.vbObject)), put(f.keeper, l.keeperGeometry + 4, 10), put(f.keeper, l.keeperGeometry + 8, 100);
    put(f.keeper, l.keeperIndexation, u(f.ibObject));
    put(f.vbObject, mr::kVertexBufferStride, 32), put(f.vbObject, mr::kVertexBufferD3D, u(kVb));
    put(f.ibObject, mr::kIndexBufferSlots, 300), put(f.ibObject, mr::kIndexBufferSlots + 8, u(kIb));
    put(f.splits, mr::kSplitSize + mr::kSplitFirstIndex, 60), put(f.splits, mr::kSplitSize + mr::kSplitFirstVertex, 20);
    put(f.splits, 2 * mr::kSplitSize + mr::kSplitFirstIndex, 150), put(f.splits, 2 * mr::kSplitSize + mr::kSplitFirstVertex, 50);
    if (l.visualSplitTable) {
        put(f.visual, l.visualSplitTable, 3), put(f.visual, l.visualSplitTable + 4, u(f.splits));
    } else {
        const uintptr_t table = h.alloc(8);
        put(table, 0, 3), put(table, 4, u(f.splits));
        put(f.keeper, l.keeperSplitTable, u(table));
    }
    return f;
}

struct ReadResult {
    std::vector<mr::Mesh> meshes;
    mr::Counts counts;
};
static ReadResult readFake(const mr::Layout& l, uintptr_t block) {
    static std::vector<mr::Node> stack(mr::kMaxNodes);
    ReadResult out;
    out.meshes.resize(64);
    mr::Reader r;
    r.a = l;
    r.out = out.meshes.data();
    r.max = 64;
    r.stack = stack.data();
    mr::readBlock(r, block);
    out.meshes.resize(r.n);
    out.counts = r.counts;
    return out;
}

static bool nearly(float a, float b) {
    return a > b - 1e-4f && a < b + 1e-4f;
}

static void testBlockReading(int game) {
    Heap h;
    uintptr_t treeVtable = 0, mipVtable = 0;
    const mr::Layout l = testLayout(game, h, treeVtable, mipVtable);
    {
        // The mesh as the game draws it: base 10, the split's first vertex 20 and its 30 vertices, indices 60..150.
        const FakeBlock f = makeBlock(l, game, h, treeVtable, mipVtable);
        const ReadResult r = readFake(l, f.block);
        CHECK(r.meshes.size() == 1);
        if (r.meshes.size() == 1) {
            const mr::Mesh& m = r.meshes[0];
            CHECK(m.type == mr::kTriangleList);
            CHECK(m.vb == kVb && m.ib == kIb && m.decl == kDecl && m.stride == 32 && m.shader == f.shader);
            CHECK(m.base == 10 && m.minIndex == 20 && m.vertices == 30 && m.start == 60 && m.count == 30);
            CHECK(nearly(m.world[3][0], 101.0f) && nearly(m.world[3][1], 11.0f) && nearly(m.world[3][2], 203.0f));
            CHECK(nearly(m.world[0][0], 1.0f) && nearly(m.world[1][1], 1.0f) && nearly(m.world[2][2], 1.0f));
        }
        CHECK(r.counts.meshes == 1 && r.counts.notLoaded == 0 && r.counts.otherKind == 0 && r.counts.noDecl == 0);
    }
    if (game != 0) {
        // The older games: the keeper at the visual's +0x2c (0x007e7d71 on ESWC). +0x14 holds floats there (my ESWC
        // test 2026-12-09: 16.0, 96.0), which the first layout took for the keeper on every block.
        CHECK(l.visualKeeper == 0x2c);
        const FakeBlock f = makeBlock(l, game, h, treeVtable, mipVtable);
        put(f.visual, 0x14, 0x41800000u);
        const ReadResult r = readFake(l, f.block);
        CHECK(r.meshes.size() == 1 && r.counts.notLoaded == 0);
    }
    {
        // The corpus turned a quarter about y: the tree's offset (1, 2, 3) turns with it.
        const FakeBlock f = makeBlock(l, game, h, treeVtable, mipVtable);
        putIso(f.corpus, l.corpusLocation, kTurn90, 100.0f, 9.0f, 200.0f);
        const ReadResult r = readFake(l, f.block);
        CHECK(r.meshes.size() == 1);
        if (r.meshes.size() == 1) {
            const mr::Mesh& m = r.meshes[0];
            CHECK(nearly(m.world[3][0], 103.0f) && nearly(m.world[3][1], 11.0f) && nearly(m.world[3][2], 199.0f));
            // Row vectors: the model's x goes where the turn's first column points.
            CHECK(nearly(m.world[0][0], 0.0f) && nearly(m.world[0][2], -1.0f) && nearly(m.world[2][0], 1.0f));
        }
    }
    {
        // The mesh's tree hidden: nothing.
        const FakeBlock f = makeBlock(l, game, h, treeVtable, mipVtable);
        put(f.level, l.treeFlags, mr::kTreeHasLocation);
        CHECK(readFake(l, f.block).meshes.empty());
    }
    {
        // No keeper made by the game yet: skipped as not loaded.
        const FakeBlock f = makeBlock(l, game, h, treeVtable, mipVtable);
        put(f.visual, l.visualKeeper, 0);
        const ReadResult r = readFake(l, f.block);
        CHECK(r.meshes.empty() && r.counts.notLoaded == 1);
    }
    {
        // Why not loaded (the log's breakdown): no keeper, under the mip.
        const FakeBlock f = makeBlock(l, game, h, treeVtable, mipVtable);
        put(f.visual, l.visualKeeper, 0);
        const ReadResult r = readFake(l, f.block);
        CHECK(r.counts.nlNoKeeper == 1 && r.counts.nlOtherKeeper == 0 && r.counts.nlNoBuffers == 0 && r.counts.nlUnderMip == 1);
    }
    {
        // A keeper of another visual; a keeper without its vertex buffer.
        const FakeBlock f = makeBlock(l, game, h, treeVtable, mipVtable);
        put(f.keeper, l.keeperVisual, 0x1234);
        CHECK(readFake(l, f.block).counts.nlOtherKeeper == 1);
        put(f.keeper, l.keeperVisual, u(f.visual));
        put(f.keeper, l.keeperGeometry, 0);
        const ReadResult r = readFake(l, f.block);
        CHECK(r.meshes.empty() && r.counts.nlNoBuffers == 1 && r.counts.notLoaded == 1);
    }
    {
        // A mip whose level 0 the game hasn't loaded (it draws the level for the camera's distance): the first
        // level it has loaded instead.
        const FakeBlock f = makeBlock(l, game, h, treeVtable, mipVtable);
        const uintptr_t far0 = h.alloc(0x100), farVisual = h.alloc(0x100), levels = h.alloc(8);
        put(far0, 0, u(treeVtable));
        put(far0, l.treeFlags, mr::kTreeShown);
        put(far0, l.treeVisual, u(farVisual)), put(far0, l.treeShader, u(f.shader));
        put(levels, 0, u(far0)), put(levels, 4, u(f.level));
        put(f.mip, l.mipLevels, 2), put(f.mip, l.mipLevels + 4, u(levels));
        ReadResult r = readFake(l, f.block);
        CHECK(r.meshes.size() == 1 && r.counts.otherLevel == 1 && r.counts.notLoaded == 0);
        // Level 0 loaded: level 0, as before.
        put(farVisual, l.visualKeeper, u(f.keeper));
        put(f.keeper, l.keeperVisual, u(farVisual));
        r = readFake(l, f.block);
        CHECK(r.counts.otherLevel == 0);
    }
    if (game != 0) {
        // UseModel: the model's tree with nothing loaded, the solid's own tree loaded (my Sunrise test 2026-12-09,
        // Bay: 8000 model visuals without a keeper): the own tree's mesh, the model's misses not counted.
        const FakeBlock f = makeBlock(l, game, h, treeVtable, mipVtable);
        const uintptr_t model = h.alloc(0x100), modelTree = h.alloc(0x100), modelVisual = h.alloc(0x100);
        // A copy of the block's visual (its flags and split table) without the keeper.
        memcpy(reinterpret_cast<void*>(modelVisual), reinterpret_cast<const void*>(f.visual), 0x100);
        put(modelVisual, l.visualKeeper, 0);
        put(model, 0, u(classVtable(h, l.solidClass)));
        put(model, l.solidTree, u(modelTree));
        put(modelTree, 0, u(treeVtable));
        put(modelTree, l.treeFlags, mr::kTreeShown);
        put(modelTree, l.treeVisual, u(modelVisual)), put(modelTree, l.treeShader, u(f.shader));
        put16(modelTree, l.treeSplit, 1), put16(modelTree, l.treeSplit + 2, 1);
        put(f.solid, l.solidModel, u(model)), put(f.solid, l.solidUseModel, 1);
        ReadResult r = readFake(l, f.block);
        CHECK(r.meshes.size() == 1 && r.counts.modelTrees == 1 && r.counts.ownTreeTried == 1 && r.counts.ownTreeMeshes == 1);
        CHECK(r.counts.notLoaded == 0 && r.counts.meshes == 1);
        // The model's tree loaded: drawn by it, the own tree not read.
        put(modelVisual, l.visualKeeper, u(f.keeper));
        put(f.keeper, l.keeperVisual, u(modelVisual));
        r = readFake(l, f.block);
        CHECK(r.meshes.size() == 1 && r.counts.ownTreeTried == 0 && r.counts.modelTrees == 1);
        // Neither loaded: the model's misses counted, no mesh.
        put(f.keeper, l.keeperVisual, 0);
        r = readFake(l, f.block);
        CHECK(r.meshes.empty() && r.counts.ownTreeTried == 1 && r.counts.ownTreeMeshes == 0 && r.counts.notLoaded == 1);
    }
    if (game != 0) {
        // The loader with vertex streams (Sunrise's and Original's pre-lit blocks, my tests 2026-12-09): two
        // streams' objects, base vertex 0, the split range, the declaration by both formats.
        const FakeBlock f = makeBlock(l, game, h, treeVtable, mipVtable);
        const uintptr_t s0 = h.alloc(0x40), s1 = h.alloc(0x40);
        put(f.keeper, l.keeperLoader, u(l.geometryStreams));
        put(f.keeper, l.keeperFlags, (2u << 16) | 0x400000u | mr::kKeeperTwoStreams);
        put(f.keeper, l.keeperGeometry, 0); // the other loaders' slot stays empty
        put(f.keeper, l.keeperStreams, u(s0)), put(f.keeper, l.keeperStreams + 4, u(s1));
        put(s0, mr::kStreamFormat, kFormat), put(s0, mr::kStreamStride, 24), put(s0, mr::kStreamVertices, 100), put(s0, mr::kStreamD3D, u(kVb));
        put(s1, mr::kStreamFormat, kFormat2), put(s1, mr::kStreamStride, 8), put(s1, mr::kStreamVertices, 100), put(s1, mr::kStreamD3D, u(kVb2));
        ReadResult r = readFake(l, f.block);
        CHECK(r.meshes.size() == 1 && r.counts.streamVisuals == 1 && r.counts.notLoaded == 0);
        if (r.meshes.size() == 1) {
            const mr::Mesh& m = r.meshes[0];
            CHECK(m.vb == kVb && m.stride == 24 && m.vb2 == kVb2 && m.stride2 == 8 && m.decl == kDecl2 && m.ib == kIb);
            CHECK(m.base == 0 && m.minIndex == 20 && m.vertices == 30 && m.start == 60 && m.count == 30 && m.type == mr::kTriangleList);
        }
        // One stream: stream 0 alone, its own declaration.
        put(f.keeper, l.keeperFlags, (2u << 16) | 0x400000u);
        r = readFake(l, f.block);
        CHECK(r.meshes.size() == 1 && r.meshes[0].vb2 == 0 && r.meshes[0].decl == kDecl);
        // The second process (the keeper's +0x90): its 16 bytes further on, not made yet.
        put(f.keeper, l.keeperProcess, 1);
        r = readFake(l, f.block);
        CHECK(r.meshes.empty() && r.counts.nlNoBuffers == 1);
        put(f.keeper, l.keeperProcess, 0);
        // The buffer not made yet: not loaded.
        put(s0, mr::kStreamD3D, 0);
        r = readFake(l, f.block);
        CHECK(r.meshes.empty() && r.counts.nlNoBuffers == 1);
    }
    {
        // Another loader (dynamic, sprites): another kind.
        const FakeBlock f = makeBlock(l, game, h, treeVtable, mipVtable);
        put(f.keeper, l.keeperLoader, 0x7777);
        const ReadResult r = readFake(l, f.block);
        CHECK(r.meshes.empty() && r.counts.otherKind == 1);
    }
    {
        // A format the game made no declaration for.
        const FakeBlock f = makeBlock(l, game, h, treeVtable, mipVtable);
        put(f.keeper, l.keeperDecl, 0x5555);
        const ReadResult r = readFake(l, f.block);
        CHECK(r.meshes.empty() && r.counts.noDecl == 1);
    }
    {
        // A strip without its kind's list bit: kind 0, count - 2 triangles from its first index.
        const FakeBlock f = makeBlock(l, game, h, treeVtable, mipVtable);
        put(f.keeper, l.keeperFlags, 0x400000u);
        const ReadResult r = readFake(l, f.block);
        CHECK(r.meshes.size() == 1 && r.meshes[0].type == mr::kTriangleStrip && r.meshes[0].count == 88 && r.meshes[0].minIndex == 0);
    }
    {
        // Lines: not taken.
        const FakeBlock f = makeBlock(l, game, h, treeVtable, mipVtable);
        put(f.keeper, l.keeperLines, 1);
        CHECK(readFake(l, f.block).meshes.empty());
    }
    {
        // A tree of another class (a generator): its children aren't read.
        const FakeBlock f = makeBlock(l, game, h, treeVtable, mipVtable);
        const uintptr_t other = h.alloc(64 * 4);
        put(f.mip, 0, u(other));
        const ReadResult r = readFake(l, f.block);
        CHECK(r.meshes.empty() && r.counts.otherTree == 1);
    }
    {
        // An item that isn't the mobil's (Forever: it doesn't point back; ESWC: not of the item's class).
        const FakeBlock f = makeBlock(l, game, h, treeVtable, mipVtable);
        if (game >= 1) put(f.item, 0, u(classVtable(h, 0x0a011000)));
        else put(f.item, l.itemMobil, 0);
        const ReadResult r = readFake(l, f.block);
        CHECK(r.meshes.empty() && r.counts.noItem == 1);
    }
    {
        // A corpus that isn't the item's: no place, nothing drawn.
        const FakeBlock f = makeBlock(l, game, h, treeVtable, mipVtable);
        put(f.corpus, l.corpusItem, 0);
        const ReadResult r = readFake(l, f.block);
        CHECK(r.meshes.empty() && r.counts.noCorpus == 1 && r.counts.corpusForeign == 1);
    }
    {
        // A moving corpus (a CHmsDyna places it, CHmsCorpus::GetLocation): not a block's place.
        const FakeBlock f = makeBlock(l, game, h, treeVtable, mipVtable);
        put(f.corpus, l.corpusDyna, 0x1234);
        const ReadResult r = readFake(l, f.block);
        CHECK(r.meshes.empty() && r.counts.noCorpus == 1 && r.counts.corpusMoving == 1);
    }
    {
        // An item without corpora, and one with more than a block's: told apart in the log.
        const FakeBlock f = makeBlock(l, game, h, treeVtable, mipVtable);
        put(f.item, l.itemCorpora, 0);
        ReadResult r = readFake(l, f.block);
        CHECK(r.meshes.empty() && r.counts.noCorpus == 1 && r.counts.corporaNone == 1);
        put(f.item, l.itemCorpora, mr::kMaxCorpora + 1);
        r = readFake(l, f.block);
        CHECK(r.meshes.empty() && r.counts.noCorpus == 1 && r.counts.corporaMany == 1);
    }
    {
        // Two corpora of the item (it is in two zones): both places drawn, the second turned.
        const FakeBlock f = makeBlock(l, game, h, treeVtable, mipVtable);
        const uintptr_t second = h.alloc(0x100), corpora = h.alloc(8);
        put(second, l.corpusItem, u(f.item));
        putIso(second, l.corpusLocation, kTurn90, 300.0f, 9.0f, 400.0f);
        put(corpora, 0, u(f.corpus)), put(corpora, 4, u(second));
        put(f.item, l.itemCorpora, 2), put(f.item, l.itemCorpora + 4, u(corpora));
        const ReadResult r = readFake(l, f.block);
        CHECK(r.meshes.size() == 2);
        if (r.meshes.size() == 2) CHECK(nearly(r.meshes[1].world[3][0], 303.0f) && nearly(r.meshes[1].world[3][2], 399.0f));
    }
    {
        // A block without its mobil.
        const FakeBlock f = makeBlock(l, game, h, treeVtable, mipVtable);
        put(f.block, l.blockMobil, 0);
        const ReadResult r = readFake(l, f.block);
        CHECK(r.meshes.empty() && r.counts.noMobil == 1);
    }
    {
        // A child mobil through the links (a gate's checkpoint part): its mesh too, once.
        const FakeBlock f = makeBlock(l, game, h, treeVtable, mipVtable);
        const FakeBlock child = makeBlock(l, game, h, treeVtable, mipVtable);
        const uintptr_t link = h.alloc(0x40), links = h.alloc(8);
        put(link, l.linkObject, u(child.mobil));
        put(links, 0, u(link)), put(links, 4, u(link));
        put(f.mobil, l.mobilLinks, 2), put(f.mobil, l.mobilLinks + 4, u(links));
        if (game >= 1) put(child.mobil, 0, u(classVtable(h, l.mobilClass)));
        const ReadResult r = readFake(l, f.block);
        CHECK(r.meshes.size() == 2 && r.counts.childMobils == 1);
    }
    if (game >= 1) {
        // ESWC: a link's object that isn't a mobil (a light): its +0x3c isn't read as an item. Here that
        // word holds an address that can't be read; reading it would fail the whole block.
        const FakeBlock f = makeBlock(l, game, h, treeVtable, mipVtable);
        const uintptr_t light = h.alloc(0x100), link = h.alloc(0x40), links = h.alloc(4);
        put(light, 0, u(classVtable(h, 0x0a005000)));
        put(light, l.mobilItem, 0x10); // the first page: never readable
        put(link, l.linkObject, u(light));
        put(links, 0, u(link));
        put(f.mobil, l.mobilLinks, 1), put(f.mobil, l.mobilLinks + 4, u(links));
        const ReadResult r = readFake(l, f.block);
        CHECK(r.meshes.size() == 1 && r.counts.otherLinks == 1 && r.counts.childMobils == 0);
    }
    if (game >= 1) {
        // ESWC, Sunrise, Original: a map block's item in no zone (no corpus). Its tree's own places are taken when
        // they lie at the block's cell (the mesh at 1, 2, 3 m: cell 0, 0 of 32 m cells), else nothing is drawn.
        const FakeBlock f = makeBlock(l, game, h, treeVtable, mipVtable);
        put(f.item, l.itemCorpora, 0);
        mr::Reader r;
        std::vector<mr::Mesh> out(4);
        static std::vector<mr::Node> stack(mr::kMaxNodes);
        r.a = l, r.out = out.data(), r.max = 4, r.stack = stack.data(), r.cellSize = 32.0f;
        mr::readBlock(r, f.block);
        CHECK(r.n == 1 && r.counts.treePlaced == 1 && r.counts.corporaNone == 1 && r.counts.meshes == 1);
        if (r.n == 1) CHECK(nearly(out[0].world[3][0], 1.0f) && nearly(out[0].world[3][2], 3.0f));
        put(f.block, l.blockCoord, 10), put(f.block, l.blockCoord + 8, 10);
        mr::Reader r2;
        r2.a = l, r2.out = out.data(), r2.max = 4, r2.stack = stack.data(), r2.cellSize = 32.0f;
        mr::readBlock(r2, f.block);
        CHECK(r2.n == 0 && r2.counts.treeElsewhere == 1 && r2.counts.meshes == 0);
        // No cell size known: not placed at all.
        mr::Reader r3;
        r3.a = l, r3.out = out.data(), r3.max = 4, r3.stack = stack.data();
        mr::readBlock(r3, f.block);
        CHECK(r3.n == 0 && r3.counts.treePlaced == 0 && r3.counts.treeElsewhere == 0);
    }
    if (game >= 1) {
        // UseModel: the model solid's tree is drawn (here the solid's own tree is hidden, the model's is the mesh's).
        const FakeBlock f = makeBlock(l, game, h, treeVtable, mipVtable);
        const uintptr_t model = h.alloc(0x100), hidden = h.alloc(0x100);
        put(model, 0, u(classVtable(h, l.solidClass)));
        put(model, l.solidTree, u(f.mip));
        put(hidden, 0, u(treeVtable));
        put(f.solid, l.solidTree, u(hidden));
        put(f.solid, l.solidModel, u(model)), put(f.solid, l.solidUseModel, 1);
        const ReadResult r = readFake(l, f.block);
        CHECK(r.meshes.size() == 1 && r.counts.modelTrees == 1);
    }
    {
        // Where a read stopped: the reader's step at each point (the guard counts a failure there).
        const FakeBlock f = makeBlock(l, game, h, treeVtable, mipVtable);
        mr::Reader r;
        std::vector<mr::Mesh> out(4);
        static std::vector<mr::Node> stack(mr::kMaxNodes);
        r.a = l, r.out = out.data(), r.max = 4, r.stack = stack.data();
        mr::readBlock(r, f.block);
        CHECK(r.n == 1 && r.stage == mr::kStageTree); // the last step: the tree after its visual
        put(f.item, l.itemCorpora, 0);
        mr::Reader r2 = r;
        r2.n = 0, r2.stage = mr::kStageBlock;
        mr::readBlock(r2, f.block);
        CHECK(r2.n == 0 && r2.stage == mr::kStageCorpus);
        CHECK(std::string(mr::stageName(mr::kStageLinks)) == "links" && std::string(mr::stageName(99)) == "?");
    }
}

int main() {
    // Forever and Nations ESWC (Stadium): as before 2.1.1.
    CHECK(kindOf("StadiumRoadMain") == kTrack);
    CHECK(kindOf("StadiumPlatformCheckpoint") == kTrack);
    CHECK(kindOf("StadiumRoadMainStartLine") == kTrack);
    CHECK(kindOf("StadiumRoadMainTurbo") == kTrack);
    CHECK(kindOf("StadiumRoadDirtHillSlope") == kTrack);
    CHECK(kindOf("StadiumGrass") == kGround);
    CHECK(kindOf("StadiumGrassCheckpoint") == kGround);
    CHECK(kindOf("StadiumDirtHill") == kGround);
    CHECK(kindOf("StadiumInflatableCactus") == kOther);
    CHECK(kindOf("StadiumControlLight") == kOther);

    // Every checkpoint, start, finish and booster block of the 2006 engine's environments (their names from
    // trackmania-internals data/blocks: ESWC Stadium, Sunrise Bay/Coast/Island, Original Alpine/Rally/Speed) is
    // what the rest of its name is: never a kind of its own next to its road.
    static const char* const kStadium[] = {"StadiumCheckpointRingHRoad", "StadiumCheckpointRingV", "StadiumGrassCheckpoint", "StadiumPlatformCheckpoint",
                                           "StadiumPlatformTurboUp", "StadiumRoadDirtCheckpoint", "StadiumRoadDirtHighCheckpoint", "StadiumRoadMainCheckpoint",
                                           "StadiumRoadMainFinishLine", "StadiumRoadMainStartFinishLine", "StadiumRoadMainStartLine", "StadiumRoadMainTurbo",
                                           "StadiumPlatformLoopStart", "StadiumSculptArchRingStart"};
    for (const char* n : kStadium) CHECK(kindOf(n) == kindOf(withoutWaypoint(n)));
    static const char* const kLegacy[] = {
        // Sunrise: Bay
        "BayBridgeCheckpoint", "BayBridgeFinish", "BayBridgeStartLine", "BayBridgeTurbo", "BayBridgeTurbo2", "BayParvisCheckpoint", "BayPlatformCheckpointBase",
        "BayPlatformCheckpointDown", "BayPlatformTurbo2Up", "BayRoadCheckpoint", "BayRoadFinish", "BayRoadStartLine", "BayRoadSupportTurbo", "BayTunnelCheckpoint",
        "BayTunnelTurbo2",
        // Coast
        "CoastCircuitBorderTurbo2Left", "CoastCircuitCheckpoint", "CoastCircuitFinishLine", "CoastCircuitHighCheckpoint", "CoastCircuitRoadStartLine",
        "CoastCircuitStartFinishLine", "CoastRoadCheckpoint", "CoastRoadCheckpointSupport", "CoastRoadFinish", "CoastRoadStartLine", "CoastRoadTurboSupport",
        "CoastRoadWaterCheckpoint", "CoastRoadWaterFinish", "CoastRoadWaterStartLine", "CoastRoadWaterTurbo", "CoastTunnelCheckpoint",
        // Island
        "IslandHighWayCheckpoint", "IslandHighWayFinish", "IslandHighWayStartLine", "IslandHighWayTurbo2", "IslandPlatformCheckpoint",
        "IslandPlatformCheckpointSlopeLeft", "IslandPlatformFinishLine", "IslandPlatformStartLine", "IslandPlatformSlope2Turbo2Down", "IslandSeaWayCheckpoint",
        "IslandSeaWayTurbo", "IslandTunnelCheckpoint", "IslandTunnelCircularCheckpoint", "IslandTunnelCircularTurbo",
        // Original: Alpine
        "AlpineIceCheckpoint", "AlpineMetalTubeCheckpoint", "AlpineRoadPlateformTurbo", "AlpineRoadWoodCheckPoint", "AlpineRoadWoodFinish",
        "AlpineRoadWoodStartLine", "AlpineRoadWoodTiltLeftCheckpointGround", "AlpineRoadWoodTurboRampCenter", "AlpineSnowCheckpoint", "AlpineTunnelCheckPoint",
        "AlpineTunnelTurbo",
        // Rally
        "RallyCastleCheckpointPillar", "RallyCastleDrawBridgeSpeedUp", "RallyCastleFinishPillar", "RallyCastleStartPillar", "RallyCastleTurbo",
        "RallyCheckPoint", "RallyFinish", "RallyGrassCheckPoint", "RallyHighCheckpoint", "RallyHighFinish", "RallyHighStartLine", "RallyHill1SpeedUp",
        "RallyMediumCheckpointSpeedUp", "RallyMediumStartLine", "RallyRoadMediumFinish", "RallyRoadSpeedUp", "RallyStartLine", "RallyTreeGround1SpeedUp",
        "RallyTunnelCheckpoint", "RallyTunnelTurbo",
        // Speed
        "SpeedClassicCheckpoint", "SpeedClassicFinish", "SpeedClassicStartLine", "SpeedClassicTurbo", "SpeedGarageCheckpoint", "SpeedGarageTurboSlopeUp",
        "SpeedSandCheckpoint", "SpeedTunnelRoadCheckpoint", "SpeedTunnelTurbo"};
    for (const char* n : kLegacy) {
        CHECK(legacyKindOf(n) == legacyKindOf(withoutWaypoint(n)));
        if (legacyKindOf(n) != legacyKindOf(withoutWaypoint(n))) printf("  %s\n", n);
    }
    // ... and next to its road: a family's checkpoint, start and finish are the kind of its plain road.
    CHECK(legacyKindOf("RallyCheckPoint") == legacyKindOf("RallyGT1"));
    CHECK(legacyKindOf("RallyStartLine") == legacyKindOf("RallyFlat"));
    CHECK(legacyKindOf("SpeedClassicCheckpoint") == legacyKindOf("SpeedClassicGtCurve"));
    CHECK(legacyKindOf("AlpineSnowCheckpoint") == legacyKindOf("AlpineSnowRoad"));
    CHECK(legacyKindOf("AlpineIceCheckpoint") == legacyKindOf("AlpineIceRoad"));
    CHECK(legacyKindOf("CoastRoadWaterCheckpoint") == legacyKindOf("CoastRoadWater"));
    CHECK(legacyKindOf("IslandSeaWayCheckpoint") == legacyKindOf("IslandSeaWay"));
    CHECK(legacyKindOf("BayRoadCheckpoint") == legacyKindOf("BayRoad"));
    // The two kinds: the terrain is ground, the roads track; nothing else.
    CHECK(legacyKindOf("IslandGrass") == kGround);
    CHECK(legacyKindOf("TundraHills") == kGround);
    CHECK(legacyKindOf("SnowToIce") == kGround);
    CHECK(legacyKindOf("DesertToRock") == kGround);
    CHECK(legacyKindOf("Lake") == kGround);
    CHECK(legacyKindOf("IslandHighWay") == kTrack);
    CHECK(legacyKindOf("AlpineRoadWood") == kTrack);
    CHECK(legacyKindOf("SpeedRoad") == kTrack);
    CHECK(legacyKindOf("") == kTrack);
    // Sunrise's sea environments; Original's and Stadium have no sea.
    CHECK(seaEnvironment("BayHarbor") && seaEnvironment("CoastRoad") && seaEnvironment("IslandHighWay"));
    CHECK(!seaEnvironment("AlpineRoadWood") && !seaEnvironment("RallyGT3") && !seaEnvironment("SpeedRoad") && !seaEnvironment("StadiumRoadMain"));
    CHECK(!seaEnvironment("") && !seaEnvironment("XBay"));

    // Names from the info's file name (the 2006 engine's census: "ConstructionBlockInfoRoad\StadiumRoadMain.TMEDRoad.Gbx").
    CHECK(blockName(L"StadiumRoadMain.TMEDRoad.Gbx") == "StadiumRoadMain");
    CHECK(blockName(L"ConstructionBlockInfoClassic\\StadiumRoadMainStart.TMEDClassic.Gbx") == "StadiumRoadMainStart");
    CHECK(blockName(L"Ice.TMEDFlat.Gbx") == "Ice");
    CHECK(blockName(L"") == "");
    CHECK(blockName(nullptr) == "");
    // The directory never counts: every road info sits in "ConstructionBlockInfoRoad" (it would make all of them "Road").
    CHECK(kindOf(blockName(L"ConstructionBlockInfoRoad\\StadiumGrass.TMEDRoad.Gbx")) == kGround);

    // The older games: on screen only in a replay, never while a car is driven (TMX: no minimap in the race).
    for (int editor = 0; editor < 2; editor++) {
        for (int watched = 0; watched < 2; watched++) {
            CHECK(!legacyShown(editor != 0, watched != 0, true));
            CHECK(legacyShown(editor != 0, watched != 0, false) == (editor || watched));
        }
    }

    // CTrackManiaReplayRecord's IsA (Sunrise 0x00785b60, the same bytes in Original and ESWC): itself, then
    // CConstructionReplayRecord; the last compare (CMwNod, with sete) isn't read.
    {
        static const unsigned char kIsa[] = {0x8b, 0x44, 0x24, 0x04, 0x3d, 0x00, 0xe0, 0x07, 0x24, 0x75, 0x08, 0xb8, 0x01, 0x00, 0x00, 0x00, 0xc2, 0x04, 0x00,
                                             0x3d, 0x00, 0xf0, 0x03, 0x24, 0x75, 0x08, 0xb8, 0x01, 0x00, 0x00, 0x00, 0xc2, 0x04, 0x00,
                                             0x33, 0xc9, 0x3d, 0x00, 0x10, 0x00, 0x01, 0x0f, 0x94, 0xc1};
        CHECK(legacyIsaHas(kIsa, 0x2407e000) && legacyIsaHas(kIsa, 0x2403f000));
        CHECK(!legacyIsaHas(kIsa, 0x01001000) && !legacyIsaHas(kIsa, 0x2401b000));
        static const unsigned char kOther[] = {0xb8, 0x00, 0xf0, 0x03, 0x24, 0xc3};
        CHECK(!legacyIsaHas(kOther, 0x2403f000));
    }
    // A replay under a race (Sunrise's My Replays with inputs): watched only when the race's car is the replay's own
    // or there is none and no run of the player's is going; never online, never with the player's own car (TMX).
    CHECK(legacyReplayUnderRace(0x1000, false, 0x1000, true));   // the race's car is the replay's
    CHECK(legacyReplayUnderRace(0x1000, false, 0, false));       // no car in the race, no run going
    CHECK(!legacyReplayUnderRace(0x1000, false, 0, true));       // a run is going without a car found: driven
    CHECK(!legacyReplayUnderRace(0x1000, false, 0x2000, false)); // my car against the replay's ghost
    CHECK(!legacyReplayUnderRace(0x1000, true, 0x1000, false));  // online: never
    CHECK(!legacyReplayUnderRace(0, false, 0, false));           // no ghost of the open replay replays

    // The Real look's block reading, Forever's layout and Nations ESWC's.
    testBlockReading(0);
    testBlockReading(1);
    testBlockReading(2); // Sunrise (Original: the same members)
    // The loader with vertex streams found in each 2006 game (the same code); Forever has none here.
    CHECK(mr::eswcLayout().geometryStreams == 0x00816cc0 && mr::sunriseLayout(false).geometryStreams == 0x006fe5f0);
    CHECK(mr::sunriseLayout(true).geometryStreams == 0x006fd850 && mr::foreverLayout().geometryStreams == 0);
    CHECK(mr::sunriseLayout(true).keeperStreams == 0x1c);

    if (g_failed) {
        printf("%d check(s) failed\n", g_failed);
        return 1;
    }
    printf("minimaptest: all passed\n");
    return 0;
}
