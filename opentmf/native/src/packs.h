// Resource packs (src/modpack.cpp:243 scan, :286 environments): the environment mods in Skins\<Environment>\Mod of the
// player's TrackMania folder. The choice is in our settings (ResourcePacks.*); OpenTMF reads it when a map loads.
#pragma once

#include <string>
#include <vector>

namespace packs {

struct Pack {
    std::string environment; // "Stadium"
    std::string name;        // shown
    std::string file;        // the choice saved for it
    std::string detail;      // "4.0 MB"
};

// A ZIP by its environment, file name and full path (OpenTMF's get_mod_packs names them).
Pack fromFile(const std::string& environment, const std::string& file, const std::string& path);

// Our own search, for an OpenTMF without get_mod_packs. No folder or no access to it (Android): empty.
std::vector<Pack> scan(const std::string& userFolder);

// Stadium first, then every environment that has a pack.
std::vector<std::string> environments(const std::vector<Pack>& packs);

} // namespace packs
