#pragma once
#include <windows.h>
#include <string>

// The game's sound, rendered on demand (VideoSoundRender). TrackMania Forever plays its sound
// through OpenAL (OpenAL32.dll beside the exe: Creative's router, "Generic Software" on today's
// Windows), whose mixer runs on the sound card's clock: nothing in it can mix a stretch of sound
// when asked. With the setting on, the mod points the game's OpenAL imports (the exe's import table,
// before the game opens its sound device) at OpenAL Soft (soft_oal.dll beside the mod, LGPL, an
// unmodified separate DLL) and opens a loopback device there (ALC_SOFT_loopback): OpenAL Soft mixes
// only when the mod asks. The mod plays it on its own WASAPI thread (the default playback device,
// followed when it changes), so the game sounds as before, through OpenAL Soft's mixer.
//
// During the video export the live output plays silence and the export asks for exactly as much
// sound as each rendered frame advances the game's clock (videofile.cpp): the game's own mix,
// engine, effects and music as the player has them, on the video's clock at any render speed.
//
// Anything that fails (no soft_oal.dll, no loopback support, the game opened its device before the
// hook) leaves the game's own OpenAL as before; the export then records its sound in real time as
// before (soundcapture.cpp). Takes effect at the game's start.
namespace tmshaders {
namespace oalrender {

// At start-up, before soundcapture::install (which chains onto two of the same imports).
// moduleDir: the folder of the mod's DLL (soft_oal.dll is looked for there).
void install(const std::wstring& moduleDir, bool wanted);

// The game's sound runs through the loopback device now (its context exists).
bool active();
// OpenAL Soft's module while active (for the game's AL functions outside its imports), else null.
HMODULE module();
int rate();     // frames a second of render() (48000)
int channels(); // 2

// The video export: on = the live output plays silence; render() mixes on the caller's clock.
void setExporting(bool on);
// Mixes `frames` interleaved stereo frames of the game's sound as 16-bit PCM. False: not active
// (the buffer is then silent).
bool render(short* out, int frames);

// For the log: what runs ("OpenAL Soft 1.25.2, loopback 48000 Hz float stereo; output: ...").
std::string describe();

} // namespace oalrender
} // namespace tmshaders
