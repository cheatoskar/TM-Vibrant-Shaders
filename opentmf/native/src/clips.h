// Clips (src/clips/clips.cpp) on OpenTMF: OpenTMF keeps the last seconds in memory and cuts a span out of them; what is
// saved and when is decided here, as in TMVS: runs, personal bests, checkpoints, the keys, the list, the message.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "clip_runs.h"

namespace tmvs {

class Config;

namespace clips {

// What OpenTMF's recorder says (its clips_get_state, PLUGIN-API 8.6b). Seconds are its clock.
struct State {
    enum Status { Off, Starting, Running, Paused, Failed } status = Off;
    int width = 0, height = 0;
    double now = 0.0;
    double oldest = -1.0;     // the oldest picture kept, -1: none
    int bufferSeconds = 0;    // the length in use
    int bufferMax = 0;        // the longest these settings may ask for, 0: not said
    uint64_t bytes = 0;       // held now
    uint64_t fullBytes = 0;   // a full buffer
    uint32_t sounds = 1;      // the sound sources it can record: bit 0 the game, 1 with the microphone, 2 all sound
    std::string encoder, message, folder;
};

// The recorder. Missing: this OpenTMF has none. NotHere: it has, but not on this system.
enum class Support { Missing, NotHere, Works };
struct Bridge {
    Support (*state)(State& out) = nullptr;
    // Saves [from, to] as <name>.mp4; to may lie a little ahead. onSaved(id, ...) follows. false: refused.
    bool (*save)(double from, double to, const std::string& name, int id) = nullptr;
};

// The settings, the menu's values "Clips.<Name>" (src/clips/settings.h). OpenTMF reads those of the recording itself.
struct Settings {
    bool enabled = false;
    int onFinish = 1;         // save on finish: 0 off, 1 personal best only, 2 every finish
    int keySeconds = 30;
    float before = 3.0f, after = 3.0f;
    bool toast = true;
    bool checkpointClips = false;
};

void boot(Config& config, const Bridge& bridge); // after Config::load
void shutdown();
void forget(); // the plugin was switched off or on: OpenTMF calls back no save that is still open, the run starts over

void update();                     // once a frame, before the menu is drawn
void onCheckpoint(int timeMs);     // OpenTMF's event: a checkpoint, never the finish
void onSaved(int id, bool ok, const std::string& message, float seconds);

enum class Action { SaveLast, SaveLastRun, SaveRunSoFar };
void run(Action action);           // a key or a button
void saveRun(int id);              // the page's Save

Support support();
const State& state();
Settings settings();
std::string statusText();
const RunLog& runs();
bool running();                    // a run is on

struct Toast {
    std::string text;
    double start = -100.0;         // tmvs::seconds()
    bool ok = true;
};
const Toast& toast();

} // namespace clips
} // namespace tmvs
