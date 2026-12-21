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
