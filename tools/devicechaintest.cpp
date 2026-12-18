// Tests the rule that keeps our Present and Reset in the device's call chain (src/devicechain.h) with the
// three hooks of my session 2026-12-17 on fake device methods: d3d9's Present and Reset (hot-patch
// prologue), RivaTuner (an inline jump at d3d9's entry that it writes back over ours), Horizon Host (its
// detour in the method table, re-entry goes to the slot's first value; its old rule and its new one) and
// this mod (an inline hook on the code the table points to, plus the table detour of devicechain.h, built
// the way src/hook.cpp builds its own). Both orders of startup, the re-insert after RivaTuner cut us out,
// the table put back after a failed Reset, a hook on top of ours that calls back into it (no cycle), and
// the removal at the end. Every Present and Reset must reach each hook exactly once.
// 32-bit only. Exit code 0 = all passed. No files written.
#include "devicechain.h"
#include "inlinehook.h"
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <windows.h>

using namespace tmshaders;

static int g_failed = 0;
#define CHECK(...) \
    do { \
        if (!(__VA_ARGS__)) { \
            printf("FAIL line %d: %s\n", __LINE__, #__VA_ARGS__); \
            g_failed++; \
        } \
    } while (0)

using Fn = int(__stdcall*)(int*);
constexpr int kReset = 16, kPresent = 17;

// --- Counters: who ran for the last call ----------------------------------------------------------
struct Runs {
    int d3d9 = 0, rtss = 0, host = 0, tmvs = 0, other = 0;
};
static Runs g_present, g_reset;
static int __stdcall d3d9PresentBody(int*) { return ++g_present.d3d9; }
static int __stdcall d3d9ResetBody(int*) { return ++g_reset.d3d9; }

// d3d9's methods: mov edi, edi / push ebp / mov ebp, esp, as d3d9.dll has them. One pair per scenario
// (the hooks write into their code); the mov ecx, n keeps the linker from folding the identical copies
// into one function.
#define D3D9_METHODS(n) \
    __declspec(naked) int __stdcall d3d9Present##n(int*) { \
        __asm mov edi, edi __asm push ebp __asm mov ebp, esp __asm mov ecx, n __asm push dword ptr [ebp + 8] __asm call d3d9PresentBody __asm pop ebp \
        __asm ret 4 \
    } \
    __declspec(naked) int __stdcall d3d9Reset##n(int*) { \
        __asm mov edi, edi __asm push ebp __asm mov ebp, esp __asm mov ecx, n __asm push dword ptr [ebp + 8] __asm call d3d9ResetBody __asm pop ebp \
        __asm ret 4 \
    }
D3D9_METHODS(1)
D3D9_METHODS(2)
D3D9_METHODS(3)
D3D9_METHODS(4)
D3D9_METHODS(5)

// --- RivaTuner: an inline jump at d3d9's entry, written back over whatever is there later ----------
struct Rtss {
    inlinehook::Hook present, reset;
} g_rtss;
static int __stdcall rtssPresent(int* d) {
    g_present.rtss++;
    return reinterpret_cast<Fn>(g_rtss.present.trampoline)(d);
}
static int __stdcall rtssReset(int* d) {
    g_reset.rtss++;
    return reinterpret_cast<Fn>(g_rtss.reset.trampoline)(d);
}
static void writeJump(void* at, void* to) {
    unsigned char jump[5] = {0xE9};
    const int32_t rel = static_cast<int32_t>(reinterpret_cast<intptr_t>(to) - (reinterpret_cast<intptr_t>(at) + 5));
    memcpy(jump + 1, &rel, 4);
    DWORD old = 0;
    VirtualProtect(at, 5, PAGE_EXECUTE_READWRITE, &old);
    memcpy(at, jump, 5);
    VirtualProtect(at, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), at, 5);
}
static void rtssHook(void* present, void* reset) {
    const char* why = nullptr;
    CHECK(inlinehook::install(present, reinterpret_cast<void*>(&rtssPresent), g_rtss.present, &why));
    CHECK(inlinehook::install(reset, reinterpret_cast<void*>(&rtssReset), g_rtss.reset, &why));
}
// What RivaTuner did a few seconds in, and again at the first Reset: its own jump back at the entry.
static void rtssReassert(void* present, void* reset) {
    if (present) writeJump(present, reinterpret_cast<void*>(&rtssPresent));
    if (reset) writeJump(reset, reinterpret_cast<void*>(&rtssReset));
}

// --- Horizon Host: its detours in the table; a call that comes back into them goes to the slot's first value
struct Host {
    Fn firstPresent = nullptr, nextPresent = nullptr, firstReset = nullptr, nextReset = nullptr;
    int presents = 0;      // Presents that reached it (its new rule's evidence)
    int lastPresents = 0;
} g_host;
thread_local int t_hostPresent = 0, t_hostReset = 0;
static int __stdcall hostPresentBody(int* d) {
    if (t_hostPresent) return g_host.firstPresent(d);
    ++t_hostPresent;
    g_present.host++;
    g_host.presents++;
    const int r = g_host.nextPresent(d);
    --t_hostPresent;
    return r;
}
static int __stdcall hostResetBody(int* d) {
    if (t_hostReset) return g_host.firstReset(d);
    ++t_hostReset;
    g_reset.host++;
    const int r = g_host.nextReset(d);
    --t_hostReset;
    return r;
}
// The host's detours with a prologue this mod can hook inline (as it hooks HorizonHost.dll's in the game).
__declspec(naked) int __stdcall hostPresent(int*) {
    __asm { mov edi, edi }
    __asm { push ebp }
    __asm { mov ebp, esp }
    __asm { pop ebp }
    __asm { jmp hostPresentBody }
}
__declspec(naked) int __stdcall hostReset(int*) {
    __asm { mov edi, edi }
    __asm { push ebp }
    __asm { mov ebp, esp }
    __asm { pop ebp }
    __asm { jmp hostResetBody }
}
static void hostHook(void** table, bool present = true, bool reset = true) {
    if (!g_host.firstPresent) g_host.firstPresent = reinterpret_cast<Fn>(table[kPresent]);
    if (!g_host.firstReset) g_host.firstReset = reinterpret_cast<Fn>(table[kReset]);
    if (present && table[kPresent] != reinterpret_cast<void*>(&hostPresent)) {
        g_host.nextPresent = reinterpret_cast<Fn>(table[kPresent]);
        table[kPresent] = reinterpret_cast<void*>(&hostPresent);
    }
    if (reset && table[kReset] != reinterpret_cast<void*>(&hostReset)) {
        g_host.nextReset = reinterpret_cast<Fn>(table[kReset]);
        table[kReset] = reinterpret_cast<void*>(&hostReset);
    }
}
// Its 500 ms check. Old (0.4.3 and before): not ours, ours in front again. New: the slot's first value
// back (taken out): in front again; another mod's pointer: left while Presents still reach the host.
static void hostWatchOld(void** table) {
    if (table[kPresent] != reinterpret_cast<void*>(&hostPresent) || table[kReset] != reinterpret_cast<void*>(&hostReset)) hostHook(table);
}
static void hostWatchNew(void** table) {
    const bool reached = g_host.presents != g_host.lastPresents;
    g_host.lastPresents = g_host.presents;
    auto needs = [&](void* now, void* ours, Fn first) { return now != ours && (now == reinterpret_cast<void*>(first) || !reached); };
    hostHook(table, needs(table[kPresent], reinterpret_cast<void*>(&hostPresent), g_host.firstPresent),
             needs(table[kReset], reinterpret_cast<void*>(&hostReset), g_host.firstReset));
}

// --- This mod, as src/hook.cpp builds it --------------------------------------------------------
struct Tmvs {
    inlinehook::Hook present, reset;
    devicechain::TableEntry tablePresent, tableReset;
    unsigned framesWithout = 0;
    int presentsSeen = 0, lastPresentsSeen = 0;
} g_tmvs;
thread_local int t_inPresent = 0, t_inReset = 0;
static bool plainWrite(void** at, void* value) {
    *at = value;
    return true;
}
static int presentBody(int* d, Fn next) {
    devicechain::Depth depth(t_inPresent);
    g_present.tmvs++;
    g_tmvs.presentsSeen++;
    return next(d);
}
static int resetBody(int* d, Fn next) {
    devicechain::Depth depth(t_inReset);
    g_reset.tmvs++;
    return next(d);
}
static int __stdcall tmvsPresent(int* d) { // the inline route
    const Fn next = reinterpret_cast<Fn>(g_tmvs.present.trampoline);
    return t_inPresent ? next(d) : presentBody(d, next);
}
static int __stdcall tmvsReset(int* d) {
    const Fn next = reinterpret_cast<Fn>(g_tmvs.reset.trampoline);
    return t_inReset ? next(d) : resetBody(d, next);
}
static int __stdcall tmvsPresentTable(int* d) { // the table route
    const Fn next = reinterpret_cast<Fn>(devicechain::tableNext(g_tmvs.tablePresent, t_inPresent > 0, g_tmvs.present.trampoline));
    return t_inPresent ? next(d) : presentBody(d, next);
}
static int __stdcall tmvsResetTable(int* d) {
    const Fn next = reinterpret_cast<Fn>(devicechain::tableNext(g_tmvs.tableReset, t_inReset > 0, g_tmvs.reset.trampoline));
    return t_inReset ? next(d) : resetBody(d, next);
}
// hookDevice: inline on the code the table points to now.
static void tmvsHook(void** table) {
    const char* why = nullptr;
    CHECK(inlinehook::install(table[kPresent], reinterpret_cast<void*>(&tmvsPresent), g_tmvs.present, &why));
    CHECK(inlinehook::install(table[kReset], reinterpret_cast<void*>(&tmvsReset), g_tmvs.reset, &why));
}
static devicechain::Holder holder(void** table, int slot) {
    const inlinehook::Hook& h = slot == kPresent ? g_tmvs.present : g_tmvs.reset;
    const devicechain::TableEntry& e = slot == kPresent ? g_tmvs.tablePresent : g_tmvs.tableReset;
    return devicechain::classify(e, table, table[slot], nullptr, table[slot] == h.function, inlinehook::intact(h));
}
// diagFrame, once per engine frame; returns true when it put ours into the table.
static bool tmvsFrame(void** table) {
    if (g_tmvs.presentsSeen != g_tmvs.lastPresentsSeen) {
        g_tmvs.lastPresentsSeen = g_tmvs.presentsSeen;
        g_tmvs.framesWithout = 0;
        return false;
    }
    if (++g_tmvs.framesWithout != devicechain::kFramesWithoutPresent) return false;
    if (!devicechain::presentNeedsInsert(holder(table, kPresent), g_tmvs.framesWithout, g_tmvs.tablePresent)) return false;
    if (!devicechain::insert(g_tmvs.tablePresent, table, kPresent, reinterpret_cast<void*>(&tmvsPresentTable), table[kPresent], &plainWrite)) return false;
    const devicechain::Holder r = holder(table, kReset);
    if (r != devicechain::Holder::OurTable && r != devicechain::Holder::OnTopOfOurs)
        devicechain::insert(g_tmvs.tableReset, table, kReset, reinterpret_cast<void*>(&tmvsResetTable), table[kReset], &plainWrite);
    return true;
}
// TestCooperativeLevel said the device needs a Reset.
static bool tmvsNeedsReset(void** table) {
    if (!devicechain::resetNeedsInsert(holder(table, kReset), inlinehook::intact(g_tmvs.reset), g_tmvs.tableReset)) return false;
    return devicechain::insert(g_tmvs.tableReset, table, kReset, reinterpret_cast<void*>(&tmvsResetTable), table[kReset], &plainWrite);
}

// --- The game ------------------------------------------------------------------------------------
static int g_device = 0;
static Runs present(void** table) {
    g_present = Runs();
    reinterpret_cast<Fn>(table[kPresent])(&g_device);
    return g_present;
}
static Runs reset(void** table) {
    g_reset = Runs();
    reinterpret_cast<Fn>(table[kReset])(&g_device);
    return g_reset;
}
static bool once(const Runs& r, bool rtss = true, bool host = true) {
    return r.d3d9 == 1 && r.tmvs == 1 && r.rtss == (rtss ? 1 : 0) && r.host == (host ? 1 : 0);
}
// Frames with Presents: the counters move, nothing is re-inserted.
static int playFrames(void** table, int n, void (*watch)(void**) = nullptr) {
    int inserted = 0;
    for (int i = 0; i < n; i++) {
        present(table);
        if (tmvsFrame(table)) inserted++;
        if (watch && i % 30 == 29) watch(table);
    }
    return inserted;
}
// Frames whose Presents go around us: until the 120th re-inserts ours.
static int framesUntilInsert(void** table) {
    g_tmvs.lastPresentsSeen = g_tmvs.presentsSeen; // counted from here
    g_tmvs.framesWithout = 0;
    for (int i = 1; i <= 200; i++) {
        present(table);
        if (tmvsFrame(table)) return i;
    }
    return 0;
}

static void freshState() {
    g_rtss = Rtss();
    g_host = Host();
    g_tmvs = Tmvs();
}

static void** newTable(void* presentFn, void* resetFn) {
    static void* tables[8][32];
    static int used = 0;
    void** t = tables[used++];
    for (int i = 0; i < 32; i++) t[i] = nullptr;
    t[kPresent] = presentFn;
    t[kReset] = resetFn;
    return t;
}

// 12 of 12 sessions: the host hooks the table first, this mod hooks the host's detour inline; RivaTuner
// hooks d3d9's entry later and writes its jump back: nothing of ours is on d3d9's code, nothing cut.
static void goodOrder() {
    freshState();
    void** table = newTable(reinterpret_cast<void*>(&d3d9Present1), reinterpret_cast<void*>(&d3d9Reset1));
    hostHook(table);
    tmvsHook(table);
    CHECK(g_tmvs.present.function == reinterpret_cast<void*>(&hostPresent));
    rtssHook(reinterpret_cast<void*>(&d3d9Present1), reinterpret_cast<void*>(&d3d9Reset1));
    CHECK(once(present(table)));
    rtssReassert(reinterpret_cast<void*>(&d3d9Present1), reinterpret_cast<void*>(&d3d9Reset1));
    CHECK(once(present(table)));
    CHECK(once(reset(table)));
    CHECK(playFrames(table, 300, &hostWatchNew) == 0); // Presents reach us: nothing put into the table
    CHECK(table[kPresent] == reinterpret_cast<void*>(&hostPresent));
    CHECK(!tmvsNeedsReset(table)); // our jump on the host's Reset is there
    CHECK(once(reset(table)));
    // The host's detours are used again below: our jumps off them.
    CHECK(inlinehook::remove(g_tmvs.present) && inlinehook::remove(g_tmvs.reset));
    CHECK(once(present(table), true, true) == false); // only the host, RivaTuner and d3d9 now
}

// 19:58:47: this mod first, on d3d9's code whose entry held RivaTuner's jump (chained onto it), the host
// after it in the table; then RivaTuner's jump back over ours.
static void badOrder(void (*hostWatch)(void**)) {
    freshState();
    void** table = newTable(reinterpret_cast<void*>(hostWatch == &hostWatchNew ? &d3d9Present2 : &d3d9Present3),
                            reinterpret_cast<void*>(hostWatch == &hostWatchNew ? &d3d9Reset2 : &d3d9Reset3));
    void* d3d9Present = table[kPresent];
    void* d3d9Reset = table[kReset];
    rtssHook(d3d9Present, d3d9Reset);
    tmvsHook(table);
    CHECK(g_tmvs.present.chained && g_tmvs.reset.chained);
    hostHook(table);
    CHECK(once(present(table)));
    CHECK(once(reset(table)));
    CHECK(playFrames(table, 200, hostWatch) == 0);

    // RivaTuner writes its jump back: the game's Presents go host -> RivaTuner -> d3d9.
    rtssReassert(d3d9Present, nullptr);
    Runs r = present(table);
    CHECK(r.tmvs == 0 && r.host == 1 && r.rtss == 1 && r.d3d9 == 1);
    CHECK(holder(table, kPresent) == devicechain::Holder::Other);
    // 120 engine frames later ours is in the table, in front of the host, Present and Reset.
    CHECK(framesUntilInsert(table) == static_cast<int>(devicechain::kFramesWithoutPresent));
    CHECK(table[kPresent] == reinterpret_cast<void*>(&tmvsPresentTable));
    CHECK(table[kReset] == reinterpret_cast<void*>(&tmvsResetTable));
    CHECK(g_tmvs.tablePresent.next == reinterpret_cast<void*>(&hostPresent));
    CHECK(once(present(table)));
    CHECK(once(reset(table))); // our jump on Reset's entry still there: the table route passes it through
    // RivaTuner again at the first Reset: our Reset runs from the table.
    rtssReassert(nullptr, d3d9Reset);
    CHECK(once(reset(table)));
    CHECK(!tmvsNeedsReset(table));

    // The host's 500 ms check, with the frames going on.
    CHECK(playFrames(table, 300, hostWatch) == 0);
    if (hostWatch == &hostWatchNew) {
        // Presents reach it through ours: ours stays in front.
        CHECK(table[kPresent] == reinterpret_cast<void*>(&tmvsPresentTable));
    } else {
        // 0.4.3 puts its own in front again, chained onto ours; its re-entry goes to d3d9's entry.
        CHECK(table[kPresent] == reinterpret_cast<void*>(&hostPresent));
        CHECK(g_host.nextPresent == reinterpret_cast<Fn>(&tmvsPresentTable));
    }
    CHECK(once(present(table)));
    CHECK(once(reset(table)));
    CHECK(g_tmvs.tablePresent.inserts == 1 && g_tmvs.tableReset.inserts == 1);
}

// After a failed Reset the device's table held d3d9's own methods again (the host's log: re-hooked every
// 3 s). The host takes its place again (the slot's first value is back); our Reset goes back in when the
// device needs a Reset, our Present after 120 frames without one.
static void tableRestored() {
    freshState();
    void** table = newTable(reinterpret_cast<void*>(&d3d9Present4), reinterpret_cast<void*>(&d3d9Reset4));
    void* d3d9Present = table[kPresent];
    void* d3d9Reset = table[kReset];
    rtssHook(d3d9Present, d3d9Reset);
    tmvsHook(table);
    hostHook(table);
    rtssReassert(d3d9Present, d3d9Reset);
    CHECK(framesUntilInsert(table) > 0);
    CHECK(once(present(table)));
    CHECK(once(reset(table)));
    table[kPresent] = d3d9Present; // the device's own methods back
    table[kReset] = d3d9Reset;
    hostWatchNew(table);
    CHECK(table[kPresent] == reinterpret_cast<void*>(&hostPresent) && table[kReset] == reinterpret_cast<void*>(&hostReset));
    Runs r = reset(table);
    CHECK(r.tmvs == 0 && r.host == 1 && r.rtss == 1 && r.d3d9 == 1);
    CHECK(tmvsNeedsReset(table)); // the slot holds the host's detour, our jump on d3d9's Reset is gone
    CHECK(once(reset(table)));
    CHECK(!tmvsNeedsReset(table));
    CHECK(framesUntilInsert(table) == static_cast<int>(devicechain::kFramesWithoutPresent));
    CHECK(once(present(table)));
    // d3d9's own Present back in a slot our jump was on (the code our hook sits on, jump gone): cut.
    table[kReset] = d3d9Reset;
    CHECK(holder(table, kReset) == devicechain::Holder::OurCodeCut);
    CHECK(tmvsNeedsReset(table));
    CHECK(once(reset(table), true, false));
}

// Another mod on top of our table detour that calls back into the table slot's chain: ours is not put
// on top of it (it calls ours); forced there anyway, the chain still ends and each runs once.
static Fn g_otherNext = nullptr;
static int __stdcall otherPresent(int* d) {
    g_present.other++;
    return g_otherNext(d);
}
static void onTopAndCycle() {
    freshState();
    void** table = newTable(reinterpret_cast<void*>(&d3d9Present5), reinterpret_cast<void*>(&d3d9Reset5));
    tmvsHook(table);
    CHECK(devicechain::insert(g_tmvs.tablePresent, table, kPresent, reinterpret_cast<void*>(&tmvsPresentTable), table[kPresent], &plainWrite));
    CHECK(once(present(table), false, false)); // the table route, then our own jump on d3d9's entry: passed through
    g_otherNext = reinterpret_cast<Fn>(table[kPresent]);
    table[kPresent] = reinterpret_cast<void*>(&otherPresent);
    CHECK(holder(table, kPresent) == devicechain::Holder::OnTopOfOurs);
    Runs r = present(table);
    CHECK(r.other == 1 && r.tmvs == 1 && r.d3d9 == 1);
    CHECK(playFrames(table, 300) == 0);
    // Forced on top of it: ours -> other -> ours again (re-entered: behind d3d9's code) -> d3d9.
    CHECK(devicechain::insert(g_tmvs.tablePresent, table, kPresent, reinterpret_cast<void*>(&tmvsPresentTable), table[kPresent], &plainWrite));
    r = present(table);
    CHECK(r.other == 1 && r.tmvs == 1 && r.d3d9 == 1);
    // At most kMaxInserts per method.
    g_tmvs.tablePresent.inserts = devicechain::kMaxInserts;
    CHECK(!devicechain::presentNeedsInsert(devicechain::Holder::Other, devicechain::kFramesWithoutPresent, g_tmvs.tablePresent));
    // Removal: with ours in the slot its old value goes back; with another on top, it stays.
    void* before = g_tmvs.tablePresent.next;
    CHECK(devicechain::remove(g_tmvs.tablePresent, table[kPresent], &plainWrite) && table[kPresent] == before);
    CHECK(devicechain::insert(g_tmvs.tablePresent, table, kPresent, reinterpret_cast<void*>(&tmvsPresentTable), table[kPresent], &plainWrite));
    table[kPresent] = reinterpret_cast<void*>(&otherPresent);
    CHECK(!devicechain::remove(g_tmvs.tablePresent, table[kPresent], &plainWrite) && table[kPresent] == reinterpret_cast<void*>(&otherPresent));
}

static void rules() {
    devicechain::TableEntry e;
    int table[1];
    void** t = reinterpret_cast<void**>(table);
    using H = devicechain::Holder;
    CHECK(devicechain::classify(e, t, &table, nullptr, false, false) == H::Other);
    CHECK(devicechain::classify(e, t, &table, &table, false, false) == H::OurTable);
    CHECK(devicechain::classify(e, t, &table, nullptr, true, true) == H::OurCode);
    CHECK(devicechain::classify(e, t, &table, nullptr, true, false) == H::OurCodeCut);
    CHECK(!devicechain::presentNeedsInsert(H::Other, devicechain::kFramesWithoutPresent - 1, e));
    CHECK(devicechain::presentNeedsInsert(H::OurCode, devicechain::kFramesWithoutPresent, e));
    CHECK(!devicechain::presentNeedsInsert(H::OurTable, devicechain::kFramesWithoutPresent, e));
    CHECK(!devicechain::resetNeedsInsert(H::OurCode, true, e));
    CHECK(!devicechain::resetNeedsInsert(H::Other, true, e));      // the host's detour, our jump on the code behind it
    CHECK(devicechain::resetNeedsInsert(H::Other, false, e));
    CHECK(devicechain::resetNeedsInsert(H::OurCodeCut, false, e));
    CHECK(!devicechain::resetNeedsInsert(H::OnTopOfOurs, false, e));
    CHECK(!devicechain::resetNeedsInsert(H::OurTable, false, e));
    CHECK(devicechain::tableNext(e, false, &table) == &table); // nothing in the table yet: behind the code
}

int main() {
    rules();
    goodOrder();
    badOrder(&hostWatchNew);
    badOrder(&hostWatchOld);
    tableRestored();
    onTopAndCycle();
    if (g_failed) {
        printf("%d check(s) failed\n", g_failed);
        return 1;
    }
    printf("devicechain: all passed\n");
    return 0;
}
