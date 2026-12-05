// Production-source integration test. Generate build/input-scope-generated.inc
// with node scripts/test-input-scope-v5.mjs AFTER applying the v5 scripts.
// The two readers are included verbatim, never copied into a fake algorithm.
// Actual SDK interfaces, VariantClear, CoTaskMemAlloc/Free, and EditSession::run
// are exercised. Selection/adjacent text and service hosting are test boundaries.
// This is NOT a live Windows host/startup routing test; the native probe covers it.
// cl /nologo /std:c++17 /EHsc /MT /utf-8 /DNOMINMAX /DUNICODE /D_UNICODE /Icore/include windows/tests/input_scope_com_test.cpp /Fe:build/input_scope_com_test.exe /Fo:build/input_scope_com_test.obj /link ole32.lib oleaut32.lib uuid.lib
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <msctf.h>
#include <inputscope.h>
#include <oleauto.h>
#include <objidl.h>
#include <wrl/client.h>
#include <algorithm>
#include <cstdio>
#include <exception>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>
#include "../src/tsf/tsf_contract.h"
#include "../src/tsf/edit_session.h"
#include "../src/tsf/tsf_status.h"

using Microsoft::WRL::ComPtr;
namespace {
int failures = 0, assertions = 0, liveObjects = 0, liveEditSessions = 0;
int allocatedScopes = 0, freedScopes = 0, clearedVariants = 0;
std::set<void *> trackedScopes;
void check(bool pass, const std::string &name) {
    ++assertions;
    if (!pass) ++failures;
    std::printf("%s %s\n", pass ? "ok  " : "FAIL", name.c_str());
}
struct Hooks {
    std::string target;
    bool fired = false;
    std::function<void()> callback;
    std::vector<std::string> calls;
    void enter(const char *point) {
        calls.emplace_back(point);
        if (!fired && target == point) {
            fired = true;
            const auto action = callback;
            if (action) action();
        }
    }
};
template<class Interface> class ComObject : public Interface {
    LONG refs_ = 1;
public:
    ComObject() { ++liveObjects; }
    virtual ~ComObject() { --liveObjects; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void **out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (iid != __uuidof(IUnknown) && iid != __uuidof(Interface)) return E_NOINTERFACE;
        *out = static_cast<Interface *>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&refs_)); }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG result = static_cast<ULONG>(InterlockedDecrement(&refs_));
        if (!result) delete this;
        return result;
    }
};
template<class T, class... Args> ComPtr<T> makeCom(Args &&...args) {
    ComPtr<T> result;
    result.Attach(new T(std::forward<Args>(args)...));
    return result;
}

// Observe the REAL COM task allocator. No macro or wrapper replaces the product
// CoTaskMemFree call; missing frees leave trackedScopes nonempty and fail tests.
class AllocatorSpy final : public ComObject<IMallocSpy> {
public:
    SIZE_T STDMETHODCALLTYPE PreAlloc(SIZE_T size) override { return size; }
    void *STDMETHODCALLTYPE PostAlloc(void *p) override { return p; }
    void *STDMETHODCALLTYPE PreFree(void *p, BOOL) override {
        if (trackedScopes.erase(p)) ++freedScopes;
        return p;
    }
    void STDMETHODCALLTYPE PostFree(BOOL) override {}
    SIZE_T STDMETHODCALLTYPE PreRealloc(void *p, SIZE_T size, void **replacement, BOOL) override { *replacement = p; return size; }
    void *STDMETHODCALLTYPE PostRealloc(void *p, BOOL) override { return p; }
    void *STDMETHODCALLTYPE PreGetSize(void *p, BOOL) override { return p; }
    SIZE_T STDMETHODCALLTYPE PostGetSize(SIZE_T size, BOOL) override { return size; }
    void *STDMETHODCALLTYPE PreDidAlloc(void *p, BOOL) override { return p; }
    int STDMETHODCALLTYPE PostDidAlloc(void *, BOOL, int result) override { return result; }
    void STDMETHODCALLTYPE PreHeapMinimize() override {}
    void STDMETHODCALLTYPE PostHeapMinimize() override {}
};

// Registration observes EVERY GetInputScopes allocation, but is deliberately
// bounded to that call and the following production cleanup. Registering across
// the entire process also observes OleAut's unrelated SysAllocString cache in the
// VT_BSTR negative tests; a correctly VariantCleared BSTR can remain cached and
// CoRevokeMallocSpy then legitimately returns E_ACCESSDENIED, retaining the spy.
// No cache is cleared/disabled, no allocation is replaced, and E_ACCESSDENIED is
// NOT accepted as success: every narrow registration must revoke with S_OK.
// See Microsoft's CoRevokeMallocSpy remarks and "Preparing to Use UMDH" (BSTR
// caching). The product only owns the pointers in trackedScopes.
AllocatorSpy *allocationSpy = nullptr; // Owned by main's ComPtr, never borrowed from COM.
enum class Observation { idle, active, revokePending };
Observation observation = Observation::idle;
int spyRegistrations = 0, spyRevocations = 0;
HRESULT beginScopeObservation() {
    if (observation == Observation::active) return S_OK;
    if (observation == Observation::revokePending || !allocationSpy) return E_UNEXPECTED;
    const HRESULT hr = CoRegisterMallocSpy(allocationSpy);
    check(hr == S_OK, "scope allocator spy registers hr=" + std::to_string(hr));
    if (hr == S_OK) { observation = Observation::active; ++spyRegistrations; }
    return hr;
}
void finishScopeObservation() {
    if (observation != Observation::active) return;
    const HRESULT hr = CoRevokeMallocSpy();
    check(hr == S_OK, "scope allocator spy revokes cleanly hr=" + std::to_string(hr));
    // E_ACCESSDENIED schedules an automatic revoke; never call Revoke twice for
    // that registration. A failure remains a failed assertion, not a waiver.
    observation = hr == S_OK ? Observation::idle : Observation::revokePending;
    if (hr == S_OK) ++spyRevocations;
}

class Scope final : public ComObject<ITfInputScope> {
public:
    Hooks &hooks;
    HRESULT result = S_OK;
    std::vector<InputScope> values{IS_DEFAULT};
    bool allocate = true;
    std::optional<UINT> reportedCount;
    int reads = 0;
    explicit Scope(Hooks &h) : hooks(h) {}
    ULONG STDMETHODCALLTYPE Release() override {
        hooks.enter("scope.Release");
        return ComObject<ITfInputScope>::Release();
    }
    HRESULT STDMETHODCALLTYPE GetInputScopes(InputScope **out, UINT *count) override {
        if (!out || !count) return E_POINTER;
        ++reads;
        *out = nullptr;
        *count = reportedCount.value_or(static_cast<UINT>(values.size()));
        const HRESULT observing = beginScopeObservation();
        if (observing != S_OK) return observing;
        if (allocate) {
            *out = static_cast<InputScope *>(CoTaskMemAlloc(sizeof(InputScope) * std::max<size_t>(1, values.size())));
            if (!*out) return E_OUTOFMEMORY;
            std::copy(values.begin(), values.end(), *out);
            trackedScopes.insert(*out);
            ++allocatedScopes;
        }
        hooks.enter("scope.GetInputScopes");
        return result;
    }
    HRESULT STDMETHODCALLTYPE GetPhrase(BSTR **, UINT *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetRegularExpression(BSTR *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetSRGS(BSTR *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetXML(BSTR *) override { return E_NOTIMPL; }
};

// A separate VT_UNKNOWN carrier makes VariantClear's Release distinguishable
// from the scoped ITfInputScope ComPtr release and exercises real OleAut cleanup.
class ScopeCarrier final : public ComObject<IUnknown> {
    Hooks &hooks_;
    ComPtr<Scope> scope_;
    HRESULT qiResult_;
    bool nullOutput_;
public:
    ScopeCarrier(Hooks &hooks, Scope *scope, HRESULT result, bool nullOutput)
        : hooks_(hooks), scope_(scope), qiResult_(result), nullOutput_(nullOutput) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void **out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (iid == __uuidof(IUnknown)) return ComObject<IUnknown>::QueryInterface(iid, out);
        if (iid != __uuidof(ITfInputScope)) return E_NOINTERFACE;
        hooks_.enter("scope.QI");
        if (!nullOutput_) {
            *out = static_cast<ITfInputScope *>(scope_.Get());
            scope_->AddRef(); // Also test non-S_OK providers returning an interface.
        }
        return qiResult_;
    }
    ULONG STDMETHODCALLTYPE Release() override {
        ++clearedVariants;
        hooks_.enter("variant.Release");
        return ComObject<IUnknown>::Release();
    }
};

class Property final : public ComObject<ITfReadOnlyProperty> {
public:
    Hooks &hooks;
    ComPtr<Scope> scope;
    HRESULT result = S_OK, qiResult = S_OK;
    VARTYPE type = VT_UNKNOWN;
    bool nullUnknown = false, nullInterface = false;
    int reads = 0;
    TfEditCookie cookie = 0;
    ITfRange *range = nullptr;
    Property(Hooks &h, Scope *s) : hooks(h), scope(s) {}
    HRESULT STDMETHODCALLTYPE GetType(GUID *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE EnumRanges(TfEditCookie, IEnumTfRanges **, ITfRange *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetContext(ITfContext **) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetValue(TfEditCookie ec, ITfRange *target, VARIANT *value) override {
        if (!value) return E_POINTER;
        ++reads; cookie = ec; range = target;
        VariantInit(value);
        value->vt = type;
        if (type == VT_I4) value->lVal = 42;
        if (type == VT_BSTR) value->bstrVal = SysAllocString(L"not an input scope");
        // VariantInit sets vt, not the union: the null test MUST set punkVal.
        if (type == VT_UNKNOWN) value->punkVal = nullUnknown ? nullptr : new ScopeCarrier(hooks, scope.Get(), qiResult, nullInterface);
        hooks.enter("property.GetValue");
        return result;
    }
};

class Range final : public ComObject<ITfRange> {
public:
    Hooks &hooks;
    HRESULT shapeResult = S_OK;
    BOOL empty = TRUE;
    int shapeReads = 0;
    explicit Range(Hooks &h) : hooks(h) {}
    HRESULT STDMETHODCALLTYPE IsEmpty(TfEditCookie, BOOL *out) override {
        ++shapeReads; *out = empty; hooks.enter("range.IsEmpty"); return shapeResult;
    }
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

class Context final : public ComObject<ITfContext> {
public:
    Hooks &hooks;
    ComPtr<Property> property;
    HRESULT propertyResult = S_OK, requestResult = S_OK;
    std::optional<HRESULT> sessionOverride;
    bool nullProperty = false, executeBody = true;
    int appReads = 0, wrongChannelReads = 0, requests = 0, bodies = 0;
    DWORD requestedFlags = 0;
    TfClientId requestedClient = TF_CLIENTID_NULL;
    const TfEditCookie editCookie = 123;
    Context(Hooks &h, Property *p) : hooks(h), property(p) {}
    HRESULT STDMETHODCALLTYPE RequestEditSession(TfClientId client, ITfEditSession *session, DWORD flags, HRESULT *out) override {
        ++requests; requestedFlags = flags; requestedClient = client;
        hooks.enter("session.before");
        HRESULT body = E_FAIL;
        if (executeBody) { ++bodies; body = session->DoEditSession(editCookie); }
        *out = sessionOverride.value_or(body);
        hooks.enter("session.after");
        // No retained callback: TF_ES_SYNC callers cannot legally get a delayed
        // body. Async/no-body cases only test rejected return/status publication.
        return requestResult;
    }
    HRESULT STDMETHODCALLTYPE GetAppProperty(REFGUID guid, ITfReadOnlyProperty **out) override {
        ++appReads;
        check(guid == wowtype::tsf::kGuidPropInputScope, "GetAppProperty uses GUID_PROP_INPUTSCOPE");
        *out = nullptr;
        if (!nullProperty) { *out = property.Get(); property->AddRef(); }
        hooks.enter("context.GetAppProperty");
        return propertyResult;
    }
    HRESULT STDMETHODCALLTYPE GetProperty(REFGUID, ITfProperty **out) override {
        ++wrongChannelReads; *out = nullptr; return E_FAIL;
    }
    HRESULT STDMETHODCALLTYPE InWriteSession(TfClientId, BOOL *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetSelection(TfEditCookie, ULONG, ULONG, TF_SELECTION *, ULONG *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetSelection(TfEditCookie, ULONG, const TF_SELECTION *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetStart(TfEditCookie, ITfRange **) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetEnd(TfEditCookie, ITfRange **) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetActiveView(ITfContextView **) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE EnumViews(IEnumTfContextViews **) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetStatus(TF_STATUS *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE TrackProperties(const GUID **, ULONG, const GUID **, ULONG, ITfReadOnlyProperty **) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE EnumProperties(IEnumTfProperties **) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetDocumentMgr(ITfDocumentMgr **) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE CreateRangeBackup(TfEditCookie, ITfRange *, ITfRangeBackup **) override { return E_NOTIMPL; }
};

struct Boundaries {
    Hooks *hooks = nullptr;
    ITfContext *context = nullptr;
    ITfRange *range = nullptr;
    TfEditCookie cookie = 0;
    bool noSelection = false;
    HRESULT beforeResult = S_OK, afterResult = S_OK;
    int selections = 0, beforeReads = 0, afterReads = 0;
    std::u16string before = u"A", after = u"B";
} *boundaries = nullptr;
} // namespace

namespace wowtype::tsf {
const GUID kGuidPropInputScope{0x1713dd5a, 0x68e7, 0x4a5b, {0x9a, 0xf6, 0x59, 0x2a, 0x59, 0x5c, 0x77, 0x8d}};
void dllAddRef() { ++liveEditSessions; }
void dllRelease() { --liveEditSessions; }
void log(const std::wstring &) {}

// External dependency boundaries only; no scope classification or publication
// is implemented here. Identity uses the real, header-only production contract.
bool sameObject(IUnknown *first, IUnknown *second) {
    if (!first || !second) return false;
    ComPtr<IUnknown> a, b;
    return first->QueryInterface(IID_PPV_ARGS(&a)) == S_OK && second->QueryInterface(IID_PPV_ARGS(&b)) == S_OK && a.Get() == b.Get();
}
ComPtr<ITfRange> selectionRange(TfEditCookie ec, ITfContext *context) {
    ++boundaries->selections;
    check(ec == boundaries->cookie && context == boundaries->context, "selection boundary receives captured context/cookie");
    boundaries->hooks->enter("selection");
    return boundaries->noSelection ? ComPtr<ITfRange>{} : ComPtr<ITfRange>(boundaries->range);
}
HRESULT adjacentText(TfEditCookie ec, ITfRange *range, bool before, std::u16string &text) {
    check(ec == boundaries->cookie && range == boundaries->range, "neighbor boundary receives captured range/cookie");
    if (before) ++boundaries->beforeReads; else ++boundaries->afterReads;
    text = before ? boundaries->before : boundaries->after;
    boundaries->hooks->enter(before ? "adjacent.before" : "adjacent.after");
    return before ? boundaries->beforeResult : boundaries->afterResult;
}
class TextService {
public:
    // Fields checked by the generator against the materialized product header.
    struct Surroundings {
        bool known = false;
        uint32_t prev = 0;
        std::optional<uint32_t> next;
        bool editable = false;
        bool scopeKnown = false;
        bool password = false;
        bool noAutoSpace = false;
    };
    bool activated_ = true, threadFocused_ = true;
    uint64_t activationEpoch_ = 7, focusGeneration_ = 11, focusSession_ = 13;
    TfClientId clientId_ = 41;
    ComPtr<ITfContext> focusContext_, compositionContext_;
    ComPtr<ITfComposition> composition_;
    Surroundings around_;
    bool sampleClipboardPending_ = true, sampleClipboardReady_ = false;
    int scheduled = 0;
    HRESULT lastScopeResult_ = E_UNEXPECTED;
    unsigned lastScopeFlags_ = ~0u;
    bool inputReadCurrent(const FocusReadIdentity &read, ITfContext *context) const {
        return focusReadIsCurrent(read, {activationEpoch_, focusGeneration_, focusSession_},
                                  activated_, threadFocused_, context && context == focusContext_.Get());
    }
    void scheduleDeferred() { ++scheduled; }
    void readInputScope(TfEditCookie, ITfContext *, ITfRange *, Surroundings &);
    void readSurroundings(ITfContext *);
};
#include "../../build/input-scope-generated.inc"
} // namespace wowtype::tsf

namespace {
struct Fixture {
    Hooks hooks;
    ComPtr<Scope> scope = makeCom<Scope>(hooks);
    ComPtr<Property> property = makeCom<Property>(hooks, scope.Get());
    ComPtr<Range> range = makeCom<Range>(hooks);
    ComPtr<Context> context = makeCom<Context>(hooks, property.Get());
    Boundaries external;
    wowtype::tsf::TextService service;
    Fixture() {
        external.hooks = &hooks; external.context = context.Get(); external.range = range.Get(); external.cookie = context->editCookie;
        boundaries = &external;
        service.focusContext_ = context.Get();
    }
    ~Fixture() {
        hooks.target.clear(); hooks.callback = {};
        check(trackedScopes.empty(), "all provider scope allocations freed before fixture teardown");
        check(liveEditSessions == 0, "real EditSession lifetime balanced");
        finishScopeObservation();
        boundaries = nullptr;
    }
    void run() { service.readSurroundings(context.Get()); }
    void assertUnknown(const std::string &label) {
        check(!service.around_.scopeKnown && !service.around_.password && !service.around_.noAutoSpace, label + " remains unknown, not safe metadata");
        check(service.sampleClipboardPending_ && !service.sampleClipboardReady_ && service.scheduled == 0, label + " cannot release pending clipboard sampling");
    }
    void assertNoPublication(const std::string &label) {
        assertUnknown(label);
        check(!service.around_.known && !service.around_.editable && !service.around_.next && service.around_.prev == 0, label + " publishes neither scope nor adjacent text");
    }
};

void validScopesAndNeighbors() {
    const InputScope sensitive[]{IS_PRIVATE, IS_NUMERIC_PASSWORD, IS_NUMERIC_PIN, IS_ALPHANUMERIC_PIN, IS_ALPHANUMERIC_PIN_SET, IS_PASSWORD};
    for (InputScope value : sensitive) {
        Fixture f; f.scope->values = {value}; f.external.beforeResult = E_FAIL;
        f.run();
        const auto &a = f.service.around_;
        check(a.scopeKnown && a.password && a.noAutoSpace && !a.known, "sensitive scope=" + std::to_string(value) + " survives without neighboring text");
        check(f.range->shapeReads == 0 && f.external.beforeReads == 0 && f.external.afterReads == 0, "password scope skips ALL optional neighbor/shape calls");
        check(!f.service.sampleClipboardPending_ && !f.service.sampleClipboardReady_ && f.service.scheduled == 0, "password never schedules clipboard sampling");
    }
    const InputScope noSpace[]{IS_URL, IS_EMAIL_SMTPEMAILADDRESS, IS_EMAIL_USERNAME, IS_NUMBER, IS_DIGITS, IS_TELEPHONE_FULLTELEPHONENUMBER};
    for (InputScope value : noSpace) {
        for (int failedNeighbor = 0; failedNeighbor != 3; ++failedNeighbor) {
            Fixture f; f.scope->values = {value};
            if (failedNeighbor == 1) f.external.beforeResult = E_FAIL;
            if (failedNeighbor == 2) f.external.afterResult = E_FAIL;
            f.run();
            const auto &a = f.service.around_;
            check(a.scopeKnown && !a.password && a.noAutoSpace && a.known == (failedNeighbor == 0), "no-space scope retained independently of neighbors");
            check(f.external.beforeReads == 1 && f.external.afterReads == (failedNeighbor == 1 ? 0 : 1), "neighbor failure stops only the optional text path");
        }
    }
    {
        Fixture f; f.run();
        const auto &a = f.service.around_;
        check(a.scopeKnown && !a.password && !a.noAutoSpace && a.known && a.editable && a.prev == 'A' && a.next == 'B', "default scope publishes independent full surroundings");
        check(f.context->appReads == 1 && f.context->wrongChannelReads == 0, "production uses app-owned property, never the old E_FAIL GetProperty channel");
        check(f.context->requests == 1 && f.context->bodies == 1 && f.context->requestedClient == 41 && f.context->requestedFlags == (TF_ES_SYNC | TF_ES_READ), "real EditSession requests exact synchronous READ flags and captured client");
        check(f.property->cookie == f.context->editCookie && f.property->range == f.range.Get(), "property gets actual edit cookie and selection range");
        check(f.service.sampleClipboardReady_ && !f.service.sampleClipboardPending_ && f.service.scheduled == 1, "known non-sensitive scope releases clipboard sampling once");
    }
    {
        Fixture f; f.scope->values = {IS_URL, IS_DEFAULT, IS_PASSWORD}; f.run();
        check(f.service.around_.password && f.service.around_.noAutoSpace && f.external.beforeReads == 0, "password wins mixed scope list regardless of default/URL");
    }
    for (HRESULT hr : {E_FAIL, S_FALSE}) {
        Fixture f; f.scope->values = {IS_URL}; f.range->shapeResult = hr; f.run();
        check(f.service.around_.scopeKnown && f.service.around_.noAutoSpace && !f.service.around_.known && f.external.beforeReads == 0, "shape failure preserves scope without trusting text");
    }
    {
        Fixture f; f.range->empty = FALSE; f.run();
        check(f.service.around_.known && !f.service.around_.editable && !f.service.around_.next && f.external.afterReads == 0, "nonempty selection reads before only, not a collapsed editable caret");
    }
}

void metadataFailureMatrix() {
    for (HRESULT hr : {S_OK, S_FALSE, E_FAIL}) {
        for (bool nullProperty : {false, true}) {
            Fixture f; f.context->propertyResult = hr; f.context->nullProperty = nullProperty;
            f.run();
            const bool valid = hr == S_OK && !nullProperty;
            check(f.property->reads == (valid ? 1 : 0), "GetAppProperty requires exact S_OK and nonnull output");
            if (!valid) { f.assertUnknown("GetAppProperty failure/absence"); check(f.service.around_.known, "unknown scope does not erase optional text availability"); }
        }
    }
    for (HRESULT hr : {S_OK, S_FALSE, E_FAIL}) {
        for (VARTYPE type : {VARTYPE(VT_EMPTY), VARTYPE(VT_NULL), VARTYPE(VT_I4), VARTYPE(VT_BSTR), VARTYPE(VT_UNKNOWN)}) {
            Fixture f; f.property->result = hr; f.property->type = type;
            const int releases = clearedVariants;
            f.run();
            const bool valid = hr == S_OK && type == VT_UNKNOWN;
            check(f.service.around_.scopeKnown == valid && f.scope->reads == (valid ? 1 : 0), "GetValue HRESULT/type matrix accepts only S_OK plus a real scope interface");
            if (!valid) f.assertUnknown("GetValue hr=" + std::to_string(hr) + " vt=" + std::to_string(type));
            if (type == VT_UNKNOWN) check(clearedVariants == releases + 1, "VariantClear releases VT_UNKNOWN even when GetValue failed");
        }
    }
    {
        Fixture f; f.property->nullUnknown = true; f.run(); f.assertUnknown("VT_UNKNOWN/null");
        check(f.scope->reads == 0, "null unknown is never dereferenced");
    }
    for (HRESULT hr : {S_OK, S_FALSE, E_FAIL, E_NOINTERFACE}) {
        for (bool nullInterface : {false, true}) {
            Fixture f; f.property->qiResult = hr; f.property->nullInterface = nullInterface; f.run();
            const bool valid = hr == S_OK && !nullInterface;
            check(f.scope->reads == (valid ? 1 : 0), "scope QI requires exact S_OK and nonnull interface");
            if (!valid) f.assertUnknown("scope QI failure/null");
        }
    }
    struct ScopeCase { HRESULT hr; bool allocation; bool zeroCount; };
    const ScopeCase cases[]{ {S_OK, true, false}, {S_FALSE, true, false}, {E_FAIL, true, false},
        {S_OK, true, true}, {S_OK, false, true}, {S_OK, false, false}, {E_FAIL, true, true} };
    for (const auto &test : cases) {
        Fixture f; f.scope->result = test.hr; f.scope->allocate = test.allocation;
        if (test.zeroCount) f.scope->values.clear();
        const int allocations = allocatedScopes, frees = freedScopes;
        f.run();
        const bool valid = test.hr == S_OK && test.allocation && !test.zeroCount;
        check(f.service.around_.scopeKnown == valid, "scope HRESULT/count/pointer matrix never invents safe metadata");
        if (!valid) f.assertUnknown("GetInputScopes invalid result");
        check(allocatedScopes - allocations == (test.allocation ? 1 : 0) && freedScopes - frees == (test.allocation ? 1 : 0), "real CoTaskMemFree frees allocations on failure AND zero count");
    }
}

void rejectedAndMissingSessions() {
    struct SessionCase { HRESULT request; HRESULT result; bool body; };
    const SessionCase cases[]{ {E_FAIL, E_FAIL, false}, {S_OK, TF_S_ASYNC, false}, {S_OK, S_OK, false},
        {S_FALSE, S_OK, true}, {S_OK, E_FAIL, true}, {E_FAIL, S_OK, true}, {S_OK, S_FALSE, true} };
    for (const auto &test : cases) {
        Fixture f; f.context->requestResult = test.request; f.context->sessionOverride = test.result; f.context->executeBody = test.body;
        f.service.around_.scopeKnown = f.service.around_.known = true; // stale cache must be cleared first.
        f.run(); f.assertNoPublication("rejected/async/no-body session");
        check(f.context->bodies == (test.body ? 1 : 0) && f.context->requestedFlags == (TF_ES_SYNC | TF_ES_READ), "session fixture records body execution separately from HRESULT claims");
    }
    {
        Fixture f; f.external.noSelection = true; f.run(); f.assertNoPublication("missing selection");
        check(f.context->appReads == 0, "no range means no property request");
    }
    for (int state = 0; state != 3; ++state) {
        Fixture f;
        if (state == 0) f.service.activated_ = false;
        if (state == 1) f.service.threadFocused_ = false;
        f.service.readSurroundings(state == 2 ? nullptr : f.context.Get());
        f.assertNoPublication("inactive/unfocused/null input");
        check(f.context->requests == 0, "invalid initial identity requests no edit session");
    }
}

void reentrantProviders() {
    const char *points[]{"context.GetAppProperty", "property.GetValue", "scope.QI", "scope.GetInputScopes", "scope.Release", "variant.Release", "range.IsEmpty", "adjacent.before", "adjacent.after", "session.after"};
    for (const char *point : points) {
        for (int mutation = 0; mutation != 5; ++mutation) {
            Fixture f; f.scope->values = {IS_URL};
            f.hooks.target = point;
            f.hooks.callback = [&] {
                if (mutation == 0) ++f.service.focusSession_; // same-context blur/refocus
                if (mutation == 1) ++f.service.focusGeneration_;
                if (mutation == 2) ++f.service.activationEpoch_;
                if (mutation == 3) ++f.service.clientId_;
                if (mutation == 4) f.service.threadFocused_ = false;
            };
            f.run();
            const std::string label = std::string(point) + " mutation=" + std::to_string(mutation);
            check(f.hooks.fired, label + " really reenters through SDK COM/dependency boundary");
            f.assertNoPublication(label);
        }
    }
    // Direct output check: outer readSurroundings rejection alone cannot hide a
    // stale write by readInputScope after QI or VariantClear-induced reentry.
    for (const char *point : {"scope.QI", "variant.Release"}) {
        Fixture f; f.scope->values = {IS_PASSWORD};
        wowtype::tsf::TextService::Surroundings found;
        f.hooks.target = point;
        f.hooks.callback = [&] { ++f.service.focusSession_; };
        f.service.readInputScope(f.context->editCookie, f.context.Get(), f.range.Get(), found);
        check(f.hooks.fired && !found.scopeKnown && !found.password && !found.noAutoSpace, std::string(point) + " cannot publish even to direct readInputScope output");
    }
}
} // namespace

int main() {
    const HRESULT initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(initialized)) { std::printf("FAIL CoInitializeEx hr=%ld\n", initialized); return 1; }
    auto spy = makeCom<AllocatorSpy>();
    allocationSpy = spy.Get();
    try {
        validScopesAndNeighbors();
        metadataFailureMatrix();
        rejectedAndMissingSessions();
        reentrantProviders();
    } catch (const std::exception &error) {
        check(false, std::string("unexpected exception: ") + error.what());
    } catch (...) { check(false, "unexpected nonstandard exception"); }
    check(trackedScopes.empty() && allocatedScopes == freedScopes, "every real COM scope allocation freed");
    check(liveObjects == 1 && liveEditSessions == 0, "all SDK provider/carrier/session objects released; only allocator spy remains");
    check(observation == Observation::idle && spyRegistrations > 0 && spyRegistrations == spyRevocations,
          "every scope observer registration was strictly revoked with S_OK");
    // If a regression leaked a scope allocation, release it only AFTER recording
    // failure so allocator-spy teardown is safe and cannot turn the test green.
    while (!trackedScopes.empty()) CoTaskMemFree(*trackedScopes.begin());
    allocationSpy = nullptr;
    spy.Reset();
    check(liveObjects == 0, "no fixture COM object leaks");
    CoUninitialize();
    std::printf("Scope allocator observations: %d registered, %d revoked; %d allocations, %d frees\n", spyRegistrations, spyRevocations, allocatedScopes, freedScopes);
    std::printf("Exact production InputScope COM integration: %d assertions, %d failures\n", assertions, failures);
    return failures ? 1 : 0;
}
