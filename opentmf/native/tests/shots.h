// Pictures of the menu without a game or a graphics card: ImGui's draw lists drawn in software and written as PNG.
//   tmvs_host_test <data folder> --shots <out folder> <repo folder> [Misc.Splits=1 ...]
// One file per theme, page and scroll position at 1920 x 1080, named like tools/menupreview.cpp's (the mod's own menu),
// so the two can be laid side by side.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

#include "imgui.h"

namespace shots {

struct Image {
    int w = 0, h = 0;
    std::vector<unsigned char> rgba;
};

inline std::map<uint64_t, Image>& textures() {
    static std::map<uint64_t, Image> all;
    return all;
}

inline void sample(const Image& t, float u, float v, float out[4]) {
    const float x = std::clamp(u, 0.0f, 1.0f) * static_cast<float>(t.w) - 0.5f, y = std::clamp(v, 0.0f, 1.0f) * static_cast<float>(t.h) - 0.5f;
    const float fx = std::floor(x), fy = std::floor(y), ax = x - fx, ay = y - fy;
    const int x0 = std::clamp(static_cast<int>(fx), 0, t.w - 1), x1 = std::min(x0 + 1, t.w - 1);
    const int y0 = std::clamp(static_cast<int>(fy), 0, t.h - 1), y1 = std::min(y0 + 1, t.h - 1);
    auto at = [&](int px, int py, int c) { return static_cast<float>(t.rgba[(static_cast<size_t>(py) * static_cast<size_t>(t.w) + static_cast<size_t>(px)) * 4 + static_cast<size_t>(c)]); };
    for (int c = 0; c < 4; c++) {
        const float top = at(x0, y0, c) * (1.0f - ax) + at(x1, y0, c) * ax, bottom = at(x0, y1, c) * (1.0f - ax) + at(x1, y1, c) * ax;
        out[c] = (top * (1.0f - ay) + bottom * ay) / 255.0f;
    }
}

inline void triangle(Image& to, const Image* texture, const ImVec4& clip, const ImDrawVert& a, const ImDrawVert& b, const ImDrawVert& c) {
    const float area = (b.pos.x - a.pos.x) * (c.pos.y - a.pos.y) - (b.pos.y - a.pos.y) * (c.pos.x - a.pos.x);
    if (std::fabs(area) < 1e-6f) return;
    const int x0 = std::max({0, static_cast<int>(clip.x), static_cast<int>(std::floor(std::min({a.pos.x, b.pos.x, c.pos.x})))});
    const int y0 = std::max({0, static_cast<int>(clip.y), static_cast<int>(std::floor(std::min({a.pos.y, b.pos.y, c.pos.y})))});
    const int x1 = std::min({to.w, static_cast<int>(clip.z), static_cast<int>(std::ceil(std::max({a.pos.x, b.pos.x, c.pos.x}))) + 1});
    const int y1 = std::min({to.h, static_cast<int>(clip.w), static_cast<int>(std::ceil(std::max({a.pos.y, b.pos.y, c.pos.y}))) + 1});
    // The top-left rule, so the two halves of a rectangle never cover a pixel twice.
    const float sign = area > 0.0f ? 1.0f : -1.0f;
    auto edge = [&](const ImVec2& p, const ImVec2& q, float x, float y, bool& in) {
        const float e = ((q.x - p.x) * (y - p.y) - (q.y - p.y) * (x - p.x)) * sign;
        const float dx = (q.x - p.x) * sign, dy = (q.y - p.y) * sign;
        if (e < 0.0f || (e == 0.0f && !(dy < 0.0f || (dy == 0.0f && dx > 0.0f)))) in = false;
        return e;
    };
    const ImDrawVert* v[3] = {&a, &b, &c};
    float col[3][4];
    for (int i = 0; i < 3; i++) {
        for (int k = 0; k < 4; k++) col[i][k] = static_cast<float>((v[i]->col >> (k * 8)) & 255u) / 255.0f;
    }
    for (int y = y0; y < y1; y++) {
        for (int x = x0; x < x1; x++) {
            const float px = static_cast<float>(x) + 0.5f, py = static_cast<float>(y) + 0.5f;
            bool in = true;
            const float w0 = edge(b.pos, c.pos, px, py, in), w1 = edge(c.pos, a.pos, px, py, in), w2 = edge(a.pos, b.pos, px, py, in);
            if (!in) continue;
            const float total = w0 + w1 + w2;
            const float w[3] = {w0 / total, w1 / total, w2 / total};
            float s[4], t[4] = {1.0f, 1.0f, 1.0f, 1.0f};
            if (texture) sample(*texture, a.uv.x * w[0] + b.uv.x * w[1] + c.uv.x * w[2], a.uv.y * w[0] + b.uv.y * w[1] + c.uv.y * w[2], t);
            for (int k = 0; k < 4; k++) s[k] = (col[0][k] * w[0] + col[1][k] * w[1] + col[2][k] * w[2]) * t[k];
            unsigned char* d = &to.rgba[(static_cast<size_t>(y) * static_cast<size_t>(to.w) + static_cast<size_t>(x)) * 4];
            for (int k = 0; k < 3; k++) d[k] = static_cast<unsigned char>(std::clamp(s[k] * 255.0f * s[3] + static_cast<float>(d[k]) * (1.0f - s[3]) + 0.5f, 0.0f, 255.0f));
        }
    }
}

inline void draw(Image& to, const ImDrawData* data) {
    for (const ImDrawList* list : data->CmdLists) {
        for (const ImDrawCmd& cmd : list->CmdBuffer) {
            if (cmd.UserCallback) continue;
            const auto it = textures().find(static_cast<uint64_t>(cmd.GetTexID()));
            const Image* texture = it == textures().end() ? nullptr : &it->second;
            for (unsigned int i = 0; i + 2 < cmd.ElemCount; i += 3) {
                const ImDrawVert* v[3];
                for (unsigned int k = 0; k < 3; k++) v[k] = &list->VtxBuffer[static_cast<int>(cmd.VtxOffset + list->IdxBuffer[static_cast<int>(cmd.IdxOffset + i + k)])];
                triangle(to, texture, cmd.ClipRect, *v[0], *v[1], *v[2]);
            }
        }
    }
}

// An uncompressed PNG (zlib's stored blocks).
inline bool writePng(const std::string& path, const Image& image) {
    static uint32_t table[256];
    if (!table[1]) {
        for (uint32_t n = 0; n < 256; n++) {
            uint32_t c = n;
            for (int k = 0; k < 8; k++) c = (c & 1u) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[n] = c;
        }
    }
    std::string raw;
    for (int y = 0; y < image.h; y++) {
        raw += '\0';
        for (int x = 0; x < image.w; x++) raw.append(reinterpret_cast<const char*>(&image.rgba[(static_cast<size_t>(y) * static_cast<size_t>(image.w) + static_cast<size_t>(x)) * 4]), 3);
    }
    auto big = [](uint32_t v) {
        std::string s;
        for (int k = 24; k >= 0; k -= 8) s += static_cast<char>((v >> k) & 255u);
        return s;
    };
    std::string z = "\x78\x01";
    uint32_t a = 1, b = 0;
    for (char ch : raw) {
        a = (a + static_cast<unsigned char>(ch)) % 65521u;
        b = (b + a) % 65521u;
    }
    for (size_t at = 0; at < raw.size(); at += 65535) {
        const size_t n = std::min<size_t>(65535, raw.size() - at);
        z += at + n >= raw.size() ? '\1' : '\0';
        z += static_cast<char>(n & 255u);
        z += static_cast<char>(n >> 8);
        z += static_cast<char>(~n & 255u);
        z += static_cast<char>((~n >> 8) & 255u);
        z.append(raw, at, n);
    }
    z += big((b << 16) | a);
    std::FILE* file = std::fopen(path.c_str(), "wb");
    if (!file) return false;
    auto chunk = [&](const char* type, const std::string& body) {
        const std::string all = type + body;
        uint32_t crc = 0xFFFFFFFFu;
        for (char ch : all) crc = table[(crc ^ static_cast<unsigned char>(ch)) & 255u] ^ (crc >> 8);
        const std::string out = big(static_cast<uint32_t>(body.size())) + all + big(crc ^ 0xFFFFFFFFu);
        std::fwrite(out.data(), 1, out.size(), file);
    };
    std::fwrite("\x89PNG\r\n\x1a\n", 1, 8, file);
    const char kind[5] = {8, 2, 0, 0, 0};
    chunk("IHDR", big(static_cast<uint32_t>(image.w)) + big(static_cast<uint32_t>(image.h)) + std::string(kind, 5));
    chunk("IDAT", z);
    chunk("IEND", "");
    return std::fclose(file) == 0;
}

} // namespace shots
