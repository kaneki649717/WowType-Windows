// CHARACTERIZATION ONLY: not D2D, not Windows Search. Actual production methods
// are extracted verbatim after final-v6. Real SDK/self-owned HWND/PopupMotion;
// controlled clock, paint bool, and explicitly selected API failure/reentry seams.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <utility>
#include <vector>
#include "../src/tsf/candidate_motion.h"
namespace fixture {
constexpr wchar_t kOwnClass[] = L"WowTypeSearchRenderLifecycleFixtureV7";
uint64_t clockMs = 10000;
unsigned assertions = 0, failures = 0;
struct Call { int kind; unsigned value; HWND window; };
enum Kind { Alpha, Position, PaintFail, PaintSuccess, ImeShow, ImeHide, ImeChange, HideWindow, TimerSet, TimerKill };
struct Trace {
    std::vector<Call> calls;
    HWND observed = nullptr;
    unsigned genericShow = 0, genericHide = 0, timers = 0;
    bool timerFailure = false, positionFailure = false;
    std::function<void()> onPosition, onPaint;
    std::vector<bool> paintResults{true};
    size_t paintAt = 0;
    unsigned paints = 0;
    void add(int kind, unsigned value, HWND hwnd) { calls.push_back({kind, value, hwnd}); }
    unsigned count(int kind) const { return static_cast<unsigned>(std::count_if(calls.begin(), calls.end(), [kind](const Call& c) { return c.kind == kind; })); }
    size_t first(int kind, unsigned value = 0, bool byValue = false) const {
        for (size_t i = 0; i < calls.size(); ++i) if (calls[i].kind == kind && (!byValue || calls[i].value == value)) return i;
        return calls.size();
    }
};
Trace* current = nullptr;
void check(bool pass, const char* name) {
    ++assertions; if (!pass) ++failures;
    std::printf("{\"assertion\":\"%s\",\"pass\":%u}\n", name, pass ? 1u : 0u);
}
BOOL setAlpha(HWND window, COLORREF key, BYTE alpha, DWORD flags) {
    if (current) current->add(Alpha, alpha, window);
    return ::SetLayeredWindowAttributes(window, key, alpha, flags);
}
UINT_PTR setTimer(HWND window, UINT_PTR id, UINT interval, TIMERPROC proc) {
    if (current) { current->add(TimerSet, interval, window); if (current->timerFailure) return 0; }
    return ::SetTimer(window, id, interval, proc);
}
BOOL killTimer(HWND window, UINT_PTR id) {
    if (current) current->add(TimerKill, static_cast<unsigned>(id), window);
    return ::KillTimer(window, id);
}
BOOL showWindow(HWND window, int command) {
    if (current && command == SW_HIDE) current->add(HideWindow, 0, window);
    return ::ShowWindow(window, command);
}
BOOL position(HWND window, HWND after, int x, int y, int w, int h, UINT flags) {
    if (current) {
        current->add(Position, flags, window);
        if (current->positionFailure) { SetLastError(ERROR_GEN_FAILURE); return FALSE; }
    }
    const BOOL ok = ::SetWindowPos(window, after, x, y, w, h, flags);
    if (current) { auto callback = std::exchange(current->onPosition, {}); if (callback) callback(); }
    return ok;
}
void notify(DWORD event, HWND window, LONG object, LONG child) {
    if (current) {
        const int kind = event == EVENT_OBJECT_IME_SHOW ? ImeShow : event == EVENT_OBJECT_IME_HIDE ? ImeHide : ImeChange;
        current->add(kind, IsWindowVisible(window) ? 1u : 0u, window);
    }
    ::NotifyWinEvent(event, window, object, child);
}
void CALLBACK genericEvent(HWINEVENTHOOK, DWORD event, HWND window, LONG, LONG, DWORD, DWORD) {
    if (!current || current->observed != window) return;
    DWORD pid = 0; GetWindowThreadProcessId(window, &pid);
    if (pid != GetCurrentProcessId()) return;
    if (event == EVENT_OBJECT_SHOW) ++current->genericShow;
    if (event == EVENT_OBJECT_HIDE) ++current->genericHide;
}
void pump(unsigned ms) {
    const ULONGLONG end = GetTickCount64() + ms;
    while (GetTickCount64() < end) {
        MSG m{};
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 5, QS_ALLINPUT);
    }
}
}
namespace wowtype::tsf {
uint64_t animationNow() { return fixture::clockMs; }
// Collaborators/state shell only: no copied lifecycle or motion implementation.
class CandidateWindow {
public:
    HWND hwnd_ = nullptr;
    bool announcedVisible_ = false, animate_ = false, animationTimer_ = false, positioned_ = false;
    UINT animationInterval_ = 16;
    static constexpr UINT_PTR kAnimationTimer = 0x7FFF;
    PopupMotion motion_;
    RECT animationTarget_{100, 100, 300, 180}, positionedRect_{}, workArea_{0, 0, 1920, 1080};
    BYTE opacity_ = 0;
    float caretMotionOffset_ = -5;
    bool visible() const { return hwnd_ && IsWindowVisible(hwnd_); }
    bool paint() {
        auto& t = *fixture::current;
        const bool result = t.paintResults.empty() ? true : t.paintResults[std::min(t.paintAt, t.paintResults.size() - 1)];
        ++t.paintAt; ++t.paints;
        t.add(result ? fixture::PaintSuccess : fixture::PaintFail, 0, hwnd_);
        auto callback = std::exchange(t.onPaint, {}); if (callback) callback();
        return result;
    }
    void hide(bool animate = false);
    void updateAnimation(bool showWindow = false);
};
// Exact function bytes below; wrappers call real own-window APIs except faults.
#define SetLayeredWindowAttributes fixture::setAlpha
#define SetWindowPos fixture::position
#define SetTimer fixture::setTimer
#define KillTimer fixture::killTimer
#define ShowWindow fixture::showWindow
#define NotifyWinEvent fixture::notify
#include "../../build/search-render-lifecycle/production.inc"
#undef SetLayeredWindowAttributes
#undef SetWindowPos
#undef SetTimer
#undef KillTimer
#undef ShowWindow
#undef NotifyWinEvent
}
namespace fixture {
using wowtype::tsf::CandidateWindow;
LRESULT CALLBACK ownProc(HWND hwnd, UINT message, WPARAM w, LPARAM l) {
    auto* service = reinterpret_cast<CandidateWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (service && current && message == WM_TIMER && w == CandidateWindow::kAnimationTimer) {
        ++current->timers; service->updateAnimation(); return 0;
    }
    return DefWindowProcW(hwnd, message, w, l);
}
HWND createOwn() {
    return CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_LAYERED,
        kOwnClass, L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
}
struct Case {
    Trace trace;
    CandidateWindow service;
    HWINEVENTHOOK hook = nullptr;
    explicit Case(bool animate) {
        current = &trace; clockMs += 1000;
        service.hwnd_ = createOwn(); trace.observed = service.hwnd_;
        check(service.hwnd_ != nullptr, "SELF_OWNED_HWND_CREATED");
        if (!service.hwnd_) return;
        SetWindowLongPtrW(service.hwnd_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&service));
        check(::SetLayeredWindowAttributes(service.hwnd_, 0, 0, LWA_ALPHA) != FALSE, "SELF_OWNED_INITIAL_ALPHA_ZERO");
        MONITORINFO monitor{}; monitor.cbSize = sizeof(monitor);
        const HMONITOR selected = MonitorFromWindow(service.hwnd_, MONITOR_DEFAULTTONEAREST);
        if (GetMonitorInfoW(selected, &monitor)) {
            service.workArea_ = monitor.rcWork;
            const LONG x = monitor.rcWork.left + 40, y = monitor.rcWork.top + 40;
            service.animationTarget_ = RECT{x, y, x + 200, y + 80};
        }
        service.animate_ = animate;
        service.motion_.show(clockMs, animate, -10);
        hook = SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_HIDE, nullptr, genericEvent,
            GetCurrentProcessId(), GetCurrentThreadId(), WINEVENT_OUTOFCONTEXT);
        check(hook != nullptr, "OWN_PID_OUTOFCONTEXT_EVENT_HOOK");
    }
    ~Case() {
        trace.onPosition = {}; trace.onPaint = {};
        if (service.hwnd_) {
            ::KillTimer(service.hwnd_, CandidateWindow::kAnimationTimer);
            SetWindowLongPtrW(service.hwnd_, GWLP_USERDATA, 0);
            DestroyWindow(service.hwnd_); service.hwnd_ = nullptr;
        }
        if (hook) UnhookWinEvent(hook);
        current = nullptr;
    }
    BYTE alpha() const {
        BYTE out = 255; COLORREF color = 0; DWORD flags = 0;
        check(GetLayeredWindowAttributes(service.hwnd_, &color, &out, &flags) != FALSE && (flags & LWA_ALPHA), "OWN_ALPHA_QUERY_SUCCEEDED");
        return out;
    }
    void report(const char* name) const {
        std::printf("{\"case\":\"%s\",\"generic_show\":%u,\"generic_hide\":%u,\"paint_calls\":%u,\"ime_show\":%u,\"ime_hide\":%u,\"timer_messages\":%u,\"D2D\":\"NOT_EXECUTED\",\"SearchHost\":\"NOT_TESTED\",\"pixels\":\"NOT_OBSERVED\"}\n",
            name, trace.genericShow, trace.genericHide, trace.paints, trace.count(ImeShow), trace.count(ImeHide), trace.timers);
    }
};
void doubleFailureSignature() {
    Case c(true); c.trace.paintResults = {false, false};
    c.service.updateAnimation(true); pump(100);
    check(!c.service.visible() && c.alpha() == 0, "DOUBLE_FAIL_SIGNATURE_HIDDEN_ALPHA_ZERO");
    check(c.trace.paints == 2 && !c.service.animationTimer_, "DOUBLE_FAIL_EXACT_TWO_PAINTS_TIMER_CANCELLED");
    check(c.trace.count(ImeShow) == 0 && c.trace.count(ImeHide) == 0 && c.trace.count(ImeChange) == 0,
        "DOUBLE_FAIL_BEFORE_ANY_IME_ANNOUNCEMENT");
    check(c.trace.genericShow >= 1 && c.trace.genericHide >= 1, "DOUBLE_FAIL_REAL_GENERIC_SHOW_THEN_HIDE_OBSERVED");
    const unsigned paints = c.trace.paints, positions = c.trace.count(Position); pump(100);
    check(c.trace.paints == paints && c.trace.count(Position) == positions && c.trace.timers == 0, "DOUBLE_FAIL_NO_IDLE_HOT_LOOP");
    c.report("DOUBLE_PAINT_FALSE_MATCHES_EXTERNAL_SIGNATURE_NOT_PRODUCT_RED");
}
void failThenSuccess() {
    Case c(false); c.trace.paintResults = {false, true}; c.service.updateAnimation(true); pump(25);
    check(c.service.visible() && c.alpha() == 255 && c.trace.paints == 2, "ONE_FAIL_THEN_SUCCESS_VISIBLE_OPAQUE");
    check(c.trace.first(PaintFail) < c.trace.first(PaintSuccess) && c.trace.first(PaintSuccess) < c.trace.first(Alpha, 255, true) &&
        c.trace.first(Alpha, 255, true) < c.trace.first(ImeShow), "SUCCESS_PAINT_PRECEDES_ALPHA_RESTORE_AND_IME_SHOW");
    check(c.trace.count(ImeShow) == 1 && c.trace.count(ImeHide) == 0, "SUCCESS_EXACT_ONE_IME_SHOW");
    c.service.hide(); pump(20);
    check(!c.service.visible() && c.trace.count(ImeHide) == 1 && !c.service.animationTimer_, "EXPLICIT_HIDE_SENDS_IME_HIDE_AND_STOPS_TIMER");
    c.report("FIRST_FALSE_SECOND_TRUE_PUBLISHES_ONLY_AFTER_PAINT");
}
void animationProgress() {
    Case c(true); c.service.updateAnimation(true);
    check(c.service.visible() && c.alpha() == 0 && c.service.animationTimer_, "ANIMATION_FIRST_FRAME_INTENTIONALLY_ALPHA_ZERO");
    clockMs += 70; c.service.updateAnimation();
    const BYTE mid = c.alpha(); check(mid >= 127 && mid <= 128, "REAL_POPUP_MOTION_MIDPOINT_ALPHA");
    clockMs += 100; c.service.updateAnimation(); pump(20);
    check(c.service.visible() && c.alpha() == 255 && !c.service.animationTimer_, "REAL_POPUP_MOTION_SETTLES_OPAQUE_AND_TIMER_STOPS");
    check(c.trace.paints == 1 && c.trace.count(ImeShow) == 1, "ANIMATION_DOES_NOT_REPEAT_FIRST_PAINT_OR_SHOW");
    c.report("ANIMATION_ON_USES_REAL_MOTION_WITH_CONTROLLED_CLOCK");
}
void cancelAnimation() {
    Case c(true); c.service.updateAnimation(true); c.service.hide();
    clockMs += 300; c.service.updateAnimation(); pump(50);
    check(!c.service.visible() && !c.service.animationTimer_ && c.alpha() == 0, "CANCELLED_ENTRANCE_STAYS_HIDDEN");
    check(c.trace.paints == 1 && c.trace.count(ImeShow) == 1 && c.trace.count(ImeHide) == 1, "CANCELLED_ENTRANCE_NO_RESURRECTION");
    c.report("EXPLICIT_CANCEL_DURING_ENTRANCE");
}
void timerFailure() {
    Case c(true); c.trace.timerFailure = true; c.service.updateAnimation(true); pump(20);
    check(c.service.visible() && c.alpha() == 255 && !c.service.animationTimer_, "TIMER_FAILURE_FINISHES_MOTION_INSTEAD_OF_TRANSPARENT_STALL");
    check(c.trace.paints == 1 && c.trace.count(ImeShow) == 1, "TIMER_FAILURE_STILL_REQUIRES_FIRST_PAINT");
    c.report("CONTROLLED_TIMER_FAILURE");
}
void positionFailure() {
    Case c(true); c.trace.positionFailure = true; c.service.updateAnimation(true); pump(20);
    check(!c.service.visible() && c.alpha() == 0 && c.trace.paints == 0 && !c.service.animationTimer_, "POSITION_FAILURE_NO_PAINT_NO_TRANSPARENT_VISIBLE_WINDOW");
    check(c.trace.count(ImeShow) == 0, "POSITION_FAILURE_NO_FALSE_IME_SHOW");
    c.report("CONTROLLED_SETWINDOWPOS_FAILURE");
}
void replaceAtPosition() {
    Case c(true); const HWND old = c.service.hwnd_;
    // Create replacement before destroy: its handle cannot alias old HWND.
    const HWND replacement = createOwn();
    check(replacement != nullptr && replacement != old, "DISTINCT_SELF_OWNED_REPLACEMENT_WINDOW");
    c.trace.onPosition = [&] {
        DestroyWindow(old); c.service.hwnd_ = replacement;
        c.service.animationTimer_ = false; c.service.positioned_ = false;
        c.service.motion_ = wowtype::tsf::PopupMotion{}; // WM_NCDESTROY boundary state.
    };
    c.service.updateAnimation(true); pump(20);
    check(c.trace.paints == 0 && c.trace.count(ImeShow) == 0 && !c.service.visible(), "REENTRANT_HWND_REPLACEMENT_STOPS_STALE_DRAW_AND_ANNOUNCEMENT");
    check(c.trace.count(Alpha) == 1, "REENTRANT_REPLACEMENT_NO_ALPHA_RESTORE_ON_STALE_HWND");
    c.report("REENTRANT_POSITION_REPLACES_HWND_GUARD");
}
void replaceAtPaint() {
    Case c(false); const HWND old = c.service.hwnd_;
    const HWND replacement = createOwn();
    check(replacement != nullptr && replacement != old, "PAINT_REPLACEMENT_DISTINCT_OWNED_HWND");
    c.trace.onPaint = [&] { DestroyWindow(old); c.service.hwnd_ = replacement; };
    c.service.updateAnimation(true); pump(20);
    check(c.trace.paints == 1 && c.trace.count(ImeShow) == 0 && c.trace.count(Alpha) == 1,
        "REENTRANT_PAINT_SUCCESS_REPLACEMENT_STOPS_STALE_PUBLICATION");
    c.report("REENTRANT_PAINT_REPLACES_HWND_GUARD");
}
void sameHwndHideCharacterization() {
    Case c(false); c.trace.onPosition = [&] { c.service.hide(); };
    c.service.updateAnimation(true); pump(20);
    check(!c.service.visible() && !c.service.animationTimer_, "SAME_HWND_REENTRANT_HIDE_CANCELS_VISIBILITY");
    // Report actual stable-HWND reentry without inventing a repaired expectation.
    const unsigned hiddenAnnouncements = static_cast<unsigned>(std::count_if(c.trace.calls.begin(), c.trace.calls.end(),
        [](const Call& call) { return call.kind == ImeShow && call.value == 0; }));
    std::printf("{\"characterization\":\"SAME_HWND_REENTRANT_HIDE\",\"hidden_ime_show\":%u,\"paint_calls_after_cancel\":%u,\"Search_causality\":\"NOT_PROVEN\",\"product_changed\":0}\n",
        hiddenAnnouncements, c.trace.paints);
    c.report("SAME_HWND_REENTRY_REPORTED_NOT_ASSUMED_FIXED");
}
}
int wmain() {
    using namespace fixture;
    const auto previous = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (!previous) { std::puts("{\"result\":\"DPI_SETUP_BLOCKED\"}"); return 2; }
    WNDCLASSEXW wc{}; wc.cbSize = sizeof(wc); wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpfnWndProc = ownProc; wc.lpszClassName = kOwnClass;
    if (!RegisterClassExW(&wc)) { std::puts("{\"result\":\"OWN_WINDOW_SETUP_BLOCKED\"}"); SetThreadDpiAwarenessContext(previous); return 2; }
    doubleFailureSignature(); failThenSuccess(); animationProgress(); cancelAnimation();
    timerFailure(); positionFailure(); replaceAtPosition(); replaceAtPaint(); sameHwndHideCharacterization();
    UnregisterClassW(kOwnClass, wc.hInstance); SetThreadDpiAwarenessContext(previous);
    std::printf("{\"result\":\"%s\",\"assertions\":%u,\"failures\":%u,\"production_functions\":\"VERBATIM\",\"motion\":\"PRODUCTION_HEADER\",\"clock\":\"CONTROLLED\",\"paint\":\"CONTROLLED_BOOL\",\"D2D\":\"NOT_EXECUTED\",\"SearchHost\":\"NOT_TESTED\",\"pixels\":\"NOT_OBSERVED\",\"product_changed\":0}\n",
        failures ? "CHARACTERIZATION_FAIL" : "CHARACTERIZATION_PASS", assertions, failures);
    return failures ? 1 : 0;
}
