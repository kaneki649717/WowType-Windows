// Diagnostic-only TSF UI negotiation probe; NOT a Windows Search replacement.
// Build with the Windows SDK, independently of the product source/library:
// cl /nologo /std:c++17 /EHsc /MT /utf-8 /W4 windows/tests/tsf_search_ui_probe.cpp /Fe:tsf_search_ui_probe.exe /link ole32.lib oleaut32.lib uuid.lib user32.lib imm32.lib dwmapi.lib
// Run each combination in a NEW process on a disposable interactive desktop:
// tsf_search_ui_probe.exe --control rich --show native --activate-once
// tsf_search_ui_probe.exe --control rich --show host   --activate-once
// tsf_search_ui_probe.exe --control edit --show native --activate-once
// tsf_search_ui_probe.exe --control edit --show host   --activate-once
// Optional: --thread-flags normal (default ui-only), --hold-ms 0..15000.
// Omit --activate-once to measure an already selected/inherited profile.
//
// Contract: real OS ITfThreadMgrEx, UIElementMgr/Sink, and standard EDIT/RichEdit.
// BeginUIElement returns TRUE (native) or FALSE (host). FALSE is normal host UI
// negotiation, NOT a visibility/permission bypass. Host mode reads real candidate
// strings but prints only counts/lengths; it intentionally draws no candidate UI.
// QI/GetSelectionStyle/ShowCandidateNumbers are read-only; SetIntegrationStyle,
// SetSelection, Finalize, Show and synthetic product COM objects are not used.
// The sole activation is process-local, guarded by this process's foreground
// edit control, before the FIRST measured key. No off/on recovery or warmup keys.
// The original profile is restored only during cleanup, never to retry a test.
//
// Observe three independent facts: UIElement negotiation/data, creation/state of
// the native candidate HWND, and first-round keyboard/commit success. A visible
// HWND (even nonzero alpha) is NOT pixel proof and is NOT real SearchHost evidence.
// No screenshots, other-process HWND inspection, GetWindowBand/SetWindowBand,
// AttachThreadInput, registry changes, registration, or product changes are used.
// GetWindowBand is undocumented and explicitly NOT observed. GetTextExt is only
// requested AFTER the first input/settled candidate observation, never as warmup.
// UI evidence is frozen before that geometry request and the numeric commit;
// later callbacks/state cannot retroactively validate the initial observation.
// If the first-round keyboard gate/commit fails, Search drawing is INCONCLUSIVE:
// repair that upstream failure and rerun this SAME probe, not a recovery loop.
// A sampled closed compartment is logged as an observation, not a causal proof.
//
// Exit: 0 requested observation obtained (NOT pixel/Search compatibility proof),
// 10 upstream keyboard/commit failure; 11 requested UI evidence not observed;
// 12 WowType profile not selected; 20 foreground/input BLOCKED; 21 setup failure;
// 22 one-shot profile activation failed; 2 invalid arguments.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <windows.h>
#include <msctf.h>
#include <ctffunc.h>
#include <richedit.h>
#include <dwmapi.h>
#include <wrl/client.h>
#include <algorithm>
#include <cstdio>
#include <cwchar>
#include <memory>
#include <string>
#include <utility>

using Microsoft::WRL::ComPtr;
namespace {
const CLSID kClsid{0xa895b83f, 0x8f60, 0x4990, {0xa4, 0x8f, 0x17, 0x82, 0x1e, 0x3b, 0xc1, 0x4a}};
const GUID kProfile{0x8106db80, 0x2dc6, 0x4558, {0xb3, 0x68, 0x86, 0xd2, 0x6f, 0x78, 0xec, 0x68}};
const GUID kCandidate{0xe412925b, 0x554f, 0x4f3f, {0xa9, 0x85, 0x5c, 0x61, 0x7b, 0xf8, 0xcd, 0x5a}};
constexpr LANGID kLanguage = MAKELANGID(LANG_CHINESE, SUBLANG_CHINESE_SIMPLIFIED);
constexpr wchar_t kWindowClass[] = L"WowTypeSearchUiProbeOwnedWindow";
constexpr wchar_t kCandidateClass[] = L"WowTypeCandidateWindow";
struct Options {
    bool rich = true;
    BOOL show = TRUE;
    bool activateOnce = false;
    DWORD threadFlags = TF_TMAE_UIELEMENTENABLEDONLY;
    DWORD holdMs = 2000;
};
void hrLog(const char* stage, const char* api, HRESULT hr) {
    std::printf("pid=%lu tick=%llu stage=%s api=%s hr=0x%08lX\n", GetCurrentProcessId(),
        GetTickCount64(), stage, api, static_cast<unsigned long>(hr));
}
void pump(DWORD milliseconds) {
    const ULONGLONG deadline = GetTickCount64() + milliseconds;
    for (;;) {
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            if (message.message == WM_QUIT) return;
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        const ULONGLONG now = GetTickCount64();
        if (now >= deadline) return;
        MsgWaitForMultipleObjects(0, nullptr, FALSE,
            static_cast<DWORD>((std::min)(deadline - now, static_cast<ULONGLONG>(25))), QS_ALLINPUT);
    }
}
struct Apartment {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    ~Apartment() { if (SUCCEEDED(hr)) CoUninitialize(); }
};
struct Tsf {
    ComPtr<ITfThreadMgrEx> thread;
    ComPtr<ITfInputProcessorProfileMgr> profiles;
    ComPtr<ITfUIElementMgr> ui;
    ComPtr<ITfSource> source;
    TfClientId client = TF_CLIENTID_NULL;
    bool active = false;
    bool initialize(DWORD flags) {
        HRESULT hr = CoCreateInstance(CLSID_TF_ThreadMgr, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&thread));
        hrLog("setup", "CoCreateInstance(ThreadMgrEx)", hr);
        if (FAILED(hr) || !thread) return false;
        hr = thread->ActivateEx(&client, flags);
        hrLog("setup", "ActivateEx", hr);
        if (FAILED(hr)) return false;
        active = true;
        std::printf("pid=%lu client=%lu thread-flags=0x%lX\n", GetCurrentProcessId(), client, flags);
        hr = thread.As(&ui);
        hrLog("setup", "QI(UIElementMgr)", hr);
        if (FAILED(hr) || !ui) return false;
        hr = thread.As(&source);
        hrLog("setup", "QI(Source)", hr);
        if (FAILED(hr) || !source) return false;
        hr = CoCreateInstance(CLSID_TF_InputProcessorProfiles, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&profiles));
        hrLog("setup", "CoCreateInstance(ProfileMgr)", hr);
        return SUCCEEDED(hr) && profiles;
    }
    ~Tsf() { if (active && thread) thread->Deactivate(); }
};
LRESULT CALLBACK windowProcedure(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_CLOSE) { DestroyWindow(hwnd); return 0; }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}
struct OwnedWindow {
    HWND top = nullptr;
    HWND edit = nullptr;
    HMODULE richModule = nullptr;
    bool create(bool rich) {
        WNDCLASSEXW cls{};
        cls.cbSize = sizeof(cls);
        cls.hInstance = GetModuleHandleW(nullptr);
        cls.lpfnWndProc = windowProcedure;
        cls.lpszClassName = kWindowClass;
        cls.hCursor = LoadCursorW(nullptr, IDC_IBEAM);
        cls.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
        if (!RegisterClassExW(&cls) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
        top = CreateWindowExW(0, kWindowClass, L"WowType TSF UI probe (not Windows Search)",
            WS_OVERLAPPEDWINDOW, 120, 120, 720, 300, nullptr, nullptr, cls.hInstance, nullptr);
        if (!top) return false;
        if (rich) {
            richModule = LoadLibraryW(L"msftedit.dll");
            if (!richModule) return false;
        }
        edit = CreateWindowExW(WS_EX_CLIENTEDGE, rich ? MSFTEDIT_CLASS : L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_MULTILINE | ES_AUTOVSCROLL,
            20, 20, 660, 180, top, nullptr, cls.hInstance, nullptr);
        if (!edit) return false;
        if (rich) SendMessageW(edit, EM_SETEDITSTYLE, SES_USECTF, SES_USECTF);
        ShowWindow(top, SW_SHOW);
        UpdateWindow(top);
        return true;
    }
    bool safe(const char* stage) const {
        DWORD topPid = 0, editPid = 0;
        const DWORD topThread = GetWindowThreadProcessId(top, &topPid);
        const DWORD editThread = GetWindowThreadProcessId(edit, &editPid);
        GUITHREADINFO info{};
        info.cbSize = sizeof(info);
        const BOOL gotInfo = GetGUIThreadInfo(GetCurrentThreadId(), &info);
        const bool ok = IsWindow(top) && IsWindow(edit) && topPid == GetCurrentProcessId() &&
            editPid == GetCurrentProcessId() && topThread == GetCurrentThreadId() && editThread == topThread &&
            GetForegroundWindow() == top && gotInfo && info.hwndFocus == edit &&
            GetAncestor(edit, GA_ROOT) == top && IsWindowVisible(edit) && IsWindowEnabled(edit);
        std::printf("pid=%lu stage=%s own-foreground=%d top=%p edit=%p foreground=%p focus=%p\n",
            GetCurrentProcessId(), stage, ok, static_cast<void*>(top), static_cast<void*>(edit),
            static_cast<void*>(GetForegroundWindow()), static_cast<void*>(info.hwndFocus));
        return ok;
    }
    bool focus() {
        const BOOL requested = SetForegroundWindow(top); // Normal request, no restriction bypass.
        SetFocus(edit); // Both windows belong to the current thread.
        pump(300);
        std::printf("pid=%lu SetForegroundWindow=%d\n", GetCurrentProcessId(), requested);
        return safe("initial-focus");
    }
    bool key(WORD key) const {
        if (!safe("before-SendInput")) return false;
        for (int modifier : {VK_SHIFT, VK_CONTROL, VK_MENU, VK_LWIN, VK_RWIN}) {
            if (GetAsyncKeyState(modifier) & 0x8000) {
                std::printf("RESULT=BLOCKED held-modifier=%d\n", modifier);
                return false;
            }
        }
        if (GetKeyState(VK_CAPITAL) & 1) { std::puts("RESULT=BLOCKED caps-lock"); return false; }
        INPUT input[2]{};
        for (auto& item : input) {
            item.type = INPUT_KEYBOARD;
            item.ki.wVk = key;
            item.ki.wScan = static_cast<WORD>(MapVirtualKeyW(key, MAPVK_VK_TO_VSC));
        }
        input[1].ki.dwFlags = KEYEVENTF_KEYUP;
        const UINT sent = SendInput(2, input, sizeof(INPUT));
        std::printf("pid=%lu tick=%llu fixed-key=0x%02X SendInput=%u\n", GetCurrentProcessId(), GetTickCount64(), key, sent);
        return sent == 2;
    }
    bool expectedCommit() const {
        // Read only the initially empty edit control created by this test.
        if (!IsWindow(edit)) return false;
        const int length = GetWindowTextLengthW(edit);
        if (length < 0 || length > 4096) { std::puts("own-edit length-out-of-bound"); return false; }
        std::wstring text(static_cast<size_t>(length) + 1, L'\0');
        const int copied = GetWindowTextW(edit, text.data(), length + 1);
        text.resize(static_cast<size_t>((std::max)(0, copied)));
        const bool expected = text == L"\u4F60\u597D";
        unsigned ascii = 0, cjk = 0;
        for (wchar_t unit : text) {
            if (unit < 128) ++ascii;
            if (unit >= 0x3400 && unit <= 0x9fff) ++cjk;
        }
        std::printf("pid=%lu own-edit length=%zu ascii-units=%u cjk-units=%u expected-nihao=%d content=REDACTED\n",
            GetCurrentProcessId(), text.size(), ascii, cjk, expected);
        return expected;
    }
    ~OwnedWindow() { if (IsWindow(top)) DestroyWindow(top); if (richModule) FreeLibrary(richModule); }
};
struct Evidence {
    UINT begins = 0, updates = 0, ends = 0;
    UINT targetReads = 0, maxCandidates = 0;
    bool dataProven = false;
    bool nativeCreated = false, nativeVisible = false, nativePlausible = false;
};
class UiSink final : public ITfUIElementSink {
    LONG refs_ = 1;
    ComPtr<ITfUIElementMgr> manager_;
    BOOL show_;
    struct Slot { DWORD id = 0; bool used = false; } slots_[16];
    Evidence evidence_;
    bool measuring_ = false;
public:
    UiSink(ITfUIElementMgr* manager, BOOL show) : manager_(manager), show_(show) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (iid != __uuidof(IUnknown) && iid != __uuidof(ITfUIElementSink)) return E_NOINTERFACE;
        *out = static_cast<ITfUIElementSink*>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&refs_)); }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG refs = static_cast<ULONG>(InterlockedDecrement(&refs_));
        if (!refs) delete this;
        return refs;
    }
    void startMeasurement() { evidence_ = {}; measuring_ = true; }
    Evidence& evidence() { return evidence_; }
    void inspect(DWORD id, const char* stage) {
        ComPtr<ITfUIElement> element;
        HRESULT hr = manager_->GetUIElement(id, &element);
        std::printf("pid=%lu tick=%llu stage=%s id=%lu GetUIElement=0x%08lX\n", GetCurrentProcessId(), GetTickCount64(), stage, id, static_cast<unsigned long>(hr));
        if (hr != S_OK || !element) return;
        GUID guid{};
        const HRESULT guidHr = element->GetGUID(&guid);
        const bool target = guidHr == S_OK && guid == kCandidate;
        BOOL shown = FALSE;
        const HRESULT shownHr = element->IsShown(&shown);
        ComPtr<ITfCandidateListUIElement> candidate;
        hr = element.As(&candidate);
        std::printf("pid=%lu stage=%s id=%lu target-wowtype=%d guid-hr=0x%08lX candidate-QI=0x%08lX IsShown-hr=0x%08lX IsShown=%d\n",
            GetCurrentProcessId(), stage, id, target, static_cast<unsigned long>(guidHr),
            static_cast<unsigned long>(hr), static_cast<unsigned long>(shownHr), shown);
        if (!target || hr != S_OK || !candidate) return;
        UINT count = 0, selection = 0;
        DWORD flags = 0;
        const HRESULT countHr = candidate->GetCount(&count);
        const HRESULT selectionHr = candidate->GetSelection(&selection);
        const HRESULT flagsHr = candidate->GetUpdatedFlags(&flags);
        UINT attempted = 0, succeeded = 0, nonempty = 0;
        unsigned long long units = 0;
        HRESULT firstStringFailure = S_OK;
        if (countHr == S_OK) {
            for (UINT index = 0; index < (std::min)(count, 64u); ++index) {
                BSTR text = nullptr;
                const HRESULT stringHr = candidate->GetString(index, &text);
                ++attempted;
                if (stringHr == S_OK && text) {
                    ++succeeded;
                    const UINT length = SysStringLen(text);
                    units += length;
                    if (length) ++nonempty;
                } else if (firstStringFailure == S_OK) firstStringFailure = stringHr == S_OK ? E_POINTER : stringHr;
                SysFreeString(text); // Never log, retain, or display candidate contents.
            }
        }
        std::printf("pid=%lu stage=%s id=%lu GetCount=0x%08lX count=%u GetSelection=0x%08lX selected=%u flags-hr=0x%08lX flags=0x%lX GetString-attempted=%u succeeded=%u nonempty=%u utf16-units=%llu first-string-failure=0x%08lX content=REDACTED\n",
            GetCurrentProcessId(), stage, id, static_cast<unsigned long>(countHr), count,
            static_cast<unsigned long>(selectionHr), selection, static_cast<unsigned long>(flagsHr), flags,
            attempted, succeeded, nonempty, units, static_cast<unsigned long>(firstStringFailure));
        ComPtr<ITfCandidateListUIElementBehavior> behavior;
        hrLog(stage, "QI(CandidateListUIElementBehavior)", element.As(&behavior));
        ComPtr<ITfIntegratableCandidateListUIElement> integrated;
        const HRESULT integratedHr = element.As(&integrated);
        hrLog(stage, "QI(IntegratableCandidateListUIElement)", integratedHr);
        if (integratedHr == S_OK && integrated) {
            TfIntegratableCandidateListSelectionStyle style = STYLE_ACTIVE_SELECTION;
            BOOL numbers = FALSE;
            const HRESULT styleHr = integrated->GetSelectionStyle(&style);
            const HRESULT numbersHr = integrated->ShowCandidateNumbers(&numbers);
            std::printf("pid=%lu stage=%s id=%lu GetSelectionStyle=0x%08lX style=%d ShowCandidateNumbers=0x%08lX numbers=%d SetIntegrationStyle=NOT_CALLED\n",
                GetCurrentProcessId(), stage, id, static_cast<unsigned long>(styleHr), static_cast<int>(style), static_cast<unsigned long>(numbersHr), numbers);
        }
        if (measuring_) {
            ++evidence_.targetReads;
            if (countHr == S_OK) evidence_.maxCandidates = (std::max)(evidence_.maxCandidates, count);
            if (countHr == S_OK && count && succeeded && nonempty) evidence_.dataProven = true;
        }
    }
    void inspectActive(const char* stage) {
        for (const auto& slot : slots_) if (slot.used) inspect(slot.id, stage);
    }
    HRESULT STDMETHODCALLTYPE BeginUIElement(DWORD id, BOOL* show) override {
        if (!show) return E_POINTER;
        *show = show_; // Actual host negotiation, never a native window mutation.
        if (measuring_) ++evidence_.begins;
        bool stored = false;
        for (auto& slot : slots_) {
            if (!slot.used || slot.id == id) { slot.id = id; slot.used = true; stored = true; break; }
        }
        std::printf("pid=%lu tick=%llu callback=BeginUIElement id=%lu returned-show=%d tracked=%d\n", GetCurrentProcessId(), GetTickCount64(), id, *show, stored);
        inspect(id, "callback.begin");
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE UpdateUIElement(DWORD id) override {
        if (measuring_) ++evidence_.updates;
        std::printf("pid=%lu tick=%llu callback=UpdateUIElement id=%lu\n", GetCurrentProcessId(), GetTickCount64(), id);
        inspect(id, "callback.update");
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE EndUIElement(DWORD id) override {
        if (measuring_) ++evidence_.ends;
        std::printf("pid=%lu tick=%llu callback=EndUIElement id=%lu\n", GetCurrentProcessId(), GetTickCount64(), id);
        for (auto& slot : slots_) if (slot.used && slot.id == id) slot.used = false;
        return S_OK;
    }
};
struct Subscription {
    ComPtr<ITfSource> source;
    DWORD cookie = TF_INVALID_COOKIE;
    ~Subscription() { if (source && cookie != TF_INVALID_COOKIE) hrLog("cleanup", "UnadviseSink", source->UnadviseSink(cookie)); }
};
struct NativeScan { const char* stage; Evidence* evidence; UINT matches = 0; };
BOOL CALLBACK enumNative(HWND hwnd, LPARAM parameter) {
    auto& scan = *reinterpret_cast<NativeScan*>(parameter);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != GetCurrentProcessId()) return TRUE; // No other-process content/state inspection.
    wchar_t cls[128]{};
    if (!GetClassNameW(hwnd, cls, 128) || std::wcscmp(cls, kCandidateClass) != 0) return TRUE;
    ++scan.matches;
    HWND owner = GetWindow(hwnd, GW_OWNER);
    DWORD ownerPid = 0;
    if (owner) GetWindowThreadProcessId(owner, &ownerPid);
    RECT rect{};
    const BOOL rectOk = GetWindowRect(hwnd, &rect);
    const BOOL visible = IsWindowVisible(hwnd);
    const LONG_PTR exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    const bool layered = (exStyle & WS_EX_LAYERED) != 0;
    BYTE alpha = 255;
    COLORREF color = 0;
    DWORD alphaFlags = 0;
    SetLastError(ERROR_SUCCESS);
    const BOOL alphaOk = layered ? GetLayeredWindowAttributes(hwnd, &color, &alpha, &alphaFlags) : FALSE;
    const DWORD alphaError = layered && !alphaOk ? GetLastError() : 0;
    const bool alphaKnown = !layered || alphaOk;
    if (alphaOk && !(alphaFlags & LWA_ALPHA)) alpha = 255;
    DWORD cloaked = 0;
    const HRESULT cloakHr = DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
    const bool area = rectOk && rect.right > rect.left && rect.bottom > rect.top;
    const bool onScreen = area && MonitorFromRect(&rect, MONITOR_DEFAULTTONULL) != nullptr;
    const bool plausible = visible && onScreen && alphaKnown && alpha != 0 && cloakHr == S_OK && cloaked == 0;
    std::printf("pid=%lu tick=%llu stage=%s native-hwnd=%p hwnd-pid=%lu owner=%p owner-pid=%lu visible=%d rect-ok=%d rect=%ld,%ld,%ld,%ld on-monitor=%d exstyle=0x%llX layered=%d alpha-known=%d alpha=%u alpha-ok=%d alpha-flags=0x%lX alpha-error=%lu cloak-hr=0x%08lX cloaked=%lu plausible-window-state=%d pixels=NOT_OBSERVED GetWindowBand=NOT_OBSERVED_UNDOCUMENTED\n",
        GetCurrentProcessId(), GetTickCount64(), scan.stage, static_cast<void*>(hwnd), pid, static_cast<void*>(owner), ownerPid,
        visible, rectOk, rect.left, rect.top, rect.right, rect.bottom, onScreen,
        static_cast<unsigned long long>(exStyle), layered, alphaKnown, static_cast<unsigned>(alpha), alphaOk, alphaFlags,
        alphaError, static_cast<unsigned long>(cloakHr), cloaked, plausible);
    scan.evidence->nativeCreated = true;
    scan.evidence->nativeVisible = scan.evidence->nativeVisible || visible != FALSE;
    scan.evidence->nativePlausible = scan.evidence->nativePlausible || plausible;
    return TRUE;
}
void scanNative(const char* stage, Evidence& evidence) {
    NativeScan scan{stage, &evidence};
    const BOOL ok = EnumWindows(enumNative, reinterpret_cast<LPARAM>(&scan));
    std::printf("pid=%lu stage=%s EnumWindows=%d own-candidate-windows=%u\n", GetCurrentProcessId(), stage, ok, scan.matches);
}
struct Gate { bool known = false; LONG value = 0; };
Gate compartment(IUnknown* object, REFGUID guid, const char* stage, const char* name) {
    Gate result;
    ComPtr<ITfCompartmentMgr> manager;
    ComPtr<ITfCompartment> item;
    HRESULT hr = object ? object->QueryInterface(IID_PPV_ARGS(&manager)) : E_POINTER;
    if (SUCCEEDED(hr) && manager) hr = manager->GetCompartment(guid, &item);
    VARIANT value;
    VariantInit(&value);
    if (SUCCEEDED(hr) && item) hr = item->GetValue(&value);
    if (hr == S_OK && value.vt == VT_I4) { result.known = true; result.value = value.lVal; }
    std::printf("pid=%lu stage=%s compartment=%s hr=0x%08lX vt=%u known=%d value=%ld\n", GetCurrentProcessId(), stage, name, static_cast<unsigned long>(hr), value.vt, result.known, result.value);
    VariantClear(&value);
    return result;
}
bool profileState(Tsf& tsf, const char* stage) {
    TF_INPUTPROCESSORPROFILE profile{};
    const HRESULT hr = tsf.profiles->GetActiveProfile(GUID_TFCAT_TIP_KEYBOARD, &profile);
    const bool wowtype = hr == S_OK && profile.dwProfileType == TF_PROFILETYPE_INPUTPROCESSOR && profile.clsid == kClsid && profile.guidProfile == kProfile;
    std::printf("pid=%lu stage=%s GetActiveProfile=0x%08lX wowtype-profile=%d profile-type=%lu lang=%04X\n", GetCurrentProcessId(), stage, static_cast<unsigned long>(hr), wowtype, profile.dwProfileType, profile.langid);
    return wowtype;
}
ComPtr<ITfContext> snapshot(Tsf& tsf, const char* stage, Gate& gate) {
    profileState(tsf, stage);
    ComPtr<ITfKeystrokeMgr> keys;
    HRESULT hr = tsf.thread.As(&keys);
    if (SUCCEEDED(hr) && keys) {
        CLSID foreground{};
        hr = keys->GetForeground(&foreground);
        std::printf("pid=%lu stage=%s KeystrokeMgr.GetForeground=0x%08lX wowtype=%d\n", GetCurrentProcessId(), stage, static_cast<unsigned long>(hr), hr == S_OK && foreground == kClsid);
    } else hrLog(stage, "QI(KeystrokeMgr)", hr);
    gate = compartment(tsf.thread.Get(), GUID_COMPARTMENT_KEYBOARD_OPENCLOSE, stage, "thread.openclose");
    ComPtr<ITfDocumentMgr> document;
    hr = tsf.thread->GetFocus(&document);
    hrLog(stage, "ThreadMgr.GetFocus", hr);
    ComPtr<ITfContext> context;
    if (document) hrLog(stage, "DocumentMgr.GetTop", document->GetTop(&context));
    std::printf("pid=%lu stage=%s real-document=%p real-context=%p loaded-wowtype-module=%p\n", GetCurrentProcessId(), stage, static_cast<void*>(document.Get()), static_cast<void*>(context.Get()), static_cast<void*>(GetModuleHandleW(L"wowtype.dll")));
    compartment(context.Get(), GUID_COMPARTMENT_KEYBOARD_DISABLED, stage, "context.disabled");
    compartment(context.Get(), GUID_COMPARTMENT_EMPTYCONTEXT, stage, "context.empty");
    return context;
}
struct GeometryResult { bool called = false; };
class GeometrySession final : public ITfEditSession {
    LONG refs_ = 1;
    ComPtr<ITfContext> context_;
    std::shared_ptr<GeometryResult> result_;
    static void extent(TfEditCookie cookie, ITfContextView* view, ITfRange* range, const char* kind) {
        RECT rect{};
        BOOL clipped = FALSE;
        const HRESULT hr = view->GetTextExt(cookie, range, &rect, &clipped);
        std::printf("pid=%lu geometry=%s GetTextExt=0x%08lX rect=%ld,%ld,%ld,%ld clipped=%d text=NOT_READ\n", GetCurrentProcessId(), kind, static_cast<unsigned long>(hr), rect.left, rect.top, rect.right, rect.bottom, clipped);
    }
public:
    GeometrySession(ITfContext* context, std::shared_ptr<GeometryResult> result) : context_(context), result_(std::move(result)) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (iid != __uuidof(IUnknown) && iid != __uuidof(ITfEditSession)) return E_NOINTERFACE;
        *out = static_cast<ITfEditSession*>(this); AddRef(); return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&refs_)); }
    ULONG STDMETHODCALLTYPE Release() override { const ULONG refs = static_cast<ULONG>(InterlockedDecrement(&refs_)); if (!refs) delete this; return refs; }
    HRESULT STDMETHODCALLTYPE DoEditSession(TfEditCookie cookie) override {
        result_->called = true;
        ComPtr<ITfContextView> view;
        HRESULT hr = context_->GetActiveView(&view);
        hrLog("geometry-after-first-input", "GetActiveView", hr);
        if (FAILED(hr) || !view) return hr;
        TF_SELECTION selection{};
        ULONG fetched = 0;
        hr = context_->GetSelection(cookie, TF_DEFAULT_SELECTION, 1, &selection, &fetched);
        hrLog("geometry-after-first-input", "GetSelection", hr);
        ComPtr<ITfRange> range;
        range.Attach(selection.range);
        if (hr == S_OK && fetched == 1 && range) extent(cookie, view.Get(), range.Get(), "selection");
        ComPtr<ITfContextComposition> compositions;
        hr = context_.As(&compositions);
        hrLog("geometry-after-first-input", "QI(ContextComposition)", hr);
        ComPtr<IEnumITfCompositionView> enumerator;
        if (SUCCEEDED(hr) && compositions) hr = compositions->EnumCompositions(&enumerator);
        hrLog("geometry-after-first-input", "EnumCompositions", hr);
        if (SUCCEEDED(hr) && enumerator) {
            for (UINT index = 0; index < 4; ++index) {
                ComPtr<ITfCompositionView> composition;
                fetched = 0;
                hr = enumerator->Next(1, &composition, &fetched);
                if (hr != S_OK || fetched != 1 || !composition) break;
                range.Reset();
                hr = composition->GetRange(&range);
                hrLog("geometry-after-first-input", "Composition.GetRange", hr);
                if (hr == S_OK && range) extent(cookie, view.Get(), range.Get(), "composition");
            }
        }
        return S_OK;
    }
};
void geometry(Tsf& tsf, ITfContext* context) {
    if (!context) { std::puts("geometry=NO_OS_TSF_CONTEXT"); return; }
    auto result = std::make_shared<GeometryResult>();
    ComPtr<ITfEditSession> session;
    session.Attach(new GeometrySession(context, result));
    HRESULT inner = E_PENDING;
    const HRESULT outer = context->RequestEditSession(tsf.client, session.Get(), TF_ES_SYNC | TF_ES_READ, &inner);
    std::printf("pid=%lu geometry=RequestEditSession outer=0x%08lX inner=0x%08lX callback=%d no-async-retry=1\n", GetCurrentProcessId(), static_cast<unsigned long>(outer), static_cast<unsigned long>(inner), result->called);
}
struct ProfileRestore {
    ComPtr<ITfInputProcessorProfileMgr> manager;
    TF_INPUTPROCESSORPROFILE original{};
    bool restore = false;
    ~ProfileRestore() {
        if (restore) hrLog("cleanup-only-no-retest", "RestoreOriginalProcessProfile", manager->ActivateProfile(original.dwProfileType,
            original.langid, original.clsid, original.guidProfile, original.hkl,
            TF_IPPMF_FORPROCESS | TF_IPPMF_DONTCARECURRENTINPUTLANGUAGE));
    }
};
int run(const Options& options) {
    Tsf tsf;
    if (!tsf.initialize(options.threadFlags)) return 21;
    ComPtr<UiSink> sink;
    sink.Attach(new UiSink(tsf.ui.Get(), options.show));
    Subscription subscription;
    subscription.source = tsf.source;
    HRESULT hr = tsf.source->AdviseSink(__uuidof(ITfUIElementSink), static_cast<ITfUIElementSink*>(sink.Get()), &subscription.cookie);
    hrLog("setup", "AdviseSink(UIElementSink)", hr);
    if (FAILED(hr)) return 21;
    OwnedWindow window;
    if (!window.create(options.rich)) return 21;
    if (!window.focus()) { std::puts("RESULT=BLOCKED initial-foreground"); return 20; }
    ProfileRestore restore;
    restore.manager = tsf.profiles;
    if (options.activateOnce) {
        const bool originalKnown = tsf.profiles->GetActiveProfile(GUID_TFCAT_TIP_KEYBOARD, &restore.original) == S_OK;
        if (!window.safe("before-one-shot-activation")) return 20;
        hr = tsf.profiles->ActivateProfile(TF_PROFILETYPE_INPUTPROCESSOR, kLanguage, kClsid, kProfile, nullptr,
            TF_IPPMF_FORPROCESS | TF_IPPMF_DONTCARECURRENTINPUTLANGUAGE);
        hrLog("one-shot-before-first-key", "ActivateProfile(WowType,FORPROCESS)", hr);
        restore.restore = originalKnown && SUCCEEDED(hr);
        pump(500);
        if (FAILED(hr)) { std::puts("RESULT=ONE_SHOT_ACTIVATION_FAILED UI_CONCLUSION=INCONCLUSIVE"); return 22; }
    }
    if (!profileState(tsf, "before-first-key")) { std::puts("RESULT=UPSTREAM_PROFILE_NOT_SELECTED UI_CONCLUSION=INCONCLUSIVE"); return 12; }
    Gate before;
    snapshot(tsf, "before-first-key-no-edit-lock", before);
    if (!window.safe("measurement-start")) { std::puts("RESULT=BLOCKED measurement-start"); return 20; }
    sink->startMeasurement();
    const WORD keys[] = {'N', 'I', 'H', 'A', 'O'};
    for (UINT index = 0; index < 5; ++index) {
        if (!window.key(keys[index])) { std::puts("RESULT=BLOCKED fixed-input"); return 20; }
        pump(200);
        const char* stage = index == 0 ? "after-FIRST-key" : "after-reading-key";
        sink->inspectActive(stage);
        scanNative(stage, sink->evidence());
    }
    pump(1000);
    sink->inspectActive("settled-before-geometry");
    scanNative("settled-before-geometry", sink->evidence());
    if (options.holdMs) pump(options.holdMs);
    sink->inspectActive("held-before-geometry");
    scanNative("held-before-geometry", sink->evidence());
    // Freeze the primary UI evidence: diagnostic read locks and commit callbacks
    // must not make an earlier missing candidate observation appear successful.
    const Evidence firstRound = sink->evidence();
    std::puts("UI_EVIDENCE_FROZEN=before-geometry-and-numeric-commit");
    Gate afterReading;
    const auto context = snapshot(tsf, "after-first-reading", afterReading);
    geometry(tsf, context.Get());
    if (!window.key('1')) { std::puts("RESULT=BLOCKED numeric-commit"); return 20; }
    pump(1000);
    if (!window.safe("after-numeric-commit")) { std::puts("RESULT=BLOCKED lost-foreground"); return 20; }
    const bool expected = window.expectedCommit();
    Gate afterCommit;
    snapshot(tsf, "after-numeric-commit", afterCommit);
    scanNative("after-numeric-commit", sink->evidence());
    const Evidence& lifecycle = sink->evidence();
    const Evidence& evidence = firstRound;
    std::printf("SUMMARY control=%s show=%s lifecycle-begins=%u lifecycle-updates=%u lifecycle-ends=%u first-round-target-reads=%u first-round-max-candidates=%u first-round-candidate-data-proven=%d first-round-native-created=%d first-round-native-visible=%d first-round-native-plausible-window-state=%d keyboard-expected-nihao=%d ui-evidence-frozen=before-geometry-commit pixels=NOT_OBSERVED SearchHost=NOT_TESTED\n",
        options.rich ? "rich" : "edit", options.show ? "TRUE-native" : "FALSE-host",
        lifecycle.begins, lifecycle.updates, lifecycle.ends, evidence.targetReads, evidence.maxCandidates,
        evidence.dataProven, evidence.nativeCreated, evidence.nativeVisible, evidence.nativePlausible, expected);
    if (!expected) {
        const bool closed = (before.known && before.value == 0) || (afterReading.known && afterReading.value == 0);
        std::printf("RESULT=UPSTREAM_KEYBOARD_OR_COMMIT gate-closed-observed=%d gate-causality=NOT_PROVEN UI_CONCLUSION=INCONCLUSIVE repair-upstream-and-rerun-same-probe no-recovery-retry\n", closed);
        return 10;
    }
    const bool observed = options.show ? evidence.nativePlausible : evidence.dataProven;
    std::printf("RESULT=%s evidence-only=1 pixels=NOT_OBSERVED SearchHost=NOT_TESTED\n",
        observed ? (options.show ? "NATIVE_WINDOW_STATE_OBSERVED" : "HOST_CANDIDATE_DATA_OBSERVED") : "REQUESTED_UI_EVIDENCE_NOT_OBSERVED");
    return observed ? 0 : 11;
}
bool parse(int argc, wchar_t** argv, Options& options) {
    for (int index = 1; index < argc; ++index) {
        const std::wstring arg = argv[index];
        if (arg == L"--activate-once") options.activateOnce = true;
        else if ((arg == L"--control" || arg == L"--show" || arg == L"--thread-flags" || arg == L"--hold-ms") && index + 1 < argc) {
            const std::wstring value = argv[++index];
            if (arg == L"--control") { if (value != L"edit" && value != L"rich") return false; options.rich = value == L"rich"; }
            else if (arg == L"--show") { if (value != L"native" && value != L"host") return false; options.show = value == L"native" ? TRUE : FALSE; }
            else if (arg == L"--thread-flags") { if (value != L"normal" && value != L"ui-only") return false; options.threadFlags = value == L"normal" ? 0 : TF_TMAE_UIELEMENTENABLEDONLY; }
            else {
                if (value.empty() || value.find_first_not_of(L"0123456789") != std::wstring::npos || value.size() > 5) return false;
                const unsigned long hold = std::wcstoul(value.c_str(), nullptr, 10);
                if (hold > 15000) return false;
                options.holdMs = static_cast<DWORD>(hold);
            }
        } else return false;
    }
    return true;
}
} // namespace
int wmain(int argc, wchar_t** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    Options options;
    if (!parse(argc, argv, options)) {
        std::fprintf(stderr, "usage: tsf_search_ui_probe.exe [--control edit|rich] [--show native|host] [--activate-once] [--thread-flags normal|ui-only] [--hold-ms 0..15000]\n");
        return 2;
    }
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    Apartment apartment;
    if (FAILED(apartment.hr)) return 21;
    std::printf("pid=%lu PROBE_VERSION=2 real-OS-TSF own-window-only control=%s show=%s activate-once=%d thread-flags=0x%lX no-warmup no-recovery-switch pixels=NOT_OBSERVED SearchHost=NOT_TESTED\n",
        GetCurrentProcessId(), options.rich ? "rich" : "edit", options.show ? "native" : "host", options.activateOnce, options.threadFlags);
    return run(options);
}
