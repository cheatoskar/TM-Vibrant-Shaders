#include "misc/smoothghost.h"
#include "image.h"
#include "misc/replay.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace tmshaders {
namespace misc {
namespace smooth {
namespace {

// The game's constants (TMNF .rdata): pi and pi/2 as floats widened to double, the packers' scales.
constexpr double kPi = 3.1415927410125732;
constexpr double kHalfPi = 1.5707963705062866;
constexpr float kEpsilon = 9.999999747378752e-06f;
constexpr double kWheelTurn = 1608.4954833984375; // 512 pi: the wheels' rotation wraps there

constexpr uint32_t kGhostRecord = 0x0303F005;    // CGameGhost: zlib-packed samples
constexpr uint32_t kGhostEvents = 0x03092019;    // CGameCtnGhost: input events (CInputEventsStore)
constexpr uint32_t kSkip = 0x534B4950;           // "PIKS"
constexpr uint32_t kCarRecord = 0x0A02B000;      // the samples' class: CSceneVehicleCar
constexpr uint32_t kQualityReplay = 9;           // CSceneVehicleCar::SaveState mode 9
constexpr int kS = 26;                           // the simple state's start in a sample

float f32(double x) {
    return static_cast<float>(x);
}

uint32_t rd32(const uint8_t* p) {
    uint32_t v;
    memcpy(&v, p, 4);
    return v;
}
void wr32(uint8_t* p, uint32_t v) {
    memcpy(p, &v, 4);
}
void put32(std::vector<uint8_t>& out, uint32_t v) {
    uint8_t b[4];
    wr32(b, v);
    out.insert(out.end(), b, b + 4);
}
uint16_t rd16(const uint8_t* p) {
    uint16_t v;
    memcpy(&v, p, 2);
    return v;
}
void wr16(uint8_t* p, uint16_t v) {
    memcpy(p, &v, 2);
}

// __ftol2_sse and fistp with the truncating control word: towards zero.
int ftol(double x) {
    return static_cast<int>(x);
}

// GmArchive::WriteVec3Unit_4 / _2: pitch asin(z), heading acos(x / cos(pitch)) (negative where y < 0).
void unitDirection(const float v[3], double scale, int& heading, int& pitch) {
    const float p = f32(std::asin(std::clamp(static_cast<double>(v[2]), -1.0, 1.0)));
    const float c = f32(std::cos(static_cast<double>(p)));
    float h = 0.0f;
    if (std::fabs(c) > kEpsilon) {
        const double t = std::clamp(static_cast<double>(f32(static_cast<double>(v[0]) / c)), -1.0, 1.0);
        h = f32(std::acos(t));
        if (static_cast<double>(v[1]) * c < 0.0) h = -h;
    }
    heading = ftol(h * scale / kPi);
    pitch = ftol(p * scale / kHalfPi);
}

void directionFrom(int heading, int pitch, double scale, float out[3]) {
    const double h = heading / scale * kPi, p = pitch / scale * kHalfPi;
    out[0] = f32(std::cos(h) * std::cos(p));
    out[1] = f32(std::sin(h) * std::cos(p));
    out[2] = f32(std::sin(p));
}

// GmArchive::WriteVec3_4: i16 log(|v|) x 1000 (-32768: none), i8 heading, i8 pitch.
void writeVec3_4(const float v[3], uint8_t* out) {
    const float n = f32(std::sqrt(static_cast<double>(v[0]) * v[0] + static_cast<double>(v[1]) * v[1] + static_cast<double>(v[2]) * v[2]));
    if (!(n > kEpsilon)) {
        wr16(out, 0x8000);
        out[2] = out[3] = 0;
        return;
    }
    const float d[3] = {f32(v[0] / static_cast<double>(n)), f32(v[1] / static_cast<double>(n)), f32(v[2] / static_cast<double>(n))};
    double s = static_cast<double>(f32(std::log(static_cast<double>(n)))) * 1000.0;
    s = std::clamp(s, -32768.0, 32767.0);
    int h = 0, p = 0;
    unitDirection(d, 127.0, h, p);
    wr16(out, static_cast<uint16_t>(static_cast<int16_t>(ftol(s))));
    out[2] = static_cast<uint8_t>(static_cast<int8_t>(h));
    out[3] = static_cast<uint8_t>(static_cast<int8_t>(p));
}

void readVec3_4(const uint8_t* in, float v[3]) {
    const int16_t s = static_cast<int16_t>(rd16(in));
    if (s == -32768) {
        v[0] = v[1] = v[2] = 0.0f;
        return;
    }
    float d[3];
    directionFrom(static_cast<int8_t>(in[2]), static_cast<int8_t>(in[3]), 127.0, d);
    const double n = std::exp(s / 1000.0);
    for (int i = 0; i < 3; i++) v[i] = f32(d[i] * n);
}

// GmArchive::WriteQuat_6: u16 acos(w) (the half angle), the axis as WriteVec3Unit_4.
void writeQuat_6(const float q[4], uint8_t* out) {
    const float a = f32(std::acos(std::clamp(static_cast<double>(q[3]), -1.0, 1.0)));
    const float n = f32(std::sqrt(static_cast<double>(q[0]) * q[0] + static_cast<double>(q[1]) * q[1] + static_cast<double>(q[2]) * q[2]));
    float axis[3] = {1.0f, 0.0f, 0.0f};
    if (n > kEpsilon) {
        for (int i = 0; i < 3; i++) axis[i] = f32(q[i] / static_cast<double>(n));
    }
    int h = 0, p = 0;
    unitDirection(axis, 32767.0, h, p);
    wr16(out, static_cast<uint16_t>(ftol(a * 65535.0 / kPi) & 0xFFFF));
    wr16(out + 2, static_cast<uint16_t>(static_cast<int16_t>(h)));
    wr16(out + 4, static_cast<uint16_t>(static_cast<int16_t>(p)));
}

void readQuat_6(const uint8_t* in, float q[4]) {
    const double a = rd16(in) * kPi / 65535.0;
    float axis[3];
    directionFrom(static_cast<int16_t>(rd16(in + 2)), static_cast<int16_t>(rd16(in + 4)), 32767.0, axis);
    const double s = std::sin(a);
    q[0] = f32(axis[0] * s);
    q[1] = f32(axis[1] * s);
    q[2] = f32(axis[2] * s);
    q[3] = f32(std::cos(a));
}

// The simple state's packers (TMNF 0x7ce0d0 / 0x7ce150): (x - lo) / (hi - lo) x 255 or 65535,
// clamped, towards zero.
int pack(float x, float lo, float hi, float scale) {
    float f = f32(static_cast<double>(f32(static_cast<double>(f32(static_cast<double>(x) - lo)) / f32(static_cast<double>(hi) - lo))) * scale);
    if (!(f > 0.0f)) f = 0.0f;
    if (f > scale) f = scale;
    return static_cast<int>(f);
}
uint8_t pack8(float x, float lo, float hi) {
    return static_cast<uint8_t>(pack(x, lo, hi, 255.0f));
}
uint16_t pack16(float x, float lo, float hi) {
    return static_cast<uint16_t>(pack(x, lo, hi, 65535.0f));
}

void setBit(uint8_t& byte, int bit, bool on) {
    byte = static_cast<uint8_t>(on ? (byte | (1u << bit)) : (byte & ~(1u << bit)));
}

// Wheel order FL, FR, RR, RL. The bits of the simple state's bytes 0x20 / 0x21 (SaveToStruct
// 0x7ce8f7..0x7ce9a6): ground contact (wheel +0x10) and sliding (wheel +0x14).
constexpr int kContactByte[4] = {kS + 0x20, kS + 0x21, kS + 0x21, kS + 0x21};
constexpr int kContactBit[4] = {7, 1, 3, 5};
constexpr int kSlideBit[4] = {6, 0, 2, 4};

int lerpInt(int a, int b, float f) {
    return static_cast<int>(std::lround(a + (b - a) * static_cast<double>(f)));
}

} // namespace

const std::vector<Field>& fields() {
    static const std::vector<Field> list = {
        {"position", 0, 12, 0, true},
        {"rotation angle", 12, 2, 0, true},
        {"rotation axis heading", 14, 2, 0, true},
        {"rotation axis pitch", 16, 2, 0, true},
        {"speed", 18, 2, 0, true},
        {"speed heading", 20, 1, 0, true},
        {"speed pitch", 21, 1, 0, true},
        {"turn speed", 22, 2, 0, true},
        {"turn heading", 24, 1, 0, true},
        {"turn pitch", 25, 1, 0, true},
        {"forward speed", kS + 0x00, 2, 0, true},
        {"side speed", kS + 0x02, 2, 0, true},
        {"rpm", kS + 0x04, 2, 0, true},
        {"wheel 1 rotation", kS + 0x06, 2, 0, false},
        {"wheel 2 rotation", kS + 0x08, 2, 0, false},
        {"wheel 3 rotation", kS + 0x0a, 2, 0, false},
        {"wheel 4 rotation", kS + 0x0c, 2, 0, false},
        {"steer", kS + 0x0e, 1, 0, true},
        {"gas", kS + 0x0f, 1, 0, true},
        {"brake", kS + 0x10, 1, 0, true},
        {"byte 0x11", kS + 0x11, 1, 0, false},
        {"byte 0x12", kS + 0x12, 1, 0, false},
        {"byte 0x13", kS + 0x13, 1, 0, false},
        {"byte 0x14", kS + 0x14, 1, 0, false},
        {"byte 0x15", kS + 0x15, 1, 0, false},
        {"front wheel angle", kS + 0x16, 1, 0, false},
        {"damper 1", kS + 0x17, 1, 0, true},
        {"material 1", kS + 0x18, 1, 0, true},
        {"damper 2", kS + 0x19, 1, 0, true},
        {"material 2", kS + 0x1a, 1, 0, true},
        {"damper 3", kS + 0x1b, 1, 0, true},
        {"material 3", kS + 0x1c, 1, 0, true},
        {"damper 4", kS + 0x1d, 1, 0, true},
        {"material 4", kS + 0x1e, 1, 0, true},
        {"gearbox and flags", kS + 0x1f, 1, 0x7f, false},
        {"turbo", kS + 0x1f, 1, 0x80, true},
        {"contact 1", kS + 0x20, 1, 0x80, true},
        {"sliding 1", kS + 0x20, 1, 0x40, true},
        {"byte 0x20 low bits", kS + 0x20, 1, 0x3f, false},
        {"sliding 2", kS + 0x21, 1, 0x01, true},
        {"contact 2", kS + 0x21, 1, 0x02, true},
        {"sliding 3", kS + 0x21, 1, 0x04, true},
        {"contact 3", kS + 0x21, 1, 0x08, true},
        {"sliding 4", kS + 0x21, 1, 0x10, true},
        {"contact 4", kS + 0x21, 1, 0x20, true},
        {"byte 0x21 high bits", kS + 0x21, 1, 0xc0, false},
        {"byte 0x22", kS + 0x22, 1, 0, false},
    };
    return list;
}

bool fieldEqual(const Field& f, const Sample& a, const Sample& b) {
    if (f.bit) return (a.b[f.offset] & f.bit) == (b.b[f.offset] & f.bit);
    return memcmp(a.b + f.offset, b.b + f.offset, static_cast<size_t>(f.size)) == 0;
}

void encodeHeader(const float position[3], const float rotation[4], const float linear[3], const float angular[3], Sample& out) {
    memcpy(out.b, position, 12);
    writeQuat_6(rotation, out.b + 12);
    writeVec3_4(linear, out.b + 18);
    writeVec3_4(angular, out.b + 22);
}

void decodeHeader(const Sample& s, float position[3], float rotation[4], float linear[3], float angular[3]) {
    memcpy(position, s.b, 12);
    readQuat_6(s.b + 12, rotation);
    readVec3_4(s.b + 18, linear);
    readVec3_4(s.b + 22, angular);
}

void encodeFromState(const CarState& s, Sample& out) {
    encodeHeader(s.position, s.rotation, s.linearSpeed, s.angularSpeed, out);
    uint8_t* S = out.b + kS;
    wr16(S + 0x00, pack16(s.forwardSpeed, -1000.0f, 10000.0f));
    wr16(S + 0x02, pack16(s.sideSpeed, -1000.0f, 1000.0f));
    wr16(S + 0x04, pack16(s.rpm, 0.0f, 30000.0f));
    S[0x0e] = pack8(s.steer, -1.0f, 1.0f);
    S[0x0f] = pack8(s.gas, 0.0f, 1.0f);
    S[0x10] = pack8(s.brake, 0.0f, 1.0f);
    for (int i = 0; i < 4; i++) {
        if (s.hasDamper) S[0x17 + 2 * i] = pack8(s.damper[i], -2.0f, 2.0f);
        // A wheel in the air: the game's material byte is 0 (the simulation says 255, none).
        S[0x18 + 2 * i] = s.contact[i] ? static_cast<uint8_t>(s.surface[i] & 0xff) : 0;
        setBit(out.b[kContactByte[i]], kContactBit[i], s.contact[i] != 0);
        setBit(out.b[kContactByte[i]], kSlideBit[i], s.sliding[i] != 0);
    }
    setBit(S[0x1f], 7, s.turbo);
}

Sample interpolate(const Sample& a, const Sample& b, float f) {
    f = std::clamp(f, 0.0f, 1.0f);
    const Sample& near = f < 0.5f ? a : b;
    Sample out = near; // on/off fields and anything not listed below
    float pa[3], qa[4], la[3], wa[3], pb[3], qb[4], lb[3], wb[3];
    decodeHeader(a, pa, qa, la, wa);
    decodeHeader(b, pb, qb, lb, wb);
    float p[3], q[4], l[3], w[3];
    for (int i = 0; i < 3; i++) {
        p[i] = pa[i] + (pb[i] - pa[i]) * f;
        l[i] = la[i] + (lb[i] - la[i]) * f;
        w[i] = wa[i] + (wb[i] - wa[i]) * f;
    }
    // Rotations the shorter way (normalised lerp: the samples are 100 ms apart).
    float dot = qa[0] * qb[0] + qa[1] * qb[1] + qa[2] * qb[2] + qa[3] * qb[3];
    const float sign = dot < 0.0f ? -1.0f : 1.0f;
    double len = 0.0;
    for (int i = 0; i < 4; i++) {
        q[i] = qa[i] + (sign * qb[i] - qa[i]) * f;
        len += static_cast<double>(q[i]) * q[i];
    }
    len = std::sqrt(len);
    for (int i = 0; i < 4; i++) q[i] = f32(q[i] / (len > 0.0 ? len : 1.0));
    // WriteQuat_6 keeps w >= -1..1 and the axis; a negative w is the same rotation.
    if (q[3] < 0.0f)
        for (float& c : q) c = -c;
    if (f == 0.0f) {
        memcpy(out.b, a.b, kS);
    } else if (f == 1.0f) {
        memcpy(out.b, b.b, kS);
    } else {
        encodeHeader(p, q, l, w, out);
    }
    const uint8_t* A = a.b + kS;
    const uint8_t* B = b.b + kS;
    uint8_t* O = out.b + kS;
    for (int off : {0x00, 0x02, 0x04}) wr16(O + off, static_cast<uint16_t>(lerpInt(rd16(A + off), rd16(B + off), f)));
    for (int i = 0; i < 4; i++) {
        // On the wheel's circle (65536 = 512 pi): the short way round.
        const int from = rd16(A + 0x06 + 2 * i);
        const int step = static_cast<int16_t>(static_cast<uint16_t>(rd16(B + 0x06 + 2 * i) - from));
        wr16(O + 0x06 + 2 * i, static_cast<uint16_t>(from + lerpInt(0, step, f)));
    }
    for (int off : {0x0e, 0x0f, 0x10, 0x13, 0x14, 0x15, 0x16, 0x17, 0x19, 0x1b, 0x1d, 0x22})
        O[off] = static_cast<uint8_t>(lerpInt(A[off], B[off], f));
    return out;
}

void fillFromOriginal(const std::vector<Sample>& original, int periodMs, int t, Sample& out, bool damperToo) {
    if (original.empty() || periodMs <= 0) return;
    const int last = static_cast<int>(original.size()) - 1;
    const int k = std::clamp(t / periodMs, 0, last);
    const float f = k >= last ? 0.0f : static_cast<float>(t - k * periodMs) / periodMs;
    const Sample between = interpolate(original[static_cast<size_t>(k)], original[static_cast<size_t>(std::min(k + 1, last))], f);
    const Sample& near = original[static_cast<size_t>(std::min(f < 0.5f ? k : k + 1, last))];
    for (const Field& field : fields()) {
        const bool damper = strncmp(field.name, "damper", 6) == 0;
        if (field.fromSimulation && !(damper && damperToo)) continue;
        if (field.bit) {
            out.b[field.offset] = static_cast<uint8_t>((out.b[field.offset] & ~field.bit) | (between.b[field.offset] & field.bit));
        } else {
            memcpy(out.b + field.offset, between.b + field.offset, static_cast<size_t>(field.size));
        }
    }
    // Sliding: the game's flag is not quite the simulation's (19 in 20 agree); the nearer original
    // sample's flag counts too, so the skid marks of the original stay.
    for (int i = 0; i < 4; i++) {
        if (near.b[kContactByte[i]] & (1u << kSlideBit[i])) setBit(out.b[kContactByte[i]], kSlideBit[i], true);
    }
}

// --- The file ------------------------------------------------------------------------------

std::vector<uint8_t> zlibStored(const uint8_t* data, size_t size) {
    std::vector<uint8_t> out = {0x78, 0x01};
    size_t at = 0;
    do {
        const size_t n = std::min<size_t>(size - at, 65535);
        const bool last = at + n >= size;
        out.push_back(last ? 1 : 0);
        out.push_back(static_cast<uint8_t>(n & 0xff));
        out.push_back(static_cast<uint8_t>(n >> 8));
        out.push_back(static_cast<uint8_t>(~n & 0xff));
        out.push_back(static_cast<uint8_t>((~n >> 8) & 0xff));
        out.insert(out.end(), data + at, data + at + n);
        at += n;
    } while (at < size);
    uint32_t s1 = 1, s2 = 0;
    for (size_t i = 0; i < size; i++) {
        s1 = (s1 + data[i]) % 65521;
        s2 = (s2 + s1) % 65521;
    }
    const uint32_t adler = (s2 << 16) | s1;
    for (int i = 3; i >= 0; i--) out.push_back(static_cast<uint8_t>(adler >> (8 * i)));
    return out;
}

// LZO1X with one literal run and the end marker: valid for every LZO1X decompressor.
std::vector<uint8_t> lzoLiterals(const uint8_t* data, size_t size) {
    std::vector<uint8_t> out;
    if (size <= 238) {
        if (size > 0) out.push_back(static_cast<uint8_t>(size + 17));
    } else {
        // 0, then (size - 18) as runs of zero bytes (255 each) and a last byte of 1..255.
        size_t rest = size - 18;
        out.push_back(0);
        while (rest > 255) {
            out.push_back(0);
            rest -= 255;
        }
        out.push_back(static_cast<uint8_t>(rest));
    }
    out.insert(out.end(), data, data + size);
    out.push_back(0x11);
    out.push_back(0x00);
    out.push_back(0x00);
    return out;
}

namespace {

bool isGhostChunk(uint32_t id) {
    return (id & 0xFFFFF000u) == 0x03092000u || (id & 0xFFFFF000u) == 0x2401B000u || id == 0xFACADE01u;
}

// The input events chunk from its data (after the id and a skippable size): its entries' count and
// where the chunk ends, checked by what must follow (strings, numbers, the next chunk's id).
bool parseEvents(const std::vector<uint8_t>& body, size_t at, bool withVersion, size_t& countAt, uint32_t& count) {
    const auto has = [&](size_t n) { return at + n <= body.size(); };
    if (!has(12)) return false;
    const uint32_t duration = rd32(&body[at]);
    if (duration == 0) {
        countAt = 0;
        count = 0;
        return true;
    }
    // duration, u32, the names' count
    at += 12;
    const uint32_t names = rd32(&body[at - 4]);
    if (names == 0 || names > 64) return false;
    if (withVersion) {
        if (!has(4) || rd32(&body[at]) != 3) return false;
        at += 4;
    }
    for (uint32_t i = 0; i < names; i++) {
        if (!has(4)) return false;
        const uint32_t id = rd32(&body[at]);
        at += 4;
        if (id == 0xFFFFFFFFu) continue;
        if (((id & 0xC0000000u) && !(id & 0x3FFFFFFFu)) || id == 0) {
            if (!has(4)) return false;
            const uint32_t len = rd32(&body[at]);
            if (len == 0 || len > 128 || !has(4 + len)) return false;
            at += 4 + len;
        }
    }
    if (!has(8)) return false;
    count = rd32(&body[at]);
    countAt = at;
    if (count > 1000000 || !has(8 + static_cast<size_t>(count) * 9)) return false;
    at += 8;
    uint32_t previous = 0;
    for (uint32_t i = 0; i < count; i++) {
        const uint32_t time = rd32(&body[at + static_cast<size_t>(i) * 9]);
        const uint8_t name = body[at + static_cast<size_t>(i) * 9 + 4];
        if (name >= names || time < previous) return false;
        previous = time;
    }
    at += static_cast<size_t>(count) * 9;
    // game version, exe checksum, OS, CPU, race settings XML, u32; then the next chunk.
    for (int part = 0; part < 6; part++) {
        if (!has(4)) return false;
        if (part == 0 || part == 4) {
            const uint32_t len = rd32(&body[at]);
            if (len > 65536 || !has(4 + len)) return false;
            at += 4 + len;
        } else {
            at += 4;
        }
    }
    return has(4) && isGhostChunk(rd32(&body[at]));
}

} // namespace

bool parseReplay(const std::vector<uint8_t>& file, ReplayParts& out, std::string& error) {
    out = ReplayParts();
    out.file = file;
    if (file.size() < 40 || memcmp(file.data(), "GBX", 3) != 0) return error = "not a GBX file", false;
    if (rd16(&file[3]) != 6) return error = "GBX version " + std::to_string(rd16(&file[3])) + ", only 6 is known", false;
    if (file[5] != 'B' || file[7] != 'C') return error = "not a binary GBX with a compressed body", false;
    const uint32_t cls = rd32(&file[9]);
    if (cls != 0x03093000u && cls != 0x2407E000u && cls != 0x2403F000u) return error = "not a replay", false;
    const size_t userData = rd32(&file[13]);
    size_t at = 17 + userData;
    if (at + 16 > file.size()) return error = "header cut short", false;
    if (rd32(&file[at + 4]) != 0) return error = "the replay references other files (not supported)", false;
    out.bodySizeAt = at + 8;
    const uint32_t size = rd32(&file[out.bodySizeAt]), packed = rd32(&file[out.bodySizeAt + 4]);
    if (size > (256u << 20) || out.bodySizeAt + 8 + packed != file.size()) return error = "body sizes do not fit the file", false;
    out.body.resize(size);
    if (!lzoDecompress(&file[out.bodySizeAt + 8], packed, out.body.data(), size)) return error = "body does not decompress", false;

    Replay info;
    std::string why;
    if (!misc::parseReplay(file, true, info, why)) return error = "replay unreadable: " + why, false;
    out.raceTime = info.raceTime;
    out.mapUid = info.mapUid;

    const std::vector<uint8_t>& body = out.body;
    int found = 0;
    for (size_t i = 0; i + 16 <= body.size(); i++) {
        if (rd32(&body[i]) != kGhostRecord) continue;
        size_t p = i + 4;
        if (rd32(&body[p]) == kSkip) p += 8;
        if (p + 10 > body.size()) continue;
        const uint32_t us = rd32(&body[p]), cs = rd32(&body[p + 4]);
        if (us == 0 || us > (64u << 20) || cs < 3 || cs > body.size() - p - 8 || body[p + 8] != 0x78) continue;
        std::vector<unsigned char> blob;
        if (!image::inflateRaw(&body[p + 10], cs - 2, us, blob) || blob.size() < 36) continue;
        found++;
        out.ghostAt = p;
        out.ghostEnd = p + 8 + cs;
        for (int k = 0; k < 6; k++) out.head[k] = rd32(&blob[static_cast<size_t>(k) * 4]);
        const size_t states = out.head[5];
        if (out.head[0] != kCarRecord || out.head[4] != kQualityReplay || 24 + states + 12 != blob.size())
            return error = "the ghost's samples are not the car's replay samples this tool knows", false;
        const uint32_t count = rd32(&blob[24 + states]), first = rd32(&blob[28 + states]), each = rd32(&blob[32 + states]);
        if (first != 0 || each != kSampleSize || static_cast<size_t>(count) * kSampleSize != states)
            return error = "the ghost's samples are not " + std::to_string(kSampleSize) + " bytes each", false;
        out.samples.resize(count);
        for (uint32_t k = 0; k < count; k++) memcpy(out.samples[k].b, &blob[24 + static_cast<size_t>(k) * kSampleSize], kSampleSize);
    }
    if (found != 1) return error = found ? "more than one ghost (not supported)" : "no ghost samples found", false;
    if (out.head[3] == 0 || out.head[3] > 1000) return error = "odd sample period", false;

    int events = 0;
    for (size_t i = 0; i + 16 <= body.size(); i++) {
        if (rd32(&body[i]) != kGhostEvents) continue;
        size_t p = i + 4, sizeAt = 0;
        if (rd32(&body[p]) == kSkip) {
            sizeAt = p + 4;
            p += 8;
        }
        size_t countAt = 0;
        uint32_t count = 0;
        if (parseEvents(body, p, false, countAt, count) || parseEvents(body, p, true, countAt, count)) {
            events++;
            out.eventsCountAt = countAt;
            out.eventCount = count;
            out.eventsSizeAt = sizeAt;
        }
    }
    if (events != 1) return error = events ? "more than one input events chunk" : "no input events found (the run cannot be re-simulated)", false;
    if (out.eventsCountAt && out.eventsCountAt < out.ghostEnd) return error = "input events before the ghost's samples (not supported)", false;
    return true;
}

bool writeCopy(const ReplayParts& in, const std::vector<Sample>& samples, int periodMs, std::vector<uint8_t>& out, std::string& error) {
    if (samples.empty() || periodMs <= 0) return error = "no samples", false;
    // The ghost's record: the same head with the new period and size, the samples, their offsets.
    std::vector<uint8_t> blob;
    uint32_t head[6];
    memcpy(head, in.head, sizeof(head));
    head[3] = static_cast<uint32_t>(periodMs);
    head[5] = static_cast<uint32_t>(samples.size() * kSampleSize);
    for (uint32_t v : head) put32(blob, v);
    for (const Sample& s : samples) blob.insert(blob.end(), s.b, s.b + kSampleSize);
    put32(blob, static_cast<uint32_t>(samples.size()));
    put32(blob, 0);
    put32(blob, kSampleSize);
    const std::vector<uint8_t> packed = zlibStored(blob.data(), blob.size());
    std::vector<uint8_t> ghost;
    put32(ghost, static_cast<uint32_t>(blob.size()));
    put32(ghost, static_cast<uint32_t>(packed.size()));
    ghost.insert(ghost.end(), packed.begin(), packed.end());

    const std::vector<uint8_t>& body = in.body;
    std::vector<uint8_t> nb(body.begin(), body.begin() + static_cast<ptrdiff_t>(in.ghostAt));
    // A skippable ghost record chunk: its size follows the new data.
    if (in.ghostAt >= 8 && rd32(&body[in.ghostAt - 8]) == kSkip) {
        const int64_t size = static_cast<int64_t>(rd32(&body[in.ghostAt - 4])) + static_cast<int64_t>(ghost.size()) -
                             static_cast<int64_t>(in.ghostEnd - in.ghostAt);
        wr32(&nb[in.ghostAt - 4], static_cast<uint32_t>(size));
    }
    nb.insert(nb.end(), ghost.begin(), ghost.end());
    if (in.eventsCountAt) {
        const size_t shift = nb.size() - in.ghostEnd; // as an offset change (may wrap: unsigned arithmetic)
        nb.insert(nb.end(), body.begin() + static_cast<ptrdiff_t>(in.ghostEnd), body.begin() + static_cast<ptrdiff_t>(in.eventsCountAt));
        // No input events: the count 0, the u32 after it, the rest of the chunk as it was.
        put32(nb, 0);
        put32(nb, rd32(&body[in.eventsCountAt + 4]));
        const size_t removed = static_cast<size_t>(in.eventCount) * 9;
        nb.insert(nb.end(), body.begin() + static_cast<ptrdiff_t>(in.eventsCountAt + 8 + removed), body.end());
        if (in.eventsSizeAt) {
            const size_t at = in.eventsSizeAt + shift;
            wr32(&nb[at], rd32(&nb[at]) - static_cast<uint32_t>(removed));
        }
    } else {
        nb.insert(nb.end(), body.begin() + static_cast<ptrdiff_t>(in.ghostEnd), body.end());
    }

    out.assign(in.file.begin(), in.file.begin() + static_cast<ptrdiff_t>(in.bodySizeAt));
    // The header's XML: validable="0" (same length, nothing else moves).
    const size_t userData = rd32(&out[13]);
    const char* key = "validable=\"1\"";
    const size_t keyLen = strlen(key);
    bool marked = false;
    for (size_t i = 17; i + keyLen <= 17 + userData && i + keyLen <= out.size(); i++) {
        if (memcmp(&out[i], key, keyLen) == 0) {
            out[i + keyLen - 2] = '0';
            marked = true;
        }
    }
    (void)marked; // older replays have no such attribute
    const std::vector<uint8_t> lzo = lzoLiterals(nb.data(), nb.size());
    put32(out, static_cast<uint32_t>(nb.size()));
    put32(out, static_cast<uint32_t>(lzo.size()));
    out.insert(out.end(), lzo.begin(), lzo.end());
    return true;
}

std::wstring copyPath(const std::wstring& original, const std::wstring& outDir) {
    const size_t slash = original.find_last_of(L"\\/");
    std::wstring dir = slash == std::wstring::npos ? std::wstring() : original.substr(0, slash + 1);
    std::wstring name = slash == std::wstring::npos ? original : original.substr(slash + 1);
    if (!outDir.empty()) {
        dir = outDir;
        if (dir.back() != L'\\' && dir.back() != L'/') dir += L'\\';
    }
    const wchar_t* ext = L".replay.gbx";
    const size_t extLen = wcslen(ext);
    std::wstring stem = name;
    if (name.size() > extLen && _wcsicmp(name.c_str() + name.size() - extLen, ext) == 0) {
        stem = name.substr(0, name.size() - extLen);
    } else if (name.size() > 4 && _wcsicmp(name.c_str() + name.size() - 4, L".gbx") == 0) {
        stem = name.substr(0, name.size() - 4);
    }
    for (int n = 1; n < 1000; n++) {
        const std::wstring path = dir + stem + (n == 1 ? L" (TMVS smooth)" : L" (TMVS smooth " + std::to_wstring(n) + L")") + L".Replay.Gbx";
        FILE* f = _wfopen(path.c_str(), L"rb");
        if (!f) return path;
        fclose(f);
    }
    return std::wstring();
}

} // namespace smooth
} // namespace misc
} // namespace tmshaders
