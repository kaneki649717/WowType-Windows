// Diagnostic-only native TSF probe. Run on a disposable Windows desktop with
// the exact product DLL installed. This does NOT repair, register, or shim it.
// cl /nologo /std:c++17 /EHsc /MT /utf-8 /W4 windows/tests/tsf_cold_start_probe.cpp /Fe:tsf_cold_start_probe.exe /link ole32.lib oleaut32.lib uuid.lib user32.lib imm32.lib
// tsf_cold_start_probe.exe                 parent + two fresh child processes
// tsf_cold_start_probe.exe --api-probe     read-only EDIT/RichEdit API diagnostics
// tsf_cold_start_probe.exe --child edit   no profile activation before cold input
// Exit: 0 cold+control passed, 10 cold failed/control passed, 11 both failed,
// 12 PROFILE_NOT_INHERITED, 13 control failed, 20 foreground/input BLOCKED,
// 21 setup/API unavailable, 22 parent activation failed, 23 child timeout.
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
#include <inputscope.h>
#include <richedit.h>
#include <wrl/client.h>
#include <algorithm>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;
namespace {
const CLSID kClsid{0xa895b83f, 0x8f60, 0x4990, {0xa4, 0x8f, 0x17, 0x82, 0x1e, 0x3b, 0xc1, 0x4a}};
const GUID kProfile{0x8106db80, 0x2dc6, 0x4558, {0xb3, 0x68, 0x86, 0xd2, 0x6f, 0x78, 0xec, 0x68}};
const GUID kInputScope{0x1713dd5a, 0x68e7, 0x4a5b, {0x9a, 0xf6, 0x59, 0x2a, 0x59, 0x5c, 0x77, 0x8d}};
constexpr LANGID kLanguage = MAKELANGID(LANG_CHINESE, SUBLANG_CHINESE_SIMPLIFIED);
constexpr wchar_t kWindowClass[] = L"WowTypeColdStartProbeOwnedWindow";

std::string utf8(const std::wstring &value) {
    if (value.empty()) return {};
    const int count = static_cast<int>(value.size());
    const int bytes = WideCharToMultiByte(CP_UTF8, 0, value.data(), count, nullptr, 0, nullptr, nullptr);
    std::string result(static_cast<size_t>(bytes), '\0');
    WideCharToMultiByte(CP_UTF8, 0, value.data(), count, result.data(), bytes, nullptr, nullptr);
    return result;
}
std::string guidText(REFGUID value) {
    wchar_t buffer[40]{};
    StringFromGUID2(value, buffer, 40);
    return utf8(buffer);
}
void hrLog(const std::string &stage, const char *operation, HRESULT hr) {
    std::printf("pid=%lu tick=%llu stage=%s api=%s hr=0x%08lX\n", GetCurrentProcessId(),
                GetTickCount64(), stage.c_str(), operation, static_cast<unsigned long>(hr));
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
        if (now >= deadline) break;
        MsgWaitForMultipleObjects(0, nullptr, FALSE,
            static_cast<DWORD>((std::min)(deadline - now, static_cast<ULONGLONG>(25))), QS_ALLINPUT);
    }
}

struct Apartment {
    HRESULT result = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    ~Apartment() { if (SUCCEEDED(result)) CoUninitialize(); }
};
struct Tsf {
    ComPtr<ITfThreadMgr> thread;
    ComPtr<ITfInputProcessorProfileMgr> profiles;
    TfClientId client = TF_CLIENTID_NULL;
    bool active = false;
    bool initialize() {
        HRESULT hr = CoCreateInstance(CLSID_TF_ThreadMgr, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&thread));
        hrLog("setup", "CoCreateInstance(ThreadMgr)", hr);
        if (FAILED(hr) || !thread) return false;
        hr = thread->Activate(&client); // OS TSF initialization, never TIP/profile activation.
        hrLog("setup", "ThreadMgr.Activate", hr);
        if (FAILED(hr)) return false;
        active = true;
        std::printf("pid=%lu application-client=%lu\n", GetCurrentProcessId(), client);
        hr = CoCreateInstance(CLSID_TF_InputProcessorProfiles, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&profiles));
        hrLog("setup", "CoCreateInstance(ProfileMgr)", hr);
        return SUCCEEDED(hr) && profiles;
    }
    ~Tsf() { if (active && thread) thread->Deactivate(); }
};

LRESULT CALLBACK windowProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_CLOSE) { DestroyWindow(window); return 0; }
    return DefWindowProcW(window, message, wParam, lParam);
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
        top = CreateWindowExW(0, kWindowClass, rich ? L"WowType cold probe: RichEdit" : L"WowType cold probe: EDIT",
            WS_OVERLAPPEDWINDOW, 120, 120, 680, 260, nullptr, nullptr, cls.hInstance, nullptr);
        if (!top) return false;
        if (rich) {
            richModule = LoadLibraryW(L"msftedit.dll");
            if (!richModule) return false;
        }
        edit = CreateWindowExW(WS_EX_CLIENTEDGE, rich ? MSFTEDIT_CLASS : L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_AUTOVSCROLL | WS_TABSTOP,
            20, 20, 620, 160, top, nullptr, cls.hInstance, nullptr);
        if (!edit) return false;
        if (rich) SendMessageW(edit, EM_SETEDITSTYLE, SES_USECTF, SES_USECTF);
        ShowWindow(top, SW_SHOW);
        UpdateWindow(top);
        return true;
    }
    bool isSafeForeground(const char *stage) const {
        DWORD topPid = 0, editPid = 0;
        const DWORD topThread = GetWindowThreadProcessId(top, &topPid);
        const DWORD editThread = GetWindowThreadProcessId(edit, &editPid);
        GUITHREADINFO info{};
        info.cbSize = sizeof(info);
        const bool infoOk = GetGUIThreadInfo(GetCurrentThreadId(), &info) != FALSE;
        const bool safe = IsWindow(top) && IsWindow(edit) && topPid == GetCurrentProcessId() &&
            editPid == GetCurrentProcessId() && topThread == GetCurrentThreadId() && editThread == topThread &&
            GetForegroundWindow() == top && infoOk && info.hwndFocus == edit &&
            GetAncestor(edit, GA_ROOT) == top && IsWindowVisible(edit) && IsWindowEnabled(edit);
        std::printf("pid=%lu stage=%s own-foreground=%d top=%p edit=%p foreground=%p focus=%p\n",
            GetCurrentProcessId(), stage, safe, static_cast<void *>(top), static_cast<void *>(edit),
            static_cast<void *>(GetForegroundWindow()), static_cast<void *>(info.hwndFocus));
        return safe;
    }
    bool focus(const char *stage) {
        // A normal request only. No AttachThreadInput, synthetic Alt, foreground
        // timeout changes, or other attempts to defeat foreground restrictions.
        const BOOL requested = SetForegroundWindow(top);
        SetFocus(edit); // Both HWNDs belong to this thread.
        pump(300);
        std::printf("pid=%lu stage=%s SetForegroundWindow=%d\n", GetCurrentProcessId(), stage, requested);
        return isSafeForeground(stage);
    }
    bool typeFixed(const char *stage) {
        const WORD keys[] = {'N', 'I', 'H', 'A', 'O', VK_SPACE};
        for (WORD key : keys) {
            if (!isSafeForeground(stage)) return false;
            for (int modifier : {VK_SHIFT, VK_CONTROL, VK_MENU, VK_LWIN, VK_RWIN}) {
                if (GetAsyncKeyState(modifier) & 0x8000) {
                    std::printf("pid=%lu RESULT=BLOCKED modifier=%d\n", GetCurrentProcessId(), modifier);
                    return false;
                }
            }
            if (GetKeyState(VK_CAPITAL) & 1) {
                std::printf("pid=%lu RESULT=BLOCKED caps-lock-is-on\n", GetCurrentProcessId());
                return false;
            }
            INPUT inputs[2]{};
            for (auto &input : inputs) {
                input.type = INPUT_KEYBOARD;
                input.ki.wVk = key;
                input.ki.wScan = static_cast<WORD>(MapVirtualKeyW(key, MAPVK_VK_TO_VSC));
            }
            inputs[1].ki.dwFlags = KEYEVENTF_KEYUP;
            const UINT sent = SendInput(2, inputs, sizeof(INPUT)); // One atomic press/release, own HWND checked above.
            std::printf("pid=%lu stage=%s fixed-key=0x%02X SendInput=%u\n", GetCurrentProcessId(), stage, key, sent);
            if (sent != 2) return false;
            pump(100);
        }
        pump(1000);
        return isSafeForeground(stage);
    }
    std::wstring text() const {
        const int length = GetWindowTextLengthW(edit);
        std::wstring value(static_cast<size_t>(length) + 1, L'\0');
        GetWindowTextW(edit, value.data(), length + 1);
        value.resize(static_cast<size_t>(length));
        return value;
    }
    bool reportText(const char *stage) const {
        const auto value = text();
        const bool expected = value == L"\u4F60\u597D";
        // This is only text from the test-owned, initially empty edit control.
        std::printf("pid=%lu stage=%s expected-nihao=%d length=%zu utf16=", GetCurrentProcessId(), stage, expected, value.size());
        for (wchar_t unit : value) std::printf("%04X ", static_cast<unsigned>(unit));
        std::printf("\n");
        return expected;
    }
    ~OwnedWindow() { if (IsWindow(top)) DestroyWindow(top); if (richModule) FreeLibrary(richModule); }
};

bool profileState(Tsf &tsf, const std::string &stage) {
    TF_INPUTPROCESSORPROFILE profile{};
    const HRESULT hr = tsf.profiles->GetActiveProfile(GUID_TFCAT_TIP_KEYBOARD, &profile);
    hrLog(stage, "GetActiveProfile", hr);
    const bool active = hr == S_OK && profile.dwProfileType == TF_PROFILETYPE_INPUTPROCESSOR &&
        profile.clsid == kClsid && profile.guidProfile == kProfile;
    std::printf("pid=%lu stage=%s wowtype-profile=%d type=%lu lang=%04X clsid=%s profile=%s hkl=%p flags=0x%lX\n",
        GetCurrentProcessId(), stage.c_str(), active, profile.dwProfileType, profile.langid,
        guidText(profile.clsid).c_str(), guidText(profile.guidProfile).c_str(),
        reinterpret_cast<void *>(GetKeyboardLayout(0)), profile.dwFlags);
    return active;
}
void compartmentState(IUnknown *object, REFGUID guid, const std::string &stage, const char *name) {
    if (!object) return;
    ComPtr<ITfCompartmentMgr> manager;
    HRESULT hr = object->QueryInterface(IID_PPV_ARGS(&manager));
    hrLog(stage, (std::string(name) + ".QI(CompartmentMgr)").c_str(), hr);
    if (FAILED(hr) || !manager) return;
    ComPtr<ITfCompartment> compartment;
    hr = manager->GetCompartment(guid, &compartment);
    hrLog(stage, (std::string(name) + ".GetCompartment").c_str(), hr);
    if (FAILED(hr) || !compartment) return;
    VARIANT value;
    VariantInit(&value);
    hr = compartment->GetValue(&value);
    std::printf("pid=%lu stage=%s api=%s.GetValue hr=0x%08lX vt=%u i4=%ld\n",
        GetCurrentProcessId(), stage.c_str(), name, static_cast<unsigned long>(hr), value.vt,
        value.vt == VT_I4 ? value.lVal : 0L);
    VariantClear(&value);
}
ComPtr<ITfContext> snapshot(Tsf &tsf, const std::string &stage) {
    profileState(tsf, stage);
    ComPtr<ITfKeystrokeMgr> keys;
    HRESULT hr = tsf.thread.As(&keys);
    hrLog(stage, "QI(KeystrokeMgr)", hr);
    if (keys) {
        CLSID foreground{};
        hr = keys->GetForeground(&foreground);
        std::printf("pid=%lu stage=%s api=GetForeground hr=0x%08lX clsid=%s wowtype=%d\n",
            GetCurrentProcessId(), stage.c_str(), static_cast<unsigned long>(hr), guidText(foreground).c_str(),
            hr == S_OK && foreground == kClsid);
    }
    BOOL focused = FALSE;
    hr = tsf.thread->IsThreadFocus(&focused);
    std::printf("pid=%lu stage=%s api=IsThreadFocus hr=0x%08lX value=%d\n", GetCurrentProcessId(),
        stage.c_str(), static_cast<unsigned long>(hr), focused);
    compartmentState(tsf.thread.Get(), GUID_COMPARTMENT_KEYBOARD_OPENCLOSE, stage, "thread.openclose");
    ComPtr<ITfDocumentMgr> document;
    hr = tsf.thread->GetFocus(&document);
    hrLog(stage, "ThreadMgr.GetFocus", hr);
    ComPtr<ITfContext> context;
    if (document) {
        hr = document->GetTop(&context);
        hrLog(stage, "DocumentMgr.GetTop", hr);
    }
    std::printf("pid=%lu stage=%s document=%p context=%p\n", GetCurrentProcessId(), stage.c_str(),
        static_cast<void *>(document.Get()), static_cast<void *>(context.Get()));
    compartmentState(context.Get(), GUID_COMPARTMENT_KEYBOARD_DISABLED, stage, "context.disabled");
    compartmentState(context.Get(), GUID_COMPARTMENT_EMPTYCONTEXT, stage, "context.empty");
    const HMODULE dll = GetModuleHandleW(L"wowtype.dll");
    wchar_t dllPath[32768]{};
    if (dll) GetModuleFileNameW(dll, dllPath, 32768);
    std::printf("pid=%lu stage=%s loaded-wowtype=%p module=%s\n", GetCurrentProcessId(), stage.c_str(),
        static_cast<void *>(dll), utf8(dllPath).c_str());
    return context;
}

struct ProbeResult { bool called = false; HRESULT inner = E_PENDING; };
class ScopeSession final : public ITfEditSession {
    LONG refs_ = 1;
    ComPtr<ITfContext> context_;
    std::string stage_;
    std::shared_ptr<ProbeResult> result_;
    void property(TfEditCookie cookie, ITfRange *range, bool application) {
        const char *kind = application ? "GetAppProperty" : "GetProperty";
        ComPtr<ITfReadOnlyProperty> read;
        HRESULT hr = E_FAIL;
        if (application) hr = context_->GetAppProperty(kInputScope, &read);
        else {
            ComPtr<ITfProperty> write;
            hr = context_->GetProperty(kInputScope, &write);
            if (write) read = write;
        }
        hrLog(stage_, kind, hr);
        if (FAILED(hr) || !read) return;
        VARIANT value;
        VariantInit(&value);
        hr = read->GetValue(cookie, range, &value);
        std::printf("pid=%lu stage=%s api=%s.GetValue hr=0x%08lX vt=%u\n", GetCurrentProcessId(),
            stage_.c_str(), kind, static_cast<unsigned long>(hr), value.vt);
        if (value.vt == VT_UNKNOWN && value.punkVal) {
            ComPtr<ITfInputScope> scope;
            const HRESULT query = value.punkVal->QueryInterface(IID_PPV_ARGS(&scope));
            hrLog(stage_, (std::string(kind) + ".QI(InputScope)").c_str(), query);
            if (scope) {
                InputScope *values = nullptr;
                UINT count = 0;
                const HRESULT scopes = scope->GetInputScopes(&values, &count);
                std::printf("pid=%lu stage=%s api=%s.GetInputScopes hr=0x%08lX count=%u scopes=",
                    GetCurrentProcessId(), stage_.c_str(), kind, static_cast<unsigned long>(scopes), count);
                if (values) for (UINT i = 0; i < count && i < 64; ++i) std::printf("%d ", static_cast<int>(values[i]));
                std::printf("\n");
                CoTaskMemFree(values);
            }
        }
        VariantClear(&value);
    }
    void adjacent(TfEditCookie cookie, ITfRange *range, bool before) {
        const std::string prefix = before ? "before." : "after.";
        ComPtr<ITfRange> copy;
        HRESULT hr = range->Clone(&copy);
        hrLog(stage_, (prefix + "Clone").c_str(), hr);
        if (FAILED(hr) || !copy) return;
        hr = copy->Collapse(cookie, before ? TF_ANCHOR_START : TF_ANCHOR_END);
        hrLog(stage_, (prefix + "Collapse").c_str(), hr);
        if (FAILED(hr)) return;
        LONG moved = 0;
        hr = before ? copy->ShiftStart(cookie, -2, &moved, nullptr) : copy->ShiftEnd(cookie, 2, &moved, nullptr);
        std::printf("pid=%lu stage=%s api=%sShift hr=0x%08lX moved=%ld\n", GetCurrentProcessId(),
            stage_.c_str(), prefix.c_str(), static_cast<unsigned long>(hr), moved);
        if (FAILED(hr)) return;
        wchar_t text[2]{};
        ULONG count = 0;
        hr = copy->GetText(cookie, 0, text, 2, &count);
        std::printf("pid=%lu stage=%s api=%sGetText hr=0x%08lX count=%lu\n", GetCurrentProcessId(),
            stage_.c_str(), prefix.c_str(), static_cast<unsigned long>(hr), count);
    }
public:
    ScopeSession(ITfContext *context, std::string stage, std::shared_ptr<ProbeResult> result)
        : context_(context), stage_(std::move(stage)), result_(std::move(result)) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void **out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (iid != __uuidof(IUnknown) && iid != __uuidof(ITfEditSession)) return E_NOINTERFACE;
        *out = static_cast<ITfEditSession *>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&refs_)); }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG result = static_cast<ULONG>(InterlockedDecrement(&refs_));
        if (!result) delete this;
        return result;
    }
    HRESULT STDMETHODCALLTYPE DoEditSession(TfEditCookie cookie) override {
        result_->called = true;
        TF_SELECTION selection{};
        ULONG fetched = 0;
        HRESULT hr = context_->GetSelection(cookie, TF_DEFAULT_SELECTION, 1, &selection, &fetched);
        std::printf("pid=%lu stage=%s api=GetSelection hr=0x%08lX fetched=%lu range=%p\n", GetCurrentProcessId(),
            stage_.c_str(), static_cast<unsigned long>(hr), fetched, static_cast<void *>(selection.range));
        ComPtr<ITfRange> range;
        range.Attach(selection.range);
        if (FAILED(hr) || !range || fetched != 1) { result_->inner = FAILED(hr) ? hr : E_FAIL; return result_->inner; }
        BOOL empty = FALSE;
        hr = range->IsEmpty(cookie, &empty);
        std::printf("pid=%lu stage=%s api=Range.IsEmpty hr=0x%08lX empty=%d\n", GetCurrentProcessId(),
            stage_.c_str(), static_cast<unsigned long>(hr), empty);
        // Diagnose all independent operations even when adjacent text fails.
        // Unlike production, this probe must not hide the later scope result.
        adjacent(cookie, range.Get(), true);
        adjacent(cookie, range.Get(), false);
        property(cookie, range.Get(), false);
        property(cookie, range.Get(), true);
        result_->inner = S_OK;
        return S_OK;
    }
};
bool scopeProbe(Tsf &tsf, const std::string &stage) {
    auto context = snapshot(tsf, stage);
    if (!context) {
        std::printf("pid=%lu stage=%s RESULT=NO_OS_TSF_CONTEXT\n", GetCurrentProcessId(), stage.c_str());
        return false;
    }
    auto result = std::make_shared<ProbeResult>();
    ComPtr<ITfEditSession> session;
    session.Attach(new ScopeSession(context.Get(), stage, result));
    HRESULT inner = E_PENDING;
    const HRESULT outer = context->RequestEditSession(tsf.client, session.Get(), TF_ES_SYNC | TF_ES_READ, &inner);
    std::printf("pid=%lu stage=%s api=RequestEditSession outer=0x%08lX inner=0x%08lX callback=%d callback-result=0x%08lX\n",
        GetCurrentProcessId(), stage.c_str(), static_cast<unsigned long>(outer), static_cast<unsigned long>(inner),
        result->called, static_cast<unsigned long>(result->inner));
    return SUCCEEDED(outer) && SUCCEEDED(inner) && result->called && SUCCEEDED(result->inner);
}

HRESULT activateWowType(Tsf &tsf, DWORD flags, const char *stage) {
    const HRESULT hr = tsf.profiles->ActivateProfile(TF_PROFILETYPE_INPUTPROCESSOR, kLanguage, kClsid, kProfile, nullptr, flags);
    hrLog(stage, "ActivateProfile(WowType)", hr);
    return hr;
}
int child(bool rich) {
    std::printf("pid=%lu MODE=cold-child control=%s NO-child-ActivateProfile-before-cold NO-warmup-keys\n",
                GetCurrentProcessId(), rich ? "RichEdit" : "EDIT");
    Tsf tsf;
    if (!tsf.initialize()) return 21; // Before creating any HWND.
    OwnedWindow window;
    if (!window.create(rich)) return 21;
    if (!window.focus("cold.focus")) { std::puts("RESULT=BLOCKED foreground-denied"); return 20; }
    const bool inherited = profileState(tsf, "cold.before");
    snapshot(tsf, "cold.before"); // No edit-lock/scope preflight that could warm the read path.
    if (!window.typeFixed("cold.input")) { std::puts("RESULT=BLOCKED cold-input-guard"); return 20; }
    const bool cold = window.reportText("cold.after");
    scopeProbe(tsf, "cold.after-api"); // Only AFTER first measured input.
    std::printf("pid=%lu COLD_RESULT=%s\n", GetCurrentProcessId(),
                !inherited ? "PROFILE_NOT_INHERITED" : cold ? "PASS" : "FAIL");

    // Explicit, separately labelled reproduction of the user's recovery action.
    // It never overwrites the cold result and never retries until green.
    if (!window.isSafeForeground("control.before-switch")) return 20;
    const HRESULT off = tsf.profiles->DeactivateProfile(TF_PROFILETYPE_INPUTPROCESSOR, kLanguage,
        kClsid, kProfile, nullptr, TF_IPPMF_FORPROCESS);
    hrLog("control.off", "DeactivateProfile(WowType)", off);
    pump(500);
    snapshot(tsf, "control.off");
    ComPtr<ITfInputProcessorProfiles> legacy;
    if (SUCCEEDED(tsf.profiles.As(&legacy))) hrLog("control.on", "ChangeCurrentLanguage", legacy->ChangeCurrentLanguage(kLanguage));
    const HRESULT on = activateWowType(tsf, TF_IPPMF_FORPROCESS, "control.on");
    pump(1000);
    SetWindowTextW(window.edit, L""); // Own control only, no Ctrl+A/system shortcut.
    if (!window.focus("control.focus")) return 20;
    const bool selected = profileState(tsf, "control.before");
    snapshot(tsf, "control.before");
    if (!window.typeFixed("control.input")) return 20;
    const bool control = window.reportText("control.after") && selected && SUCCEEDED(off) && SUCCEEDED(on);
    scopeProbe(tsf, "control.after-api");
    std::printf("pid=%lu CONTROL_RESULT=%s COLD_RESULT=%s\n", GetCurrentProcessId(), control ? "PASS" : "FAIL",
                !inherited ? "PROFILE_NOT_INHERITED" : cold ? "PASS" : "FAIL");
    if (!inherited) return 12;
    if (!cold) return control ? 10 : 11;
    return control ? 0 : 13;
}

DWORD launchChild(bool rich) {
    wchar_t executable[32768]{};
    if (!GetModuleFileNameW(nullptr, executable, 32768)) return 21;
    std::wstring command = L"\"" + std::wstring(executable) + L"\" --child " + (rich ? L"rich" : L"edit");
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    startup.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    startup.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    for (HANDLE handle : {startup.hStdInput, startup.hStdOutput, startup.hStdError}) {
        if (handle && handle != INVALID_HANDLE_VALUE) SetHandleInformation(handle, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
    }
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(executable, command.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &startup, &process)) {
        std::printf("RESULT=CHILD_CREATE_FAILED win32=%lu\n", GetLastError());
        return 21;
    }
    std::printf("parent=%lu spawned-child=%lu control=%s\n", GetCurrentProcessId(), process.dwProcessId, rich ? "RichEdit" : "EDIT");
    CloseHandle(process.hThread);
    const ULONGLONG deadline = GetTickCount64() + 60000;
    DWORD code = STILL_ACTIVE;
    while (GetTickCount64() < deadline) {
        if (WaitForSingleObject(process.hProcess, 0) == WAIT_OBJECT_0) break;
        pump(50); // Keep parent's real TSF event loop responsive while child owns foreground.
    }
    GetExitCodeProcess(process.hProcess, &code);
    if (code == STILL_ACTIVE) {
        std::puts("RESULT=CHILD_TIMEOUT");
        TerminateProcess(process.hProcess, 23); // Only the exact child handle created above.
        code = 23;
    }
    CloseHandle(process.hProcess);
    return code;
}
int parent() {
    Tsf tsf;
    if (!tsf.initialize()) return 21;
    OwnedWindow window;
    if (!window.create(false)) return 21;
    if (!window.focus("parent.focus")) { std::puts("RESULT=BLOCKED parent-foreground"); return 20; }
    TF_INPUTPROCESSORPROFILE original{};
    const bool restore = tsf.profiles->GetActiveProfile(GUID_TFCAT_TIP_KEYBOARD, &original) == S_OK;
    ComPtr<ITfInputProcessorProfiles> legacy;
    if (SUCCEEDED(tsf.profiles.As(&legacy))) hrLog("parent.activate", "ChangeCurrentLanguage", legacy->ChangeCurrentLanguage(kLanguage));
    const HRESULT activated = activateWowType(tsf, TF_IPPMF_FORSESSION, "parent.activate");
    pump(1000);
    if (FAILED(activated) || !profileState(tsf, "parent.verified")) {
        std::puts("RESULT=PARENT_PROFILE_ACTIVATION_FAILED");
        return 22;
    }
    snapshot(tsf, "parent.verified");
    DWORD results[2]{21, 21};
    for (int kind = 0; kind != 2; ++kind) {
        if (!window.focus("parent.before-spawn")) { results[kind] = 20; break; }
        results[kind] = launchChild(kind != 0);
        std::printf("parent=%lu child-control=%s exit=%lu\n", GetCurrentProcessId(), kind ? "RichEdit" : "EDIT", results[kind]);
    }
    if (restore) {
        const HRESULT hr = tsf.profiles->ActivateProfile(original.dwProfileType, original.langid,
            original.clsid, original.guidProfile, original.hkl, TF_IPPMF_FORSESSION | TF_IPPMF_DONTCARECURRENTINPUTLANGUAGE);
        hrLog("cleanup", "RestoreOriginalProfile", hr);
    }
    std::printf("FINAL edit=%lu rich=%lu (only two zero exits mean cold+control PASS)\n", results[0], results[1]);
    return static_cast<int>((std::max)(results[0], results[1]));
}
int apiOnly() {
    Tsf tsf;
    if (!tsf.initialize()) return 21;
    bool complete = true;
    for (bool rich : {false, true}) {
        OwnedWindow window;
        if (!window.create(rich)) return 21;
        if (!window.focus("api-only.focus")) return 20;
        complete = scopeProbe(tsf, rich ? "api-only.RichEdit" : "api-only.EDIT") && complete;
    }
    std::printf("API_RESULT=%s no-profile-switch no-input no-property-write\n", complete ? "OBSERVED" : "UNAVAILABLE");
    return complete ? 0 : 21;
}
} // namespace

int wmain(int argc, wchar_t **argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    Apartment apartment;
    if (FAILED(apartment.result)) return 21;
    std::printf("pid=%lu PROBE_VERSION=1 OS-TSF REAL-installed-DLL fixed-owned-window-input-only\n", GetCurrentProcessId());
    if (argc == 1) return parent();
    if (argc == 2 && std::wstring(argv[1]) == L"--api-probe") return apiOnly();
    if (argc == 3 && std::wstring(argv[1]) == L"--child" &&
        (std::wstring(argv[2]) == L"edit" || std::wstring(argv[2]) == L"rich")) {
        return child(std::wstring(argv[2]) == L"rich");
    }
    std::fprintf(stderr, "usage: tsf_cold_start_probe.exe [--api-probe | --child edit|rich]\n");
    return 2;
}
