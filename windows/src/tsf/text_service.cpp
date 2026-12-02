#include "text_service.h"

#include <ctfutb.h>
#include <inputscope.h>
#include <shellapi.h>

#include <algorithm>
#include <cstring>
#include <fstream>
#include <new>

#include "../common/keys.h"
#include "../common/utf.h"
#include "display_attribute.h"
#include "dpi_scope.h"
#include "edit_session.h"
#include "engine_host.h"
#include "globals.h"
#include "langbar.h"

using Microsoft::WRL::ComPtr;

namespace wowtype::tsf {

namespace {

thread_local unsigned dispatchScopeDepth = 0;
thread_local std::vector<ComPtr<TextService>> deferredServices;

/// 输入框所在的顶层窗口（WindowMode 看换没换窗口）：先问文档的视图，问不到看这个线程的键盘焦点。
HWND topLevelWindow(ITfDocumentMgr *focus) {
    HWND window = nullptr;
    ComPtr<ITfContext> context;
    ComPtr<ITfContextView> view;
    if (focus && SUCCEEDED(focus->GetTop(&context)) && context && SUCCEEDED(context->GetActiveView(&view)) && view) {
        view->GetWnd(&window);
    }
    if (!window) {
        window = GetFocus();
    }
    return window ? GetAncestor(window, GA_ROOT) : nullptr;
}

constexpr UINT_PTR kTranslateTimer = 1;
constexpr UINT_PTR kModeHintTimer = 2;
constexpr UINT_PTR kVoiceTimer = 3;
/// 互译时每 50 毫秒取一次结果（和 macOS 一样）
constexpr UINT kTranslatePollMs = 50;
/// 切到中 / 英 / 译以后在光标下面亮一下的提示
constexpr UINT kModeHintMs = 1000;

enum MenuId : UINT {
    kMenuSettings = 10,
    kMenuUpdate = 11,
    kMenuChinese = 1,
    kMenuEnglish,
    kMenuTranslate,
    kMenuConfig,
    kMenuDataDir,
};

uint32_t currentModifiers() {
    uint32_t m = 0;
    if (GetKeyState(VK_SHIFT) < 0) {
        m |= mod::shift;
    }
    if (GetKeyState(VK_CONTROL) < 0) {
        m |= mod::control;
    }
    if (GetKeyState(VK_MENU) < 0) {
        m |= mod::alt;
    }
    if (GetKeyState(VK_LWIN) < 0 || GetKeyState(VK_RWIN) < 0) {
        m |= mod::super;
    }
    if (GetKeyState(VK_CAPITAL) & 1) {
        m |= mod::caps;
    }
    if (GetKeyState(VK_NUMLOCK) & 1) {
        m |= mod::numlock;
    }
    return m;
}

/// 这个键打出的字符（考虑 Shift、CapsLock 和键盘布局）。带 Ctrl / Alt 时按没按它们算，免得拿到控制字符
/// （和 macOS 用 charactersIgnoringModifiers 一样）。打不出字是 0。
char32_t typedCharacter(UINT virtualKey, LPARAM lParam, uint32_t modifiers) {
    BYTE state[256] = {};
    if (!GetKeyboardState(state)) {
        return 0;
    }
    if (modifiers & (mod::control | mod::alt)) {
        for (const int modifier : {VK_CONTROL, VK_LCONTROL, VK_RCONTROL, VK_MENU, VK_LMENU, VK_RMENU}) {
            state[modifier] = 0;
        }
    }
    wchar_t buffer[8] = {};
    const UINT scan = (static_cast<UINT>(lParam) >> 16) & 0xFF;
    // 0x4：不改键盘状态（死键），Windows 10 1607 起
    const int n = ToUnicodeEx(virtualKey, scan, state, buffer, 8, 0x4, GetKeyboardLayout(0));
    if (n <= 0) return 0;
    std::u16string text;
    for (int i = 0; i < n; ++i) text.push_back(static_cast<char16_t>(buffer[i]));
    return firstUtf16Width(text) == n ? static_cast<char32_t>(firstUtf16Scalar(text)) : 0;
}

bool isShift(WPARAM vk) { return vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT; }

/// 同一次按键：TSF 先问（OnTestKeyDown）后给（OnKeyDown）时 lParam 的高位（之前的按键状态、重复次数）可能不一样，
/// 只比虚拟键码、扫描码和扩展键位。（CI 的端到端打字测试发现整个 lParam 比的话每个键都处理两遍。）
bool sameKey(WPARAM w1, LPARAM l1, WPARAM w2, LPARAM l2) {
    return sameHardwareKey(static_cast<uint32_t>(w1), static_cast<uint32_t>(l1),
                           static_cast<uint32_t>(w2), static_cast<uint32_t>(l2));
}

/// 设了环境变量 WOWTYPE_DEBUG_KEYS 时把每个按键回调记进日志（查按键处理了几遍用）。
bool debugKeys() { return debugLogging(); }

void traceKey(const wchar_t *what, WPARAM wParam, LPARAM lParam, BOOL eaten) {
    if (debugKeys()) {
        wchar_t line[128];
        swprintf_s(line, L"%s vk=%02X lParam=%08X eaten=%d", what, static_cast<unsigned>(wParam),
                   static_cast<unsigned>(lParam), eaten);
        log(line);
    }
}

/// 放进系统剪贴板（语音结果，VoiceCopy）。
void copyToClipboard(const std::string &utf8) {
    const std::wstring text = widen(utf8);
    if (!OpenClipboard(nullptr)) {
        return;
    }
    EmptyClipboard();
    const SIZE_T bytes = (text.size() + 1) * sizeof(wchar_t);
    if (HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
        if (void *p = GlobalLock(memory)) {
            memcpy(p, text.c_str(), bytes);
            GlobalUnlock(memory);
            if (!SetClipboardData(CF_UNICODETEXT, memory)) {
                GlobalFree(memory);
            }
        } else {
            GlobalFree(memory);
        }
    }
    CloseClipboard();
}

bool isRightShift(WPARAM vk, LPARAM lParam) {
    return vk == VK_RSHIFT || ((static_cast<UINT>(lParam) >> 16) & 0xFF) == vk::rightShiftScan;
}

bool otherModifiersHeld() {
    return GetKeyState(VK_CONTROL) < 0 || GetKeyState(VK_MENU) < 0 || GetKeyState(VK_LWIN) < 0 ||
           GetKeyState(VK_RWIN) < 0;
}

ComPtr<ITfRange> selectionRange(TfEditCookie ec, ITfContext *context) {
    TF_SELECTION selection{};
    ULONG fetched = 0;
    if (FAILED(context->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &selection, &fetched)) || fetched == 0 ||
        !selection.range) {
        return nullptr;
    }
    ComPtr<ITfRange> range;
    range.Attach(selection.range);
    return range;
}

HRESULT setSelection(TfEditCookie ec, ITfContext *context, ITfRange *range) {
    TF_SELECTION current{};
    ULONG fetched = 0;
    const HRESULT selected = context->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &current, &fetched);
    ComPtr<ITfRange> previous;
    previous.Attach(current.range);
    LONG start = 1, end = 1;
    BOOL collapsed = FALSE;
    const bool targetCollapsed = SUCCEEDED(range->IsEmpty(ec, &collapsed)) && collapsed != FALSE;
    if (SUCCEEDED(selected) && fetched == 1 && previous &&
        (current.style.ase == TF_AE_NONE || targetCollapsed) && current.style.fInterimChar == FALSE &&
        SUCCEEDED(previous->CompareStart(ec, range, TF_ANCHOR_START, &start)) && start == 0 &&
        SUCCEEDED(previous->CompareEnd(ec, range, TF_ANCHOR_END, &end)) && end == 0) {
        return S_OK;
    }
    TF_SELECTION selection{};
    selection.range = range;
    selection.style.ase = TF_AE_NONE;
    selection.style.fInterimChar = FALSE;
    return context->SetSelection(ec, 1, &selection);
}

bool sameCompositionText(TfEditCookie ec, ITfRange *range, const std::wstring &text) {
    ComPtr<ITfRange> reader;
    if (FAILED(range->Clone(&reader)) || !reader) return false;
    return rangeTextMatches<wchar_t>(text, [&](wchar_t *buffer, std::size_t capacity) {
        ULONG fetched = 0;
        BOOL empty = FALSE;
        const HRESULT read = reader->GetText(ec, TF_TF_MOVESTART, buffer, static_cast<ULONG>(capacity), &fetched);
        const HRESULT extent = SUCCEEDED(read) ? reader->IsEmpty(ec, &empty) : E_FAIL;
        return RangeTextRead{fetched, empty != FALSE, SUCCEEDED(read) && SUCCEEDED(extent)};
    });
}

bool sameObject(IUnknown *a, IUnknown *b) {
    if (!a || !b) return a == b;
    ComPtr<IUnknown> first, second;
    return SUCCEEDED(a->QueryInterface(IID_PPV_ARGS(&first))) &&
           SUCCEEDED(b->QueryInterface(IID_PPV_ARGS(&second))) && first.Get() == second.Get();
}

HRESULT adjacentText(TfEditCookie ec, ITfRange *range, bool before, std::u16string &text) {
    ComPtr<ITfRange> adjacent;
    HRESULT hr = range->Clone(&adjacent);
    if (FAILED(hr) || !adjacent) return FAILED(hr) ? hr : E_FAIL;
    hr = adjacent->Collapse(ec, before ? TF_ANCHOR_START : TF_ANCHOR_END);
    if (FAILED(hr)) return hr;
    LONG moved = 0;
    hr = before ? adjacent->ShiftStart(ec, -2, &moved, nullptr) : adjacent->ShiftEnd(ec, 2, &moved, nullptr);
    if (FAILED(hr)) return hr;
    wchar_t buffer[2] = {};
    ULONG got = 0;
    hr = adjacent->GetText(ec, 0, buffer, 2, &got);
    if (FAILED(hr)) return hr;
    text.clear();
    for (ULONG i = 0; i < got; ++i) text.push_back(static_cast<char16_t>(buffer[i]));
    return S_OK;
}

} // namespace

class TextService::CallbackScope {
public:
    explicit CallbackScope(TextService &service) : self_(&service), service_(service) {
        ++service_.callbackDepth_;
        ++dispatchScopeDepth;
    }
    ~CallbackScope() { service_.finishCallback(); }
private:
    ComPtr<TextService> self_;
    TextService &service_;
};

class TextService::CoreScope {
public:
    explicit CoreScope(TextService &service) : self_(&service), service_(service), lock_(EngineHost::instance().mutex()) {
        ++service_.callbackDepth_;
        ++dispatchScopeDepth;
    }
    ~CoreScope() {
        lock_.unlock();
        service_.finishCallback();
    }
private:
    ComPtr<TextService> self_;
    TextService &service_;
    std::unique_lock<std::recursive_mutex> lock_;
};

TextService::TextService() { dllAddRef(); }

TextService::~TextService() { dllRelease(); }

STDMETHODIMP TextService::QueryInterface(REFIID riid, void **ppv) {
    if (!ppv) {
        return E_INVALIDARG;
    }
    *ppv = nullptr;
    if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, __uuidof(ITfTextInputProcessor)) ||
        IsEqualIID(riid, __uuidof(ITfTextInputProcessorEx))) {
        *ppv = static_cast<ITfTextInputProcessorEx *>(this);
    } else if (IsEqualIID(riid, __uuidof(ITfThreadMgrEventSink))) {
        *ppv = static_cast<ITfThreadMgrEventSink *>(this);
    } else if (IsEqualIID(riid, __uuidof(ITfKeyEventSink))) {
        *ppv = static_cast<ITfKeyEventSink *>(this);
    } else if (IsEqualIID(riid, __uuidof(ITfCompositionSink))) {
        *ppv = static_cast<ITfCompositionSink *>(this);
    } else if (IsEqualIID(riid, __uuidof(ITfThreadFocusSink))) {
        *ppv = static_cast<ITfThreadFocusSink *>(this);
    } else if (IsEqualIID(riid, __uuidof(ITfTextLayoutSink))) {
        *ppv = static_cast<ITfTextLayoutSink *>(this);
    } else if (IsEqualIID(riid, __uuidof(ITfDisplayAttributeProvider))) {
        *ppv = static_cast<ITfDisplayAttributeProvider *>(this);
    } else {
        return E_NOINTERFACE;
    }
    AddRef();
    return S_OK;
}

STDMETHODIMP_(ULONG) TextService::AddRef() { return static_cast<ULONG>(InterlockedIncrement(&refs_)); }

STDMETHODIMP_(ULONG) TextService::Release() {
    const LONG n = InterlockedDecrement(&refs_);
    if (n == 0) {
        delete this;
    }
    return static_cast<ULONG>(n);
}

// ---------------------------------------------------------------- 启用、停用

STDMETHODIMP TextService::Activate(ITfThreadMgr *threadMgr, TfClientId clientId) {
    return ActivateEx(threadMgr, clientId, 0);
}

STDMETHODIMP TextService::ActivateEx(ITfThreadMgr *threadMgr, TfClientId clientId, DWORD) {
    if (!threadMgr || wowtype_abi_version() / 1000 != WOWTYPE_ABI_VERSION_MAJOR) {
        log(L"TSF activation rejected: missing thread manager or incompatible core ABI");
        return E_FAIL;
    }
    if (activated_) return E_UNEXPECTED;
    if (!window_) window_ = std::make_unique<CandidateWindow>();
    if (!window_->prepare()) return E_FAIL;
    ++activationEpoch_;
    activated_ = true;
    threadMgr_ = threadMgr;
    BOOL focused = TRUE;
    threadFocused_ = FAILED(threadMgr_->IsThreadFocus(&focused)) || focused != FALSE;
    clientId_ = clientId;
    auto &host = EngineHost::instance();
    CoreScope lock(*this);
    host.ensureLoading();

    ComPtr<ITfSource> source;
    if (SUCCEEDED(threadMgr_.As(&source))) {
        source->AdviseSink(__uuidof(ITfThreadMgrEventSink), static_cast<ITfThreadMgrEventSink *>(this),
                           &threadMgrSinkCookie_);
        source->AdviseSink(__uuidof(ITfThreadFocusSink), static_cast<ITfThreadFocusSink *>(this),
                           &threadFocusSinkCookie_);
    }
    ComPtr<ITfKeystrokeMgr> keystrokes;
    if (SUCCEEDED(threadMgr_.As(&keystrokes))) {
        keySinkAdvised_ =
            SUCCEEDED(keystrokes->AdviseKeyEventSink(clientId_, static_cast<ITfKeyEventSink *>(this), TRUE));
    }
    ComPtr<ITfCategoryMgr> categories;
    if (SUCCEEDED(CoCreateInstance(CLSID_TF_CategoryMgr, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&categories)))) {
        categories->RegisterGUID(kGuidDisplayAttributeInput, &inputAttribute_);
    }

    window_->onSelect = [this](int index) {
        CoreScope inner(*this);
        if (composer_ && popupInteractive()) {
            sync();
            if (!popupInteractive()) return;
            composer_->select(index);
            flush(currentContext());
        }
    };
    window_->onPage = [this](bool forward) {
        CoreScope inner(*this);
        if (composer_ && popupInteractive()) {
            sync();
            if (!popupInteractive()) return;
            composer_->turnPage(forward);
            flush(currentContext());
        }
    };
    // 右键「忘掉这个词」（#229）：学过的词才出菜单，点了和 Ctrl+Delete 一样
    window_->canForget = [this](int index) {
        CoreScope inner(*this);
        return composer_ && popupInteractive() && composer_->canForget(index);
    };
    window_->onForget = [this](int index) {
        CoreScope inner(*this);
        if (composer_ && popupInteractive()) {
            sync();
            if (!popupInteractive()) return;
            composer_->forget(index);
            flush(currentContext());
        }
    };
    window_->onTimer = [this](UINT_PTR id) { onTimer(id); };

    composer_ = std::make_unique<Composer>(host.engine(), this);
    composer_->onCommit = [this](const std::string &) {
        if (!ops_.empty() && ops_.back().kind == Op::Kind::Insert) ops_.back().learned = true;
    };
    composer_->onForget = [] { EngineHost::instance().didForget(); };
    composer_->onCommitStats = [this](const std::string &text, const std::string &source, const std::string &scheme,
                                      int index) {
        if (!ops_.empty() && ops_.back().kind == Op::Kind::Insert) {
            Op &op = ops_.back();
            op.hasStats = true;
            op.sensitive = !around_.scopeKnown || around_.password;
            op.source = source;
            op.scheme = scheme;
            op.candidateIndex = index;
        }
    };
    composer_->sampleClipboard = [this] {
        if (around_.scopeKnown && !around_.password) EngineHost::instance().sampleClipboard();
    };
    composer_->onTranslatePoll = [this](uint32_t) {
        if (window_) {
            window_->setTimer(kTranslateTimer, kTranslatePollMs);
        }
    };
    configGeneration_ = 0;
    sync();
    // 从别的输入法切过来：按「切到 WowType 时」定中 / 英（InitialMode，和另两端一样）
    composer_->applyInitialMode();

    // 任务栏上的「中 / 英」
    ComPtr<ITfLangBarItemMgr> langBarMgr;
    if (SUCCEEDED(threadMgr_.As(&langBarMgr))) {
        langBar_ = new LangBarButton(this);
        if (FAILED(langBarMgr->AddItem(langBar_))) {
            langBar_->detach();
            langBar_->Release();
            langBar_ = nullptr;
        }
    }
    setKeyboardOpen(true);

    ComPtr<ITfDocumentMgr> focus;
    if (SUCCEEDED(threadMgr_->GetFocus(&focus)) && focus) {
        ComPtr<ITfContext> context;
        focus->GetTop(&context);
        setFocusContext(context.Get());
    }
    // 记下现在的窗口：切到 WowType 的这一下按上面的 InitialMode，之后换了窗口、应用再按 WindowMode（#254）
    lastWindow_ = topLevelWindow(focus.Get());
    sampleClipboardPending_ = focusContext_ != nullptr;
    // 每天最多查一次有没有新版本（后台，有新版时任务栏菜单里多一项），和 macOS 一样
    host.checkUpdateIfDue();
    return S_OK;
}

STDMETHODIMP TextService::Deactivate() {
    auto &host = EngineHost::instance();
    CoreScope lock(*this);
    threadFocused_ = false;
    activated_ = false;
    sampleClipboardPending_ = false;
    sampleClipboardReady_ = false;
    invalidatePopup();
    host.voice().cancel(this);
    endComposition();
    editQueue_.markAllForPersistence();
    if (window_) {
        window_->killTimer(kVoiceTimer);
        window_->killTimer(kTranslateTimer);
        window_->killTimer(kModeHintTimer);
        window_->onSelect = {};
        window_->onPage = {};
        window_->canForget = {};
        window_->onForget = {};
        window_->onTimer = {};
    }
    host.save();
    host.flushStats();
    if (langBar_) {
        ComPtr<ITfLangBarItemMgr> langBarMgr;
        if (threadMgr_ && SUCCEEDED(threadMgr_.As(&langBarMgr))) {
            langBarMgr->RemoveItem(langBar_);
        }
        langBar_->detach();
        langBar_->Release();
        langBar_ = nullptr;
    }
    if (threadMgr_) {
        ComPtr<ITfSource> source;
        if (SUCCEEDED(threadMgr_.As(&source))) {
            if (threadMgrSinkCookie_ != TF_INVALID_COOKIE) {
                source->UnadviseSink(threadMgrSinkCookie_);
            }
            if (threadFocusSinkCookie_ != TF_INVALID_COOKIE) {
                source->UnadviseSink(threadFocusSinkCookie_);
            }
        }
        ComPtr<ITfKeystrokeMgr> keystrokes;
        if (keySinkAdvised_ && SUCCEEDED(threadMgr_.As(&keystrokes))) {
            keystrokes->UnadviseKeyEventSink(clientId_);
        }
    }
    threadMgrSinkCookie_ = threadFocusSinkCookie_ = TF_INVALID_COOKIE;
    keySinkAdvised_ = false;
    ops_.clear();
    setFocusContext(nullptr);
    composer_.reset();
    page_.reset();
    ++popupRevision_;
    focusContext_.Reset();
    threadMgr_.Reset();
    clientId_ = TF_CLIENTID_NULL;
    return S_OK;
}

// ---------------------------------------------------------------- 跟上设置、引擎

void TextService::sync() {
    auto &host = EngineHost::instance();
    host.ensureLoading();
    host.checkForChanges();
    if (!composer_) {
        return;
    }
    if (host.engine() != composer_->engine()) {
        composer_->setEngine(host.engine());
    }
    composer_->setTranslator(host.translator());
    if (configGeneration_ != host.configGeneration()) {
        configGeneration_ = host.configGeneration();
        composer_->apply(host.config());
    }
}

ITfContext *TextService::currentContext() { return focusContext_.Get(); }

bool TextService::inputReadCurrent(const FocusReadIdentity &read, ITfContext *context) const {
    const bool matches = sameObject(context, focusContext_.Get());
    return focusReadIsCurrent(read, {activationEpoch_, focusGeneration_, focusSession_}, activated_, threadFocused_, matches);
}

void TextService::setFocusContext(ITfContext *context) {
    if (sameObject(focusContext_.Get(), context)) return;
    if (focusContext_ && layoutSinkCookie_ != TF_INVALID_COOKIE) {
        ComPtr<ITfSource> source;
        if (SUCCEEDED(focusContext_.As(&source))) source->UnadviseSink(layoutSinkCookie_);
    }
    layoutSinkCookie_ = TF_INVALID_COOKIE;
    focusContext_ = context;
    ++focusGeneration_;
    around_ = Surroundings{};
    sampleClipboardPending_ = context != nullptr;
    sampleClipboardReady_ = false;
    popupRestorePending_ = false;
    lastInserted_ = 0;
    pendingDown_.reset();
    handledUp_.reset();
    anchor_ = RECT{};
    anchorView_.Reset();
    anchorValid_ = false;
    anchorUpdatedAt_ = 0;
    invalidatePopup();
    if (focusContext_) {
        ComPtr<ITfSource> source;
        if (SUCCEEDED(focusContext_.As(&source))) {
            const HRESULT hr = source->AdviseSink(__uuidof(ITfTextLayoutSink), static_cast<ITfTextLayoutSink *>(this),
                                                  &layoutSinkCookie_);
            if (FAILED(hr)) log(L"TSF layout subscription failed: " + std::to_wstring(hr));
        }
    }
}

bool TextService::keyboardDisabled(ITfContext *context) {
    ComPtr<ITfCompartmentMgr> compartments;
    if (!context || FAILED(context->QueryInterface(IID_PPV_ARGS(&compartments)))) {
        return false;
    }
    for (const GUID &guid : {GUID_COMPARTMENT_KEYBOARD_DISABLED, GUID_COMPARTMENT_EMPTYCONTEXT}) {
        ComPtr<ITfCompartment> compartment;
        VARIANT value;
        VariantInit(&value);
        if (SUCCEEDED(compartments->GetCompartment(guid, &compartment)) &&
            compartment->GetValue(&value) == S_OK && value.vt == VT_I4 && value.lVal != 0) {
            return true;
        }
    }
    return false;
}

bool TextService::keyboardOpen() {
    ComPtr<ITfCompartmentMgr> compartments;
    ComPtr<ITfCompartment> compartment;
    VARIANT value;
    VariantInit(&value);
    if (!threadMgr_ || FAILED(threadMgr_.As(&compartments)) ||
        FAILED(compartments->GetCompartment(GUID_COMPARTMENT_KEYBOARD_OPENCLOSE, &compartment)) ||
        compartment->GetValue(&value) != S_OK || value.vt != VT_I4) {
        return true;
    }
    return value.lVal != 0;
}

void TextService::setKeyboardOpen(bool open) {
    ComPtr<ITfCompartmentMgr> compartments;
    ComPtr<ITfCompartment> compartment;
    if (!threadMgr_ || FAILED(threadMgr_.As(&compartments)) ||
        FAILED(compartments->GetCompartment(GUID_COMPARTMENT_KEYBOARD_OPENCLOSE, &compartment))) {
        return;
    }
    VARIANT value;
    VariantInit(&value);
    value.vt = VT_I4;
    value.lVal = open ? TRUE : FALSE;
    compartment->SetValue(clientId_, &value);
}

// ---------------------------------------------------------------- 按键

STDMETHODIMP TextService::OnTestKeyDown(ITfContext *context, WPARAM wParam, LPARAM lParam, BOOL *eaten) {
    if (!eaten) {
        return E_INVALIDARG;
    }
    // 同一个键问了两遍（有的应用会），照第一次答，不再处理
    if (pendingDown_ && sameObject(pendingDown_->context.Get(), context) && sameKey(pendingDown_->wParam, pendingDown_->lParam, wParam, lParam)) {
        *eaten = TRUE;
        traceKey(L"OnTestKeyDown（问过了）", wParam, lParam, *eaten);
        return S_OK;
    }
    pendingDown_.reset();
    handledUp_.reset();
    *eaten = processKeyDown(context, wParam, lParam) ? TRUE : FALSE;
    if (*eaten) {
        // 吃掉的键接着会来 OnKeyDown：那时照这次的答
        pendingDown_ = PendingKey{ComPtr<ITfContext>(context), wParam, lParam, true};
    }
    traceKey(L"OnTestKeyDown", wParam, lParam, *eaten);
    return S_OK;
}

STDMETHODIMP TextService::OnKeyDown(ITfContext *context, WPARAM wParam, LPARAM lParam, BOOL *eaten) {
    if (!eaten) {
        return E_INVALIDARG;
    }
    if (pendingDown_ && sameObject(pendingDown_->context.Get(), context) && sameKey(pendingDown_->wParam, pendingDown_->lParam, wParam, lParam)) {
        pendingDown_.reset();
        *eaten = TRUE;
        traceKey(L"OnKeyDown（问的时候处理过了）", wParam, lParam, *eaten);
        return S_OK;
    }
    // 没先问就直接给的（应用自己调 KeyDown）：现在处理
    pendingDown_.reset();
    handledUp_.reset();
    *eaten = processKeyDown(context, wParam, lParam) ? TRUE : FALSE;
    traceKey(L"OnKeyDown", wParam, lParam, *eaten);
    return S_OK;
}

STDMETHODIMP TextService::OnTestKeyUp(ITfContext *context, WPARAM wParam, LPARAM lParam, BOOL *eaten) {
    if (!eaten) {
        return E_INVALIDARG;
    }
    if (handledUp_ && sameObject(handledUp_->context.Get(), context) && sameKey(handledUp_->wParam, handledUp_->lParam, wParam, lParam)) {
        *eaten = handledUp_->eaten ? TRUE : FALSE;
        return S_OK;
    }
    const bool up = processKeyUp(context, wParam, lParam);
    handledUp_ = PendingKey{ComPtr<ITfContext>(context), wParam, lParam, up};
    *eaten = up ? TRUE : FALSE;
    return S_OK;
}

STDMETHODIMP TextService::OnKeyUp(ITfContext *context, WPARAM wParam, LPARAM lParam, BOOL *eaten) {
    return OnTestKeyUp(context, wParam, lParam, eaten);
}

bool TextService::processKeyDown(ITfContext *context, WPARAM wParam, LPARAM lParam) {
    auto &host = EngineHost::instance();
    CoreScope lock(*this);
    if (!composer_ || !activated_ || !threadFocused_) {
        return false;
    }
    const uint64_t focusSession = focusSession_;
    const uint64_t epoch = activationEpoch_;
    if (context && !sameObject(context, focusContext_.Get())) {
        host.voice().cancel(this);
        endComposition();
        setFocusContext(context);
    }
    const uint64_t generation = focusGeneration_;
    sync();
    if (keyboardDisabled(context) || !keyboardOpen()) {
        return false;
    }
    if (!inputReadCurrent({epoch, generation, focusSession}, context)) return false;
    readSurroundings(context);
    if (!inputReadCurrent({epoch, generation, focusSession}, context)) return false;
    const auto virtualKey = static_cast<UINT>(wParam);
    const bool repeat = (lParam & (1 << 30)) != 0;
    if (!repeat) {
        host.recordKey(hardwareKeyCode(static_cast<uint32_t>(lParam)), !around_.scopeKnown || around_.password);
    }
    const Composer::Mode modeBefore = composer_->mode();
    if (const auto voice = voiceKey(context, wParam, lParam, true)) {
        return *voice;
    }
    if (isShift(wParam)) {
        // Shift 的按下交给会话判断单按；按住不放的自动重复不算（会话不重新计时）。修饰键永远交给应用
        if (!repeat) {
            composer_->shiftChanged(true, otherModifiersHeld(), monotonicMs(), isRightShift(wParam, lParam),
                                    hardwareKeyCode(static_cast<uint32_t>(lParam)), repeat);
        }
        if (composer_->mode() != modeBefore) {
            // 过了双击间隔才按下 Shift（定时器晚了）：等着的那一下单按在这里切（#253）
            modeChanged();
        }
        flush(context);
        return false;
    }
    if (isModifierKey(virtualKey)) {
        // 按住 Shift 时按了 Ctrl、Alt、Win：这次 Shift 不算单按（等双击的那一下单按先切，#253）
        if (virtualKey != VK_CAPITAL && virtualKey != VK_NUMLOCK && virtualKey != VK_SCROLL) {
            composer_->otherModifierChanged();
        }
        if (composer_->mode() != modeBefore) {
            modeChanged();
            flush(context);
        }
        return false;
    }
    // 说话途中按了别的键：Esc 取消这次语音（吃掉），别的键也不要这次的语音，键照常处理
    if (host.voice().otherKey(virtualKey == VK_ESCAPE, this)) {
        flush(context);
        return true;
    }
    const uint32_t modifiers = currentModifiers();
    const bool extended = (lParam & (1 << 24)) != 0;
    auto key = translateVirtualKey(virtualKey, typedCharacter(virtualKey, lParam, modifiers), modifiers, extended);
    bool eaten;
    if (!key) {
        // 翻不出来的键（F 键、别的键盘布局打出的非 ASCII 字符）：打字途中、互译攒着原文、
        // 工具栏或表情面板开着时吃掉，免得应用里的光标跑到别处
        composer_->otherModifierChanged();
        eaten = composer_->hasPendingText() || composer_->openPanel() != Composer::Panel::None;
    } else {
        key->code = hardwareKeyCode(static_cast<uint32_t>(lParam));
        key->repeat = repeat;
        eaten = composer_->handle(*key);
        if (!eaten) {
            // 交给应用的键也记下来（读不到光标前的字时，20:22 的冒号要知道前面是数字）；快捷键之后就不知道了
            const auto ascii = key->ascii();
            lastInserted_ = key->hasShortcutModifier() || !ascii ? 0 : *ascii;
        }
    }
    if (composer_->mode() != modeBefore) {
        modeChanged();
    }
    flush(context);
    return eaten;
}

bool TextService::processKeyUp(ITfContext *context, WPARAM wParam, LPARAM lParam) {
    auto &host = EngineHost::instance();
    CoreScope lock(*this);
    if (!composer_ || !activated_ || !threadFocused_) {
        return false;
    }
    const uint64_t focusSession = focusSession_;
    const uint64_t epoch = activationEpoch_;
    const auto &configuredVoiceKey = host.voice().key();
    const bool right = (lParam & (1 << 24)) != 0;
    if (!isShift(wParam) &&
        (!configuredVoiceKey || !configuredVoiceKey->matches(static_cast<uint32_t>(wParam), right))) return false;
    if (context && !sameObject(context, focusContext_.Get())) {
        host.voice().cancel(this);
        endComposition();
        setFocusContext(context);
    }
    const uint64_t generation = focusGeneration_;
    if (keyboardDisabled(context) || !keyboardOpen()) {
        return false;
    }
    if (!inputReadCurrent({epoch, generation, focusSession}, context)) return false;
    readSurroundings(context);
    if (!inputReadCurrent({epoch, generation, focusSession}, context)) return false;
    if (const auto voice = voiceKey(context, wParam, lParam, false)) {
        return *voice;
    }
    if (!isShift(wParam)) {
        return false;
    }
    // 单按 Shift 在松开时才算：打到一半切英文时会话把打的字母放进 commit
    if (composer_->shiftChanged(false, otherModifiersHeld(), monotonicMs(), isRightShift(wParam, lParam),
                                hardwareKeyCode(static_cast<uint32_t>(lParam)), false)) {
        modeChanged();
    }
    flush(context);
    return false;
}

std::optional<bool> TextService::voiceKey(ITfContext *context, WPARAM wParam, LPARAM lParam, bool down) {
    auto &voice = EngineHost::instance().voice();
    const auto &key = voice.key();
    const bool right = (lParam & (1 << 24)) != 0;
    if (!key || !key->matches(static_cast<uint32_t>(wParam), right)) {
        return std::nullopt;
    }
    if (!around_.scopeKnown || around_.password) {
        voice.cancel(this);
        return false;
    }
    if (down && !(lParam & (1 << 30))) {
        voiceContext_ = context;
        voiceGeneration_ = focusGeneration_;
    }
    voice.onStartPolling = [this] {
        if (window_) {
            window_->setTimer(kVoiceTimer, VoiceInput::kPollMs);
        }
    };
    voice.copyToClipboard = [this](const std::string &text) {
        // 密码框里说的话不进剪贴板
        if (voiceAllowed()) copyToClipboard(text);
    };
    if (down && key->modifier) {
        // 和别的修饰键一样：按住 Shift 时按了它，这次 Shift 不算单按（等双击的那一下单按先切，#253）
        const Composer::Mode modeBefore = composer_->mode();
        composer_->otherModifierChanged();
        if (composer_->mode() != modeBefore) {
            modeChanged();
        }
    }
    const bool repeat = (lParam & (1 << 30)) != 0;
    const bool eaten = voice.press(down, down && repeat, composer_->isComposing(), this);
    flush(context);
    return eaten;
}

bool TextService::voiceAllowed() {
    if (voiceGeneration_ != focusGeneration_ || !sameObject(voiceContext_.Get(), focusContext_.Get())) return false;
    readSurroundings(focusContext_.Get());
    return around_.scopeKnown && !around_.password;
}

void TextService::voiceShow(const std::optional<std::string> &status, const std::string &partial) {
    if (status && !voiceAllowed()) return;
    setMarkedText(partial, static_cast<int>(partial.size()));
    if (status) {
        CandidatePage page;
        page.aux = *status;
        showCandidates(&page);
    } else {
        showCandidates(nullptr);
    }
}

void TextService::voiceCommit(const std::string &text) {
    if (!voiceAllowed()) return;
    setMarkedText("", 0);
    showCandidates(nullptr);
    if (!text.empty() && composer_) {
        // 和打字上屏一样走 Composer：自动加空格、记上文；互译时进原文
        composer_->insert(text);
    }
}

void TextService::readInputScope(TfEditCookie ec, ITfContext *context, ITfRange *range, Surroundings &found) {
    ComPtr<ITfProperty> property;
    if (SUCCEEDED(context->GetProperty(kGuidPropInputScope, &property))) {
        VARIANT value;
        VariantInit(&value);
        const HRESULT scopeResult = property->GetValue(ec, range, &value);
        if (SUCCEEDED(scopeResult) && (value.vt == VT_EMPTY || value.vt == VT_NULL)) found.scopeKnown = true;
        if (SUCCEEDED(scopeResult) && value.vt == VT_UNKNOWN && value.punkVal) {
            ComPtr<ITfInputScope> scope;
            if (SUCCEEDED(value.punkVal->QueryInterface(IID_PPV_ARGS(&scope)))) {
                InputScope *scopes = nullptr;
                UINT count = 0;
                if (SUCCEEDED(scope->GetInputScopes(&scopes, &count)) && (scopes || count == 0)) {
                    found.scopeKnown = true;
                    for (UINT i = 0; i < count; ++i) {
                        switch (scopes[i]) {
                        case IS_PRIVATE:
                        case IS_NUMERIC_PASSWORD:
                        case IS_NUMERIC_PIN:
                        case IS_ALPHANUMERIC_PIN:
                        case IS_ALPHANUMERIC_PIN_SET:
                        case IS_PASSWORD:
                            found.password = true;
                            found.noAutoSpace = true;
                            break;
                        case IS_URL:
                        case IS_EMAIL_SMTPEMAILADDRESS:
                        case IS_EMAIL_USERNAME:
                        case IS_NUMBER:
                        case IS_DIGITS:
                        case IS_TELEPHONE_FULLTELEPHONENUMBER:
                            found.noAutoSpace = true;
                            break;
                        default:
                            break;
                        }
                    }
                    CoTaskMemFree(scopes);
                }
            }
        }
        VariantClear(&value);
    }
}

void TextService::readSurroundings(ITfContext *context) {
    const uint64_t focusSession = focusSession_;
    const uint64_t generation = focusGeneration_;
    const uint64_t epoch = activationEpoch_;
    around_ = Surroundings{};
    if (!context || !activated_ || !threadFocused_) {
        return;
    }
    Surroundings found;
    HRESULT result = E_FAIL;
    const HRESULT hr = EditSession::run(
        context, clientId_, TF_ES_SYNC | TF_ES_READ,
        [&](TfEditCookie ec) -> HRESULT {
            ComPtr<ITfRange> range;
            bool emptySelection = true;
            if (composition_ && sameObject(compositionContext_.Get(), context)) {
                composition_->GetRange(&range);
            } else {
                range = selectionRange(ec, context);
                BOOL empty = TRUE;
                if (range && SUCCEEDED(range->IsEmpty(ec, &empty))) {
                    emptySelection = empty != FALSE;
                }
            }
            if (!range) {
                return E_FAIL;
            }
            std::u16string before;
            if (FAILED(adjacentText(ec, range.Get(), true, before))) return E_FAIL;
            found.prev = lastUtf16Scalar(before);
            if (emptySelection) {
                std::u16string after;
                if (FAILED(adjacentText(ec, range.Get(), false, after))) return E_FAIL;
                found.next = firstUtf16Scalar(after);
            }
            found.editable = emptySelection;
            readInputScope(ec, context, range.Get(), found);
            found.known = true;
            return S_OK;
        },
        &result);
    if (SUCCEEDED(hr) && SUCCEEDED(result) && found.known &&
        inputReadCurrent({epoch, generation, focusSession}, context)) {
        around_ = found;
        if (sampleClipboardPending_ && found.scopeKnown) {
            sampleClipboardPending_ = false;
            sampleClipboardReady_ = !found.password;
            if (sampleClipboardReady_) scheduleDeferred();
        }
    }
}

uint32_t TextService::previousCharacter() { return around_.known ? around_.prev : lastInserted_; }

uint32_t TextService::inputHints() {
    uint32_t hints = 0;
    if (!around_.scopeKnown || around_.password) {
        hints |= WOWTYPE_KEY_HINT_NO_LEARN | WOWTYPE_KEY_HINT_NO_TRANSLATE;
    }
    if (around_.noAutoSpace) {
        hints |= WOWTYPE_KEY_HINT_NO_AUTO_SPACE;
    }
    return hints;
}

// ---------------------------------------------------------------- Composer 的回调：先排着，flush 时做

void TextService::insertText(const std::string &text) {
    ops_.push_back(Op{Op::Kind::Insert, widen(text), 0});
    if (const uint32_t last = lastCodepoint(text)) {
        lastInserted_ = last;
        // 同一个键里接着上屏的（标点跟在候选后面）看到的光标前的字是刚上屏的这个
        around_.prev = last;
    }
}

void TextService::setMarkedText(const std::string &text, int cursorBytes) {
    ops_.push_back(Op{Op::Kind::Mark, widen(text), utf16Offset(text, cursorBytes)});
}

void TextService::showCandidates(const CandidatePage *page) {
    popupRestorePending_ = false;
    if (window_) {
        window_->killTimer(kModeHintTimer);
    }
    modeHint_ = false;
    if (page) {
        page_ = *page;
    } else {
        page_.reset();
    }
    ++popupRevision_;
    pageDirty_ = true;
}

bool TextService::moveCaret(int delta) {
    if (!canEditAroundCaret()) {
        return false;
    }
    ops_.push_back(Op{Op::Kind::MoveCaret, L"", delta});
    return true;
}

bool TextService::deletePair() {
    if (!canEditAroundCaret()) {
        return false;
    }
    Op op{Op::Kind::DeletePair, L"", 0};
    op.previous = around_.prev;
    op.next = around_.next.value_or(0);
    ops_.push_back(std::move(op));
    return true;
}

// ---------------------------------------------------------------- 编辑会话里改文字

void TextService::flush(ITfContext *context) {
    if (ops_.empty() && !pageDirty_) return;
    if (!context) {
        ops_.clear();
        page_.reset();
        pageDirty_ = false;
        invalidatePopup();
        return;
    }
    if (!ops_.empty()) {
        auto batch = std::make_shared<EditBatch>();
        batch->context = context;
        batch->clientId = clientId_;
        batch->ops.swap(ops_);
        batch->generation = focusGeneration_;
        batch->epoch = activationEpoch_;
        editQueue_.push(std::move(batch));
    }
    if (pageDirty_) {
        pageDirty_ = false;
        requestPopup(true);
    }
    scheduleDeferred();
}

void TextService::finishCallback() {
    --callbackDepth_;
    if (--dispatchScopeDepth != 0) return;
    auto waiting = std::move(deferredServices);
    deferredServices.clear();
    if (deferredNeeded_) scheduleDeferred();
    for (auto &service : waiting) {
        if (service->deferredNeeded_) service->scheduleDeferred();
    }
}

void TextService::scheduleDeferred() {
    deferredNeeded_ = true;
    if (dispatchScopeDepth) {
        const auto found = std::find_if(deferredServices.begin(), deferredServices.end(),
                                        [this](const auto &service) { return service.Get() == this; });
        if (found == deferredServices.end()) deferredServices.emplace_back(this);
        return;
    }
    if (callbackDepth_ || deferredRunning_ || !window_) return;
    ComPtr<TextService> self(this);
    if (!window_->defer([self] { self->runDeferred(); })) {
        log(L"TSF deferred dispatch failed: " + std::to_wstring(GetLastError()));
    }
}

void TextService::runDeferred() {
    if (dispatchScopeDepth) {
        scheduleDeferred();
        return;
    }
    if (callbackDepth_ || deferredRunning_) return;
    deferredRunning_ = true;
    deferredNeeded_ = false;
    if (hideRequested_) {
        const bool animate = hideAnimated_;
        hideRequested_ = false;
        hideAnimated_ = false;
        if (window_) window_->hide(animate);
    }
    if (commitAnimation_) {
        commitAnimation_ = false;
        if (window_ && activated_ && threadFocused_) window_->animateCommit();
    }
    publishPopup();
    if (!editQueue_.empty()) {
        drainEdits();
    } else {
        readPopup();
    }
    if (sampleClipboardReady_ && editQueue_.empty() && !popupReads_.active() &&
        !popupReads_.pending() && !popupResult_) {
        CoreScope lock(*this);
        sampleClipboardReady_ = false;
        if (activated_ && threadFocused_ && around_.scopeKnown && !around_.password) {
            EngineHost::instance().sampleClipboard();
        }
    }
    const bool again = deferredNeeded_ || popupResult_.has_value() ||
                       (!editQueue_.active() && editQueue_.pending()) ||
                       (editQueue_.empty() && !popupReads_.active() && popupReads_.pending());
    deferredRunning_ = false;
    if (again) scheduleDeferred();
}

void TextService::requestPopup(bool contentChanged) {
    if (!activated_ || !threadFocused_ || !focusContext_ || !page_) {
        invalidatePopup(activated_ && threadFocused_);
        return;
    }
    if (popupReads_.request(popupRevision_, contentChanged)) scheduleDeferred();
}

void TextService::invalidatePopup(bool animate) {
    ++popupRevision_;
    popupReads_.cancel();
    popupResult_.reset();
    hideRequested_ = true;
    hideAnimated_ = animate;
    commitAnimation_ = false;
    scheduleDeferred();
}

bool TextService::popupCurrent(const PopupRequest &request) const {
    return activated_ && threadFocused_ && request.epoch == activationEpoch_ &&
           request.focusGeneration == focusGeneration_ && request.ticket.generation == popupRevision_ &&
           request.context.Get() == focusContext_.Get() && popupReads_.current(request.ticket);
}

bool TextService::popupInteractive() const {
    return activated_ && threadFocused_ && publishedEpoch_ == activationEpoch_ &&
           publishedFocus_ == focusGeneration_ && publishedRevision_ == popupRevision_;
}

void TextService::readPopup() {
    if (!activated_ || !threadFocused_ || !page_ || !focusContext_) {
        popupReads_.cancel();
        return;
    }
    const auto ticket = popupReads_.begin();
    if (!ticket) return;
    auto request = std::make_shared<PopupRequest>();
    request->ticket = *ticket;
    request->context = focusContext_;
    request->clientId = clientId_;
    request->epoch = activationEpoch_;
    request->focusGeneration = focusGeneration_;
    request->page = *page_;
    request->restoring = popupRestorePending_;
    {
        CoreScope lock(*this);
        const auto &config = EngineHost::instance().config();
        request->style = config.candidateStyle();
        request->accent = config.value("SettingsAccent");
        request->theme = config.value("SettingsTheme");
    }
    ComPtr<TextService> self(this);
    HRESULT result = E_FAIL;
    const HRESULT hr = EditSession::run(request->context.Get(), request->clientId, TF_ES_ASYNC | TF_ES_READ,
        [self, request](TfEditCookie ec) {
            CallbackScope scope(*self.Get());
            if (request->completed) return S_OK;
            request->completed = true;
            if (dispatchScopeDepth > 1) {
                if (self->popupReads_.finish(request->ticket)) self->requestPopup(true);
                self->scheduleDeferred();
                return S_OK;
            }
            if (self->popupCurrent(*request)) self->updateWindow(ec, request);
            if (!self->popupResult_ || self->popupResult_->request != request) {
                self->popupReads_.finish(request->ticket);
                self->scheduleDeferred();
            }
            return S_OK;
        }, &result);
    if (FAILED(hr) || FAILED(result)) {
        log(L"TSF popup read failed: " + std::to_wstring(FAILED(hr) ? hr : result));
        request->completed = true;
        if (popupReads_.finish(request->ticket)) {
            if (request->epoch == activationEpoch_ && request->ticket.generation == popupRevision_) {
                hideRequested_ = true;
                hideAnimated_ = false;
            }
            scheduleDeferred();
        }
    }
}

void TextService::publishPopup() {
    if (!popupResult_) return;
    auto result = std::move(*popupResult_);
    popupResult_.reset();
    const auto &request = *result.request;
    if (popupCurrent(request) && window_) {
        if (result.discardPage) {
            page_.reset();
            pageDirty_ = false;
            popupRestorePending_ = false;
        }
        if (result.valid) {
            popupRestorePending_ = false;
            anchor_ = result.anchor;
            anchorView_ = result.view;
            anchorValid_ = true;
            anchorUpdatedAt_ = result.updatedAt;
            window_->show(request.page, result.anchor, request.style, request.accent, request.theme);
            publishedEpoch_ = request.epoch;
            publishedFocus_ = request.focusGeneration;
            publishedRevision_ = request.ticket.generation;
        } else {
            anchor_ = RECT{};
            anchorView_.Reset();
            anchorValid_ = false;
            anchorUpdatedAt_ = 0;
            window_->hide();
        }
    }
    popupReads_.finish(request.ticket);
}

void TextService::drainEdits() {
    if (drainingEdits_) return;
    const auto batch = editQueue_.begin();
    if (!batch) return;
    drainingEdits_ = true;
    ComPtr<TextService> self(this);
    HRESULT result = E_FAIL;
    auto claimed = std::make_shared<bool>(false);
    const HRESULT hr = EditSession::run(
        batch->context.Get(), batch->clientId, TF_ES_ASYNC | TF_ES_READWRITE,
        [self, batch, claimed](TfEditCookie ec) {
            CallbackScope scope(*self.Get());
            if (*claimed || batch->completed) return S_OK;
            *claimed = true;
            if (dispatchScopeDepth > 1) {
                self->editQueue_.retry(batch);
                self->scheduleDeferred();
                return S_OK;
            }
            const uint64_t previousEpoch = self->applyingEpoch_;
            self->applyingEpoch_ = batch->epoch;
            const HRESULT applied = batch->cancelled ? S_OK : self->applyOps(ec, batch);
            self->applyingEpoch_ = previousEpoch;
            if (SUCCEEDED(applied) && batch->persistAfter) {
                CoreScope lock(*self.Get());
                auto &host = EngineHost::instance();
                host.save();
                host.flushStats();
            }
            if (FAILED(applied)) {
                if (self->composition_ && self->compositionEpoch_ == batch->epoch &&
                    sameObject(self->compositionContext_.Get(), batch->context.Get())) {
                    self->finishingComposition_ = true;
                    const HRESULT ended = self->composition_->EndComposition(ec);
                    self->finishingComposition_ = false;
                    if (SUCCEEDED(ended)) {
                        self->composition_.Reset();
                        self->compositionContext_.Reset();
                    }
                }
                self->editFailed(batch, applied);
            }
            batch->completed = true;
            self->editQueue_.complete(batch);
            self->scheduleDeferred();
            return applied;
        }, &result);
    if (!*claimed && !batch->completed && (FAILED(hr) || FAILED(result))) {
        *claimed = true;
        batch->completed = true;
        editQueue_.complete(batch);
        editFailed(batch, FAILED(hr) ? hr : result);
        scheduleDeferred();
    }
    drainingEdits_ = false;
}

void TextService::editFailed(const std::shared_ptr<EditBatch> &batch, HRESULT result) {
    CoreScope lock(*this);
    ITfContext *context = batch->context.Get();
    log(L"TSF edit failed; pending edits cancelled without replay, HRESULT=" + std::to_wstring(result));
    editQueue_.discard([context, epoch = batch->epoch](const EditBatch &entry) {
        return entry.epoch == epoch && sameObject(entry.context.Get(), context);
    });
    if (batch->epoch == activationEpoch_ && sameObject(context, focusContext_.Get()) && composer_) {
        composer_->cancel();
        ops_.clear();
        page_.reset();
        pageDirty_ = false;
        lastInserted_ = 0;
        around_ = Surroundings{};
        pendingDown_.reset();
        handledUp_.reset();
        EngineHost::instance().voice().cancel(this);
        ops_.clear();
        invalidatePopup();
    }
    if (composition_ && compositionEpoch_ == batch->epoch && sameObject(compositionContext_.Get(), context)) {
        abandonComposition_ = true;
        if (batch->epoch != activationEpoch_ || !sameObject(context, focusContext_.Get())) {
            log(L"TSF failed inactive composition detached locally; its owner retains the existing text");
            composition_.Reset();
            compositionContext_.Reset();
            abandonComposition_ = false;
        }
    }
}

HRESULT TextService::applyOps(TfEditCookie ec, const std::shared_ptr<EditBatch> &batch) {
    ITfContext *context = batch->context.Get();
    if (composition_ && (compositionEpoch_ != batch->epoch || !sameObject(compositionContext_.Get(), context))) {
        if (!abandonComposition_) return E_UNEXPECTED;
        log(L"TSF failed old composition detached locally; its owner retains the existing text");
        composition_.Reset();
        compositionContext_.Reset();
        abandonComposition_ = false;
    }
    if (composition_ && abandonComposition_) {
        finishingComposition_ = true;
        const HRESULT hr = composition_->EndComposition(ec);
        finishingComposition_ = false;
        if (FAILED(hr)) return hr;
        composition_.Reset();
        compositionContext_.Reset();
        abandonComposition_ = false;
    }
    bool inserted = false;
    for (const Op &op : batch->ops) {
        if (batch->cancelled) return S_OK;
        HRESULT hr = E_FAIL;
        switch (op.kind) {
        case Op::Kind::Insert: hr = commitText(ec, context, op.text); break;
        case Op::Kind::Mark: hr = setComposition(ec, context, op.text, op.value); break;
        case Op::Kind::MoveCaret: hr = applyCaretMove(ec, context, op.value); break;
        case Op::Kind::DeletePair: hr = applyDeletePair(ec, context, op.previous, op.next); break;
        }
        if (FAILED(hr)) return hr;
        if (op.kind == Op::Kind::Insert) {
            inserted = inserted || (!op.text.empty() && !op.sensitive);
            CoreScope lock(*this);
            if (op.hasStats) EngineHost::instance().recordCommit(narrow(op.text), op.source, op.scheme,
                                                                op.candidateIndex, op.sensitive);
            if (op.learned) EngineHost::instance().didCommit();
        }
    }
    if (batch->epoch == activationEpoch_ &&
        canUpdatePopup(threadFocused_, batch->cancelled, batch->generation == focusGeneration_,
                       sameObject(context, focusContext_.Get()))) {
        if (inserted && !terminating_) commitAnimation_ = true;
        requestPopup(false);
    }
    return S_OK;
}

HRESULT TextService::startComposition(TfEditCookie ec, ITfContext *context) {
    ComPtr<ITfInsertAtSelection> insert;
    ComPtr<ITfContextComposition> contextComposition;
    HRESULT hr = context->QueryInterface(IID_PPV_ARGS(&insert));
    if (FAILED(hr)) return hr;
    hr = context->QueryInterface(IID_PPV_ARGS(&contextComposition));
    if (FAILED(hr)) return hr;
    ComPtr<ITfRange> range;
    hr = insert->InsertTextAtSelection(ec, TF_IAS_QUERYONLY, nullptr, 0, &range);
    if (FAILED(hr) || !range) return FAILED(hr) ? hr : E_FAIL;
    ComPtr<ITfComposition> composition;
    hr = contextComposition->StartComposition(ec, range.Get(), static_cast<ITfCompositionSink *>(this), &composition);
    if (FAILED(hr) || !composition) return FAILED(hr) ? hr : E_FAIL;
    composition_ = composition;
    compositionContext_ = context;
    compositionEpoch_ = applyingEpoch_;
    return setSelection(ec, context, range.Get());
}

HRESULT TextService::commitText(TfEditCookie ec, ITfContext *context, const std::wstring &text) {
    if (!composition_ && FAILED(startComposition(ec, context))) {
        if (composition_) return E_FAIL;
        ComPtr<ITfInsertAtSelection> insert;
        ComPtr<ITfRange> range;
        HRESULT hr = context->QueryInterface(IID_PPV_ARGS(&insert));
        if (FAILED(hr)) return hr;
        hr = insert->InsertTextAtSelection(ec, 0, text.c_str(), static_cast<LONG>(text.size()), &range);
        if (FAILED(hr) || !range) return FAILED(hr) ? hr : E_FAIL;
        hr = range->Collapse(ec, TF_ANCHOR_END);
        return FAILED(hr) ? hr : setSelection(ec, context, range.Get());
    }
    if (!sameObject(compositionContext_.Get(), context)) return E_UNEXPECTED;
    ComPtr<ITfRange> range;
    HRESULT hr = composition_->GetRange(&range);
    if (FAILED(hr) || !range) return FAILED(hr) ? hr : E_FAIL;
    hr = range->SetText(ec, 0, text.c_str(), static_cast<LONG>(text.size()));
    if (FAILED(hr)) return hr;
    setAttribute(ec, context, range.Get(), false);
    hr = range->Collapse(ec, TF_ANCHOR_END);
    if (FAILED(hr)) return hr;
    hr = setSelection(ec, context, range.Get());
    if (FAILED(hr)) return hr;
    if (!terminating_) {
        finishingComposition_ = true;
        hr = composition_->EndComposition(ec);
        finishingComposition_ = false;
        if (FAILED(hr)) return hr;
    }
    composition_.Reset();
    compositionContext_.Reset();
    return S_OK;
}

HRESULT TextService::setComposition(TfEditCookie ec, ITfContext *context, const std::wstring &text, int cursor) {
    if (text.empty()) {
        if (!composition_) return S_OK;
        if (!sameObject(compositionContext_.Get(), context)) return E_UNEXPECTED;
        ComPtr<ITfRange> range;
        HRESULT hr = composition_->GetRange(&range);
        if (FAILED(hr) || !range) return FAILED(hr) ? hr : E_FAIL;
        hr = range->SetText(ec, 0, L"", 0);
        if (FAILED(hr)) return hr;
        if (!terminating_) {
            finishingComposition_ = true;
            hr = composition_->EndComposition(ec);
            finishingComposition_ = false;
            if (FAILED(hr)) return hr;
        }
        composition_.Reset();
        compositionContext_.Reset();
        return S_OK;
    }
    if (terminating_) return E_UNEXPECTED;
    const bool started = !composition_;
    if (started) {
        const HRESULT hr = startComposition(ec, context);
        if (FAILED(hr)) return hr;
    }
    if (!sameObject(compositionContext_.Get(), context)) return E_UNEXPECTED;
    ComPtr<ITfRange> range;
    HRESULT hr = composition_->GetRange(&range);
    if (FAILED(hr) || !range) return FAILED(hr) ? hr : E_FAIL;
    const bool changed = !sameCompositionText(ec, range.Get(), text);
    if (changed) {
        hr = range->SetText(ec, TF_ST_CORRECTION, text.c_str(), static_cast<LONG>(text.size()));
        if (FAILED(hr)) return hr;
    }
    if (started || changed) setAttribute(ec, context, range.Get(), true);
    ComPtr<ITfRange> caret;
    hr = range->Clone(&caret);
    if (FAILED(hr) || !caret) return FAILED(hr) ? hr : E_FAIL;
    hr = caret->Collapse(ec, TF_ANCHOR_START);
    if (FAILED(hr)) return hr;
    const int at = std::clamp(cursor, 0, static_cast<int>(text.size()));
    LONG moved = 0;
    hr = caret->ShiftEnd(ec, at, &moved, nullptr);
    if (FAILED(hr) || moved != at) return FAILED(hr) ? hr : E_FAIL;
    hr = caret->Collapse(ec, TF_ANCHOR_END);
    return FAILED(hr) ? hr : setSelection(ec, context, caret.Get());
}

HRESULT TextService::applyCaretMove(TfEditCookie ec, ITfContext *context, int delta) {
    ComPtr<ITfRange> range = selectionRange(ec, context);
    if (!range) return E_FAIL;
    HRESULT hr = range->Collapse(ec, delta < 0 ? TF_ANCHOR_START : TF_ANCHOR_END);
    if (FAILED(hr)) return hr;
    for (int remaining = delta; remaining != 0; remaining += delta < 0 ? 1 : -1) {
        std::u16string adjacent;
        hr = adjacentText(ec, range.Get(), delta < 0, adjacent);
        if (FAILED(hr)) return hr;
        const LONG units = delta < 0 ? -lastUtf16Width(adjacent) : firstUtf16Width(adjacent);
        if (units == 0) return E_FAIL;
        LONG moved = 0;
        hr = delta < 0 ? range->ShiftStart(ec, units, &moved, nullptr) : range->ShiftEnd(ec, units, &moved, nullptr);
        if (FAILED(hr) || moved != units) return FAILED(hr) ? hr : E_FAIL;
        hr = range->Collapse(ec, delta < 0 ? TF_ANCHOR_START : TF_ANCHOR_END);
        if (FAILED(hr)) return hr;
    }
    return setSelection(ec, context, range.Get());
}

HRESULT TextService::applyDeletePair(TfEditCookie ec, ITfContext *context, uint32_t previous, uint32_t next) {
    ComPtr<ITfRange> range = selectionRange(ec, context);
    if (!range) return E_FAIL;
    BOOL empty = FALSE;
    HRESULT hr = range->IsEmpty(ec, &empty);
    if (FAILED(hr) || !empty) return FAILED(hr) ? hr : E_FAIL;
    std::u16string before, after;
    hr = adjacentText(ec, range.Get(), true, before);
    if (FAILED(hr)) return hr;
    hr = adjacentText(ec, range.Get(), false, after);
    if (FAILED(hr)) return hr;
    if (lastUtf16Scalar(before) != previous || firstUtf16Scalar(after) != next || before.empty() || after.empty()) return E_FAIL;
    LONG moved = 0;
    const LONG left = -lastUtf16Width(before), right = firstUtf16Width(after);
    hr = range->ShiftStart(ec, left, &moved, nullptr);
    if (FAILED(hr) || moved != left) return FAILED(hr) ? hr : E_FAIL;
    hr = range->ShiftEnd(ec, right, &moved, nullptr);
    if (FAILED(hr) || moved != right) return FAILED(hr) ? hr : E_FAIL;
    hr = range->SetText(ec, 0, L"", 0);
    if (FAILED(hr)) return hr;
    hr = range->Collapse(ec, TF_ANCHOR_START);
    return FAILED(hr) ? hr : setSelection(ec, context, range.Get());
}

void TextService::setAttribute(TfEditCookie ec, ITfContext *context, ITfRange *range, bool on) {
    ComPtr<ITfProperty> property;
    if (inputAttribute_ == TF_INVALID_GUIDATOM || FAILED(context->GetProperty(GUID_PROP_ATTRIBUTE, &property))) {
        return;
    }
    if (!on) {
        const HRESULT hr = property->Clear(ec, range);
        if (FAILED(hr)) log(L"TSF optional display attribute clear failed: " + std::to_wstring(hr));
        return;
    }
    VARIANT value;
    VariantInit(&value);
    value.vt = VT_I4;
    value.lVal = static_cast<LONG>(inputAttribute_);
    const HRESULT hr = property->SetValue(ec, range, &value);
    if (FAILED(hr)) log(L"TSF optional display attribute update failed: " + std::to_wstring(hr));
}

void TextService::updateWindow(TfEditCookie ec, const std::shared_ptr<PopupRequest> &request) {
    ThreadDpiScope dpiScope;
    if (!popupCurrent(*request)) return;
    PopupResult result;
    result.request = request;
    if (request->restoring) {
        Surroundings scope;
        const auto selection = selectionRange(ec, request->context.Get());
        if (selection) readInputScope(ec, request->context.Get(), selection.Get(), scope);
        if (!popupCurrent(*request)) return;
        if (!scope.scopeKnown || scope.password) {
            result.discardPage = true;
            popupResult_ = std::move(result);
            scheduleDeferred();
            return;
        }
    }
    ComPtr<ITfRange> range;
    if (composition_ && compositionEpoch_ == request->epoch &&
        sameObject(compositionContext_.Get(), request->context.Get())) {
        composition_->GetRange(&range);
    } else {
        range = selectionRange(ec, request->context.Get());
    }
    RECT rect{};
    BOOL clipped = FALSE;
    HRESULT textExt = E_FAIL;
    if (range && SUCCEEDED(request->context->GetActiveView(&result.view)) && result.view) {
        textExt = result.view->GetTextExt(ec, range.Get(), &rect, &clipped);
    }
    if (!popupCurrent(*request)) return;
    const bool hasExtent = rect.bottom > rect.top || rect.right > rect.left;
    if (SUCCEEDED(textExt) && hasExtent) {
        result.anchor = rect;
        result.valid = true;
        result.updatedAt = GetTickCount64();
    } else {
        GUITHREADINFO info{};
        info.cbSize = sizeof info;
        HWND viewWindow = nullptr;
        if (result.view) result.view->GetWnd(&viewWindow);
        if (viewWindow && GetGUIThreadInfo(GetCurrentThreadId(), &info) && info.hwndCaret &&
            (info.hwndCaret == viewWindow || IsChild(viewWindow, info.hwndCaret))) {
            POINT topLeft{info.rcCaret.left, info.rcCaret.top};
            POINT bottomRight{info.rcCaret.right, info.rcCaret.bottom};
            if (ClientToScreen(info.hwndCaret, &topLeft) && ClientToScreen(info.hwndCaret, &bottomRight) &&
                (bottomRight.y > topLeft.y || bottomRight.x > topLeft.x)) {
                result.anchor = RECT{topLeft.x, topLeft.y, bottomRight.x, bottomRight.y};
                result.valid = true;
                result.updatedAt = GetTickCount64();
            }
        }
        if (!result.valid && popupLayoutMayRecover(textExt == TF_E_NOLAYOUT, SUCCEEDED(textExt), hasExtent) &&
            popupAnchorIsRecent(anchorValid_, GetTickCount64(), anchorUpdatedAt_, 500) &&
            sameObject(anchorView_.Get(), result.view.Get())) {
            result.anchor = anchor_;
            result.valid = true;
            result.updatedAt = anchorUpdatedAt_;
        }
    }
    if (!popupCurrent(*request)) return;
    popupResult_ = std::move(result);
    scheduleDeferred();
}

// ---------------------------------------------------------------- 组字被打断、换输入框

STDMETHODIMP TextService::OnCompositionTerminated(TfEditCookie ec, ITfComposition *composition) {
    CallbackScope scope(*this);
    if (finishingComposition_ || !sameObject(composition_.Get(), composition)) return S_OK;
    ComPtr<ITfContext> context = compositionContext_;
    const uint64_t epoch = compositionEpoch_;
    editQueue_.discard([&context, epoch](const EditBatch &batch) {
        return batch.epoch == epoch && sameObject(batch.context.Get(), context.Get());
    });
    HRESULT result = S_OK;
    if (epoch == activationEpoch_ && composer_ && sameObject(context.Get(), focusContext_.Get())) {
        auto batch = std::make_shared<EditBatch>();
        batch->context = context;
        batch->epoch = epoch;
        batch->generation = focusGeneration_;
        {
            CoreScope lock(*this);
            terminating_ = true;
            composer_->commitComposition();
            batch->ops.swap(ops_);
        }
        const uint64_t previousEpoch = applyingEpoch_;
        applyingEpoch_ = epoch;
        result = applyOps(ec, batch);
        applyingEpoch_ = previousEpoch;
        terminating_ = false;
        if (FAILED(result)) editFailed(batch, result);
    }
    if (sameObject(composition_.Get(), composition)) {
        composition_.Reset();
        compositionContext_.Reset();
        abandonComposition_ = false;
    }
    if (epoch == activationEpoch_) invalidatePopup();
    scheduleDeferred();
    return result;
}

void TextService::endComposition() {
    if (!composer_) return;
    ComPtr<ITfContext> context = focusContext_;
    composer_->commitComposition();
    flush(context.Get());
    if (window_) window_->killTimer(kTranslateTimer);
    page_.reset();
    pageDirty_ = false;
    invalidatePopup();
}

STDMETHODIMP TextService::OnSetFocus(ITfDocumentMgr *focus, ITfDocumentMgr *) {
    CoreScope lock(*this);
    const uint64_t focusSession = ++focusSession_;
    const uint64_t epoch = activationEpoch_;
    const auto callbackCurrent = [&] {
        return activated_ && focusSession == focusSession_ && epoch == activationEpoch_;
    };
    if (!callbackCurrent()) return S_OK;
    ComPtr<ITfContext> next;
    if (focus) {
        focus->GetTop(&next);
        if (!callbackCurrent()) return S_OK;
    }
    const bool matches = sameObject(next.Get(), focusContext_.Get());
    if (!callbackCurrent()) return S_OK;
    if (!matches) {
        EngineHost::instance().voice().cancel(this);
        if (!callbackCurrent()) return S_OK;
        endComposition();
        if (!callbackCurrent()) return S_OK;
        setFocusContext(next.Get());
        if (!callbackCurrent()) return S_OK;
    }
    around_ = Surroundings{};
    lastInserted_ = 0;
    sampleClipboardPending_ = next != nullptr;
    sampleClipboardReady_ = false;
    const HWND window = focus ? topLevelWindow(focus) : nullptr;
    if (!callbackCurrent()) return S_OK;
    if (focus) noteWindow(window, false);
    return S_OK;
}

STDMETHODIMP TextService::OnPushContext(ITfContext *context) {
    CoreScope lock(*this);
    ComPtr<ITfDocumentMgr> focus, owner;
    if (threadMgr_ && context && SUCCEEDED(threadMgr_->GetFocus(&focus)) && focus &&
        SUCCEEDED(context->GetDocumentMgr(&owner)) && sameObject(focus.Get(), owner.Get())) {
        return OnSetFocus(focus.Get(), nullptr);
    }
    return S_OK;
}

STDMETHODIMP TextService::OnPopContext(ITfContext *context) {
    CoreScope lock(*this);
    if (!sameObject(context, focusContext_.Get())) return S_OK;
    ComPtr<ITfDocumentMgr> focus;
    if (threadMgr_) threadMgr_->GetFocus(&focus);
    return OnSetFocus(focus.Get(), nullptr);
}

STDMETHODIMP TextService::OnLayoutChange(ITfContext *context, TfLayoutCode code, ITfContextView *) {
    CallbackScope scope(*this);
    if (!sameObject(context, focusContext_.Get())) return S_OK;
    if (code == TF_LC_DESTROY) {
        anchor_ = RECT{};
        anchorView_.Reset();
        anchorValid_ = false;
        anchorUpdatedAt_ = 0;
        invalidatePopup();
        return S_OK;
    }
    if (page_) requestPopup(false);
    return S_OK;
}

void TextService::noteWindow(HWND window, bool appChanged) {
    const bool moved = appChanged || (window && window != lastWindow_);
    if (window) {
        lastWindow_ = window;
    }
    // 打到一半切走又切回来（Alt+Tab）的接着打，不换模式
    if (!moved || !composer_ || composer_->hasPendingText()) {
        return;
    }
    sync();
    const Composer::Mode before = composer_->mode();
    composer_->applyWindowMode();
    if (composer_->mode() != before && langBar_) {
        langBar_->update();
    }
    flush(currentContext());
}

STDMETHODIMP TextService::OnSetThreadFocus() {
    CoreScope lock(*this);
    const uint64_t focusSession = ++focusSession_;
    const uint64_t epoch = activationEpoch_;
    const auto callbackCurrent = [&] {
        return activated_ && focusSession == focusSession_ && epoch == activationEpoch_;
    };
    if (!callbackCurrent()) return S_OK;
    ComPtr<ITfDocumentMgr> focus;
    ComPtr<ITfContext> next;
    if (threadMgr_) {
        const HRESULT hr = threadMgr_->GetFocus(&focus);
        if (!callbackCurrent()) return S_OK;
        if (SUCCEEDED(hr) && focus) {
            focus->GetTop(&next);
            if (!callbackCurrent()) return S_OK;
        }
    }
    const bool matches = sameObject(next.Get(), focusContext_.Get());
    if (!callbackCurrent()) return S_OK;
    if (!matches) {
        EngineHost::instance().voice().cancel(this);
        if (!callbackCurrent()) return S_OK;
        endComposition();
        if (!callbackCurrent()) return S_OK;
        setFocusContext(next.Get());
        if (!callbackCurrent()) return S_OK;
    }
    around_ = Surroundings{};
    lastInserted_ = 0;
    sampleClipboardPending_ = next != nullptr;
    sampleClipboardReady_ = false;
    threadFocused_ = true;
    // 从别的应用切回来：设了「默认中/英文」就定一次（WindowMode，#254）
    const HWND window = focus ? topLevelWindow(focus.Get()) : nullptr;
    if (!callbackCurrent()) return S_OK;
    if (focus) noteWindow(window, true);
    if (!callbackCurrent()) return S_OK;
    if (window_ && page_ && composer_ && composer_->hasPendingText()) {
        popupRestorePending_ = true;
        pageDirty_ = true;
        flush(currentContext());
    }
    return S_OK;
}

STDMETHODIMP TextService::OnKillThreadFocus() {
    CoreScope lock(*this);
    ++focusSession_;
    threadFocused_ = false;
    around_ = Surroundings{};
    sampleClipboardPending_ = false;
    sampleClipboardReady_ = false;
    EngineHost::instance().voice().cancel(this);
    flush(currentContext());
    invalidatePopup();
    EngineHost::instance().flushStats();
    return S_OK;
}

// ---------------------------------------------------------------- 显示属性

STDMETHODIMP TextService::EnumDisplayAttributeInfo(IEnumTfDisplayAttributeInfo **enumInfo) {
    if (!enumInfo) {
        return E_INVALIDARG;
    }
    *enumInfo = new (std::nothrow) wowtype::tsf::EnumDisplayAttributeInfo();
    return *enumInfo ? S_OK : E_OUTOFMEMORY;
}

STDMETHODIMP TextService::GetDisplayAttributeInfo(REFGUID guid, ITfDisplayAttributeInfo **info) {
    if (!info) {
        return E_INVALIDARG;
    }
    *info = nullptr;
    if (!IsEqualGUID(guid, kGuidDisplayAttributeInput)) {
        return E_INVALIDARG;
    }
    *info = new (std::nothrow) DisplayAttributeInfo();
    return *info ? S_OK : E_OUTOFMEMORY;
}

// ---------------------------------------------------------------- 模式、任务栏按钮、定时器

void TextService::modeChanged() {
    if (langBar_) {
        langBar_->update();
    }
    showModeHint();
}

void TextService::showModeHint() {
    // 切到中 / 英 / 译以后在光标下面亮一下，过一会儿收起；还有没上屏的字时不画（候选框正画着它们）
    if (!composer_ || composer_->hasPendingText() || !window_) {
        return;
    }
    CandidatePage hint;
    hint.aux = narrow(modeTooltip());
    page_ = hint;
    ++popupRevision_;
    pageDirty_ = true;
    modeHint_ = true;
    window_->setTimer(kModeHintTimer, kModeHintMs);
}

void TextService::onTimer(UINT_PTR id) {
    CoreScope lock(*this);
    if (!window_) {
        return;
    }
    if (id == kModeHintTimer) {
        window_->killTimer(kModeHintTimer);
        if (modeHint_) {
            modeHint_ = false;
            page_.reset();
            pageDirty_ = false;
            invalidatePopup(true);
        }
        return;
    }
    if (id == kVoiceTimer) {
        if (!voiceAllowed()) EngineHost::instance().voice().cancel(this);
        if (!EngineHost::instance().voice().poll()) {
            window_->killTimer(kVoiceTimer);
        }
        flush(currentContext());
        return;
    }
    if (id == kTranslateTimer) {
        if (!composer_) {
            window_->killTimer(kTranslateTimer);
            return;
        }
        readSurroundings(currentContext());
        const Composer::Mode modeBefore = composer_->mode();
        if (!allowsTranslation() && composer_->translating()) composer_->cancel();
        const uint32_t wake = composer_->pollTranslation();
        if (composer_->mode() != modeBefore) {
            // 单按 Shift 等双击等到了时间（#253）：这时才切，任务栏和提示跟上
            modeChanged();
        }
        flush(currentContext());
        if (wake == 0) {
            window_->killTimer(kTranslateTimer);
        }
    }
}

std::wstring TextService::modeLabel() {
    if (!composer_) {
        return L"中";
    }
    switch (composer_->mode()) {
    case Composer::Mode::English: return L"英";
    case Composer::Mode::Translate: return L"译";
    default: return L"中";
    }
}

std::wstring TextService::modeTooltip() {
    std::wstring label = modeLabel();
    if (composer_ && composer_->mode() == Composer::Mode::Translate) {
        if (WowtypeTranslator *translator = EngineHost::instance().translator()) {
            const char *tag = wowtype_translate_tag(translator, "");
            if (tag && *tag) {
                label += L" " + widen(tag);
            }
        }
    }
    return label;
}

void TextService::toggleModeFromButton() {
    CoreScope lock(*this);
    if (!composer_) {
        return;
    }
    sync();
    composer_->switchMode(composer_->mode() == Composer::Mode::Chinese ? Composer::Mode::English
                                                                       : Composer::Mode::Chinese);
    if (langBar_) {
        langBar_->update();
    }
    flush(currentContext());
}

std::vector<TextService::MenuItem> TextService::menuItems() {
    CoreScope lock(*this);
    const Composer::Mode mode = composer_ ? composer_->mode() : Composer::Mode::Chinese;
    const bool translate = composer_ && composer_->translateAvailable();
    const auto update = EngineHost::instance().availableUpdate();
    const auto radio = [&](Composer::Mode m) { return mode == m ? static_cast<DWORD>(TF_LBMENUF_RADIOCHECKED) : 0u; };
    std::vector<MenuItem> items;
    if (update) {
        // 新版本在设置窗口「常规」页下载安装（不在输入法所在的应用进程里装）
        items.push_back({kMenuUpdate, 0, L"有新版本 " + widen(*update) + L"，下载并安装…"});
        items.push_back({0, TF_LBMENUF_SEPARATOR, L""});
    }
    std::vector<MenuItem> rest = {
        {kMenuChinese, radio(Composer::Mode::Chinese), L"中文"},
        {kMenuEnglish, radio(Composer::Mode::English), L"英文"},
        {kMenuTranslate, radio(Composer::Mode::Translate) | (translate ? 0u : static_cast<DWORD>(TF_LBMENUF_GRAYED)),
         L"互译"},
        {0, TF_LBMENUF_SEPARATOR, L""},
        {kMenuSettings, 0, L"WowType 设置…"},
        {kMenuConfig, 0, L"打开设置文件（wowtype.conf）"},
        {kMenuDataDir, 0, L"打开数据目录"},
    };
    items.insert(items.end(), rest.begin(), rest.end());
    return items;
}

namespace {

/// 用记事本打开设置文件（没有就先建一个带说明的模板），存了以后下一次按键就生效。
void openConfigFile() {
    auto &host = EngineHost::instance();
    CreateDirectoryW(host.dataDir().c_str(), nullptr);
    const std::wstring path = host.configPath();
    if (!fileExists(path)) {
        std::ofstream out(path, std::ios::binary);
        out << Config::templateText();
    }
    ShellExecuteW(nullptr, L"open", L"notepad.exe", path.c_str(), nullptr, SW_SHOWNORMAL);
}

} // namespace

void TextService::menuCommand(UINT id) {
    auto &host = EngineHost::instance();
    CoreScope lock(*this);
    switch (id) {
    case kMenuChinese:
    case kMenuEnglish:
    case kMenuTranslate:
        if (composer_) {
            sync();
            composer_->switchMode(id == kMenuChinese   ? Composer::Mode::Chinese
                                  : id == kMenuEnglish ? Composer::Mode::English
                                                       : Composer::Mode::Translate);
            if (langBar_) {
                langBar_->update();
            }
            flush(currentContext());
        }
        break;
    case kMenuSettings: {
        // 设置窗口是安装目录里单独的程序（输入法在别人的进程里，不在这里开窗口）；没有就用记事本开设置文件
        const std::wstring exe = moduleDir() + L"\\wowtype-settings.exe";
        if (fileExists(exe)) {
            ShellExecuteW(nullptr, L"open", exe.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        } else {
            openConfigFile();
        }
        break;
    }
    case kMenuConfig:
        openConfigFile();
        break;
    case kMenuUpdate: {
        const std::wstring exe = moduleDir() + L"\\wowtype-settings.exe";
        if (fileExists(exe)) {
            ShellExecuteW(nullptr, L"open", exe.c_str(), L"--update", nullptr, SW_SHOWNORMAL);
        } else {
            ShellExecuteW(nullptr, L"open", L"https://github.com/Gloridust/WowType/releases", nullptr, nullptr, SW_SHOWNORMAL);
        }
        break;
    }
    case kMenuDataDir:
        CreateDirectoryW(host.dataDir().c_str(), nullptr);
        ShellExecuteW(nullptr, L"open", host.dataDir().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        break;
    default:
        break;
    }
}

} // namespace wowtype::tsf
