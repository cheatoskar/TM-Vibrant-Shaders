#pragma once
#include <windows.h>
#include <vector>

// Pixel shader bytecode patches for the game's own shaders (plugin.cpp: the Road highlight fix, LegacyHdrClamp).
// Tested on a real device by tools/shaderpatchtest.cpp.
namespace tmshaders {
namespace shaderpatch {

// The game's ps_2_0 and up bytecode with its colour output cut at white: every write to oC0 goes to a free temp
// register instead, and right before the end one instruction writes it out saturated (mov_sat oC0, rN, with the
// original write's partial precision). False when the code can't be read, has no write to oC0, or no temp register
// is left. Nothing else changes.
bool saturateColourOutput(std::vector<DWORD>& code);

// True if the bytecode holds the text (e.g. a name in its constant table).
bool containsText(const std::vector<DWORD>& code, const char* text);

} // namespace shaderpatch
} // namespace tmshaders
