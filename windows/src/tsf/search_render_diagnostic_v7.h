#pragma once
// Diagnostic-only protocol. Never pass keys, text, candidates, paths, titles,
// configuration, pointers, or window contents. This header defines NO global.
// The diagnostic build alone allocates exactly one Block in non-exec .wtdiag.
#include <windows.h>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace wowtype::tsf::searchdiag {
inline constexpr uint32_t kMagic0 = 0x44525457u; // LE bytes WTRD
inline constexpr uint32_t kMagic1 = 0x37474149u; // LE bytes IAG7
inline constexpr uint32_t kVersion = 1;
inline constexpr uint32_t kCapacity = 96;
inline constexpr uint32_t kAttemptLimit = 12;
inline constexpr char kSectionName[8] = {'.','w','t','d','i','a','g','\0'};

enum class Stage : uint32_t {
    Identity = 1, OwnerGetWnd = 2, OwnerGetFocus = 3, OwnerRoot = 4,
    ShowEnter = 5, EnsureWindow = 6, TimerSet = 7, SetWindowPos = 8,
    GetClientRect = 9, CreateHwndTarget = 10, CreateBrush = 11, EndDraw = 12,
    Resources = 13, PaintTerminal = 14, FirstDrawFailure = 15, Hide = 16,
    Alpha = 17, ImeAnnounce = 18
};
enum State : uint32_t {
    HasView = 1u << 0, HasFocus = 1u << 1, RootOk = 1u << 2,
    RequestedOwner = 1u << 3, ActualOwner = 1u << 4,
    HasTarget = 1u << 5, HasBrush = 1u << 6, Visible = 1u << 7,
    Timer = 1u << 8, Revealing = 1u << 9, Positioned = 1u << 10,
    Animate = 1u << 11
};
inline constexpr uint32_t kPhaseShift = 12, kAlphaShift = 16;
inline constexpr uint32_t kStateMask = 0x00ff7fffu;
inline constexpr uint32_t state(uint32_t flags, uint32_t phase, uint32_t alpha) {
    return (flags & 0xfffu) | ((phase & 7u) << kPhaseShift) | ((alpha & 255u) << kAlphaShift);
}
// aux: owner stages 0=none/1=view/2=focus; PaintTerminal 0=ordinary/1=first/2=second;
// Hide 0=normal/1=both-paints-failed/2=position-failed/3=alpha-failed/
// 4=destroy/5=service; ImeAnnounce 0=none/1=show/2=hide/3=change.
// Every other stage MUST use aux=0. HRESULT and Win32 error retain all 32 bits.
// Only Identity/Owner stages 1..4 may use attempt=0 (unassociated owner).
inline constexpr bool validFields(uint32_t stage, uint32_t attempt, uint32_t bits, uint32_t aux) {
    if (stage < 1 || stage > 18 || attempt > kAttemptLimit || (stage >= 5 && attempt == 0) ||
        (bits & ~kStateMask) || ((bits >> kPhaseShift) & 7u) > 4u) return false;
    if (stage >= 2 && stage <= 4) return aux <= 2;
    if (stage == 14) return aux <= 2;
    if (stage == 16) return aux <= 5;
    if (stage == 18) return aux <= 3;
    return aux == 0;
}

struct alignas(8) Header {
    uint32_t magic0 = 0, magic1 = 0, version = 0, headerBytes = 0;
    uint32_t recordBytes = 0, capacity = 0;
    volatile LONG reserved = 0, committed = 0, dropped = 0;
    uint32_t pid = 0, creationLo = 0, creationHi = 0;
    volatile LONG enabled = 0, attempts = 0;
    uint32_t attemptLimit = 0, flags = 0;
    uint32_t buildIdWords[8]{};
    uint32_t reservedZero[8]{};
};
struct alignas(8) Record {
    volatile LONG commit = 0; // 0=incomplete, physical slot index+1=published.
    uint32_t stage = 0, tickLo = 0, tickHi = 0, tid = 0, attempt = 0;
    int32_t hr = 0;
    uint32_t win32 = 0, stateBits = 0, aux = 0;
};
struct alignas(8) Block { Header header; Record records[kCapacity]; };
static_assert(sizeof(LONG) == 4 && sizeof(uint32_t) == 4);
static_assert(sizeof(Header) == 128 && sizeof(Record) == 40 && sizeof(Block) == 3968);
static_assert(offsetof(Block, records) == 128 && offsetof(Record, commit) == 0);
static_assert(sizeof(Block) <= 4096 && alignof(Block) == 8);
static_assert(std::is_standard_layout_v<Header> && std::is_standard_layout_v<Record> && std::is_standard_layout_v<Block>);
static_assert(std::is_trivially_copyable_v<Header> && std::is_trivially_copyable_v<Record> && std::is_trivially_copyable_v<Block>);

class PreserveLastError {
    DWORD saved_ = GetLastError();
public:
    ~PreserveLastError() { SetLastError(saved_); }
    PreserveLastError() = default;
    PreserveLastError(const PreserveLastError&) = delete;
    PreserveLastError& operator=(const PreserveLastError&) = delete;
};
inline LONG readCounter(volatile LONG& value) { return InterlockedCompareExchange(&value, 0, 0); }
// Diagnostic counters must never delay rendering under contention. Dropped is
// therefore a saturating LOWER BOUND, not proof that all events were captured.
inline void incrementSaturated(volatile LONG& value) {
    LONG before = readCounter(value);
    for (uint32_t tries = 0; tries < kCapacity && before >= 0 && before < LONG_MAX; ++tries) {
        const LONG observed = InterlockedCompareExchange(&value, before + 1, before);
        if (observed == before) return;
        before = observed;
    }
}
// Call only after the diagnostic writer has verified the exact Search process.
// ONE block-lifetime initialization, never reset on TIP reactivation.
// enabled: 0=never initialized, -1=initialization in progress, 1=published.
inline bool initialize(Block& block, const uint32_t (&build)[8], uint32_t pid, uint64_t creation) {
    PreserveLastError preserve;
    bool nonzeroBuild = false;
    for (uint32_t word : build) nonzeroBuild = nonzeroBuild || word != 0;
    if (!pid || !creation || !nonzeroBuild || InterlockedCompareExchange(&block.header.enabled, -1, 0) != 0) return false;
    auto& h = block.header;
    h.magic0 = kMagic0; h.magic1 = kMagic1; h.version = kVersion;
    h.headerBytes = static_cast<uint32_t>(sizeof(Header)); h.recordBytes = static_cast<uint32_t>(sizeof(Record)); h.capacity = kCapacity;
    h.reserved = h.committed = h.dropped = h.attempts = 0;
    h.pid = pid; h.creationLo = static_cast<uint32_t>(creation); h.creationHi = static_cast<uint32_t>(creation >> 32);
    h.attemptLimit = kAttemptLimit; h.flags = 0;
    for (size_t i = 0; i < 8; ++i) { h.buildIdWords[i] = build[i]; h.reservedZero[i] = 0; }
    for (auto& r : block.records) {
        r.commit = 0; r.stage = r.tickLo = r.tickHi = r.tid = r.attempt = 0;
        r.hr = 0; r.win32 = r.stateBits = r.aux = 0;
    }
    InterlockedExchange(&h.enabled, 1); // Publish after the immutable header is ready.
    return true;
}
inline uint32_t beginAttempt(Block& block) {
    PreserveLastError preserve;
    if (readCounter(block.header.enabled) != 1) return 0;
    LONG before = readCounter(block.header.attempts);
    // Every unsuccessful CAS observes a strictly newer counter, at most 12.
    while (before >= 0 && before < static_cast<LONG>(kAttemptLimit)) {
        const LONG observed = InterlockedCompareExchange(&block.header.attempts, before + 1, before);
        if (observed == before) return static_cast<uint32_t>(before + 1);
        before = observed;
    }
    return 0;
}
inline bool record(Block& block, Stage stage, HRESULT hr, DWORD win32, uint32_t attempt, uint32_t bits, uint32_t aux = 0) {
    PreserveLastError preserve;
    auto& h = block.header;
    if (readCounter(h.enabled) != 1) return false;
    if (!validFields(static_cast<uint32_t>(stage), attempt, bits, aux)) { incrementSaturated(h.dropped); return false; }
    LONG slot = readCounter(h.reserved);
    for (;;) {
        if (slot < 0 || slot >= static_cast<LONG>(kCapacity)) { incrementSaturated(h.dropped); return false; }
        const LONG observed = InterlockedCompareExchange(&h.reserved, slot + 1, slot);
        if (observed == slot) break;
        slot = observed; // At most 96 monotonic changes, no wait for a commit.
    }
    auto& r = block.records[slot];
    const uint64_t tick = GetTickCount64();
    r.stage = static_cast<uint32_t>(stage); r.tickLo = static_cast<uint32_t>(tick); r.tickHi = static_cast<uint32_t>(tick >> 32);
    r.tid = GetCurrentThreadId(); r.attempt = attempt; r.hr = static_cast<int32_t>(hr);
    r.win32 = win32; r.stateBits = bits; r.aux = aux;
    InterlockedExchange(&r.commit, slot + 1); // Single slot owner; no overwrite/ABA.
    InterlockedIncrement(&h.committed); // At most kCapacity successful reservations.
    return true;
}
} // namespace wowtype::tsf::searchdiag
