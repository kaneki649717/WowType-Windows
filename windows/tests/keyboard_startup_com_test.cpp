// Safety tests for the production startup helper, not an end-to-end TSF boot test.
// The real .inc and KeyboardStartup implementation are included below. Only the
// surrounding service fields, callbacks, and external COM providers are fakes.
// cl /nologo /std:c++17 /EHsc /MT /utf-8 /W4 windows/tests/keyboard_startup_com_test.cpp /Fe:keyboard_startup_com_test.exe /link oleaut32.lib uuid.lib
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <msctf.h>
#include <oleauto.h>
#include <wrl/client.h>
#include <algorithm>
#include <cstdio>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include "../src/tsf/keyboard_startup.h"
#include "../src/tsf/tsf_status.h"

using Microsoft::WRL::ComPtr;
namespace {
int failures = 0;
int assertions = 0;
int liveComObjects = 0;
int variantReleases = 0;
std::vector<std::wstring> statusLines;
void check(bool pass, const std::string &name) {
    ++assertions;
    std::printf("%s %s\n", pass ? "ok  " : "FAIL", name.c_str());
    if (!pass) ++failures;
}
}

namespace wowtype::tsf {
// Same identity as globals.cpp, without linking the product DLL or Rust core.
const CLSID kClsidTextService{0xa895b83f, 0x8f60, 0x4990,
                             {0xa4, 0x8f, 0x17, 0x82, 0x1e, 0x3b, 0xc1, 0x4a}};
void log(const std::wstring &line) { statusLines.push_back(line); }
struct TestComposer { bool english = true; };
class TextService {
public:
    // The fixture retains this shell throughout every external callback. This
    // scope tracks nesting only; it does not emulate the full service lifetime.
    struct CallbackScope {
        TextService &service;
        explicit CallbackScope(TextService &s) : service(s) { ++service.callbackDepth; }
        ~CallbackScope() { --service.callbackDepth; }
    };
    bool activated_ = true;
    bool threadFocused_ = true;
    bool keySinkAdvised_ = true;
    uint64_t activationEpoch_ = 7;
    uint64_t focusGeneration_ = 11;
    uint64_t focusSession_ = 13;
    uint64_t keyboardFocusGeneration_ = 0;
    TfClientId clientId_ = 41;
    unsigned lastKeyGate_ = ~0u;
    int callbackDepth = 0;
    std::unique_ptr<TestComposer> composer_ = std::make_unique<TestComposer>();
    ComPtr<ITfThreadMgr> threadMgr_;
    ComPtr<ITfContext> focusContext_;
    struct { bool scopeKnown = true; bool password = false; } around_;
    KeyboardStartup keyboardStartup_;
    void recordKeyGate(unsigned gate);
    HRESULT STDMETHODCALLTYPE OnSetFocus(BOOL foreground);
    void initializeKeyboardForInput(ITfContext *context);
};
#include "../src/tsf/text_service_startup.inc"
} // namespace wowtype::tsf

namespace {
struct Hooks {
    bool enabled = false;
    bool fired = false;
    std::string target;
    std::string failAt;
    HRESULT failure = E_FAIL;
    std::function<void()> callback;
    std::vector<std::string> calls;
    HRESULT enter(const std::string &point) {
        if (!enabled) return S_OK;
        calls.push_back(point);
        if (!fired && point == target) {
            fired = true; // Set before calling out so nested initialize is safe.
            const auto action = callback;
            if (action) action();
        }
        return point == failAt ? failure : S_OK;
    }
    void arm(const std::string &point, std::function<void()> action) {
        target = point;
        callback = std::move(action);
        fired = false;
    }
    void clear() { target.clear(); failAt.clear(); callback = {}; }
};

struct Counted {
    LONG refs = 1;
    Counted() { ++liveComObjects; }
    virtual ~Counted() { --liveComObjects; }
    ULONG retain() { return static_cast<ULONG>(InterlockedIncrement(&refs)); }
    ULONG drop() {
        const ULONG result = static_cast<ULONG>(InterlockedDecrement(&refs));
        if (!result) delete this;
        return result;
    }
};

template <typename T, typename... Args>
ComPtr<T> makeCom(Args &&...args) {
    ComPtr<T> value;
    value.Attach(new T(std::forward<Args>(args)...));
    return value;
}

// A real VT_UNKNOWN resource: only VariantClear can release its one reference.
class VariantResource final : public IUnknown, public Counted {
    Hooks &hooks_;
    std::string point_;
public:
    VariantResource(Hooks &hooks, std::string point) : hooks_(hooks), point_(std::move(point)) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void **out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (iid != __uuidof(IUnknown)) return E_NOINTERFACE;
        *out = static_cast<IUnknown *>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return retain(); }
    ULONG STDMETHODCALLTYPE Release() override {
        ++variantReleases;
        hooks_.enter(point_);
        return drop();
    }
};

class FakeCompartment final : public ITfCompartment, public Counted {
    Hooks &hooks_;
public:
    const std::string name;
    VARTYPE type = VT_I4;
    LONG number = 0;
    HRESULT readResult = S_OK;
    HRESULT writeResult = S_OK;
    bool storeWrites = true;
    int reads = 0;
    int writes = 0;
    TfClientId lastClient = 0;
    FakeCompartment(Hooks &hooks, std::string label) : hooks_(hooks), name(std::move(label)) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void **out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (iid != __uuidof(IUnknown) && iid != __uuidof(ITfCompartment)) return E_NOINTERFACE;
        *out = static_cast<ITfCompartment *>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override {
        const ULONG result = retain();
        hooks_.enter(name + ".AddRef");
        return result;
    }
    ULONG STDMETHODCALLTYPE Release() override { return drop(); }
    HRESULT STDMETHODCALLTYPE SetValue(TfClientId client, const VARIANT *value) override {
        if (!value) return E_POINTER;
        ++writes;
        lastClient = client;
        if (writeResult == S_OK && storeWrites && value->vt == VT_I4) number = value->lVal;
        const HRESULT injected = hooks_.enter(name + ".SetValue");
        return injected == S_OK ? writeResult : injected;
    }
    HRESULT STDMETHODCALLTYPE GetValue(VARIANT *value) override {
        if (!value) return E_POINTER;
        ++reads;
        VariantInit(value);
        value->vt = type;
        if (type == VT_I4) value->lVal = number;
        if (type == VT_BSTR) value->bstrVal = SysAllocString(L"unexpected compartment data");
        if (type == VT_UNKNOWN) value->punkVal = new VariantResource(hooks_, name + ".VariantRelease");
        const HRESULT injected = hooks_.enter(name + ".GetValue");
        return injected == S_OK ? readResult : injected;
    }
};

// Complete SDK ITfContext surface. Unused operations intentionally do not emulate
// edit sessions: accidentally broadening the helper will fail visibly.
class ContextMethods : public ITfContext {
public:
    HRESULT STDMETHODCALLTYPE RequestEditSession(TfClientId, ITfEditSession *, DWORD, HRESULT *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE InWriteSession(TfClientId, BOOL *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetSelection(TfEditCookie, ULONG, ULONG, TF_SELECTION *, ULONG *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetSelection(TfEditCookie, ULONG, const TF_SELECTION *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetStart(TfEditCookie, ITfRange **) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetEnd(TfEditCookie, ITfRange **) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetActiveView(ITfContextView **) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE EnumViews(IEnumTfContextViews **) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetStatus(TF_STATUS *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetProperty(REFGUID, ITfProperty **) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetAppProperty(REFGUID, ITfReadOnlyProperty **) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE TrackProperties(const GUID **, ULONG, const GUID **, ULONG, ITfReadOnlyProperty **) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE EnumProperties(IEnumTfProperties **) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetDocumentMgr(ITfDocumentMgr **) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE CreateRangeBackup(TfEditCookie, ITfRange *, ITfRangeBackup **) override { return E_NOTIMPL; }
};

class FakeContext final : public ContextMethods, public ITfCompartmentMgr, public Counted {
    Hooks &hooks_;
    ComPtr<FakeCompartment> disabled_;
    ComPtr<FakeCompartment> empty_;
public:
    FakeContext(Hooks &h, FakeCompartment *d, FakeCompartment *e) : hooks_(h), disabled_(d), empty_(e) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void **out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        const HRESULT hr = hooks_.enter(iid == __uuidof(ITfCompartmentMgr) ? "focus.QI.compartments" : "focus.QI.identity");
        if (hr != S_OK) return hr;
        if (iid == __uuidof(IUnknown) || iid == __uuidof(ITfContext)) *out = static_cast<ITfContext *>(this);
        else if (iid == __uuidof(ITfCompartmentMgr)) *out = static_cast<ITfCompartmentMgr *>(this);
        else return E_NOINTERFACE;
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override {
        const ULONG result = retain();
        hooks_.enter("focus.AddRef");
        return result;
    }
    ULONG STDMETHODCALLTYPE Release() override { return drop(); }
    HRESULT STDMETHODCALLTYPE GetCompartment(REFGUID guid, ITfCompartment **out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        const bool disabled = guid == GUID_COMPARTMENT_KEYBOARD_DISABLED;
        if (!disabled && guid != GUID_COMPARTMENT_EMPTYCONTEXT) return E_INVALIDARG;
        const HRESULT hr = hooks_.enter(disabled ? "context.GetDisabled" : "context.GetEmpty");
        if (hr != S_OK) return hr;
        return (disabled ? disabled_ : empty_).CopyTo(out);
    }
    HRESULT STDMETHODCALLTYPE ClearCompartment(TfClientId, REFGUID) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE EnumCompartments(IEnumGUID **) override { return E_NOTIMPL; }
};

// A tear-off interface pointer with the SAME canonical IUnknown as focus_.
class ContextAlias final : public ContextMethods, public Counted {
    Hooks &hooks_;
    ComPtr<FakeContext> identity_;
public:
    ContextAlias(Hooks &h, FakeContext *identity) : hooks_(h), identity_(identity) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void **out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        const bool compartments = iid == __uuidof(ITfCompartmentMgr);
        const HRESULT hr = hooks_.enter(compartments ? "input.QI.compartments" : "input.QI.identity");
        if (hr != S_OK) return hr;
        if (iid == __uuidof(ITfContext)) {
            *out = static_cast<ITfContext *>(this);
            AddRef();
        } else if (iid == __uuidof(IUnknown)) {
            *out = static_cast<ITfContext *>(identity_.Get());
            identity_->AddRef();
        } else if (compartments) {
            *out = static_cast<ITfCompartmentMgr *>(identity_.Get());
            identity_->AddRef();
        } else return E_NOINTERFACE;
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override {
        const ULONG result = retain();
        hooks_.enter("input.AddRef");
        return result;
    }
    ULONG STDMETHODCALLTYPE Release() override { return drop(); }
};

class FakeThread final : public ITfThreadMgr, public ITfKeystrokeMgr,
                         public ITfCompartmentMgr, public Counted {
    Hooks &hooks_;
    ComPtr<FakeCompartment> keyboard_;
public:
    CLSID foreground = wowtype::tsf::kClsidTextService;
    HRESULT foregroundResult = S_OK;
    FakeThread(Hooks &h, FakeCompartment *keyboard) : hooks_(h), keyboard_(keyboard) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void **out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        const HRESULT hr = hooks_.enter(iid == __uuidof(ITfKeystrokeMgr) ? "thread.QI.keys" : "thread.QI.compartments");
        if (hr != S_OK) return hr;
        if (iid == __uuidof(IUnknown) || iid == __uuidof(ITfThreadMgr)) *out = static_cast<ITfThreadMgr *>(this);
        else if (iid == __uuidof(ITfKeystrokeMgr)) *out = static_cast<ITfKeystrokeMgr *>(this);
        else if (iid == __uuidof(ITfCompartmentMgr)) *out = static_cast<ITfCompartmentMgr *>(this);
        else return E_NOINTERFACE;
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override {
        const ULONG result = retain();
        hooks_.enter("thread.AddRef");
        return result;
    }
    ULONG STDMETHODCALLTYPE Release() override { return drop(); }
    HRESULT STDMETHODCALLTYPE GetForeground(CLSID *out) override {
        if (!out) return E_POINTER;
        *out = foreground; // Deliberately allow a stale return after a callback.
        const HRESULT hr = hooks_.enter("thread.GetForeground");
        return hr == S_OK ? foregroundResult : hr;
    }
    HRESULT STDMETHODCALLTYPE GetCompartment(REFGUID guid, ITfCompartment **out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (guid != GUID_COMPARTMENT_KEYBOARD_OPENCLOSE) return E_INVALIDARG;
        const HRESULT hr = hooks_.enter("thread.GetCompartment");
        if (hr != S_OK) return hr;
        return keyboard_.CopyTo(out);
    }
    HRESULT STDMETHODCALLTYPE ClearCompartment(TfClientId, REFGUID) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE EnumCompartments(IEnumGUID **) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Activate(TfClientId *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Deactivate() override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE CreateDocumentMgr(ITfDocumentMgr **) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE EnumDocumentMgrs(IEnumTfDocumentMgrs **) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetFocus(ITfDocumentMgr **) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetFocus(ITfDocumentMgr *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE AssociateFocus(HWND, ITfDocumentMgr *, ITfDocumentMgr **) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE IsThreadFocus(BOOL *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetFunctionProvider(REFCLSID, ITfFunctionProvider **) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE EnumFunctionProviders(IEnumTfFunctionProviders **) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetGlobalCompartment(ITfCompartmentMgr **) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE AdviseKeyEventSink(TfClientId, ITfKeyEventSink *, BOOL) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE UnadviseKeyEventSink(TfClientId) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE TestKeyDown(WPARAM, LPARAM, BOOL *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE TestKeyUp(WPARAM, LPARAM, BOOL *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE KeyDown(WPARAM, LPARAM, BOOL *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE KeyUp(WPARAM, LPARAM, BOOL *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetPreservedKey(ITfContext *, const TF_PRESERVEDKEY *, GUID *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE IsPreservedKey(REFGUID, const TF_PRESERVEDKEY *, BOOL *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE PreserveKey(TfClientId, REFGUID, const TF_PRESERVEDKEY *, const WCHAR *, ULONG) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE UnpreserveKey(REFGUID, const TF_PRESERVEDKEY *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetPreservedKeyDescription(REFGUID, const WCHAR *, ULONG) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetPreservedKeyDescription(REFGUID, BSTR *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SimulatePreservedKey(ITfContext *, REFGUID, BOOL *) override { return E_NOTIMPL; }
};

struct Fixture {
    Hooks hooks;
    ComPtr<FakeCompartment> keyboard = makeCom<FakeCompartment>(hooks, "keyboard");
    ComPtr<FakeCompartment> disabled = makeCom<FakeCompartment>(hooks, "disabled");
    ComPtr<FakeCompartment> empty = makeCom<FakeCompartment>(hooks, "empty");
    ComPtr<FakeContext> focus = makeCom<FakeContext>(hooks, disabled.Get(), empty.Get());
    ComPtr<ContextAlias> input = makeCom<ContextAlias>(hooks, focus.Get());
    ComPtr<FakeThread> thread = makeCom<FakeThread>(hooks, keyboard.Get());
    wowtype::tsf::TextService service;
    Fixture() {
        service.threadMgr_ = static_cast<ITfThreadMgr *>(thread.Get());
        service.focusContext_ = static_cast<ITfContext *>(focus.Get());
        service.keyboardStartup_.activate();
        hooks.enabled = true;
    }
    ~Fixture() { hooks.enabled = false; }
    void run() { service.initializeKeyboardForInput(input.Get()); }
    void focusRoundTrip() {
        service.OnSetFocus(FALSE);
        service.OnSetFocus(TRUE);
    }
    void reactivate() {
        service.activated_ = false;
        service.keyboardStartup_.deactivate();
        ++service.activationEpoch_;
        service.keyboardStartup_.activate();
        service.activated_ = true;
    }
};

void successfulBootstrap() {
    Fixture f;
    auto *composer = f.service.composer_.get();
    check(static_cast<ITfContext *>(f.input.Get()) != f.service.focusContext_.Get(),
          "input is a distinct COM interface alias of the focused context");
    f.run();
    check(f.keyboard->writes == 1 && f.keyboard->reads == 1 && !f.service.keyboardStartup_.pending(),
          "production helper writes once and completes after readback through canonical COM identity");
    check(f.keyboard->lastClient == f.service.clientId_ && f.keyboard->number == TRUE,
          "write uses the captured client and VT_I4 open state");
    check(f.service.composer_.get() == composer && composer->english,
          "initialization does not replace the composer or change explicit English mode");
    const auto foreground = std::find(f.hooks.calls.begin(), f.hooks.calls.end(), "thread.GetForeground");
    check(foreground != f.hooks.calls.end() && foreground + 1 != f.hooks.calls.end() &&
          *(foreground + 1) == "keyboard.SetValue", "no external probe intervenes between final foreground check and write");
    f.keyboard->number = 0; // An external close AFTER successful initialization.
    f.focusRoundTrip();
    f.run();
    check(f.keyboard->writes == 1 && f.keyboard->number == 0 && !f.service.keyboardStartup_.pending(),
          "completed activation never reopens an external close, even after focus returns");
    check(f.service.callbackDepth == 0, "focus callbacks leave their scope balanced");
}

void variantCleanup() {
    for (const char *which : {"disabled", "empty", "keyboard"}) {
        Fixture f;
        FakeCompartment *value = std::string(which) == "disabled" ? f.disabled.Get() :
                                 std::string(which) == "empty" ? f.empty.Get() : f.keyboard.Get();
        value->type = VT_UNKNOWN;
        const int before = variantReleases;
        const int objects = liveComObjects;
        const std::string point = std::string(which) + ".VariantRelease";
        f.hooks.arm(point, [&] { f.focusRoundTrip(); });
        f.run();
        check(f.hooks.fired && variantReleases == before + 1 && liveComObjects == objects,
              point + " is really released by VariantClear and may synchronously reenter");
        check(f.keyboard->writes == (value == f.keyboard.Get() ? 1 : 0) && f.service.keyboardStartup_.pending(),
              point + " cannot make an invalid/stale initialization ready");
        if (value == f.keyboard.Get()) {
            check(!statusLines.empty() && statusLines.back().find(L"flags=3") != std::wstring::npos,
                  "readback checks current ownership AFTER reentrant VariantClear Release");
        }
        f.hooks.clear();
        value->type = VT_I4;
        value->number = 0;
        f.run();
        check(!f.service.keyboardStartup_.pending(), point + " releases the reservation for a valid retry");
    }
}

void allProbeReentry() {
    // The first three are the AddRef calls used to pin the captured COM objects.
    const std::vector<std::string> points{
        "thread.AddRef", "focus.AddRef", "input.AddRef", "input.QI.identity", "focus.QI.identity",
        "thread.QI.keys", "thread.QI.compartments", "thread.GetCompartment", "keyboard.AddRef",
        "input.QI.compartments", "context.GetDisabled", "disabled.AddRef", "disabled.GetValue",
        "context.GetEmpty", "empty.AddRef", "empty.GetValue", "thread.GetForeground"};
    for (const auto &point : points) {
        for (int mutation = 0; mutation != 3; ++mutation) {
            Fixture f;
            const std::string name = point + (mutation == 0 ? " same-context focus round-trip" :
                                             mutation == 1 ? " deactivate/reactivate" : " recursive initialize");
            f.hooks.arm(point, [&] {
                if (mutation == 0) f.focusRoundTrip();
                else if (mutation == 1) f.reactivate();
                else f.run();
            });
            f.run();
            check(f.hooks.fired, name + " actually reaches the injected COM boundary");
            check(f.keyboard->writes == (mutation == 2 ? 1 : 0), name + " prevents stale or recursive writes");
            check(f.service.keyboardStartup_.pending() == (mutation != 2), name + " retains correct one-shot state");
            f.hooks.clear();
            f.run();
            check(f.keyboard->writes == 1 && !f.service.keyboardStartup_.pending(),
                  name + " permits a fresh retry but never duplicates a completed write");
        }
    }
}

void writeAndReadbackReentry() {
    for (const char *point : {"keyboard.SetValue", "keyboard.GetValue"}) {
        for (int mutation = 0; mutation != 3; ++mutation) {
            Fixture f;
            const std::string name = std::string(point) + " mutation=" + std::to_string(mutation);
            f.hooks.arm(point, [&] {
                if (mutation == 0) f.focusRoundTrip();
                else if (mutation == 1) f.reactivate();
                else f.run();
            });
            f.run();
            check(f.hooks.fired && f.keyboard->writes == 1, name + " cannot perform a recursive or rollback write");
            const bool stoppedAtWrite = std::string(point) == "keyboard.SetValue" && mutation != 2;
            check(f.keyboard->reads == (stoppedAtWrite ? 0 : 1), name + " stops readback after ownership changes in SetValue");
            check(f.service.keyboardStartup_.pending() == (mutation != 2), name + " cannot complete a stale activation ticket");
            f.hooks.clear();
            f.run();
            check(f.keyboard->writes == (mutation == 2 ? 1 : 2) && !f.service.keyboardStartup_.pending(),
                  name + " leaves the new/current activation independently usable");
        }
    }
}

void strictPermissionsAndFailures() {
    struct ValueCase { HRESULT result; VARTYPE type; LONG number; bool allowed; };
    const ValueCase cases[] = {
        {S_OK, VT_I4, 0, true}, {S_OK, VT_EMPTY, 0, true}, {S_FALSE, VT_EMPTY, 0, true},
        {S_OK, VT_I4, 1, false}, {S_OK, VT_I4, -1, false}, {E_FAIL, VT_EMPTY, 0, false},
        {E_FAIL, VT_I4, 0, false}, {S_FALSE, VT_I4, 0, false}, {S_OK, VT_NULL, 0, false},
        {S_OK, VT_BSTR, 0, false}, {S_OK, VT_UNKNOWN, 0, false}, {E_FAIL, VT_UNKNOWN, 0, false}};
    for (int which = 0; which != 2; ++which) {
        for (const auto &test : cases) {
            Fixture f;
            auto *value = which ? f.empty.Get() : f.disabled.Get();
            value->readResult = test.result;
            value->type = test.type;
            value->number = test.number;
            const int before = variantReleases;
            f.run();
            const std::string name = std::string(which ? "empty" : "disabled") + " type=" +
                                     std::to_string(test.type) + " hr=" + std::to_string(test.result) +
                                     " value=" + std::to_string(test.number);
            check(f.keyboard->writes == (test.allowed ? 1 : 0) &&
                  f.service.keyboardStartup_.pending() == !test.allowed, name + " fails closed unless explicitly enabled/absent");
            if (test.type == VT_UNKNOWN) check(variantReleases == before + 1, name + " clears unexpected resource even on failed GetValue");
        }
    }
    const std::vector<std::string> failurePoints{
        "input.QI.identity", "focus.QI.identity", "thread.QI.keys", "thread.QI.compartments",
        "thread.GetCompartment", "input.QI.compartments", "context.GetDisabled", "context.GetEmpty",
        "thread.GetForeground"};
    for (const auto &point : failurePoints) {
        for (HRESULT result : {E_FAIL, S_FALSE}) {
            Fixture f;
            f.hooks.failAt = point;
            f.hooks.failure = result;
            f.run();
            check(f.keyboard->writes == 0 && f.service.keyboardStartup_.pending(),
                  point + " non-S_OK result is never permission to write");
            f.hooks.clear();
            f.run();
            check(f.keyboard->writes == 1 && !f.service.keyboardStartup_.pending(), point + " failure does not strand the reservation");
        }
    }
    for (int condition = 0; condition != 10; ++condition) {
        Fixture f;
        switch (condition) {
        case 0: f.service.activated_ = false; break;
        case 1: f.service.composer_.reset(); break;
        case 2: f.service.keySinkAdvised_ = false; break;
        case 3: f.service.threadFocused_ = false; break;
        case 4: f.service.around_.scopeKnown = false; break;
        case 5: f.service.around_.password = true; break;
        case 6: f.service.threadMgr_.Reset(); break;
        case 7: f.service.focusContext_.Reset(); break;
        case 8: f.thread->foreground = CLSID{}; break;
        case 9: f.thread->foregroundResult = E_FAIL; break;
        }
        f.run();
        check(f.keyboard->writes == 0, "ineligible local/foreground condition=" + std::to_string(condition) + " makes no write");
    }
    {
        Fixture f;
        f.service.initializeKeyboardForInput(nullptr);
        auto different = makeCom<FakeContext>(f.hooks, f.disabled.Get(), f.empty.Get());
        f.service.initializeKeyboardForInput(different.Get());
        check(f.keyboard->writes == 0, "null input and genuinely different canonical context identity are rejected");
    }
}

void failedWritesCanRetry() {
    for (int failure = 0; failure != 5; ++failure) {
        Fixture f;
        if (failure == 0) f.keyboard->writeResult = E_FAIL;
        if (failure == 1) f.keyboard->writeResult = S_FALSE;
        if (failure == 2) f.keyboard->storeWrites = false;
        if (failure == 3) f.keyboard->readResult = E_FAIL;
        if (failure == 4) f.keyboard->readResult = S_FALSE;
        f.run();
        const std::string name = "write/readback failure=" + std::to_string(failure);
        check(f.keyboard->writes == 1 && f.service.keyboardStartup_.pending(), name + " does not claim successful initialization");
        check(f.keyboard->reads == (failure < 2 ? 0 : 1), name + " only reads after an exact S_OK write");
        f.keyboard->writeResult = S_OK;
        f.keyboard->readResult = S_OK;
        f.keyboard->storeWrites = true;
        f.run();
        check(f.keyboard->writes == 2 && !f.service.keyboardStartup_.pending(), name + " is retried on the next eligible input");
    }
}
} // namespace

int main() {
    try {
        successfulBootstrap();
        variantCleanup();
        allProbeReentry();
        writeAndReadbackReentry();
        strictPermissionsAndFailures();
        failedWritesCanRetry();
    } catch (const std::exception &error) {
        check(false, std::string("unexpected exception: ") + error.what());
    } catch (...) {
        check(false, "unexpected nonstandard exception");
    }
    check(liveComObjects == 0, "every fake SDK COM object and VariantClear-owned resource is released");
    std::printf("Production startup helper COM safety: %d assertions, %d failures\n", assertions, failures);
    return failures ? 1 : 0;
}
