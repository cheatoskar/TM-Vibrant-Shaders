// Preset pictures from JPEG files (the package's thumbnails/, your presets' <name>.jpg next to the .ini), as RGBA8 for
// create_texture_rgba. TMVS embeds the built-in ones as resources (src/thumbnails.cpp:81); a package ships files.
#pragma once

#include <string>
#include <vector>

namespace thumbs {

// Decodes path into rgba (w*h*4). Larger pictures are shrunk to at most maxWidth (box filter). False: no picture.
bool decodeFile(const std::string& path, int maxWidth, std::vector<unsigned char>& rgba, int& w, int& h);

// src/image.cpp inflateRaw: a deflate stream without a zlib header, exactly expected bytes (a replay's samples).
bool inflateRaw(const void* data, size_t size, size_t expected, std::vector<unsigned char>& out);

} // namespace thumbs
