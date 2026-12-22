// Photo mode's panel and the compare split's bar (src/overlay.cpp:337 drawPhotoPanel, src/menu.cpp:4265 drawSplitBar) on
// OpenTMF's own photo mode (photo_get_state, photo_set: PLUGIN-API 8.6a). OpenTMF runs the mode, its keys, the photos and
// the line at the top left; without the two functions there is no panel and no bar.
#pragma once

#include <string>

#include "horizon_plugin.h"
#include "opentmf_plugin.h"
#include "tmvs_model.h"

namespace tmvs {
namespace photo {

struct State {
    bool available = false, active = false, busy = false, split = false, swapped = false;
    float zoom = 1.0f, aperture = 0.5f, splitAt = 0.5f;
    float viewX = 0.0f, viewW = 1.0f; // the 3D view in the window: the line counts in it
    unsigned tiles = 0;               // a hi-res photo is being taken
};

void attach(const OtmfHostApi* host, OtmfPluginHandle plugin, Config* config); // null: detached
bool present();       // this OpenTMF has the functions
const State& state(); // all off without them

float fNumber(float dof); // photo.cpp:225: f/16 at 0, f/1.4 at 1

void setAperture(float v); // General.PhotoDof, and OpenTMF's own while the mode is on
void setSplit(bool on);    // on: photo mode comes on too (photo.cpp:642)
void setSplitAt(float v);
void setSwapped(bool on);
const std::string& other(); // the split's other side: "" the game's image, else a preset; not saved, as in TMVS
void setOther(const std::string& preset);
// OpenTMF's aperture is the newer one (Ctrl+wheel): the PhotoDof param waits until the mode is off.
bool holdsAperture();
void apertureSent(); // the param reached OpenTMF

void togglePanel();
void update(double now); // once a frame, before the drawing
void draw(const HorizonHostApi* h, const std::string& panelKey);
bool drawn(); // the panel or the bar was on screen in the last draw

} // namespace photo
} // namespace tmvs
