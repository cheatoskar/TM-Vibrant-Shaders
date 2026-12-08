#include "shaderpatch.h"
#include <algorithm>
#include <cstring>

namespace tmshaders {
namespace shaderpatch {

namespace {

constexpr DWORD kEnd = 0x0000FFFF;
constexpr DWORD kComment = 0xFFFE;
constexpr DWORD kOpMov = 1, kOpDcl = 31, kOpDefB = 47, kOpDefI = 48, kOpDef = 81;
constexpr DWORD kTypeTemp = 0, kTypeColorOut = 8;
constexpr DWORD kSaturate = 1u << 20, kPartialPrecision = 2u << 20;
// ps_2_0 guarantees 12 temporaries (r0-r11); ps_2_x cards have at least as many.
constexpr DWORD kTemps = 12;

DWORD registerType(DWORD param) {
    return ((param >> 28) & 0x7) | ((param >> 8) & 0x18);
}

DWORD registerNumber(DWORD param) {
    return param & 0x7FF;
}

// A parameter token with the register type and number replaced.
DWORD withRegister(DWORD param, DWORD type, DWORD number) {
    param &= ~(0x7u << 28) & ~(0x3u << 11) & ~0x7FFu;
    return param | ((type & 0x7) << 28) | ((type & 0x18) << 8) | (number & 0x7FF);
}

} // namespace

bool containsText(const std::vector<DWORD>& code, const char* text) {
    const char* bytes = reinterpret_cast<const char*>(code.data());
    const char* end = bytes + code.size() * sizeof(DWORD);
    const size_t length = strlen(text);
    return length > 0 && std::search(bytes, end, text, text + length) != end;
}

bool saturateColourOutput(std::vector<DWORD>& code) {
    if (code.size() < 2 || (code[0] & 0xFFFF0000u) != 0xFFFF0000u || ((code[0] >> 8) & 0xFF) < 2) return false;
    // First pass: the highest temp register used anywhere, the writes to oC0 and where the end token is.
    std::vector<size_t> writes;
    DWORD maxTemp = 0;
    bool anyTemp = false;
    size_t endAt = 0;
    for (size_t i = 1; i < code.size();) {
        const DWORD token = code[i];
        if (token == kEnd) {
            endAt = i;
            break;
        }
        const DWORD opcode = token & 0xFFFF;
        if (opcode == kComment) {
            i += 1 + ((token >> 16) & 0x7FFF);
            continue;
        }
        const DWORD length = (token >> 24) & 0x0F;
        if (i + length >= code.size()) return false;
        if (opcode != kOpDef && opcode != kOpDefI && opcode != kOpDefB) {
            // dcl: its first parameter is the usage, the register is the second.
            for (DWORD k = opcode == kOpDcl ? 2 : 1; k <= length; k++) {
                const DWORD param = code[i + k];
                if (!(param & 0x80000000u)) continue;
                if (registerType(param) == kTypeTemp) {
                    maxTemp = std::max(maxTemp, registerNumber(param));
                    anyTemp = true;
                }
            }
            if (length >= 1 && opcode != kOpDcl && registerType(code[i + 1]) == kTypeColorOut && registerNumber(code[i + 1]) == 0)
                writes.push_back(i + 1);
        }
        i += 1 + length;
    }
    if (!endAt || writes.empty()) return false;
    const DWORD temp = anyTemp ? maxTemp + 1 : 0;
    if (temp >= kTemps) return false;
    // Every write to oC0 goes to the free temp instead (write mask and modifiers kept).
    DWORD precision = 0;
    for (size_t at : writes) {
        precision |= code[at] & kPartialPrecision;
        code[at] = withRegister(code[at], kTypeTemp, temp);
    }
    // Before the end: mov_sat rN, rN; mov oC0, rN (all four components, no swizzle).
    const DWORD tempDst = 0x80000000u | (0xFu << 16) | (temp & 0x7FF);
    const DWORD tempSrc = 0x80000000u | (0xE4u << 16) | (temp & 0x7FF);
    const DWORD colorDst = withRegister(0x80000000u | (0xFu << 16), kTypeColorOut, 0) | precision;
    const DWORD movToken = (2u << 24) | kOpMov;
    const DWORD tail[] = {movToken, tempDst | kSaturate | precision, tempSrc, movToken, colorDst, tempSrc};
    code.insert(code.begin() + static_cast<std::ptrdiff_t>(endAt), std::begin(tail), std::end(tail));
    return true;
}

} // namespace shaderpatch
} // namespace tmshaders
