// EvenBlockLight's rule (src/evenlight.cpp) on small made-up atlases: the same cases as OpenTMF's even_light.rs, and the
// clouds' share of the sun (src/realclouds.h).
#include <cmath>
#include <cstdio>

#include "../src/evenlight.h"
#include "../src/realclouds.h"

using namespace tmshaders;
using namespace tmshaders::evenlight;

namespace {

int g_failed = 0;
#define CHECK(x) do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); g_failed++; } } while (0)

constexpr int kSize = 256, kCell = 64; // texels of the atlas and of a block's cell

struct Block { float x; int levels; };

// Floors of 32 m next to each other, each filling its cell up to the margin.
std::vector<Tri> scene(const std::vector<Block>& blocks, uint32_t material = 0) {
    std::vector<Tri> out;
    const float cell = float(kCell) / kSize, texel = 1.0f / kSize;
    for (size_t n = 0; n < blocks.size(); n++) {
        for (int level = 0; level < blocks[n].levels; level++) {
            const float corner[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
            const int index[2][3] = {{0, 2, 1}, {0, 3, 2}};
            for (const auto& i : index) {
                Tri t;
                for (int k = 0; k < 3; k++) {
                    const float* c = corner[i[k]];
                    t.p[k] = {blocks[n].x + c[0] * 32.0f, 0.0f, c[1] * 32.0f};
                    t.uv[k] = {c[0] * (cell - 2 * texel) + n * cell + texel, c[1] * (cell - 2 * texel) + texel};
                }
                t.block = static_cast<uint32_t>(n + 1);
                t.material = material;
                t.level = static_cast<uint32_t>(level);
                out.push_back(t);
            }
        }
    }
    return out;
}

// Block n: light[n] in the lit half (v > 0.5), 60 in the shade.
Atlas atlasOf(const std::vector<float>& light) {
    Atlas a;
    a.width = a.height = kSize;
    for (int s : {1, 2}) {
        const int size = kSize / s, cell = kCell / s;
        std::vector<uint8_t> mip;
        for (int y = 0; y < size; y += 4) {
            for (int x = 0; x < size; x += 4) {
                Vec3 px[16];
                for (int i = 0; i < 16; i++) {
                    const int tx = x + i % 4, ty = y + i / 4;
                    const size_t n = static_cast<size_t>(tx / cell);
                    const float v = ty < cell && n < light.size() ? (ty >= cell / 2 ? light[n] : 60.0f) : 0.0f;
                    px[i] = {v, v, v * 0.8f};
                }
                uint8_t block[8];
                encodeBc1(px, block);
                mip.insert(mip.end(), block, block + 8);
            }
        }
        a.mips.push_back(mip);
    }
    return a;
}

float texel(const Atlas& a, int mip, int block, float v) {
    const int size = kSize >> mip, cell = kCell >> mip, x = block * cell + cell / 2, y = static_cast<int>(v * cell);
    Vec3 px[16];
    decodeBc1(&a.mips[mip][static_cast<size_t>(y / 4 * (size / 4) + x / 4) * 8], px);
    return px[y % 4 * 4 + x % 4].x;
}

Atlas evened(const std::vector<Tri>& tris, const Atlas& a, Result* r = nullptr, bool platform = true) {
    Atlas out = a;
    const Result got = evenOut(tris, {platform}, out);
    if (r) *r = got;
    return out;
}

bool near(float a, float b, float within) { return fabsf(a - b) < within; }

} // namespace

int main() {
    // A BC1 block comes back as it was (two colours and what lies between them).
    {
        Vec3 px[16], back[16];
        for (int i = 0; i < 16; i++) px[i] = i % 4 < 2 ? Vec3{200, 100, 40} : Vec3{40, 60, 20};
        uint8_t block[8];
        encodeBc1(px, block);
        decodeBc1(block, back);
        for (int i = 0; i < 16; i++) CHECK(near(px[i].x, back[i].x, 6) && near(px[i].y, back[i].y, 6) && near(px[i].z, back[i].z, 6));
    }
    // 60 of the sky, 80 of the sun: once on the left, twice on the right; the third block has no neighbour.
    {
        const std::vector<Tri> s = scene({{0, 1}, {32, 2}, {200, 2}});
        const Atlas game = atlasOf({140, 220, 220});
        Result r;
        const Atlas even = evened(s, game, &r);
        CHECK(r.floors == 2 && r.evened == 1 && r.blocks > 0);
        for (int mip = 0; mip < 2; mip++) {
            CHECK(near(texel(even, mip, 1, 0.8f), 140, 8));
            CHECK(near(texel(even, mip, 1, 0.2f), 60, 8));
            CHECK(texel(even, mip, 0, 0.8f) == texel(game, mip, 0, 0.8f) && texel(even, mip, 2, 0.8f) == texel(game, mip, 2, 0.8f));
            // Only the middle block's cell.
            const int row = (kSize >> mip) / 4, cell = (kCell >> mip) / 4;
            for (int b = 0; b < row * row; b++) {
                if (std::equal(&game.mips[mip][b * 8], &game.mips[mip][b * 8] + 8, &even.mips[mip][b * 8])) continue;
                CHECK(b % row >= cell && b % row < 2 * cell && b / row < cell);
            }
        }
        // The game's meshes may come with the other winding.
        std::vector<Tri> turned = s;
        for (Tri& t : turned) { std::swap(t.p[1], t.p[2]); std::swap(t.uv[1], t.uv[2]); }
        CHECK(evened(turned, game).mips == even.mips);
    }
    // Without a jump nothing changes, nor where the floor is too bright for two times the light, nor with one level each.
    CHECK(evened(scene({{0, 1}, {32, 2}}), atlasOf({140, 144})).mips == atlasOf({140, 144}).mips);
    CHECK(evened(scene({{0, 1}, {32, 2}}), atlasOf({70, 250})).mips == atlasOf({70, 250}).mips);
    CHECK(evened(scene({{0, 1}, {32, 1}}), atlasOf({140, 220})).mips == atlasOf({140, 220}).mips);
    // Brighter than one neighbour and darker than the other: its light is not doubled. Between two darker ones it is.
    CHECK(evened(scene({{0, 1}, {32, 2}, {64, 1}}), atlasOf({140, 220, 250})).mips == atlasOf({140, 220, 250}).mips);
    CHECK(evened(scene({{0, 1}, {32, 2}, {64, 1}}), atlasOf({140, 220, 140})).mips != atlasOf({140, 220, 140}).mips);
    // Light has blue in it, the day's shading (red and green) has none.
    {
        Atlas day = atlasOf({140, 220});
        CHECK(!isOcclusion(day));
        for (auto& mip : day.mips) {
            for (size_t i = 0; i < mip.size(); i += 8) mip[i] &= 0xe0, mip[i + 2] &= 0xe0;
        }
        CHECK(isOcclusion(day));
    }
    // Only platforms; and an atlas that is cut short stays as it is.
    CHECK(evened(scene({{0, 1}, {32, 2}}), atlasOf({140, 220}), nullptr, false).mips == atlasOf({140, 220}).mips);
    CHECK(isPlatform(L"Stadium\\Media\\Material\\StadiumPlatform.Material.Gbx") && isPlatform(L"stadiumplatformborder.Material.Gbx"));
    // As the game names a material: its textures, the colour map first (my A01 test 2026-12-23: the shader's file is shared by many materials).
    CHECK(isPlatform(L"<virtual>C:\\Game\\Stadium\\Media\\Texture\\StadiumPlatformD.Texture.gbx; <virtual>C:\\Game\\Stadium\\Media\\Texture\\StadiumRoadL2.Texture.Gbx"));
    CHECK(!isPlatform(L"<virtual>C:\\Game\\Stadium\\Media\\Texture\\StadiumRoadD.Texture.gbx; <virtual>C:\\Game\\Stadium\\Media\\Texture\\StadiumPlatformS.Texture.gbx"));
    CHECK(!isPlatform(L"<virtual>C:\\Game\\Techno2\\Media\\Shader\\TDiff_Spec_Nrm TLight CSpecSoft PC3.Shader.Gbx?140"));
    CHECK(coordinateSet(0x10000) == 2 && coordinateSet(0x8000) == 1 && coordinateSet(0) == 0 && coordinateSet(0xf8007) == -1);
    CHECK(!isPlatform(L"Stadium\\Media\\Material\\StadiumRoad.Material.Gbx") && !isPlatform(L"StadiumPlatform\\StadiumDirt.Material.Gbx") && !isPlatform(nullptr));
    {
        Atlas cut = atlasOf({140, 220});
        cut.mips[1].resize(100);
        const Atlas before = cut;
        CHECK(evenOut(scene({{0, 1}, {32, 2}}), {true}, cut).blocks == 0 && cut.mips == before.mips);
    }

    // The realistic clouds: when they are drawn, and what they leave of the sun.
    {
        Settings s;
        s.volumetricClouds = 0.5f;
        CHECK(realclouds::wanted(s));
        for (float Settings::*weather : {&Settings::rain, &Settings::snow, &Settings::snowCover, &Settings::lightning}) {
            Settings w = s;
            w.*weather = 0.2f;
            CHECK(!realclouds::wanted(w));
        }
        s.realisticClouds = false; // the plain layer in fair weather
        CHECK(!realclouds::wanted(s) && realclouds::fairWeather(s));
        s.realisticClouds = true;
        s.skyMode = 1;
        CHECK(!realclouds::wanted(s));
        CHECK(realclouds::strength(0.0f) == 0.0f && realclouds::strength(0.2f) > 0.7f && realclouds::strength(0.5f) > 0.98f);
        realclouds::Layer l;
        l.base = 1600.0f;
        l.thickness = 1200.0f;
        const float sun[3] = {0.5f, 0.6f, 0.6245f}, below[3] = {0.0f, -0.2f, 0.98f};
        float least = 1.0f, most = 0.0f, thick = 0.0f, thin = 0.0f;
        for (int i = 0; i < 60; i++) {
            const float cam[3] = {i * 700.0f, 20.0f, i * 300.0f};
            l.coverage = 0.5f;
            const float a = realclouds::sunThrough(l, cam, sun);
            l.coverage = 0.8f;
            const float b = realclouds::sunThrough(l, cam, sun);
            CHECK(a >= 0.0f && a <= 1.0f && b >= 0.0f && b <= a + 1e-3f);
            thin += a;
            thick += b;
            least = std::min(least, a);
            most = std::max(most, a);
        }
        CHECK(thick < thin && least < 0.5f && most > 0.95f); // clouds and gaps
        const float cam[3] = {0, 20, 0}, above[3] = {0, 5000, 0};
        CHECK(realclouds::sunThrough(l, cam, below) == 1.0f && realclouds::sunThrough(l, above, sun) == 1.0f);
    }
    printf(g_failed ? "%d FAILED\n" : "all passed\n", g_failed);
    return g_failed ? 1 : 0;
}
