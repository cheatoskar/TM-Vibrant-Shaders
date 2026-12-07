#pragma once
// Photos named after the map (MapFileNames, the TMNF mod's src/clips/race.cpp captureStem): "A03-Race
// 2026-12-04 19-12-05" from the map the game has loaded, its colour and format codes left out.
#include <string>

namespace tmvs_mp {
namespace photoname {

// The map's name without ManiaPlanet's $ codes ($o, $fff, $l[...]: TMNF's stripCodes).
std::string stripCodes(const std::string& text);
// `map` and the time as a file name (UTF-8): codes and the characters Windows refuses left out, at most
// 80 characters of the name; "" when nothing of the name is left.
std::string stem(const std::string& map, int year, int month, int day, int hour, int minute, int second);
// The path for a new photo in `dir`: the map's stem now (MapFileNames on and a map loaded), " (2)" and
// on when it exists; else photo_NNN.png as before.
std::wstring photoPath(const std::wstring& dir);

} // namespace photoname
} // namespace tmvs_mp
