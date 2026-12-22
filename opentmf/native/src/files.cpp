#include "files.h"

#include <fstream>
#include <system_error>

namespace fs = std::filesystem;

namespace tmvs {

fs::path pathOf(const std::string& utf8) {
#if defined(_WIN32)
    return fs::u8path(utf8);
#else
    return fs::path(utf8);
#endif
}

bool replaceFile(const std::string& path, const std::string& bytes) {
    const fs::path target = pathOf(path), temp = pathOf(path + ".tmp");
    std::error_code ec, ignored;
    fs::create_directories(target.parent_path(), ec);
    bool written = false;
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        out.close(); // the last bytes go out here: a full disk shows now
        written = !out.fail();
    }
    if (written) {
        fs::rename(temp, target, ec);
        if (!ec) return true;
    }
    fs::remove(temp, ignored);
    return false;
}

std::string cutUtf8(const std::string& text, size_t bytes) {
    if (text.size() <= bytes) return text;
    size_t n = bytes;
    while (n > 0 && (static_cast<unsigned char>(text[n]) & 0xC0u) == 0x80u) n--;
    return text.substr(0, n);
}

} // namespace tmvs
