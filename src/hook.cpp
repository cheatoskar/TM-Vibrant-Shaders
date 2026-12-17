#include "hook.h"
#include "inlinehook.h"
#include "devicechain.h"
#include "gameshaders.h"
#include "proxy.h"
#include "tracer.h"
#include "overlay.h"
#include "config.h"
#include "depth.h"
#include "log.h"
#include "gfx.h"
#include "perfcpu.h"
#include <string>
#include <windows.h>
#include <d3d9.h>
#include <cstdint>
#include <cstring>
#include <algorithm>
#include <cstddef>
#include <cwchar>
#include <intrin.h>
#include "callerscan.h"
#include <vector>

#pragma comment(lib, "d3d9.lib")

namespace tmshaders {
namespace hook {
namespace {

// IDirect3DDevice9 vtable slots.
enum Slot : int {
    kTestCooperativeLevel = 3,
    kReset = 16,
    kPresent = 17,
    kCreateTexture = 23,
    kCreateVolumeTexture = 24,
    kCreateCubeTexture = 25,
    kCreateVertexBuffer = 26,
    kCreateIndexBuffer = 27,
    kCreateRenderTarget = 28,
    kCreateDepthStencilSurface = 29,
    kStretchRect = 34,
    kSetRenderTarget = 37,
    kGetRenderTarget = 38,
    kSetDepthStencilSurface = 39,
    kBeginScene = 41,
    kEndScene = 42,
    kClear = 43,
    kSetTransform = 44,
    kSetViewport = 47,
    kGetViewport = 48,
    kSetLight = 51,
    kLightEnable = 53,
    kSetTexture = 65,
    kSetScissorRect = 75,
    kGetScissorRect = 76,
    kDrawPrimitive = 81,
    kDrawIndexedPrimitive = 82,
    kDrawPrimitiveUP = 83,
    kDrawIndexedPrimitiveUP = 84,
    kSetVertexShader = 92,
    kSetVertexShaderConstantF = 94,
    kCreatePixelShader = 106,
    kSetPixelShader = 107,
    kSetPixelShaderConstantF = 109,
    kSlotCount = 119
};

// How the device methods are hooked. Inline (a jump at each method's first bytes, inlinehook.h):
// the device's method table can be rewritten under us (with CenterSpeed loaded, all of the game's
// device table held d3d9's own functions again after the first frame: no Present, no keys, no
// effects), the code of the methods stays. A method whose first bytes can't be moved falls back to
// its vtable slot, and that slot is written again when the table is found rewritten (diagFrame).
//
// Per slot, every method address hooked (one, unless devices with different method tables came
// along), with the trampoline that calls on into it.
struct SlotHooks {
    static constexpr int kMax = 4;
    inlinehook::Hook hooks[kMax];
    int count = 0;
};
SlotHooks g_slots[kSlotCount];
bool g_inline = false;               // at least one method hooked inline
void** g_vtable = nullptr;           // the game device's table (vtable fallback slots are written there)
bool g_vtableSlot[kSlotCount] = {};  // this slot is hooked through g_vtable
void* g_tableOriginal[kSlotCount] = {}; // what such a slot held before us
void* g_original[kSlotCount] = {};   // what the game's device calls on into (trampoline or the table's old pointer)
DeviceCallbacks g_callbacks;
int g_internal = 0;
IDirect3DDevice9* g_device = nullptr; // the game's device, for the memory report
// The device the game created (null until then). Other devices (another mod's helper device,
// CenterSpeed's dummy, Twinkie's) run into the same hooked code: they pass through untouched.
IDirect3DDevice9* g_gameDevice = nullptr;
bool foreignDevice(IDirect3DDevice9* device) { return g_gameDevice && device != g_gameDevice; }
// Hosted by Horizon Host (TMVS 2.0 modules, installHosted): the host's Direct3D hook owns CreateDevice,
// Present and Reset and calls the hosted* functions; Reset and Present are not hooked here.
bool g_hosted = false;

// Between the host's pre_present (our Present) and its post_present the host draws its own interface
// on the game's device. Those draws reached the callbacks as the game's: the material tagging, the
// casters' recording, the overlap bias and the hidden car looked at Horizon's menu. Only armed when the
// host calls post_present (g_hostPostPresent), else it would never be lowered again.
bool g_hostPostPresent = false;
bool g_hostDrawing = false;
volatile long g_hostDraws = 0;

// A call of the game's own (not the plugin's, not another device's, not the host's interface): the
// callbacks see it.
bool gameCall(IDirect3DDevice9* device) { return g_internal == 0 && !g_hostDrawing && !foreignDevice(device); }
bool g_redrawForOtherMods = false;

// What this device's call continues into: the trampoline of the method its table points to (when
// one slot has more than one), else the game device's.
void* originalFor(IDirect3DDevice9* device, Slot slot) {
    const SlotHooks& s = g_slots[slot];
    if (s.count > 1) {
        void** table = *reinterpret_cast<void***>(device);
        for (int i = 0; i < s.count; i++) {
            if (s.hooks[i].function == table[slot]) return s.hooks[i].trampoline;
        }
    }
    return g_original[slot];
}

// --- Hook diagnostics ("hook diag:" in the log) -------------------------------
// teout's hang with CenterSpeed (kiero + MinHook inline hooks): after the first frame no Present,
// no lost device and no Reset reached our detours any more. Either the game's thread blocks in
// the Present chain, or its calls go around our vtable entries. Logging only: nothing is re-patched.

// Reads memory that may be gone (another mod's code, a freed table) without crashing.
bool readPointer(const void* address, void** out) {
    __try {
        *out = *static_cast<void* const*>(address);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool readByte(const void* address, unsigned char* out) {
    __try {
        *out = *static_cast<const unsigned char*>(address);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// "d3d9.dll+0x1234" for an address in a module, else the kind of memory ("heap/private").
void describeAddress(const void* address, char* out, size_t size) {
    HMODULE module = nullptr;
    if (address && GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                      static_cast<LPCWSTR>(address), &module) &&
        module) {
        char path[MAX_PATH] = {};
        GetModuleFileNameA(module, path, MAX_PATH);
        const char* name = strrchr(path, '\\');
        name = name ? name + 1 : path;
        snprintf(out, size, "%s+0x%lx", name,
                 static_cast<unsigned long>(reinterpret_cast<uintptr_t>(address) - reinterpret_cast<uintptr_t>(module)));
        return;
    }
    MEMORY_BASIC_INFORMATION info{};
    if (address && VirtualQuery(address, &info, sizeof(info)) == sizeof(info) && info.State == MEM_COMMIT) {
        snprintf(out, size, "%p (%s, no module)", address,
                 info.Type == MEM_PRIVATE ? "heap/private" : info.Type == MEM_MAPPED ? "mapped" : "image");
        return;
    }
    snprintf(out, size, "%p (not readable)", address);
}

// A pointer with its first code byte: E9 (jmp) or FF 25 (jmp [ ]) there is someone's inline hook.
void describeCode(const void* address, char* out, size_t size) {
    char where[160];
    describeAddress(address, where, sizeof(where));
    unsigned char first = 0;
    if (readByte(address, &first)) {
        snprintf(out, size, "%s first byte %02X%s", where, first, first == 0xE9 || first == 0xFF ? " (a jump: hooked inline?)" : "");
    } else {
        snprintf(out, size, "%s (code not readable)", where);
    }
}

// Presents of the game's device that reached presentDetour (counted at its entry).
volatile LONG g_diagPresents = 0;

// At most a few diagnostic lines a minute, so a broken state can't flood the log.
bool diagLineAllowed() {
    static DWORD s_windowStart = 0;
    static int s_lines = 0;
    const DWORD now = GetTickCount();
    if (now - s_windowStart > 60000) {
        s_windowStart = now;
        s_lines = 0;
    }
    return ++s_lines <= 4;
}

// The game's draw calls: how many per frame, and how many with software vertex processing
// (the device is a mixed one): is the CPU side of the game worth working on? Logged twice,
// after about 1000 and 10000 frames, then no longer counted.
struct DrawStats {
    unsigned frames = 0;
    unsigned draws = 0;
    unsigned software = 0;
    unsigned primitives = 0;
} g_drawStats;
bool g_countDraws = true;

void countDraw(IDirect3DDevice9* device, UINT primitives) {
    if (g_hostDrawing && g_internal == 0) InterlockedIncrement(&g_hostDraws);
    if (!g_countDraws || !gameCall(device)) return;
    g_drawStats.draws++;
    g_drawStats.primitives += primitives;
    if (device->GetSoftwareVertexProcessing()) g_drawStats.software++;
}

void drawStatsFrame() {
    if (!g_countDraws || ++g_drawStats.frames % 1000 != 0) return;
    const DrawStats& d = g_drawStats;
    TMVS_LOG("draws: %.0f per frame, %.0f%% with software vertex processing, %.0f primitives per frame (%u frames)",
             static_cast<double>(d.draws) / d.frames, d.draws ? 100.0 * d.software / d.draws : 0.0, static_cast<double>(d.primitives) / d.frames,
             d.frames);
    if (d.frames >= 10000) g_countDraws = false;
}

template <typename Fn>
Fn original(IDirect3DDevice9* device, Slot slot) {
    return reinterpret_cast<Fn>(originalFor(device, slot));
}

// Our own draws again (the MSAA depth copy, the ghost's colour) straight into d3d9's draw functions, past
// every other mod's hook: CenterSpeed's hook behind ours handles the car's draws its own way, and in our
// copy into the readable depth the car's shell went missing with it on (captures 295-364: the grate under the
// car through the side pods and the wing; with CenterSpeed off the car was solid). The function's first
// instructions as d3d9.dll has them on disk (they are overwritten by the hooks' jumps in memory), then a jump
// on into the function. Only short, position-independent instructions (the usual mov edi,edi / push ebp /
// mov ebp,esp); anything else: none, the copy goes through the hooks as before.
void* g_bare[kSlotCount] = {};
bool g_bareTried[kSlotCount] = {};
bool g_bareRedraws = true;

// `size` bytes of a module's file at an RVA (through its section table). False when the RVA lies in no section.
bool readFileCode(const wchar_t* path, uintptr_t rva, unsigned char* out, size_t size, uintptr_t* imageBase = nullptr) {
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    auto readAt = [file](DWORD offset, void* to, DWORD bytes) {
        OVERLAPPED at{};
        at.Offset = offset;
        DWORD got = 0;
        return ReadFile(file, to, bytes, &got, &at) && got == bytes;
    };
    bool ok = false;
    IMAGE_DOS_HEADER dos{};
    IMAGE_NT_HEADERS32 nt{};
    if (readAt(0, &dos, sizeof(dos)) && dos.e_magic == IMAGE_DOS_SIGNATURE && readAt(static_cast<DWORD>(dos.e_lfanew), &nt, sizeof(nt)) &&
        nt.Signature == IMAGE_NT_SIGNATURE) {
        if (imageBase) *imageBase = nt.OptionalHeader.ImageBase;
        const DWORD sections = static_cast<DWORD>(dos.e_lfanew) + offsetof(IMAGE_NT_HEADERS32, OptionalHeader) + nt.FileHeader.SizeOfOptionalHeader;
        for (WORD i = 0; i < nt.FileHeader.NumberOfSections && !ok; i++) {
            IMAGE_SECTION_HEADER section{};
            if (!readAt(sections + i * sizeof(section), &section, sizeof(section))) break;
            const DWORD extent = std::max(section.Misc.VirtualSize, section.SizeOfRawData);
            if (rva >= section.VirtualAddress && rva + size <= section.VirtualAddress + extent)
                ok = readAt(section.PointerToRawData + static_cast<DWORD>(rva - section.VirtualAddress), out, static_cast<DWORD>(size));
        }
    }
    CloseHandle(file);
    return ok;
}

void* bareTrampoline(void* function, char* why, size_t whySize) {
    HMODULE module = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<LPCWSTR>(function), &module) ||
        !module) {
        strcpy_s(why, whySize, "not in a module");
        return nullptr;
    }
    wchar_t path[MAX_PATH] = {};
    GetModuleFileNameW(module, path, MAX_PATH);
    const wchar_t* name = wcsrchr(path, L'\\');
    if (_wcsicmp(name ? name + 1 : path, L"d3d9.dll") != 0) {
        sprintf_s(why, whySize, "not d3d9.dll's code (%ls)", path);
        return nullptr;
    }
    // The file itself, by its section table: LoadLibraryEx(... AS_IMAGE_RESOURCE) handed back the loaded module
    // (my log 2026-11-30 20:25: "E9 AB 54 94 00", the hooks' jump, not d3d9's bytes).
    const uintptr_t rva = reinterpret_cast<uintptr_t>(function) - reinterpret_cast<uintptr_t>(module);
    unsigned char code[16] = {};
    if (!readFileCode(path, rva, code, sizeof(code))) {
        sprintf_s(why, whySize, "%ls could not be read from disk", path);
        return nullptr;
    }
    size_t covered = 0;
    while (covered < 5) {
        const unsigned char* at = code + covered;
        const size_t length = inlinehook::instructionLength(at);
        const unsigned char op = at[0];
        const bool relative = op == 0xE8 || op == 0xE9 || op == 0xEB || (op >= 0x70 && op <= 0x7F) || op == 0xC2 || op == 0xC3 ||
                              (op == 0x0F && at[1] >= 0x80 && at[1] <= 0x8F);
        if (!length || length > 3 || relative) {
            sprintf_s(why, whySize, "its first instructions on disk can't be moved (%02X %02X %02X %02X %02X)", code[0], code[1], code[2], code[3], code[4]);
            return nullptr;
        }
        covered += length;
    }
    auto* trampoline = static_cast<unsigned char*>(VirtualAlloc(nullptr, 32, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!trampoline) {
        strcpy_s(why, whySize, "no memory");
        return nullptr;
    }
    memcpy(trampoline, code, covered);
    trampoline[covered] = 0xE9;
    const int32_t rel = static_cast<int32_t>(reinterpret_cast<intptr_t>(function) + static_cast<intptr_t>(covered) -
                                             reinterpret_cast<intptr_t>(trampoline + covered + 5));
    memcpy(trampoline + covered + 1, &rel, 4);
    FlushInstructionCache(GetCurrentProcess(), trampoline, 32);
    sprintf_s(why, whySize, "%ls+0x%llx, %zu bytes (%02X %02X %02X %02X %02X)", path, static_cast<unsigned long long>(rva), covered, code[0], code[1],
              code[2], code[3], code[4]);
    return trampoline;
}

// --- A second hook at d3d9 + 5 (DrawPrimitive, DrawIndexedPrimitive) --------------------------------------
// Right after d3d9's hotpatch prologue (8B FF 55 8B EC; only where the file has it and the bytes after it are as
// on disk, its own addresses moved by the load): every call reaches it, after every mod's hook. LateCopy (below)
// makes the copy into the readable depth there. The entry scope tells the calls through our entry detour.
thread_local int t_entryDepth = 0;
thread_local bool t_bodyCopy = false;
struct EntryScope {
    EntryScope() { ++t_entryDepth; }
    ~EntryScope() { --t_entryDepth; }
};
void* g_bodyResume[2] = {};
bool g_bodyTried[2] = {};
unsigned char* g_bodySite[2] = {};
unsigned char g_bodySaved[2][16] = {};
size_t g_bodySize[2] = {};

template <typename Fn>
Fn redrawTarget(IDirect3DDevice9* device, Slot slot);

// --- The copy into the readable depth made at d3d9 + 5 ([Debug] LateCopy) -------------------------------
// My session 2026-11-30 21:47 (car20): nothing reached d3d9 past our entry hook, yet the car stayed see-through
// with CenterSpeed. Its hook runs after ours (behind our entry jump) and can change the device's state before
// it calls d3d9; our copy, made after the whole chain returned, then draws with the state it left behind, not
// the one the real draw had. With LateCopy the entry detour only notes the draw (its arguments); the second hook
// at d3d9 + 5 makes the copy for the call with those arguments, with the state every mod set, just before d3d9's
// own body runs. When no such call comes (no second hook, or the mod behind ours skipped the draw) the entry
// detour copies as before.
struct LatePending {
    bool armed = false;
    bool done = false;
    int which = 0;
    uintptr_t args[6] = {};
};
thread_local LatePending t_late;
bool g_lateMode = true;
unsigned g_lateCopies = 0, g_lateFallbacks = 0;

class LateScope {
public:
    LateScope(bool want, int which, std::initializer_list<uintptr_t> args) : saved_(t_late) {
        t_late = LatePending();
        t_late.armed = want && g_lateMode && g_bodyResume[which] != nullptr;
        t_late.which = which;
        size_t i = 0;
        for (uintptr_t a : args) t_late.args[i++] = a;
    }
    ~LateScope() { t_late = saved_; }
    // True: the copy was made at d3d9 + 5 (none left to make here). Disarmed either way, so our own redraws
    // below don't trigger it.
    bool finish() {
        const bool done = t_late.done;
        if (t_late.armed && !done) g_lateFallbacks++;
        t_late.armed = false;
        static DWORD s_since = 0;
        static int s_lines = 0;
        const DWORD now = GetTickCount();
        if (!s_since) s_since = now;
        if (now - s_since >= 5000 && (g_lateCopies || g_lateFallbacks)) {
            if (s_lines < 12) {
                s_lines++;
                TMVS_LOG("hook: LateCopy in 5 s: %u draws copied at d3d9 + 5, %u after the call (no matching d3d9 call reached)", g_lateCopies,
                         g_lateFallbacks);
            }
            g_lateCopies = g_lateFallbacks = 0;
            s_since = now;
        }
        return done;
    }

private:
    LatePending saved_;
};


void redrawAt(IDirect3DDevice9* device, uintptr_t frame, int which) {
    const uintptr_t* a = reinterpret_cast<const uintptr_t*>(frame + 8);
    if (which == 1) {
        redrawTarget<HRESULT(APIENTRY*)(IDirect3DDevice9*, D3DPRIMITIVETYPE, INT, UINT, UINT, UINT, UINT)>(device, kDrawIndexedPrimitive)(
            device, static_cast<D3DPRIMITIVETYPE>(a[1]), static_cast<INT>(a[2]), static_cast<UINT>(a[3]), static_cast<UINT>(a[4]),
            static_cast<UINT>(a[5]), static_cast<UINT>(a[6]));
    } else {
        redrawTarget<HRESULT(APIENTRY*)(IDirect3DDevice9*, D3DPRIMITIVETYPE, UINT, UINT)>(device, kDrawPrimitive)(
            device, static_cast<D3DPRIMITIVETYPE>(a[1]), static_cast<UINT>(a[2]), static_cast<UINT>(a[3]));
    }
}

extern "C" void __cdecl bodyNotice(uintptr_t frame, int which) {
    if (t_bodyCopy) return;
    IDirect3DDevice9* device = *reinterpret_cast<IDirect3DDevice9**>(frame + 8);
    if (t_entryDepth > 0) {
        // LateCopy: the call our entry detour noted, with the state as it reaches d3d9. Calls past our entry
        // detour (none seen in my tests, CenterSpeed's included) are left alone.
        if (!t_late.armed || t_late.done || t_late.which != which) return;
        const uintptr_t* a = reinterpret_cast<const uintptr_t*>(frame + 12);
        for (int i = 0; i < (which ? 6 : 3); i++) {
            if (a[i] != t_late.args[i]) return;
        }
        t_late.done = true;
        t_bodyCopy = true;
        if (g_callbacks.lateDraw) g_callbacks.lateDraw(device, true);
        for (int pass = 0; pass < 2 && g_callbacks.redrawBegin && g_callbacks.redrawBegin(device); pass++) {
            InternalScope internal;
            redrawAt(device, frame, which);
            g_callbacks.redrawEnd(device);
        }
        if (g_callbacks.lateDraw) g_callbacks.lateDraw(device, false);
        t_bodyCopy = false;
        g_lateCopies++;
    }
}

__declspec(naked) void bodyStubDP() {
    __asm {
        pushad
        pushfd
        push 0
        push ebp
        call bodyNotice
        add esp, 8
        popfd
        popad
        jmp dword ptr [g_bodyResume]
    }
}

__declspec(naked) void bodyStubDIP() {
    __asm {
        pushad
        pushfd
        push 1
        push ebp
        call bodyNotice
        add esp, 8
        popfd
        popad
        jmp dword ptr [g_bodyResume + 4]
    }
}

// The hook at function + 5 (which: 0 DrawPrimitive, 1 DrawIndexedPrimitive). Logged either way.
const unsigned char kHotpatchPrologue[5] = {0x8B, 0xFF, 0x55, 0x8B, 0xEC};

void installBodyHook(void* function, int which) {
    if (g_bodyTried[which]) return;
    g_bodyTried[which] = true;
    char why[200] = "";
    auto* entry = static_cast<unsigned char*>(function);
    unsigned char disk[24] = {};
    wchar_t path[MAX_PATH] = {};
    HMODULE module = nullptr;
    bool ok = GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<LPCWSTR>(function), &module) &&
              module && GetModuleFileNameW(module, path, MAX_PATH);
    const uintptr_t rva = reinterpret_cast<uintptr_t>(function) - reinterpret_cast<uintptr_t>(module);
    uintptr_t fileBase = 0;
    if (ok) ok = readFileCode(path, rva, disk, sizeof(disk), &fileBase);
    const char* name = which ? "DrawIndexedPrimitive" : "DrawPrimitive";
    // The file's bytes as loaded: an absolute address in them (d3d9's own, e.g. its exception handler pushed in
    // the prologue) is moved by the load address (ASLR). My test 2026-11-30 21:21: that alone made car19 refuse.
    unsigned char loaded[24] = {};
    memcpy(loaded, disk, sizeof(loaded));
    const uint32_t delta = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(module) - fileBase);
    int relocated = 0;
    if (ok && delta) {
        for (size_t i = 5; i + 4 <= sizeof(loaded); i++) {
            uint32_t inFile = 0, inMemory = 0;
            memcpy(&inFile, disk + i, 4);
            memcpy(&inMemory, entry + i, 4);
            if (inMemory != inFile && inMemory == inFile + delta) {
                memcpy(loaded + i, entry + i, 4);
                relocated++;
                i += 3;
            }
        }
    }
    if (ok) {
        char inMemory[80] = "", inFile[80] = "";
        for (int i = 0; i < 21; i++) {
            sprintf_s(inMemory + i * 3, 4, "%02X ", entry[i]);
            sprintf_s(inFile + i * 3, 4, "%02X ", disk[i]);
        }
        char entryJump[160] = "no jump";
        if (entry[0] == 0xE9) {
            int32_t rel = 0;
            memcpy(&rel, entry + 1, 4);
            strcpy_s(entryJump, "a jump to ");
            describeAddress(entry + 5 + rel, entryJump + strlen(entryJump), sizeof(entryJump) - strlen(entryJump));
        }
        TMVS_LOG("hook: %s +0..+20 in memory: %s(at +0 %s) | in %ls: %s| loaded 0x%p, file base 0x%08X, %d address(es) after +5 moved by the load", name,
                 inMemory, entryJump, path, inFile, static_cast<void*>(module), static_cast<unsigned>(fileBase), relocated);
    }
    // Another hook's jump at function + 5 (E9 rel32 or FF 25 [address]): ours goes in front of it and goes on to
    // where it went.
    unsigned char* chainTo = nullptr;
    size_t chainSize = 0;
    if (ok && memcmp(disk, kHotpatchPrologue, 5) == 0) {
        if (entry[5] == 0xE9 && disk[5] != 0xE9) {
            int32_t rel = 0;
            memcpy(&rel, entry + 6, 4);
            chainTo = entry + 10 + rel;
            chainSize = 5;
        } else if (entry[5] == 0xFF && entry[6] == 0x25 && !(disk[5] == 0xFF && disk[6] == 0x25)) {
            unsigned char** slot = nullptr;
            memcpy(&slot, entry + 7, 4);
            if (!IsBadReadPtr(slot, 4)) chainTo = *slot;
            chainSize = 6;
        }
        if (chainTo) {
            char where[160];
            describeAddress(chainTo, where, sizeof(where));
            TMVS_LOG("hook: %s+5 is another hook's jump to %s: ours goes in front of it", name, where);
        }
    }
    if (!ok) strcpy_s(why, "the file could not be read");
    else if (memcmp(disk, kHotpatchPrologue, 5) != 0) strcpy_s(why, "no hotpatch prologue in the file");
    else if (!chainTo && memcmp(loaded + 5, entry + 5, sizeof(loaded) - 5) != 0) {
        int first = 5;
        while (first < static_cast<int>(sizeof(loaded)) && loaded[first] == entry[first]) first++;
        sprintf_s(why, "the bytes after the prologue differ from the file from +%d on (%02X in memory, %02X in the file) and are no jump", first, entry[first],
                  loaded[first]);
    }
    size_t covered = chainTo ? chainSize : 0;
    if (!why[0] && !chainTo) {
        while (covered < 5) {
            const unsigned char* at = entry + 5 + covered;
            const size_t length = inlinehook::instructionLength(at);
            const unsigned char op = at[0];
            const bool relative = op == 0xE8 || op == 0xE9 || op == 0xEB || (op >= 0x70 && op <= 0x7F) || op == 0xC2 || op == 0xC3 ||
                                  (op == 0x0F && at[1] >= 0x80 && at[1] <= 0x8F);
            if (!length || relative || covered + length > 15) {
                sprintf_s(why, "the instructions after the prologue can't be moved (%02X %02X %02X)", at[0], at[1], at[2]);
                break;
            }
            covered += length;
        }
    }
    if (!why[0]) {
        auto* resume = static_cast<unsigned char*>(VirtualAlloc(nullptr, 32, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
        if (!resume) {
            strcpy_s(why, "no memory");
        } else {
            // Chained: on to the other hook's target. Else d3d9's moved instructions, then back behind them.
            const unsigned char* from = chainTo ? chainTo : entry + 5 + covered;
            const size_t moved = chainTo ? 0 : covered;
            memcpy(resume, entry + 5, moved);
            resume[moved] = 0xE9;
            const int32_t back = static_cast<int32_t>(reinterpret_cast<intptr_t>(from) - reinterpret_cast<intptr_t>(resume + moved + 5));
            memcpy(resume + moved + 1, &back, 4);
            FlushInstructionCache(GetCurrentProcess(), resume, 32);
            g_bodyResume[which] = resume;
            unsigned char patch[16];
            memset(patch, 0x90, sizeof(patch));
            patch[0] = 0xE9;
            void* stub = which ? reinterpret_cast<void*>(&bodyStubDIP) : reinterpret_cast<void*>(&bodyStubDP);
            const int32_t to = static_cast<int32_t>(reinterpret_cast<intptr_t>(stub) - reinterpret_cast<intptr_t>(entry + 5 + 5));
            memcpy(patch + 1, &to, 4);
            DWORD old = 0;
            if (VirtualProtect(entry + 5, covered, PAGE_EXECUTE_READWRITE, &old)) {
                memcpy(g_bodySaved[which], entry + 5, covered);
                g_bodySite[which] = entry + 5;
                g_bodySize[which] = covered;
                memcpy(entry + 5, patch, covered);
                VirtualProtect(entry + 5, covered, old, &old);
                FlushInstructionCache(GetCurrentProcess(), entry + 5, covered);
            } else {
                strcpy_s(why, "the code could not be written");
                g_bodyResume[which] = nullptr;
            }
        }
    }
    if (why[0]) TMVS_LOG("hook: no second hook in %s (LateCopy): %s", which ? "DrawIndexedPrimitive" : "DrawPrimitive", why);
    else TMVS_LOG("hook: second hook in %s at %ls+0x%llx (after its prologue, %s)", name, path, static_cast<unsigned long long>(rva + 5),
                  chainTo ? "in front of the other hook's jump" : "d3d9's next instructions moved");
}

// What our redraws call: the bare function when known (and wanted), else the chain as the game's draw.
template <typename Fn>
Fn redrawTarget(IDirect3DDevice9* device, Slot slot) {
    if (!g_bareTried[slot]) {
        g_bareTried[slot] = true;
        void** table = *reinterpret_cast<void***>(device);
        void* function = nullptr;
        for (int i = 0; i < g_slots[slot].count && !function; i++) function = g_slots[slot].hooks[i].function;
        if (!function) function = g_tableOriginal[slot] ? g_tableOriginal[slot] : table[slot];
        char why[400] = {};
        g_bare[slot] = function ? bareTrampoline(function, why, sizeof(why)) : nullptr;
        if (g_lateMode && function && (slot == kDrawPrimitive || slot == kDrawIndexedPrimitive))
            installBodyHook(function, slot == kDrawIndexedPrimitive ? 1 : 0);
        TMVS_LOG("hook: our redraws for slot %d %s: %s", static_cast<int>(slot),
                 g_bare[slot] ? "go straight into d3d9, past other mods' hooks" : "go through the hooks as the game's draw", why);
    }
    if (g_bareRedraws && g_bare[slot]) return reinterpret_cast<Fn>(g_bare[slot]);
    return original<Fn>(device, slot);
}

// Other hooks (the Horizon Client, dgVoodoo, overlays) write into the same method tables from their own threads and
// put the page's protection back right after. Between our VirtualProtect and the write the page could turn
// read-only again: a crash at the game's start (my TMUF test 2026-11-27, writePointer from the 50 ms factory
// check). WriteProcessMemory makes the page writable itself and fails instead of crashing; the guarded write is
// the fallback.
bool writePointer(void** slot, void* value) {
    SIZE_T written = 0;
    if (WriteProcessMemory(GetCurrentProcess(), slot, &value, sizeof(value), &written) && written == sizeof(value)) return true;
    DWORD previous = 0;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_EXECUTE_READWRITE, &previous)) return false;
    bool ok = true;
    __try {
        *slot = value;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = false;
    }
    VirtualProtect(slot, sizeof(void*), previous, &previous);
    return ok;
}

bool tracingGame(IDirect3DDevice9* device) {
    return gameCall(device) && tracer::tracing();
}

template <typename Shader>
uint64_t shaderHash(Shader* shader) {
    if (!shader) return 0;
    UINT size = 0;
    if (FAILED(shader->GetFunction(nullptr, &size)) || size < 4) return 0;
    std::vector<unsigned char> code(size);
    if (FAILED(shader->GetFunction(code.data(), &size))) return 0;
    return gameshaders::bytecodeHash(code.data(), size);
}

void traceDrawState(IDirect3DDevice9* device, const char* kind, UINT primitives) {
    DWORD z = 0, zw = 0, blend = 0, cw = 0;
    device->GetRenderState(D3DRS_ZENABLE, &z);
    device->GetRenderState(D3DRS_ZWRITEENABLE, &zw);
    device->GetRenderState(D3DRS_ALPHABLENDENABLE, &blend);
    device->GetRenderState(D3DRS_COLORWRITEENABLE, &cw);
    IDirect3DVertexShader9* vs = nullptr;
    IDirect3DPixelShader9* ps = nullptr;
    device->GetVertexShader(&vs);
    device->GetPixelShader(&ps);
    // Alpha-tested draws (fences, grids: CasterAlphaTest keeps them) say so, with ref and func.
    DWORD alphaTest = 0, alphaRef = 0, alphaFunc = 0;
    device->GetRenderState(D3DRS_ALPHATESTENABLE, &alphaTest);
    device->GetRenderState(D3DRS_ALPHAREF, &alphaRef);
    device->GetRenderState(D3DRS_ALPHAFUNC, &alphaFunc);
    char alpha[40] = "";
    if (alphaTest) snprintf(alpha, sizeof(alpha), " alphatest=%lu/%lu", alphaRef, alphaFunc);
    // Vertices in screen pixels (XYZRHW, or POSITIONT in the declaration) are marked: no viewport
    // applies to them (RenderScale has to scale them itself).
    bool screen = false;
    if (!vs) {
        DWORD fvf = 0;
        device->GetFVF(&fvf);
        screen = (fvf & D3DFVF_POSITION_MASK) == D3DFVF_XYZRHW;
        IDirect3DVertexDeclaration9* decl = nullptr;
        device->GetVertexDeclaration(&decl);
        if (decl) {
            D3DVERTEXELEMENT9 elements[MAXD3DDECLLENGTH + 1] = {};
            UINT n = MAXD3DDECLLENGTH + 1;
            if (SUCCEEDED(decl->GetDeclaration(elements, &n))) {
                for (UINT i = 0; i < n && elements[i].Stream != 0xFF; i++) screen = screen || elements[i].Usage == D3DDECLUSAGE_POSITIONT;
            }
            decl->Release();
        }
    }
    if (screen) strncat(alpha, " screen", sizeof(alpha) - strlen(alpha) - 1);
    // With the bytecode hashes the draws can be matched to the dumped sources (gameshaders).
    tracer::event("  %s prims=%u z=%lu zw=%lu blend=%lu cw=%lx%s vs=%p#%016llx ps=%p#%016llx", kind, primitives, z, zw, blend, cw, alpha,
                  static_cast<void*>(vs), static_cast<unsigned long long>(shaderHash(vs)), static_cast<void*>(ps),
                  static_cast<unsigned long long>(shaderHash(ps)));
    if (vs) vs->Release();
    if (ps) ps->Release();
}

// --- Memory report ---------------------------------------------------------
// TmForever.exe is 32-bit without the large-address-aware flag: everything in the
// process (the game's textures, every DLL, overlays like recorders) shares 2 GB of
// address space. When it runs out, the game's textures fail to load and it draws
// untextured (white) surfaces. Failed creations are logged with the memory left.

const char* resultName(HRESULT hr) {
    switch (hr) {
        case E_OUTOFMEMORY: return "E_OUTOFMEMORY (process address space)";
        case D3DERR_OUTOFVIDEOMEMORY: return "D3DERR_OUTOFVIDEOMEMORY (video memory)";
        case D3DERR_INVALIDCALL: return "D3DERR_INVALIDCALL";
        case D3DERR_NOTAVAILABLE: return "D3DERR_NOTAVAILABLE";
        case D3DERR_DEVICELOST: return "D3DERR_DEVICELOST";
        case D3DERR_DEVICENOTRESET: return "D3DERR_DEVICENOTRESET";
        case D3DERR_DRIVERINTERNALERROR: return "D3DERR_DRIVERINTERNALERROR";
        default: return "error";
    }
}

void formatMemory(char* out, size_t size, IDirect3DDevice9* device) {
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof(status);
    GlobalMemoryStatusEx(&status);
    // Fragmentation matters as much as the total: a texture needs one contiguous block.
    size_t largest = 0;
    MEMORY_BASIC_INFORMATION info{};
    for (const char* p = nullptr; VirtualQuery(p, &info, sizeof(info)) == sizeof(info);) {
        if (info.State == MEM_FREE && info.RegionSize > largest) largest = info.RegionSize;
        const char* next = static_cast<const char*>(info.BaseAddress) + info.RegionSize;
        if (next <= p) break;
        p = next;
    }
    const unsigned textureMem = device ? device->GetAvailableTextureMem() : 0;
    snprintf(out, size, "address space %llu of %llu MB free (largest block %zu MB), video memory ~%u MB free (D3D estimate)",
             status.ullAvailVirtual >> 20, status.ullTotalVirtual >> 20, largest >> 20, textureMem >> 20);
}

void logCreateFailure(IDirect3DDevice9* device, const char* what, HRESULT hr) {
    static LONG s_failures = 0;
    const LONG n = InterlockedIncrement(&s_failures);
    // The first ones tell the story; after that, a reminder now and then.
    if (n > 20 && n % 200 != 0) return;
    char memory[200];
    formatMemory(memory, sizeof(memory), device);
    TMVS_LOG("memory: %s %s failed: 0x%08lx %s; %s; %ld failures so far", g_internal ? "mod" : "game", what, hr, resultName(hr),
             memory, n);
}

// After preReset every render target of ours is gone. One still alive (a release forgotten, as the
// TAA overlay mask once was: every switch to fullscreen hung) would make the Reset fail: it is named
// in the log (size, format, the code that made it) and freed here. Returns how many there were.
size_t freeLeftoverTargets(const char* when) {
    std::string report;
    const size_t live = gfx::liveTargets(&report);
    if (!live) return 0;
    TMVS_LOG("Reset: %zu render target(s) of this mod still alive %s, freed now (a bug in this mod, please report): %s", live, when,
             report.c_str());
    gfx::releaseLiveTargets();
    return live;
}

// A Reset that does not pass through our hook still needs our D3DPOOL_DEFAULT resources gone (2026-11-28: Windows'
// compatibility shim apphelp.dll sat in the device's Reset slot, CenterSpeed's and our hooks went onto its entry,
// and Horizon Host called d3d9's own Reset past all of them: every Reset failed with D3DERR_INVALIDCALL, the window
// stayed 640x480). So whenever the device says it needs a Reset (TestCooperativeLevel D3DERR_DEVICENOTRESET, or
// Present D3DERR_DEVICELOST), everything of ours is released ahead, whoever resets it; when it works again
// (TestCooperativeLevel D3D_OK) without our Reset hook having seen it, postReset runs as after our own.
bool g_releasedAhead = false;
bool g_inAhead = false;

void releaseAhead(const char* why) {
    if (g_releasedAhead || g_inAhead || !g_callbacks.preReset) return;
    g_inAhead = true;
    g_internal++;
    g_callbacks.preReset();
    g_internal--;
    const size_t left = freeLeftoverTargets("ahead of a Reset");
    g_releasedAhead = true;
    g_inAhead = false;
    static int s_lines = 0;
    if (s_lines < 20) {
        s_lines++;
        TMVS_LOG("reset: the device needs a Reset (%s): this mod's resources released ahead (%zu render target(s) were still alive), "
                 "so the Reset works even if it does not pass through this mod",
                 why, left);
    }
}

void recoverAhead(IDirect3DDevice9* device) {
    if (!g_releasedAhead || g_inAhead) return;
    g_releasedAhead = false;
    static int s_lines = 0;
    if (s_lines < 20) {
        s_lines++;
        TMVS_LOG("reset: the device works again, reset past this mod's Reset hook (Horizon Host, a shim or another mod): set up again");
    }
    g_device = device;
    if (g_callbacks.postReset) {
        g_internal++;
        g_callbacks.postReset(device);
        g_internal--;
    }
}

// --- Detours ---------------------------------------------------------------

void checkResetPath(IDirect3DDevice9* device); // below: our Reset back into the chain when its jump is gone

HRESULT APIENTRY testCooperativeLevelDetour(IDirect3DDevice9* device) {
    const HRESULT hr = original<HRESULT(APIENTRY*)(IDirect3DDevice9*)>(device, kTestCooperativeLevel)(device);
    if (foreignDevice(device) || g_inAhead) return hr;
    if (hr == D3DERR_DEVICENOTRESET) {
        // Before every Reset the game tries (also after a failed one: the device's table may hold d3d9's own
        // methods again then): our Reset into the table when the jump on its code is gone (src/devicechain.h).
        checkResetPath(device);
        releaseAhead("TestCooperativeLevel: not reset");
    }
    else if (hr == D3D_OK) recoverAhead(device);
    return hr;
}

// Present and Reset have two ways in (src/devicechain.h): the inline jump at their code (presentDetour,
// resetDetour, going on into its trampoline) and, once the jump was found cut out, our pointer in the
// device's method table (presentTableDetour, resetTableDetour, going on to what the slot held). Our work
// runs once per call: a call that comes back into either while it runs on this thread passes through.
using ResetFn = HRESULT(APIENTRY*)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);
using PresentFn = HRESULT(APIENTRY*)(IDirect3DDevice9*, const RECT*, const RECT*, HWND, const RGNDATA*);
thread_local int t_inReset = 0, t_inPresent = 0;
devicechain::TableEntry g_tableReset, g_tablePresent;

HRESULT resetBody(IDirect3DDevice9* device, D3DPRESENT_PARAMETERS* params, ResetFn next) {
    devicechain::Depth depth(t_inReset);
    g_inAhead = true; // our own Reset: the release and set-up below, not the ones ahead
    if (g_callbacks.preReset) g_callbacks.preReset();
    freeLeftoverTargets("before the Reset");
    if (params && g_callbacks.adjustPresentParams) g_callbacks.adjustPresentParams(params);
    // The call goes on through every hook on Reset: with CenterSpeed, ours then its (or the other
    // way round), each freeing its own D3DPOOL_DEFAULT resources before d3d9 resets. One left
    // alive (a hook the call went around) makes every Reset fail: the game keeps retrying, the
    // window stays white or black.
    const D3DPRESENT_PARAMETERS asked = params ? *params : D3DPRESENT_PARAMETERS{};
    HRESULT hr = next(device, params);
    static unsigned s_failed = 0; // failed Resets in a row
    if (FAILED(hr) && params && device->TestCooperativeLevel() == D3DERR_DEVICENOTRESET) {
        // Once more after releasing everything of ours again, so the game is never stuck because
        // of this mod. Still failing: something of another mod's (or the game's) lives on.
        if (g_callbacks.preReset) g_callbacks.preReset();
        const size_t freed = freeLeftoverTargets("after the failed Reset");
        *params = asked; // d3d9 may have written the back buffer size into them
        const HRESULT again = next(device, params);
        if (!s_failed || SUCCEEDED(again)) {
            TMVS_LOG("Reset: tried once more after releasing this mod's resources again (%zu left over) -> 0x%08lx%s", freed, again,
                     SUCCEEDED(again) ? "" : "; not this mod's then: CenterSpeed, Horizon Host or another mod keeps one alive");
        }
        hr = again;
    }
    g_inAhead = false;
    g_releasedAhead = FAILED(hr); // failed: everything of ours is released (the next one may go around us)
    if (FAILED(hr) && s_failed++ > 0) return hr; // logged at the first of the series
    TMVS_LOG("Reset -> 0x%08lx (%ux%u fmt=%s ms=%d autoDepth=%d %s windowed=%d)", hr, params->BackBufferWidth,
             params->BackBufferHeight, tracer::formatName(params->BackBufferFormat), params->MultiSampleType,
             params->EnableAutoDepthStencil, tracer::formatName(params->AutoDepthStencilFormat), params->Windowed);
    if (FAILED(hr)) {
        const HRESULT coop = device->TestCooperativeLevel();
        char entry[220] = "-";
        const SlotHooks& r = g_slots[kReset];
        if (r.count) {
            if (inlinehook::intact(r.hooks[0])) snprintf(entry, sizeof(entry), "our jump");
            else describeCode(r.hooks[0].site, entry, sizeof(entry));
        }
        TMVS_LOG("Reset failed: 0x%08lx %s, TestCooperativeLevel 0x%08lx (%s); Reset's entry: %s. Usually a D3DPOOL_DEFAULT "
                 "resource still alive (this mod's or another's); the next failures in a row are not logged",
                 hr, resultName(hr), coop, coop == D3DERR_DEVICENOTRESET ? "not reset" : coop == D3DERR_DEVICELOST ? "lost" : coop == D3D_OK ? "ok" : "other",
                 entry);
        logMemory("after the failed reset");
        return hr;
    }
    if (s_failed) TMVS_LOG("Reset: worked again after %u failed in a row", s_failed);
    s_failed = 0;
    g_device = device; // the first reset comes before the first Present
    logMemory("after reset");
    if (SUCCEEDED(hr) && g_callbacks.postReset) {
        g_internal++;
        g_callbacks.postReset(device);
        g_internal--;
    }
    return hr;
}

HRESULT APIENTRY resetDetour(IDirect3DDevice9* device, D3DPRESENT_PARAMETERS* params) {
    const ResetFn next = original<ResetFn>(device, kReset);
    if (t_inReset || foreignDevice(device)) return next(device, params);
    return resetBody(device, params, next);
}

HRESULT APIENTRY resetTableDetour(IDirect3DDevice9* device, D3DPRESENT_PARAMETERS* params) {
    const ResetFn next = reinterpret_cast<ResetFn>(devicechain::tableNext(g_tableReset, t_inReset > 0, originalFor(device, kReset)));
    if (t_inReset || foreignDevice(device)) return next(device, params);
    return resetBody(device, params, next);
}

HRESULT presentBody(IDirect3DDevice9* device, const RECT* src, const RECT* dst, HWND window, const RGNDATA* dirty, PresentFn next) {
    devicechain::Depth depth(t_inPresent);
    InterlockedIncrement(&g_diagPresents);
    g_device = device;
    // Released ahead of a Reset: nothing of ours is made again before the device works (it would be alive at the Reset).
    if (g_callbacks.present && !g_releasedAhead) {
        perfcpu::ModScope mod; // the mod's Present work (the perf line)
        g_internal++;
        g_callbacks.present(device);
        g_internal--;
    }
    if (tracingGame(device)) tracer::event("Present");
    tracer::onPresent(device);
    drawStatsFrame();
    // The driver's Present on its own (the perf line): with the GPU three frames behind it waits here.
    const int64_t presentStart = perfcpu::now();
    const HRESULT hr = next(device, src, dst, window, dirty);
    perfcpu::tracker().presentCall(static_cast<double>(perfcpu::now() - presentStart) * perfcpu::msPerTick());
    if (hr == D3DERR_DEVICELOST) releaseAhead("Present: the device is lost");
    return hr;
}

HRESULT APIENTRY presentDetour(IDirect3DDevice9* device, const RECT* src, const RECT* dst, HWND window, const RGNDATA* dirty) {
    const PresentFn next = original<PresentFn>(device, kPresent);
    if (t_inPresent || foreignDevice(device)) return next(device, src, dst, window, dirty);
    return presentBody(device, src, dst, window, dirty, next);
}

HRESULT APIENTRY presentTableDetour(IDirect3DDevice9* device, const RECT* src, const RECT* dst, HWND window, const RGNDATA* dirty) {
    const PresentFn next = reinterpret_cast<PresentFn>(devicechain::tableNext(g_tablePresent, t_inPresent > 0, originalFor(device, kPresent)));
    if (t_inPresent || foreignDevice(device)) return next(device, src, dst, window, dirty);
    return presentBody(device, src, dst, window, dirty, next);
}

// The game's last render-target textures as it asked for them (gameTargetCreation): an automatic
// mip chain shows only in the usage it was made with (its level count reads 1).
struct TargetCreation {
    const void* texture;
    UINT width, height, levels;
    DWORD usage;
    D3DFORMAT format;
};
constexpr unsigned kTargetCreations = 64;
TargetCreation g_targetCreations[kTargetCreations] = {};
unsigned g_targetCreationNext = 0;

HRESULT APIENTRY createTextureDetour(IDirect3DDevice9* device, UINT w, UINT h, UINT levels, DWORD usage, D3DFORMAT format,
                                     D3DPOOL pool, IDirect3DTexture9** out, HANDLE* shared) {
    HRESULT hr = original<HRESULT(APIENTRY*)(IDirect3DDevice9*, UINT, UINT, UINT, DWORD, D3DFORMAT, D3DPOOL, IDirect3DTexture9**,
                                             HANDLE*)>(device, kCreateTexture)(device, w, h, levels, usage, format, pool, out, shared);
    if (FAILED(hr)) {
        char what[96];
        snprintf(what, sizeof(what), "CreateTexture %ux%u %s pool=%d", w, h, tracer::formatName(format), pool);
        logCreateFailure(device, what, hr);
    }
    if (gameCall(device) && (usage & (D3DUSAGE_RENDERTARGET | D3DUSAGE_DEPTHSTENCIL))) {
        TMVS_LOG("CreateTexture %ux%u levels=%u usage=0x%lx fmt=%s -> %p", w, h, levels, usage, tracer::formatName(format),
                 SUCCEEDED(hr) && out ? static_cast<void*>(*out) : nullptr);
        if (SUCCEEDED(hr) && out && *out) {
            TargetCreation& c = g_targetCreations[g_targetCreationNext++ % kTargetCreations];
            c = {*out, w, h, levels, usage, format};
        }
    }
    return hr;
}

HRESULT APIENTRY createVolumeTextureDetour(IDirect3DDevice9* device, UINT w, UINT h, UINT d, UINT levels, DWORD usage,
                                           D3DFORMAT format, D3DPOOL pool, IDirect3DVolumeTexture9** out, HANDLE* shared) {
    HRESULT hr = original<HRESULT(APIENTRY*)(IDirect3DDevice9*, UINT, UINT, UINT, UINT, DWORD, D3DFORMAT, D3DPOOL,
                                             IDirect3DVolumeTexture9**, HANDLE*)>(device, kCreateVolumeTexture)(device, w, h, d, levels, usage,
                                                                                                      format, pool, out, shared);
    if (FAILED(hr)) {
        char what[96];
        snprintf(what, sizeof(what), "CreateVolumeTexture %ux%ux%u %s pool=%d", w, h, d, tracer::formatName(format), pool);
        logCreateFailure(device, what, hr);
    }
    return hr;
}

HRESULT APIENTRY createCubeTextureDetour(IDirect3DDevice9* device, UINT edge, UINT levels, DWORD usage, D3DFORMAT format,
                                         D3DPOOL pool, IDirect3DCubeTexture9** out, HANDLE* shared) {
    HRESULT hr = original<HRESULT(APIENTRY*)(IDirect3DDevice9*, UINT, UINT, DWORD, D3DFORMAT, D3DPOOL, IDirect3DCubeTexture9**,
                                             HANDLE*)>(device, kCreateCubeTexture)(device, edge, levels, usage, format, pool, out, shared);
    if (FAILED(hr)) {
        char what[96];
        snprintf(what, sizeof(what), "CreateCubeTexture %u %s pool=%d", edge, tracer::formatName(format), pool);
        logCreateFailure(device, what, hr);
    }
    return hr;
}

HRESULT APIENTRY createVertexBufferDetour(IDirect3DDevice9* device, UINT length, DWORD usage, DWORD fvf, D3DPOOL pool,
                                          IDirect3DVertexBuffer9** out, HANDLE* shared) {
    HRESULT hr = original<HRESULT(APIENTRY*)(IDirect3DDevice9*, UINT, DWORD, DWORD, D3DPOOL, IDirect3DVertexBuffer9**, HANDLE*)>(device, kCreateVertexBuffer)(device, length, usage, fvf, pool, out, shared);
    if (FAILED(hr)) {
        char what[96];
        snprintf(what, sizeof(what), "CreateVertexBuffer %u bytes pool=%d", length, pool);
        logCreateFailure(device, what, hr);
    }
    return hr;
}

HRESULT APIENTRY createIndexBufferDetour(IDirect3DDevice9* device, UINT length, DWORD usage, D3DFORMAT format, D3DPOOL pool,
                                         IDirect3DIndexBuffer9** out, HANDLE* shared) {
    HRESULT hr = original<HRESULT(APIENTRY*)(IDirect3DDevice9*, UINT, DWORD, D3DFORMAT, D3DPOOL, IDirect3DIndexBuffer9**, HANDLE*)>(device, kCreateIndexBuffer)(device, length, usage, format, pool, out, shared);
    if (FAILED(hr)) {
        char what[96];
        snprintf(what, sizeof(what), "CreateIndexBuffer %u bytes pool=%d", length, pool);
        logCreateFailure(device, what, hr);
    }
    return hr;
}

HRESULT APIENTRY createRenderTargetDetour(IDirect3DDevice9* device, UINT w, UINT h, D3DFORMAT format, D3DMULTISAMPLE_TYPE ms,
                                          DWORD quality, BOOL lockable, IDirect3DSurface9** out, HANDLE* shared) {
    HRESULT hr = original<HRESULT(APIENTRY*)(IDirect3DDevice9*, UINT, UINT, D3DFORMAT, D3DMULTISAMPLE_TYPE, DWORD, BOOL,
                                             IDirect3DSurface9**, HANDLE*)>(device, kCreateRenderTarget)(device, w, h, format, ms, quality,
                                                                                                 lockable, out, shared);
    if (gameCall(device)) {
        TMVS_LOG("CreateRenderTarget %ux%u fmt=%s ms=%d -> %p", w, h, tracer::formatName(format), ms,
                 SUCCEEDED(hr) && out ? static_cast<void*>(*out) : nullptr);
    }
    return hr;
}

HRESULT APIENTRY createDepthStencilDetour(IDirect3DDevice9* device, UINT w, UINT h, D3DFORMAT format, D3DMULTISAMPLE_TYPE ms,
                                          DWORD quality, BOOL discard, IDirect3DSurface9** out, HANDLE* shared) {
    if (gameCall(device) && g_callbacks.createDepthStencil) {
        HRESULT replaced = E_NOTIMPL;
        if (g_callbacks.createDepthStencil(device, w, h, format, ms, out, &replaced)) return replaced;
    }
    HRESULT hr = original<HRESULT(APIENTRY*)(IDirect3DDevice9*, UINT, UINT, D3DFORMAT, D3DMULTISAMPLE_TYPE, DWORD, BOOL,
                                             IDirect3DSurface9**, HANDLE*)>(device, kCreateDepthStencilSurface)(device, w, h, format, ms,
                                                                                                         quality, discard, out,
                                                                                                         shared);
    if (gameCall(device)) {
        TMVS_LOG("CreateDepthStencilSurface %ux%u fmt=%s ms=%d -> %p", w, h, tracer::formatName(format), ms,
                 SUCCEEDED(hr) && out ? static_cast<void*>(*out) : nullptr);
    }
    return hr;
}

HRESULT APIENTRY stretchRectDetour(IDirect3DDevice9* device, IDirect3DSurface9* src, const RECT* srcRect, IDirect3DSurface9* dst,
                                   const RECT* dstRect, D3DTEXTUREFILTERTYPE filter) {
    if (tracingGame(device)) tracer::event("StretchRect %s -> %s", tracer::describe(src), tracer::describe(dst));
    if (gameCall(device) && g_callbacks.stretchRects) g_callbacks.stretchRects(&src, &srcRect, dst, &dstRect);
    return original<HRESULT(APIENTRY*)(IDirect3DDevice9*, IDirect3DSurface9*, const RECT*, IDirect3DSurface9*, const RECT*,
                                       D3DTEXTUREFILTERTYPE)>(device, kStretchRect)(device, src, srcRect, dst, dstRect, filter);
}

HRESULT APIENTRY setRenderTargetDetour(IDirect3DDevice9* device, DWORD index, IDirect3DSurface9* surface) {
    if (tracingGame(device)) tracer::event("SetRenderTarget %lu %s", index, tracer::describe(surface));
    if (gameCall(device) && g_callbacks.setRenderTarget) surface = g_callbacks.setRenderTarget(index, surface);
    return original<HRESULT(APIENTRY*)(IDirect3DDevice9*, DWORD, IDirect3DSurface9*)>(device, kSetRenderTarget)(device, index, surface);
}

// Whether code at `address` belongs to another mod's DLL: not the game's exe, not this plugin, not
// Windows' own DLLs (d3d9, D3DX and the rest under the Windows folder) and not a d3d* DLL next to
// the game. Code outside any module (another hooker's trampoline) doesn't count. Cached per module
// (CenterSpeed asks on every indexed draw); each module is logged once.
bool otherModCode(const void* address) {
    struct Range {
        uintptr_t begin, end;
        bool otherMod;
    };
    static Range s_ranges[24];
    static volatile LONG s_count = 0;
    static SRWLOCK s_lock = SRWLOCK_INIT;
    const uintptr_t a = reinterpret_cast<uintptr_t>(address);
    const LONG n = s_count;
    for (LONG i = 0; i < n; i++) {
        if (a >= s_ranges[i].begin && a < s_ranges[i].end) return s_ranges[i].otherMod;
    }
    HMODULE module = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            static_cast<LPCWSTR>(address), &module) ||
        !module) {
        return false;
    }
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&otherModCode), &self);
    wchar_t path[MAX_PATH] = {}, windows[MAX_PATH] = {};
    GetModuleFileNameW(module, path, MAX_PATH);
    const UINT w = GetSystemWindowsDirectoryW(windows, MAX_PATH);
    const wchar_t* name = wcsrchr(path, L'\\');
    name = name ? name + 1 : path;
    const bool system = w && w < MAX_PATH && _wcsnicmp(path, windows, w) == 0;
    const bool other = module != GetModuleHandleW(nullptr) && module != self && !system && _wcsnicmp(name, L"d3d", 3) != 0;
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(module);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(reinterpret_cast<const BYTE*>(module) + dos->e_lfanew);
    AcquireSRWLockExclusive(&s_lock);
    const LONG at = s_count;
    if (at < static_cast<LONG>(sizeof(s_ranges) / sizeof(s_ranges[0]))) {
        s_ranges[at] = {reinterpret_cast<uintptr_t>(module), reinterpret_cast<uintptr_t>(module) + nt->OptionalHeader.SizeOfImage, other};
        InterlockedExchange(&s_count, at + 1);
        if (other) TMVS_LOG("hook: another mod (%ls) calls the device: its draws in the camera are masked out of TAA's history, and if it asks for the render target while the game's camera draws into the float one, it is told the game's own", name);
    }
    ReleaseSRWLockExclusive(&s_lock);
    return other;
}

HRESULT APIENTRY getRenderTargetDetour(IDirect3DDevice9* device, DWORD index, IDirect3DSurface9** out) {
    const HRESULT hr = original<HRESULT(APIENTRY*)(IDirect3DDevice9*, DWORD, IDirect3DSurface9**)>(device, kGetRenderTarget)(device, index, out);
    // Another mod asking during the camera finds the target the game bound, not the float one
    // standing in for it (CenterSpeed only recognises the car drawn into the back buffer). The
    // game and this plugin keep getting the real one.
    if (SUCCEEDED(hr) && index == 0 && out && *out && g_callbacks.otherModRenderTarget && (gameCall(device) || g_redrawForOtherMods) &&
        otherModCode(_ReturnAddress())) {
        IDirect3DSurface9* shown = g_callbacks.otherModRenderTarget(*out);
        if (shown && shown != *out) {
            shown->AddRef();
            (*out)->Release();
            *out = shown;
        }
    }
    return hr;
}

HRESULT APIENTRY setDepthStencilDetour(IDirect3DDevice9* device, IDirect3DSurface9* surface) {
    if (tracingGame(device)) tracer::event("SetDepthStencilSurface %s", tracer::describe(surface));
    if (gameCall(device) && g_callbacks.setDepthStencil) surface = g_callbacks.setDepthStencil(surface);
    return original<HRESULT(APIENTRY*)(IDirect3DDevice9*, IDirect3DSurface9*)>(device, kSetDepthStencilSurface)(device, surface);
}

HRESULT APIENTRY beginSceneDetour(IDirect3DDevice9* device) {
    if (tracingGame(device)) tracer::event("BeginScene");
    return original<HRESULT(APIENTRY*)(IDirect3DDevice9*)>(device, kBeginScene)(device);
}

HRESULT APIENTRY endSceneDetour(IDirect3DDevice9* device) {
    if (tracingGame(device)) tracer::event("EndScene");
    return original<HRESULT(APIENTRY*)(IDirect3DDevice9*)>(device, kEndScene)(device);
}

HRESULT APIENTRY clearDetour(IDirect3DDevice9* device, DWORD count, const D3DRECT* rects, DWORD flags, D3DCOLOR color, float z,
                             DWORD stencil) {
    if (tracingGame(device)) tracer::event("Clear rects=%lu flags=%lx color=%08lx z=%.3f s=%lu", count, flags, color, z, stencil);
    if (gameCall(device) && g_callbacks.clear) g_callbacks.clear(device, count, rects, flags, color);
    if (gameCall(device) && g_callbacks.clearRects) rects = g_callbacks.clearRects(device, count, rects, flags, z, stencil);
    return original<HRESULT(APIENTRY*)(IDirect3DDevice9*, DWORD, const D3DRECT*, DWORD, D3DCOLOR, float, DWORD)>(device, kClear)(
        device, count, rects, flags, color, z, stencil);
}

HRESULT APIENTRY setTransformDetour(IDirect3DDevice9* device, D3DTRANSFORMSTATETYPE type, const D3DMATRIX* m) {
    if (tracingGame(device) && m) {
        tracer::event("SetTransform %d [%.4f %.4f %.4f %.4f | %.4f %.4f %.4f %.4f | %.4f %.4f %.4f %.4f | %.4f %.4f %.4f %.4f]",
                      static_cast<int>(type), m->_11, m->_12, m->_13, m->_14, m->_21, m->_22, m->_23, m->_24, m->_31, m->_32,
                      m->_33, m->_34, m->_41, m->_42, m->_43, m->_44);
    }
    if (gameCall(device) && m && g_callbacks.setTransform) g_callbacks.setTransform(type, m);
    return original<HRESULT(APIENTRY*)(IDirect3DDevice9*, D3DTRANSFORMSTATETYPE, const D3DMATRIX*)>(device, kSetTransform)(device, type, m);
}

HRESULT APIENTRY setLightDetour(IDirect3DDevice9* device, DWORD index, const D3DLIGHT9* light) {
    if (tracingGame(device) && light) {
        tracer::event("SetLight %lu type=%d dir=(%.4f %.4f %.4f) pos=(%.1f %.1f %.1f) diffuse=(%.3f %.3f %.3f) ambient=(%.3f %.3f %.3f)",
                      index, static_cast<int>(light->Type), light->Direction.x, light->Direction.y, light->Direction.z,
                      light->Position.x, light->Position.y, light->Position.z, light->Diffuse.r, light->Diffuse.g, light->Diffuse.b,
                      light->Ambient.r, light->Ambient.g, light->Ambient.b);
    }
    if (gameCall(device) && light && g_callbacks.setLight) g_callbacks.setLight(index, light);
    return original<HRESULT(APIENTRY*)(IDirect3DDevice9*, DWORD, const D3DLIGHT9*)>(device, kSetLight)(device, index, light);
}

HRESULT APIENTRY lightEnableDetour(IDirect3DDevice9* device, DWORD index, BOOL enable) {
    if (tracingGame(device)) tracer::event("LightEnable %lu %d", index, enable);
    return original<HRESULT(APIENTRY*)(IDirect3DDevice9*, DWORD, BOOL)>(device, kLightEnable)(device, index, enable);
}

HRESULT APIENTRY setViewportDetour(IDirect3DDevice9* device, const D3DVIEWPORT9* vp) {
    if (tracingGame(device) && vp) {
        tracer::event("SetViewport %lu,%lu %lux%lu z=%.2f..%.2f", vp->X, vp->Y, vp->Width, vp->Height, vp->MinZ, vp->MaxZ);
    }
    if (gameCall(device) && vp && g_callbacks.setViewport) vp = g_callbacks.setViewport(device, vp);
    return original<HRESULT(APIENTRY*)(IDirect3DDevice9*, const D3DVIEWPORT9*)>(device, kSetViewport)(device, vp);
}

HRESULT APIENTRY getViewportDetour(IDirect3DDevice9* device, D3DVIEWPORT9* vp) {
    const HRESULT hr = original<HRESULT(APIENTRY*)(IDirect3DDevice9*, D3DVIEWPORT9*)>(device, kGetViewport)(device, vp);
    if (SUCCEEDED(hr) && gameCall(device) && vp && g_callbacks.getViewport) g_callbacks.getViewport(device, vp);
    return hr;
}

HRESULT APIENTRY setScissorRectDetour(IDirect3DDevice9* device, const RECT* rect) {
    if (gameCall(device) && rect && g_callbacks.setScissorRect) rect = g_callbacks.setScissorRect(device, rect);
    return original<HRESULT(APIENTRY*)(IDirect3DDevice9*, const RECT*)>(device, kSetScissorRect)(device, rect);
}

HRESULT APIENTRY getScissorRectDetour(IDirect3DDevice9* device, RECT* rect) {
    const HRESULT hr = original<HRESULT(APIENTRY*)(IDirect3DDevice9*, RECT*)>(device, kGetScissorRect)(device, rect);
    if (SUCCEEDED(hr) && gameCall(device) && rect && g_callbacks.getScissorRect) g_callbacks.getScissorRect(device, rect);
    return hr;
}

HRESULT APIENTRY setTextureDetour(IDirect3DDevice9* device, DWORD stage, IDirect3DBaseTexture9* texture) {
    if (tracingGame(device) && texture) {
        D3DSURFACE_DESC desc{};
        bool interesting = texture->GetType() != D3DRTYPE_TEXTURE ||
                           (SUCCEEDED(static_cast<IDirect3DTexture9*>(texture)->GetLevelDesc(0, &desc)) &&
                            (desc.Usage & (D3DUSAGE_RENDERTARGET | D3DUSAGE_DEPTHSTENCIL)));
        if (interesting) tracer::event("  SetTexture %lu %s", stage, tracer::describe(texture));
    }
    return original<HRESULT(APIENTRY*)(IDirect3DDevice9*, DWORD, IDirect3DBaseTexture9*)>(device, kSetTexture)(device, stage, texture);
}

const void* g_foreignCaller = nullptr;

// Sets g_foreignCaller for the callbacks of one draw and puts the old value back afterwards (another mod's
// draw hook may draw again from inside our original call).
// The game's code (TmForever.exe's code section).
bool gameCodeRange(uintptr_t& begin, uintptr_t& end) {
    static uintptr_t s_begin = 0, s_end = 0;
    if (!s_begin) {
        const auto* base = reinterpret_cast<const BYTE*>(GetModuleHandleW(nullptr));
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
        s_end = reinterpret_cast<uintptr_t>(base) + nt->OptionalHeader.BaseOfCode + nt->OptionalHeader.SizeOfCode;
        s_begin = reinterpret_cast<uintptr_t>(base) + nt->OptionalHeader.BaseOfCode;
    }
    begin = s_begin;
    end = s_end;
    return s_begin != 0;
}

// Another mod's code called our detour: only its hook in front of ours, passing the game's draw on (a return
// address into the game's code within 40 words up the stack: a hook's frame is small), or a draw of its own
// (callerscan.h). Each module once in the log, both ways.
bool passedThroughFromGame(const void* caller, void* const* returnSlot) {
    uintptr_t begin = 0, end = 0;
    if (!gameCodeRange(begin, end)) return false;
    const auto* words = reinterpret_cast<const uintptr_t*>(returnSlot) + 1;
    const int at = callerscan::firstReturnInto(words, 40, begin, end,
                                                [](uintptr_t v) { return callerscan::callBefore(reinterpret_cast<const unsigned char*>(v)); });
    const bool game = at >= 0;
    static std::pair<uintptr_t, bool> s_logged[16];
    static int s_count = 0;
    HMODULE module = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<LPCWSTR>(caller), &module);
    bool seen = false;
    for (int i = 0; i < s_count; i++) seen |= s_logged[i].first == reinterpret_cast<uintptr_t>(module) && s_logged[i].second == game;
    if (!seen && s_count < 16) {
        s_logged[s_count++] = {reinterpret_cast<uintptr_t>(module), game};
        char where[160];
        describeAddress(caller, where, sizeof(where));
        TMVS_LOG("hook: a draw through %s: %s", where,
                 game ? "the game's own, passed through by that mod's hook in front of ours (counted as the game's)"
                      : "the mod's own draw (no game code just above it)");
    }
    return game;
}

struct ForeignScope {
    const void* saved;
    ForeignScope(const void* caller, void* const* returnSlot) : saved(g_foreignCaller) {
        g_foreignCaller = otherModCode(caller) && !passedThroughFromGame(caller, returnSlot) ? caller : nullptr;
    }
    void leave() { g_foreignCaller = saved; }
};

HRESULT APIENTRY drawPrimitiveDetour(IDirect3DDevice9* device, D3DPRIMITIVETYPE type, UINT start, UINT count) {
    EntryScope entry;
    if (tracingGame(device)) traceDrawState(device, "DP", count);
    countDraw(device, count);
    ForeignScope foreign(_ReturnAddress(), static_cast<void* const*>(_AddressOfReturnAddress()));
    if (gameCall(device) && g_callbacks.draw) g_callbacks.draw(device);
    LateScope late(gameCall(device) && g_callbacks.redrawBegin, 0, {static_cast<uintptr_t>(type), start, count});
    const HRESULT hr = original<HRESULT(APIENTRY*)(IDirect3DDevice9*, D3DPRIMITIVETYPE, UINT, UINT)>(device, kDrawPrimitive)(device, type, start, count);
    const bool copiedLate = late.finish();
    for (int pass = 0; pass < 2 && !copiedLate && gameCall(device) && g_callbacks.redrawBegin && g_callbacks.redrawBegin(device); pass++) {
        // Another mod's hook behind ours draws again inside this call: kept out of the callbacks.
        InternalScope internal;
        redrawTarget<HRESULT(APIENTRY*)(IDirect3DDevice9*, D3DPRIMITIVETYPE, UINT, UINT)>(device, kDrawPrimitive)(device, type, start, count);
        g_callbacks.redrawEnd(device);
    }
    foreign.leave();
    if (gameCall(device) && g_callbacks.drawDone) g_callbacks.drawDone(device);
    return hr;
}

HRESULT APIENTRY drawIndexedPrimitiveDetour(IDirect3DDevice9* device, D3DPRIMITIVETYPE type, INT base, UINT minIndex, UINT vertices,
                                            UINT start, UINT count) {
    EntryScope entry;
    if (g_callbacks.skipDraw && gameCall(device) && g_callbacks.skipDraw(device, base, start, count)) return D3D_OK;
    if (tracingGame(device)) traceDrawState(device, "DIP", count);
    countDraw(device, count);
    ForeignScope foreign(_ReturnAddress(), static_cast<void* const*>(_AddressOfReturnAddress()));
    if (gameCall(device) && g_callbacks.draw) g_callbacks.draw(device);
    if (gameCall(device) && g_callbacks.drawIndexed) g_callbacks.drawIndexed(device, type, base, minIndex, vertices, start, count);
    LateScope late(gameCall(device) && g_callbacks.redrawBegin, 1,
                   {static_cast<uintptr_t>(type), static_cast<uintptr_t>(base), minIndex, vertices, start, count});
    const HRESULT hr = original<HRESULT(APIENTRY*)(IDirect3DDevice9*, D3DPRIMITIVETYPE, INT, UINT, UINT, UINT, UINT)>(device, kDrawIndexedPrimitive)(
        device, type, base, minIndex, vertices, start, count);
    const bool copiedLate = late.finish();
    for (int pass = 0; pass < 2 && !copiedLate && gameCall(device) && g_callbacks.redrawBegin && g_callbacks.redrawBegin(device); pass++) {
        // Another mod's hook behind ours draws again inside this call: kept out of the callbacks.
        InternalScope internal;
        redrawTarget<HRESULT(APIENTRY*)(IDirect3DDevice9*, D3DPRIMITIVETYPE, INT, UINT, UINT, UINT, UINT)>(device, kDrawIndexedPrimitive)(device, type, base, minIndex, vertices, start, count);
        g_callbacks.redrawEnd(device);
    }
    foreign.leave();
    if (gameCall(device) && g_callbacks.drawDone) g_callbacks.drawDone(device);
    return hr;
}

HRESULT APIENTRY drawPrimitiveUPDetour(IDirect3DDevice9* device, D3DPRIMITIVETYPE type, UINT count, const void* data, UINT stride) {
    if (tracingGame(device)) traceDrawState(device, "DPUP", count);
    countDraw(device, count);
    ForeignScope foreign(_ReturnAddress(), static_cast<void* const*>(_AddressOfReturnAddress()));
    if (gameCall(device) && g_callbacks.draw) g_callbacks.draw(device);
    const HRESULT hr = original<HRESULT(APIENTRY*)(IDirect3DDevice9*, D3DPRIMITIVETYPE, UINT, const void*, UINT)>(device, kDrawPrimitiveUP)(
        device, type, count, data, stride);
    for (int pass = 0; pass < 2 && gameCall(device) && g_callbacks.redrawBegin && g_callbacks.redrawBegin(device); pass++) {
        // Another mod's hook behind ours draws again inside this call: kept out of the callbacks.
        InternalScope internal;
        redrawTarget<HRESULT(APIENTRY*)(IDirect3DDevice9*, D3DPRIMITIVETYPE, UINT, const void*, UINT)>(device, kDrawPrimitiveUP)(device, type, count, data, stride);
        g_callbacks.redrawEnd(device);
    }
    foreign.leave();
    if (gameCall(device) && g_callbacks.drawDone) g_callbacks.drawDone(device);
    return hr;
}

HRESULT APIENTRY drawIndexedPrimitiveUPDetour(IDirect3DDevice9* device, D3DPRIMITIVETYPE type, UINT minIndex, UINT vertices,
                                              UINT count, const void* indices, D3DFORMAT indexFormat, const void* data, UINT stride) {
    if (tracingGame(device)) traceDrawState(device, "DIPUP", count);
    countDraw(device, count);
    ForeignScope foreign(_ReturnAddress(), static_cast<void* const*>(_AddressOfReturnAddress()));
    if (gameCall(device) && g_callbacks.draw) g_callbacks.draw(device);
    const HRESULT hr = original<HRESULT(APIENTRY*)(IDirect3DDevice9*, D3DPRIMITIVETYPE, UINT, UINT, UINT, const void*, D3DFORMAT,
                                                   const void*, UINT)>(device, kDrawIndexedPrimitiveUP)(device, type, minIndex, vertices, count,
                                                                                                indices, indexFormat, data, stride);
    for (int pass = 0; pass < 2 && gameCall(device) && g_callbacks.redrawBegin && g_callbacks.redrawBegin(device); pass++) {
        // Another mod's hook behind ours draws again inside this call: kept out of the callbacks.
        InternalScope internal;
        redrawTarget<HRESULT(APIENTRY*)(IDirect3DDevice9*, D3DPRIMITIVETYPE, UINT, UINT, UINT, const void*, D3DFORMAT, const void*, UINT)>(device, kDrawIndexedPrimitiveUP)(device, type, minIndex, vertices, count, indices, indexFormat, data, stride);
        g_callbacks.redrawEnd(device);
    }
    foreign.leave();
    if (gameCall(device) && g_callbacks.drawDone) g_callbacks.drawDone(device);
    return hr;
}

HRESULT APIENTRY setVertexShaderDetour(IDirect3DDevice9* device, IDirect3DVertexShader9* shader) {
    return original<HRESULT(APIENTRY*)(IDirect3DDevice9*, IDirect3DVertexShader9*)>(device, kSetVertexShader)(device, shader);
}

HRESULT APIENTRY setVertexShaderConstantFDetour(IDirect3DDevice9* device, UINT start, const float* data, UINT count) {
    if (tracingGame(device) && data) {
        char line[900];
        int n = snprintf(line, sizeof(line), "  VSConst c%u x%u:", start, count);
        for (UINT i = 0; i < count * 4 && i < 16 * 4 && n < 860; i++) {
            n += snprintf(line + n, sizeof(line) - n, "%s%.4g", (i % 4 == 0) ? " | " : " ", data[i]);
        }
        tracer::event("%s", line);
    }
    return original<HRESULT(APIENTRY*)(IDirect3DDevice9*, UINT, const float*, UINT)>(device, kSetVertexShaderConstantF)(device, start, data,
                                                                                                            count);
}

HRESULT APIENTRY createPixelShaderDetour(IDirect3DDevice9* device, const DWORD* code, IDirect3DPixelShader9** shader) {
    const HRESULT hr = original<HRESULT(APIENTRY*)(IDirect3DDevice9*, const DWORD*, IDirect3DPixelShader9**)>(device, kCreatePixelShader)(device, code,
                                                                                                                 shader);
    if (SUCCEEDED(hr) && shader && *shader && !foreignDevice(device) && g_callbacks.createPixelShader) {
        g_callbacks.createPixelShader(*shader, code);
    }
    return hr;
}

HRESULT APIENTRY setPixelShaderDetour(IDirect3DDevice9* device, IDirect3DPixelShader9* shader) {
    return original<HRESULT(APIENTRY*)(IDirect3DDevice9*, IDirect3DPixelShader9*)>(device, kSetPixelShader)(device, shader);
}

HRESULT APIENTRY setPixelShaderConstantFDetour(IDirect3DDevice9* device, UINT start, const float* data, UINT count) {
    if (tracingGame(device) && data) {
        char line[600];
        int n = snprintf(line, sizeof(line), "  PSConst c%u x%u:", start, count);
        for (UINT i = 0; i < count * 4 && i < 8 * 4 && n < 560; i++) {
            n += snprintf(line + n, sizeof(line) - n, "%s%.4g", (i % 4 == 0) ? " | " : " ", data[i]);
        }
        tracer::event("%s", line);
    }
    return original<HRESULT(APIENTRY*)(IDirect3DDevice9*, UINT, const float*, UINT)>(device, kSetPixelShaderConstantF)(device, start, data,
                                                                                                           count);
}

struct Detour {
    Slot slot;
    void* function;
};

const Detour kDetours[] = {
    {kTestCooperativeLevel, reinterpret_cast<void*>(&testCooperativeLevelDetour)},
    {kReset, reinterpret_cast<void*>(&resetDetour)},
    {kPresent, reinterpret_cast<void*>(&presentDetour)},
    {kCreateTexture, reinterpret_cast<void*>(&createTextureDetour)},
    {kCreateVolumeTexture, reinterpret_cast<void*>(&createVolumeTextureDetour)},
    {kCreateCubeTexture, reinterpret_cast<void*>(&createCubeTextureDetour)},
    {kCreateVertexBuffer, reinterpret_cast<void*>(&createVertexBufferDetour)},
    {kCreateIndexBuffer, reinterpret_cast<void*>(&createIndexBufferDetour)},
    {kCreateRenderTarget, reinterpret_cast<void*>(&createRenderTargetDetour)},
    {kCreateDepthStencilSurface, reinterpret_cast<void*>(&createDepthStencilDetour)},
    {kStretchRect, reinterpret_cast<void*>(&stretchRectDetour)},
    {kSetRenderTarget, reinterpret_cast<void*>(&setRenderTargetDetour)},
    {kGetRenderTarget, reinterpret_cast<void*>(&getRenderTargetDetour)},
    {kSetDepthStencilSurface, reinterpret_cast<void*>(&setDepthStencilDetour)},
    {kBeginScene, reinterpret_cast<void*>(&beginSceneDetour)},
    {kEndScene, reinterpret_cast<void*>(&endSceneDetour)},
    {kClear, reinterpret_cast<void*>(&clearDetour)},
    {kSetTransform, reinterpret_cast<void*>(&setTransformDetour)},
    {kSetViewport, reinterpret_cast<void*>(&setViewportDetour)},
    {kGetViewport, reinterpret_cast<void*>(&getViewportDetour)},
    {kSetLight, reinterpret_cast<void*>(&setLightDetour)},
    {kLightEnable, reinterpret_cast<void*>(&lightEnableDetour)},
    {kSetTexture, reinterpret_cast<void*>(&setTextureDetour)},
    {kSetScissorRect, reinterpret_cast<void*>(&setScissorRectDetour)},
    {kGetScissorRect, reinterpret_cast<void*>(&getScissorRectDetour)},
    {kDrawPrimitive, reinterpret_cast<void*>(&drawPrimitiveDetour)},
    {kDrawIndexedPrimitive, reinterpret_cast<void*>(&drawIndexedPrimitiveDetour)},
    {kDrawPrimitiveUP, reinterpret_cast<void*>(&drawPrimitiveUPDetour)},
    {kDrawIndexedPrimitiveUP, reinterpret_cast<void*>(&drawIndexedPrimitiveUPDetour)},
    {kSetVertexShader, reinterpret_cast<void*>(&setVertexShaderDetour)},
    {kSetVertexShaderConstantF, reinterpret_cast<void*>(&setVertexShaderConstantFDetour)},
    {kCreatePixelShader, reinterpret_cast<void*>(&createPixelShaderDetour)},
    {kSetPixelShader, reinterpret_cast<void*>(&setPixelShaderDetour)},
    {kSetPixelShaderConstantF, reinterpret_cast<void*>(&setPixelShaderConstantFDetour)},
};

const Detour* detourOf(Slot slot) {
    for (const Detour& d : kDetours) {
        if (d.slot == slot) return &d;
    }
    return nullptr;
}

// Puts the game's pointer back into a fallback slot, but only while our detour is still in it:
// another mod that hooked the same slot after us (its pointer in the vtable, calling ours) keeps
// its hook.
void restoreSlot(void** vtable, const Detour& d) {
    if (!g_vtableSlot[d.slot] || !g_tableOriginal[d.slot]) return;
    if (vtable[d.slot] == d.function) {
        writePointer(&vtable[d.slot], g_tableOriginal[d.slot]);
    } else {
        TMVS_LOG("hook: vtable slot %d holds another mod's hook (%p): left in place", d.slot, vtable[d.slot]);
    }
}

// Hooks the methods the game's device calls. Inline on the code its table points to; a method
// that can't be hooked inline goes through the table's slot instead (logged). A method already
// hooked (the same code for a later device) is left as it is.
void hookDevice(IDirect3DDevice9* device) {
    void** vtable = *reinterpret_cast<void***>(device);
    // Where the table lives (d3d9.dll's image, or the heap: one per device) and what the game's
    // Reset and Present were before us: another mod's inline hook shows as a jump.
    char table[160], reset[220], present[220];
    describeAddress(vtable, table, sizeof(table));
    describeCode(vtable[kReset], reset, sizeof(reset));
    describeCode(vtable[kPresent], present, sizeof(present));
    TMVS_LOG("hook diag: vtable %s; Reset was %s; Present was %s", table, reset, present);
    int atEntry = 0, chained = 0, slots = 0, known = 0;
    for (const Detour& d : kDetours) {
        if (g_hosted && (d.slot == kReset || d.slot == kPresent)) continue; // the host's
        void* function = vtable[d.slot];
        SlotHooks& s = g_slots[d.slot];
        bool done = false;
        for (int i = 0; i < s.count && !done; i++) {
            if (s.hooks[i].function == function) {
                g_original[d.slot] = s.hooks[i].trampoline; // this device's calls go on into this one
                g_vtableSlot[d.slot] = false;
                done = true;
                known++;
            }
        }
        if (done) continue;
        if (function == d.function || function == reinterpret_cast<void*>(&presentTableDetour) ||
            function == reinterpret_cast<void*>(&resetTableDetour)) {
            known++; // our own detour in the table already (the fallback, or put there by diagFrame; same table)
            continue;
        }
        const char* why = "";
        // Code another slot shares (a common stub): a second jump would send one method's call
        // into the other's detour.
        // Through the vtable then, calling on past that jump (into its trampoline).
        bool shared = false;
        void* past = function;
        for (const Detour& other : kDetours) {
            const SlotHooks& o = g_slots[other.slot];
            for (int i = 0; i < o.count; i++) {
                if (o.hooks[i].function != function) continue;
                shared = true;
                past = o.hooks[i].trampoline;
            }
        }
        if (shared) why = "its code is another hooked method's";
        inlinehook::Hook hook;
        if (!shared && s.count < SlotHooks::kMax && inlinehook::install(function, d.function, hook, &why)) {
            s.hooks[s.count++] = hook;
            g_original[d.slot] = hook.trampoline;
            g_vtableSlot[d.slot] = false;
            g_inline = true;
            if (hook.chained) {
                chained++;
                char where[160];
                describeAddress(hook.previous, where, sizeof(where));
                TMVS_LOG("hook: slot %d starts with another mod's jump (to %s): chained, ours runs first, then theirs", d.slot, where);
            } else {
                atEntry++;
            }
            continue;
        }
        if (!shared && s.count >= SlotHooks::kMax) why = "too many method addresses for this slot";
        // Fallback: the table's slot (it may be rewritten under us: diagFrame writes it again).
        g_original[d.slot] = past;
        g_tableOriginal[d.slot] = function;
        g_vtableSlot[d.slot] = true;
        writePointer(&vtable[d.slot], d.function);
        slots++;
        char where[220];
        describeCode(function, where, sizeof(where));
        TMVS_LOG("hook: slot %d can't be hooked inline (%s; %s): hooked in the vtable instead", d.slot, why, where);
    }
    g_vtable = vtable;
    TMVS_LOG("hook: device %p methods hooked: %d inline at their entry, %d chained onto another mod's jump, %d through the vtable, "
             "%d already hooked",
             static_cast<void*>(device), atEntry, chained, slots, known);
}

// --- Device creation interception -------------------------------------------

using CreateDeviceFn = HRESULT(APIENTRY*)(IDirect3D9*, UINT, D3DDEVTYPE, HWND, DWORD, D3DPRESENT_PARAMETERS*, IDirect3DDevice9**);
constexpr int kCreateDeviceIndex = 16;

// The factories' method tables whose CreateDevice slot holds our detour (d3d9.dll's one table for
// every IDirect3D9; a second one only if another mod hands out a wrapper factory). Per table: what
// our detour calls on into, and what the slot held the first time (the way out when another hook
// that chains back into ours calls us again).
//
// The slot does not stay ours by itself: Windows' compatibility shims (apphelp.dll) write their own
// CreateDevice into it on every Direct3DCreate9 call, whoever makes that call, and another mod may
// write it too. A device created after that went around our detour: no game device, no menu, no
// effects (my test 2026-11-10 with CenterSpeed, whose own Direct3D start-up made ours run before the
// game's Direct3DCreate9). So the slot is checked again after every Direct3DCreate9 through the
// game's import and, until the game's device is there, every 50 ms (watchFactory); written over, ours
// goes in front again and calls on into what is there now.
struct FactoryTable {
    void** table = nullptr;
    CreateDeviceFn next = nullptr;
    CreateDeviceFn first = nullptr;
};
constexpr int kMaxFactoryTables = 4;
FactoryTable g_factoryTables[kMaxFactoryTables];
volatile LONG g_factoryTableCount = 0;
CreateDeviceFn g_realCreateDevice = nullptr; // set once the first table is ours (install's test)
volatile LONG g_factoryRewrites = 0;         // times the slot was found written over and ours put back
volatile LONG g_create9Calls = 0;            // Direct3DCreate9 calls through the game's import
volatile DWORD g_createDeviceThread = 0;     // the thread inside our detour's call on (re-entry test)
CreateDeviceFn g_d3d9CreateDevice = nullptr; // a slot value seen inside the system d3d9.dll: its own CreateDevice, chains to nobody
LARGE_INTEGER g_installTime = {};

bool inSystemD3D9(const void* address) {
    HMODULE module = nullptr;
    return address &&
           GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                              static_cast<LPCWSTR>(address), &module) &&
           module && module == proxy::systemD3D9();
}

FactoryTable* factoryTableOf(void** table) {
    const LONG count = g_factoryTableCount;
    for (LONG i = 0; i < count; i++) {
        if (g_factoryTables[i].table == table) return &g_factoryTables[i];
    }
    return nullptr;
}

// Another mod handed us the device it created (attachDevice).
static bool g_handedOver = false;

// Milliseconds since install(), for the log lines that tell the order of events.
long msSinceInstall() {
    if (!g_installTime.QuadPart) return 0;
    LARGE_INTEGER now, frequency;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&frequency);
    return static_cast<long>((now.QuadPart - g_installTime.QuadPart) * 1000 / frequency.QuadPart);
}

HRESULT APIENTRY createDeviceDetour(IDirect3D9* self, UINT adapter, D3DDEVTYPE type, HWND window, DWORD flags,
                                    D3DPRESENT_PARAMETERS* params, IDirect3DDevice9** out) {
    void* caller = _ReturnAddress();
    void** table = self ? *reinterpret_cast<void***>(self) : nullptr;
    const FactoryTable* entry = factoryTableOf(table);
    if (!entry) entry = &g_factoryTables[0];
    // Called again from inside our own call on: another hook written over ours (which we then
    // put in front again) chains back into ours. d3d9's own CreateDevice finishes the call (it
    // chains to nobody), else the slot's first value.
    const DWORD thread = GetCurrentThreadId();
    if (g_createDeviceThread == thread) {
        static bool s_logged = false;
        if (!s_logged) {
            s_logged = true;
            TMVS_LOG("hook: CreateDevice came back into ours from the hook after ours: finished by %s",
                     g_d3d9CreateDevice ? "d3d9's own CreateDevice" : "the slot's first value");
        }
        return (g_d3d9CreateDevice ? g_d3d9CreateDevice : entry->first)(self, adapter, type, window, flags, params, out);
    }
    char from[160];
    describeAddress(caller, from, sizeof(from));
    // The game renders with a hardware device that has a depth buffer. Other mods in the same
    // process (overlays such as Twinkie) create helper devices of their own - no depth, often
    // 0x0 or a reference device. Taking one of those for the game's moved every hook onto it:
    // no readable depth, F7/F8 dead.
    const bool gameDevice = type == D3DDEVTYPE_HAL && params && params->EnableAutoDepthStencil;
    if (!gameDevice) {
        g_createDeviceThread = thread;
        HRESULT hr = entry->next(self, adapter, type, window, flags, params, out);
        g_createDeviceThread = 0;
        TMVS_LOG("CreateDevice -> 0x%08lx flags=0x%lx type=%d %ux%u autoDepth=%d: not the game's device, left alone (called from %s, "
                 "%ld ms after the hook)",
                 hr, flags, static_cast<int>(type), params ? params->BackBufferWidth : 0, params ? params->BackBufferHeight : 0,
                 params ? params->EnableAutoDepthStencil : 0, from, msSinceInstall());
        return hr;
    }
    if (g_callbacks.adjustPresentParams) g_callbacks.adjustPresentParams(params);
    g_createDeviceThread = thread;
    HRESULT hr = entry->next(self, adapter, type, window, flags, params, out);
    g_createDeviceThread = 0;
    if (params) {
        TMVS_LOG("CreateDevice -> 0x%08lx flags=0x%lx %ux%u fmt=%s ms=%d autoDepth=%d %s windowed=%d (called from %s, %ld ms after the "
                 "hook)",
                 hr, flags, params->BackBufferWidth, params->BackBufferHeight, tracer::formatName(params->BackBufferFormat),
                 params->MultiSampleType, params->EnableAutoDepthStencil, tracer::formatName(params->AutoDepthStencilFormat),
                 params->Windowed, from, msSinceInstall());
    }
    if (SUCCEEDED(hr) && out && *out && g_handedOver && g_gameDevice == *out) {
        // Handed over by the mod whose CreateDevice we wrap (the VR mod) while it created it: hooked
        // and set up in attachDevice then. Since then that mod wrote its own methods into the
        // device's table, so hooking again would put our detours onto its methods as well (each call
        // through ours twice) and create our resources a second time: the game ended on the first
        // frame (a player's log, 2.0.2, Windows' compatibility shim on CreateDevice).
        TMVS_LOG("hook: the device %p was handed over by the mod that created it, during its creation: hooked then, left as it is",
                 static_cast<void*>(*out));
        return hr;
    }
    if (SUCCEEDED(hr) && out && *out) {
        g_gameDevice = *out;
        hookDevice(*out);
        if (g_callbacks.deviceCreated) {
            g_internal++;
            g_callbacks.deviceCreated(*out);
            g_internal--;
        }
    }
    return hr;
}

// Puts our detour into this factory's CreateDevice slot when something else is there. why: who
// asked (the log). True when the slot is ours afterwards.
bool patchFactory(IDirect3D9* factory, const char* why) {
    if (!factory) return false;
    void** vtable = nullptr;
    if (!readPointer(factory, reinterpret_cast<void**>(&vtable)) || !vtable) return false;
    void* now = nullptr;
    if (!readPointer(&vtable[kCreateDeviceIndex], &now)) return false;
    if (now == reinterpret_cast<void*>(&createDeviceDetour)) return true;
    if (!g_d3d9CreateDevice && inSystemD3D9(now)) g_d3d9CreateDevice = reinterpret_cast<CreateDeviceFn>(now);
    char tableAt[160], holder[220];
    describeAddress(vtable, tableAt, sizeof(tableAt));
    describeCode(now, holder, sizeof(holder));
    FactoryTable* entry = factoryTableOf(vtable);
    if (!entry) {
        if (g_factoryTableCount >= kMaxFactoryTables) return false;
        entry = &g_factoryTables[g_factoryTableCount];
        entry->table = vtable;
        entry->first = reinterpret_cast<CreateDeviceFn>(now);
        entry->next = entry->first;
        if (!writePointer(&vtable[kCreateDeviceIndex], reinterpret_cast<void*>(&createDeviceDetour))) return false;
        InterlockedIncrement(&g_factoryTableCount);
        if (!g_realCreateDevice) g_realCreateDevice = entry->next;
        TMVS_LOG("hook: IDirect3D9::CreateDevice hooked in the factory table at %s (%s, %ld ms after the hook started); the slot held %s",
                 tableAt, why, msSinceInstall(), holder);
        return true;
    }
    // Written over since: what is there now runs after ours.
    entry->next = reinterpret_cast<CreateDeviceFn>(now);
    if (!writePointer(&vtable[kCreateDeviceIndex], reinterpret_cast<void*>(&createDeviceDetour))) return false;
    const LONG rewrites = InterlockedIncrement(&g_factoryRewrites);
    if (rewrites <= 5) {
        TMVS_LOG("hook: IDirect3D9::CreateDevice in the factory table at %s was written over (%s, %ld ms after the hook started; now "
                 "%s): ours put in front again, it runs after ours%s",
                 tableAt, why, msSinceInstall(), holder, rewrites == 5 ? " (not logged again)" : "");
    }
    return true;
}

using Create9Fn = IDirect3D9*(WINAPI*)(UINT);
Create9Fn g_realCreate9 = nullptr;

IDirect3D9* WINAPI create9Detour(UINT sdk) {
    IDirect3D9* factory = g_realCreate9 ? g_realCreate9(sdk) : nullptr;
    const LONG calls = InterlockedIncrement(&g_create9Calls);
    if (calls <= 5) {
        char from[160];
        describeAddress(_ReturnAddress(), from, sizeof(from));
        TMVS_LOG("hook: Direct3DCreate9 through the game's import (call %ld, from %s, %ld ms after the hook started) -> %p", calls, from,
                 msSinceInstall(), static_cast<void*>(factory));
    }
    if (factory) patchFactory(factory, "the game's Direct3DCreate9");
    return factory;
}

// Until the game's device is there (at most 60 s): every 50 ms, is the CreateDevice slot still ours?
DWORD WINAPI watchFactory(LPVOID) {
    for (int i = 0; i < 1200 && !g_gameDevice; i++) {
        Sleep(50);
        const LONG count = g_factoryTableCount;
        for (LONG t = 0; t < count; t++) {
            void* now = nullptr;
            void** table = g_factoryTables[t].table;
            if (!readPointer(&table[kCreateDeviceIndex], &now) || now == reinterpret_cast<void*>(&createDeviceDetour)) continue;
            // A factory pointer is all patchFactory needs: a stand-in whose first field is the table.
            void* standIn = table;
            patchFactory(reinterpret_cast<IDirect3D9*>(&standIn), "found by the 50 ms check");
        }
    }
    return 0;
}

bool patchImport(const char* dll, const char* function, void* replacement, void** originalOut) {
    HMODULE base = GetModuleHandleW(nullptr);
    auto dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    if (!dos || dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    auto nt = reinterpret_cast<IMAGE_NT_HEADERS*>(reinterpret_cast<BYTE*>(base) + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;

    const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress) return false;

    auto import = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(reinterpret_cast<BYTE*>(base) + dir.VirtualAddress);
    for (; import->Name; import++) {
        const char* name = reinterpret_cast<const char*>(reinterpret_cast<BYTE*>(base) + import->Name);
        if (_stricmp(name, dll) != 0) continue;

        auto names = reinterpret_cast<IMAGE_THUNK_DATA*>(reinterpret_cast<BYTE*>(base) + import->OriginalFirstThunk);
        auto addresses = reinterpret_cast<IMAGE_THUNK_DATA*>(reinterpret_cast<BYTE*>(base) + import->FirstThunk);
        if (!import->OriginalFirstThunk) {
            // No name table (the 2006 engine's exes: ESWC, Sunrise, Original link without one): once loaded,
            // the address table holds the functions' addresses, not their names' RVAs. Reading them as
            // names ran off into whatever lies at exe base + address (an access violation once this DLL
            // loaded high). The entry is found by the function's address instead.
            HMODULE module = GetModuleHandleA(dll);
            void* target = module ? reinterpret_cast<void*>(GetProcAddress(module, function)) : nullptr;
            if (!target) continue;
            for (; addresses->u1.Function; addresses++) {
                if (reinterpret_cast<void*>(addresses->u1.Function) != target) continue;
                *originalOut = target;
                return writePointer(reinterpret_cast<void**>(&addresses->u1.Function), replacement);
            }
            continue;
        }

        for (; names->u1.AddressOfData; names++, addresses++) {
            if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) continue;
            auto named = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(reinterpret_cast<BYTE*>(base) + names->u1.AddressOfData);
            if (strcmp(named->Name, function) != 0) continue;

            *originalOut = reinterpret_cast<void*>(addresses->u1.Function);
            return writePointer(reinterpret_cast<void**>(&addresses->u1.Function), replacement);
        }
    }
    return false;
}

} // namespace

bool patchGameImport(const char* dll, const char* function, void* replacement, void** originalOut) {
    return patchImport(dll, function, replacement, originalOut);
}

// Another mod that creates the game's device itself (the VR mod, TMFOXR, hands the game a wrapper
// factory over a D3D9On12 factory) can pass that device here, so it is hooked although our
// Direct3DCreate9 / CreateDevice detours never saw it. Call it right after the device was created
// and before the other mod writes its own hooks into the device's method table.
// observeOnly: only the callbacks that watch (Present, Reset, device created) stay; everything that
// substitutes the game's render targets, depth buffers, viewports or draws is switched off.
static EyeProviderFn g_eyeProvider = nullptr;
EyeProviderFn eyeProvider() { return g_eyeProvider; }
void setEyeProvider(EyeProviderFn fn) { g_eyeProvider = fn; }
static ScenePhaseFn g_sceneBegin = nullptr;
static ScenePhaseFn g_sceneEnd = nullptr;
ScenePhaseFn sceneBegin() { return g_sceneBegin; }
ScenePhaseFn sceneEnd() { return g_sceneEnd; }
void setSceneCallbacks(ScenePhaseFn begin, ScenePhaseFn end) {
    g_sceneBegin = begin;
    g_sceneEnd = end;
}
static bool g_observeOnly = false;
bool observeOnly() { return g_observeOnly; }
bool handedOver() { return g_handedOver; }

// Watch only: everything that substitutes the game's targets, depth, viewports or draws goes.
static void dropSubstitutions() {
    g_callbacks.adjustPresentParams = nullptr;
    g_callbacks.createDepthStencil = nullptr;
    g_callbacks.setDepthStencil = nullptr;
    g_callbacks.setRenderTarget = nullptr;
    g_callbacks.draw = nullptr;
    g_callbacks.drawDone = nullptr;
    g_callbacks.redrawBegin = nullptr;
    g_callbacks.redrawEnd = nullptr;
    g_callbacks.drawIndexed = nullptr;
    g_callbacks.skipDraw = nullptr;
    g_callbacks.setTransform = nullptr;
    g_callbacks.setLight = nullptr;
    g_callbacks.clear = nullptr;
    g_callbacks.createPixelShader = nullptr;
    g_callbacks.setViewport = nullptr;
    g_callbacks.getViewport = nullptr;
    g_callbacks.setScissorRect = nullptr;
    g_callbacks.getScissorRect = nullptr;
    g_callbacks.clearRects = nullptr;
    g_callbacks.stretchRects = nullptr;
    g_callbacks.otherModRenderTarget = nullptr;
}

bool attachDevice(IDirect3DDevice9* device, bool observeOnly) {
    if (!device) return false;
    if (g_gameDevice == device) {
        // We saw it created ourselves (the VR mod from the mod loader leaves our Direct3DCreate9 in
        // place): hooked fully already, its depth buffer swapped for our readable one. The VR mod's
        // call still says it runs, and watch only must hold here too: the depth goes back to the
        // game's own before the VR mod sets up its eye targets from it (it made them INTZ, and the
        // effects ran in the eyes with Effects in VR off; my SteamVR test).
        TMVS_LOG("attach: device %p handed over by another mod, already hooked by us (%s)", static_cast<void*>(device),
                 observeOnly ? "observe only from now on: the game's depth buffer back, no render target, depth or draw changes" : "full");
        g_handedOver = true;
        if (observeOnly && !g_observeOnly) {
            g_observeOnly = true;
            dropSubstitutions();
            g_internal++;
            depth::restoreGameDepth(device);
            g_internal--;
        }
        return true;
    }
    if (g_gameDevice) {
        TMVS_LOG("attach: already hooked to device %p, not attaching %p", static_cast<void*>(g_gameDevice), static_cast<void*>(device));
        return false;
    }
    TMVS_LOG("attach: device %p handed over by another mod (%s)", static_cast<void*>(device),
             observeOnly ? "observe only: no render target, depth or draw changes" : "full");
    g_observeOnly = observeOnly;
    g_handedOver = true;
    if (observeOnly) dropSubstitutions();
    g_gameDevice = device;
    hookDevice(device);
    if (g_callbacks.deviceCreated) {
        g_internal++;
        g_callbacks.deviceCreated(device);
        g_internal--;
    }
    return true;
}

bool install(const DeviceCallbacks& callbacks) {
    g_callbacks = callbacks;
    if (g_realCreateDevice) return true;
    if (!g_installTime.QuadPart) QueryPerformanceCounter(&g_installTime);

    if (!g_realCreate9) {
        bool imported = patchImport("d3d9.dll", "Direct3DCreate9", reinterpret_cast<void*>(&create9Detour),
                                    reinterpret_cast<void**>(&g_realCreate9));
        char held[160] = "-";
        if (imported) describeAddress(reinterpret_cast<void*>(g_realCreate9), held, sizeof(held));
        TMVS_LOG("hook: Direct3DCreate9 import %s%s%s", imported ? "patched (it led to " : "not found", imported ? held : "",
                 imported ? ")" : "");
    }

    // The game's device is hooked when the game creates it (createDeviceDetour). The factory's
    // table is shared by every IDirect3D9, so patching our own covers the game's too (as long as
    // nothing writes over the slot: see watchFactory). There is no probe device any more: hooking a
    // probe's methods at boot raced other mods hooking the same code from their own threads in that
    // moment (CenterSpeed), and a probe with software vertex processing has other methods than the
    // game's device.
    // The system d3d9 by full path: in standalone mode this DLL is "d3d9.dll" itself.
    if (IDirect3D9* d3d = proxy::createDirect3D9(D3D_SDK_VERSION)) {
        patchFactory(d3d, "our own factory");
        d3d->Release();
        // Our own Direct3DCreate9 just now may have been the one that put a shim's CreateDevice back.
        if (g_factoryTableCount > 0) {
            void* standIn = g_factoryTables[0].table;
            patchFactory(reinterpret_cast<IDirect3D9*>(&standIn), "after our own factory's release");
        }
    } else {
        TMVS_LOG("hook: our own Direct3DCreate9 failed (%ld ms after the hook started)", msSinceInstall());
    }
    if (g_realCreateDevice && !g_gameDevice) {
        if (HANDLE thread = CreateThread(nullptr, 0, watchFactory, nullptr, 0, nullptr)) CloseHandle(thread);
    }
    return g_realCreateDevice != nullptr;
}

bool attachMissedDevice(IDirect3DDevice9* device, const char* where) {
    if (!device || g_gameDevice) return false;
    // Which way did the game's CreateDevice go? The factory slot as it is now, and how often it was
    // put back.
    char slot[220] = "no factory table hooked";
    if (g_factoryTableCount > 0) {
        void* now = nullptr;
        if (readPointer(&g_factoryTables[0].table[kCreateDeviceIndex], &now)) {
            if (now == reinterpret_cast<void*>(&createDeviceDetour)) snprintf(slot, sizeof(slot), "ours");
            else describeCode(now, slot, sizeof(slot));
        }
    }
    TMVS_LOG("hook: the game's device %p (read from %s) was created without passing our CreateDevice hook (%ld ms after the hook "
             "started; Direct3DCreate9 through the game's import %ld times; the factory's CreateDevice slot now: %s; put back %ld "
             "times): hooked now, late",
             static_cast<void*>(device), where, msSinceInstall(), static_cast<long>(g_create9Calls), slot,
             static_cast<long>(g_factoryRewrites));
    g_gameDevice = device;
    hookDevice(device);
    if (g_callbacks.deviceCreated) {
        g_internal++;
        g_callbacks.deviceCreated(device);
        g_internal--;
    }
    return true;
}

// --- Hosted (Horizon Host owns Direct3DCreate9, CreateDevice, Present and Reset) ---------------

namespace {
D3DPRESENT_PARAMETERS g_hostedParams = {}; // the last parameters adjusted (for the Reset line)
bool g_hostedHaveParams = false;
} // namespace

void installHosted(const DeviceCallbacks& callbacks) {
    g_callbacks = callbacks;
    g_hosted = true;
    if (!g_installTime.QuadPart) QueryPerformanceCounter(&g_installTime);
    TMVS_LOG("hook: hosted by Horizon Host: its Direct3D hook creates the device and calls our Present and Reset; "
             "the device's other methods are hooked here once it exists");
}

bool hosted() {
    return g_hosted;
}

bool hostedDeviceCreated(IDirect3DDevice9* device, const D3DPRESENT_PARAMETERS* params) {
    if (!g_hosted || !device || device == g_gameDevice) return false;
    if (g_gameDevice) {
        TMVS_LOG("hook: hosted: the game made a new device %p (was %p): hooks moved to it", static_cast<void*>(device),
                 static_cast<void*>(g_gameDevice));
    } else if (params) {
        TMVS_LOG("hook: hosted: the game's device %p created (%ux%u fmt=%s ms=%d autoDepth=%d %s windowed=%d)", static_cast<void*>(device),
                 params->BackBufferWidth, params->BackBufferHeight, tracer::formatName(params->BackBufferFormat), params->MultiSampleType,
                 params->EnableAutoDepthStencil, tracer::formatName(params->AutoDepthStencilFormat), params->Windowed);
    } else {
        // The plugins were loaded after the game made its device (the host hands it over at once): MSAA
        // and the game's depth buffer are as the game made them until its next Reset.
        TMVS_LOG("hook: hosted: the game's device %p existed already when the modules loaded: hooked late, the depth "
                 "buffer is swapped from the game's next depth bind on",
                 static_cast<void*>(device));
    }
    g_gameDevice = device;
    g_device = device;
    hookDevice(device);
    if (g_callbacks.deviceCreated) {
        g_internal++;
        g_callbacks.deviceCreated(device);
        g_internal--;
    }
    return true;
}

void hostedAdjustPresentParams(D3DPRESENT_PARAMETERS* params) {
    if (!g_hosted || !params) return;
    if (g_callbacks.adjustPresentParams) g_callbacks.adjustPresentParams(params);
    g_hostedParams = *params;
    g_hostedHaveParams = true;
}

void hostedBeforeReset(IDirect3DDevice9* device) {
    if (!g_hosted || foreignDevice(device)) return;
    g_inAhead = true;
    if (g_callbacks.preReset) g_callbacks.preReset();
    freeLeftoverTargets("before the Reset");
    g_inAhead = false;
}

void hostedAfterReset(IDirect3DDevice9* device, HRESULT hr) {
    if (!g_hosted || foreignDevice(device)) return;
    g_releasedAhead = FAILED(hr); // failed: ours stay released until the device works again
    static unsigned s_failed = 0; // failed Resets in a row
    if (FAILED(hr) && s_failed++ > 0) return; // logged at the first of the series
    const D3DPRESENT_PARAMETERS& p = g_hostedParams;
    TMVS_LOG("Reset -> 0x%08lx (%ux%u fmt=%s ms=%d autoDepth=%d %s windowed=%d; through Horizon Host)", hr,
             g_hostedHaveParams ? p.BackBufferWidth : 0, g_hostedHaveParams ? p.BackBufferHeight : 0, tracer::formatName(p.BackBufferFormat),
             p.MultiSampleType, p.EnableAutoDepthStencil, tracer::formatName(p.AutoDepthStencilFormat), p.Windowed);
    if (FAILED(hr)) {
        const HRESULT coop = device->TestCooperativeLevel();
        TMVS_LOG("Reset failed: 0x%08lx %s, TestCooperativeLevel 0x%08lx. Usually a D3DPOOL_DEFAULT resource still alive (this "
                 "mod's or another's); the next failures in a row are not logged",
                 hr, resultName(hr), coop);
        logMemory("after the failed reset");
        g_hostDrawing = false;
        return;
    }
    g_hostDrawing = false; // a Reset between our Present and post_present: the next frame is the game's
    if (s_failed) TMVS_LOG("Reset: worked again after %u failed in a row", s_failed);
    s_failed = 0;
    g_device = device;
    logMemory("after reset");
    if (g_callbacks.postReset) {
        g_internal++;
        g_callbacks.postReset(device);
        g_internal--;
    }
}

void hostedPresent(IDirect3DDevice9* device) {
    if (!g_hosted || !device || foreignDevice(device)) return;
    InterlockedIncrement(&g_diagPresents);
    g_device = device;
    if (g_callbacks.present && !g_releasedAhead) {
        perfcpu::ModScope mod; // the mod's Present work (the perf line); Horizon Host calls the driver's Present after
        g_internal++;
        g_callbacks.present(device);
        g_internal--;
    }
    if (tracingGame(device)) tracer::event("Present");
    tracer::onPresent(device);
    drawStatsFrame();
    // What comes now until post_present is the host's interface.
    if (g_hostPostPresent) g_hostDrawing = true;
}

void hostedPostPresent(IDirect3DDevice9* device) {
    if (!g_hosted || foreignDevice(device)) return;
    g_hostDrawing = false;
    // Once, for the check that the fence holds: the host drew this much between the two calls.
    static bool s_logged = false;
    if (!s_logged && g_hostDraws > 0) {
        s_logged = true;
        TMVS_LOG("hook: the host's interface drew %ld draws between our Present and its post_present: left to it (no callback sees them)",
                 g_hostDraws);
    }
}

void setHostPostPresent(bool calls) {
    if (calls == g_hostPostPresent) return;
    g_hostPostPresent = calls;
    if (!calls) g_hostDrawing = false;
    TMVS_LOG("hook: the host %s post_present: %s", calls ? "calls" : "doesn't call",
             calls ? "its interface's draws between our Present and it are not the game's" : "every draw counts as the game's (as before)");
}

long hostDrawsSkipped() {
    return g_hostDraws;
}

bool hasGameDevice() {
    return g_gameDevice != nullptr;
}

bool gameTargetCreation(const IDirect3DBaseTexture9* texture, UINT* levels, DWORD* usage) {
    if (!texture) return false;
    // The newest first: a texture freed and another made at its address takes the newer entry.
    for (unsigned i = 1; i <= kTargetCreations; i++) {
        const TargetCreation& c = g_targetCreations[(g_targetCreationNext - i) % kTargetCreations];
        if (c.texture != texture) continue;
        *levels = c.levels;
        *usage = c.usage;
        return true;
    }
    return false;
}

// --- Our Present and Reset back into the chain (src/devicechain.h) -------------------------------
namespace {

devicechain::TableEntry& tableEntry(Slot slot) {
    return slot == kReset ? g_tableReset : g_tablePresent;
}

void* tableDetour(Slot slot) {
    return slot == kReset ? reinterpret_cast<void*>(&resetTableDetour) : reinterpret_cast<void*>(&presentTableDetour);
}

bool writeSlot(void** at, void* value) {
    return writePointer(at, value);
}

// Every inline hook of ours on this slot's code still has its jump (false when there is none).
bool inlineIntact(Slot slot) {
    const SlotHooks& s = g_slots[slot];
    if (!s.count) return false;
    for (int i = 0; i < s.count; i++) {
        if (!inlinehook::intact(s.hooks[i])) return false;
    }
    return true;
}

devicechain::Holder holderOf(Slot slot, void** table, void* now) {
    const SlotHooks& s = g_slots[slot];
    bool ourCode = false, intact = false;
    for (int i = 0; i < s.count; i++) {
        if (s.hooks[i].function != now) continue;
        ourCode = true;
        intact = inlinehook::intact(s.hooks[i]);
    }
    const Detour* d = detourOf(slot);
    return devicechain::classify(tableEntry(slot), table, now, g_vtableSlot[slot] && d ? d->function : nullptr, ourCode, intact);
}

bool gameTable(void*** table) {
    if (g_hosted || !g_gameDevice) return false;
    return readPointer(g_gameDevice, reinterpret_cast<void**>(table)) && *table;
}

// Our table detour in front of what the slot holds now (logged).
bool insertIntoTable(Slot slot, void** table, void* now, const char* why) {
    devicechain::TableEntry& e = tableEntry(slot);
    if (!devicechain::insert(e, table, slot, tableDetour(slot), now, &writeSlot)) return false;
    char holder[220];
    describeCode(now, holder, sizeof(holder));
    TMVS_LOG("hook: our %s put into the device's method table in front of %s, which it calls on (%s; %d of at most %d times)",
             slot == kReset ? "Reset" : "Present", holder, why, e.inserts, devicechain::kMaxInserts);
    return true;
}

// diagFrame: no Present through any of our entries for 120 engine frames.
void presentsGoAround() {
    void** table = nullptr;
    void* present = nullptr;
    if (!gameTable(&table) || !readPointer(&table[kPresent], &present)) return;
    if (!devicechain::presentNeedsInsert(holderOf(kPresent, table, present), devicechain::kFramesWithoutPresent, g_tablePresent)) return;
    if (!insertIntoTable(kPresent, table, present, "no Present came through our hook for 120 engine frames")) return;
    // Reset with it: the code our Reset jump is on may be written over the same way (RivaTuner did, at the first Reset).
    void* reset = nullptr;
    if (!readPointer(&table[kReset], &reset) || g_tableReset.inserts >= devicechain::kMaxInserts) return;
    const devicechain::Holder h = holderOf(kReset, table, reset);
    if (h != devicechain::Holder::OurTable && h != devicechain::Holder::OnTopOfOurs) insertIntoTable(kReset, table, reset, "with our Present");
}

bool tableHolds(Slot slot) {
    void** table = nullptr;
    void* now = nullptr;
    return gameTable(&table) && readPointer(&table[slot], &now) && holderOf(slot, table, now) == devicechain::Holder::OurTable;
}

void checkResetPath(IDirect3DDevice9* device) {
    void** table = nullptr;
    void* reset = nullptr;
    if (device != g_gameDevice || !gameTable(&table) || !readPointer(&table[kReset], &reset)) return;
    if (!devicechain::resetNeedsInsert(holderOf(kReset, table, reset), inlineIntact(kReset), g_tableReset)) return;
    insertIntoTable(kReset, table, reset, "the device needs a Reset and the jump of ours on Reset's code is gone");
}

} // namespace

void remove() {
    // Our table detours out while they are still in the slot (another mod's hook on top of them calls them: left).
    for (Slot slot : {kReset, kPresent}) {
        devicechain::TableEntry& e = tableEntry(slot);
        void* now = nullptr;
        if (e.table && readPointer(&e.table[slot], &now) && !devicechain::remove(e, now, &writeSlot)) {
            TMVS_LOG("hook: another mod's hook sits on our %s in the device's method table: left in place", slot == kReset ? "Reset" : "Present");
        }
        e.table = nullptr;
    }
    // The second hooks (LateCopy) out again while they are still ours (their jump into this module).
    for (int which = 0; which < 2; which++) {
        unsigned char* site = g_bodySite[which];
        if (!site) continue;
        void* stub = which ? reinterpret_cast<void*>(&bodyStubDIP) : reinterpret_cast<void*>(&bodyStubDP);
        int32_t to = 0;
        memcpy(&to, site + 1, 4);
        DWORD old = 0;
        if (site[0] == 0xE9 && site + 5 + to == stub && VirtualProtect(site, g_bodySize[which], PAGE_EXECUTE_READWRITE, &old)) {
            memcpy(site, g_bodySaved[which], g_bodySize[which]);
            VirtualProtect(site, g_bodySize[which], old, &old);
            FlushInstructionCache(GetCurrentProcess(), site, g_bodySize[which]);
        } else {
            TMVS_LOG("hook: another mod's hook sits on our second hook in slot %d: left in place", which ? 82 : 81);
        }
        g_bodySite[which] = nullptr;
        g_bodyTried[which] = false;
    }
    for (const Detour& d : kDetours) {
        SlotHooks& s = g_slots[d.slot];
        for (int i = 0; i < s.count; i++) {
            if (!inlinehook::remove(s.hooks[i]) && s.hooks[i].site) {
                TMVS_LOG("hook: slot %d: another mod's hook sits on ours: left in place", d.slot);
            }
        }
        s.count = 0;
        if (g_vtable) restoreSlot(g_vtable, d);
    }
    g_vtable = nullptr;
}

void logMemory(const char* when) {
    char memory[200];
    formatMemory(memory, sizeof(memory), g_device);
    TMVS_LOG("memory %s: %s", when, memory);
}

namespace {

bool hookedCode(Slot slot, void* function) {
    const SlotHooks& s = g_slots[slot];
    for (int i = 0; i < s.count; i++) {
        if (s.hooks[i].function == function) return true;
    }
    return false;
}

} // namespace

void diagFrame() {
    if (!g_gameDevice || (!g_inline && !g_vtable)) return;
    // 1. Does the game's device table still lead into our hooks? An inline-hooked slot: the table
    // points to the code we hooked (or to another mod's vtable hook, which calls on into it: only
    // logged, hooking that too would run ours twice). A vtable slot: our detour; back to the
    // game's own pointer means the table was rewritten (seen with CenterSpeed): written again.
    void* table = nullptr;
    const bool readable = readPointer(g_gameDevice, &table);
    int elsewhere = 0, rewritten = 0, first = -1;
    void* firstAt = nullptr;
    if (readable) {
        void** t = static_cast<void**>(table);
        for (const Detour& d : kDetours) {
            if (g_hosted && (d.slot == kReset || d.slot == kPresent)) continue; // the host's
            void* now = nullptr;
            if (!readPointer(&t[d.slot], &now) || now == d.function) continue;
            if ((d.slot == kReset || d.slot == kPresent) && now == tableEntry(d.slot).detour) continue;
            if (g_vtableSlot[d.slot]) {
                if (now == g_tableOriginal[d.slot] && t == g_vtable && writePointer(&t[d.slot], d.function)) {
                    rewritten++;
                    continue;
                }
            } else if (hookedCode(d.slot, now)) {
                continue;
            }
            elsewhere++;
            if (first < 0) {
                first = d.slot;
                firstAt = now;
            }
        }
    }
    // Reset and Present inline: our jump still at their entry, or another mod's on top of it (or our
    // detour in the method table, put there when the jump was found gone).
    bool resetIntact = true, presentIntact = true;
    for (int i = 0; i < g_slots[kReset].count; i++) resetIntact = resetIntact && inlinehook::intact(g_slots[kReset].hooks[i]);
    for (int i = 0; i < g_slots[kPresent].count; i++) presentIntact = presentIntact && inlinehook::intact(g_slots[kPresent].hooks[i]);
    resetIntact = resetIntact || tableHolds(kReset);
    presentIntact = presentIntact || tableHolds(kPresent);
    const int state = (readable ? 0 : 1) | (elsewhere ? 2 : 0) | (resetIntact ? 0 : 4) | (presentIntact ? 0 : 8);
    static int s_state = 0;
    if (rewritten && diagLineAllowed()) {
        TMVS_LOG("hook diag: the game's device table had the game's own pointers back in %d of our vtable slots: hooked again", rewritten);
    }
    if (state != s_state && diagLineAllowed()) {
        s_state = state;
        if (state == 0) {
            TMVS_LOG("hook diag: the game's device leads into our hooks again");
        } else {
            char where[220] = "-", resetAt[220] = "-", presentAt[220] = "-";
            if (elsewhere) describeCode(firstAt, where, sizeof(where));
            if (!resetIntact) describeCode(g_slots[kReset].hooks[0].site, resetAt, sizeof(resetAt));
            if (!presentIntact) describeCode(g_slots[kPresent].hooks[0].site, presentAt, sizeof(presentAt));
            TMVS_LOG("hook diag: device %p %s; %d slots point elsewhere (first slot %d: %s); Reset entry %s; Present entry %s",
                     static_cast<void*>(g_gameDevice), readable ? "readable" : "not readable", elsewhere, first, where,
                     resetIntact ? "ours" : resetAt, presentIntact ? "ours" : presentAt);
        }
    }

    // 2. Engine frames without a Present through our detour: the game draws, but its Presents go
    // around us (or never come).
    static LONG s_lastPresents = -1;
    static unsigned s_framesWithout = 0;
    static bool s_silent = false;
    const LONG presents = g_diagPresents;
    if (presents != s_lastPresents) {
        if (s_silent && diagLineAllowed()) {
            TMVS_LOG("hook diag: Presents through our hook again after %u engine frames without (%ld so far)", s_framesWithout,
                     static_cast<long>(presents));
        }
        s_lastPresents = presents;
        s_framesWithout = 0;
        s_silent = false;
    } else if (++s_framesWithout == devicechain::kFramesWithoutPresent) {
        s_silent = true;
        if (diagLineAllowed()) {
            TMVS_LOG("hook diag: 120 engine frames without a Present through our hook (%ld so far): the game's Presents go around "
                     "it, or it draws without presenting",
                     static_cast<long>(presents));
        }
        // Around it: our Present (and Reset) in front of what the device's table holds now, once per
        // such stretch (src/devicechain.h). A game that just doesn't present loses nothing by it.
        presentsGoAround();
    }
}

const void* foreignDrawCaller() { return g_foreignCaller; }
void setRedrawForOtherMods(bool on) { g_redrawForOtherMods = on; }
void setBareRedraws(bool on) { g_bareRedraws = on; }
void setLateCopy(bool on) { g_lateMode = on; }

void beginInternal() {
    g_internal++;
}

void endInternal() {
    g_internal--;
}

} // namespace hook
} // namespace tmshaders

// For another mod: GetProcAddress(TMVibrantShaders.dll, "TMVS_AttachDevice"). mode 1 = our setting
// decides (Effects in VR, settings.ini VrEffects: off = observe only, the menu alone), 2 = full
// whatever it says. Returns 1 when the device is hooked. (__declspec(dllexport) on these __cdecl
// functions already exports the plain names GetProcAddress asks for.)
extern "C" __declspec(dllexport) int TMVS_AttachDevice(IDirect3DDevice9* device, int mode) {
    const bool full = mode == 2 || tmshaders::Config::get().settings.vrEffects;
    return tmshaders::hook::attachDevice(device, !full) ? 1 : 0;
}

// For the VR mod: draws the F8 menu once, into targets it sets up through prepare/finish (pass 0 the
// headset layer, 1 the desktop mirror). Returns 1 when something was drawn into the headset layer.
extern "C" __declspec(dllexport) int TMVS_DrawOverlay(IDirect3DDevice9* device, int (*prepare)(void*, int),
                                                      void (*finish)(void*, int), void* user) {
    if (!device || !prepare) return 0;
    tmshaders::overlay::ExternalTarget ext;
    ext.prepare = prepare;
    ext.finish = finish;
    ext.user = user;
    tmshaders::overlay::setExternal(&ext);
    tmshaders::hook::beginInternal();
    tmshaders::overlay::draw(device);
    tmshaders::hook::endInternal();
    tmshaders::overlay::setExternal(nullptr);
    return ext.drew ? 1 : 0;
}

// For the VR mod: how to get each eye's camera (see hook.h). Without it TMVS shades the one camera it sees.
extern "C" __declspec(dllexport) void TMVS_SetEyeProvider(tmshaders::hook::EyeProviderFn fn) {
    tmshaders::hook::setEyeProvider(fn);
}

// For the VR mod: before and after TMVS shades a stereo frame (see hook.h).
extern "C" __declspec(dllexport) void TMVS_SetSceneCallbacks(tmshaders::hook::ScenePhaseFn begin, tmshaders::hook::ScenePhaseFn end) {
    tmshaders::hook::setSceneCallbacks(begin, end);
}
