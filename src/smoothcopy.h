#pragma once
#include <string>

// The Video page's "Make smooth copy" (TrackMania Nations/United Forever): pick a replay, run
// tmvs_smoothreplay.exe (tools/smoothreplay, 64-bit, beside the mod's DLL or in the TMVS data
// folder) on it in the background, and show its last line. The copy, "<name> (TMVS smooth).Replay.Gbx",
// lands beside the replay; the original is not touched (src/misc/smoothghost.h).
namespace tmshaders {
namespace smoothcopy {

// Opens the file picker in Tracks\Replays and runs the tool on the replay picked. Nothing while one runs.
void start();
// Picking or running.
bool busy();
// The last result ("" none yet): the tool's "OK: ..." or "ERROR: ..." line, or why it could not run.
std::string status();
// The tool is there (the button says so when it is not).
bool toolFound();

} // namespace smoothcopy
} // namespace tmshaders
