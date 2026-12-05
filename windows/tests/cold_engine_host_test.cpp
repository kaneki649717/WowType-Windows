// Exact production-source COM regression for cold-engine host admission and deferred writes.
// Generated functions are included verbatim by scripts/test-cold-host-v5.mjs after
// staged v5 materialization. This does not link the product DLL or Rust core.
// cl /nologo /std:c++17 /EHsc /MT /utf-8 /W4 /DNOMINMAX /DUNICODE /D_UNICODE /Icore/include windows/tests/cold_engine_host_test.cpp /Fe:build/cold-engine-host.exe /link ole32.lib oleaut32.lib uuid.lib
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <msctf.h>
#include <inputscope.h>
#include <oleauto.h>
#include <wrl/client.h>
#include <algorithm>
#include <cstdio>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#include "../src/tsf/tsf_contract.h"

using Microsoft::WRL::ComPtr;
namespace {
int assertions = 0, failures = 0, liveObjects = 0, variantReleases = 0;
void check(bool ok, const std::string &name) {
    ++assertions;
    if (!ok) ++failures;
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", name.c_str());
}
struct Hooks {
    bool enabled = false, fired = false;
    std::string target;
    std::function<void()> action;
    std::vector<std::string> calls;
    void enter(const char *point) {
        if (!enabled) return;
        calls.emplace_back(point);
        if (!fired && target == point) {
            fired = true;
            const auto callback = action;
            if (callback) callback();
        }
    }
    void arm(const std::string &point, std::function<void()> callback) {
        target = point; action = std::move(callback); fired = false; enabled = true; calls.clear();
    }
    void clear() { target.clear(); action = {}; fired = false; enabled = false; calls.clear(); }
};
template<class T> ComPtr<T> makeCom() { ComPtr<T> p; p.Attach(new T()); return p; }
}

namespace {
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

class FakeRange final : public ITfRange {
    LONG refs_ = 1;
public:
    FakeRange() { ++liveObjects; }
    ~FakeRange() { --liveObjects; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void **out) override {
        if (!out) return E_POINTER; *out = nullptr;
        if (iid != __uuidof(IUnknown) && iid != __uuidof(ITfRange)) return E_NOINTERFACE;
        *out = static_cast<ITfRange *>(this); AddRef(); return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&refs_)); }
    ULONG STDMETHODCALLTYPE Release() override { auto n = static_cast<ULONG>(InterlockedDecrement(&refs_)); if (!n) delete this; return n; }
    HRESULT STDMETHODCALLTYPE GetText(TfEditCookie, DWORD, WCHAR *, ULONG, ULONG *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetText(TfEditCookie, DWORD, const WCHAR *, LONG) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetFormattedText(TfEditCookie, IDataObject **) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetEmbedded(TfEditCookie, REFGUID, REFIID, IUnknown **) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE InsertEmbedded(TfEditCookie, DWORD, IDataObject *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE ShiftStart(TfEditCookie, LONG, LONG *, const TF_HALTCOND *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE ShiftEnd(TfEditCookie, LONG, LONG *, const TF_HALTCOND *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE ShiftStartToRange(TfEditCookie, ITfRange *, TfAnchor) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE ShiftEndToRange(TfEditCookie, ITfRange *, TfAnchor) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE ShiftStartRegion(TfEditCookie, TfShiftDir, BOOL *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE ShiftEndRegion(TfEditCookie, TfShiftDir, BOOL *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Collapse(TfEditCookie, TfAnchor) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE IsEmpty(TfEditCookie, BOOL *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE IsEqualStart(TfEditCookie, ITfRange *, TfAnchor, BOOL *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE IsEqualEnd(TfEditCookie, ITfRange *, TfAnchor, BOOL *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE CompareStart(TfEditCookie, ITfRange *, TfAnchor, LONG *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE CompareEnd(TfEditCookie, ITfRange *, TfAnchor, LONG *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE AdjustForInsert(TfEditCookie, ULONG, BOOL *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetGravity(TfGravity *, TfGravity *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetGravity(TfEditCookie, TfGravity, TfGravity) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Clone(ITfRange **) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetContext(ITfContext **) override { return E_NOTIMPL; }
};

class FakeScope final : public ITfInputScope {
    LONG refs_ = 1;
    Hooks *hooks_;
public:
    std::vector<InputScope> values{IS_DEFAULT};
    HRESULT result = S_OK;
    int reads = 0;
    explicit FakeScope(Hooks *h) : hooks_(h) { ++liveObjects; }
    ~FakeScope() { --liveObjects; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void **out) override {
        if (!out) return E_POINTER; *out = nullptr;
        if (iid != __uuidof(IUnknown) && iid != __uuidof(ITfInputScope)) return E_NOINTERFACE;
        *out = static_cast<ITfInputScope *>(this); AddRef(); return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&refs_)); }
    ULONG STDMETHODCALLTYPE Release() override { if (hooks_) hooks_->enter("scope.Release"); auto n = static_cast<ULONG>(InterlockedDecrement(&refs_)); if (!n) delete this; return n; }
    HRESULT STDMETHODCALLTYPE GetInputScopes(InputScope **out, UINT *count) override {
        if (!out || !count) return E_POINTER; ++reads; *out = nullptr; *count = static_cast<UINT>(values.size());
        if (!values.empty()) { *out = static_cast<InputScope *>(CoTaskMemAlloc(sizeof(InputScope) * values.size())); if (!*out) return E_OUTOFMEMORY; std::copy(values.begin(), values.end(), *out); }
        if (hooks_) hooks_->enter("scope.GetInputScopes"); return result;
    }
    HRESULT STDMETHODCALLTYPE GetPhrase(BSTR **, UINT *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetRegularExpression(BSTR *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetSRGS(BSTR *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetXML(BSTR *) override { return E_NOTIMPL; }
};

class FakeProperty final : public ITfProperty {
    LONG refs_ = 1;
    Hooks *hooks_;
    ComPtr<FakeScope> scope_;
public:
    HRESULT readResult = S_OK;
    VARTYPE type = VT_UNKNOWN;
    explicit FakeProperty(Hooks *h, FakeScope *s) : hooks_(h), scope_(s) { ++liveObjects; }
    ~FakeProperty() { --liveObjects; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void **out) override {
        if (!out) return E_POINTER; *out = nullptr;
        if (iid != __uuidof(IUnknown) && iid != __uuidof(ITfProperty) && iid != __uuidof(ITfReadOnlyProperty)) return E_NOINTERFACE;
        *out = static_cast<ITfProperty *>(this); AddRef(); return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&refs_)); }
    ULONG STDMETHODCALLTYPE Release() override { auto n = static_cast<ULONG>(InterlockedDecrement(&refs_)); if (!n) delete this; return n; }
    HRESULT STDMETHODCALLTYPE GetType(GUID *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE EnumRanges(TfEditCookie, IEnumTfRanges **, ITfRange *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetContext(ITfContext **) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetValue(TfEditCookie, ITfRange *, VARIANT *value) override {
        if (!value) return E_POINTER; VariantInit(value); value->vt = type;
        if (type == VT_UNKNOWN) { value->punkVal = static_cast<ITfInputScope *>(scope_.Get()); scope_->AddRef(); }
        if (type == VT_BSTR) value->bstrVal = SysAllocString(L"unexpected scope variant");
        if (hooks_) hooks_->enter("property.GetValue"); return readResult;
    }
    HRESULT STDMETHODCALLTYPE SetValue(TfEditCookie, ITfRange *, const VARIANT *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Clear(TfEditCookie, ITfRange *) override { return E_NOTIMPL; }
};

class FakeCompartment final : public ITfCompartment {
    LONG refs_ = 1;
    Hooks *hooks_;
public:
    std::string name;
    VARTYPE type = VT_I4;
    LONG number = 0;
    HRESULT result = S_OK;
    FakeCompartment(Hooks *h, std::string n) : hooks_(h), name(std::move(n)) { ++liveObjects; }
    ~FakeCompartment() { --liveObjects; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void **out) override {
        if (!out) return E_POINTER; *out = nullptr;
        if (iid != __uuidof(IUnknown) && iid != __uuidof(ITfCompartment)) return E_NOINTERFACE;
        *out = static_cast<ITfCompartment *>(this); AddRef(); return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&refs_)); }
    ULONG STDMETHODCALLTYPE Release() override { auto n = static_cast<ULONG>(InterlockedDecrement(&refs_)); if (!n) delete this; return n; }
    HRESULT STDMETHODCALLTYPE SetValue(TfClientId, const VARIANT *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetValue(VARIANT *value) override {
        if (!value) return E_POINTER; VariantInit(value); value->vt = type;
        if (type == VT_I4) value->lVal = number;
        else if (type == VT_BSTR) value->bstrVal = SysAllocString(L"unexpected compartment value");
        else if (type == VT_BOOL) value->boolVal = VARIANT_TRUE;
        else if (type == VT_UNKNOWN) value->punkVal = static_cast<IUnknown *>(new VariantResource(hooks_, name + ".VariantClear.Release"));
        hooks_->enter((name + ".GetValue").c_str()); return result;
    }
private:
    class VariantResource final : public IUnknown {
        LONG refs_ = 1; Hooks *hooks_; std::string name_;
    public:
        VariantResource(Hooks *h, std::string n) : hooks_(h), name_(std::move(n)) { ++liveObjects; }
        ~VariantResource() { --liveObjects; }
        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void **out) override {
            if (!out) return E_POINTER; *out = nullptr; if (iid != __uuidof(IUnknown)) return E_NOINTERFACE;
            *out = static_cast<IUnknown *>(this); AddRef(); return S_OK;
        }
        ULONG STDMETHODCALLTYPE AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&refs_)); }
        ULONG STDMETHODCALLTYPE Release() override {
            ++variantReleases; hooks_->enter(name_.c_str());
            auto n = static_cast<ULONG>(InterlockedDecrement(&refs_)); if (!n) delete this; return n;
        }
    };
};

class FakeContext final : public ContextMethods, public ITfCompartmentMgr {
    LONG refs_ = 1; Hooks *hooks_;
    ComPtr<FakeCompartment> disabled_, empty_;
    ComPtr<FakeProperty> property_;
    ComPtr<FakeRange> range_;
public:
    HRESULT statusResult = S_OK; DWORD statusFlags = 0;
    HRESULT selectionResult = S_OK; ULONG fetched = 1;
    HRESULT propertyResult = S_OK;
    int statusReads = 0, selectionReads = 0, propertyReads = 0, compartmentReads = 0;
    static constexpr TfEditCookie cookie = 0x1234;
    FakeContext(Hooks *h, FakeCompartment *d, FakeCompartment *e, FakeProperty *p, FakeRange *r)
        : hooks_(h), disabled_(d), empty_(e), property_(p), range_(r) { ++liveObjects; }
    ~FakeContext() { --liveObjects; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void **out) override {
        if (!out) return E_POINTER; *out = nullptr;
        if (iid == __uuidof(IUnknown) || iid == __uuidof(ITfContext)) { hooks_->enter("context.QI.identity"); *out = static_cast<ITfContext *>(this); }
        else if (iid == __uuidof(ITfCompartmentMgr)) { hooks_->enter("context.QI.compartments"); *out = static_cast<ITfCompartmentMgr *>(this); }
        else return E_NOINTERFACE;
        AddRef(); return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { auto n = static_cast<ULONG>(InterlockedIncrement(&refs_)); hooks_->enter("context.AddRef"); return n; }
    ULONG STDMETHODCALLTYPE Release() override { auto n = static_cast<ULONG>(InterlockedDecrement(&refs_)); if (!n) delete this; return n; }
    HRESULT STDMETHODCALLTYPE GetStatus(TF_STATUS *out) override {
        if (!out) return E_POINTER; ++statusReads; out->dwDynamicFlags = statusFlags; hooks_->enter("context.GetStatus"); return statusResult;
    }
    HRESULT STDMETHODCALLTYPE GetSelection(TfEditCookie ec, ULONG, ULONG, TF_SELECTION *selection, ULONG *count) override {
        ++selectionReads; if (ec != cookie || !selection || !count) return E_INVALIDARG;
        *count = fetched; if (fetched) { selection->range = range_.Get(); range_->AddRef(); }
        hooks_->enter("context.GetSelection"); return selectionResult;
    }
    HRESULT STDMETHODCALLTYPE GetProperty(REFGUID, ITfProperty **out) override {
        ++propertyReads; *out = nullptr; if (propertyResult == S_OK) { *out = property_.Get(); property_->AddRef(); }
        hooks_->enter("context.GetProperty"); return propertyResult;
    }
    HRESULT STDMETHODCALLTYPE GetAppProperty(REFGUID, ITfReadOnlyProperty **out) override {
        ++propertyReads; *out = nullptr; if (propertyResult == S_OK) { *out = static_cast<ITfReadOnlyProperty *>(property_.Get()); property_->AddRef(); }
        hooks_->enter("context.GetAppProperty"); return propertyResult;
    }
    HRESULT STDMETHODCALLTYPE GetCompartment(REFGUID guid, ITfCompartment **out) override {
        if (!out) return E_POINTER; *out = nullptr; ++compartmentReads;
        const bool disabled = guid == GUID_COMPARTMENT_KEYBOARD_DISABLED;
        if (!disabled && guid != GUID_COMPARTMENT_EMPTYCONTEXT) return E_INVALIDARG;
        auto *item = disabled ? disabled_.Get() : empty_.Get(); *out = item; item->AddRef();
        hooks_->enter(disabled ? "context.GetDisabled" : "context.GetEmpty"); return S_OK;
    }
    HRESULT STDMETHODCALLTYPE ClearCompartment(TfClientId, REFGUID) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE EnumCompartments(IEnumGUID **) override { return E_NOTIMPL; }
};

class FakeDocument final : public ITfDocumentMgr {
    LONG refs_ = 1; Hooks *hooks_; ComPtr<ITfContext> top_;
public:
    explicit FakeDocument(Hooks *h, ITfContext *c) : hooks_(h), top_(c) { ++liveObjects; }
    ~FakeDocument() { --liveObjects; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void **out) override {
        if (!out) return E_POINTER; *out = nullptr; if (iid != __uuidof(IUnknown) && iid != __uuidof(ITfDocumentMgr)) return E_NOINTERFACE;
        *out = static_cast<ITfDocumentMgr *>(this); AddRef(); return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&refs_)); }
    ULONG STDMETHODCALLTYPE Release() override { auto n = static_cast<ULONG>(InterlockedDecrement(&refs_)); if (!n) delete this; return n; }
    HRESULT STDMETHODCALLTYPE CreateContext(TfClientId, DWORD, IUnknown *, ITfContext **, TfEditCookie *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Push(ITfContext *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Pop(TF_POPCONTEXT) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetTop(ITfContext **out) override { if (!out) return E_POINTER; *out = top_.Get(); top_->AddRef(); hooks_->enter("document.GetTop"); return S_OK; }
    HRESULT STDMETHODCALLTYPE GetBase(ITfContext **) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE EnumContexts(IEnumTfContexts **) override { return E_NOTIMPL; }
};

class FakeThread final : public ITfThreadMgr, public ITfKeystrokeMgr, public ITfCompartmentMgr {
    LONG refs_ = 1; Hooks *hooks_; ComPtr<FakeCompartment> keyboard_; ComPtr<ITfDocumentMgr> document_;
public:
    CLSID foreground{}; HRESULT foregroundResult = S_OK, focusResult = S_OK, threadFocusResult = S_OK;
    BOOL isFocused = TRUE;
    FakeThread(Hooks *h, FakeCompartment *k, ITfDocumentMgr *d, const CLSID &owner) : hooks_(h), keyboard_(k), document_(d), foreground(owner) { ++liveObjects; }
    ~FakeThread() { --liveObjects; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void **out) override {
        if (!out) return E_POINTER; *out = nullptr;
        if (iid == __uuidof(IUnknown) || iid == __uuidof(ITfThreadMgr)) *out = static_cast<ITfThreadMgr *>(this);
        else if (iid == __uuidof(ITfKeystrokeMgr)) *out = static_cast<ITfKeystrokeMgr *>(this);
        else if (iid == __uuidof(ITfCompartmentMgr)) *out = static_cast<ITfCompartmentMgr *>(this);
        else return E_NOINTERFACE;
        hooks_->enter(iid == __uuidof(ITfKeystrokeMgr) ? "thread.QI.keys" : iid == __uuidof(ITfCompartmentMgr) ? "thread.QI.compartments" : "thread.QI.identity");
        AddRef(); return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { auto n = static_cast<ULONG>(InterlockedIncrement(&refs_)); hooks_->enter("thread.AddRef"); return n; }
    ULONG STDMETHODCALLTYPE Release() override { auto n = static_cast<ULONG>(InterlockedDecrement(&refs_)); if (!n) delete this; return n; }
    HRESULT STDMETHODCALLTYPE GetFocus(ITfDocumentMgr **out) override { if (!out) return E_POINTER; *out = document_.Get(); if (*out) (*out)->AddRef(); hooks_->enter("thread.GetFocus"); return focusResult; }
    HRESULT STDMETHODCALLTYPE IsThreadFocus(BOOL *out) override { if (!out) return E_POINTER; *out = isFocused; hooks_->enter("thread.IsThreadFocus"); return threadFocusResult; }
    HRESULT STDMETHODCALLTYPE GetForeground(CLSID *out) override { if (!out) return E_POINTER; *out = foreground; hooks_->enter("thread.GetForeground"); return foregroundResult; }
    HRESULT STDMETHODCALLTYPE GetCompartment(REFGUID guid, ITfCompartment **out) override {
        if (!out) return E_POINTER; *out = nullptr; if (guid != GUID_COMPARTMENT_KEYBOARD_OPENCLOSE) return E_INVALIDARG;
        *out = keyboard_.Get(); keyboard_->AddRef(); hooks_->enter("thread.GetCompartment"); return S_OK;
    }
    HRESULT STDMETHODCALLTYPE ClearCompartment(TfClientId, REFGUID) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE EnumCompartments(IEnumGUID **) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Activate(TfClientId *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Deactivate() override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE CreateDocumentMgr(ITfDocumentMgr **) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE EnumDocumentMgrs(IEnumTfDocumentMgrs **) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetFocus(ITfDocumentMgr *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE AssociateFocus(HWND, ITfDocumentMgr *, ITfDocumentMgr **) override { return E_NOTIMPL; }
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
}

namespace wowtype::tsf {
const CLSID kClsidTextService{0xa895b83f, 0x8f60, 0x4990, {0xa4, 0x8f, 0x17, 0x82, 0x1e, 0x3b, 0xc1, 0x4a}};
const GUID kGuidPropInputScope{0x1713dd5a, 0x68e7, 0x4a5b, {0x9a, 0xf6, 0x59, 0x2a, 0x59, 0x5c, 0x77, 0x8d}};
bool sameObject(IUnknown *a, IUnknown *b) {
    if (!a || !b) return a == b;
    ComPtr<IUnknown> x, y;
    return a->QueryInterface(IID_PPV_ARGS(&x)) == S_OK && b->QueryInterface(IID_PPV_ARGS(&y)) == S_OK && x.Get() == y.Get();
}
struct TestComposer {
    bool composing = true, deferred = true, enginePresent = false;
    void *engine = nullptr; int resumes = 0, cancels = 0;
    bool isComposing() const { return composing; }
    bool hasDeferredEngineInput() const { return deferred; }
    bool hasEngine() const { return enginePresent; }
    void setEngine(void *p) { engine = p; enginePresent = p != nullptr; }
    void resumeDeferredEngineInput() { ++resumes; deferred = false; }
    void cancel() { ++cancels; composing = false; deferred = false; }
};
struct TestWindow { int timersSet = 0, timersKilled = 0; void setTimer(UINT_PTR, UINT) { ++timersSet; } void killTimer(UINT_PTR) { ++timersKilled; } };
class EngineHost {
public:
    static EngineHost &instance() { static EngineHost h; return h; }
    void *available = nullptr;
    void *engine() { return available; }
};
class TextService {
public:
    struct Surroundings { bool known = false; bool scopeKnown = false; bool password = false; } around_;
    struct EditBatch {
        ComPtr<ITfContext> context;
        bool cancelled = false;
        std::optional<FocusReadIdentity> hostFocus;
        uint64_t coldKeyboardFocus = 0;
        ComPtr<ITfContext> coldFocus;
    };
    bool activated_ = true, threadFocused_ = true, keySinkAdvised_ = true;
    uint64_t activationEpoch_ = 7, focusGeneration_ = 11, focusSession_ = 13, keyboardFocusGeneration_ = 17;
    TfClientId clientId_ = 41;
    ComPtr<ITfThreadMgr> threadMgr_;
    ComPtr<ITfContext> focusContext_;
    std::unique_ptr<TestComposer> composer_ = std::make_unique<TestComposer>();
    std::shared_ptr<EditBatch> applyingColdInput_;
    ULONGLONG engineReadyDeadline_ = 0;
    uint64_t engineReadySerial_ = 0, engineReadyKeyboardFocus_ = 0;
    FocusReadIdentity engineReadyIdentity_{};
    bool engineReadySlow_ = false;
    TestWindow *window_ = nullptr;
    bool simulatedPassword_ = false;
    std::function<void()> duringSurroundings_;
    int surroundingsReads_ = 0, flushes_ = 0; bool lastFlushCold_ = false;
    std::optional<FocusReadIdentity> lastFlushIdentity_;
    bool inputReadCurrent(const FocusReadIdentity &read, ITfContext *context) const;
    static void readInputScope(TfEditCookie ec, ITfContext *context, ITfRange *range, Surroundings &found);
    bool coldEngineInputCurrent(const FocusReadIdentity &read, uint64_t keyboardFocus, ITfContext *context);
    bool deferredEngineIdentityCurrent(ITfContext *context) const;
    bool deferredEngineWriteCurrent(TfEditCookie ec, ITfContext *context);
    void stopWatchingEngine();
    void pollColdEngine();
    void readSurroundings(ITfContext *) { ++surroundingsReads_; around_ = {}; around_.password = simulatedPassword_; if (duringSurroundings_) duringSurroundings_(); }
    void flush(ITfContext *, std::optional<FocusReadIdentity> identity = {}, bool coldInput = false) {
        ++flushes_; lastFlushCold_ = coldInput; lastFlushIdentity_ = identity;
    }
};
#include "../../build/cold-host-generated.inc"
} // namespace wowtype::tsf

namespace {
using wowtype::tsf::TextService;
struct Fixture {
    Hooks hooks;
    ComPtr<FakeRange> range = makeCom<FakeRange>();
    ComPtr<FakeScope> scope = makeCom<FakeScope>(&hooks);
    ComPtr<FakeProperty> property = makeCom<FakeProperty>(&hooks, scope.Get());
    ComPtr<FakeCompartment> keyboard = makeCom<FakeCompartment>(&hooks, "keyboard");
    ComPtr<FakeCompartment> disabled = makeCom<FakeCompartment>(&hooks, "disabled");
    ComPtr<FakeCompartment> empty = makeCom<FakeCompartment>(&hooks, "empty");
    ComPtr<FakeContext> focus = makeCom<FakeContext>(&hooks, disabled.Get(), empty.Get(), property.Get(), range.Get());
    ComPtr<FakeContext> otherContext = makeCom<FakeContext>(&hooks, disabled.Get(), empty.Get(), property.Get(), range.Get());
    ComPtr<FakeDocument> document = makeCom<FakeDocument>(&hooks, focus.Get());
    ComPtr<FakeThread> thread = makeCom<FakeThread>(&hooks, keyboard.Get(), document.Get(), wowtype::tsf::kClsidTextService);
    ComPtr<FakeThread> otherThread = makeCom<FakeThread>(&hooks, keyboard.Get(), document.Get(), wowtype::tsf::kClsidTextService);
    TestWindow window;
    TextService service;
    Fixture() {
        service.threadMgr_ = static_cast<ITfThreadMgr *>(thread.Get());
        service.focusContext_ = static_cast<ITfContext *>(focus.Get());
        service.window_ = &window;
        hooks.enabled = true;
    }
    ~Fixture() { hooks.clear(); }
    FocusReadIdentity snapshot() const { return {service.activationEpoch_, service.focusGeneration_, service.focusSession_}; }
    bool admit() { return service.coldEngineInputCurrent(snapshot(), service.keyboardFocusGeneration_, focus.Get()); }
    std::shared_ptr<TextService::EditBatch> batch() {
        auto b = std::make_shared<TextService::EditBatch>();
        b->context = static_cast<ITfContext *>(focus.Get()); b->hostFocus = snapshot();
        b->coldKeyboardFocus = service.keyboardFocusGeneration_; b->coldFocus = service.focusContext_;
        service.applyingColdInput_ = b; return b;
    }
    void mutate(int which) {
        switch (which) {
        case 0: ++service.activationEpoch_; break;
        case 1: ++service.focusGeneration_; break;
        case 2: ++service.focusSession_; break;
        case 3: ++service.keyboardFocusGeneration_; break;
        case 4: ++service.clientId_; break;
        case 5: service.threadMgr_ = static_cast<ITfThreadMgr *>(otherThread.Get()); break;
        case 6: service.composer_ = std::make_unique<wowtype::tsf::TestComposer>(); break;
        case 7: service.focusContext_ = static_cast<ITfContext *>(otherContext.Get()); break;
        case 8: service.activated_ = false; break;
        case 9: service.threadFocused_ = false; break;
        }
    }
};

void admissionAndStrictStatus() {
    { Fixture f; check(f.admit(), "all strict SDK COM ownership probes admit a current focused host");
      auto p = std::find(f.hooks.calls.begin(), f.hooks.calls.end(), "thread.GetForeground");
      check(p != f.hooks.calls.end() && p + 1 == f.hooks.calls.end(), "GetForeground is the final external owner probe on success"); }
    for (HRESULT hr : {S_OK, S_FALSE, E_FAIL}) for (DWORD flags : {DWORD(0), DWORD(TF_SD_READONLY), DWORD(TF_SD_LOADING)}) {
        Fixture f; f.focus->statusResult = hr; f.focus->statusFlags = flags;
        const bool allow = hr == S_OK && flags == 0;
        check(f.admit() == allow, "GetStatus exact S_OK and mutable non-loading status hr=" + std::to_string(hr) + " flags=" + std::to_string(flags));
    }
    { Fixture f; f.thread->foreground = CLSID{}; check(!f.admit(), "foreign GetForeground CLSID rejects"); }
    { Fixture f; f.thread->foregroundResult = S_FALSE; check(!f.admit(), "GetForeground requires exact S_OK"); }
    { Fixture f; f.thread->threadFocusResult = S_FALSE; check(!f.admit(), "IsThreadFocus requires exact S_OK"); }
    { Fixture f; f.thread->focusResult = S_FALSE; check(!f.admit(), "GetFocus requires exact S_OK"); }
}

void compartmentTypeMatrices() {
    struct Case { HRESULT hr; VARTYPE vt; LONG value; bool allow; };
    const Case states[] = {
        {S_OK, VT_EMPTY, 0, true}, {S_FALSE, VT_EMPTY, 0, true},
        {S_OK, VT_I4, 0, true}, {E_FAIL, VT_EMPTY, 0, false},
        {S_FALSE, VT_I4, 0, false}, {E_FAIL, VT_I4, 0, false},
        {S_OK, VT_I4, 1, false}, {S_OK, VT_BSTR, 0, false},
        {S_OK, VT_BOOL, 0, false}, {S_OK, VT_NULL, 0, false}};
    for (bool emptyCompartment : {false, true}) for (const auto &test : states) {
        Fixture f; auto *item = emptyCompartment ? f.empty.Get() : f.disabled.Get();
        item->result = test.hr; item->type = test.vt; item->number = test.value;
        const int releases = variantReleases;
        check(f.admit() == test.allow, std::string(emptyCompartment ? "empty" : "disabled") + " hr=" + std::to_string(test.hr) + " vt=" + std::to_string(test.vt) + " value=" + std::to_string(test.value));
        if (test.vt == VT_UNKNOWN) check(variantReleases == releases + 1, "invalid unknown compartment value is released by VariantClear");
    }
    struct OpenCase { HRESULT hr; VARTYPE vt; LONG value; bool allow; };
    const OpenCase opened[] = {{S_OK, VT_I4, 1, true}, {S_OK, VT_I4, -1, true}, {S_OK, VT_I4, 0, false},
        {S_FALSE, VT_I4, 1, false}, {E_FAIL, VT_I4, 1, false}, {S_OK, VT_BSTR, 0, false}, {S_OK, VT_BOOL, 0, false}, {S_OK, VT_EMPTY, 0, false}};
    for (const auto &test : opened) {
        Fixture f; f.keyboard->result = test.hr; f.keyboard->type = test.vt; f.keyboard->number = test.value;
        check(f.admit() == test.allow, "keyboard-open exact S_OK VT_I4 nonzero hr=" + std::to_string(test.hr) + " vt=" + std::to_string(test.vt) + " value=" + std::to_string(test.value));
    }
}

void everyProbeInvalidatesOldSnapshot() {
    const char *points[] = {"thread.AddRef", "context.AddRef", "context.QI.identity", "thread.IsThreadFocus",
        "thread.GetFocus", "document.GetTop", "context.GetStatus", "context.QI.compartments",
        "context.GetDisabled", "disabled.GetValue", "context.GetEmpty", "empty.GetValue",
        "thread.QI.compartments", "thread.GetCompartment", "thread.QI.keys", "keyboard.GetValue", "thread.GetForeground"};
    for (const char *point : points) for (int mutation = 0; mutation != 10; ++mutation) {
        Fixture f; f.hooks.arm(point, [&] { f.mutate(mutation); });
        const bool allowed = f.admit();
        check(f.hooks.fired && !allowed, std::string("COM reentry at ") + point + " mutation=" + std::to_string(mutation) + " invalidates captured owner");
    }
}

void variantClearReentry() {
    for (const char *which : {"disabled", "empty", "keyboard"}) {
        Fixture f; FakeCompartment *value = std::string(which) == "disabled" ? f.disabled.Get() : std::string(which) == "empty" ? f.empty.Get() : f.keyboard.Get();
        value->type = VT_UNKNOWN; const int before = variantReleases;
        const std::string point = std::string(which) + ".VariantClear.Release";
        f.hooks.arm(point, [&] { f.mutate(2); });
        check(!f.admit() && f.hooks.fired && variantReleases == before + 1,
              point + " synchronously reenters VariantClear and stale ownership is rejected");
    }
}

void deferredEditScopeAndFastPath() {
    {
        Fixture f; auto b = f.batch(); f.focus->propertyResult = E_FAIL;
        TextService::Surroundings unknown;
        TextService::readInputScope(FakeContext::cookie, f.focus.Get(), f.range.Get(), unknown);
        check(!unknown.scopeKnown && !unknown.password && !unknown.known, "unknown InputScope remains unknown metadata");
        check(f.service.deferredEngineWriteCurrent(FakeContext::cookie, f.focus.Get()), "unknown InputScope still permits local deferred composition under fresh host ownership");
    }
    {
        Fixture f; f.batch(); f.scope->values = {IS_PASSWORD};
        check(!f.service.deferredEngineWriteCurrent(FakeContext::cookie, f.focus.Get()), "fresh password InputScope rejects deferred write");
    }
    for (HRESULT hr : {E_FAIL, S_FALSE, E_NOTIMPL}) {
        Fixture f; f.batch(); f.focus->selectionResult = hr;
        check(!f.service.deferredEngineWriteCurrent(FakeContext::cookie, f.focus.Get()), "GetSelection non-S_OK rejects deferred write hr=" + std::to_string(hr));
    }
    {
        Fixture f; f.batch(); f.focus->fetched = 0;
        check(!f.service.deferredEngineWriteCurrent(FakeContext::cookie, f.focus.Get()), "GetSelection zero fetched range rejects deferred write");
    }
    {
        Fixture f; f.batch(); f.hooks.arm("context.GetSelection", [&] { f.mutate(1); });
        check(!f.service.deferredEngineWriteCurrent(FakeContext::cookie, f.focus.Get()) && f.hooks.fired,
              "GetSelection reentry invalidates fresh host snapshot before scope/read permission");
    }
    {
        Fixture f; f.service.applyingColdInput_.reset(); const int before = f.focus->selectionReads + f.focus->statusReads + f.focus->compartmentReads;
        check(f.service.deferredEngineWriteCurrent(FakeContext::cookie, f.focus.Get()), "non-cold batch keeps existing fast-path decision");
        check(before == f.focus->selectionReads + f.focus->statusReads + f.focus->compartmentReads && f.focus->propertyReads == 0,
              "non-cold fast path performs no selection, scope, status, or compartment COM read");
    }
    {
        Fixture f; auto b = f.batch(); b->cancelled = true;
        check(!f.service.deferredEngineWriteCurrent(FakeContext::cookie, f.focus.Get()) && f.focus->selectionReads == 0,
              "cancelled cold batch rejects before COM selection read");
    }
}

void actualPollHelper() {
    {
        Fixture f; static int engine; wowtype::tsf::EngineHost::instance().available = &engine;
        f.service.engineReadyDeadline_ = GetTickCount64() + 10000; f.service.engineReadyIdentity_ = f.snapshot();
        f.service.engineReadyKeyboardFocus_ = f.service.keyboardFocusGeneration_;
        f.service.pollColdEngine();
        check(f.service.composer_->resumes == 1 && f.service.flushes_ == 1 && f.service.lastFlushCold_ && f.service.engineReadyDeadline_ == 0,
              "exact production pollColdEngine attaches ready engine, resumes deferred input, and flushes cold batch");
    }
    {
        Fixture f; static int engine; wowtype::tsf::EngineHost::instance().available = &engine; f.service.simulatedPassword_ = true;
        f.service.engineReadyDeadline_ = GetTickCount64() + 10000; f.service.engineReadyIdentity_ = f.snapshot();
        f.service.engineReadyKeyboardFocus_ = f.service.keyboardFocusGeneration_;
        f.service.pollColdEngine();
        check(f.service.composer_->resumes == 0 && f.service.composer_->cancels == 1 && f.service.flushes_ == 1 && !f.service.lastFlushCold_,
              "production cold poll cancels on fresh password surroundings without resuming input");
    }
    {
        Fixture f; wowtype::tsf::EngineHost::instance().available = nullptr;
        f.service.engineReadyDeadline_ = GetTickCount64() + 10000; f.service.engineReadyIdentity_ = f.snapshot();
        f.service.engineReadyKeyboardFocus_ = f.service.keyboardFocusGeneration_;
        f.service.pollColdEngine();
        check(f.service.composer_->resumes == 0 && f.service.engineReadyDeadline_ != 0,
              "engine-not-ready poll preserves deferred input and keeps watching");
    }
    {
        Fixture f; static int engine; wowtype::tsf::EngineHost::instance().available = &engine;
        f.service.engineReadyDeadline_ = GetTickCount64() + 10000; f.service.engineReadyIdentity_ = f.snapshot();
        f.service.engineReadyKeyboardFocus_ = f.service.keyboardFocusGeneration_;
        f.service.duringSurroundings_ = [&] { ++f.service.focusGeneration_; };
        f.service.pollColdEngine();
        check(f.service.composer_->resumes == 0 && f.service.flushes_ == 0,
              "reentry during poll surroundings cannot resume a stale snapshot");
    }
    wowtype::tsf::EngineHost::instance().available = nullptr;
}
}

int main() {
    try {
        admissionAndStrictStatus();
        compartmentTypeMatrices();
        everyProbeInvalidatesOldSnapshot();
        variantClearReentry();
        deferredEditScopeAndFastPath();
        actualPollHelper();
    } catch (const std::exception &e) { check(false, std::string("unexpected exception: ") + e.what()); }
      catch (...) { check(false, "unexpected nonstandard exception"); }
    check(liveObjects == 0, "all SDK COM fakes and VariantClear-owned objects released");
    std::printf("COLD_HOST_SDK_RESULT=%s assertions=%d failures=%d\n", failures ? "FAIL" : "PASS", assertions, failures);
    return failures ? 1 : 0;
}
