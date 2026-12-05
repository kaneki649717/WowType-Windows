// Runs against the production class and the real Windows SDK COM interfaces.
// No TSF registration, interactive desktop, Rust core, or installed IME is needed.
// From an MSVC developer command prompt at the repository root:
// cl /nologo /std:c++17 /EHsc /MT /utf-8 /W4 /Icore/include windows/tests/host_candidate_list_test.cpp /Fe:host_candidate_list_test.exe /link oleaut32.lib
// host_candidate_list_test.exe
// Optional red witness against the pre-fix header only:
// host_candidate_list_test.exe --expect-legacy
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif

#include "../src/tsf/host_candidate_list.h"

#include <cstdio>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
LONG dllReferences = 0;
LONG dllAcquires = 0;
LONG dllReleases = 0;
bool dllUnderflow = false;
int failures = 0;
int assertions = 0;
}

// Only process-global utilities are stubbed. Candidate behavior is never copied
// into a fake implementation: every assertion calls host_candidate_list.h.
namespace wowtype::tsf {
void dllAddRef() {
    InterlockedIncrement(&dllAcquires);
    InterlockedIncrement(&dllReferences);
}
void dllRelease() {
    InterlockedIncrement(&dllReleases);
    if (InterlockedDecrement(&dllReferences) < 0) dllUnderflow = true;
}
LONG dllRefCount() { return dllReferences; }
std::wstring widen(const std::string &utf8) {
    if (utf8.empty()) return {};
    const int size = static_cast<int>(utf8.size());
    const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                                          utf8.data(), size, nullptr, 0);
    if (!length) throw std::runtime_error("invalid test UTF-8");
    std::wstring result(static_cast<size_t>(length), L'\0');
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(), size,
                            result.data(), length) != length) {
        throw std::runtime_error("test UTF-8 conversion failed");
    }
    return result;
}
} // namespace wowtype::tsf

using Microsoft::WRL::ComPtr;
using wowtype::CandidatePage;
using wowtype::tsf::HostCandidateAction;
using wowtype::tsf::HostCandidateList;

namespace {
// SDK GUID value, kept inline so this test needs no GUID data-import library.
constexpr GUID searchStyle{0xe6d1bd11, 0x82f7, 0x4903,
                           {0xae, 0x21, 0x1a, 0x63, 0x97, 0xcd, 0xe2, 0xeb}};
constexpr GUID unsupportedStyle{0x59132fed, 0x9cc7, 0x47eb,
                                {0x90, 0x52, 0x63, 0x91, 0x75, 0x44, 0x38, 0xa1}};

void check(bool passed, const std::string &name) {
    ++assertions;
    std::printf("%s %s\n", passed ? "ok  " : "FAIL", name.c_str());
    if (!passed) ++failures;
}

void expectHr(HRESULT actual, HRESULT expected, const std::string &name) {
    check(actual == expected, name);
    if (actual != expected) {
        std::printf("     HRESULT actual=0x%08lX expected=0x%08lX\n",
                    static_cast<unsigned long>(actual), static_cast<unsigned long>(expected));
    }
}

ComPtr<HostCandidateList> makeList() {
    ComPtr<HostCandidateList> list;
    list.Attach(new HostCandidateList(nullptr));
    return list;
}

template <typename Interface>
ComPtr<Interface> query(HostCandidateList *list, const char *name) {
    ComPtr<Interface> result;
    expectHr(list->QueryInterface(__uuidof(Interface),
                                  reinterpret_cast<void **>(result.GetAddressOf())), S_OK, name);
    check(result.Get() != nullptr, std::string(name) + " supplies a pointer");
    return result;
}

CandidatePage samplePage() {
    CandidatePage page;
    page.texts = {u8"\u4F60\u597D", u8"\U0001F60A", std::string("left\0right", 10), "tail"};
    page.cursor = 1;
    page.labels = true;
    return page;
}

void expectShown(HostCandidateList *list, bool expected, const std::string &name) {
    BOOL shown = expected ? FALSE : TRUE;
    expectHr(list->IsShown(&shown), S_OK, name + " IsShown succeeds");
    check((shown != FALSE) == expected, name + " reports actual visibility");
}

void comIdentityAndLifetime() {
    auto owner = makeList();
    auto *list = owner.Get();
    check(dllReferences == 1, "one candidate snapshot holds one DLL reference");
    check(list->AddRef() == 2, "AddRef increments the actual COM object count");
    check(list->Release() == 1, "Release preserves the original owning reference");
    expectHr(list->QueryInterface(__uuidof(IUnknown), nullptr), E_POINTER, "QI rejects null output");
    void *unsupported = reinterpret_cast<void *>(static_cast<ULONG_PTR>(1));
    expectHr(list->QueryInterface(unsupportedStyle, &unsupported), E_NOINTERFACE,
             "QI rejects an unsupported interface");
    check(unsupported == nullptr, "failed QI clears its output");

    auto unknown = query<IUnknown>(list, "QI IUnknown");
    auto ui = query<ITfUIElement>(list, "QI ITfUIElement");
    auto candidates = query<ITfCandidateListUIElement>(list, "QI ITfCandidateListUIElement");
    auto behavior = query<ITfCandidateListUIElementBehavior>(list, "QI candidate behavior");
    auto integration = query<ITfIntegratableCandidateListUIElement>(list, "QI integration interface");
    if (!unknown || !ui || !candidates || !behavior || !integration) return;

    ComPtr<IUnknown> fromUi;
    ComPtr<IUnknown> fromCandidates;
    ComPtr<IUnknown> fromBehavior;
    ComPtr<IUnknown> fromIntegration;
    expectHr(ui.As(&fromUi), S_OK, "UI interface queries canonical IUnknown");
    expectHr(candidates.As(&fromCandidates), S_OK, "candidate interface queries canonical IUnknown");
    expectHr(behavior.As(&fromBehavior), S_OK, "behavior interface queries canonical IUnknown");
    expectHr(integration.As(&fromIntegration), S_OK, "second COM base queries canonical IUnknown");
    check(unknown.Get() == fromUi.Get() && unknown.Get() == fromCandidates.Get() &&
          unknown.Get() == fromBehavior.Get() && unknown.Get() == fromIntegration.Get(),
          "all interfaces share canonical COM identity across multiple inheritance");

    BSTR description = nullptr;
    expectHr(ui->GetDescription(&description), S_OK, "description is a real allocated BSTR");
    check(description && std::wstring(description, SysStringLen(description)) == L"WowType candidates",
          "description has the expected value");
    SysFreeString(description);
    GUID first{};
    GUID second{};
    expectHr(ui->GetGUID(&first), S_OK, "UI GUID can be read");
    expectHr(ui->GetGUID(&second), S_OK, "UI GUID can be read again");
    check(first == second && first != GUID{}, "UI GUID is stable and nonzero");
    ITfDocumentMgr *document = reinterpret_cast<ITfDocumentMgr *>(static_cast<ULONG_PTR>(1));
    expectHr(candidates->GetDocumentMgr(&document), S_OK, "null document snapshot is readable");
    check(document == nullptr, "null document snapshot does not invent a COM owner");

    owner.Reset();
    check(dllReferences == 1, "queried interfaces keep the object alive after owner Release");
    unknown.Reset();
    ui.Reset();
    candidates.Reset();
    behavior.Reset();
    integration.Reset();
    fromUi.Reset();
    fromCandidates.Reset();
    fromBehavior.Reset();
    check(dllReferences == 1, "last retained interface still pins the DLL");
    fromIntegration.Reset();
    check(dllReferences == 0, "last COM Release destroys the snapshot and releases the DLL");
}

void negotiationAndVisibility() {
    // BeginUIElement's returned pbShow is authoritative when negotiation ends.
    // An earlier Show call during negotiation cannot overrule that return value.
    // SetIntegrationStyle is a capability/interaction choice, not a hide request.
    // https://learn.microsoft.com/windows/win32/api/msctf/nf-msctf-itfuielementmgr-beginuielement
    for (int integrated = 0; integrated != 2; ++integrated) {
        for (int earlyShow = -1; earlyShow != 2; ++earlyShow) {
            for (int begin = 0; begin != 2; ++begin) {
                const std::string name = "negotiation integrated=" + std::to_string(integrated) +
                    " earlyShow=" + std::to_string(earlyShow) + " begin=" + std::to_string(begin);
                auto list = makeList();
                if (integrated) {
                    expectHr(list->SetIntegrationStyle(searchStyle), S_OK, name + " accepts Search style");
                }
                if (earlyShow >= 0) {
                    expectHr(list->Show(earlyShow ? TRUE : FALSE), S_OK, name + " early Show succeeds");
                }
                list->beginChoice(begin ? TRUE : FALSE);
                check(list->nativeAllowed() == (begin != 0), name + " final Begin choice wins");
                expectShown(list.Get(), false, name + " before native window is visible");
                list->nativeVisible(true);
                expectShown(list.Get(), begin != 0, name + " with native visibility recorded");

                int changes = 0;
                list->onShowChanged = [&] { ++changes; };
                expectHr(list->Show(begin ? FALSE : TRUE), S_OK, name + " later Show reverses choice");
                check(list->nativeAllowed() == (begin == 0) && changes == 1,
                      name + " later Show changes permission once");
                expectShown(list.Get(), begin == 0, name + " after later Show");
                expectHr(list->Show(begin ? FALSE : TRUE), S_OK, name + " repeated Show succeeds");
                check(changes == 1, name + " repeated Show does not re-notify");
                expectHr(list->Show(begin ? TRUE : FALSE), S_OK, name + " Show restores choice");
                check(list->nativeAllowed() == (begin != 0) && changes == 2,
                      name + " explicit Show can restore either permission");

                expectHr(list->SetIntegrationStyle(searchStyle), S_OK, name + " accepts late Search style");
                check(list->nativeAllowed() == (begin != 0), name + " integration does not change visibility permission");
                expectHr(list->SetIntegrationStyle(unsupportedStyle), E_NOTIMPL, name + " rejects unknown style");
                check(list->nativeAllowed() == (begin != 0), name + " unknown style cannot change permission");
                list->nativeVisible(false);
                expectShown(list.Get(), false, name + " after the native window hides");
                list->disconnect();
                check(!list->nativeAllowed(), name + " disconnected snapshots cannot display native UI");
            }
        }
    }
}

void candidateSnapshotAndPointers() {
    auto list = makeList();
    UINT count = 99;
    UINT selection = 99;
    expectHr(list->GetCount(&count), S_OK, "empty snapshot reports its count");
    check(count == 0, "empty snapshot has no candidates");
    expectHr(list->GetSelection(&selection), S_FALSE, "empty snapshot has no selection");
    check(selection == 0, "absent selection clears the output");
    expectHr(list->Finalize(), S_FALSE, "empty snapshot cannot finalize a candidate");

    auto page = samplePage();
    check(list->replace(page), "new UTF-8 candidate snapshot reports a change");
    check(!list->replace(page), "identical snapshot reports no change");
    expectHr(list->GetCount(&count), S_OK, "candidate count can be read");
    check(count == 4, "candidate count matches the snapshot");
    expectHr(list->GetSelection(&selection), S_OK, "composer selection can be read");
    check(selection == 1, "composer cursor is the initial selection");
    const std::vector<std::wstring> expected{
        L"\u4F60\u597D", L"\U0001F60A", std::wstring(L"left\0right", 10), L"tail"};
    for (UINT index = 0; index != static_cast<UINT>(expected.size()); ++index) {
        BSTR text = nullptr;
        expectHr(list->GetString(index, &text), S_OK, "GetString allocates a UTF-16 BSTR");
        check(text && std::wstring(text, SysStringLen(text)) == expected[index],
              "BSTR preserves Chinese, surrogate pairs, and embedded NUL by length");
        SysFreeString(text);
    }
    BSTR invalid = reinterpret_cast<BSTR>(static_cast<ULONG_PTR>(1));
    expectHr(list->GetString(count, &invalid), E_INVALIDARG, "out-of-range candidate string is rejected");
    check(invalid == nullptr, "invalid string request clears the output");
    expectHr(list->SetSelection(3), S_OK, "host can move selection within snapshot");
    check(!list->replace(page), "unchanged composer page does not erase host selection");
    expectHr(list->GetSelection(&selection), S_OK, "host selection remains readable");
    check(selection == 3, "host selection survives an unchanged composer cursor");
    page.labels = false;
    check(list->replace(page), "candidate-number change is detected");
    BOOL numbers = TRUE;
    expectHr(list->ShowCandidateNumbers(&numbers), S_OK, "candidate-number visibility can be read");
    check(numbers == FALSE, "candidate-number visibility follows page labels");
    expectHr(list->GetSelection(&selection), S_OK, "selection survives labels-only update");
    check(selection == 3, "labels-only update preserves host selection");
    page.cursor = 2;
    check(list->replace(page), "composer cursor change is detected");
    expectHr(list->GetSelection(&selection), S_OK, "updated composer selection can be read");
    check(selection == 2, "changed composer cursor updates the host snapshot selection");
    page.cursor = -1;
    list->replace(page);
    expectHr(list->GetSelection(&selection), S_FALSE, "negative composer cursor has no selection");
    check(selection == 0, "negative composer cursor is never exposed as unsigned index");

    DWORD flags = 0;
    expectHr(list->GetUpdatedFlags(&flags), S_OK, "update flags can be read");
    const DWORD expectedFlags = TF_CLUIE_DOCUMENTMGR | TF_CLUIE_COUNT | TF_CLUIE_SELECTION |
                                TF_CLUIE_STRING | TF_CLUIE_PAGEINDEX | TF_CLUIE_CURRENTPAGE;
    check(flags == expectedFlags, "snapshot publishes every supported candidate field");
    TfIntegratableCandidateListSelectionStyle style = STYLE_IMPLIED_SELECTION;
    expectHr(list->GetSelectionStyle(&style), S_OK, "selection style can be read");
    check(style == STYLE_ACTIVE_SELECTION, "host selection is active");
    BOOL eaten = TRUE;
    expectHr(list->OnKeyDown(VK_DOWN, 1, &eaten), S_OK, "integration key hook is callable");
    check(eaten == FALSE, "integration hook does not duplicate the regular TSF key sink");

    expectHr(list->GetDescription(nullptr), E_POINTER, "description rejects null output");
    expectHr(list->GetGUID(nullptr), E_POINTER, "GUID rejects null output");
    expectHr(list->IsShown(nullptr), E_POINTER, "IsShown rejects null output");
    expectHr(list->GetUpdatedFlags(nullptr), E_POINTER, "flags reject null output");
    expectHr(list->GetDocumentMgr(nullptr), E_POINTER, "document rejects null output");
    expectHr(list->GetCount(nullptr), E_POINTER, "count rejects null output");
    expectHr(list->GetSelection(nullptr), E_POINTER, "selection rejects null output");
    expectHr(list->GetString(0, nullptr), E_POINTER, "string rejects null output");
    expectHr(list->GetCurrentPage(nullptr), E_POINTER, "current page rejects null output");
    expectHr(list->GetSelectionStyle(nullptr), E_POINTER, "selection style rejects null output");
    expectHr(list->OnKeyDown(0, 0, nullptr), E_POINTER, "key hook rejects null output");
    expectHr(list->ShowCandidateNumbers(nullptr), E_POINTER, "number visibility rejects null output");
}

void pageBoundaries() {
    auto list = makeList();
    UINT count = 99;
    expectHr(list->GetPageIndex(nullptr, 0, &count), S_OK, "empty page-count query succeeds");
    check(count == 0, "empty candidate snapshot has no pages");
    UINT zero[] = {0};
    expectHr(list->SetPageIndex(zero, 1), E_INVALIDARG, "empty candidate snapshot rejects page zero");
    auto page = samplePage();
    list->replace(page);
    expectHr(list->GetPageIndex(nullptr, 0, &count), S_OK, "page count supports a zero-capacity query");
    check(count == 1, "nonempty snapshot defaults to one page");
    UINT starts[] = {0, 2, 3};
    expectHr(list->SetPageIndex(starts, 3), S_OK, "valid sorted page starts are accepted");
    expectHr(list->GetPageIndex(nullptr, 0, &count), S_OK, "custom page count supports a size query");
    check(count == 3, "size query reports the full required page count");
    UINT buffer[] = {99, 99, 99, 99};
    expectHr(list->GetPageIndex(buffer, 1, &count), S_OK, "current API returns S_OK for a short page buffer");
    check(count == 3 && buffer[0] == 0 && buffer[1] == 99 && buffer[3] == 99,
          "short page buffer reports total count and never writes past capacity");
    expectHr(list->GetPageIndex(buffer, 4, &count), S_OK, "full page buffer can be read");
    check(count == 3 && buffer[0] == 0 && buffer[1] == 2 && buffer[2] == 3 && buffer[3] == 99,
          "full page copy preserves all starts and its trailing guard");
    for (UINT index = 0; index != 4; ++index) {
        expectHr(list->SetSelection(index), S_OK, "page-boundary selection succeeds");
        UINT current = 99;
        expectHr(list->GetCurrentPage(&current), S_OK, "page containing selection can be read");
        check(current == (index < 2 ? 0u : index - 1), "current page changes exactly at the configured boundary");
    }
    UINT badFirst[] = {1};
    UINT duplicate[] = {0, 2, 2};
    UINT descending[] = {0, 3, 2};
    UINT pastEnd[] = {0, 4};
    UINT tooMany[] = {0, 1, 2, 3, 4};
    expectHr(list->SetPageIndex(badFirst, 1), E_INVALIDARG, "first page must start at zero");
    expectHr(list->SetPageIndex(duplicate, 3), E_INVALIDARG, "duplicate page starts are rejected");
    expectHr(list->SetPageIndex(descending, 3), E_INVALIDARG, "descending page starts are rejected");
    expectHr(list->SetPageIndex(pastEnd, 2), E_INVALIDARG, "page start cannot equal candidate count");
    expectHr(list->SetPageIndex(tooMany, 5), E_INVALIDARG, "page count cannot exceed candidate count");
    expectHr(list->SetPageIndex(nullptr, 1), E_POINTER, "nonzero page count requires an input buffer");
    expectHr(list->GetPageIndex(nullptr, 1, &count), E_POINTER, "nonzero page capacity requires an output buffer");
    expectHr(list->GetPageIndex(buffer, 4, nullptr), E_POINTER, "page query requires an output count");
    expectHr(list->GetPageIndex(buffer, 4, &count), S_OK, "page table remains readable after invalid updates");
    check(count == 3 && buffer[0] == 0 && buffer[1] == 2 && buffer[2] == 3,
          "invalid page updates preserve the previous complete table");
    check(!list->replace(page), "unchanged candidate strings do not reset host pagination");
    expectHr(list->GetPageIndex(nullptr, 0, &count), S_OK, "preserved page count can be read");
    check(count == 3, "host pagination survives identical snapshot refresh");
    page.texts[0] = "replacement";
    check(list->replace(page), "changed candidate strings replace the snapshot");
    expectHr(list->GetPageIndex(nullptr, 0, &count), S_OK, "page count after string replacement is readable");
    check(count == 1, "changed strings invalidate the host page table");
    expectHr(list->SetPageIndex(starts, 3), S_OK, "custom pages can be restored");
    expectHr(list->SetPageIndex(nullptr, 0), S_OK, "zero pages clears pagination without dereferencing null");
    expectHr(list->GetPageIndex(nullptr, 0, &count), S_OK, "page count after reset is readable");
    check(count == 1, "cleared pagination returns to the one-page default");
}

void actionsAndDisconnect() {
    auto list = makeList();
    list->replace(samplePage());
    list->beginChoice(FALSE); // UI-less hosts must still be able to select/commit.
    std::vector<std::pair<HostCandidateAction, UINT>> actions;
    bool accept = true;
    list->onAction = [&](HostCandidateAction action, UINT index) {
        actions.emplace_back(action, index);
        return accept;
    };
    expectHr(list->SetSelection(2), S_OK, "hidden native UI still accepts host selection");
    check(actions.empty(), "moving selection alone does not commit text");
    expectHr(list->SetSelection(4), E_INVALIDARG, "selection cannot equal candidate count");
    expectHr(list->SetSelection((std::numeric_limits<UINT>::max)()), E_INVALIDARG,
             "large unsigned selection is rejected before narrowing");
    UINT selection = 0;
    expectHr(list->GetSelection(&selection), S_OK, "selection after invalid request can be read");
    check(selection == 2, "invalid selection leaves the valid selection unchanged");
    expectHr(list->Finalize(), S_OK, "host finalizes its selected candidate");
    expectHr(list->Abort(), S_OK, "host abort is forwarded");
    expectHr(list->FinalizeExactCompositionString(), S_OK, "host can commit the exact reading");
    check(actions.size() == 3 && actions[0] == std::make_pair(HostCandidateAction::Select, 2u) &&
          actions[1] == std::make_pair(HostCandidateAction::Abort, 0u) &&
          actions[2] == std::make_pair(HostCandidateAction::CommitReading, 0u),
          "host callbacks preserve action type, selected index, and ordering");
    accept = false;
    expectHr(list->Finalize(), S_FALSE, "rejected host action is reported as S_FALSE");
    list->onAction = {};
    expectHr(list->Abort(), S_FALSE, "missing action callback is safely ignored");
    int staleActions = 0;
    int staleShows = 0;
    list->onAction = [&](HostCandidateAction, UINT) { ++staleActions; return true; };
    list->onShowChanged = [&] { ++staleShows; };
    auto retained = query<ITfCandidateListUIElementBehavior>(list.Get(), "host retains candidate snapshot");
    if (!retained) return;
    list->nativeVisible(true);
    list->disconnect();
    list->disconnect();
    check(!list->onAction && !list->onShowChanged, "disconnect clears both callbacks and is idempotent");
    check(!list->nativeAllowed(), "disconnect removes native display permission");
    list->nativeVisible(true);
    expectShown(list.Get(), false, "disconnected native visibility cannot resurrect a snapshot");
    expectHr(list->Show(TRUE), S_FALSE, "disconnected Show(TRUE) is ignored");
    expectHr(list->Show(FALSE), S_FALSE, "disconnected Show(FALSE) is ignored");
    expectHr(list->SetSelection(0), S_FALSE, "disconnected selection cannot act on the service");
    expectHr(list->Finalize(), S_FALSE, "disconnected finalize cannot call stale service callbacks");
    expectHr(list->Abort(), S_FALSE, "disconnected abort cannot call stale service callbacks");
    expectHr(list->FinalizeExactCompositionString(), S_FALSE, "disconnected exact commit is ignored");
    expectHr(list->SetIntegrationStyle(searchStyle), S_FALSE, "disconnected integration request is ignored");
    check(staleActions == 0 && staleShows == 0, "no callbacks run after disconnect");
    list.Reset();
    check(dllReferences == 1, "host-retained disconnected snapshot remains alive");
    UINT count = 0;
    expectHr(retained->GetCount(&count), S_OK, "host can read snapshot after service ownership ends");
    check(count == 4, "disconnect keeps candidate data available until the final host Release");
    retained.Reset();
    check(dllReferences == 0, "retained disconnected snapshot eventually releases the DLL");
}

void legacyRegressionWitnesses() {
    // This mode is intentionally a narrow pre-fix witness, not a passing full suite.
    // It must FAIL on a repaired header, while the normal invocation must PASS.
    {
        auto list = makeList();
        list->beginChoice(TRUE);
        expectHr(list->SetIntegrationStyle(searchStyle), S_OK, "legacy witness accepts Search style");
        list->nativeVisible(true);
        check(!list->nativeAllowed(), "legacy witness reproduces Search integration incorrectly hiding Begin(TRUE)");
        expectShown(list.Get(), false, "legacy incorrectly hidden Search candidate");
    }
    {
        auto list = makeList();
        expectHr(list->Show(FALSE), S_OK, "legacy witness records an early Show(FALSE)");
        list->beginChoice(TRUE);
        check(!list->nativeAllowed(), "legacy witness reproduces early Show(FALSE) overriding final Begin(TRUE)");
    }
}
} // namespace

int main(int argc, char **argv) {
    const bool legacy = argc == 2 && std::strcmp(argv[1], "--expect-legacy") == 0;
    if (argc > 1 && !legacy) {
        std::fprintf(stderr, "usage: host_candidate_list_test.exe [--expect-legacy]\n");
        return 2;
    }
    try {
        if (legacy) {
            legacyRegressionWitnesses();
        } else {
            comIdentityAndLifetime();
            negotiationAndVisibility();
            candidateSnapshotAndPointers();
            pageBoundaries();
            actionsAndDisconnect();
        }
    } catch (const std::exception &error) {
        check(false, std::string("unexpected exception: ") + error.what());
    } catch (...) {
        check(false, "unexpected nonstandard exception");
    }
    check(dllReferences == 0 && dllAcquires == dllReleases && dllAcquires > 0 && !dllUnderflow,
          "all actual COM objects release every DLL reference without underflow");
    std::printf("%s: %d assertions, %d failures\n",
                legacy ? "Legacy regression witnesses only" : "HostCandidateList real COM suite",
                assertions, failures);
    return failures ? 1 : 0;
}
