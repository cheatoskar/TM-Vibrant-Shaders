#include "thumbs.h"

#include <cstdio>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#if defined(_MSC_VER)
#pragma warning(push, 0)
#endif
#include "stb_image.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBI_WRITE_NO_STDIO
#include "stb_image_write.h"
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

#if defined(_WIN32)
#include <filesystem>
#endif

namespace thumbs {

namespace {

bool readAll(const std::string& path, std::vector<unsigned char>& out) {
#if defined(_WIN32)
    FILE* f = _wfopen(std::filesystem::u8path(path).c_str(), L"rb");
#else
    FILE* f = std::fopen(path.c_str(), "rb");
#endif
    if (!f) return false;
    std::fseek(f, 0, SEEK_END);
    const long n = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    bool ok = n > 0 && n < 32L * 1024 * 1024;
    if (ok) {
        out.resize(static_cast<size_t>(n));
        ok = std::fread(out.data(), 1, out.size(), f) == out.size();
    }
    std::fclose(f);
    return ok;
}

} // namespace

bool writeThumbnail(const std::string& path, const unsigned char* rgba, int w, int h, int rowBytes) {
    if (!rgba || w < kThumbWidth || h < kThumbHeight || rowBytes < w * 4) return false;
    std::vector<unsigned char> rgb(static_cast<size_t>(kThumbWidth) * kThumbHeight * 3);
    for (int y = 0; y < kThumbHeight; y++) {
        const int ya = y * h / kThumbHeight, yb = (y + 1) * h / kThumbHeight;
        for (int x = 0; x < kThumbWidth; x++) {
            const int xa = x * w / kThumbWidth, xb = (x + 1) * w / kThumbWidth;
            unsigned sum[3] = {}, count = 0;
            for (int py = ya; py < yb; py++) {
                for (int px = xa; px < xb; px++, count++) {
                    const unsigned char* p = rgba + static_cast<size_t>(py) * static_cast<size_t>(rowBytes) + static_cast<size_t>(px) * 4;
                    for (int c = 0; c < 3; c++) sum[c] += p[c];
                }
            }
            unsigned char* out = &rgb[(static_cast<size_t>(y) * kThumbWidth + static_cast<size_t>(x)) * 3];
            for (int c = 0; c < 3; c++) out[c] = static_cast<unsigned char>(count ? sum[c] / count : 0);
        }
    }
    std::vector<unsigned char> jpeg;
    auto append = [](void* to, void* data, int n) {
        const unsigned char* p = static_cast<const unsigned char*>(data);
        static_cast<std::vector<unsigned char>*>(to)->insert(static_cast<std::vector<unsigned char>*>(to)->end(), p, p + n);
    };
    if (!stbi_write_jpg_to_func(append, &jpeg, kThumbWidth, kThumbHeight, 3, rgb.data(), 88)) return false;
#if defined(_WIN32)
    FILE* f = _wfopen(std::filesystem::u8path(path).c_str(), L"wb");
#else
    FILE* f = std::fopen(path.c_str(), "wb");
#endif
    if (!f) return false;
    const bool ok = std::fwrite(jpeg.data(), 1, jpeg.size(), f) == jpeg.size();
    return std::fclose(f) == 0 && ok;
}

bool decodeFile(const std::string& path, int maxWidth, std::vector<unsigned char>& rgba, int& w, int& h) {
    std::vector<unsigned char> file;
    if (path.empty() || !readAll(path, file)) return false;
    int sw = 0, sh = 0, comp = 0;
    unsigned char* px = stbi_load_from_memory(file.data(), static_cast<int>(file.size()), &sw, &sh, &comp, 4);
    if (!px) return false;
    int f = 1;
    while (maxWidth > 0 && sw / f > maxWidth) f++;
    w = sw / f;
    h = sh / f;
    if (w < 1 || h < 1) {
        stbi_image_free(px);
        return false;
    }
    rgba.assign(static_cast<size_t>(w) * h * 4, 0);
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            for (int c = 0; c < 4; c++) {
                unsigned sum = 0;
                for (int dy = 0; dy < f; dy++) {
                    for (int dx = 0; dx < f; dx++) sum += px[((static_cast<size_t>(y) * f + dy) * sw + x * f + dx) * 4 + c];
                }
                rgba[(static_cast<size_t>(y) * w + x) * 4 + c] = static_cast<unsigned char>(sum / (f * f));
            }
        }
    }
    stbi_image_free(px);
    return true;
}

bool inflateRaw(const void* data, size_t size, size_t expected, std::vector<unsigned char>& out) {
    if (size > 0x7fffffff || expected > 0x7fffffff) return false;
    out.resize(expected);
    const int n = stbi_zlib_decode_noheader_buffer(reinterpret_cast<char*>(out.data()), static_cast<int>(expected),
                                                   static_cast<const char*>(data), static_cast<int>(size));
    return n == static_cast<int>(expected);
}

} // namespace thumbs
