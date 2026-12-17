#pragma once
#include <cstdint>
#include <string>
#include <vector>

// Smooth replay copies (TrackMania Nations/United Forever): a replay's ghost stores the car every 100 ms
// and the game interpolates in between, so slow motion and high frame rates show the car moving in
// straight pieces. A smooth copy has one sample per physics tick (10 ms), each from a re-simulation of
// the run (ForeverValidator, tools/smoothreplay); the game plays it as any ghost (CGameGhost +0x44 is
// the period, StateGetIndexFromTime divides by it).
//
// The copy is never a run of its own: its input events are removed (no validator can check it), its
// header says validable="0", and its file name says what it is. The original replay is not touched.
//
// One sample of the car (CSceneVehicleCar::SaveState, mode 9, TMNF 0x7cf090), 61 bytes:
//   CHmsDyna::SaveState quality 1 (0x5332c0): position (3 floats), rotation (GmArchive::WriteQuat_6:
//   u16 half angle, i16 axis heading and pitch), linear and angular speed (WriteVec3_4 each: i16
//   log(|v|) x 1000, -32768 for none, i8 heading and pitch); then SVehicleSimpleState_ReplayAfter170806
//   (SaveToStruct 0x7ced70 / 0x7ce6e0, 35 bytes): speeds, rpm, wheel rotations, inputs, dampers, wheel
//   materials and contact bits, and a few fields that the re-simulation does not give (taken from the
//   original samples around, see smoothghost.cpp).
namespace tmshaders {
namespace misc {
namespace smooth {

constexpr int kSampleSize = 61;
struct Sample {
    uint8_t b[kSampleSize] = {};
};

// What the re-simulation knows about the car after a tick.
struct CarState {
    float position[3] = {};
    float rotation[4] = {0.0f, 0.0f, 0.0f, 1.0f}; // quaternion x, y, z, w (local -> world)
    float linearSpeed[3] = {};
    float angularSpeed[3] = {};
    float forwardSpeed = 0.0f; // m/s along the car's z axis (signed)
    float sideSpeed = 0.0f;    // m/s along its x axis
    float rpm = 0.0f;
    float steer = 0.0f, gas = 0.0f, brake = 0.0f; // the inputs in effect
    float damper[4] = {};      // wheel dampers (m), FL FR RR RL
    bool hasDamper = false;    // false: taken from the original samples
    uint8_t contact[4] = {};
    uint8_t sliding[4] = {};
    uint16_t surface[4] = {};
    bool turbo = false;
};

// The sample's fields (for the reports): name, the bytes it covers, whether the re-simulation gives it.
struct Field {
    const char* name;
    int offset, size; // bytes; size 0: a bit (offset = byte, bit in `bit`)
    int bit;
    bool fromSimulation;
};
const std::vector<Field>& fields();
bool fieldEqual(const Field& f, const Sample& a, const Sample& b);

// The game's encodings (GmArchive and the simple state's packers), bit for bit where the platform's
// maths allows (a last-digit difference now and then: the game rounds on the x87).
void encodeFromState(const CarState& s, Sample& out); // the fields the simulation gives; the rest stays
// The header back to floats (for the stretch after the finish, which no simulation covers).
void decodeHeader(const Sample& s, float position[3], float rotation[4], float linear[3], float angular[3]);
void encodeHeader(const float position[3], const float rotation[4], const float linear[3], const float angular[3], Sample& out);
// Between two of the game's samples at f (0..1): continuous fields interpolated (wheel rotations on
// their circle, rotations along the shorter way), on/off fields from `a` (or the nearer one).
Sample interpolate(const Sample& a, const Sample& b, float f);
// The fields the simulation does not give, from the original samples around time t (ms).
void fillFromOriginal(const std::vector<Sample>& original, int periodMs, int t, Sample& out, bool damperToo);

// A replay file taken apart where the copy changes it.
struct ReplayParts {
    std::vector<uint8_t> file;      // the whole original
    size_t bodySizeAt = 0;          // offset of (u32 size, u32 compressed size, data)
    std::vector<uint8_t> body;      // decompressed
    size_t ghostAt = 0, ghostEnd = 0; // in body: the ghost record's (u32 size, u32 packed, zlib) span
    uint32_t head[6] = {};          // the record's head: class, ?, ?, period, quality, state bytes
    std::vector<Sample> samples;
    size_t eventsCountAt = 0;       // in body: the input events' count (u32), then u32, then 9 bytes each
    uint32_t eventCount = 0;
    size_t eventsSizeAt = 0;        // the events chunk's skippable size (0: not skippable)
    int raceTime = -1;
    std::string mapUid;
};
bool parseReplay(const std::vector<uint8_t>& file, ReplayParts& out, std::string& error);
// The copy: `samples` every `periodMs`, no input events, validable="0".
bool writeCopy(const ReplayParts& in, const std::vector<Sample>& samples, int periodMs, std::vector<uint8_t>& out, std::string& error);

// "<folder>\<name> (TMVS smooth).Replay.Gbx" (never an existing file: " 2", " 3", ...). `outDir`
// empty: beside the original.
std::wstring copyPath(const std::wstring& original, const std::wstring& outDir);

// Helpers shared with the tests.
std::vector<uint8_t> zlibStored(const uint8_t* data, size_t size);
std::vector<uint8_t> lzoLiterals(const uint8_t* data, size_t size);

} // namespace smooth
} // namespace misc
} // namespace tmshaders
