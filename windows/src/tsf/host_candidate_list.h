#pragma once

#include <windows.h>
#include <msctf.h>
#include <oleauto.h>
#include <wrl/client.h>

#include <algorithm>
#include <functional>
#include <new>
#include <string>
#include <utility>
#include <vector>

#include "../common/composer.h"
#include "../common/utf.h"
#include "globals.h"

namespace wowtype::tsf {

// The host can retain this snapshot after EndUIElement. Disconnect its callback first.
class HostCandidateList final : public ITfCandidateListUIElement {
public:
    explicit HostCandidateList(ITfDocumentMgr *document) : document_(document) { dllAddRef(); }

    void replace(const CandidatePage &page) {
        std::vector<std::wstring> next;
        next.reserve(page.texts.size());
        for (const auto &text : page.texts) next.push_back(widen(text));
        if (next != strings_) {
            strings_ = std::move(next);
            pages_.clear();
        }
        selection_ = page.cursor;
    }
    void beginChoice(BOOL show) { if (!hasShowRequest_) nativeAllowed_ = show != FALSE; }
    bool nativeAllowed() const { return nativeAllowed_; }
    void nativeVisible(bool visible) { nativeVisible_ = visible; }
    void disconnect() { onShowChanged = {}; nativeVisible_ = false; }
    std::function<void()> onShowChanged;

    STDMETHODIMP QueryInterface(REFIID iid, void **out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (iid != __uuidof(IUnknown) && iid != __uuidof(ITfUIElement) && iid != __uuidof(ITfCandidateListUIElement)) {
            return E_NOINTERFACE;
        }
        *out = static_cast<ITfCandidateListUIElement *>(this);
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
        hasShowRequest_ = true;
        const bool allowed = show != FALSE;
        if (nativeAllowed_ != allowed) {
            nativeAllowed_ = allowed;
            if (onShowChanged) onShowChanged();
        }
        return S_OK;
    }
    STDMETHODIMP IsShown(BOOL *out) override {
        if (!out) return E_POINTER;
        *out = nativeVisible_ && nativeAllowed_ ? TRUE : FALSE;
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

private:
    ~HostCandidateList() { dllRelease(); }
    LONG refs_ = 1;
    Microsoft::WRL::ComPtr<ITfDocumentMgr> document_;
    std::vector<std::wstring> strings_;
    std::vector<UINT> pages_;
    int selection_ = -1;
    bool hasShowRequest_ = false;
    bool nativeAllowed_ = true;
    bool nativeVisible_ = false;
};

} // namespace wowtype::tsf
