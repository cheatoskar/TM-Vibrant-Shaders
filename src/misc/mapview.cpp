#include "misc/internal.h"
#include "misc/minimapblocks.h"
#include "engine.h"
#include "log.h"
#include "menu.h"
#include "imgui.h"
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

// The minimap: the map's blocks seen from above, one square per grid cell they take, the track
// lighter the higher it lies, the ground and everything else dimmed; the car as an arrow. Only
// the track's shape: no block is told apart by what it does (a checkpoint, start, finish, booster
// or engine-off block is drawn like any road or platform; their waypoint field is never read).
//
// The blocks (the same as blockorder.cpp reads, Ghidra, TMNF names): CGameCtnChallenge +0x54 is a
// CFastBuffer<CGameCtnBlock*> {count, data}; a block's info (CGameCtnBlockInfo) at +0x24, whose name
// is the CMwId at its +0x24; its coordinate (x, y, z grid units) at +0x48 and its units at +0x28
// (CFastArray of CGameCtnBlockUnit*, each one's offset at +0x28, added to the block's coordinate:
// the cells it takes, turned with it). Stadium's grid: 32 m x 8 m x 32 m, cell (x, z) covering
// world x 32 x .. 32 x + 32 and z likewise (checked once per map against the car on its start,
// see checkCarCell; TMUF's other environments have other cells, so the minimap is Stadium's only
// there). The older games (Nations ESWC, Sunrise, Original): the same from their own block list
// (engine::legacyMapBlocks: CConstructionBlock and its units, the cell size from the map's
// collection, so every environment), the car from the replay's ghost (engine::legacyReplayCarPose).
// The picture is made once per map and when the editor changes the block list, into a texture;
// each frame draws it and the car.
//
// Only in the replay editor (on the older games also a replay watched) and the video export's
// frames (misc::drawIntoVideo), never while you drive: TMX doesn't allow a minimap in the race.
namespace tmshaders {
namespace misc {
namespace mapview {
namespace {

constexpr size_t kChallengeBlocks = 0x54;
constexpr size_t kBlockInfo = 0x24;
constexpr size_t kInfoId = 0x24;
constexpr size_t kBlockCoord = 0x48;
constexpr size_t kBlockUnits = 0x28;
constexpr size_t kUnitOffset = 0x28;
constexpr uint32_t kMaxBlocks = 100000;
constexpr uint32_t kMaxUnits = 128;
constexpr int kMaxGrid = 256;      // cells per side at most (Stadium has 32)
constexpr int kPixelsPerCell = 8;
constexpr float kCellSize = 32.0f; // m (Stadium)
constexpr float kCellHeight = 8.0f; // m (Stadium)
constexpr DWORD kPollMs = 500;

using minimap::Kind;
using minimap::kEmpty;
using minimap::kGround;
using minimap::kTrack;

// What a block is for the picture, from its name (misc/minimapblocks.h): Forever's and Nations ESWC's
// Stadium by Forever's words, Sunrise's and Original's environments ground or track.
Kind kindOf(const std::string& name) {
    return engine::legacy() && !engine::eswc() ? minimap::legacyKindOf(name) : minimap::kindOf(name);
}

struct Picture {
    const void* map = nullptr;
    uint32_t count = 0;
    uintptr_t data = 0;
    float cellSize = kCellSize, cellHeight = kCellHeight; // m (the older games: the map's collection)
    DWORD polled = 0;
    bool read = false;
    int minX = 0, minZ = 0, sizeX = 0, sizeZ = 0;
    int blocks = 0, cells = 0, unreadable = 0;
    // The track's own cells (road, platform and the like), for the zoom: x0, z0, x1, z1 inclusive.
    bool track = false;
    bool sea = false; // Sunrise's Island, Bay or Coast: water around and under the blocks
    int trackX0 = 0, trackZ0 = 0, trackX1 = 0, trackZ1 = 0;
    std::vector<uint32_t> pixels; // ARGB, row r = cell z minZ + r / kPixelsPerCell
    int width = 0, height = 0;
    bool upload = false;
    IDirect3DTexture9* texture = nullptr;
    IDirect3DDevice9* device = nullptr;
    // The start check: the car's cell against the blocks once per map (the log says).
    std::vector<uint8_t> occupied; // sizeX * sizeZ
    bool carChecked = false;
};
Picture g_picture;

bool read32(uintptr_t address, uint32_t& out) {
    __try {
        out = *reinterpret_cast<const uint32_t*>(address);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

struct BlockCells {
    uintptr_t info = 0;
    uint32_t n = 0;
    int cells[kMaxUnits][3];
};

bool readBlock(uintptr_t block, BlockCells& out) {
    __try {
        const BYTE* b = reinterpret_cast<const BYTE*>(block);
        out.info = *reinterpret_cast<const uint32_t*>(b + kBlockInfo);
        const int x = *reinterpret_cast<const int*>(b + kBlockCoord);
        const int y = *reinterpret_cast<const int*>(b + kBlockCoord + 4);
        const int z = *reinterpret_cast<const int*>(b + kBlockCoord + 8);
        const uint32_t count = *reinterpret_cast<const uint32_t*>(b + kBlockUnits);
        const BYTE* const* units = *reinterpret_cast<const BYTE* const* const*>(b + kBlockUnits + 4);
        if (count > kMaxUnits || (count && !units)) return false;
        out.n = count;
        for (uint32_t i = 0; i < count; i++) {
            const BYTE* u = units[i];
            out.cells[i][0] = x + *reinterpret_cast<const int*>(u + kUnitOffset);
            out.cells[i][1] = y + *reinterpret_cast<const int*>(u + kUnitOffset + 4);
            out.cells[i][2] = z + *reinterpret_cast<const int*>(u + kUnitOffset + 8);
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

uint32_t argb(float r, float g, float b, float a) {
    const auto c = [](float v) { return static_cast<uint32_t>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
    return (c(a) << 24) | (c(r) << 16) | (c(g) << 8) | c(b);
}

// Forever's blocks into the same form as the older games' (engine::LegacyMapBlocks).
void readForever(uint32_t count, uintptr_t data, engine::LegacyMapBlocks& out) {
    out = engine::LegacyMapBlocks();
    out.cellSize = kCellSize;
    out.cellHeight = kCellHeight;
    out.count = count;
    out.data = data;
    std::unordered_map<uintptr_t, int> named;
    BlockCells b;
    for (uint32_t i = 0; i < count; i++) {
        uint32_t block = 0;
        if (!read32(data + 4 * i, block) || !block || !readBlock(block, b)) {
            out.unreadable++;
            continue;
        }
        auto it = named.find(b.info);
        if (it == named.end()) {
            out.names.push_back(engine::idText(reinterpret_cast<const BYTE*>(b.info) + kInfoId));
            it = named.emplace(b.info, static_cast<int>(out.names.size()) - 1).first;
        }
        engine::LegacyMapBlocks::Block entry;
        entry.name = it->second;
        entry.firstCell = static_cast<int>(out.cells.size() / 3);
        entry.cellCount = static_cast<int>(b.n);
        for (uint32_t u = 0; u < b.n; u++) out.cells.insert(out.cells.end(), b.cells[u], b.cells[u] + 3);
        out.blocks.push_back(entry);
    }
}

void build(const void* map, const engine::LegacyMapBlocks& read) {
    Picture& p = g_picture;
    const bool legacy = engine::legacy();
    const bool picture = blockmesh::available(); // the picture from above (topview)
    p.map = map;
    p.count = read.count;
    p.data = read.data;
    p.cellSize = read.cellSize > 0.0f ? read.cellSize : kCellSize;
    p.cellHeight = read.cellHeight > 0.0f ? read.cellHeight : kCellHeight;
    p.read = true;
    p.upload = true;
    p.pixels.clear();
    p.width = p.height = 0;
    p.blocks = p.cells = 0;
    p.unreadable = read.unreadable;
    p.track = false;
    p.sea = false;
    p.carChecked = false;
    if (read.blocks.empty()) {
        if (picture) topview::clearRegion();
        return;
    }
    struct Column {
        uint8_t kind = kEmpty;
        int top = INT32_MIN; // the highest track cell (grid y)
    };
    std::vector<Kind> kinds(read.names.size());
    int seaNames = 0;
    for (size_t n = 0; n < read.names.size(); n++) {
        kinds[n] = kindOf(read.names[n]);
        if (legacy && !engine::eswc() && minimap::seaEnvironment(read.names[n])) seaNames++;
    }
    p.sea = seaNames * 2 > static_cast<int>(read.names.size());
    std::unordered_map<int64_t, Column> columns;
    int minX = INT32_MAX, maxX = INT32_MIN, minZ = INT32_MAX, maxZ = INT32_MIN, minY = INT32_MAX, maxY = INT32_MIN;
    for (const engine::LegacyMapBlocks::Block& b : read.blocks) {
        const Kind kind = kinds[b.name];
        p.blocks++;
        for (int u = 0; u < b.cellCount; u++) {
            const int* cell = &read.cells[static_cast<size_t>(b.firstCell + u) * 3];
            const int x = cell[0], y = cell[1], z = cell[2];
            if (x < -1024 || x > 1024 || z < -1024 || z > 1024) continue;
            Column& c = columns[(static_cast<int64_t>(x) << 32) ^ static_cast<uint32_t>(z)];
            if (kind > c.kind) c.kind = kind;
            if (kind == kTrack) {
                c.top = std::max(c.top, y);
                minY = std::min(minY, y);
                maxY = std::max(maxY, y);
                if (!p.track) {
                    p.track = true;
                    p.trackX0 = p.trackX1 = x;
                    p.trackZ0 = p.trackZ1 = z;
                }
                p.trackX0 = std::min(p.trackX0, x);
                p.trackX1 = std::max(p.trackX1, x);
                p.trackZ0 = std::min(p.trackZ0, z);
                p.trackZ1 = std::max(p.trackZ1, z);
            }
            minX = std::min(minX, x);
            maxX = std::max(maxX, x);
            minZ = std::min(minZ, z);
            maxZ = std::max(maxZ, z);
        }
    }
    if (columns.empty() || maxX - minX >= kMaxGrid || maxZ - minZ >= kMaxGrid) {
        TMVS_LOG("misc: minimap: %u blocks, %d read, no picture (%zu cells)", read.count, p.blocks, columns.size());
        if (picture) topview::clearRegion();
        return;
    }
    p.minX = minX;
    p.minZ = minZ;
    p.sizeX = maxX - minX + 1;
    p.sizeZ = maxZ - minZ + 1;
    p.cells = static_cast<int>(columns.size());
    // The picture from above covers the same area (the same map keeps what it has).
    // Up to the highest track cell's top (8 m a grid unit) and some more: the stadium's roofs and
    // lights above it stay out.
    const float top = maxY == INT32_MIN ? 2048.0f : (maxY + 1) * p.cellHeight + 40.0f;
    // The picture's map by its UID: Shoot video loads the same map again (a new map object), and the
    // picture made while the replay played is kept.
    const std::string uid = engine::currentMapUid();
    const uint64_t identity = uid.empty() ? static_cast<uint64_t>(reinterpret_cast<uintptr_t>(map)) : std::hash<std::string>()(uid) | 1ull << 63;
    if (picture)
        topview::setRegion(identity, minX * p.cellSize, minZ * p.cellSize, (maxX + 1) * p.cellSize, (maxZ + 1) * p.cellSize, top, p.sizeX, p.sizeZ);
    p.width = p.sizeX * kPixelsPerCell;
    p.height = p.sizeZ * kPixelsPerCell;
    p.pixels.assign(static_cast<size_t>(p.width) * p.height, 0);
    p.occupied.assign(static_cast<size_t>(p.sizeX) * p.sizeZ, 0);
    const auto at = [&](int x, int z) -> const Column* {
        auto it = columns.find((static_cast<int64_t>(x) << 32) ^ static_cast<uint32_t>(z));
        return it == columns.end() ? nullptr : &it->second;
    };
    const float span = maxY > minY ? static_cast<float>(maxY - minY) : 1.0f;
    // By the sea: the height most cells' track ends at, the sea's level with nothing built on it.
    int seaLevel = INT32_MIN, seaCells = 0;
    if (p.sea) {
        std::unordered_map<int, int> tops;
        int most = 0;
        for (const auto& entry : columns) {
            if (entry.second.kind != kTrack) continue;
            const int n = ++tops[entry.second.top];
            if (n > most || (n == most && entry.second.top < seaLevel)) most = n, seaLevel = entry.second.top;
        }
    }
    for (const auto& entry : columns) {
        const int x = static_cast<int>(entry.first >> 32), z = static_cast<int>(static_cast<int32_t>(entry.first & 0xffffffff));
        const Column& c = entry.second;
        const int cx = x - minX, cz = z - minZ;
        p.occupied[static_cast<size_t>(cz) * p.sizeX + cx] = 1;
        uint32_t fill = 0, edge = 0;
        if (c.kind == kTrack && p.sea && c.top == seaLevel && maxY > minY) {
            // By the sea, a cell with nothing above the sea's level (my Bay test 2026-12-09: these showed grey
            // where the Real look had no mesh yet). The Real look draws roads and docks there over it.
            fill = edge = argb(minimap::kWaterColour[0], minimap::kWaterColour[1], minimap::kWaterColour[2], 1.0f);
            seaCells++;
        } else if (c.kind == kTrack) {
            const float h = static_cast<float>(c.top - minY) / span;
            const float v = 0.52f + 0.45f * h;
            fill = argb(v, v, v * 1.02f, 1.0f);
            edge = argb(v * 0.45f, v * 0.45f, v * 0.5f, 1.0f);
        } else if (c.kind == kGround) {
            fill = edge = argb(0.25f, 0.33f, 0.24f, 0.55f);
        } else {
            fill = edge = argb(0.35f, 0.35f, 0.38f, 0.45f);
        }
        // Track cells get a dark rim where the next cell isn't track: the road's outline.
        const Column* n[4] = {at(x - 1, z), at(x + 1, z), at(x, z - 1), at(x, z + 1)};
        bool open[4];
        for (int k = 0; k < 4; k++) open[k] = c.kind == kTrack && fill != edge && (!n[k] || n[k]->kind != kTrack);
        for (int py = 0; py < kPixelsPerCell; py++) {
            for (int px = 0; px < kPixelsPerCell; px++) {
                const bool rim = (open[0] && px == 0) || (open[1] && px == kPixelsPerCell - 1) || (open[2] && py == 0) ||
                                 (open[3] && py == kPixelsPerCell - 1);
                p.pixels[static_cast<size_t>(cz * kPixelsPerCell + py) * p.width + cx * kPixelsPerCell + px] = rim ? edge : fill;
            }
        }
    }
    TMVS_LOG("misc: minimap: %u blocks (%d unreadable), %d cells over %d x %d, track heights %d..%d", read.count, p.unreadable, p.cells,
             p.sizeX, p.sizeZ, minY == INT32_MAX ? 0 : minY, maxY == INT32_MIN ? 0 : maxY);
    if (legacy) {
        // What the older games' reading found: the cell size, blocks with only their own cell, and the first
        // block names with what they count as (for my test: is the road light, the ground dim).
        int kindCount[4] = {};
        for (const engine::LegacyMapBlocks::Block& b : read.blocks) kindCount[kinds[b.name]]++;
        std::string sample;
        for (size_t n = 0; n < read.names.size() && n < 6; n++) {
            static const char* const kKinds[] = {"empty", "other", "ground", "track"};
            sample += (n ? ", " : "") + read.names[n] + " " + kKinds[kinds[n]];
        }
        TMVS_LOG("misc: minimap (%s): cells %.0f x %.0f m, %d blocks without units (their own cell only); %d track, %d ground, %d other "
                 "blocks; %zu block kinds, the first: %s",
                 engine::legacyName(), p.cellSize, p.cellHeight, read.originOnly, kindCount[kTrack], kindCount[kGround], kindCount[minimap::kOther],
                 read.names.size(), sample.c_str());
        if (p.sea)
            TMVS_LOG("misc: minimap: by the sea (%s): water around the blocks; %d of %d cells end at height %d (the sea's level, the most "
                     "cells' top) and show as water where the Real look draws nothing",
                     read.names.empty() ? "?" : read.names[0].c_str(), seaCells, p.cells, seaLevel == INT32_MIN ? 0 : seaLevel);
    }
}

// A new map, or the editor added or removed blocks (the list's count or storage changed).
void poll() {
    Picture& p = g_picture;
    const void* map = engine::currentMap();
    const DWORD now = GetTickCount();
    if (map == p.map && p.read && now - p.polled < kPollMs) return;
    p.polled = now;
    const bool legacy = engine::legacy();
    uint32_t count = 0, data32 = 0;
    uintptr_t data = 0;
    bool listed = false;
    if (legacy) {
        listed = map && engine::legacyMapBlockList(count, data);
    } else {
        listed = map && read32(reinterpret_cast<uintptr_t>(map) + kChallengeBlocks, count) && read32(reinterpret_cast<uintptr_t>(map) + kChallengeBlocks + 4, data32);
        data = data32;
    }
    if (!listed) {
        if (p.map != map || !p.read) build(map, engine::LegacyMapBlocks());
        return;
    }
    if (map == p.map && p.read && count == p.count && data == p.data) return;
    // Blocks removed in the editor: the picture from above starts over (what is still there comes
    // back as the game draws it).
    if (blockmesh::available() && map == p.map && p.read && count < p.count) topview::clearRegion();
    engine::LegacyMapBlocks read;
    if (legacy) {
        if (!engine::legacyMapBlocks(read)) read = engine::LegacyMapBlocks();
        read.count = count;
        read.data = data;
    } else if (data && count > 0 && count <= kMaxBlocks) {
        readForever(count, data, read);
    } else {
        read.count = count;
        read.data = data;
    }
    build(map, read);
}

void upload(IDirect3DDevice9* device) {
    Picture& p = g_picture;
    if (!p.upload && p.device == device) return;
    p.upload = false;
    if (p.texture) p.texture->Release();
    p.texture = nullptr;
    p.device = device;
    if (!device || p.pixels.empty()) return;
    // Managed: lives through a device reset.
    if (FAILED(device->CreateTexture(p.width, p.height, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &p.texture, nullptr)) || !p.texture) {
        p.texture = nullptr;
        return;
    }
    D3DLOCKED_RECT locked{};
    if (FAILED(p.texture->LockRect(0, &locked, nullptr, 0))) {
        p.texture->Release();
        p.texture = nullptr;
        return;
    }
    for (int y = 0; y < p.height; y++) memcpy(static_cast<BYTE*>(locked.pBits) + y * locked.Pitch, &p.pixels[static_cast<size_t>(y) * p.width], p.width * 4);
    p.texture->UnlockRect(0);
}

// The picture from above is drawn smaller than it is: mipmaps (ImGui's DirectX 9 drawing leaves the
// mip filter as it finds it).
IDirect3DDevice9* g_device = nullptr;
void mipFilterOn(const ImDrawList*, const ImDrawCmd*) {
    if (g_device) g_device->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_LINEAR);
}
void mipFilterOff(const ImDrawList*, const ImDrawCmd*) {
    if (g_device) g_device->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
}

// The auto zoom: how many metres the view spans, eased. About 150 m standing still, 600 m at
// 500 km/h, divided by the Zoom slider. The speed is smoothed and small changes (under 10 km/h)
// leave the target alone, so the view doesn't pump. An unknown speed (kmh < 0) changes nothing:
// the span keeps easing towards the last target, never towards a standstill it didn't see.
struct AutoZoom {
    float speed = 0.0f;  // smoothed, km/h
    float target = 0.0f; // km/h the span is aimed at
    float span = 0.0f;   // m across
    float update(float kmh, float zoom, float dt) {
        if (kmh >= 0.0f) {
            const float ease = 1.0f - expf(-dt / 0.6f);
            speed += (kmh - speed) * ease;
            if (fabsf(speed - target) > 10.0f) target = speed;
        }
        const float goal = (150.0f + 450.0f * std::clamp(target / 500.0f, 0.0f, 1.0f)) / std::max(zoom, 0.1f);
        span = span <= 0.0f ? goal : span + (goal - span) * (1.0f - expf(-dt / 1.2f));
        return span;
    }
};
AutoZoom g_zoom;

// The car's speed from its motion between the video's frames (a replay has no race to ask): km/h,
// -1 unknown (the first frame, a jump of the camera's car).
struct Motion {
    bool known = false;
    float x = 0.0f, z = 0.0f;
    float kmh(const engine::CarPose& pose, float dt) {
        const float dx = pose.position[0] - x, dz = pose.position[2] - z;
        const bool was = known;
        known = true;
        x = pose.position[0];
        z = pose.position[2];
        const float metres = sqrtf(dx * dx + dz * dz);
        if (!was || dt <= 0.0f || metres > 200.0f * dt) return -1.0f; // over 720 km/h: another car or a cut
        return metres / dt * 3.6f;
    }
};
Motion g_motion;

// The last view of the auto zoom (centre, span, heading), kept while the car is briefly unknown;
// only a new map starts over.
struct View {
    const void* map = nullptr;
    bool valid = false;
    float cx = 0.0f, cz = 0.0f, span = 0.0f, fx = 0.0f, fz = 1.0f;
};
View g_view;

// What the window shows: glides over about a second (ease in and out, position, zoom and heading)
// whenever what the view follows changes: the whole track <-> the car, the held view (finish,
// countdown) -> the car of the next run. A new map snaps.
enum Source { kWholeTrack = 0, kFollowCar = 1, kHeldView = 2 };
struct Glide {
    bool shown = false;
    int source = -1;
    float t = 1.0f; // 0..1 through the glide
    float from[4] = {}, now[4] = {}; // centre x, centre z, span, heading (rad)
};
Glide g_glide;
constexpr float kGlideSeconds = 1.0f;
// The last drawing, for the log (describe).
struct Shown {
    bool car = false, squares = false, picture = false;
    int source = -1;
    float cx = 0.0f, cz = 0.0f, span = 0.0f, carX = 0.0f, carZ = 0.0f;
};
Shown g_shown;

// Once per map: is the car's cell (at the start) one of the block cells? If not, the grid's scale
// or origin here is wrong (the log tells; my reading is 32 m cells from world 0, on the older games
// the collection's cell size from world 0).
void checkCarCell(const engine::CarPose& pose) {
    Picture& p = g_picture;
    // The race's car at its start; on the older games the replay's car (no race there while it shows).
    if (p.carChecked || pose.source != (engine::legacy() ? 2 : 1) || p.occupied.empty()) return;
    p.carChecked = true;
    const int cx = static_cast<int>(floorf(pose.position[0] / p.cellSize)) - p.minX;
    const int cz = static_cast<int>(floorf(pose.position[2] / p.cellSize)) - p.minZ;
    const bool inside = cx >= 0 && cz >= 0 && cx < p.sizeX && cz < p.sizeZ;
    TMVS_LOG("misc: minimap: the car at %.1f %.1f %.1f is in cell %d, %d of the map: %s", pose.position[0], pose.position[1], pose.position[2],
             cx + p.minX, cz + p.minZ,
             !inside ? "outside the blocks' cells (the grid is not what I read)"
                     : (p.occupied[static_cast<size_t>(cz) * p.sizeX + cx] ? "a block's cell, as expected" : "an empty cell (check the grid)"));
}

} // namespace

bool wanted() {
    // Forever: Stadium maps (TMUF's other environments have other cells). The older games: every
    // environment (the cell size is the map's own). On screen only in a replay (misc.cpp).
    return settings().minimap && engine::currentMap() != nullptr && (engine::legacy() || engine::stadium());
}

double g_drawMs = 0.0; // the last on-screen or video drawing's CPU time, for the cost lines

std::string describe() {
    char text[256];
    static const char* const kSources[] = {"the whole track", "following the car", "the last view"};
    snprintf(text, sizeof(text), "car %s (%.0f, %.0f), view %s at (%.0f, %.0f) %.0f m across, squares %s, Real look picture %s (%d meshes)",
             g_shown.car ? "known" : "unknown", g_shown.carX, g_shown.carZ, g_shown.source >= 0 && g_shown.source < 3 ? kSources[g_shown.source] : "none",
             g_shown.cx, g_shown.cz, g_shown.span, g_shown.squares ? "drawn" : "not drawn", g_shown.picture ? "drawn" : "not drawn", topview::meshes());
    return text;
}

void prepare(IDirect3DDevice9* device) {
    poll();
    // Real look where the game's meshes are read (Forever, the older games: engine::meshLayout); else the squares.
    if (settings().mapTextured && blockmesh::available()) {
        // The blocks' meshes read at once (a share a frame), then what is queued drawn.
        const Picture& p = g_picture;
        if (p.read && p.cells > 0) blockmesh::read(device, p.count, p.data, p.cellSize);
        topview::render(device);
    }
    topview::noteFrame(g_drawMs);
    g_drawMs = 0.0;
}

void drawPageInfo() {
    if (!engine::currentMap()) {
        ImGui::TextDisabled("Open a map.");
        return;
    }
    if (!engine::legacy() && !engine::stadium()) {
        ImGui::TextDisabled("Stadium maps only.");
        return;
    }
    const Picture& p = g_picture;
    if (p.read && p.cells > 0) ImGui::TextDisabled("%d blocks, %d x %d cells", p.blocks, p.sizeX, p.sizeZ);
    if (p.read && p.cells > 0 && settings().mapTextured && blockmesh::available()) ImGui::TextDisabled("Real look: %d meshes drawn", topview::meshes());
}

double milliseconds() {
    LARGE_INTEGER t, f;
    QueryPerformanceCounter(&t);
    QueryPerformanceFrequency(&f);
    return static_cast<double>(t.QuadPart) * 1000.0 / static_cast<double>(f.QuadPart);
}

void drawWindow(const Frame& frame, ImVec2 areaMin, ImVec2 areaMax, bool screen);

void draw(const Frame& frame, ImVec2 areaMin, ImVec2 areaMax, bool screen) {
    // Its CPU time goes into the log's cost lines (prepare, topview::noteFrame).
    const double t0 = milliseconds();
    drawWindow(frame, areaMin, areaMax, screen);
    g_drawMs += milliseconds() - t0;
}

void drawWindow(const Frame& frame, ImVec2 areaMin, ImVec2 areaMax, bool screen) {
    // The picture from above is drawn into at Present (prepare), while a replay plays.
    poll();
    upload(frame.device);
    g_device = frame.device;
    Picture& p = g_picture;
    Settings& s = settings();
    // At the top right of the area (the replay editor's 3D view, the part of the frame the video shows). On
    // screen, dragged away with the menu open: where it was put (MinimapX, MinimapY), until Top right is ticked
    // again; a drag of its corner sets its size. The video's always at the top right, the size from the settings.
    const float side = s.mapSize * screenScale();
    const float margin = 16.0f * screenScale();
    ImVec2 pos(areaMax.x - side - margin, areaMin.y + margin);
    static WindowPlace s_place;
    if (screen) {
        if (!s.mapAttached) {
            if (s.mapX < 0.0f) { // just unticked on the page: it stays where it is
                s.mapX = pos.x;
                s.mapY = pos.y;
            }
            pos = ImVec2(s.mapX, s.mapY);
        }
        s_place.before(frame, pos, ImVec2(side, side));
    } else {
        ImGui::SetNextWindowPos(pos, ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2(side, side), ImGuiCond_Always);
    }
    const OverlayLook look = overlayLook();
    const PanelStyle panelStyle;
    ImGui::SetNextWindowBgAlpha((look.themed() ? look.bgAlpha * 0.8f : 0.45f) * s.mapOpacity);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(side * 0.015f, side * 0.015f));
    ImGui::Begin("Minimap##misc", nullptr, windowFlags(screen ? frame : Frame(), true));
    ImGui::PopStyleVar();
    ImVec2 placed, size;
    if (screen && s_place.after(frame, placed, size)) {
        // Moved with its size kept: dragged away (it detaches). A changed size: resized (square, kept in place
        // when attached).
        const bool resized = fabsf(size.x - side) > 0.5f || fabsf(size.y - side) > 0.5f;
        if (resized) s.mapSize = std::clamp(std::max(size.x, size.y) / std::max(screenScale(), 0.01f), 120.0f, 800.0f);
        else s.mapAttached = false;
        if (!s.mapAttached) {
            s.mapX = placed.x;
            s.mapY = placed.y;
        }
        settingsChanged();
    }
    windowChrome(frame, "Minimap", true);
    const ImVec2 lo = ImGui::GetCursorScreenPos(), wp = ImGui::GetWindowPos();
    const ImVec2 hi = ImGui::GetWindowContentRegionMax();
    const ImVec2 a(lo.x, lo.y), b(wp.x + hi.x, wp.y + hi.y);
    const ImVec2 centre((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
    const float view = std::min(b.x - a.x, b.y - a.y);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    engine::CarPose pose;
    // The older games: the replay's car (their carPose is the race's car only, and there is no race then).
    const bool car = engine::legacy() ? engine::legacyReplayCarPose(pose) : engine::carPose(pose);
    if (car) checkCarCell(pose);
    g_shown = Shown();
    g_shown.car = car;
    g_shown.carX = pose.position[0];
    g_shown.carZ = pose.position[2];
    if (p.texture && p.sizeX > 0) {
        // World (x, z) to the window: x to the right, z up (seen from above in the engine's
        // left-handed space); with "turn with the car", the car's heading up.
        const float worldX0 = p.minX * p.cellSize, worldZ0 = p.minZ * p.cellSize;
        const float worldX1 = worldX0 + p.sizeX * p.cellSize, worldZ1 = worldZ0 + p.sizeZ * p.cellSize;
        // The track's box (its road, platform and the like, not the whole grid): the whole-track view
        // frames it with 15 % room, and the auto zoom never shows more than that.
        const float trackX0 = p.track ? p.trackX0 * p.cellSize : worldX0, trackX1 = p.track ? (p.trackX1 + 1) * p.cellSize : worldX1;
        const float trackZ0 = p.track ? p.trackZ0 * p.cellSize : worldZ0, trackZ1 = p.track ? (p.trackZ1 + 1) * p.cellSize : worldZ1;
        const float whole = std::max(trackX1 - trackX0, trackZ1 - trackZ0) * 1.15f;
        // Auto zoom: around the car, the span from its speed, at most the whole track. A track that
        // fits in about 1.3 times the standing-still view is shown whole instead: centred and north up,
        // or with Rotate with car around the car, turning with it, at the whole track's span (my
        // export test: a small track never turned). Off (or no car): the whole track.
        const float standing = 150.0f / std::max(s.mapZoom, 0.1f);
        const bool smallTrack = whole <= standing * 1.3f;
        const bool autoZoom = s.mapAutoZoom && (!smallTrack || s.mapRotate);
        if (g_view.map != p.map) {
            g_view = View();
            g_view.map = p.map;
            g_zoom = AutoZoom();
            g_glide = Glide();
            g_motion = Motion();
        }
        const float dt = std::min(ImGui::GetIO().DeltaTime, 0.1f);
        float speed = -1.0f; // km/h, unknown: the zoom holds
        if (car) speed = g_motion.kmh(pose, dt);
        else g_motion = Motion();
        // The whole track (Auto zoom off, a small track, or nothing known yet).
        float cx = (trackX0 + trackX1) * 0.5f, cz = (trackZ0 + trackZ1) * 0.5f, span = whole, fx = 0.0f, fz = 1.0f;
        int source = kWholeTrack;
        // A replay's car is followed all the way (the race behind a replay counts as finished, which
        // once froze the view at the finish: the editor showed the whole track, north up).
        if (autoZoom && car) {
            source = kFollowCar;
            span = std::min(g_zoom.update(speed, s.mapZoom, dt), whole);
            if (smallTrack) span = whole;
            cx = pose.position[0];
            cz = pose.position[2];
            if (s.mapRotate) {
                const float l = sqrtf(pose.forward[0] * pose.forward[0] + pose.forward[2] * pose.forward[2]);
                if (l > 1e-3f) {
                    fx = pose.forward[0] / l;
                    fz = pose.forward[2] / l;
                }
                // Turning with the car: the view's centre a sixth of the span ahead, so the car sits a
                // third from the bottom, looking ahead.
                cx += fx * span / 6.0f;
                cz += fz * span / 6.0f;
            }
            g_view.valid = true;
            g_view.cx = cx;
            g_view.cz = cz;
            g_view.span = span;
            g_view.fx = fx;
            g_view.fz = fz;
        } else if (autoZoom && g_view.valid) {
            // The car briefly unknown (the clip paused, a cut): the last view.
            source = kHeldView;
            cx = g_view.cx;
            cz = g_view.cz;
            span = g_view.span;
            fx = g_view.fx;
            fz = g_view.fz;
        }
        // The glide from what was shown to this target (which may move meanwhile: the car).
        {
            const float target[4] = {cx, cz, span, atan2f(fx, fz)};
            if (!g_glide.shown) {
                memcpy(g_glide.now, target, sizeof(target));
                g_glide.shown = true;
                g_glide.t = 1.0f;
            } else if (source != g_glide.source) {
                memcpy(g_glide.from, g_glide.now, sizeof(g_glide.from));
                g_glide.t = 0.0f;
            }
            g_glide.source = source;
            g_glide.t = std::min(1.0f, g_glide.t + dt / kGlideSeconds);
            const float e = g_glide.t * g_glide.t * (3.0f - 2.0f * g_glide.t); // ease in and out
            if (g_glide.t >= 1.0f) {
                memcpy(g_glide.now, target, sizeof(target));
            } else {
                for (int i = 0; i < 3; i++) g_glide.now[i] = g_glide.from[i] + (target[i] - g_glide.from[i]) * e;
                float turn = target[3] - g_glide.from[3];
                while (turn > 3.14159265f) turn -= 6.2831853f;
                while (turn < -3.14159265f) turn += 6.2831853f;
                g_glide.now[3] = g_glide.from[3] + turn * e;
            }
            cx = g_glide.now[0];
            cz = g_glide.now[1];
            span = g_glide.now[2];
            fx = sinf(g_glide.now[3]);
            fz = cosf(g_glide.now[3]);
        }
        g_shown.source = source;
        g_shown.cx = cx;
        g_shown.cz = cz;
        g_shown.span = span;
        const float k = view / span;
        // Across the heading: forward turned a quarter clockwise as seen from above (x right, z up).
        const float rx = fz, rz = -fx;
        const auto toScreen = [&](float x, float z) {
            const float dx = x - cx, dz = z - cz;
            return ImVec2(centre.x + (dx * rx + dz * rz) * k, centre.y - (dx * fx + dz * fz) * k);
        };
        draw->PushClipRect(a, b, true);
        const ImU32 tint = IM_COL32(255, 255, 255, static_cast<int>(255.0f * s.mapOpacity));
        // By the sea: water under the squares and beyond the map's blocks, not the window's grey.
        if (p.sea) {
            const auto c = [](float v) { return static_cast<int>(v * 255.0f + 0.5f); };
            draw->AddRectFilled(a, b, IM_COL32(c(minimap::kWaterColour[0]), c(minimap::kWaterColour[1]), c(minimap::kWaterColour[2]), static_cast<int>(255.0f * s.mapOpacity)));
        }
        draw->AddImageQuad(reinterpret_cast<ImTextureID>(p.texture), toScreen(worldX0, worldZ0), toScreen(worldX1, worldZ0),
                           toScreen(worldX1, worldZ1), toScreen(worldX0, worldZ1), ImVec2(0, 0), ImVec2(1, 0), ImVec2(1, 1), ImVec2(0, 1), tint);
        // Real look: the blocks the game drew, from above, over the squares (blocks not seen yet stay squares).
        IDirect3DTexture9* picture = s.mapTextured && blockmesh::available() ? topview::picture() : nullptr;
        g_shown.squares = true;
        g_shown.picture = picture != nullptr;
        if (picture) {
            draw->AddCallback(mipFilterOn, nullptr);
            draw->AddImageQuad(reinterpret_cast<ImTextureID>(picture), toScreen(worldX0, worldZ0), toScreen(worldX1, worldZ0), toScreen(worldX1, worldZ1),
                               toScreen(worldX0, worldZ1), ImVec2(0, 0), ImVec2(1, 0), ImVec2(1, 1), ImVec2(0, 1), tint);
            draw->AddCallback(mipFilterOff, nullptr);
        }
        if (car) {
            const ImVec2 at = toScreen(pose.position[0], pose.position[2]);
            const ImVec2 ahead = toScreen(pose.position[0] + pose.forward[0], pose.position[2] + pose.forward[2]);
            float dx = ahead.x - at.x, dy = ahead.y - at.y;
            const float l = sqrtf(dx * dx + dy * dy);
            dx = l > 1e-4f ? dx / l : 0.0f;
            dy = l > 1e-4f ? dy / l : -1.0f;
            const float r = side * 0.027f; // the car arrow: in proportion to the minimap
            const ImVec2 tip(at.x + dx * r * 1.4f, at.y + dy * r * 1.4f);
            const ImVec2 left(at.x - dx * r * 0.8f + dy * r * 0.8f, at.y - dy * r * 0.8f - dx * r * 0.8f);
            const ImVec2 right(at.x - dx * r * 0.8f - dy * r * 0.8f, at.y - dy * r * 0.8f + dx * r * 0.8f);
            draw->AddTriangleFilled(tip, left, right, IM_COL32(255, 170, 60, 255));
            draw->AddTriangle(tip, left, right, IM_COL32(20, 20, 20, 220), std::max(1.0f, side * 0.006f));
        }
        draw->PopClipRect();
    } else {
        ImGui::TextDisabled(p.read ? "No blocks" : "Loading...");
    }
    ImGui::End();
}

#ifdef TMVS_OVERLAY_PREVIEW
// The development preview's map (tools/menupreview.cpp --overlay): a loop of road on grass, 20 x 20 cells, as if read.
void previewPicture() {
    Picture& p = g_picture;
    p.polled = GetTickCount();
    if (p.read) return;
    p.map = engine::currentMap();
    p.read = true;
    p.cellSize = kCellSize;
    p.minX = p.minZ = 0;
    p.sizeX = p.sizeZ = 20;
    p.cells = 220;
    p.track = true;
    p.trackX0 = 3, p.trackZ0 = 3, p.trackX1 = 16, p.trackZ1 = 15;
    p.width = p.height = 20 * kPixelsPerCell;
    p.pixels.assign(static_cast<size_t>(p.width) * p.height, 0xFF35503Au);
    auto cell = [&](int x, int z, uint32_t colour) {
        for (int y = 0; y < kPixelsPerCell; y++)
            for (int w = 0; w < kPixelsPerCell; w++) p.pixels[static_cast<size_t>(z * kPixelsPerCell + y) * p.width + x * kPixelsPerCell + w] = colour;
    };
    for (int x = 3; x <= 16; x++) cell(x, 3, 0xFFB4B8BEu), cell(x, 15, 0xFFB4B8BEu);
    for (int z = 3; z <= 15; z++) cell(3, z, 0xFFB4B8BEu), cell(16, z, 0xFFB4B8BEu);
    for (int i = 0; i < 8; i++) cell(8 + i / 2, 3 + i + 1, 0xFFB4B8BEu);
    cell(3, 3, 0xFFE0A030u);
    p.upload = true;
}
#endif

} // namespace mapview
} // namespace misc
} // namespace tmshaders
