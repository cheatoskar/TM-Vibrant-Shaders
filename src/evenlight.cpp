#include "evenlight.h"

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cwchar>
#include <map>
#include <set>
#include <unordered_map>

namespace tmshaders {
namespace evenlight {
namespace {

// Spacing of the samples along a block border and their distance from it (m); a texel is about 0.8 m.
constexpr float kStep = 0.5f;
// Smallest jump that counts and how many samples have to show one.
constexpr float kJump = 12.0f;
constexpr int kMinJumps = 8;
// Rings of texels around a floor that filtering reads, too.
constexpr int kGutter = 2;
constexpr float kGrid = 8.0f;

Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 operator*(Vec3 a, float k) { return {a.x * k, a.y * k, a.z * k}; }
Vec2 operator-(Vec2 a, Vec2 b) { return {a.x - b.x, a.y - b.y}; }
float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
float cross(Vec2 a, Vec2 b) { return a.x * b.y - a.y * b.x; }
float length(Vec3 a) { return sqrtf(dot(a, a)); }
float most(Vec3 a) { return std::max(a.x, std::max(a.y, a.z)); }
float least(Vec3 a) { return std::min(a.x, std::min(a.y, a.z)); }
Vec3 atLeast0(Vec3 a) { return {std::max(a.x, 0.0f), std::max(a.y, 0.0f), std::max(a.z, 0.0f)}; }
Vec3 lower(Vec3 a, Vec3 b) { return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)}; }

// Barycentric weights of q in the 2D triangle; false outside.
bool weights(const Vec2 t[3], Vec2 q, float w[3]) {
    const Vec2 a = t[1] - t[0], b = t[2] - t[0], c = q - t[0];
    const float d = cross(a, b);
    if (fabsf(d) < 1e-9f) return false;
    const float u = cross(c, b) / d, v = cross(a, c) / d;
    if (!(u >= -1e-4f && v >= -1e-4f && u + v <= 1.0002f)) return false;
    w[0] = 1.0f - u - v;
    w[1] = u;
    w[2] = v;
    return true;
}

Vec3 mix(const Vec3 p[3], const float w[3]) { return p[0] * w[0] + p[1] * w[1] + p[2] * w[2]; }

bool flat(const Tri& t) {
    const Vec3 a = t.p[1] - t.p[0], b = t.p[2] - t.p[0];
    const Vec3 n = {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
    const float l = length(n);
    // Either winding: the game's meshes are mirrored into Direct3D's axes.
    return l > 1e-5f && fabsf(n.y) > 0.98f * l;
}

// Where q lies on the floor triangle from above (within 5 cm of its height), as atlas coordinates.
bool hit(const Tri& t, Vec3 q, Vec2& uv) {
    const Vec2 top[3] = {{t.p[0].x, t.p[0].z}, {t.p[1].x, t.p[1].z}, {t.p[2].x, t.p[2].z}};
    float w[3];
    if (!weights(top, {q.x, q.z}, w) || fabsf(mix(t.p, w).y - q.y) >= 0.05f) return false;
    uv = {t.uv[0].x * w[0] + t.uv[1].x * w[1] + t.uv[2].x * w[2], t.uv[0].y * w[0] + t.uv[1].y * w[1] + t.uv[2].y * w[2]};
    return true;
}

// One mip level, its BC1 blocks decoded when they are needed.
struct Level {
    int w, h, bw;
    std::vector<uint8_t>& data;
    std::unordered_map<int, std::vector<Vec3>> ready; // block -> its 16 texels
    std::set<int> touched;

    Level(int width, int height, std::vector<uint8_t>& bytes) : w(width), h(height), bw((width + 3) / 4), data(bytes) {}

    Vec3& texel(int x, int y) {
        const int b = y / 4 * bw + x / 4;
        std::vector<Vec3>& px = ready[b];
        if (px.empty()) {
            px.resize(16);
            decodeBc1(&data[static_cast<size_t>(b) * 8], px.data());
        }
        return px[y % 4 * 4 + x % 4];
    }
    Vec3 at(Vec2 uv) {
        const int x = std::min(static_cast<int>(std::max(uv.x * w, 0.0f)), w - 1);
        const int y = std::min(static_cast<int>(std::max(uv.y * h, 0.0f)), h - 1);
        return texel(x, y);
    }
    void set(int x, int y, Vec3 v) {
        auto byte = [](float c) { return std::min(std::max(roundf(c), 0.0f), 255.0f); };
        texel(x, y) = {byte(v.x), byte(v.y), byte(v.z)};
        touched.insert(y / 4 * bw + x / 4);
    }
};

struct Sample { Vec3 at, base; };
using Levels = std::map<uint32_t, std::vector<const Tri*>>; // level of detail -> triangles

// Takes the extra light off the texels with more than one level of detail. `margin`: that of an atlas cell in texels of
// this mip level; what lies beyond it belongs to another block.
void takeOut(Level& l, float margin, const Levels& by, const std::vector<const Tri*>& others, const std::vector<Sample>& samples) {
    float loX = FLT_MAX, loY = FLT_MAX, hiX = -FLT_MAX, hiY = -FLT_MAX;
    for (const auto& level : by) {
        for (const Tri* t : level.second) {
            for (const Vec2& v : t->uv) {
                loX = std::min(loX, v.x * l.w); hiX = std::max(hiX, v.x * l.w);
                loY = std::min(loY, v.y * l.h); hiY = std::max(hiY, v.y * l.h);
            }
        }
    }
    loX -= margin; loY -= margin; hiX += margin; hiY += margin;
    const auto ours = [&](int x, int y) {
        const float cx = x + 0.5f, cy = y + 0.5f;
        return cx >= loX - 1e-3f && cy >= loY - 1e-3f && cx <= hiX + 1e-3f && cy <= hiY + 1e-3f;
    };
    const int x0 = std::max(static_cast<int>(std::max(loX, 0.0f)) - kGutter, 0), y0 = std::max(static_cast<int>(std::max(loY, 0.0f)) - kGutter, 0);
    const int w = std::min(static_cast<int>(std::max(hiX, 0.0f)) + 1 + kGutter, l.w) - x0, h = std::min(static_cast<int>(std::max(hiY, 0.0f)) + 1 + kGutter, l.h) - y0;
    if (w <= 0 || h <= 0) return;
    const auto fill = [&](const Tri& t, auto&& f) {
        Vec2 q[3];
        for (int i = 0; i < 3; i++) q[i] = {t.uv[i].x * l.w - x0, t.uv[i].y * l.h - y0};
        const int fromX = static_cast<int>(std::max(std::min({q[0].x, q[1].x, q[2].x}), 0.0f)), toX = std::min(static_cast<int>(std::max(std::max({q[0].x, q[1].x, q[2].x}), 0.0f)) + 1, w);
        const int fromY = static_cast<int>(std::max(std::min({q[0].y, q[1].y, q[2].y}), 0.0f)), toY = std::min(static_cast<int>(std::max(std::max({q[0].y, q[1].y, q[2].y}), 0.0f)) + 1, h);
        for (int y = fromY; y < toY; y++) {
            for (int x = fromX; x < toX; x++) {
                float b[3];
                if (weights(q, {x + 0.5f, y + 0.5f}, b)) f(y * w + x, mix(t.p, b));
            }
        }
    };
    // 0: nothing here, else the number of levels; `taken`: another surface of the block, not ours.
    const size_t n = static_cast<size_t>(w) * h;
    std::vector<uint8_t> times(n, 0), taken(n, 0);
    std::vector<Vec3> place(n);
    for (const Tri* t : others) fill(*t, [&](int o, Vec3) { taken[o] = 1; });
    for (const auto& level : by) {
        std::vector<uint8_t> seen(n, 0);
        for (const Tri* t : level.second) {
            fill(*t, [&](int o, Vec3 p) {
                if (seen[o]) return;
                seen[o] = 1;
                times[o]++;
                place[o] = p;
            });
        }
    }
    for (int ring = 0; ring < kGutter; ring++) {
        const std::vector<uint8_t> old = times;
        const std::vector<Vec3> from = place;
        for (int o = 0; o < static_cast<int>(n); o++) {
            const int x = o % w, y = o / w;
            if (old[o] || taken[o] || !ours(x0 + x, y0 + y)) continue;
            const int near[4] = {x > 0 ? o - 1 : -1, x + 1 < w ? o + 1 : -1, y > 0 ? o - w : -1, y + 1 < h ? o + w : -1};
            for (int k : near) {
                if (k < 0 || old[k] <= 1) continue;
                times[o] = old[k];
                place[o] = from[k];
                break;
            }
        }
    }
    for (int o = 0; o < static_cast<int>(n); o++) {
        if (times[o] <= 1) continue;
        Vec3 sum;
        float total = 0.0f;
        for (const Sample& s : samples) {
            const Vec3 d = s.at - place[o];
            const float k = 1.0f / (dot(d, d) + 1.0f);
            sum = sum + s.base * k;
            total += k;
        }
        const Vec3 base = sum * (1.0f / total);
        const int x = x0 + o % w, y = y0 + o / w;
        const Vec3 v = l.texel(x, y);
        const Vec3 even = v - atLeast0(v - base) * (1.0f - 1.0f / times[o]);
        if (most(v - even) >= 1.0f) l.set(x, y, even);
    }
}

uint16_t to565(Vec3 c) {
    const auto q = [](float v, float top) { return static_cast<uint16_t>(roundf(std::min(std::max(v, 0.0f), 255.0f) / 255.0f * top)); };
    return static_cast<uint16_t>(q(c.x, 31.0f) << 11 | q(c.y, 63.0f) << 5 | q(c.z, 31.0f));
}

Vec3 from565(uint16_t c) {
    const int r = c >> 11, g = c >> 5 & 63, b = c & 31;
    return {static_cast<float>(r << 3 | r >> 2), static_cast<float>(g << 2 | g >> 4), static_cast<float>(b << 3 | b >> 2)};
}

} // namespace

bool isPlatform(const wchar_t* path) {
    if (!path) return false;
    const wchar_t* file = path;
    for (const wchar_t* c = path; *c && *c != L';'; c++) { // of a list the first: the colour map
        if (*c == L'\\' || *c == L'/') file = c + 1;
    }
    return !_wcsnicmp(file, L"StadiumPlatform", 15);
}

bool isOcclusion(const Atlas& atlas) {
    if (atlas.mips.empty()) return false;
    const std::vector<uint8_t>& d = atlas.mips[0];
    for (size_t i = 0; i + 8 <= d.size(); i += 8) {
        if ((d[i] & 31) > 1 || (d[i + 2] & 31) > 1) return false; // either colour's blue, of 31
    }
    return true;
}

void decodeBc1(const uint8_t in[8], Vec3 px[16]) {
    const uint16_t c0 = static_cast<uint16_t>(in[0] | in[1] << 8), c1 = static_cast<uint16_t>(in[2] | in[3] << 8);
    const uint32_t bits = in[4] | in[5] << 8 | in[6] << 16 | static_cast<uint32_t>(in[7]) << 24;
    const Vec3 a = from565(c0), b = from565(c1);
    const Vec3 four[4] = {a, b, (a * 2.0f + b) * (1.0f / 3.0f), (a + b * 2.0f) * (1.0f / 3.0f)};
    const Vec3 three[4] = {a, b, (a + b) * 0.5f, {}};
    for (int i = 0; i < 16; i++) px[i] = (c0 > c1 ? four : three)[bits >> (2 * i) & 3];
}

// One opaque block: end points on the main axis of the colours, moved once to the least squares fit.
void encodeBc1(const Vec3 px[16], uint8_t out[8]) {
    Vec3 mean;
    for (int i = 0; i < 16; i++) mean = mean + px[i];
    mean = mean * (1.0f / 16.0f);
    Vec3 axis = {0.57735f, 0.57735f, 0.57735f};
    for (int k = 0; k < 8; k++) {
        Vec3 next;
        for (int i = 0; i < 16; i++) next = next + (px[i] - mean) * dot(px[i] - mean, axis);
        const float l = length(next);
        if (l > 1e-6f) axis = next * (1.0f / l);
    }
    float lo = FLT_MAX, hi = -FLT_MAX;
    for (int i = 0; i < 16; i++) {
        const float d = dot(px[i] - mean, axis);
        lo = std::min(lo, d);
        hi = std::max(hi, d);
    }
    struct Packed { uint16_t c0, c1; uint32_t bits; float error; };
    const auto pack = [&](Vec3 a, Vec3 b) {
        Packed r = {to565(a), to565(b), 0, 0.0f};
        if (r.c0 < r.c1) std::swap(r.c0, r.c1);
        const Vec3 p0 = from565(r.c0), p1 = from565(r.c1);
        // Equal end points mean the mode with a transparent black: index 0 only.
        const bool one = r.c0 == r.c1;
        const Vec3 pal[4] = {p0, one ? p0 : p1, one ? p0 : (p0 * 2.0f + p1) * (1.0f / 3.0f), one ? p0 : (p0 + p1 * 2.0f) * (1.0f / 3.0f)};
        for (int i = 0; i < 16; i++) {
            int best = 0;
            float least = FLT_MAX;
            for (int k = 0; k < 4; k++) {
                const Vec3 d = pal[k] - px[i];
                if (dot(d, d) < least) { least = dot(d, d); best = k; }
            }
            r.bits |= static_cast<uint32_t>(best) << (2 * i);
            r.error += least;
        }
        return r;
    };
    Packed best = pack(mean + axis * hi, mean + axis * lo);
    float aa = 0.0f, ab = 0.0f, bb = 0.0f;
    Vec3 ap, bp;
    for (int i = 0; i < 16; i++) {
        static const float kShare[4] = {1.0f, 0.0f, 2.0f / 3.0f, 1.0f / 3.0f};
        const float a = kShare[best.bits >> (2 * i) & 3], b = 1.0f - a;
        aa += a * a; ab += a * b; bb += b * b;
        ap = ap + px[i] * a;
        bp = bp + px[i] * b;
    }
    const float det = aa * bb - ab * ab;
    if (fabsf(det) > 1e-3f) {
        const Packed second = pack((ap * bb - bp * ab) * (1.0f / det), (bp * aa - ap * ab) * (1.0f / det));
        if (second.error < best.error) best = second;
    }
    out[0] = static_cast<uint8_t>(best.c0); out[1] = static_cast<uint8_t>(best.c0 >> 8);
    out[2] = static_cast<uint8_t>(best.c1); out[3] = static_cast<uint8_t>(best.c1 >> 8);
    for (int i = 0; i < 4; i++) out[4 + i] = static_cast<uint8_t>(best.bits >> (8 * i));
}

Result evenOut(const std::vector<Tri>& tris, const std::vector<bool>& platform, Atlas& atlas) {
    Result result;
    const auto bytes = [](int w, int h) { return static_cast<size_t>((w + 3) / 4) * ((h + 3) / 4) * 8; };
    if (atlas.width <= 0 || atlas.height <= 0 || atlas.mips.empty()) return result;
    for (size_t i = 0; i < atlas.mips.size(); i++) {
        if (atlas.mips[i].size() < bytes(std::max(atlas.width >> i, 1), std::max(atlas.height >> i, 1))) return result;
    }
    const auto isPlatformTri = [&](const Tri& t) { return t.material < platform.size() && platform[t.material]; };

    // Floors with more than one level: (block, material) -> flat triangles per level.
    using Floor = std::pair<uint32_t, uint32_t>;
    std::map<Floor, Levels> floors;
    for (const Tri& t : tris) {
        if (isPlatformTri(t) && flat(t)) floors[{t.block, t.material}][t.level].push_back(&t);
    }
    std::set<uint32_t> wanted, ownBlocks;
    for (auto it = floors.begin(); it != floors.end();) {
        if (it->second.size() > 1 && it->second.count(0)) {
            wanted.insert(it->first.second);
            ownBlocks.insert(it->first.first);
            ++it;
        } else {
            it = floors.erase(it);
        }
    }
    if (floors.empty()) return result;
    result.floors = static_cast<int>(floors.size());

    // Floors without levels, by place; and everything of the blocks with such floors.
    std::map<std::pair<int, int>, std::vector<const Tri*>> grid;
    std::map<uint32_t, std::vector<const Tri*>> ofBlock;
    const auto cell = [](float v) { return static_cast<int>(floorf(v / kGrid)); };
    for (const Tri& t : tris) {
        if (ownBlocks.count(t.block)) ofBlock[t.block].push_back(&t);
        if (t.level != 0 || !wanted.count(t.material) || floors.count({t.block, t.material}) || !flat(t)) continue;
        const int x1 = cell(std::max({t.p[0].x, t.p[1].x, t.p[2].x})), z1 = cell(std::max({t.p[0].z, t.p[1].z, t.p[2].z}));
        for (int x = cell(std::min({t.p[0].x, t.p[1].x, t.p[2].x})); x <= x1; x++) {
            for (int z = cell(std::min({t.p[0].z, t.p[1].z, t.p[2].z})); z <= z1; z++) grid[{x, z}].push_back(&t);
        }
    }
    std::vector<Level> levels;
    levels.reserve(atlas.mips.size());
    for (size_t i = 0; i < atlas.mips.size(); i++) levels.emplace_back(std::max(atlas.width >> i, 1), std::max(atlas.height >> i, 1), atlas.mips[i]);

    for (const auto& floor : floors) {
        const uint32_t block = floor.first.first, material = floor.first.second;
        const Levels& by = floor.second;
        const std::vector<const Tri*>& own = by.at(0);
        // The open edges of the finest level: those of one triangle only.
        using End = std::array<int, 3>;
        std::map<std::pair<End, End>, std::array<int, 3>> edges; // -> count, triangle, edge
        for (int n = 0; n < static_cast<int>(own.size()); n++) {
            for (int e = 0; e < 3; e++) {
                const auto end = [](Vec3 p) { return End{static_cast<int>(roundf(p.x * 100.0f)), static_cast<int>(roundf(p.y * 100.0f)), static_cast<int>(roundf(p.z * 100.0f))}; };
                End a = end(own[n]->p[e]), b = end(own[n]->p[(e + 1) % 3]);
                if (b < a) std::swap(a, b);
                auto at = edges.insert({{a, b}, {0, n, e}}).first;
                at->second[0]++;
            }
        }
        std::vector<Sample> samples;
        int jumps = 0, fits = 0, darker = 0;
        for (const auto& edge : edges) {
            if (edge.second[0] != 1) continue;
            const Tri& t = *own[edge.second[1]];
            const int e = edge.second[2];
            const Vec3 a = t.p[e], b = t.p[(e + 1) % 3], c = t.p[(e + 2) % 3];
            const Vec3 along = {b.x - a.x, 0.0f, b.z - a.z};
            const float len = length(along);
            if (len < 0.1f) continue;
            Vec3 out = {along.z / len, 0.0f, -along.x / len};
            if (dot(out, c - a) > 0.0f) out = out * -1.0f;
            const int steps = static_cast<int>(ceilf(len / kStep));
            for (int s = 0; s < steps; s++) {
                const Vec3 p = a + (b - a) * ((s + 0.5f) / steps);
                const Vec3 inside = p - out * kStep, beyond = p + out * kStep;
                Vec2 there, here;
                const auto near = grid.find({cell(beyond.x), cell(beyond.z)});
                if (near == grid.end() || std::none_of(near->second.begin(), near->second.end(), [&](const Tri* o) {
                        return o->block != block && o->material == material && hit(*o, beyond, there);
                    })) continue;
                if (std::none_of(own.begin(), own.end(), [&](const Tri* o) { return hit(*o, inside, here); })) continue;
                // Levels of detail on the texel there.
                float times = 0.0f, w[3];
                for (const auto& level : by) {
                    if (std::any_of(level.second.begin(), level.second.end(), [&](const Tri* o) { return weights(o->uv, here, w); })) times += 1.0f;
                }
                if (times < 2.0f) continue;
                const Vec3 v = levels[0].at(here), next = levels[0].at(there);
                const bool jump = most(v - next) > kJump;
                // v = base + times x light, next = base + light.
                const Vec3 base = (next * times - v) * (1.0f / (times - 1.0f));
                const bool fit = least(base) > -0.1f * most(v);
                jumps += jump;
                darker += most(next - v) > kJump;
                fits += jump && fit;
                if (fit) samples.push_back({p, lower(atLeast0(base), next)});
            }
        }
        // Light added twice is nowhere darker than next to it; a shadow or a lamp at the border goes both ways or is short.
        if (jumps < kMinJumps || jumps * 4 < static_cast<int>(samples.size()) || fits * 5 < jumps * 4 || darker * 10 > jumps) continue;
        std::vector<const Tri*> others;
        for (const Tri* t : ofBlock[block]) {
            if (t->material != material) others.push_back(t);
        }
        for (size_t i = 0; i < levels.size(); i++) takeOut(levels[i], 1.0f / (1 << i), by, others, samples);
        result.evened++;
    }
    for (Level& l : levels) {
        for (int b : l.touched) {
            encodeBc1(l.ready[b].data(), &l.data[static_cast<size_t>(b) * 8]);
            result.blocks++;
        }
    }
    return result;
}

} // namespace evenlight
} // namespace tmshaders
