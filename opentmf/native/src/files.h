// Files that hold the player's work (presets, best runs): written whole or not at all.
#pragma once

#include <filesystem>
#include <string>

namespace tmvs {

std::filesystem::path pathOf(const std::string& utf8);

// Writes a temp file next to `path` and puts it in its place (src/inifile.cpp:206): a crash or a full disk while writing
// leaves the old file as it was. false: not written, the old file is still there.
bool replaceFile(const std::string& path, const std::string& bytes);

// At most `bytes` long, cut between two UTF-8 characters.
std::string cutUtf8(const std::string& text, size_t bytes);

} // namespace tmvs
