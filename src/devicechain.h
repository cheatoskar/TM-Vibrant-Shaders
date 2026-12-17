#pragma once
// Our Present and Reset put into the game device's method table, in front of what the slot holds, when
// the jump our inline hook wrote is gone (src/hook.cpp hooks the device's methods at their code).
//
// Why (my session 2026-12-17 19:58): Horizon Host and this mod race for the factory's CreateDevice slot.
// When this mod hooked the device first, the code it hooked was d3d9's own Present, whose entry already
// held RivaTuner's (RTSSHooks.dll) jump: ours was chained onto it (their jump pointed at us). The host
// then put its detour into the method table, going on to d3d9's entry, which is right. But RivaTuner
// writes its own jump back over d3d9's entry (a few seconds later, and again after a Reset): from then
// on the game's Presents went host -> RivaTuner -> d3d9, ours never ran again (no keys, no menu), and
// neither did our Reset: the device Reset of a video export then failed every 3 s (D3DERR_INVALIDCALL; most
// likely our INTZ depth format left in the game's parameters, which only our Reset maps back, GOTCHA.md),
// and the game hung on its loading screen. With the host hooking first (12 of 12 sessions
// that day) the code we hook is the host's detour, which nobody writes over.
//
// The rule, in one place for hook.cpp and tools/devicechaintest.cpp:
// - Present: 120 engine frames without a Present through any of our entries, and the table's slot is not
//   ours: our table detour goes in front of whatever the slot holds now, Present and Reset together,
//   logged. No Present reached us, so what the slot holds does not lead to us: no cycle.
// - Reset (the device says it needs one): its slot holds the code our jump was on, but the jump is gone,
//   or another mod's pointer while no inline hook of ours on Reset is intact: ours in front of it.
//   A pointer put there after ours (another mod on top of our table detour) is left alone: hooks go on
//   to what they found, that is to ours.
// - Every entry of ours runs our work once per call: a call that comes back into one of our entries
//   while our work already runs on this thread only passes through, and a call back into the table
//   detour goes on behind the method's code (where the inline route goes on), never to the slot's
//   next again, so a chain that leads back to us ends.
// - At most kMaxInserts times per method and session: a mod that rewrites the table all the time
//   (CenterSpeed did once) can't make this a fight.
namespace tmshaders {
namespace devicechain {

constexpr unsigned kFramesWithoutPresent = 120;
constexpr int kMaxInserts = 8;

using WriteFn = bool (*)(void** at, void* value);

// Our detour in one slot of a method table.
struct TableEntry {
    void** table = nullptr; // where it went in (null: not yet)
    int slot = -1;
    void* detour = nullptr;
    void* next = nullptr;   // what the slot held then: our detour goes on to it
    int inserts = 0;
};

// What the slot holds, as far as we can tell from here.
enum class Holder {
    OurTable,    // our table detour (or our vtable fallback detour)
    OurCode,     // the code our inline jump is on, the jump still there
    OurCodeCut,  // that code, our jump written over by someone else's
    OnTopOfOurs, // another pointer, written after our table detour was there (it goes on to ours)
    Other,       // another pointer: a mod that hooked the table before or without us
};

// now: the slot's value. ourCode: now is code our inline hook sits on (hookedIntact: the jump still there).
inline Holder classify(const TableEntry& e, void** table, void* now, void* fallbackDetour, bool ourCode, bool hookedIntact) {
    if ((e.detour && now == e.detour) || (fallbackDetour && now == fallbackDetour)) return Holder::OurTable;
    if (ourCode) return hookedIntact ? Holder::OurCode : Holder::OurCodeCut;
    if (e.table == table && e.table && now != e.next) return Holder::OnTopOfOurs;
    return Holder::Other;
}

inline bool presentNeedsInsert(Holder h, unsigned framesWithoutPresent, const TableEntry& e) {
    return framesWithoutPresent >= kFramesWithoutPresent && h != Holder::OurTable && e.inserts < kMaxInserts;
}

// inlineIntact: every inline Reset hook of ours still has its jump (false when there is none).
inline bool resetNeedsInsert(Holder h, bool inlineIntact, const TableEntry& e) {
    if (e.inserts >= kMaxInserts) return false;
    return h == Holder::OurCodeCut || (h == Holder::Other && !inlineIntact);
}

// Our detour into table[slot], going on to `now` (what it holds). next is set before the write: a call
// may come in right after it.
inline bool insert(TableEntry& e, void** table, int slot, void* detour, void* now, WriteFn write) {
    if (now == detour) return false;
    const TableEntry before = e;
    e.table = table;
    e.slot = slot;
    e.detour = detour;
    e.next = now;
    if (!write(&table[slot], detour)) {
        e = before;
        return false;
    }
    e.inserts++;
    return true;
}

// At the end: the slot's old value back while ours is still in it; with another mod on top of ours its
// hook stays (it calls ours) and false is returned.
inline bool remove(TableEntry& e, void* now, WriteFn write) {
    if (!e.table) return true;
    const bool ours = now == e.detour;
    if (ours) write(&e.table[e.slot], e.next);
    e.table = nullptr;
    return ours;
}

// Where a call into our table detour goes on. reentered: our work already runs further up on this thread
// (a hook between calls back into the table): behind the method's code, where the inline route goes on.
inline void* tableNext(const TableEntry& e, bool reentered, void* behindCode) {
    return reentered || !e.next ? behindCode : e.next;
}

// Our work on one method, at most once per call on this thread.
struct Depth {
    explicit Depth(int& d) : depth(d) { ++depth; }
    ~Depth() { --depth; }
    Depth(const Depth&) = delete;
    Depth& operator=(const Depth&) = delete;
    int& depth;
};

} // namespace devicechain
} // namespace tmshaders
