// Cloud SDK characterization: exact production functions in two namespaces.
// Original member COM storage uses TYPE-SAFE COLLABORATOR FACADES, not raw
// vtables/full COM replacements. Success forwards real D2D on OUR OWN HWND.
// Fault returns are INJECTED_NOT_SITE_ERROR. No SearchHost or pixel claim.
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
#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <functional>
#include <string>
#include <thread>
#include <utility>
#include <vector>
#include "../src/common/candidate_style.h"
#include "../src/tsf/candidate_motion.h"
#include "../src/tsf/search_render_diagnostic_runtime_v7.h"
#include "../src/tsf/search_render_diagnostic_build_v7.h"
using Microsoft::WRL::ComPtr;
namespace diag = wowtype::tsf::searchdiag;
namespace fixture {
constexpr DWORD kSentinel = 0x5a17000du;
constexpr wchar_t kClass[] = L"WowTypeSearchRenderDiagnosticsFixtureV7";
unsigned assertions = 0, failures = 0;
uint64_t clockMs = 10000;
void check(bool ok, const char* name) {
    ++assertions; if (!ok) ++failures;
    std::printf("{\"assertion\":\"%s\",\"pass\":%u}\n", name, ok ? 1u : 0u);
}
struct Call {
    uint32_t kind = 0, value = 0, flags = 0;
    bool operator==(const Call& o) const { return kind == o.kind && value == o.value && flags == o.flags; }
};
enum Kind : uint32_t { Factory, WriteFactory, Client, Target, Brush, Begin, End, Discard,
    Alpha, Position, TimerSet, TimerKill, HideWindow, Notify, ViewWnd, Focus, Root, Current };
struct Trace {
    std::vector<Call> calls;
    std::string scenario;
    unsigned targetCalls = 0;
    bool nested = false;
    std::function<void()> onPosition, onEnd;
    void add(Kind k, uint32_t v = 0, uint32_t f = 0) { calls.push_back({k,v,f}); }
    size_t count(Kind k) const { return static_cast<size_t>(std::count_if(calls.begin(), calls.end(), [=](const Call& c){return c.kind == k;})); }
} *current = nullptr;
void finishApi() { SetLastError(kSentinel); }
HRESULT factory(D2D1_FACTORY_TYPE type, ID2D1Factory** out) {
    const HRESULT hr = current->scenario == "resources-denied" ? E_ACCESSDENIED :
        ::D2D1CreateFactory(type, __uuidof(ID2D1Factory), nullptr, reinterpret_cast<void**>(out));
    current->add(Factory, static_cast<uint32_t>(hr)); finishApi(); return hr;
}
HRESULT writeFactory(DWRITE_FACTORY_TYPE type, REFIID iid, IUnknown** out) {
    const HRESULT hr = ::DWriteCreateFactory(type, iid, out);
    current->add(WriteFactory, static_cast<uint32_t>(hr)); finishApi(); return hr;
}
BOOL client(HWND hwnd, RECT* out) {
    const BOOL real = ::GetClientRect(hwnd, out);
    const BOOL result = current->scenario == "clientrect-failed" ? FALSE : real;
    current->add(Client, result ? 1u : 0u); SetLastError(result ? kSentinel : ERROR_INVALID_WINDOW_HANDLE); return result;
}
BOOL alpha(HWND hwnd, COLORREF color, BYTE opacity, DWORD flags) {
    const BOOL ok = current->scenario == "alpha-failed" ? FALSE : ::SetLayeredWindowAttributes(hwnd, color, opacity, flags);
    current->add(Alpha, opacity, ok ? 1u : 0u); SetLastError(ok ? kSentinel : ERROR_GEN_FAILURE); return ok;
}
BOOL position(HWND hwnd, HWND after, int x, int y, int w, int h, UINT flags) {
    const BOOL ok = current->scenario == "position-failed" ? FALSE : ::SetWindowPos(hwnd, after, x, y, w, h, flags);
    current->add(Position, flags, ok ? 1u : 0u);
    auto cb = std::exchange(current->onPosition, {}); if (cb) cb();
    SetLastError(ok ? kSentinel : ERROR_GEN_FAILURE); return ok;
}
UINT_PTR timer(HWND hwnd, UINT_PTR id, UINT ms, TIMERPROC cb) {
    const UINT_PTR result = current->scenario == "timer-failed" ? 0 : ::SetTimer(hwnd, id, ms, cb);
    current->add(TimerSet, ms, result ? 1u : 0u); SetLastError(result ? kSentinel : ERROR_NOT_ENOUGH_MEMORY); return result;
}
BOOL kill(HWND hwnd, UINT_PTR id) { const BOOL ok = ::KillTimer(hwnd, id); current->add(TimerKill); finishApi(); return ok; }
BOOL show(HWND hwnd, int command) { const BOOL was = ::ShowWindow(hwnd, command); current->add(HideWindow, static_cast<uint32_t>(command)); finishApi(); return was; }
void notify(DWORD event, HWND hwnd, LONG object, LONG child) {
    current->add(Notify, event, ::IsWindowVisible(hwnd) ? 1u : 0u);
    ::NotifyWinEvent(event, hwnd, object, child); finishApi();
}
struct TargetSlot {
    ComPtr<ID2D1HwndRenderTarget> actual;
    explicit operator bool() const { return !!actual; }
    TargetSlot* operator->() { return this; }
    TargetSlot* GetAddressOf() { return this; }
    void Reset() { actual.Reset(); }
    HRESULT CreateSolidColorBrush(const D2D1_COLOR_F& color, ID2D1SolidColorBrush** out) {
        const HRESULT hr = current->scenario == "brush-denied" ? E_ACCESSDENIED : actual->CreateSolidColorBrush(color, out);
        current->add(Brush, static_cast<uint32_t>(hr)); finishApi(); return hr;
    }
    void BeginDraw() { current->add(Begin); actual->BeginDraw(); }
    void Clear(const D2D1_COLOR_F& c) { actual->Clear(c); }
    void DrawRoundedRectangle(const D2D1_ROUNDED_RECT& r, ID2D1Brush* b, FLOAT w) { actual->DrawRoundedRectangle(r, b, w); }
    void FillRoundedRectangle(const D2D1_ROUNDED_RECT& r, ID2D1Brush* b) { actual->FillRoundedRectangle(r, b); }
    void PushAxisAlignedClip(const D2D1_RECT_F& r, D2D1_ANTIALIAS_MODE m) { actual->PushAxisAlignedClip(r, m); }
    void SetTransform(const D2D1_MATRIX_3X2_F& t) { actual->SetTransform(t); }
    void DrawTextLayout(D2D1_POINT_2F p, IDWriteTextLayout* l, ID2D1Brush* b, D2D1_DRAW_TEXT_OPTIONS o) { actual->DrawTextLayout(p, l, b, o); }
    void PopAxisAlignedClip() { actual->PopAxisAlignedClip(); }
    HRESULT EndDraw() {
        const HRESULT real = actual->EndDraw();
        const HRESULT hr = current->scenario == "enddraw-denied" ? E_ACCESSDENIED : real;
        current->add(End, static_cast<uint32_t>(hr), static_cast<uint32_t>(real));
        auto cb = std::exchange(current->onEnd, {}); if (cb) cb();
        finishApi(); return hr;
    }
};
struct FactorySlot {
    ComPtr<ID2D1Factory> actual;
    explicit operator bool() const { return !!actual; }
    FactorySlot* operator->() { return this; }
    ID2D1Factory** GetAddressOf() { return actual.GetAddressOf(); }
    HRESULT CreateHwndRenderTarget(const D2D1_RENDER_TARGET_PROPERTIES& p, const D2D1_HWND_RENDER_TARGET_PROPERTIES& h, TargetSlot* out) {
        ++current->targetCalls;
        const bool denied = current->scenario == "target-denied" || (current->scenario == "target-retry" && current->targetCalls == 1);
        const HRESULT hr = denied ? E_ACCESSDENIED : actual->CreateHwndRenderTarget(p, h, out->actual.GetAddressOf());
        current->add(Target, static_cast<uint32_t>(hr)); finishApi(); return hr;
    }
};
struct Palette { D2D1_COLOR_F background, border, text, muted, highlight, highlightText; };
Palette palette(bool, const std::string&) {
    return {D2D1::ColorF(0xffffff), D2D1::ColorF(0xcccccc), D2D1::ColorF(0x101010),
        D2D1::ColorF(0x777777), D2D1::ColorF(0x336699), D2D1::ColorF(0xffffff)};
}
struct Shell {
    struct TextRun { ComPtr<IDWriteTextLayout> layout; D2D1_POINT_2F origin{}; float scale = 1; bool drawable = false; };
    struct Item { TextRun label, text, comment; int index = 0; D2D1_RECT_F rect{}; };
    struct TextLine { TextRun run; bool muted = false; };
    struct Page { int cursor = 0; bool hasPrev = false, hasNext = false; } page_;
    HWND hwnd_ = nullptr, owner_ = nullptr;
    bool announcedVisible_ = false, animate_ = false, animationTimer_ = false, positioned_ = false;
    bool formatsValid_ = false, layoutValid_ = false, dark_ = false, hasArrows_ = false;
    UINT animationInterval_ = 16, dpi_ = 96;
    static constexpr UINT_PTR kAnimationTimer = 0x7fff;
    wowtype::tsf::PopupMotion motion_;
    RECT animationTarget_{60,60,260,140}, positionedRect_{}, workArea_{0,0,1920,1080};
    BYTE opacity_ = 0;
    float caretMotionOffset_ = -5, width_ = 200, height_ = 80, scrollOffset_ = 0;
    FactorySlot d2d_;
    ComPtr<IDWriteFactory> dwrite_;
    TargetSlot target_;
    ComPtr<ID2D1SolidColorBrush> brush_;
    ComPtr<IDWriteTextFormat> textFormat_, smallFormat_, numberFormat_, measureFormat_, measureSmallFormat_;
    wowtype::CandidateStyle formatStyle_, style_;
    std::string accentName_ = "FIXTURE_ONLY";
    std::vector<Item> items_;
    std::vector<TextLine> lines_;
    TextRun prevArrowText_, nextArrowText_;
    bool visible() const { return hwnd_ && ::IsWindowVisible(hwnd_); }
    void discardTarget() { current->add(Discard); brush_.Reset(); target_.Reset(); }
};
HWND createOwn() { return ::CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_LAYERED,
    kClass, L"", WS_POPUP, 60, 60, 200, 80, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr); }
}
#define D2D1CreateFactory fixture::factory
#define DWriteCreateFactory fixture::writeFactory
#define GetClientRect(...) fixture::client(__VA_ARGS__)
#define SetLayeredWindowAttributes fixture::alpha
#define SetWindowPos(...) fixture::position(__VA_ARGS__)
#define SetTimer fixture::timer
#define KillTimer fixture::kill
#define ShowWindow fixture::show
#define NotifyWinEvent fixture::notify
namespace baseline {
using fixture::Palette;
using fixture::palette;
uint64_t animationNow() { return fixture::clockMs; }
class CandidateWindow : public fixture::Shell {
public:
    bool ensureResources(); bool paint(); void hide(bool animate = false); void updateAnimation(bool showWindow = false);
};
#include "../../build/search-render-diagnostics/baseline.inc"
}
namespace instrumented {
namespace searchdiag = wowtype::tsf::searchdiag;
using fixture::Palette;
using fixture::palette;
uint64_t animationNow() { return fixture::clockMs; }
class CandidateWindow : public fixture::Shell {
public:
    uint32_t searchDiagnosticAttempt_ = 0;
    searchdiag::runtime::Context searchDiagnosticPaintContext_, searchDiagnosticResourceContext_, searchDiagnosticAnimationContext_;
    bool searchDiagnosticRequestedOwner_ = false;
    uint32_t searchDiagnosticState(BYTE alpha = 0, bool revealing = false) const noexcept;
    bool ensureResources(); bool paint(); void hide(bool animate = false); void updateAnimation(bool showWindow = false);
};
#include "../../build/search-render-diagnostics/instrumented.inc"
}
#undef D2D1CreateFactory
#undef DWriteCreateFactory
#undef GetClientRect
#undef SetLayeredWindowAttributes
#undef SetWindowPos
#undef SetTimer
#undef KillTimer
#undef ShowWindow
#undef NotifyWinEvent
namespace fixture {
struct Snapshot {
    std::vector<Call> calls;
    bool result = false, visible = false, timer = false, positioned = false, target = false, brush = false;
    unsigned alpha = 0; DWORD lastError = 0;
    bool operator==(const Snapshot& o) const { return calls == o.calls && result == o.result && visible == o.visible && timer == o.timer &&
        positioned == o.positioned && target == o.target && brush == o.brush && alpha == o.alpha && lastError == o.lastError; }
};
template<class T> Snapshot execute(const std::string& scenario, uint32_t attempt = 0) {
    Trace trace; trace.scenario = scenario; current = &trace; clockMs = 10000;
    T c; c.hwnd_ = createOwn(); check(c.hwnd_ != nullptr, "SELF_OWNED_WINDOW_CREATED");
    if (!c.hwnd_) { current = nullptr; return {}; }
    ::SetLayeredWindowAttributes(c.hwnd_, 0, 0, LWA_ALPHA);
    const bool animated = scenario == "animation" || scenario == "timer-failed";
    c.animate_ = animated; c.motion_.show(clockMs, animated, -10);
    if constexpr (std::is_same_v<T, instrumented::CandidateWindow>) c.searchDiagnosticAttempt_ = attempt;
    if (scenario == "same-hwnd-hide") trace.onPosition = [&] { c.hide(); };
    if (scenario == "reentrant-attempt" || scenario == "reentrant-off-attempt") trace.onPosition = [&] {
        // CONTROLLED_NEW_SHOW_ATTEMPT_BOUNDARY, not the full original show().
        ::ShowWindow(c.hwnd_, SW_HIDE);
        if constexpr (std::is_same_v<T, instrumented::CandidateWindow>)
            c.searchDiagnosticAttempt_ = attempt && scenario == "reentrant-attempt" ? diag::runtime::beginShowAttempt() : 0;
        c.updateAnimation(true);
    };
    HWND replacement = nullptr;
    if (scenario == "replace-hwnd") {
        replacement = createOwn();
        trace.onPosition = [&] { ::DestroyWindow(c.hwnd_); c.hwnd_ = replacement; c.animationTimer_ = false; c.positioned_ = false; c.motion_ = wowtype::tsf::PopupMotion{}; };
    }
    if (scenario == "nested-ordinary") trace.onEnd = [&] { trace.nested = c.paint(); };
    bool result = false;
    if (scenario == "destroyed-hwnd") ::DestroyWindow(c.hwnd_);
    SetLastError(kSentinel);
    if (scenario == "ordinary" || scenario == "destroyed-hwnd") result = c.paint();
    else { c.updateAnimation(true); if (scenario == "animation") { clockMs += 70; c.updateAnimation(); clockMs += 100; c.updateAnimation(); } result = c.visible(); }
    Snapshot s; s.lastError = GetLastError(); s.result = result;
    s.visible = c.visible(); s.timer = c.animationTimer_; s.positioned = c.positioned_; s.target = !!c.target_; s.brush = !!c.brush_;
    BYTE opacity = 0; COLORREF color = 0; DWORD flags = 0;
    if (IsWindow(c.hwnd_)) GetLayeredWindowAttributes(c.hwnd_, &color, &opacity, &flags);
    s.alpha = opacity; s.calls = trace.calls;
    ::KillTimer(c.hwnd_, T::kAnimationTimer);
    if (IsWindow(c.hwnd_)) ::DestroyWindow(c.hwnd_);
    if (replacement && replacement != c.hwnd_ && IsWindow(replacement)) ::DestroyWindow(replacement);
    current = nullptr; return s;
}
std::vector<diag::Record> published() {
    std::vector<diag::Record> out; for (auto& r : diag::runtime::g_block.records) if (diag::readCounter(r.commit)) out.push_back(r); return out;
}
size_t count(const std::vector<diag::Record>& rows, diag::Stage stage, int aux = -1) {
    return static_cast<size_t>(std::count_if(rows.begin(), rows.end(), [=](const auto& r){return r.stage == static_cast<uint32_t>(stage) && (aux < 0 || r.aux == static_cast<uint32_t>(aux));}));
}
void records(const std::string& scenario) {
    const auto rows = published(); check(!rows.empty(), "DIAGNOSTIC_ON_PUBLISHES_ONLY_NUMERIC_RECORDS");
    bool valid = true, errors = true, successNoStaleError = true;
    for (size_t i = 0; i < rows.size(); ++i) {
        const auto& r = rows[i]; valid = valid && r.commit == static_cast<LONG>(i+1) && diag::validFields(r.stage, r.attempt, r.stateBits, r.aux);
        if ((r.stage == 10 || r.stage == 11 || r.stage == 12 || r.stage == 13) && r.hr == E_ACCESSDENIED) errors = errors && r.win32 == 0;
        if (r.hr == S_OK) successNoStaleError = successNoStaleError && r.win32 == 0;
        std::printf("{\"numeric_record\":1,\"slot\":%ld,\"stage\":%u,\"attempt\":%u,\"hr\":%ld,\"win32\":%u,\"state\":%u,\"aux\":%u,\"boundary\":\"%s\"}\n",
            r.commit,r.stage,r.attempt,static_cast<long>(r.hr),r.win32,r.stateBits,r.aux,
            scenario.find("denied") != std::string::npos || scenario == "target-retry" ? "INJECTED_NOT_SITE_ERROR" : "OWN_HWND_OR_EXPLICIT_API_SEAM_NOT_SEARCHHOST");
    }
    check(valid, "ALL_COMMITTED_ROWS_SCHEMA_VALID_AND_UNIQUE"); check(errors, "HRESULT_FAILURE_NOT_REPLACED_BY_LASTERROR"); check(successNoStaleError, "SUCCESS_NEVER_SERIALIZES_STALE_LASTERROR");
    if (scenario == "target-denied" || scenario == "brush-denied" || scenario == "enddraw-denied" || scenario == "resources-denied") {
        check(count(rows,diag::Stage::PaintTerminal,1)==1 && count(rows,diag::Stage::PaintTerminal,2)==1, "TWO_FAILED_PAINTS_KEEP_FIRST_SECOND_PASS");
        check(count(rows,diag::Stage::FirstDrawFailure)==1 && count(rows,diag::Stage::Hide,1)==1, "DOUBLE_FAILURE_EXPLICITLY_PRECEDES_HIDE");
        const uint32_t stage = scenario == "target-denied" ? 10u : scenario == "brush-denied" ? 11u : scenario == "enddraw-denied" ? 12u : 13u;
        check(std::any_of(rows.begin(),rows.end(),[=](const auto& r){return r.stage==stage && r.hr==E_ACCESSDENIED;}), "INJECTED_ORIGINAL_HRESULT_BITS_PRESENT_AT_EXACT_STAGE");
    }
    if (scenario == "ordinary") check(count(rows,diag::Stage::PaintTerminal,0)==1, "ORDINARY_PAINT_EXPLICIT_PASS_ZERO");
    if (scenario == "nested-ordinary") check(count(rows,diag::Stage::PaintTerminal,0)==1 && count(rows,diag::Stage::PaintTerminal,1)==1, "NESTED_PAINT_NOT_MISLABELED_FIRST_OR_SECOND");
    if (scenario == "target-retry") check(count(rows,diag::Stage::CreateHwndTarget)==2 && count(rows,diag::Stage::FirstDrawFailure)==0, "ONE_FAILURE_RETRIES_ONCE_THEN_SUCCEEDS");
    if (scenario == "success" || scenario == "animation" || scenario == "nested-ordinary") check(count(rows,diag::Stage::EndDraw)>=1 && count(rows,diag::Stage::FirstDrawFailure)==0, "ACTUAL_DIRECT2D_ENDDRAW_REACHED");
    if (scenario == "clientrect-failed" || scenario == "destroyed-hwnd") check(std::any_of(rows.begin(),rows.end(),[](const auto& r){return r.stage==9 && r.hr==S_FALSE && r.win32==ERROR_INVALID_WINDOW_HANDLE;}), "CLIENTRECT_FALSE_ERROR_RECORDED_WITHOUT_NEW_EARLY_RETURN");
    if (scenario == "reentrant-attempt") {
        bool a = false, b = false; for (const auto& r:rows) if (r.stage==14 && r.aux==1) { a = a || r.attempt==1; b = b || r.attempt==2; }
        check(a && b && count(rows,diag::Stage::PaintTerminal)==2, "SAME_HWND_INNER_B_AND_OUTER_A_KEEP_DISTINCT_CAPTURED_ATTEMPTS");
    }
    if (scenario == "reentrant-off-attempt") check(count(rows,diag::Stage::PaintTerminal)==1 && std::all_of(rows.begin(),rows.end(),[](const auto& r){return r.attempt==1;}), "EXPLICIT_ZERO_INNER_CONTEXT_NEVER_FALLS_BACK_TO_OLD_ATTEMPT");
}
void protocol() {
    diag::Block b{}; const uint32_t build[8]={1,2,3,4,5,6,7,8};
    SetLastError(kSentinel); check(diag::initialize(b,build,GetCurrentProcessId(),1) && GetLastError()==kSentinel,"INITIALIZE_PRESERVES_LASTERROR");
    SetLastError(kSentinel); check(!diag::initialize(b,build,GetCurrentProcessId(),2) && GetLastError()==kSentinel,"INITIALIZE_NEVER_RESETS_LIVE_BLOCK");
    bool attempts=true; for(uint32_t i=1;i<=12;++i){SetLastError(kSentinel);attempts=attempts&&diag::beginAttempt(b)==i&&GetLastError()==kSentinel;}
    SetLastError(kSentinel);attempts=attempts&&!diag::beginAttempt(b)&&GetLastError()==kSentinel;
    check(attempts&&b.header.attempts==12,"TWELVE_ATTEMPTS_SATURATE_WITH_LASTERROR_INTACT");
    SetLastError(kSentinel);check(!diag::record(b,diag::Stage::Alpha,S_OK,0,0,0)&&GetLastError()==kSentinel,"RENDER_ATTEMPT_ZERO_REJECTED_PRESERVES_LASTERROR");
    diag::Block disabled{};SetLastError(kSentinel);check(!diag::record(disabled,diag::Stage::Alpha,S_OK,0,1,0)&&!diag::beginAttempt(disabled)&&GetLastError()==kSentinel,"DISABLED_WRITER_HAS_NO_RECORD_OR_LASTERROR_SIDE_EFFECT");
    std::atomic<bool> bad{false};std::atomic<unsigned> live{8};std::vector<std::thread> threads;
    for(unsigned id=1;id<=8;++id)threads.emplace_back([&,id]{for(unsigned n=0;n<32;++n){SetLastError(kSentinel);diag::record(b,diag::Stage::Alpha,static_cast<HRESULT>(id),id^0x33u,1,diag::state(0,0,id));if(GetLastError()!=kSentinel)bad=true;}--live;});
    while(live.load()){for(auto& r:b.records){const LONG c=diag::readCounter(r.commit);if(c&&(r.stage!=17||r.attempt!=1||r.hr<1||r.hr>8||r.win32!=(static_cast<uint32_t>(r.hr)^0x33u)||r.stateBits!=diag::state(0,0,static_cast<uint32_t>(r.hr))))bad=true;}std::this_thread::yield();}
    for(auto& t:threads)t.join();check(!bad&&b.header.reserved==96&&b.header.committed==96,"CONCURRENT_COMMIT_PUBLISHES_ONLY_COMPLETE_UNIQUE_BODIES");
    bool immutable=true;for(size_t n=0;n<96;++n)immutable=immutable&&b.records[n].commit==static_cast<LONG>(n+1);
    const auto first=b.records[0];SetLastError(kSentinel);check(!diag::record(b,diag::Stage::Alpha,E_FAIL,99,1,0)&&b.records[0].hr==first.hr&&immutable&&GetLastError()==kSentinel,"FULL_BUFFER_DROPS_WITHOUT_OVERWRITE_OR_LASTERROR_CHANGE");
    InterlockedExchange(&b.header.dropped,LONG_MAX-1);diag::record(b,diag::Stage::Alpha,E_FAIL,0,1,0);diag::record(b,diag::Stage::Alpha,E_FAIL,0,1,0);
    check(b.header.dropped==LONG_MAX,"DROPPED_COUNTER_SATURATES_NEVER_WRAPS");
    diag::runtime::Context context{};{diag::runtime::ContextScope scope(context,0,2);const auto chosen=diag::runtime::consume(context,11);check(chosen.valid&&chosen.attempt==0&&chosen.pass==2&&!context.valid,"VALID_ZERO_CONTEXT_CONSUMED_WITHOUT_FALLBACK");}
}
void identity() {
    auto& b=diag::runtime::g_block;
    check(b.header.magic0==diag::kMagic0&&b.header.magic1==diag::kMagic1&&b.header.headerBytes==128&&b.header.capacity==96,"DISABLED_SECTION_ALREADY_HAS_EXPLICIT_SCHEMA_IDENTITY");
    SetLastError(kSentinel);diag::runtime::initializeSearchIdentity();check(GetLastError()==kSentinel&&b.header.enabled==0&&b.header.reserved==0,"NON_SEARCH_EXE_CANNOT_ENABLE_WRITER_AND_LASTERROR_UNCHANGED");
    SetLastError(kSentinel);diag::runtime::initializeSearchIdentity();check(GetLastError()==kSentinel&&b.header.enabled==0,"REACTIVATION_DOES_NOT_RETRY_OR_RESET_IDENTITY");
    SetLastError(kSentinel);diag::runtime::render(diag::Stage::Alpha,S_OK,0,0,0);check(GetLastError()==kSentinel&&b.header.reserved==0,"RUNTIME_ATTEMPT_ZERO_OFF_IS_NOOP");
}
}
#include "search_render_diagnostics_v7_owner.inc"
int wmain(int argc,wchar_t** argv) {
    using namespace fixture;
    // The same fixed table drives discovery AND execution. No files/environment
    // define cases, and --list-cases runs no diagnostic, API, or fixture action.
    const std::vector<std::string> cases={"success","animation","target-denied","target-retry","brush-denied","enddraw-denied","resources-denied","clientrect-failed","destroyed-hwnd","timer-failed","position-failed","alpha-failed","ordinary","nested-ordinary","same-hwnd-hide","replace-hwnd","protocol","owner","reentrant-attempt","reentrant-off-attempt"};
    if(argc==2&&!std::wcscmp(argv[1],L"--list-cases")) {
        std::putchar('[');for(size_t n=0;n<cases.size();++n)std::printf("%s\"%s\"",n?",":"",cases[n].c_str());std::puts("]");return 0;
    }
    if(argc!=3||std::wcscmp(argv[1],L"--case"))return 2;
    std::string scenario;for(const wchar_t* p=argv[2];*p;++p){if(*p>127)return 2;scenario.push_back(static_cast<char>(*p));}
    if(std::find(cases.begin(),cases.end(),scenario)==cases.end())return 2;
    identity();
    if(scenario=="protocol")protocol();
    else {
        const HRESULT co=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);if(FAILED(co)){std::puts("{\"result\":\"OWN_COM_SETUP_BLOCKED\"}");return 2;}
        WNDCLASSEXW wc{};wc.cbSize=sizeof(wc);wc.lpfnWndProc=DefWindowProcW;wc.hInstance=GetModuleHandleW(nullptr);wc.lpszClassName=kClass;
        if(!RegisterClassExW(&wc)){CoUninitialize();return 2;}
        if(scenario=="owner")ownerCases();
        else {
            const auto original=execute<baseline::CandidateWindow>(scenario);
            const auto disabled=execute<instrumented::CandidateWindow>(scenario,0);
            check(original==disabled,"BASELINE_EQUALS_DIAGNOSTIC_OFF_API_ORDER_RETURN_HWND_STATE_TIMER_ALPHA_LASTERROR");
            const uint32_t build[8]={WOWTYPE_SEARCH_DIAG_BUILD_WORDS};SetLastError(kSentinel);
            check(diag::initialize(diag::runtime::g_block,build,GetCurrentProcessId(),1)&&GetLastError()==kSentinel,"FIXTURE_ONLY_ENABLE_EXPLICIT_LOCAL_BLOCK_NOT_SEARCH_PATH_SPOOF");
            const uint32_t attempt=diag::runtime::beginShowAttempt();check(attempt==1,"FRESH_PROCESS_FIRST_ATTEMPT_ONE");
            const auto enabled=execute<instrumented::CandidateWindow>(scenario,attempt);
            check(original==enabled,"BASELINE_EQUALS_DIAGNOSTIC_ON_API_ORDER_RETURN_HWND_STATE_TIMER_ALPHA_LASTERROR");
            if(scenario=="success"||scenario=="animation"||scenario=="target-retry")check(enabled.visible&&enabled.alpha==255&&enabled.target&&enabled.brush,"REAL_OWN_HWND_D2D_SUCCESS_IS_OPAQUE");
            records(scenario);
            const auto before=diag::runtime::g_block.header.reserved;while(diag::runtime::beginShowAttempt()){}
            SetLastError(kSentinel);diag::runtime::render(diag::Stage::Alpha,S_OK,0,diag::runtime::beginShowAttempt(),0);
            check(diag::runtime::g_block.header.reserved==before&&GetLastError()==kSentinel,"ATTEMPT_CAP_CANNOT_REENABLE_RENDER_RECORDS");
        }
        UnregisterClassW(kClass,wc.hInstance);CoUninitialize();
    }
    const unsigned ownerTest=scenario=="owner"?1u:0u;
    const unsigned reentryTest=scenario=="reentrant-attempt"||scenario=="reentrant-off-attempt"?1u:0u;
    std::printf("{\"result\":\"%s\",\"case\":\"%s\",\"assertions\":%u,\"failures\":%u,\"owner_fragment_fixture\":%u,\"controlled_reentry_boundary_fixture\":%u,\"production_functions\":\"VERBATIM_BASELINE_AND_INSTRUMENTED\",\"collaborators\":\"TYPED_FACADES_REAL_COM_SUCCESS_EXPLICIT_FAULT_SEAMS\",\"D2D\":\"SELF_OWNED_HWND_FORWARDED_NOT_SEARCHHOST\",\"SearchHost\":\"NOT_TESTED\",\"pixels\":\"NOT_OBSERVED\",\"product_fix\":0}\n",
        failures?"SEARCH_RENDER_DIAGNOSTICS_FAIL":"SEARCH_RENDER_DIAGNOSTICS_PASS",scenario.c_str(),assertions,failures,ownerTest,reentryTest);
    return failures?1:0;
}
