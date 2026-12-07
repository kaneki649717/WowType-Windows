// Standalone, opt-in metadata observer. Does not load/register/change an IME.
// Runtime: SearchReadonlyObserver.exe --pid N --seconds 12 --ack-read-only
// Self-test: SearchReadonlyObserver.exe --self-test (CURRENT PID, owned windows only).
// All stdout is one bounded JSON object; no file, title, text, key, or image reads.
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
#include <dwmapi.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cwchar>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

namespace {
constexpr wchar_t kCandidateClass[] = L"WowTypeCandidateWindow"; // Final v5 class.
constexpr wchar_t kSelfClass[] = L"WowTypeReadonlyObserverSelfTest";
constexpr wchar_t kSearchSuffix[] = L"\\SystemApps\\MicrosoftWindows.Client.CBS_cw5n1h2txyewy\\SearchHost.exe";
constexpr size_t kMaxRecords = 256, kMaxTracked = 8;
constexpr uint64_t kMaxEvents = 1024;
volatile LONG gCancelled = 0;

BOOL WINAPI cancelHandler(DWORD kind) {
    if (kind != CTRL_C_EVENT && kind != CTRL_BREAK_EVENT && kind != CTRL_CLOSE_EVENT) return FALSE;
    InterlockedExchange(&gCancelled, 1);
    return TRUE;
}
uint64_t fileTime(const FILETIME& value) {
    return (static_cast<uint64_t>(value.dwHighDateTime) << 32) | value.dwLowDateTime;
}
uint64_t number(HWND value) { return static_cast<uint64_t>(reinterpret_cast<uintptr_t>(value)); }
bool cancelled() { return InterlockedCompareExchange(&gCancelled, 0, 0) != 0; }
struct Handle {
    HANDLE value = nullptr;
    ~Handle() { if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value); }
    Handle() = default;
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
};
// This affects only the observer's calling thread; no process or target DPI mutation.
class ThreadDpiScope {
    DPI_AWARENESS_CONTEXT previous_ = nullptr;
    bool verified_ = false;
public:
    DWORD error = ERROR_SUCCESS;
    ThreadDpiScope() {
        previous_ = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        if (!previous_) { error = GetLastError(); return; }
        verified_ = AreDpiAwarenessContextsEqual(GetThreadDpiAwarenessContext(),
                                                DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2) != FALSE;
        if (!verified_) error = ERROR_INVALID_STATE;
    }
    ~ThreadDpiScope() { if (previous_) SetThreadDpiAwarenessContext(previous_); }
    bool ok() const { return previous_ && verified_; }
    ThreadDpiScope(const ThreadDpiScope&) = delete;
    ThreadDpiScope& operator=(const ThreadDpiScope&) = delete;
};
struct Options { DWORD pid = 0; unsigned seconds = 12; bool acknowledge = false; bool selfTest = false; };
bool decimal(const wchar_t* text, uint64_t maximum, uint64_t& out) {
    if (!text || !*text) return false;
    uint64_t value = 0;
    for (const wchar_t* at = text; *at; ++at) {
        if (*at < L'0' || *at > L'9') return false;
        const uint64_t digit = static_cast<uint64_t>(*at - L'0');
        if (digit > maximum || value > (maximum - digit) / 10) return false;
        value = value * 10 + digit;
    }
    out = value;
    return true;
}
bool parse(int argc, wchar_t** argv, Options& out) {
    if (argc == 2 && std::wcscmp(argv[1], L"--self-test") == 0) { out.selfTest = true; return true; }
    bool gotPid = false, gotSeconds = false, gotAck = false;
    for (int i = 1; i < argc; ++i) {
        if (std::wcscmp(argv[i], L"--ack-read-only") == 0 && !gotAck) {
            gotAck = out.acknowledge = true;
        } else if (std::wcscmp(argv[i], L"--pid") == 0 && !gotPid && i + 1 < argc) {
            uint64_t pid = 0;
            if (!decimal(argv[++i], std::numeric_limits<DWORD>::max(), pid) || !pid) return false;
            out.pid = static_cast<DWORD>(pid); gotPid = true;
        } else if (std::wcscmp(argv[i], L"--seconds") == 0 && !gotSeconds && i + 1 < argc) {
            uint64_t seconds = 0;
            if (!decimal(argv[++i], 15, seconds) || seconds < 1) return false;
            out.seconds = static_cast<unsigned>(seconds); gotSeconds = true;
        } else return false;
    }
    return gotPid && gotAck;
}
// Path data is used only by the whitelist and is never serialized.
bool allowedPath(const std::wstring& path, const std::wstring& windows) {
    return _wcsicmp(path.c_str(), (windows + kSearchSuffix).c_str()) == 0;
}
struct PolicyFacts {
    bool path = false, sameSession = false, sameUser = false, observerElevated = false, targetElevated = false;
    uint64_t creation = 0;
};
bool allowedPolicy(const PolicyFacts& p) {
    return p.path && p.sameSession && p.sameUser && !p.observerElevated && !p.targetElevated && p.creation != 0;
}
bool tokenFacts(HANDLE process, std::vector<BYTE>& user, bool& elevated, DWORD& error) {
    Handle token;
    if (!OpenProcessToken(process, TOKEN_QUERY, &token.value)) { error = GetLastError(); return false; }
    TOKEN_ELEVATION value{}; DWORD bytes = 0;
    if (!GetTokenInformation(token.value, TokenElevation, &value, sizeof(value), &bytes)) { error = GetLastError(); return false; }
    elevated = value.TokenIsElevated != 0;
    GetTokenInformation(token.value, TokenUser, nullptr, 0, &bytes);
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || bytes == 0 || bytes > 65536) { error = ERROR_INVALID_DATA; return false; }
    user.resize(bytes);
    if (!GetTokenInformation(token.value, TokenUser, user.data(), bytes, &bytes)) { error = GetLastError(); return false; }
    return true;
}
struct Identity {
    Handle process;
    DWORD pid = 0, session = 0, error = 0;
    uint64_t creation = 0;
    bool selfOwned = false;
    // selfOwned is set only in selfTests(), not by a general-purpose target switch.
    bool open(DWORD target, bool self) {
        if (!target || (self && target != GetCurrentProcessId())) { error = ERROR_ACCESS_DENIED; return false; }
        selfOwned = self; pid = target;
        DWORD ours = 0;
        if (!ProcessIdToSessionId(GetCurrentProcessId(), &ours) || !ProcessIdToSessionId(pid, &session)) { error = GetLastError(); return false; }
        if (session != ours) { error = ERROR_ACCESS_DENIED; return false; }
        process.value = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, pid);
        if (!process.value) { error = GetLastError(); return false; }
        FILETIME made{}, exited{}, kernel{}, userTime{};
        if (!GetProcessTimes(process.value, &made, &exited, &kernel, &userTime)) { error = GetLastError(); return false; }
        creation = fileTime(made);
        if (!creation) { error = ERROR_INVALID_DATA; return false; }
        if (self) return current(); // ONLY our own process/windows in this branch.
        wchar_t image[32768]{}; DWORD length = static_cast<DWORD>(std::size(image));
        if (!QueryFullProcessImageNameW(process.value, 0, image, &length)) { error = GetLastError(); return false; }
        wchar_t windows[MAX_PATH + 1]{};
        const UINT count = GetWindowsDirectoryW(windows, static_cast<UINT>(std::size(windows)));
        if (!count || count >= std::size(windows)) { error = ERROR_INVALID_DATA; return false; }
        std::vector<BYTE> ourUser, targetUser;
        bool ourElevation = false, theirElevation = false;
        if (!tokenFacts(GetCurrentProcess(), ourUser, ourElevation, error) ||
            !tokenFacts(process.value, targetUser, theirElevation, error)) return false;
        const auto* a = reinterpret_cast<const TOKEN_USER*>(ourUser.data());
        const auto* b = reinterpret_cast<const TOKEN_USER*>(targetUser.data());
        const PolicyFacts facts{allowedPath(std::wstring(image, length), windows), session == ours,
            EqualSid(a->User.Sid, b->User.Sid) != FALSE, ourElevation, theirElevation, creation};
        if (!allowedPolicy(facts)) { error = ERROR_ACCESS_DENIED; return false; }
        return current();
    }
    bool current() const {
        if (!process.value || WaitForSingleObject(process.value, 0) != WAIT_TIMEOUT || GetProcessId(process.value) != pid) return false;
        FILETIME made{}, exited{}, kernel{}, user{}; DWORD nowSession = 0;
        return GetProcessTimes(process.value, &made, &exited, &kernel, &user) && fileTime(made) == creation &&
            ProcessIdToSessionId(pid, &nowSession) && nowSession == session;
    }
};
bool candidate(HWND window, const Identity& id) {
    if (!window || !id.current()) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    if (pid != id.pid) return false;
    wchar_t name[128]{};
    return GetClassNameW(window, name, static_cast<int>(std::size(name))) != 0 &&
        std::wcscmp(name, id.selfOwned ? kSelfClass : kCandidateClass) == 0;
}
enum class Hit { NotSampled, Candidate, CandidateChild, TargetOther, Other, None };
const char* hitName(Hit value) {
    switch (value) {
        case Hit::Candidate: return "CANDIDATE";
        case Hit::CandidateChild: return "CANDIDATE_CHILD";
        case Hit::TargetOther: return "TARGET_OTHER";
        case Hit::Other: return "OTHER";
        case Hit::None: return "NONE";
        default: return "NOT_SAMPLED";
    }
}
Hit hitAt(HWND expected, POINT point, DWORD target) {
    const HWND found = WindowFromPoint(point);
    if (!found) return Hit::None;
    if (found == expected) return Hit::Candidate;
    if (IsChild(expected, found)) return Hit::CandidateChild;
    DWORD pid = 0; GetWindowThreadProcessId(found, &pid);
    return pid == target ? Hit::TargetOther : Hit::Other; // No foreign identity/text read.
}
enum class Phase { Initial, Event, Settled, Final, SelfTest };
const char* phaseName(Phase p) {
    switch (p) {
        case Phase::Initial: return "INITIAL";
        case Phase::Event: return "EVENT";
        case Phase::Settled: return "SETTLED";
        case Phase::Final: return "FINAL";
        default: return "SELF_OWNED_TEST";
    }
}
struct Snapshot {
    Phase phase = Phase::Initial;
    uint64_t tick = 0, hwnd = 0, owner = 0, focus = 0;
    DWORD event = 0, thread = 0, ownerPid = 0;
    UINT dpi = 0;
    LONG object = 0, child = 0;
    bool valid = false, consistent = false, visible = false, enabled = false, rectOk = false, onMonitor = false;
    bool layered = false, alphaKnown = false, alphaOk = false, guiOk = false, foregroundTarget = false;
    RECT rect{};
    uint64_t style = 0, exStyle = 0;
    DWORD styleError = 0, exStyleError = 0, alphaError = 0, alphaFlags = 0;
    BYTE alpha = 255;
    HRESULT cloakHr = E_PENDING;
    DWORD cloaked = 0;
    std::array<Hit, 5> hits{};
};
Snapshot observe(HWND window, const Identity& id, Phase phase, DWORD event = 0, LONG object = 0, LONG child = 0) {
    Snapshot s; s.phase = phase; s.tick = GetTickCount64(); s.hwnd = number(window);
    s.event = event; s.object = object; s.child = child;
    if (!candidate(window, id)) return s;
    s.valid = true;
    s.dpi = GetDpiForWindow(window);
    DWORD pid = 0; s.thread = GetWindowThreadProcessId(window, &pid);
    const HWND owner = GetWindow(window, GW_OWNER); s.owner = number(owner);
    if (owner) GetWindowThreadProcessId(owner, &s.ownerPid);
    s.visible = IsWindowVisible(window) != FALSE; s.enabled = IsWindowEnabled(window) != FALSE;
    s.rectOk = GetWindowRect(window, &s.rect) != FALSE;
    const bool area = s.rectOk && s.rect.right > s.rect.left && s.rect.bottom > s.rect.top;
    s.onMonitor = area && MonitorFromRect(&s.rect, MONITOR_DEFAULTTONULL) != nullptr;
    SetLastError(ERROR_SUCCESS);
    s.style = static_cast<uint64_t>(GetWindowLongPtrW(window, GWL_STYLE)); s.styleError = GetLastError();
    SetLastError(ERROR_SUCCESS);
    s.exStyle = static_cast<uint64_t>(GetWindowLongPtrW(window, GWL_EXSTYLE)); s.exStyleError = GetLastError();
    s.layered = (s.exStyle & WS_EX_LAYERED) != 0;
    s.alphaKnown = !s.layered;
    if (s.layered) {
        COLORREF color = 0; // Color key is not retained or serialized.
        SetLastError(ERROR_SUCCESS);
        s.alphaOk = GetLayeredWindowAttributes(window, &color, &s.alpha, &s.alphaFlags) != FALSE;
        s.alphaError = s.alphaOk ? ERROR_SUCCESS : GetLastError();
        s.alphaKnown = s.alphaOk;
        if (s.alphaOk && !(s.alphaFlags & LWA_ALPHA)) s.alpha = 255;
    }
    s.cloakHr = DwmGetWindowAttribute(window, DWMWA_CLOAKED, &s.cloaked, sizeof(s.cloaked));
    GUITHREADINFO gui{}; gui.cbSize = sizeof(gui);
    s.guiOk = GetGUIThreadInfo(s.thread, &gui) != FALSE;
    if (s.guiOk && gui.hwndFocus) {
        DWORD focusPid = 0; GetWindowThreadProcessId(gui.hwndFocus, &focusPid);
        if (focusPid == id.pid) s.focus = number(gui.hwndFocus);
    }
    DWORD foregroundPid = 0;
    const HWND foreground = GetForegroundWindow();
    if (foreground) GetWindowThreadProcessId(foreground, &foregroundPid);
    s.foregroundTarget = foregroundPid == id.pid;
    if (area && candidate(window, id)) {
        const LONG midX = static_cast<LONG>((static_cast<int64_t>(s.rect.left) + s.rect.right) / 2);
        const LONG midY = static_cast<LONG>((static_cast<int64_t>(s.rect.top) + s.rect.bottom) / 2);
        const LONG qX = static_cast<LONG>((static_cast<int64_t>(s.rect.left) * 3 + s.rect.right) / 4);
        const LONG tqX = static_cast<LONG>((static_cast<int64_t>(s.rect.left) + static_cast<int64_t>(s.rect.right) * 3) / 4);
        const LONG qY = static_cast<LONG>((static_cast<int64_t>(s.rect.top) * 3 + s.rect.bottom) / 4);
        const LONG tqY = static_cast<LONG>((static_cast<int64_t>(s.rect.top) + static_cast<int64_t>(s.rect.bottom) * 3) / 4);
        const POINT points[] = {{midX, midY}, {qX, midY}, {tqX, midY}, {midX, qY}, {midX, tqY}};
        for (size_t i = 0; i < s.hits.size(); ++i) s.hits[i] = hitAt(window, points[i], id.pid);
    }
    s.consistent = candidate(window, id);
    return s;
}
std::string snapshotJson(const Snapshot& s, uint64_t start) {
    std::ostringstream o;
    o << "{\"phase\":\"" << phaseName(s.phase) << "\",\"elapsed_ms\":" << (s.tick >= start ? s.tick - start : 0)
      << ",\"hwnd\":" << s.hwnd << ",\"event\":" << s.event << ",\"object\":" << s.object << ",\"child\":" << s.child
      << ",\"valid\":" << s.valid << ",\"consistent\":" << s.consistent << ",\"thread\":" << s.thread << ",\"dpi\":" << s.dpi
      << ",\"owner\":" << s.owner << ",\"owner_pid\":" << s.ownerPid << ",\"focus_target_hwnd\":" << s.focus
      << ",\"gui_ok\":" << s.guiOk << ",\"foreground_target\":" << s.foregroundTarget
      << ",\"visible\":" << s.visible << ",\"enabled\":" << s.enabled << ",\"rect_ok\":" << s.rectOk
      << ",\"rect\":[" << s.rect.left << ',' << s.rect.top << ',' << s.rect.right << ',' << s.rect.bottom << ']'
      << ",\"on_monitor\":" << s.onMonitor << ",\"style\":" << s.style << ",\"exstyle\":" << s.exStyle
      << ",\"style_error\":" << s.styleError << ",\"exstyle_error\":" << s.exStyleError
      << ",\"layered\":" << s.layered << ",\"alpha_known\":" << s.alphaKnown << ",\"alpha_ok\":" << s.alphaOk
      << ",\"alpha\":" << static_cast<unsigned>(s.alpha) << ",\"alpha_flags\":" << s.alphaFlags << ",\"alpha_error\":" << s.alphaError
      << ",\"cloak_hr\":" << static_cast<long>(s.cloakHr) << ",\"cloaked\":" << s.cloaked << ",\"hit_test\":[";
    for (size_t i = 0; i < s.hits.size(); ++i) { if (i) o << ','; o << '"' << hitName(s.hits[i]) << '"'; }
    o << "]}"; return o.str();
}
struct Budget {
    uint64_t deadline = 0;
    bool permits(uint64_t now, bool stop, size_t used) const { return !stop && now < deadline && used < kMaxRecords; }
};
struct Tracked { HWND window = nullptr; uint64_t first = 0, lastSample = 0; bool alive = true; };
struct State {
    Identity& identity;
    uint64_t start = GetTickCount64();
    Budget budget;
    std::vector<Snapshot> records;
    std::vector<Tracked> windows;
    uint64_t received = 0, dropped = 0, rejected = 0;
    unsigned enumerated = 0;
    bool capacity = false, enumLimited = false, enumFailed = false, identityLost = false, callbackFailure = false;
    Phase enumPhase = Phase::Initial;
    explicit State(Identity& id, unsigned seconds) : identity(id) {
        budget.deadline = start + static_cast<uint64_t>(seconds) * 1000;
        records.reserve(kMaxRecords); windows.reserve(kMaxTracked);
    }
    bool allowed() const { return budget.permits(GetTickCount64(), cancelled(), records.size()) && !capacity && !identityLost; }
    void add(HWND window, Phase phase, DWORD event = 0, LONG object = 0, LONG child = 0) {
        if (!allowed()) { ++dropped; if (records.size() >= kMaxRecords) capacity = true; return; }
        if (!identity.current()) { identityLost = true; return; }
        if (!candidate(window, identity)) { ++rejected; return; }
        auto found = std::find_if(windows.begin(), windows.end(), [window](const Tracked& t) { return t.window == window; });
        if (found == windows.end()) {
            if (windows.size() >= kMaxTracked) { ++dropped; capacity = true; return; }
            windows.push_back({window, GetTickCount64(), 0, true}); found = windows.end() - 1;
        } else if (!found->alive) { found->first = GetTickCount64(); found->alive = true; }
        found->lastSample = GetTickCount64();
        records.push_back(observe(window, identity, phase, event, object, child));
    }
};
State* gState = nullptr;
BOOL CALLBACK enumerate(HWND window, LPARAM raw) {
    auto& s = *reinterpret_cast<State*>(raw);
    if (++s.enumerated > 4096) { s.enumLimited = true; return FALSE; }
    if (!s.allowed()) return FALSE;
    DWORD pid = 0; GetWindowThreadProcessId(window, &pid);
    if (pid == s.identity.pid) s.add(window, s.enumPhase);
    return TRUE;
}
void scan(State& s, Phase phase) {
    if (!s.allowed()) return;
    s.enumPhase = phase; s.enumerated = 0;
    SetLastError(ERROR_SUCCESS);
    const BOOL ok = EnumWindows(enumerate, reinterpret_cast<LPARAM>(&s));
    if (!ok && s.allowed() && !s.enumLimited) s.enumFailed = true;
}
void CALLBACK eventCallback(HWINEVENTHOOK, DWORD event, HWND window, LONG object, LONG child, DWORD, DWORD) noexcept {
    if (!gState) return;
    auto& s = *gState;
    try {
        if (!s.allowed()) { ++s.dropped; return; }
        if (++s.received > kMaxEvents) { ++s.dropped; s.capacity = true; return; }
        if (event == EVENT_OBJECT_DESTROY) {
            auto found = std::find_if(s.windows.begin(), s.windows.end(), [window](const Tracked& t) { return t.window == window; });
            if (found != s.windows.end() && found->alive && !IsWindow(window)) {
                found->alive = false;
                Snapshot ended; ended.phase = Phase::Event; ended.tick = GetTickCount64(); ended.hwnd = number(window);
                ended.event = event; ended.object = object; ended.child = child;
                s.records.push_back(ended);
                return;
            }
        }
        s.add(window, Phase::Event, event, object, child);
    } catch (...) { s.callbackFailure = true; s.capacity = true; }
}
struct Hooks {
    std::array<HWINEVENTHOOK, 4> items{};
    ~Hooks() { for (auto hook : items) if (hook) UnhookWinEvent(hook); }
    bool install(DWORD pid) {
        const DWORD ranges[][2] = {{EVENT_OBJECT_IME_SHOW, EVENT_OBJECT_IME_CHANGE},
            {EVENT_OBJECT_SHOW, EVENT_OBJECT_HIDE}, {EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE},
            {EVENT_OBJECT_DESTROY, EVENT_OBJECT_DESTROY}};
        for (size_t i = 0; i < items.size(); ++i) {
            items[i] = SetWinEventHook(ranges[i][0], ranges[i][1], nullptr, eventCallback, pid, 0, WINEVENT_OUTOFCONTEXT);
            if (!items[i]) return false;
        }
        return true;
    }
};
void emitError(const char* result, DWORD error) {
    std::printf("{\"schema\":1,\"result\":\"%s\",\"win32_error\":%lu,\"route\":\"ROUTE_UNKNOWN\",\"pixels\":\"NOT_OBSERVED\"}\n", result, error);
}
int runObserver(const Options& options) {
    Identity identity;
    if (!identity.open(options.pid, false)) { emitError("IDENTITY_BLOCKED", identity.error); return 20; }
    ThreadDpiScope physicalDpi;
    if (!physicalDpi.ok()) { emitError("DPI_CONTEXT_BLOCKED", physicalDpi.error); return 20; }
    // Remain on our existing desktop. Do not open, switch, or attach another one.
    // A normal user launch is required; absent shell on this desktop is a block.
    if (!FindWindowW(L"Shell_TrayWnd", nullptr)) { emitError("DESKTOP_BLOCKED", ERROR_ACCESS_DENIED); return 20; }
    if (!SetConsoleCtrlHandler(cancelHandler, TRUE)) { emitError("CANCEL_HANDLER_BLOCKED", GetLastError()); return 20; }
    struct CancelCleanup { ~CancelCleanup() { SetConsoleCtrlHandler(cancelHandler, FALSE); } } cleanup;
    State s(identity, options.seconds);
    Hooks hooks;
    gState = &s;
    struct StateCleanup { ~StateCleanup() { gState = nullptr; } } stateCleanup;
    if (!hooks.install(identity.pid)) { emitError("EVENT_HOOK_BLOCKED", GetLastError()); return 23; }
    scan(s, Phase::Initial);
    uint64_t nextSample = s.start + 250;
    // Reserve 100ms of the requested budget for a bounded final enumeration.
    while (s.allowed() && GetTickCount64() + 100 < s.budget.deadline) {
        if (!identity.current()) { s.identityLost = true; break; }
        const uint64_t now = GetTickCount64();
        if (now >= nextSample) {
            for (size_t i = 0; i < s.windows.size() && s.allowed(); ++i) {
                auto& tracked = s.windows[i];
                if (tracked.alive && now >= tracked.first + 200) s.add(tracked.window, Phase::Settled);
            }
            nextSample = now + 250;
        }
        MSG message{};
        for (unsigned batch = 0; batch < 64 && s.allowed() && PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE); ++batch) {
            if (message.message == WM_QUIT) { InterlockedExchange(&gCancelled, 1); break; }
            TranslateMessage(&message); DispatchMessageW(&message);
        }
        if (s.allowed()) MsgWaitForMultipleObjects(1, &identity.process.value, FALSE, 25, QS_ALLINPUT);
    }
    if (s.allowed()) scan(s, Phase::Final);
    const char* result = cancelled() ? "CANCELLED" : s.identityLost ? "TARGET_EXITED_OR_CHANGED" :
        s.callbackFailure ? "CALLBACK_BLOCKED" : s.capacity ? "CAPACITY_REACHED" : s.enumFailed ? "ENUMERATION_BLOCKED" : "OBSERVATION_COMPLETE";
    std::ostringstream o;
    o << "{\"schema\":1,\"result\":\"" << result << "\",\"target_pid\":" << identity.pid
      << ",\"target_session\":" << identity.session << ",\"target_creation_filetime\":" << identity.creation
      << ",\"duration_limit_ms\":" << options.seconds * 1000 << ",\"elapsed_ms\":" << GetTickCount64() - s.start
      << ",\"coordinate_context\":\"PER_MONITOR_AWARE_V2_PHYSICAL\""
      << ",\"candidate_ever_seen\":" << !s.windows.empty() << ",\"route\":\"ROUTE_UNKNOWN\",\"pixels\":\"NOT_OBSERVED\""
      << ",\"hit_test_meaning\":\"NOT_PIXEL_OR_BAND_PROOF\",\"events_received\":" << s.received
      << ",\"records_dropped\":" << s.dropped << ",\"noncandidate_events_or_windows_rejected\":" << s.rejected
      << ",\"enumeration_limited\":" << s.enumLimited << ",\"records\":[";
    for (size_t i = 0; i < s.records.size(); ++i) { if (i) o << ','; o << snapshotJson(s.records[i], s.start); }
    o << "]}";
    std::puts(o.str().c_str());
    return cancelled() ? 21 : s.identityLost ? 22 : (s.enumFailed || s.callbackFailure) ? 23 : 0;
}
struct Tests {
    unsigned failed = 0;
    std::vector<std::pair<const char*, bool>> values;
    void check(bool ok, const char* name) { values.emplace_back(name, ok); if (!ok) ++failed; }
};
LRESULT CALLBACK selfProc(HWND window, UINT message, WPARAM w, LPARAM l) { return DefWindowProcW(window, message, w, l); }
int selfTests() {
    Tests t;
    uint64_t parsed = 0;
    t.check(decimal(L"4294967295", 4294967295ULL, parsed) && parsed == 4294967295ULL, "UINT32_BOUNDARY");
    t.check(!decimal(L"4294967296", 4294967295ULL, parsed) && !decimal(L"-1", 4294967295ULL, parsed) &&
        !decimal(L"1x", 15, parsed) && !decimal(L"", 15, parsed), "DECIMAL_REJECTS_OVERFLOW_AND_NONNUMERIC");
    wchar_t a0[] = L"observer", a1[] = L"--self-test", a2[] = L"--pid", a3[] = L"1";
    wchar_t* badSelf[] = {a0, a1, a2, a3}; Options bad;
    t.check(!parse(4, badSelf, bad), "SELF_TEST_CANNOT_ACCEPT_FOREIGN_TARGET");
    const std::wstring windows = L"C:\\Windows";
    const std::wstring good = windows + kSearchSuffix;
    t.check(allowedPath(good, windows) && !allowedPath(L"C:\\Temp\\SearchHost.exe", windows) &&
        !allowedPath(good + L".evil", windows), "EXACT_SYSTEM_SEARCHHOST_PATH_ONLY");
    PolicyFacts p{true, true, true, false, false, 7};
    t.check(allowedPolicy(p), "VALID_READONLY_POLICY");
    bool rejected = true;
    for (int mutation = 0; mutation < 6; ++mutation) {
        auto changed = p;
        if (mutation == 0) changed.path = false;
        if (mutation == 1) changed.sameSession = false;
        if (mutation == 2) changed.sameUser = false;
        if (mutation == 3) changed.observerElevated = true;
        if (mutation == 4) changed.targetElevated = true;
        if (mutation == 5) changed.creation = 0;
        rejected = rejected && !allowedPolicy(changed);
    }
    t.check(rejected, "WHITELIST_SESSION_USER_ELEVATION_CREATION_FAIL_CLOSED");
    const Budget budget{100};
    t.check(budget.permits(99, false, 0) && !budget.permits(100, false, 0) &&
        !budget.permits(99, true, 0) && !budget.permits(99, false, kMaxRecords), "TIME_CANCEL_CAPACITY_GATES");
    InterlockedExchange(&gCancelled, 0); cancelHandler(CTRL_C_EVENT);
    t.check(cancelled(), "CTRL_C_CANCELLATION_FLAG"); InterlockedExchange(&gCancelled, 0);
    const auto originalDpi = GetThreadDpiAwarenessContext();
    {
        ThreadDpiScope scope;
        t.check(scope.ok() && AreDpiAwarenessContextsEqual(GetThreadDpiAwarenessContext(),
            DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2), "CURRENT_THREAD_PER_MONITOR_V2_VERIFIED");
    }
    t.check(AreDpiAwarenessContextsEqual(originalDpi, GetThreadDpiAwarenessContext()) != FALSE, "CURRENT_THREAD_DPI_SCOPE_RESTORED");
    ThreadDpiScope physicalDpi;
    Snapshot extreme; extreme.tick = 10; extreme.hwnd = std::numeric_limits<uint64_t>::max();
    extreme.rect.left = std::numeric_limits<LONG>::min(); extreme.rect.right = std::numeric_limits<LONG>::max();
    const std::string serialized = snapshotJson(extreme, 20);
    t.check(serialized.find("18446744073709551615") != std::string::npos && serialized.find("-2147483648") != std::string::npos &&
        serialized.find("\"elapsed_ms\":0") != std::string::npos && serialized.find("\\") == std::string::npos,
        "NUMERIC_FIXED_ENUM_SERIALIZATION_NO_RAW_STRINGS");
    Identity id;
    const bool opened = id.open(GetCurrentProcessId(), true);
    t.check(opened && id.current(), "SELF_TEST_PINNED_CURRENT_PID_IDENTITY");
    Identity wrong;
    t.check(!wrong.open(GetCurrentProcessId() == 1 ? 2 : 1, true), "SELF_TEST_REJECTS_NONCURRENT_PID_BEFORE_OPEN");
    WNDCLASSEXW wc{}; wc.cbSize = sizeof(wc); wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpfnWndProc = selfProc; wc.lpszClassName = kSelfClass;
    const ATOM atom = RegisterClassExW(&wc);
    t.check(atom != 0, "SELF_OWNED_WINDOW_CLASS");
    HWND window = nullptr;
    UINT testedDpi = 0;
    if (atom && opened && physicalDpi.ok()) window = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED,
        kSelfClass, L"", WS_POPUP, 40, 40, 120, 80, nullptr, nullptr, wc.hInstance, nullptr);
    t.check(window != nullptr, "SELF_OWNED_WINDOW_CREATED");
    if (window) {
        t.check(candidate(window, id), "ONLY_SELF_TEST_CLASS_ACCEPTED");
        const bool alphaSet = SetLayeredWindowAttributes(window, 0, 77, LWA_ALPHA) != FALSE;
        ShowWindow(window, SW_SHOWNOACTIVATE);
        const auto shown = observe(window, id, Phase::SelfTest);
        testedDpi = shown.dpi;
        t.check(alphaSet && shown.valid && shown.consistent && shown.visible && shown.rectOk &&
            shown.rect.right > shown.rect.left && shown.alphaKnown && shown.alpha == 77, "SELF_OWNED_VISIBLE_AND_ALPHA_METADATA");
        POINT origin{}, mapped{}; RECT client{};
        const bool toScreen = ClientToScreen(window, &origin) != FALSE;
        SetLastError(ERROR_SUCCESS);
        const int mapping = MapWindowPoints(window, nullptr, &mapped, 1);
        const bool mapOk = mapping != 0 || GetLastError() == ERROR_SUCCESS;
        const bool sameOrigin = origin.x == shown.rect.left && origin.y == shown.rect.top && mapped.x == origin.x && mapped.y == origin.y;
        const bool toClient = ScreenToClient(window, &origin) != FALSE;
        t.check(testedDpi != 0 && toScreen && mapOk && sameOrigin && toClient && origin.x == 0 && origin.y == 0 &&
            GetClientRect(window, &client) && client.right == shown.rect.right - shown.rect.left &&
            client.bottom == shown.rect.bottom - shown.rect.top, "SELF_OWNED_PHYSICAL_COORDINATE_ROUNDTRIP_AT_RECORDED_DPI");
        ShowWindow(window, SW_HIDE);
        const auto hidden = observe(window, id, Phase::SelfTest);
        t.check(hidden.valid && !hidden.visible, "SELF_OWNED_HIDDEN_METADATA");
        State state(id, 1); state.records.resize(kMaxRecords);
        state.add(window, Phase::SelfTest);
        t.check(state.records.size() == kMaxRecords && state.dropped == 1 && state.capacity, "REAL_CAPTURE_BUFFER_CAPACITY_IS_BOUNDED");
        Hooks ownHooks;
        t.check(ownHooks.install(GetCurrentProcessId()), "OUTOFCONTEXT_HOOKS_CURRENT_PID_ONLY_IN_SELF_TEST");
        DestroyWindow(window);
        t.check(!candidate(window, id), "DESTROYED_SELF_WINDOW_REJECTED");
    }
    if (atom) UnregisterClassW(kSelfClass, wc.hInstance);
    std::ostringstream o;
    o << "{\"schema\":1,\"result\":\"" << (t.failed ? "SELF_TEST_FAIL" : "SELF_TEST_PASS")
      << "\",\"scope\":\"CURRENT_PID_OWNED_WINDOWS_ONLY\",\"SearchHost\":\"NOT_TESTED\",\"pixels\":\"NOT_OBSERVED\",\"tested_dpi\":" << testedDpi
      << ",\"failed\":" << t.failed << ",\"tests\":[";
    for (size_t i = 0; i < t.values.size(); ++i) { if (i) o << ','; o << "{\"name\":\"" << t.values[i].first << "\",\"pass\":" << t.values[i].second << '}'; }
    o << "],\"serialization_fixture\":" << serialized << '}';
    std::puts(o.str().c_str());
    return t.failed ? 1 : 0;
}
} // namespace
int wmain(int argc, wchar_t** argv) {
    try {
        Options options;
        if (!parse(argc, argv, options)) { emitError("INVALID_ARGUMENTS", ERROR_INVALID_PARAMETER); return 2; }
        if (options.selfTest) return selfTests();
        return runObserver(options);
    } catch (...) { emitError("RESOURCE_BLOCKED", ERROR_NOT_ENOUGH_MEMORY); return 23; }
}
