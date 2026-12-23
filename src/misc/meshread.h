#pragma once
// The minimap's Real look: a block's meshes read from the game's memory the way its renderer draws them
// (src/misc/blockmesh.cpp is the glue to the game and the picture). Header only and free of Direct3D, so
// tools/minimaptest.cpp walks fake objects laid out like each game's. Every read is a plain load: the
// caller wraps the walk in an SEH guard (the game's memory), the test hands it its own objects.
//
// The same renderer in both engines (Forever and the 2006 engine of Nations ESWC, Sunrise and Original),
// with its members at other offsets; each game's Layout says where (Forever: blockmesh.cpp's comment,
// from TmForever.map; the 2006 engine: engine.cpp, kLegacyMeshLayouts, from each exe's code).
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace tmshaders {
namespace misc {
namespace meshread {

struct Layout {
    // The game's code the reader compares with (absolute addresses, rebased by the engine).
    int treeCountSlot = 0, treeChildSlot = 0;          // CPlugTree's vtable slots: child count, GetChild
    uintptr_t treeChildCount = 0, treeGetChild = 0;    // CPlugTree's (its children only)
    uintptr_t mipChildCount = 0, mipGetChild = 0;      // CPlugTreeVisualMip's (the children, then the levels)
    uintptr_t geometryStatic = 0, geometrySplits = 0, geometrySubVisuals = 0; // the visual keeper's static loaders
    uintptr_t geometryStreams = 0; // the 2006 engine's static loader with one or two vertex streams (0: none)
    uintptr_t declarations = 0;                        // the vertex declarations: {count, data} of {decl0, decl1, IDirect3DVertexDeclaration9*}
    // Class ids told by the vtable's GetMwClassId (`mov eax, id; ret` at classIdSlot; 0: not checked).
    int classIdSlot = 0;
    uint32_t itemClass = 0, solidClass = 0;
    uint32_t mobilClass = 0;      // a link's object is read as a mobil only when of this class (0: not checked)
    // CGameCtnBlock / CConstructionBlock
    size_t blockInfo = 0, blockCoord = 0, blockMobil = 0;
    size_t blockClipMobils = 0;   // {count, data} of a clip's mobils, 0: none
    // CSceneMobil
    size_t mobilItem = 0;
    size_t mobilLinks = 0;        // {count, data} of CSceneObjectLink*
    size_t linkObject = 0;        // the link's object (a child mobil)
    // CHmsItem
    size_t itemSolid = 0, itemCorpora = 0;
    size_t itemMobil = 0;         // its mobil (points back), 0: told by the item's class instead
    size_t solidTree = 0;         // CPlugSolid
    size_t solidModel = 0, solidUseModel = 0; // its Model (a CPlugSolid) and UseModel: the model's tree then (0: not read)
    bool placeByTree = false;     // an item without a corpus: its tree's own places, kept when they lie at the block's cell
    // CHmsCorpus
    size_t corpusLocation = 0, corpusItem = 0;
    size_t corpusDyna = 0;        // a moving corpus' CHmsDyna (skipped), 0: not checked
    // CPlugTree, CPlugTreeVisualMip
    size_t treeChildren = 0, treeSplit = 0, treeLocation = 0, treeVisual = 0, treeShader = 0, treeFlags = 0;
    size_t mipLevels = 0;         // {count, data} of the level trees
    // CPlugVisual
    size_t visualKeeper = 0, visualFlags = 0, visualPolyGroups = 0;
    size_t visualSplitTable = 0;  // {count, data} of the splits in the visual; 0: keeperSplitTable
    // CDx9VisualKeeper
    size_t keeperVisual = 0, keeperFlags = 0, keeperSplits = 0, keeperDecl = 0, keeperLoader = 0, keeperGeometry = 0;
    size_t keeperIndexation = 0, keeperSplitTable = 0, keeperProcess = 0, keeperLines = 0;
    size_t keeperStreams = 0;     // geometryStreams' vertex streams: a pointer each (0: not read)
};

// Forever (TMNF's symbols; TMUF the same offsets, every function used for them ported over 256 bytes; the
// chain in blockmesh.cpp's comment). The code addresses are per build: engine.cpp's kMeshReadAddresses.
inline Layout foreverLayout() {
    Layout l;
    l.treeCountSlot = 31, l.treeChildSlot = 32;
    l.blockInfo = 0x24, l.blockCoord = 0x48, l.blockMobil = 0x30, l.blockClipMobils = 0x38;
    l.mobilItem = 0x28, l.mobilLinks = 0x38, l.linkObject = 0x18;
    l.itemSolid = 0x14, l.itemCorpora = 0x34, l.itemMobil = 0x40;
    l.solidTree = 0x64;
    l.corpusLocation = 0x18, l.corpusItem = 0x48, l.corpusDyna = 0x58;
    l.treeChildren = 0x28, l.treeSplit = 0x54, l.treeLocation = 0x5c, l.treeVisual = 0x90, l.treeShader = 0x94, l.treeFlags = 0x9c;
    l.mipLevels = 0xac;
    l.visualKeeper = 0x14, l.visualFlags = 0x1c, l.visualPolyGroups = 0x64, l.visualSplitTable = 0;
    l.keeperVisual = 0x4, l.keeperFlags = 0xc, l.keeperSplits = 0x10, l.keeperDecl = 0x14, l.keeperLoader = 0x2c, l.keeperGeometry = 0x30;
    l.keeperIndexation = 0x78, l.keeperSplitTable = 0x88, l.keeperProcess = 0x98, l.keeperLines = 0x9c;
    return l;
}

// The 2006 engine's renderer is the same code as Forever's, its members elsewhere. Read from each exe's code
// (static, 2026-12-08: Ghidra and capstone on a copy of the exe) and its reflection tables; the addresses are
// the exe's own (the engine rebases them).
//
// TrackMania Nations ESWC:
//  - CConstructionBlock: +0x24 info, +0x34 Mobil (reflection), the only mobil it holds: its destructor
//    0x006e2140 releases +0x34, the units (+0x28 .. +0x30), +0x24 and +0x20, nothing else.
//  - CSceneMobil: Item +0x3c, Links +0x48 (a buffer object: count +0x4c, data +0x50; each link's +0x1c is
//    its mobil, cleared by the mobil's destructor 0x005999e0, its object at +0x18 as TMNF's
//    CSceneObjectLink). CHmsItem (class 0x06003000): Solid +0x50, Corpuss +0x24 {count, data}; no pointer
//    back to the mobil, so the item is told by its class. CHmsCorpus: Item +0x54, Location +0x18 (GmIso4).
//    CPlugSolid (class 0x09005000): Tree +0x64 (the game's own mobil -> tree, 0x005f6730: +0x3c, +0x50, +0x64).
//    Checked again 2026-12-09 after my first test showed no meshes: CHmsItem::AddCorpus 0x004410e0 appends
//    to {+0x24 count, +0x28 data, +0x2c capacity}; CHmsZone's AddItem 0x004491e0 makes one CHmsCorpus per
//    call (SetItem 0x0043e850 writes +0x54, SetLocation 0x0043ed00 copies 12 dwords to +0x18, +0x14 the
//    zone); GetLocation 0x0043e7a0 reads the CHmsDyna at +0x48 first (a moving corpus: skipped, as in
//    Forever). A link's object (CSceneObjectLink +0x18) is any scene object (lights, sounds): it is read as
//    a mobil only when its class is CSceneMobil's (0x0a011000), else its +0x3c is no item.
//  - CPlugTree: Childs +0x28 {count, data} (vtable 0x00adcd70 slot 35 0x004eba40 `mov eax, [ecx+0x28]`,
//    slot 36 0x004eba50 GetChild), Location +0x5c, Visual +0x90, Shader +0x94, flags +0x9c (bit 8 shown,
//    cleared by RenderVisual 0x007e4890 when the keeper can't be made; bit 4 its location), the split range
//    +0x54/+0x56. CPlugTreeVisualMip (vtable 0x00add3e8): slot 35 0x00500350 (children + levels), slot 36
//    0x00500360, the levels {+0xb0, +0xb4}.
//  - CPlugVisual: its keeper +0x2c, made on demand: RenderVisual 0x007e4890 takes the visual (tree +0x90) and the
//    shader (0x007e57d0), and when the visual's +0x2c is 0 calls its slot 0x190 (0x007e7d10), which allocates the
//    keeper (0x98 bytes), builds it (0x0080d3d0; its +0x4 the visual, 0x00417210) and stores it at +0x2c
//    (0x007e7d71). Until the game has drawn the visual once, +0x2c is 0: "not loaded by the game yet". (My first
//    reading took +0x14 from 0x007ea940, but that one is handed the shader, not the visual: my ESWC test
//    2026-12-09 read floats there, 16.0 and 96.0, on all 1042 blocks.) Flags +0x34 (bit 0x20 static indices,
//    LoadAndPrepareIndexation 0x008176f0 at 0x00817838; bit 8 static geometry, the loader choice 0x0080d88e),
//    the splits {+0x38, +0x3c} (0x28 bytes each, +0x18 first index, +0x1c first vertex: 0x00816c75,
//    0x00817e92), the poly groups {+0x68, +0x6c} (12 bytes: first vertex, first index, index count:
//    0x0081689a, 0x00817e08).
//  - CDx9VisualKeeper: +0x4 its visual, +0xc flags (bits 16..21 the primitive kind, RenderVisualGeometry's
//    switch at 0x00818829 with the same cases as TMNF's; 0x8000000 list, 0xc00000/0x1000000 index kinds,
//    0x40000000 the poly group's range), +0x10 the split count (word, from the visual's +0x38 at 0x0080d813),
//    +0x14 its SStreamDecl, +0x30 the loader (set at 0x0080d840..0x0080d8dd: Static 0x00816ab0,
//    StaticVisualSplits 0x00816b70, StaticSubVisuals 0x00816830; the others dynamic, multi-stream, sprites),
//    +0x34 + 12 p {CDx9VertexBuffer*, first vertex, vertex count} (p = +0x90; the buffer's stride +0x0 and
//    IDirect3DVertexBuffer9 +0x14 handed to SetStreamSource at 0x00816b30), +0x7c the CDx9IndexBuffer
//    (+0x80 for lines; +0x8 + 12 p count, +0x10 + 12 p the IDirect3DIndexBuffer9 set at 0x00817eec), +0x94
//    lines. The declarations: StaticSetStream01Decl 0x00819550 looks up {decl0, decl1, IDirect3DVertexDeclaration9*}
//    in {count, data} at 0x00cb1550 and sets +8 (0x008196f5).
inline Layout eswcLayout() {
    Layout l;
    l.treeCountSlot = 35, l.treeChildSlot = 36;
    l.treeChildCount = 0x004eba40, l.treeGetChild = 0x004eba50, l.mipChildCount = 0x00500350, l.mipGetChild = 0x00500360;
    l.geometryStatic = 0x00816ab0, l.geometrySplits = 0x00816b70, l.geometrySubVisuals = 0x00816830, l.declarations = 0x00cb1550;
    l.classIdSlot = 2, l.itemClass = 0x06003000, l.solidClass = 0x09005000, l.mobilClass = 0x0a011000;
    l.blockInfo = 0x24, l.blockCoord = 0x38, l.blockMobil = 0x34, l.blockClipMobils = 0;
    l.mobilItem = 0x3c, l.mobilLinks = 0x4c, l.linkObject = 0x18;
    l.itemSolid = 0x50, l.itemCorpora = 0x24, l.itemMobil = 0;
    l.solidTree = 0x64, l.solidModel = 0x68, l.solidUseModel = 0x70;
    l.placeByTree = true;
    l.corpusLocation = 0x18, l.corpusItem = 0x54, l.corpusDyna = 0x48;
    l.treeChildren = 0x28, l.treeSplit = 0x54, l.treeLocation = 0x5c, l.treeVisual = 0x90, l.treeShader = 0x94, l.treeFlags = 0x9c;
    l.mipLevels = 0xb0;
    l.visualKeeper = 0x2c, l.visualFlags = 0x34, l.visualPolyGroups = 0x68, l.visualSplitTable = 0x38;
    l.keeperVisual = 0x4, l.keeperFlags = 0xc, l.keeperSplits = 0x10, l.keeperDecl = 0x14, l.keeperLoader = 0x30, l.keeperGeometry = 0x34;
    l.keeperIndexation = 0x7c, l.keeperSplitTable = 0, l.keeperProcess = 0x90, l.keeperLines = 0x94;
    // The static loader with vertex streams (ESWC 0x00816cc0, Sunrise 0x006fe5f0, Original 0x006fd850, the same code):
    // keeper flags bit 29 says two streams; stream i's object at the keeper's +0x1c + 4 i, per process 16 bytes
    // {+4 format, +8 stride, +0xc vertex count, +0x10 IDirect3DVertexBuffer9} (SetStreamSource(i, vb, 0, stride)),
    // base vertex 0, the split range as StaticVisualSplits', the declaration by both formats. My tests 2026-12-09:
    // Original's and Sunrise's blocks draw their own (pre-lit) tree's visuals with it, none loaded by the others.
    l.geometryStreams = 0x00816cc0, l.keeperStreams = 0x1c;
    return l;
}

// TrackMania Sunrise and Original (Original is built on Sunrise's code: the same members, other addresses).
// The visual, its keeper, the vertex and index buffers, the loaders' choice (Sunrise 0x006f5b90, Original
// 0x006f4df0), the indexation and RenderVisualGeometry's switch (the same jump table) are ESWC's code
// instruction for instruction with other globals; the keeper is made into the visual's +0x2c as on ESWC
// (allocated with 0x98 bytes and stored at Sunrise 0x006d2811, Original 0x006d1b91; built by Sunrise 0x006f5700,
// Original 0x006f4960, whose init reads the visual's +0x34, +0x38 and +0x68 as ESWC's). The objects above it are 4 bytes longer from the middle on (reflection): CHmsItem's Solid
// +0x54, CPlugSolid's Tree +0x68, CPlugTree's Location +0x60, Visual +0x94, Shader +0x98, flags +0xa0 (Show
// sets bit 8 there, engine.cpp), the split range still +0x54 (the loaders read it there); the mip's levels
// {+0xb4, +0xb8} (its slot 36: Sunrise 0x004a57c0, Original 0x004a5800). CConstructionBlock, CSceneMobil and
// CHmsCorpus as ESWC's (Mobil +0x34, Item +0x3c, Links +0x48, the corpus' Item +0x54, its CHmsDyna +0x48:
// GetLocation Sunrise 0x005ad990, Original 0x005ad4b0, the same code), CSceneMobil's class 0x0a011000.
inline Layout sunriseLayout(bool original) {
    Layout l = eswcLayout();
    if (original) {
        l.treeChildCount = 0x00448c30, l.treeGetChild = 0x00448c40, l.mipChildCount = 0x004a57f0, l.mipGetChild = 0x004a5800;
        l.geometryStatic = 0x006fd640, l.geometrySplits = 0x006fd700, l.geometrySubVisuals = 0x006fd400, l.declarations = 0x00ba4b90;
        l.geometryStreams = 0x006fd850;
    } else {
        l.treeChildCount = 0x00448a40, l.treeGetChild = 0x00448a50, l.mipChildCount = 0x004a57b0, l.mipGetChild = 0x004a57c0;
        l.geometryStatic = 0x006fe3e0, l.geometrySplits = 0x006fe4a0, l.geometrySubVisuals = 0x006fe1a0, l.declarations = 0x00ba9940;
        l.geometryStreams = 0x006fe5f0;
    }
    l.itemSolid = 0x54;
    l.solidTree = 0x68, l.solidModel = 0x6c, l.solidUseModel = 0x74;
    l.treeLocation = 0x60, l.treeVisual = 0x94, l.treeShader = 0x98, l.treeFlags = 0xa0;
    l.mipLevels = 0xb4;
    return l;
}

// Flags and sizes the same in both engines.
constexpr uint32_t kTreeHasLocation = 0x4, kTreeShown = 0x8;
constexpr uint32_t kVisualStaticIndices = 0x20;
constexpr uint32_t kKeeperIndexKinds = 0x1c00000, kKeeperQuads = 0x1000000, kKeeperListKind0 = 0x8000000, kKeeperPolyGroupRange = 0x40000000;
constexpr size_t kVertexBufferStride = 0x0, kVertexBufferD3D = 0x14;
constexpr uint32_t kKeeperTwoStreams = 0x20000000;
constexpr size_t kStreamPerProcess = 16, kStreamFormat = 0x4, kStreamStride = 0x8, kStreamVertices = 0xc, kStreamD3D = 0x10;
constexpr size_t kIndexBufferSlots = 0x8;
constexpr size_t kSplitSize = 0x28, kSplitFirstIndex = 0x18, kSplitFirstVertex = 0x1c;
constexpr size_t kPolyGroupSize = 12;

constexpr int kMaxMobils = 24;          // per block: its mobil, a clip's, their children
constexpr uint32_t kMaxCorpora = 16;    // per item
constexpr uint32_t kMaxChildren = 512;  // per tree node
constexpr int kMaxNodes = 4096;         // per mobil and corpus

// D3DPRIMITIVETYPE's values.
constexpr int kTriangleList = 4, kTriangleStrip = 5;

// One mesh as the game's renderer draws it: its buffers and draw (base vertex, first vertex, vertex
// count, first index, primitive count), its place (row vectors: x' = x world[0] + y world[1] + z world[2]
// + world[3]) and its material.
struct Mesh {
    uintptr_t decl = 0;   // the game's IDirect3DVertexDeclaration9
    uintptr_t vb = 0;     // IDirect3DVertexBuffer9
    uint32_t stride = 0;
    uintptr_t vb2 = 0;    // the second vertex stream's (0: one stream)
    uint32_t stride2 = 0;
    uintptr_t ib = 0;     // IDirect3DIndexBuffer9
    int type = kTriangleList;
    int32_t base = 0;
    uint32_t minIndex = 0, vertices = 0, start = 0, count = 0;
    float world[4][3] = {};
    uintptr_t shader = 0;
    int level = 0;        // of detail (0 the finest; others only with Reader::allLevels)
};

// What happened to the meshes of the blocks read (for the log).
struct Counts {
    unsigned blocks = 0, unreadable = 0, noMesh = 0;   // blocks: read, not readable, without any mesh found
    unsigned meshes = 0, queued = 0, known = 0, outside = 0, unusable = 0;
    unsigned notLoaded = 0;   // visuals without the game's keeper or buffers yet, of them:
    unsigned nlNoKeeper = 0, nlOtherKeeper = 0, nlNoBuffers = 0; //   no keeper, one of another visual, a keeper without its buffers
    unsigned nlUnderMip = 0;  //   (any of these) in a mip's level (the reader takes level 0)
    unsigned streamVisuals = 0; // visuals the game loads with vertex streams (Sunrise's and Original's pre-lit blocks)
    unsigned otherLevel = 0;  // mips drawn by a level other than 0 (level 0 not loaded, that one loaded)
    unsigned ownTreeTried = 0, ownTreeMeshes = 0, ownNotLoaded = 0; // model trees with visuals not loaded: the own tree read, its meshes kept, its misses where the model's tree was kept
    unsigned otherKind = 0;   // geometry or primitive kinds the reader doesn't take (lines, sprites, dynamic, quads)
    unsigned noDecl = 0;      // no declaration made by the game for its vertex format yet
    unsigned otherTree = 0;   // tree classes whose children aren't read (generators and the like)
    // Where a block's chain ended (each block or mobil once).
    unsigned noMobil = 0;     // blocks without a mobil
    unsigned noItem = 0;      // mobils whose item isn't one
    unsigned noTree = 0;      // items without a solid and its tree
    unsigned noCorpus = 0;    // items without a static corpus that is theirs, of them:
    unsigned corporaNone = 0, corporaMany = 0; //   an empty list, more than kMaxCorpora
    unsigned corpusForeign = 0, corpusMoving = 0, corpusPlace = 0; // corpora of another item, moving ones, places that aren't
    unsigned childMobils = 0; // mobils found through the links (a gate's checkpoint part)
    unsigned otherLinks = 0;  // link objects that aren't mobils (lights, sounds)
    unsigned modelTrees = 0;  // solids drawn by their model's tree (UseModel)
    unsigned treePlaced = 0, treeElsewhere = 0; // items without a corpus: their tree's places at the block's cell, elsewhere
    unsigned unreadableAt[8] = {}; // blocks whose memory couldn't be read, by the step it happened in (Stage)
    void add(const Counts& o) {
        blocks += o.blocks, unreadable += o.unreadable, noMesh += o.noMesh, meshes += o.meshes, queued += o.queued, known += o.known;
        outside += o.outside, unusable += o.unusable, notLoaded += o.notLoaded, otherKind += o.otherKind, noDecl += o.noDecl, otherTree += o.otherTree;
        nlNoKeeper += o.nlNoKeeper, nlOtherKeeper += o.nlOtherKeeper, nlNoBuffers += o.nlNoBuffers, nlUnderMip += o.nlUnderMip;
        ownTreeTried += o.ownTreeTried, ownTreeMeshes += o.ownTreeMeshes, otherLevel += o.otherLevel, streamVisuals += o.streamVisuals, ownNotLoaded += o.ownNotLoaded;
        noMobil += o.noMobil, noItem += o.noItem, noTree += o.noTree, noCorpus += o.noCorpus, childMobils += o.childMobils;
        corporaNone += o.corporaNone, corporaMany += o.corporaMany, corpusForeign += o.corpusForeign, corpusMoving += o.corpusMoving;
        corpusPlace += o.corpusPlace, otherLinks += o.otherLinks, modelTrees += o.modelTrees, treePlaced += o.treePlaced, treeElsewhere += o.treeElsewhere;
        for (int i = 0; i < 8; i++) unreadableAt[i] += o.unreadableAt[i];
    }
};

// The step a block's reading is in (Reader::stage): a read the game's memory refuses is counted there.
enum Stage : int { kStageBlock = 0, kStageLinks = 1, kStageItem = 2, kStageCorpus = 3, kStageTree = 4, kStageVisual = 5, kStageCount = 6 };
inline const char* stageName(int s) {
    static const char* const kNames[kStageCount] = {"block", "links", "item", "corpus", "tree", "visual"};
    return s >= 0 && s < kStageCount ? kNames[s] : "?";
}

inline uint32_t rd(uintptr_t a) {
    return *reinterpret_cast<const uint32_t*>(a);
}
inline uint16_t rd16(uintptr_t a) {
    return *reinterpret_cast<const uint16_t*>(a);
}

// The class id of a nod (`mov eax, id; ret` at the vtable's slot), 0 none.
inline uint32_t classId(uintptr_t nod, int slot) {
    if (!nod) return 0;
    const uintptr_t vtable = rd(nod);
    const unsigned char* code = reinterpret_cast<const unsigned char*>(static_cast<uintptr_t>(rd(vtable + 4 * slot)));
    if (!code || code[0] != 0xb8 || code[5] != 0xc3) return 0;
    uint32_t id;
    memcpy(&id, code + 1, 4);
    return id;
}

struct Iso {
    float m[9]; // rows
    float t[3];
};

inline Iso compose(const Iso& parent, const Iso& local) {
    Iso out;
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 3; c++) out.m[3 * r + c] = parent.m[3 * r] * local.m[c] + parent.m[3 * r + 1] * local.m[3 + c] + parent.m[3 * r + 2] * local.m[6 + c];
        out.t[r] = parent.m[3 * r] * local.t[0] + parent.m[3 * r + 1] * local.t[1] + parent.m[3 * r + 2] * local.t[2] + parent.t[r];
    }
    return out;
}

inline bool sane(const Iso& iso) {
    for (float v : iso.m) {
        if (!std::isfinite(v) || fabsf(v) > 64.0f) return false;
    }
    for (float v : iso.t) {
        if (!std::isfinite(v) || fabsf(v) > 100000.0f) return false;
    }
    return true;
}

struct Node {
    uintptr_t tree;
    Iso world;          // the parent's (the node's own place is applied when it is taken)
    bool mip = false;   // in a mip's level
    int level = 0;      // which one
};

struct Reader {
    Layout a{};
    Counts counts; // this block's
    Mesh* out = nullptr;
    int max = 0, n = 0;
    Node* stack = nullptr; // kMaxNodes
    bool visuals = false;   // each visual shown as a Mesh with only its address (vb), shader, level and place (blocklight.cpp reads the model's own data)
    bool allLevels = false; // every level of detail, not only the finest loaded (blocklight.cpp)
    int stage = kStageBlock;
    // The block's cell (its grid coordinates times the map's cell size, m; cellSize 0: not known), for placeByTree.
    float cellSize = 0.0f, cellHeight = 0.0f;
    bool cellKnown = false;
    float cellX = 0.0f, cellZ = 0.0f; // the cell's centre, m
    uint32_t lastFormat = 0, lastFormat1 = 0;
    uintptr_t lastDecl = 0;
};

// The game's IDirect3DVertexDeclaration9 for a vertex format on stream 0 alone (0: not made yet).
inline uintptr_t declarationOf(Reader& r, uint32_t format, uint32_t format1 = 0) {
    if (format == r.lastFormat && format1 == r.lastFormat1 && r.lastDecl) return r.lastDecl;
    const uint32_t count = rd(r.a.declarations), data = rd(r.a.declarations + 4);
    if (!data || count > 4096) return 0;
    for (uint32_t i = 0; i < count; i++) {
        const uintptr_t e = data + 12 * i;
        if (rd(e) == format && rd(e + 4) == format1) {
            r.lastFormat = format;
            r.lastFormat1 = format1;
            r.lastDecl = rd(e + 8);
            return r.lastDecl;
        }
    }
    return 0;
}

// One tree node's visual as the game's renderer draws it (the static geometry loaders, the
// indexation, RenderVisualGeometry's switch), at `world`.
inline void takeVisual(Reader& r, uintptr_t tree, uintptr_t visual, uintptr_t shader, const Iso& world, bool underMip = false, int level = 0) {
    const Layout& a = r.a;
    r.stage = kStageVisual;
    const uintptr_t keeper = rd(visual + a.visualKeeper);
    // Not loaded: counted by why (the log's breakdown).
    const auto notLoaded = [&](unsigned& why) {
        r.counts.notLoaded++;
        why++;
        if (underMip) r.counts.nlUnderMip++;
    };
    if (!keeper) {
        notLoaded(r.counts.nlNoKeeper);
        return;
    }
    if (rd(keeper + a.keeperVisual) != visual) {
        notLoaded(r.counts.nlOtherKeeper);
        return;
    }
    const uint32_t flags = rd(keeper + a.keeperFlags), process = rd(keeper + a.keeperProcess), loader = rd(keeper + a.keeperLoader);
    if (process > 1 || rd(keeper + a.keeperLines)) {
        r.counts.otherKind++;
        return;
    }
    uint32_t stride = 0, stride2 = 0, allVertices = 0, vertexOffset = 0, format0 = 0, format1 = 0;
    uintptr_t vb = 0, vb2 = 0;
    const bool streams = a.geometryStreams && loader == a.geometryStreams;
    if (streams) {
        // One or two vertex streams, each its own object; the last one's vertex count (the loader's).
        const int n = (flags & kKeeperTwoStreams) ? 2 : 1;
        for (int i = 0; i < n; i++) {
            const uintptr_t object = rd(keeper + a.keeperStreams + 4 * i);
            const uintptr_t e = object ? object + kStreamPerProcess * process : 0;
            const uintptr_t d3d = e ? rd(e + kStreamD3D) : 0;
            const uint32_t st = e ? rd(e + kStreamStride) : 0;
            if (!d3d || st == 0 || st > 256) {
                notLoaded(r.counts.nlNoBuffers);
                return;
            }
            (i ? vb2 : vb) = d3d;
            (i ? stride2 : stride) = st;
            (i ? format1 : format0) = rd(e + kStreamFormat);
            allVertices = rd(e + kStreamVertices);
        }
        r.counts.streamVisuals++;
    } else {
        const uintptr_t geometry = keeper + a.keeperGeometry + 12 * process;
        const uintptr_t vbObject = rd(geometry);
        if (!vbObject) {
            notLoaded(r.counts.nlNoBuffers);
            return;
        }
        stride = rd(vbObject + kVertexBufferStride);
        vb = rd(vbObject + kVertexBufferD3D);
        allVertices = rd(geometry + 8);
        vertexOffset = rd(geometry + 4);
        format0 = rd(keeper + a.keeperDecl);
    }
    uint32_t vertexMin = 0, vertexCount = allVertices;
    if (!vb || stride == 0 || stride > 256 || allVertices == 0 || allVertices > (1u << 20)) {
        notLoaded(r.counts.nlNoBuffers);
        return;
    }
    const uint32_t first = rd16(tree + a.treeSplit), splitCount = rd16(tree + a.treeSplit + 2), splits = rd16(keeper + a.keeperSplits);
    const uintptr_t table = a.visualSplitTable ? visual + a.visualSplitTable : rd(keeper + a.keeperSplitTable);
    uintptr_t splitData = 0;
    if (splits) {
        if (!table || first + splitCount > splits) {
            r.counts.otherKind++;
            return;
        }
        splitData = rd(table + 4);
        if (!splitData) {
            r.counts.otherKind++;
            return;
        }
    }
    const uint32_t polyGroups = rd(visual + a.visualPolyGroups), polyData = rd(visual + a.visualPolyGroups + 4);
    const uint32_t group = rd(tree + a.treeSplit) & 0xfff;
    if (loader == a.geometryStatic || loader == a.geometrySplits || streams) {
        if (splits) { // the tree's share of the visual's vertices (LoadAndPrepareGeometry_StaticVisualSplits)
            vertexMin = first ? rd(splitData + kSplitSize * first + kSplitFirstVertex) : 0;
            vertexCount = (first + splitCount < splits ? rd(splitData + kSplitSize * (first + splitCount) + kSplitFirstVertex) : allVertices) - vertexMin;
        }
    } else if (loader == a.geometrySubVisuals) { // its poly group's vertices (LoadAndPrepareGeometry_StaticSubVisuals)
        if (!polyData || group >= polyGroups) {
            r.counts.otherKind++;
            return;
        }
        const uint32_t groupVertex = rd(polyData + kPolyGroupSize * group);
        vertexOffset += groupVertex;
        vertexCount = polyGroups >= 2 && allVertices % polyGroups == 0 ? allVertices / polyGroups : allVertices - groupVertex;
    } else {
        r.counts.otherKind++; // dynamic, skinned, sprites, streams
        return;
    }
    // The indices: only the static ones the visual keeps (a dynamic index buffer is filled per draw,
    // quads share one buffer; neither is a block's usual mesh).
    if (!(flags & kKeeperIndexKinds) || (flags & kKeeperQuads) || !(rd(visual + a.visualFlags) & kVisualStaticIndices)) {
        r.counts.otherKind++;
        return;
    }
    const uintptr_t ibObject = rd(keeper + a.keeperIndexation);
    if (!ibObject) {
        notLoaded(r.counts.nlNoBuffers);
        return;
    }
    const uint32_t allIndices = rd(ibObject + kIndexBufferSlots + 12 * process);
    const uintptr_t ib = rd(ibObject + kIndexBufferSlots + 12 * process + 8);
    if (!ib || allIndices == 0) {
        notLoaded(r.counts.nlNoBuffers);
        return;
    }
    uint32_t indexStart = 0, indexCount = allIndices;
    if (flags & kKeeperPolyGroupRange) {
        if (!polyData || group >= polyGroups) {
            r.counts.otherKind++;
            return;
        }
        indexStart = rd(polyData + kPolyGroupSize * group + 4);
        indexCount = rd(polyData + kPolyGroupSize * group + 8);
    } else if (splits) {
        indexStart = first ? rd(splitData + kSplitSize * first + kSplitFirstIndex) : 0;
        indexCount = (first + splitCount < splits ? rd(splitData + kSplitSize * (first + splitCount) + kSplitFirstIndex) : allIndices) - indexStart;
    }
    if (indexCount == 0 || indexStart >= allIndices || indexCount > allIndices - indexStart || vertexCount == 0 || vertexCount > allVertices) {
        r.counts.otherKind++;
        return;
    }
    Mesh m;
    switch ((flags >> 16) & 0x3f) { // RenderVisualGeometry's switch
    case 2:
    case 6:
    case 0xd:
    case 0xf:
        m.type = kTriangleList, m.minIndex = vertexMin, m.count = indexCount / 3;
        break;
    case 0:
        if (flags & kKeeperListKind0) m.type = kTriangleList, m.minIndex = 0, m.count = indexCount / 3;
        else m.type = kTriangleStrip, m.minIndex = 0, m.count = indexCount - 2;
        break;
    case 3:
        m.type = kTriangleStrip, m.minIndex = vertexMin, m.count = indexCount - 2;
        break;
    default:
        r.counts.otherKind++; // lines, points, non-indexed
        return;
    }
    if (indexCount < 3) {
        r.counts.otherKind++;
        return;
    }
    m.decl = declarationOf(r, format0, format1);
    if (!m.decl) {
        r.counts.noDecl++;
        return;
    }
    m.vb = vb;
    m.stride = stride;
    m.vb2 = vb2;
    m.stride2 = stride2;
    m.ib = ib;
    m.base = static_cast<int32_t>(vertexOffset);
    m.vertices = vertexCount;
    m.start = indexStart;
    m.shader = shader;
    m.level = level;
    for (int k = 0; k < 3; k++) {
        for (int i = 0; i < 3; i++) m.world[i][k] = world.m[3 * k + i];
        m.world[3][k] = world.t[k];
    }
    if (r.n < r.max) {
        r.out[r.n++] = m;
        r.counts.meshes++;
    }
}

// Whether the game has loaded a visual under a tree node (a short look: its first 64 nodes).
inline bool treeLoaded(const Layout& a, uintptr_t root) {
    uintptr_t stack[64];
    int top = 0, visited = 0;
    stack[top++] = root;
    while (top > 0 && visited++ < 64) {
        const uintptr_t tree = stack[--top];
        const uintptr_t visual = rd(tree + a.treeVisual);
        if (visual) {
            const uintptr_t keeper = rd(visual + a.visualKeeper);
            if (keeper && rd(keeper + a.keeperVisual) == visual) return true;
        }
        const uintptr_t vtable = rd(tree);
        const uint32_t childCount = rd(vtable + a.treeCountSlot * 4), getChild = rd(vtable + a.treeChildSlot * 4);
        if (!(childCount == a.treeChildCount && getChild == a.treeGetChild) && !(childCount == a.mipChildCount && getChild == a.mipGetChild)) continue;
        const uint32_t count = rd(tree + a.treeChildren), data = rd(tree + a.treeChildren + 4);
        if (!count || !data || count > kMaxChildren) continue;
        for (uint32_t i = 0; i < count && top < 64; i++) {
            const uintptr_t child = rd(data + 4 * i);
            if (child) stack[top++] = child;
        }
    }
    return false;
}

// A mesh tree under a corpus' place: each shown node's visual, its children (and a mip's level 0, or the
// first level the game has loaded when level 0 isn't: it draws the level for the camera's distance).
inline void walkTree(Reader& r, uintptr_t root, const Iso& place) {
    const Layout& a = r.a;
    Node* stack = r.stack;
    int top = 0, visited = 0;
    stack[top++] = {root, place, false, 0};
    while (top > 0 && visited++ < kMaxNodes) {
        const Node node = stack[--top];
        const uintptr_t tree = node.tree;
        const uint32_t flags = rd(tree + a.treeFlags);
        if (!(flags & kTreeShown)) continue;
        Iso world = node.world;
        if (flags & kTreeHasLocation) {
            Iso local;
            memcpy(&local, reinterpret_cast<const void*>(tree + a.treeLocation), sizeof(local));
            if (!sane(local)) continue;
            world = compose(node.world, local);
        }
        const uintptr_t visual = rd(tree + a.treeVisual), shader = rd(tree + a.treeShader);
        if (visual && shader && r.visuals) {
            if (r.n < r.max) {
                Mesh m;
                m.vb = visual;
                m.shader = shader;
                m.level = node.level;
                for (int k = 0; k < 3; k++) {
                    for (int i = 0; i < 3; i++) m.world[i][k] = world.m[3 * k + i];
                    m.world[3][k] = world.t[k];
                }
                r.out[r.n++] = m;
            }
        } else if (visual && shader) {
            takeVisual(r, tree, visual, shader, world, node.mip, node.level);
            r.stage = kStageTree;
        }
        const uintptr_t vtable = rd(tree);
        const uint32_t childCount = rd(vtable + a.treeCountSlot * 4), getChild = rd(vtable + a.treeChildSlot * 4);
        const bool plain = childCount == a.treeChildCount && getChild == a.treeGetChild;
        const bool mip = childCount == a.mipChildCount && getChild == a.mipGetChild;
        if (!plain && !mip) {
            r.counts.otherTree++;
            continue;
        }
        const uint32_t count = rd(tree + a.treeChildren), data = rd(tree + a.treeChildren + 4);
        if (count && data && count <= kMaxChildren) {
            for (uint32_t i = count; i-- > 0 && top < kMaxNodes;) {
                const uintptr_t child = rd(data + 4 * i);
                if (child) stack[top++] = {child, world, node.mip, node.level};
            }
        }
        if (mip && r.allLevels) {
            const uint32_t levels = rd(tree + a.mipLevels), levelData = rd(tree + a.mipLevels + 4);
            for (uint32_t i = 0; levelData && levels <= 16 && i < levels && top < kMaxNodes; i++) {
                const uintptr_t level = rd(levelData + 4 * i);
                if (level) stack[top++] = {level, world, true, static_cast<int>(i)};
            }
        } else if (mip && top < kMaxNodes) {
            const uint32_t levels = rd(tree + a.mipLevels), levelData = rd(tree + a.mipLevels + 4);
            uintptr_t level = levels && levelData ? rd(levelData) : 0;
            if (level && levels <= 16 && !treeLoaded(a, level)) {
                for (uint32_t i = 1; i < levels; i++) {
                    const uintptr_t other = rd(levelData + 4 * i);
                    if (other && treeLoaded(a, other)) {
                        level = other;
                        r.counts.otherLevel++;
                        break;
                    }
                }
            }
            if (level) stack[top++] = {level, world, true, 0};
        }
    }
}

// An item in no zone (the 2006 engine's map blocks, my tests 2026-12-09: their items hold no corpus): its tree
// read with its own places only. Kept when its meshes lie at the block's cell (within two cells, the tree then
// placed in the world by itself); else taken back and counted, so a model's local places never go on the map.
inline void placeByTree(Reader& r, uintptr_t tree) {
    const int before = r.n;
    const unsigned meshesBefore = r.counts.meshes;
    Iso identity = {{1, 0, 0, 0, 1, 0, 0, 0, 1}, {0, 0, 0}};
    r.stage = kStageTree;
    walkTree(r, tree, identity);
    if (r.n == before) return;
    const float reach = 2.0f * r.cellSize;
    bool atCell = true;
    for (int i = before; i < r.n && atCell; i++) {
        const float dx = r.out[i].world[3][0] - r.cellX, dz = r.out[i].world[3][2] - r.cellZ;
        atCell = fabsf(dx) <= reach && fabsf(dz) <= reach;
    }
    if (atCell) {
        r.counts.treePlaced++;
    } else {
        r.counts.treeElsewhere++;
        r.counts.meshes = meshesBefore;
        r.n = before;
    }
}

// A mobil's item, 0: not a mobil (Forever: its item points back at it; the 2006 engine: the item's class).
inline uintptr_t mobilItem(const Layout& a, uintptr_t mobil) {
    const uintptr_t item = mobil ? rd(mobil + a.mobilItem) : 0;
    if (!item) return 0;
    if (a.itemMobil && rd(item + a.itemMobil) != mobil) return 0;
    if (a.itemClass && classId(item, a.classIdSlot) != a.itemClass) return 0;
    return item;
}

// A mobil's meshes: its item's tree under each of the item's static corpora (each a place of it in a zone).
inline void takeMobil(Reader& r, uintptr_t mobil) {
    const Layout& a = r.a;
    r.stage = kStageItem;
    const uintptr_t item = mobilItem(a, mobil);
    if (!item) {
        r.counts.noItem++;
        return;
    }
    const uintptr_t solid = rd(item + a.itemSolid);
    if (solid && a.solidClass && classId(solid, a.classIdSlot) != a.solidClass) {
        r.counts.noTree++;
        return;
    }
    const uintptr_t ownTree = solid ? rd(solid + a.solidTree) : 0;
    uintptr_t tree = ownTree;
    if (solid && a.solidModel && a.solidUseModel && rd(solid + a.solidUseModel)) {
        // UseModel: the model solid's tree is the one drawn (when it is a solid with a tree).
        const uintptr_t model = rd(solid + a.solidModel);
        const uintptr_t modelTree = model && (!a.solidClass || classId(model, a.classIdSlot) == a.solidClass) ? rd(model + a.solidTree) : 0;
        if (modelTree) tree = modelTree, r.counts.modelTrees++;
    }
    // The model's tree read with visuals the game hasn't loaded: the solid's own tree read too, when it has
    // another, and the one with more meshes kept. My Sunrise test 2026-12-09 (a Bay map): 8000 visuals of the
    // model trees stayed without a keeper in four passes over 15 s of the replay, so the game draws other
    // visuals for those blocks (Sunrise lights each block by itself: PreLight shaders, the instance's own
    // copy of the tree); on ESWC the model's tree has them (its blocks all read).
    const auto walkOrOwn = [&](auto&& walk) {
        const int before = r.n;
        const Counts start = r.counts;
        walk(tree);
        if (tree == ownTree || !ownTree || r.counts.notLoaded == start.notLoaded) return;
        const int modelEnd = r.n;
        const Counts model = r.counts;
        r.counts = start;
        walk(ownTree);
        const int own = r.n - modelEnd, fromModel = modelEnd - before;
        if (own > fromModel) {
            memmove(r.out + before, r.out + modelEnd, sizeof(Mesh) * static_cast<size_t>(own));
            r.n = before + own;
            r.counts.meshes = start.meshes + static_cast<unsigned>(own);
            r.counts.ownTreeMeshes += static_cast<unsigned>(own);
        } else {
            const unsigned ownMissed = r.counts.notLoaded - start.notLoaded;
            r.n = modelEnd;
            r.counts = model;
            r.counts.ownNotLoaded += ownMissed;
        }
        r.counts.ownTreeTried++;
    };
    if (!tree) {
        r.counts.noTree++;
        return;
    }
    r.stage = kStageCorpus;
    const uint32_t corpora = rd(item + a.itemCorpora), data = rd(item + a.itemCorpora + 4);
    if (!data || corpora == 0) {
        r.counts.noCorpus++, r.counts.corporaNone++;
        if (a.placeByTree && r.cellKnown) walkOrOwn([&](uintptr_t t) { placeByTree(r, t); });
        return;
    }
    if (corpora > kMaxCorpora) {
        r.counts.noCorpus++, r.counts.corporaMany++;
        return;
    }
    bool placed = false;
    for (uint32_t i = 0; i < corpora; i++) {
        r.stage = kStageCorpus;
        const uintptr_t corpus = rd(data + 4 * i);
        if (!corpus) continue;
        // A static corpus (CHmsCorpus::GetLocation: its place +0x18 unless a CHmsDyna moves it); a moving one isn't a block's.
        if (rd(corpus + a.corpusItem) != item) {
            r.counts.corpusForeign++;
            continue;
        }
        if (a.corpusDyna && rd(corpus + a.corpusDyna)) {
            r.counts.corpusMoving++;
            continue;
        }
        Iso place;
        memcpy(&place, reinterpret_cast<const void*>(corpus + a.corpusLocation), sizeof(place));
        if (!sane(place)) {
            r.counts.corpusPlace++;
            continue;
        }
        placed = true;
        r.stage = kStageTree;
        walkOrOwn([&](uintptr_t t) { walkTree(r, t, place); });
    }
    if (!placed) r.counts.noCorpus++;
}

// The mobils of a block: its own, a clip's, and their children (the gate's checkpoint part).
inline int blockMobils(Reader& r, uintptr_t block, uintptr_t* mobils) {
    const Layout& a = r.a;
    int n = 0;
    const auto addMobil = [&](uintptr_t m) {
        if (!m || n >= kMaxMobils) return false;
        for (int i = 0; i < n; i++) {
            if (mobils[i] == m) return false;
        }
        mobils[n++] = m;
        return true;
    };
    r.stage = kStageBlock;
    addMobil(rd(block + a.blockMobil));
    if (a.blockClipMobils) {
        const uint32_t clips = rd(block + a.blockClipMobils), clipData = rd(block + a.blockClipMobils + 4);
        if (clipData && clips <= 16) {
            for (uint32_t i = 0; i < clips; i++) addMobil(rd(clipData + 4 * i));
        }
    }
    r.stage = kStageLinks;
    for (int i = 0; i < n; i++) { // children found are looked at too (n grows)
        const uint32_t links = rd(mobils[i] + a.mobilLinks), linkData = rd(mobils[i] + a.mobilLinks + 4);
        if (!linkData || links > 64) continue;
        for (uint32_t k = 0; k < links; k++) {
            const uintptr_t link = rd(linkData + 4 * k);
            const uintptr_t object = link ? rd(link + a.linkObject) : 0;
            if (!object) continue;
            // Any scene object (a light, a sound): a mobil only when of its class (2006 engine), its item then checked.
            if (a.mobilClass && classId(object, a.classIdSlot) != a.mobilClass) {
                r.counts.otherLinks++;
                continue;
            }
            if (mobilItem(a, object) && addMobil(object)) r.counts.childMobils++;
        }
    }
    return n;
}

// All meshes of one block into r.out (plain reads: the caller guards them; r.stage says where one failed).
inline void readBlock(Reader& r, uintptr_t block) {
    uintptr_t mobils[kMaxMobils];
    r.cellKnown = false;
    if (r.a.placeByTree && r.a.blockCoord && r.cellSize > 0.0f) {
        const int32_t x = static_cast<int32_t>(rd(block + r.a.blockCoord)), z = static_cast<int32_t>(rd(block + r.a.blockCoord + 8));
        if (x >= 0 && x < 256 && z >= 0 && z < 256) {
            r.cellKnown = true;
            r.cellX = (x + 0.5f) * r.cellSize, r.cellZ = (z + 0.5f) * r.cellSize;
        }
    }
    const int n = blockMobils(r, block, mobils);
    if (n == 0) r.counts.noMobil++;
    for (int i = 0; i < n; i++) takeMobil(r, mobils[i]);
}

} // namespace meshread
} // namespace misc
} // namespace tmshaders
