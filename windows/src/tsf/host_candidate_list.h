#pragma once

#include <windows.h>
#include <msctf.h>
#include <ctffunc.h>
#include <oleauto.h>
#include <wrl/client.h>

#include <algorithm>
#include <functional>
#include <new>
#include <string>
#include <utility>
#include <vector>

#include "../common/composer.h"
#include "globals.h"

namespace wowtype::tsf {

enum class HostCandidateAction { Select, Abort, CommitReading };

// The host can retain this snapshot after EndUIElement. Disconnect its callbacks first.
class HostCandidateList final : public ITfCandidateListUIElementBehavior,
                                public ITfIntegratableCandidateListUIElement {
public:
    explicit HostCandidateList(ITfDocumentMgr *document) : document_(document) { dllAddRef(); }

    bool replace(const CandidatePage &page) {
        std::vector<std::wstring> next;
        next.reserve(page.texts.size());
        for (const auto &text : page.texts) next.push_back(widen(text));
        const bool differentStrings = next != strings_;
        const bool changed = differentStrings || composerSelection_ != page.cursor || numbers_ != page.labels;
        if (differentStrings) {
            strings_ = std::move(next);
            pages_.clear();
        }
        if (differentStrings || composerSelection_ != page.cursor) selection_ = page.cursor;
        composerSelection_ = page.cursor;
        numbers_ = page.labels;
        return changed;
    }
    void beginChoice(BOOL show) {
        if (!hasShowRequest_) nativeAllowed_ = show != FALSE;
        beginDenied_ = show == FALSE;
    }
    bool nativeAllowed() const { return connected_ && !integrated_ && !beginDenied_ && nativeAllowed_; }
    void nativeVisible(bool visible) { nativeVisible_ = visible; }
    void disconnect() {
        connected_ = false;
        onShowChanged = {};
        onAction = {};
        nativeVisible_ = false;
    }
    std::function<void()> onShowChanged;
    std::function<bool(HostCandidateAction, UINT)> onAction;

    STDMETHODIMP QueryInterface(REFIID iid, void **out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (iid == __uuidof(IUnknown) || iid == __uuidof(ITfUIElement) ||
            iid == __uuidof(ITfCandidateListUIElement) || iid == __uuidof(ITfCandidateListUIElementBehavior)) {
            *out = static_cast<ITfCandidateListUIElementBehavior *>(this);
        } else if (iid == __uuidof(ITfIntegratableCandidateListUIElement)) {
            *out = static_cast<ITfIntegratableCandidateListUIElement *>(this);
        } else {
            return E_NOINTERFACE;
        }
        AddRef();
        return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&refs_); }
    STDMETHODIMP_(ULONG) Release() override {
        const ULONG count = InterlockedDecrement(&refs_);
        if (!count) delete this;
        return count;
    }
    STDMETHODIMP GetDescription(BSTR *out) override {
        if (!out) return E_POINTER;
        *out = SysAllocString(L"WowType candidates");
        return *out ? S_OK : E_OUTOFMEMORY;
    }
    STDMETHODIMP GetGUID(GUID *out) override {
        if (!out) return E_POINTER;
        *out = GUID{0xe412925b, 0x554f, 0x4f3f, {0xa9, 0x85, 0x5c, 0x61, 0x7b, 0xf8, 0xcd, 0x5a}};
        return S_OK;
    }
    STDMETHODIMP Show(BOOL show) override {
        if (!connected_) return S_FALSE;
        hasShowRequest_ = true;
        // A later explicit Show can change the manager's original choice.
        const bool before = nativeAllowed();
        beginDenied_ = false;
        nativeAllowed_ = show != FALSE;
        if (nativeAllowed() != before && onShowChanged) onShowChanged();
        return S_OK;
    }
    STDMETHODIMP IsShown(BOOL *out) override {
        if (!out) return E_POINTER;
        *out = nativeVisible_ && nativeAllowed() ? TRUE : FALSE;
        return S_OK;
    }
    STDMETHODIMP GetUpdatedFlags(DWORD *out) override {
        if (!out) return E_POINTER;
        *out = TF_CLUIE_DOCUMENTMGR | TF_CLUIE_COUNT | TF_CLUIE_SELECTION |
               TF_CLUIE_STRING | TF_CLUIE_PAGEINDEX | TF_CLUIE_CURRENTPAGE;
        return S_OK;
    }
    STDMETHODIMP GetDocumentMgr(ITfDocumentMgr **out) override {
        if (!out) return E_POINTER;
        return document_.CopyTo(out);
    }
    STDMETHODIMP GetCount(UINT *out) override {
        if (!out) return E_POINTER;
        *out = static_cast<UINT>(strings_.size());
        return S_OK;
    }
    STDMETHODIMP GetSelection(UINT *out) override {
        if (!out) return E_POINTER;
        *out = 0;
        if (selection_ < 0 || static_cast<size_t>(selection_) >= strings_.size()) return S_FALSE;
        *out = static_cast<UINT>(selection_);
        return S_OK;
    }
    STDMETHODIMP GetString(UINT index, BSTR *out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (index >= strings_.size()) return E_INVALIDARG;
        const auto &text = strings_[index];
        *out = SysAllocStringLen(text.data(), static_cast<UINT>(text.size()));
        return *out ? S_OK : E_OUTOFMEMORY;
    }
    STDMETHODIMP GetPageIndex(UINT *indices, UINT size, UINT *count) override {
        if (!count || (size && !indices)) return E_POINTER;
        *count = strings_.empty() ? 0 : pages_.empty() ? 1 : static_cast<UINT>(pages_.size());
        if (size && *count) {
            if (pages_.empty()) indices[0] = 0;
            else std::copy_n(pages_.begin(), std::min(size, *count), indices);
        }
        return S_OK;
    }
    STDMETHODIMP SetPageIndex(UINT *indices, UINT count) override {
        if (!count) { pages_.clear(); return S_OK; }
        if (!indices) return E_POINTER;
        if (count > strings_.size() || indices[0] != 0) return E_INVALIDARG;
        for (UINT i = 1; i < count; ++i) {
            if (indices[i] <= indices[i - 1] || indices[i] >= strings_.size()) return E_INVALIDARG;
        }
        try { pages_.assign(indices, indices + count); }
        catch (const std::bad_alloc &) { return E_OUTOFMEMORY; }
        return S_OK;
    }
    STDMETHODIMP GetCurrentPage(UINT *out) override {
        if (!out) return E_POINTER;
        *out = 0;
        UINT selection;
        if (!pages_.empty() && GetSelection(&selection) == S_OK) {
            *out = static_cast<UINT>(std::upper_bound(pages_.begin(), pages_.end(), selection) - pages_.begin() - 1);
        }
        return S_OK;
    }
    STDMETHODIMP SetSelection(UINT index) override {
        if (!connected_) return S_FALSE;
        if (index >= strings_.size()) return E_INVALIDARG;
        selection_ = static_cast<int>(index);
        return S_OK;
    }
    STDMETHODIMP Finalize() override {
        UINT index = 0;
        if (strings_.empty()) return S_FALSE;
        GetSelection(&index);
        return enqueue(HostCandidateAction::Select, index);
    }
    STDMETHODIMP Abort() override { return enqueue(HostCandidateAction::Abort, 0); }
    STDMETHODIMP SetIntegrationStyle(GUID style) override {
        // GUID_INTEGRATIONSTYLE_SEARCHBOX in the Windows SDK, without an extra data import.
        constexpr GUID searchStyle{0xe6d1bd11, 0x82f7, 0x4903, {0xae, 0x21, 0x1a, 0x63, 0x97, 0xcd, 0xe2, 0xeb}};
        if (style != searchStyle) return E_NOTIMPL;
        if (!connected_) return S_FALSE;
        if (!integrated_) {
            integrated_ = true;
            if (onShowChanged) onShowChanged();
        }
        return S_OK;
    }
    STDMETHODIMP GetSelectionStyle(TfIntegratableCandidateListSelectionStyle *out) override {
        if (!out) return E_POINTER;
        *out = STYLE_ACTIVE_SELECTION;
        return S_OK;
    }
    STDMETHODIMP OnKeyDown(WPARAM, LPARAM, BOOL *eaten) override {
        if (!eaten) return E_POINTER;
        // The regular TSF key sink already handles typing and number keys exactly once.
        *eaten = FALSE;
        return S_OK;
    }
    STDMETHODIMP ShowCandidateNumbers(BOOL *out) override {
        if (!out) return E_POINTER;
        *out = numbers_ ? TRUE : FALSE;
        return S_OK;
    }
    STDMETHODIMP FinalizeExactCompositionString() override { return enqueue(HostCandidateAction::CommitReading, 0); }

private:
    HRESULT enqueue(HostCandidateAction action, UINT index) {
        if (!connected_ || !onAction) return S_FALSE;
        return onAction(action, index) ? S_OK : S_FALSE;
    }
    ~HostCandidateList() { dllRelease(); }
    LONG refs_ = 1;
    Microsoft::WRL::ComPtr<ITfDocumentMgr> document_;
    std::vector<std::wstring> strings_;
    std::vector<UINT> pages_;
    int selection_ = -1;
    int composerSelection_ = -1;
    bool numbers_ = true;
    bool connected_ = true;
    bool integrated_ = false;
    bool hasShowRequest_ = false;
    bool beginDenied_ = false;
    bool nativeAllowed_ = true;
    bool nativeVisible_ = false;
};

} // namespace wowtype::tsf
