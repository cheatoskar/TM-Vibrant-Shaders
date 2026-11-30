#pragma once
// Who really made a draw: our draw detour sees its return address, which is another mod's code when that mod
// hooked the same Direct3D function after us (its detour calls ours). My log 2026-11-30 18:23: with KimMod,
// CenterSpeed and performance.dll hooked in front, every game draw was taken for another mod's, and every path
// that skips other mods' draws (the player's car, the material classes, the car's depth copy, TAA's mask) went
// quiet. The words just above our return address on the stack hold the callers' return addresses: a return
// address into the game's code a few words up means the mod only passed the game's draw through.
#include <cstdint>

namespace callerscan {

// The index of the first word in words[0..count) that is a return address into [codeBegin, codeEnd), -1 if
// none. isReturn says whether the bytes before an address are a call (an address in the code that isn't one
// is data: a vtable, a string).
template <typename IsReturn>
int firstReturnInto(const uintptr_t* words, int count, uintptr_t codeBegin, uintptr_t codeEnd, IsReturn isReturn) {
    for (int i = 0; i < count; i++) {
        const uintptr_t v = words[i];
        if (v >= codeBegin + 8 && v < codeEnd && isReturn(v)) return i;
    }
    return -1;
}

// The bytes before a return address: call rel32 (E8), call r/m32 (FF /2: 2, 3, 6 or 7 bytes).
inline bool callBefore(const unsigned char* at) {
    if (at[-5] == 0xE8) return true;
    if (at[-2] == 0xFF && (at[-1] & 0x38) == 0x10) return true;
    if (at[-3] == 0xFF && (at[-2] & 0x38) == 0x10) return true;
    if (at[-6] == 0xFF && (at[-5] & 0x38) == 0x10) return true;
    if (at[-7] == 0xFF && (at[-6] & 0x38) == 0x10) return true;
    return false;
}

} // namespace callerscan
