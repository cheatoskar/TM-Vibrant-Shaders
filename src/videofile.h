#pragma once

// The video export's file: with VideoCodec 1-3 the game's AVI writer is bypassed (no AVI video
// stream, no codec dialog) and an MP4 is written next to the game's .avi by the mod's encoder
// (src/videoencoder.cpp: the graphics card's through Media Foundation, or the player's ffmpeg),
// with its sound as AAC. If the encoder can't start the game's AVI is written as before.
//
// The frames: with VideoOwnFrames the plugin renders each video frame itself (every sample summed
// in float, graded once, converted to the encoder's planes on the GPU) and hands it over each
// time the game writes a frame, so the video keeps exactly the game's frame count and its sound
// stays in sync. Until the plugin has a frame (the effects off, the first frames) the game's own
// image goes in.
namespace tmshaders {
namespace venc {
class Encoder;
}
namespace videofile {

void install(); // after engine::install

// The format of the frames the open export takes from the plugin.
struct OwnFormat {
    int width = 0, height = 0; // the encoder's size (multiples of 8; smaller than the game's with VideoAspect)
    bool tenBit = false;       // P010 wanted (else NV12)
    float crop[4] = {0.0f, 0.0f, 1.0f, 1.0f}; // the part of the game's frame the video shows (uv: x, y, w, h)
    float hdrWhite = 0.0f;     // HDR10 (P010 in PQ, BT.2020): the frame's 1.0 in nits; 0 = SDR
    float hdrPeak = 0.0f;      // HDR10: the brightest light in nits
};
// An export is running whose encoder takes the plugin's frames (VideoOwnFrames, MP4): its format.
bool ownFormat(OwnFormat& out);

// The plugin's side. deliver: hand the frame finished last to `encoder`; false = none (the game's
// image goes in instead). The plugin's frames may reach the encoder a write or two later (their
// read-back runs behind), always in order: before a false the plugin puts every frame still on its
// way into the encoder, so the game's image lands in its place. written: the game wrote a video
// frame (after deliver), the plugin's count of the sub-frames of the next one starts over.
struct FrameSource {
    bool (*deliver)(venc::Encoder& encoder, const OwnFormat& format) = nullptr;
    void (*written)() = nullptr;
    // Asked at the end of the frame the game is about to write: will deliver succeed? true lets
    // the game skip reading its own image back (engine::VideoFileHooks::ownFrameReady).
    bool (*ready)(const OwnFormat& format) = nullptr;
    // Every frame still on its way into `encoder` (the file closes, the frames end).
    void (*flush)(venc::Encoder& encoder, const OwnFormat& format) = nullptr;
    // The game's own image goes into the video (its AVI, or the MP4 when the mod's frame did not): bottom-up rows of
    // width x height x bytesPerPixel; rows top .. top + count (counted from the picture's top) are the ones the video shows.
    // The plugin draws Horizon's widgets on it here.
    void (*gameImage)(void* pixels, int width, int height, int bytesPerPixel, int top, int count) = nullptr;
};
void setFrameSource(const FrameSource& source);

// The plugin, at the start of each frame on the video's clock (after the game's update for it):
// the game's clock advances `step` seconds with this frame. With the sound rendered (VideoSoundRender,
// src/oalrender.h) the sound of those `step` seconds is mixed now and goes into the MP4; always: the
// export's timing for the log.
void steppedFrame(double step);
// The plugin, at the start of each frame without an export running: a mixed export whose file the
// game never closed gives the sound back (the live output would stay silent).
void noExport();
// The open export's frames still on their way go into its encoder now (FrameSource::flush): the
// plugin calls it when the frames on the video's clock end.
void flushOwnFrames();
// The open export mixes its sound with the frames (VideoSoundRender): no sound pass follows them.
bool soundMixed();

} // namespace videofile
} // namespace tmshaders
