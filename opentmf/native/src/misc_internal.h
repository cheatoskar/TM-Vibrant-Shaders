// Shared by the Misc page's parts (src/misc/internal.h): misc.cpp settings, page, window placing, dispatch; splits.cpp;
// confetti.cpp; replay.cpp.
#pragma once

#include <cstdio>
#include <string>
#include <vector>

#include "imgui.h"
#include "misc.h"
#include "replay.h"

namespace tmvs {
namespace misc {

// What the split times compare with.
enum Compare : int { kCompareRecord = 0, kCompareGhost = 1, kCompareBest = 2, kCompareReplay = 3 };

// Machine settings, not part of a look (no preset or share code has them).
// Sizes are pixels on a 1440 pixel high screen (scaled with the screen's height).
struct Settings {
    bool splits = false;
    bool splitAttached = true;        // in OpenTMF's layout; off: at splitX, splitY
    float splitX = -1.0f, splitY = -1.0f;
    float splitWidth = 420.0f;
    float splitOpacity = 1.0f; // the split and Session panels' background, times the theme's own (0.2 to 1)
    int splitCompare = kCompareBest;
    bool splitBar = true;             // the sector clock
    bool session = true;              // the Session panel (with the split times)
    bool sessionAttached = true;      // under the split times; off: at sessionX, sessionY
    float sessionX = -1.0f, sessionY = -1.0f;
    int finishEffect = 0;             // 0 off, 1 subtle, 2 big
};
Settings& settings();
void settingsChanged(); // into the menu's values, saved a moment later with the rest

// Sizes: pixels on this screen for a size given at 1440 pixels of height.
float screenScale();
// The split and Session panels follow OpenTMF's scale instead, as the other plugins' widgets do: their text is the menu's
// size times the widget's own size in OpenTMF's layout (textScale), their sizes are given at 1440 pixels too (panelScale).
float textScale();
float panelScale();
// The most the attached split times and session take together: half the screen, so they stay below a widget at the top.
float attachedHeight();
enum ThemeKind : int { kStadium = 1, kExchange = 2 };
// The look of the overlay windows (split times, Session panel): OpenTMF's theme, read live. Kind 0 is Classic, the
// look the windows always had: nothing below is used then and the windows take the ImGui style as it is. Sizes are
// pixels at 1440p, already scaled to this screen.
struct OverlayLook {
    int kind = 0; // 0 Classic, kStadium, kExchange
    bool themed() const { return kind != 0; }
    ImVec4 text, muted, line, accent, ahead, behind; // ahead: faster than the reference (blue), behind: slower (red)
    ImVec4 bg, band, field;      // the window's colour (its alpha is bgAlpha), the band behind the delta, bars and plots
    ImVec4 headerBand;           // behind a table's head row (alpha 0: none)
    float bgAlpha = 0.6f;
    float skew = 0.0f;           // Stadium's tabs lean right (x shift per px of height)
    float radius = 0.0f, radiusWidget = 0.0f, border = 0.0f; // window corners, tabs and bars, the window's border
    ImFont* body = nullptr;      // never null once themed (the current font at worst)
    ImFont* label = nullptr;     // table heads and the move strip (Stadium: Barlow Condensed Bold)
    ImFont* title = nullptr;     // the big delta (Stadium: Barlow Condensed ExtraBold Italic)
    ImFont* mono = nullptr;      // Stadium's table cells (digits in columns); null otherwise
    bool stadium() const { return mono != nullptr; }
};
OverlayLook overlayLook();
// Pushes the spacing scaled by textScale() for one window (around Begin and End). Themed: the theme's own padding,
// rounding, colours and body font instead (the same numbers every frame: a window's height never depends on the frame).
// `opacity` scales the themed bands' backgrounds (the table header, the fields) with the window's (the split panels'
// Opacity setting); the text stays as it is.
struct PanelStyle {
    explicit PanelStyle(float opacity = 1.0f);
    ~PanelStyle();
    int vars = 4, colours = 0;
    bool font = false;
};

// The overlay windows' place and size: from the settings with the menu closed, when it opens and
// when the page's sliders change them; moved and resized by hand while the menu is open, which
// goes back into the settings when the mouse is let go. One per window.
struct WindowPlace {
    ImVec2 applied{-1.0f, -1.0f}, appliedSize{-1.0f, -1.0f};
    bool wasOpen = false;
    bool autoHeight = false;
    bool lockHeight = false;    // the height is the caller's alone (only the width can be dragged)
    float contentHeight = 0.0f; // the content's height (autoHeight): grows at once, shrinks after kShrinkFrames frames
    int shrinkFrames = 0;
    bool dragging = false;      // the player pressed the mouse on it (the menu open): only then is a change theirs
    ImVec2 heldPos{-1.0f, -1.0f}, heldSize{0.0f, 0.0f}; // its place the frame before, while the mouse is held
    // Before Begin. size.y <= 0: only the width is the window's, its height follows the content.
    void before(const Frame& frame, ImVec2 pos, ImVec2 size);
    // After Begin: true when the player moved or resized it; pos and size are then the new ones.
    bool after(const Frame& frame, ImVec2& pos, ImVec2& size);
    // Before End: notes the content's height (autoHeight).
    void end();
};
// A height that only shrinks after it stayed smaller for `frames` frames (grows at once): a window whose content
// is a pixel taller one frame and shorter the next keeps its size instead of jumping (the split panels' flicker).
float steadyHeight(float shown, float measured, int& shrinkFrames, int frames);
// The window flags for an overlay window (movable and resizable only with the menu open).
int windowFlags(const Frame& frame, bool resizable);
// With the menu open: a strip at the top with a move symbol and the window's name, and a grip in
// the lower right corner (resizable): the window can be dragged and resized. Returns the height the
// strip takes at the top of the content (0 with the menu closed).
float windowChrome(const Frame& frame, const char* title, bool resizable);

// The attached split times' top left corner: their place in OpenTMF's layout, or TMVS' own without one (misc.cpp).
ImVec2 attachedPlace(float width);

// Split times and the session (splits.cpp).
namespace splits {
void reset(); // the plugin starts
void stop();  // the plugin ends: waits for the threads that read replays
// Once a frame (also with the windows hidden): follows the race, notes checkpoints and the finish.
void update();
bool draw(const Frame& frame, ImVec2& size); // true: the session panel was drawn too; size: what sits in one piece, attached
bool wanted();
bool drawPage(); // what to compare with (ghost, best run, replays) on the Misc page; true: a setting changed
// The run just finished (once): its time and whether it beat your best (for the finish effect).
bool takeFinish(int& time, bool& best);
std::string describe(); // the state in one line (the tests)
} // namespace splits

// Finish effects (confetti.cpp).
namespace confetti {
void start(bool big, bool personalBest);
void draw(const Frame& frame);
bool active();
void clear();
int count(); // pieces and rockets in the air
} // namespace confetti

FILE* openFile(const std::string& path, const char* mode); // a UTF-8 path
std::string dataFolder(const char* sub); // <data>/plugins/data/tmvs-look/<sub> (made if missing)

} // namespace misc
} // namespace tmvs
