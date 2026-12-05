// Native SDK boundary fixture for VERBATIM materialized production candidate
// lifecycle methods and the real HostCandidateList. No TSF registration, product
// DLL, Rust core, keyboard input, HWND, or SearchHost is used or claimed tested.
// Generate build/candidate-retry-generated.inc using scripts/test-candidate-retry-v5.mjs
// AFTER materialization, BEFORE and AFTER the fix. Both use this same executable source.
// cl /nologo /std:c++17 /EHsc /MT /utf-8 /W4 /DNOMINMAX /DUNICODE /D_UNICODE /Icore/include windows/tests/candidate_retry_com_test.cpp /Fe:build/candidate_retry_com_test.exe /Fo:build/candidate_retry_com_test.obj /link ole32.lib oleaut32.lib uuid.lib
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
#include <msctf.h>
#include <wrl/client.h>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>
#include "../src/tsf/host_candidate_list.h"
#include "../src/tsf/tsf_contract.h"
#include "../src/tsf/tsf_status.h"

using Microsoft::WRL::ComPtr;
namespace {
int failures = 0, assertions = 0, liveObjects = 0;
LONG dllReferences = 0, dllAcquires = 0, dllReleases = 0;
void check(bool pass, const std::string& name) {
    ++assertions;
    if (!pass) ++failures;
    std::printf("%s %s\n", pass ? "ok  " : "FAIL", name.c_str());
}
}
namespace wowtype::tsf {
// Only global utilities and service/external-host boundaries are test plumbing.
void dllAddRef() { InterlockedIncrement(&dllAcquires); InterlockedIncrement(&dllReferences); }
void dllRelease() { InterlockedIncrement(&dllReleases); InterlockedDecrement(&dllReferences); }
LONG dllRefCount() { return dllReferences; }
bool debugLogging() { return false; }
void log(const std::wstring&) {}
std::wstring widen(const std::string& text) {
    if (text.empty()) return {};
    const int bytes = static_cast<int>(text.size());
    const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), bytes, nullptr, 0);
    if (!count) throw std::runtime_error("invalid synthetic UTF-8");
    std::wstring out(static_cast<size_t>(count), L'\0');
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), bytes, out.data(), count) != count)
        throw std::runtime_error("synthetic UTF-8 conversion failed");
    return out;
}
struct WindowBoundary {
    int hides = 0;
    void hide(bool = false) { ++hides; }
};
class TextService {
public:
    bool activated_ = true, threadFocused_ = true;
    bool hostConversionPage_ = true, popupRestorePending_ = false, uiElementOnly_ = true;
    uint64_t activationEpoch_ = 7, focusGeneration_ = 11, focusSession_ = 13, popupRevision_ = 17;
    ComPtr<ITfThreadMgr> threadMgr_;
    ComPtr<ITfContext> focusContext_;
    std::optional<CandidatePage> page_;
    struct QueueBoundary { bool blocked = false; bool empty() const { return !blocked; } } editQueue_;
    std::unique_ptr<WindowBoundary> window_ = std::make_unique<WindowBoundary>();
    ComPtr<HostCandidateList> hostCandidates_;
    ComPtr<ITfUIElementMgr> hostCandidateManager_;
    ComPtr<ITfContext> hostCandidateContext_;
    struct HostAction { HostCandidateAction kind; UINT index; FocusReadIdentity focus; uint64_t revision; };
    std::optional<HostAction> hostAction_;
    uint64_t lastHostActionRevision_ = 0;
    DWORD hostCandidateId_ = 0;
    uint64_t hostCandidateEpoch_ = 0, hostCandidateFocus_ = 0, hostCandidateRevision_ = 0;
    uint64_t hostCandidateFailedRevision_ = 0;
    bool hostVisibilityDirty_ = false;
    // Declared in BOTH red/green shells: old extracted methods simply never use
    // these fields. Regression evidence comes from SDK calls/snapshots, not a
    // compile failure caused by a new field or replacement candidate algorithm.
    bool hostCandidateNotifyPending_ = false;
    bool hostCandidateNotifyRetryUsed_ = false;
    uint64_t hostCandidateNotifySerial_ = 0;
    int deferredRequests = 0, popupRequests = 0;
    void scheduleDeferred() { ++deferredRequests; } // Count only; never auto-recurse.
    void requestPopup(bool) { ++popupRequests; }
    void endHostCandidates();
    bool nativeCandidatesAllowed() const;
    void syncHostCandidates();
};
#include "../../build/candidate-retry-generated.inc"
} // namespace wowtype::tsf

namespace {
using wowtype::CandidatePage;
using wowtype::tsf::HostCandidateList;
using wowtype::tsf::TextService;

struct Counted {
    LONG refs = 1;
    Counted() { ++liveObjects; }
    virtual ~Counted() { --liveObjects; }
    ULONG retain() { return static_cast<ULONG>(InterlockedIncrement(&refs)); }
    ULONG drop() { const ULONG n = static_cast<ULONG>(InterlockedDecrement(&refs)); if (!n) delete this; return n; }
};
template<class Interface> class ComObject : public Interface, public Counted {
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (iid != __uuidof(IUnknown) && iid != __uuidof(Interface)) return E_NOINTERFACE;
        *out = static_cast<Interface*>(this); AddRef(); return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return retain(); }
    ULONG STDMETHODCALLTYPE Release() override { return drop(); }
};
template<class T, class... Args> ComPtr<T> makeCom(Args&&... args) {
    ComPtr<T> value; value.Attach(new T(std::forward<Args>(args)...)); return value;
}
class Document final : public ComObject<ITfDocumentMgr> {
public:
    HRESULT STDMETHODCALLTYPE CreateContext(TfClientId, DWORD, IUnknown*, ITfContext**, TfEditCookie*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Push(ITfContext*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Pop(DWORD) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetTop(ITfContext**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetBase(ITfContext**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE EnumContexts(IEnumTfContexts**) override { return E_NOTIMPL; }
};
class Context final : public ComObject<ITfContext> {
    ComPtr<ITfDocumentMgr> document_;
public:
    explicit Context(ITfDocumentMgr* document) : document_(document) {}
    HRESULT STDMETHODCALLTYPE GetDocumentMgr(ITfDocumentMgr** out) override {
        if (!out) return E_POINTER;
        return document_.CopyTo(out);
    }
    HRESULT STDMETHODCALLTYPE RequestEditSession(TfClientId, ITfEditSession*, DWORD, HRESULT*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE InWriteSession(TfClientId, BOOL*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetSelection(TfEditCookie, ULONG, ULONG, TF_SELECTION*, ULONG*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetSelection(TfEditCookie, ULONG, const TF_SELECTION*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetStart(TfEditCookie, ITfRange**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetEnd(TfEditCookie, ITfRange**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetActiveView(ITfContextView**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE EnumViews(IEnumTfContextViews**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetStatus(TF_STATUS*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetProperty(REFGUID, ITfProperty**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetAppProperty(REFGUID, ITfReadOnlyProperty**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE TrackProperties(const GUID**, ULONG, const GUID**, ULONG, ITfReadOnlyProperty**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE EnumProperties(IEnumTfProperties**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE CreateRangeBackup(TfEditCookie, ITfRange*, ITfRangeBackup**) override { return E_NOTIMPL; }
};
struct Notification {
    DWORD id = 0;
    HRESULT result = E_FAIL;
    std::vector<std::wstring> strings;
};
class Manager final : public ITfThreadMgr, public ITfUIElementMgr, public Counted {
    DWORD nextId_ = 1;
    std::map<DWORD, ComPtr<ITfUIElement>> elements_;
public:
    BOOL beginShow = FALSE;
    HRESULT updateResult = S_OK;
    int begins = 0, ends = 0;
    std::vector<Notification> notifications;
    std::function<void(DWORD)> onUpdate;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (iid == __uuidof(IUnknown) || iid == __uuidof(ITfThreadMgr)) *out = static_cast<ITfThreadMgr*>(this);
        else if (iid == __uuidof(ITfUIElementMgr)) *out = static_cast<ITfUIElementMgr*>(this);
        else return E_NOINTERFACE;
        AddRef(); return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return retain(); }
    ULONG STDMETHODCALLTYPE Release() override { return drop(); }
    HRESULT STDMETHODCALLTYPE BeginUIElement(ITfUIElement* element, BOOL* show, DWORD* id) override {
        if (!element || !show || !id) return E_POINTER;
        ++begins;
        *show = beginShow; *id = nextId_++;
        elements_.emplace(*id, ComPtr<ITfUIElement>(element));
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE UpdateUIElement(DWORD id) override {
        const auto found = elements_.find(id);
        if (found == elements_.end()) { check(false, "Update targets a live registered element"); return E_INVALIDARG; }
        auto retained = found->second;
        // Capture before callbacks: nested Update failures MUST NOT turn the
        // outer success into failure and accidentally hide a stale-ACK defect.
        const HRESULT result = updateResult;
        Notification observed; observed.id = id; observed.result = result;
        ComPtr<ITfCandidateListUIElement> candidate;
        if (retained.As(&candidate) != S_OK || !candidate) throw std::runtime_error("missing real candidate interface");
        UINT count = 0;
        if (candidate->GetCount(&count) != S_OK || count > 64) throw std::runtime_error("invalid synthetic candidate count");
        for (UINT index = 0; index < count; ++index) {
            BSTR text = nullptr;
            const HRESULT hr = candidate->GetString(index, &text);
            if (hr != S_OK || !text) { SysFreeString(text); throw std::runtime_error("candidate BSTR read failed"); }
            observed.strings.emplace_back(text, SysStringLen(text));
            SysFreeString(text);
        }
        notifications.push_back(std::move(observed));
        auto callback = std::exchange(onUpdate, {});
        if (callback) callback(id);
        return result;
    }
    HRESULT STDMETHODCALLTYPE EndUIElement(DWORD id) override {
        ++ends;
        return elements_.erase(id) ? S_OK : S_FALSE;
    }
    HRESULT STDMETHODCALLTYPE GetUIElement(DWORD id, ITfUIElement** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        const auto found = elements_.find(id);
        return found == elements_.end() ? E_INVALIDARG : found->second.CopyTo(out);
    }
    HRESULT STDMETHODCALLTYPE EnumUIElements(IEnumTfUIElements**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Activate(TfClientId*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Deactivate() override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE CreateDocumentMgr(ITfDocumentMgr**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE EnumDocumentMgrs(IEnumTfDocumentMgrs**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetFocus(ITfDocumentMgr**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetFocus(ITfDocumentMgr*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE AssociateFocus(HWND, ITfDocumentMgr*, ITfDocumentMgr**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE IsThreadFocus(BOOL*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetFunctionProvider(REFCLSID, ITfFunctionProvider**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE EnumFunctionProviders(IEnumTfFunctionProviders**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetGlobalCompartment(ITfCompartmentMgr**) override { return E_NOTIMPL; }
};
CandidatePage page(const char* word) {
    CandidatePage value; value.texts = {word, std::string(word) + "-second"}; value.cursor = 0; value.labels = true; return value;
}
struct Fixture {
    ComPtr<Document> document = makeCom<Document>();
    ComPtr<Context> context = makeCom<Context>(document.Get());
    ComPtr<Manager> manager = makeCom<Manager>();
    TextService service;
    Fixture() {
        service.threadMgr_ = static_cast<ITfThreadMgr*>(manager.Get());
        service.focusContext_ = context.Get(); service.page_ = page("alpha");
    }
    ~Fixture() { manager->onUpdate = {}; service.endHostCandidates(); }
    void run() { service.syncHostCandidates(); }
    size_t updates() const { return manager->notifications.size(); }
    void setPage(const char* word, bool bumpRevision = true) {
        service.page_ = page(word); if (bumpRevision) ++service.popupRevision_;
    }
    bool lastIs(const char* word) const {
        return !manager->notifications.empty() && manager->notifications.back().strings ==
            std::vector<std::wstring>{wowtype::tsf::widen(word), wowtype::tsf::widen(std::string(word) + "-second")};
    }
};
void initialFailureRetries() {
    Fixture f;
    f.manager->updateResult = E_FAIL; f.run();
    check(f.manager->begins == 1 && f.updates() == 1 && f.lastIs("alpha"), "initial Begin(FALSE) exposes actual snapshot and attempts Update");
    const int scheduled = f.service.deferredRequests;
    check(scheduled == 1, "first notification failure schedules one bounded deferred retry");
    f.run();
    check(f.updates() == 2 && f.manager->begins == 1, "unchanged snapshot retries failed first Update without another Begin");
    check(f.service.deferredRequests == scheduled, "second failure does not schedule an automatic hotloop");
    f.run();
    check(f.updates() == 3 && f.service.deferredRequests == scheduled, "external stable sync can retry without rearming automatic retries");
    f.manager->updateResult = S_OK; f.run();
    check(f.updates() == 4 && f.lastIs("alpha"), "successful retry acknowledges the unchanged first snapshot");
    f.run(); f.run();
    check(f.updates() == 4, "acknowledged unchanged snapshot causes no duplicate notifications");
}
void changedSnapshotFailureRetries() {
    Fixture f; f.run();
    f.setPage("bravo"); f.manager->updateResult = E_FAIL; f.run();
    check(f.updates() == 2 && f.lastIs("bravo"), "changed snapshot is notified before failure");
    const int scheduled = f.service.deferredRequests;
    f.run();
    check(f.updates() == 3 && f.lastIs("bravo"), "identical page retries failed changed-snapshot Update");
    check(f.service.deferredRequests == scheduled, "changed snapshot failure has bounded automatic scheduling");
    f.manager->updateResult = S_OK; f.run();
    check(f.updates() == 4 && f.lastIs("bravo"), "changed snapshot retry reaches success");
    f.run(); check(f.updates() == 4, "successful changed snapshot is not notified twice");
}
void latestSnapshotWins() {
    Fixture f; f.run();
    f.setPage("bravo"); f.manager->updateResult = E_FAIL; f.run();
    f.setPage("charlie"); f.manager->updateResult = S_OK; f.run();
    check(f.updates() == 3 && f.lastIs("charlie"), "newest page replaces failed older snapshot instead of replaying stale data");
    f.run(); check(f.updates() == 3, "latest success settles pending notification");
    f.setPage("delta", false); f.run();
    check(f.updates() == 4 && f.lastIs("delta"), "same-revision new page is detected by actual snapshot replacement");
    f.run(); check(f.updates() == 4, "same-revision acknowledged page remains stable");
}
void nativePresentationDoesNotDuplicate() {
    Fixture f; f.manager->beginShow = TRUE; f.run();
    check(f.manager->begins == 1 && f.updates() == 0 && f.service.nativeCandidatesAllowed(), "Begin(TRUE) keeps native route without inventing host notification");
    f.run(); check(f.updates() == 0, "stable native presentation does not send host Update");
    auto element = f.service.hostCandidates_;
    check(element && element->Show(FALSE) == S_OK, "real candidate Show(FALSE) switches to host presentation");
    f.run(); check(f.updates() == 1 && f.lastIs("alpha"), "native-to-host transition notifies current snapshot");
    f.run(); check(f.updates() == 1, "successful visibility notification is acknowledged once");
}
void reentrantReplacement(int transition) {
    Fixture f;
    DWORD firstId = 0, replacementId = 0;
    const std::string label = transition == 0 ? "replace element" : transition == 1 ? "focus loss and return" : "deactivated and reactivated state";
    f.manager->onUpdate = [&](DWORD id) {
        firstId = id;
        auto retainedOld = f.service.hostCandidates_;
        if (transition == 0) {
            f.service.endHostCandidates();
        } else {
            if (transition == 1) f.service.threadFocused_ = false; else f.service.activated_ = false;
            f.run(); // Actual inactive-page production branch ends/disconnects.
            if (transition == 1) { f.service.threadFocused_ = true; ++f.service.focusGeneration_; }
            else { f.service.activated_ = true; ++f.service.activationEpoch_; }
        }
        check(retainedOld && retainedOld->Show(FALSE) == S_FALSE, label + " disconnects old retained callbacks");
        f.setPage("replacement", false);
        f.manager->updateResult = E_FAIL;
        f.run(); // New element gets a failed notification while old call is pending.
        replacementId = f.service.hostCandidateId_;
    };
    f.run(); // Outer Update returns captured S_OK AFTER the nested failure.
    check(firstId && replacementId && firstId != replacementId && f.manager->begins == 2 && f.manager->ends == 1,
          label + " installs a distinct live element during successful old Update");
    check(f.updates() == 2 && f.lastIs("replacement"), label + " nested new snapshot notification fails");
    f.run();
    check(f.updates() == 3 && f.manager->notifications.back().id == replacementId && f.lastIs("replacement"),
          label + " stale outer success cannot acknowledge new element failure");
    f.manager->updateResult = S_OK; f.run(); f.run();
    check(f.updates() == 4 && f.manager->notifications.back().id == replacementId, label + " only current success settles notification");
}
void reentrantSameRevisionData(bool nested) {
    Fixture f;
    f.manager->onUpdate = [&](DWORD) {
        f.setPage("newest", false); // No revision bump: compare actual payload too.
        if (nested) { f.manager->updateResult = E_FAIL; f.run(); }
    };
    f.run();
    if (nested) {
        check(f.updates() == 2 && f.lastIs("newest"), "same-revision nested sync notices newly replaced page");
        f.run(); check(f.updates() == 3 && f.lastIs("newest"), "outer success cannot erase newer serial's failed same-revision notification");
        f.manager->updateResult = S_OK; f.run(); f.run();
        check(f.updates() == 4, "same-revision nested notification settles exactly once after success");
    } else {
        check(f.updates() == 1, "raw reentrant page change does not recursively call Update");
        f.run(); check(f.updates() == 2 && f.lastIs("newest"), "next stable sync sends newest same-revision reentrant page");
        f.run(); check(f.updates() == 2, "reentrant payload notification is not duplicated after current success");
    }
}
void reentrantVisibility(bool nested) {
    Fixture f;
    f.manager->onUpdate = [&](DWORD) {
        auto element = f.service.hostCandidates_;
        check(element && element->Show(TRUE) == S_OK && element->Show(FALSE) == S_OK,
              "real Show callbacks change visibility while Update is in flight");
        if (nested) { f.manager->updateResult = E_FAIL; f.run(); }
    };
    f.run();
    if (nested) {
        check(f.updates() == 2, "nested visibility notification can fail during old successful call");
        f.run(); check(f.updates() == 3, "outer success cannot acknowledge newer failed visibility serial");
        f.manager->updateResult = S_OK; f.run(); f.run();
        check(f.updates() == 4, "new visibility notification eventually acknowledges once");
    } else {
        f.run(); check(f.updates() == 2, "in-flight Show callback is not lost by outer successful acknowledgment");
        f.run(); check(f.updates() == 2, "current visibility success is not duplicated");
    }
}
void transientFocusSessionDoesNotAck() {
    Fixture f;
    f.manager->onUpdate = [&](DWORD) {
        // Model only the focus-session identity boundary: all other captured
        // fields and the same live element remain unchanged across this callback.
        ++f.service.focusSession_;
    };
    f.run();
    check(f.updates() == 1 && f.manager->begins == 1, "transient focus session changes during first successful Update");
    f.manager->updateResult = E_FAIL; f.run();
    check(f.updates() == 2, "outer success across a focus-session boundary does not acknowledge pending snapshot");
    const int scheduled = f.service.deferredRequests;
    f.run();
    check(f.updates() == 3 && f.service.deferredRequests == scheduled,
          "focus-session follow-up retries failure without an automatic hotloop");
    f.manager->updateResult = S_OK; f.run(); f.run();
    check(f.updates() == 4, "only success in current focus session acknowledges the snapshot");
}
void nestedSuccessMustNotResurrectDebt() {
    Fixture f;
    f.manager->onUpdate = [&](DWORD) { f.setPage("nested-success", false); f.run(); };
    f.run();
    check(f.updates() == 2 && f.lastIs("nested-success"), "nested newer page can successfully acknowledge before outer call returns");
    f.run(); f.run();
    check(f.updates() == 2, "stale outer completion does not resurrect already-acknowledged newer debt");
}
void endIsIdempotent() {
    Fixture f; f.manager->updateResult = E_FAIL; f.run();
    auto retained = f.service.hostCandidates_;
    f.service.endHostCandidates(); f.service.endHostCandidates();
    check(f.manager->ends == 1 && !f.service.hostCandidates_ && !f.service.hostCandidateManager_ && !f.service.hostCandidateContext_,
          "actual end method releases service ownership and ends each registration once");
    check(retained && retained->Show(TRUE) == S_FALSE && retained->Finalize() == S_FALSE,
          "host-retained ended snapshot cannot call stale service callbacks");
    UINT count = 0;
    check(retained && retained->GetCount(&count) == S_OK && count == 2,
          "ended snapshot remains readable until legitimate host references are released");
}
} // namespace
int main() {
    try {
        initialFailureRetries();
        changedSnapshotFailureRetries();
        latestSnapshotWins();
        nativePresentationDoesNotDuplicate();
        for (int transition = 0; transition < 3; ++transition) reentrantReplacement(transition);
        reentrantSameRevisionData(false); reentrantSameRevisionData(true);
        reentrantVisibility(false); reentrantVisibility(true);
        transientFocusSessionDoesNotAck();
        nestedSuccessMustNotResurrectDebt();
        endIsIdempotent();
    } catch (const std::exception& error) { check(false, std::string("unexpected exception: ") + error.what()); }
    catch (...) { check(false, "unexpected nonstandard exception"); }
    check(liveObjects == 0, "all SDK boundary COM objects release their references");
    check(dllReferences == 0 && dllAcquires == dllReleases && dllAcquires > 0,
          "every actual HostCandidateList releases its DLL lifetime reference");
    std::printf("CANDIDATE_RETRY_SDK_RESULT=%s assertions=%d failures=%d production-functions=verbatim SearchHost=NOT_TESTED\n",
                failures ? "FAIL" : "PASS", assertions, failures);
    return failures ? 1 : 0;
}
