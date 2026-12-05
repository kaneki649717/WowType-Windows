// Applied ONLY after complete v5 + privacy + cold Composer materialization.
// A dictionary becoming ready never grants permission to commit into a host.
import { readFileSync } from 'node:fs';
import { edit } from './preview-edit.mjs';

edit('windows/src/tsf/text_service.h', s => {
  s.replace('    void stopWatchingEngine();', `    void stopWatchingEngine();
    bool coldEngineInputCurrent(const FocusReadIdentity &read, uint64_t keyboardFocus, ITfContext *context);
    bool deferredEngineIdentityCurrent(ITfContext *context) const;
    bool deferredEngineWriteCurrent(TfEditCookie ec, ITfContext *context);`);
  s.replace('    ULONGLONG engineReadyDeadline_ = 0;', `    ULONGLONG engineReadyDeadline_ = 0;
    uint64_t engineReadyKeyboardFocus_ = 0, engineReadySerial_ = 0;
    bool engineReadySlow_ = false;
    std::shared_ptr<EditBatch> applyingColdInput_;`);
  s.replace('        std::optional<FocusReadIdentity> hostFocus;', `        std::optional<FocusReadIdentity> hostFocus;
        bool coldInput = false;
        uint64_t coldKeyboardFocus = 0;
        Microsoft::WRL::ComPtr<ITfContext> coldFocus;`);
  s.replace('    void flush(ITfContext *context, std::optional<FocusReadIdentity> hostFocus = {});',
            '    void flush(ITfContext *context, std::optional<FocusReadIdentity> hostFocus = {}, bool coldInput = false);');
});

edit('windows/src/tsf/text_service_preview.inc', s => {
  s.replace(`void TextService::watchColdEngine() {
    if (!window_ || !activated_ || !threadFocused_ || !composer_ || composer_->hasEngine() ||
        !composer_->isComposing()) return;
    if (engineReadyDeadline_) return;
    engineReadyIdentity_ = {activationEpoch_, focusGeneration_, focusSession_};
    engineReadyDeadline_ = GetTickCount64() + 2500;
    window_->setTimer(kEngineReadyTimer, 32);
}`, `void TextService::watchColdEngine() {
    if (!window_ || !activated_ || !threadFocused_ || !composer_ ||
        (!composer_->isComposing() && !composer_->hasDeferredEngineInput()) ||
        (composer_->hasEngine() && !composer_->hasDeferredEngineInput())) return;
    if (engineReadyDeadline_) return;
    ++engineReadySerial_;
    engineReadyIdentity_ = {activationEpoch_, focusGeneration_, focusSession_};
    engineReadyKeyboardFocus_ = keyboardFocusGeneration_;
    engineReadySlow_ = false;
    engineReadyDeadline_ = GetTickCount64() + 2500;
    window_->setTimer(kEngineReadyTimer, 32);
}`);
  s.replace(`void TextService::stopWatchingEngine() {
    engineReadyDeadline_ = 0;
    if (window_) window_->killTimer(kEngineReadyTimer);
}`, `void TextService::stopWatchingEngine() {
    ++engineReadySerial_;
    engineReadyDeadline_ = 0;
    engineReadySlow_ = false;
    if (window_) window_->killTimer(kEngineReadyTimer);
}`);
  s.replace(`void TextService::pollColdEngine() {
    if (!engineReadyDeadline_ || GetTickCount64() >= engineReadyDeadline_ || !composer_ ||
        !composer_->isComposing() || composer_->hasEngine()) {
        stopWatchingEngine();
        return;
    }
    auto context = focusContext_;
    if (!context || !inputReadCurrent(engineReadyIdentity_, context.Get())) {
        stopWatchingEngine();
        return;
    }
    auto *engine = EngineHost::instance().engine();
    if (!engine) return;
    // Re-read scope before the first candidate snapshot becomes available.
    readSurroundings(context.Get());
    if (inputReadCurrent(engineReadyIdentity_, context.Get())) {
        composer_->setEngine(engine);
        flush(context.Get());
    }
    stopWatchingEngine();
}`, `// Every caller must recheck pure identity after return: local COM Release
// calls may reenter even after the final GetForeground result was obtained.
bool TextService::coldEngineInputCurrent(const FocusReadIdentity &read, uint64_t keyboardFocus,
                                         ITfContext *context) {
    // Capture pure scalar identity BEFORE any pinning AddRef can reenter.
    const auto *composer = composer_.get();
    const auto client = clientId_;
    const auto *threadIdentity = threadMgr_.Get();
    const auto *focusIdentityPointer = focusContext_.Get();
    const auto current = [&] {
        return activated_ && threadFocused_ && keySinkAdvised_ && composer && composer_.get() == composer &&
               threadIdentity && threadMgr_.Get() == threadIdentity && clientId_ == client &&
               focusIdentityPointer && focusContext_.Get() == focusIdentityPointer && context &&
               read.epoch == activationEpoch_ && read.generation == focusGeneration_ &&
               read.session == focusSession_ && keyboardFocus == keyboardFocusGeneration_ && !around_.password;
    };
    if (!current()) return false;
    const auto thread = threadMgr_;
    if (!current()) return false;
    const auto focus = focusContext_;
    if (!current()) return false;
    const ComPtr<ITfContext> input(context);
    if (!current()) return false;
    ComPtr<IUnknown> inputIdentity, focusIdentity, topIdentity;
    if (input.As(&inputIdentity) != S_OK || !inputIdentity || !current()) return false;
    if (focus.As(&focusIdentity) != S_OK || !focusIdentity || !current() || inputIdentity != focusIdentity) return false;
    BOOL focused = FALSE;
    if (thread->IsThreadFocus(&focused) != S_OK || !focused || !current()) return false;
    ComPtr<ITfDocumentMgr> document;
    ComPtr<ITfContext> top;
    if (thread->GetFocus(&document) != S_OK || !document || !current()) return false;
    if (document->GetTop(&top) != S_OK || !top || !current()) return false;
    if (top.As(&topIdentity) != S_OK || !topIdentity || !current() || inputIdentity != topIdentity) return false;
    TF_STATUS status{};
    if (input->GetStatus(&status) != S_OK || !current() ||
        (status.dwDynamicFlags & (TF_SD_READONLY | TF_SD_LOADING))) return false;
    ComPtr<ITfCompartmentMgr> inputCompartments;
    if (input.As(&inputCompartments) != S_OK || !inputCompartments || !current()) return false;
    for (const GUID &guid : {GUID_COMPARTMENT_KEYBOARD_DISABLED, GUID_COMPARTMENT_EMPTYCONTEXT}) {
        ComPtr<ITfCompartment> compartment;
        if (inputCompartments->GetCompartment(guid, &compartment) != S_OK || !compartment || !current()) return false;
        VARIANT value;
        VariantInit(&value);
        const HRESULT hr = compartment->GetValue(&value);
        const bool absent = (hr == S_FALSE || hr == S_OK) && value.vt == VT_EMPTY;
        const bool enabled = hr == S_OK && value.vt == VT_I4 && value.lVal == 0;
        VariantClear(&value);
        if (!current() || (!absent && !enabled)) return false;
    }
    ComPtr<ITfCompartmentMgr> compartments;
    ComPtr<ITfCompartment> keyboard;
    ComPtr<ITfKeystrokeMgr> keystrokes;
    if (thread.As(&compartments) != S_OK || !compartments || !current()) return false;
    if (compartments->GetCompartment(GUID_COMPARTMENT_KEYBOARD_OPENCLOSE, &keyboard) != S_OK || !keyboard || !current()) return false;
    if (thread.As(&keystrokes) != S_OK || !keystrokes || !current()) return false;
    VARIANT value;
    VariantInit(&value);
    const HRESULT opened = keyboard->GetValue(&value);
    const bool open = opened == S_OK && value.vt == VT_I4 && value.lVal != 0;
    VariantClear(&value);
    if (!current() || !open) return false;
    CLSID foreground{};
    const HRESULT owner = keystrokes->GetForeground(&foreground);
    return current() && owner == S_OK && IsEqualCLSID(foreground, kClsidTextService);
}

bool TextService::deferredEngineIdentityCurrent(ITfContext *context) const {
    const auto &batch = applyingColdInput_;
    if (!batch) return true;
    return !batch->cancelled && batch->hostFocus && activated_ && threadFocused_ && keySinkAdvised_ && composer_ &&
           batch->context.Get() == context && batch->coldFocus.Get() == focusContext_.Get() &&
           batch->hostFocus->epoch == activationEpoch_ && batch->hostFocus->generation == focusGeneration_ &&
           batch->hostFocus->session == focusSession_ && batch->coldKeyboardFocus == keyboardFocusGeneration_;
}

bool TextService::deferredEngineWriteCurrent(TfEditCookie ec, ITfContext *context) {
    const auto batch = applyingColdInput_;
    if (!batch) return true; // No changes to existing non-deferred write semantics.
    if (!deferredEngineIdentityCurrent(context)) return false;
    const auto *composer = composer_.get();
    const auto *thread = threadMgr_.Get();
    const auto client = clientId_;
    // Re-check application scope INSIDE the actual edit session. No nested edit
    // session, no neighboring text, and no failed VT_EMPTY promoted to Known.
    TF_SELECTION selection{};
    ULONG fetched = 0;
    const HRESULT selected = context->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &selection, &fetched);
    ComPtr<ITfRange> range;
    range.Attach(selection.range);
    if (selected != S_OK || fetched != 1 || !range || !deferredEngineIdentityCurrent(context)) return false;
    Surroundings found;
    readInputScope(ec, context, range.Get(), found);
    if (found.password || !deferredEngineIdentityCurrent(context)) return false;
    // Release the selection before the final ownership probe, not after it.
    range.Reset();
    if (!deferredEngineIdentityCurrent(context)) return false;
    // Unknown still allows only local composition, with sticky privacy hints.
    const bool allowed = coldEngineInputCurrent(*batch->hostFocus, batch->coldKeyboardFocus, context);
    return allowed && client == clientId_ && thread == threadMgr_.Get() && composer == composer_.get() &&
           deferredEngineIdentityCurrent(context);
}

void TextService::pollColdEngine() {
    const auto serial = engineReadySerial_;
    const auto read = engineReadyIdentity_;
    const auto keyboardFocus = engineReadyKeyboardFocus_;
    const auto *composer = composer_.get();
    const auto *thread = threadMgr_.Get();
    const auto *focus = focusContext_.Get();
    const auto client = clientId_;
    const auto current = [&] {
        return engineReadyDeadline_ && serial == engineReadySerial_ && composer && composer_.get() == composer &&
               thread == threadMgr_.Get() && focus == focusContext_.Get() && client == clientId_ &&
               activated_ && threadFocused_ && keySinkAdvised_ && read.epoch == activationEpoch_ &&
               read.generation == focusGeneration_ && read.session == focusSession_ &&
               keyboardFocus == keyboardFocusGeneration_;
    };
    const auto stopCurrent = [&] { if (serial == engineReadySerial_) stopWatchingEngine(); };
    if (!current() || (!composer_->isComposing() && !composer_->hasDeferredEngineInput())) {
        stopCurrent();
        return;
    }
    const auto context = focusContext_;
    auto *engine = EngineHost::instance().engine();
    if (!engine) {
        if (!engineReadySlow_ && GetTickCount64() >= engineReadyDeadline_) {
            engineReadySlow_ = true;
            if (window_) window_->setTimer(kEngineReadyTimer, 250);
        }
        return; // Deadline means backoff, never loss of an accepted Space.
    }
    if (!context || !inputReadCurrent(read, context.Get()) || !current()) { stopCurrent(); return; }
    readSurroundings(context.Get());
    if (!current()) return;
    if (around_.password) {
        composer_->cancel();
        flush(context.Get(), read);
        stopCurrent();
        return;
    }
    // Attach may refresh UI, but Composer setEngine never consumes the FIFO.
    composer_->setEngine(engine);
    if (!current() || !coldEngineInputCurrent(read, keyboardFocus, context.Get()) || !current()) {
        stopCurrent();
        return;
    }
    composer_->resumeDeferredEngineInput();
    if (current()) flush(context.Get(), read, true);
    stopCurrent();
}`);
});

edit('windows/src/tsf/text_service.cpp', s => {
  s.replace('void TextService::flush(ITfContext *context, std::optional<FocusReadIdentity> hostFocus) {',
            'void TextService::flush(ITfContext *context, std::optional<FocusReadIdentity> hostFocus, bool coldInput) {');
  s.replace('        batch->hostFocus = hostFocus;', `        batch->hostFocus = hostFocus;
        batch->coldInput = coldInput;
        batch->coldKeyboardFocus = keyboardFocusGeneration_;
        if (coldInput) batch->coldFocus = focusContext_;`);
  s.replace('    if (batch->hostFocus && !liveHostFocus(*batch->hostFocus, context)) return S_OK;', `    if (batch->hostFocus && !liveHostFocus(*batch->hostFocus, context)) return S_OK;
    auto previousCold = std::exchange(applyingColdInput_, batch->coldInput ? batch : nullptr);
    struct RestoreCold {
        std::shared_ptr<EditBatch> &target;
        std::shared_ptr<EditBatch> previous;
        ~RestoreCold() { target = std::move(previous); }
    } restoreCold{applyingColdInput_, std::move(previousCold)};
    if (!deferredEngineWriteCurrent(ec, context) || !deferredEngineIdentityCurrent(context)) return S_OK;`);
});

// Retain exact staged-source checks while limiting guards to native write
// methods. Ordinary batches take the pure fast path and retain old behavior.
const path = 'windows/src/tsf/text_service.cpp';
function scoped(start, end, changes) {
  const text = readFileSync(path, 'utf8');
  const at = text.indexOf(start), stop = text.indexOf(end, at + start.length);
  if (at < 0 || stop < 0 || text.indexOf(start, at + 1) !== -1) throw new Error(`Bad native scope: ${start}`);
  const old = text.slice(at, stop);
  let next = old;
  for (const [before, after] of changes) {
    const i = next.indexOf(before);
    if (i < 0 || next.indexOf(before, i + 1) !== -1) throw new Error(`Bad scoped native anchor: ${before}`);
    next = next.slice(0, i) + after + next.slice(i + before.length);
  }
  edit(path, s => s.replace(old, next));
}
const guard = 'if (!deferredEngineWriteCurrent(ec, context) || !deferredEngineIdentityCurrent(context)) return E_ABORT;';
scoped('HRESULT TextService::startComposition(', '\nHRESULT TextService::commitText(', [
  ['    hr = contextComposition->StartComposition(', '    ' + guard + '\n    hr = contextComposition->StartComposition('],
  ['    composition_ = composition;', '    if (!deferredEngineIdentityCurrent(context)) return E_ABORT;\n    composition_ = composition;'],
  ['    return setSelection(ec, context, range.Get());', '    ' + guard + '\n    return setSelection(ec, context, range.Get());'],
]);
scoped('HRESULT TextService::commitText(', '\nHRESULT TextService::setComposition(', [
  ['        hr = insert->InsertTextAtSelection(ec, 0,', '        ' + guard + '\n        hr = insert->InsertTextAtSelection(ec, 0,'],
  ['        return FAILED(hr) ? hr : setSelection(ec, context, range.Get());', '        if (FAILED(hr)) return hr;\n        ' + guard + '\n        return setSelection(ec, context, range.Get());'],
  ['    hr = range->SetText(ec, 0, text.c_str(),', '    ' + guard + '\n    hr = range->SetText(ec, 0, text.c_str(),'],
  ['    hr = setSelection(ec, context, range.Get());', '    ' + guard + '\n    hr = setSelection(ec, context, range.Get());'],
  ['        finishingComposition_ = true;', '        ' + guard + '\n        finishingComposition_ = true;'],
]);
scoped('HRESULT TextService::setComposition(', '\nHRESULT TextService::applyCaretMove(', [
  ['        hr = range->SetText(ec, 0, L"", 0);', '        ' + guard + '\n        hr = range->SetText(ec, 0, L"", 0);'],
  ['            finishingComposition_ = true;', '            ' + guard + '\n            finishingComposition_ = true;'],
  ['        hr = range->SetText(ec, TF_ST_CORRECTION,', '        ' + guard + '\n        hr = range->SetText(ec, TF_ST_CORRECTION,'],
  ['    return FAILED(hr) ? hr : setSelection(ec, context, caret.Get());', '    if (FAILED(hr)) return hr;\n    ' + guard + '\n    return setSelection(ec, context, caret.Get());'],
]);
scoped('HRESULT TextService::applyCaretMove(', '\nHRESULT TextService::applyDeletePair(', [
  ['    return setSelection(ec, context, range.Get());', '    ' + guard + '\n    return setSelection(ec, context, range.Get());'],
]);
scoped('HRESULT TextService::applyDeletePair(', '\nvoid TextService::setAttribute(', [
  ['    hr = range->SetText(ec, 0, L"", 0);', '    ' + guard + '\n    hr = range->SetText(ec, 0, L"", 0);'],
  ['    return FAILED(hr) ? hr : setSelection(ec, context, range.Get());', '    if (FAILED(hr)) return hr;\n    ' + guard + '\n    return setSelection(ec, context, range.Get());'],
]);
scoped('void TextService::setAttribute(', '\nvoid TextService::updateWindow(', [
  ['        const HRESULT hr = property->Clear(ec, range);', '        if (!deferredEngineWriteCurrent(ec, context) || !deferredEngineIdentityCurrent(context)) return;\n        const HRESULT hr = property->Clear(ec, range);'],
  ['    const HRESULT hr = property->SetValue(ec, range, &value);', '    if (!deferredEngineWriteCurrent(ec, context) || !deferredEngineIdentityCurrent(context)) return;\n    const HRESULT hr = property->SetValue(ec, range, &value);'],
]);
console.log('Cold host materialization: strict ownership + write-time fences; runtime acceptance still required.');
