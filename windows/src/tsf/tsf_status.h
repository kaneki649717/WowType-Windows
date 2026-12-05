#pragma once
#include <windows.h>
#include <atomic>
#include <string>
#include "globals.h"

namespace wowtype::tsf {

// Preview-only numeric diagnostics. Never pass keys, text, candidates, paths,
// window titles, clipboard contents, or configuration values to this interface.
// At most 512 short records per process; the existing log has a 1 MiB bound.
enum class TsfStatus : unsigned {
    Activation = 1, Deactivation, KeySubscription, ThreadSubscription,
    FocusSubscription, KeyboardFocus, Startup, KeyGate, CandidateBegin,
    CandidateUpdate, CandidateRoute, CandidateLayout, CandidatePaint
};
inline void tsfStatus(TsfStatus event, HRESULT result = S_OK, unsigned flags = 0) {
    static std::atomic<unsigned> count{0};
    unsigned previous = count.load(std::memory_order_relaxed);
    do {
        if (previous >= 512) return;
    } while (!count.compare_exchange_weak(previous, previous + 1, std::memory_order_relaxed));
    log(L"TSF4 event=" + std::to_wstring(static_cast<unsigned>(event)) +
        L" hr=" + std::to_wstring(static_cast<long>(result)) + L" flags=" + std::to_wstring(flags));
}

} // namespace wowtype::tsf
