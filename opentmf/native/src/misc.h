// The Misc page's tools that need nothing new from OpenTMF (src/misc/misc.h): split times against your best run, the
// ghost or a replay, and finish effects. Drawn in draw_overlay.
#pragma once

#include "horizon_plugin.h"
#include "tmvs_model.h"

namespace tmvs {
namespace misc {

struct Frame {
    bool menuOpen = false;   // the F8 menu: the windows can be moved and resized then
    bool hide = false;       // photo mode, a capture, a video frame
    bool widgetsOff = false; // our menu hid OpenTMF's widgets in the last frame: the split times' one was not drawn, which says nothing
};

void boot(Config& config, const HorizonHostApi* h); // after Config::load
void shutdown();
void draw(const Frame& frame);          // once a frame, in draw_overlay
void mapLoaded();                       // before the first frame on it
bool needsWidget();                     // the split times wait for OpenTMF to draw their widget (its place): no hiding of the widgets meanwhile
// The Misc page's panels.
bool splitsOn();
void drawSplitsPanel();
void drawFinishPanel();

} // namespace misc
} // namespace tmvs
