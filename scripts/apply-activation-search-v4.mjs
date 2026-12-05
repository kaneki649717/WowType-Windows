// Applied on the cloud runner AFTER all v3 preview edits. No local build tree.
import { edit } from './preview-edit.mjs';

edit('windows/src/tsf/text_service.h', (s) => {
  s.replace('#include "host_candidate_list.h"', '#include "host_candidate_list.h"\n#include "keyboard_startup.h"');
  s.replace('    STDMETHODIMP OnSetFocus(BOOL) override { return S_OK; }', '    STDMETHODIMP OnSetFocus(BOOL foreground) override;');
  s.replace('    void setKeyboardOpen(bool open);', '    void initializeKeyboardForInput(ITfContext *context);\n    void recordKeyGate(unsigned gate);');
  s.replace('    bool activated_ = false;', '    bool activated_ = false;\n    KeyboardStartup keyboardStartup_;\n    uint64_t keyboardFocusGeneration_ = 0;\n    unsigned lastKeyGate_ = ~0u;\n    unsigned lastCandidateRoute_ = ~0u;');
});

edit('windows/src/tsf/text_service.cpp', (s) => {
  s.replace('#include "langbar.h"', '#include "langbar.h"\n#include "tsf_status.h"');
  s.replace('    activated_ = true;\n    threadMgr_ = threadMgr;', '    activated_ = true;\n    keyboardStartup_.activate();\n    lastKeyGate_ = lastCandidateRoute_ = ~0u;\n    tsfStatus(TsfStatus::Activation, S_OK, flags);\n    threadMgr_ = threadMgr;');
  s.replace('        source->AdviseSink(__uuidof(ITfThreadMgrEventSink), static_cast<ITfThreadMgrEventSink *>(this),\n                           &threadMgrSinkCookie_);', '        const HRESULT managerSink = source->AdviseSink(__uuidof(ITfThreadMgrEventSink), static_cast<ITfThreadMgrEventSink *>(this),\n                           &threadMgrSinkCookie_);\n        tsfStatus(TsfStatus::ThreadSubscription, managerSink);');
  s.replace('        source->AdviseSink(__uuidof(ITfThreadFocusSink), static_cast<ITfThreadFocusSink *>(this),\n                           &threadFocusSinkCookie_);', '        const HRESULT focusSink = source->AdviseSink(__uuidof(ITfThreadFocusSink), static_cast<ITfThreadFocusSink *>(this),\n                           &threadFocusSinkCookie_);\n        tsfStatus(TsfStatus::FocusSubscription, focusSink);');
  s.replace('        keySinkAdvised_ =\n            SUCCEEDED(keystrokes->AdviseKeyEventSink(clientId_, static_cast<ITfKeyEventSink *>(this), TRUE));', '        const HRESULT keySink = keystrokes->AdviseKeyEventSink(clientId_, static_cast<ITfKeyEventSink *>(this), TRUE);\n        keySinkAdvised_ = SUCCEEDED(keySink);\n        tsfStatus(TsfStatus::KeySubscription, keySink);');
  s.replace('    setKeyboardOpen(true);', '    // Initialize the shared compartment on the first eligible key, after\n    // Windows has associated the focused input context and foreground TIP.');
  s.replace('    activated_ = false;\n    sampleClipboardPending_ = false;', '    activated_ = false;\n    keyboardStartup_.deactivate();\n    tsfStatus(TsfStatus::Deactivation);\n    sampleClipboardPending_ = false;');
  s.replace(`void TextService::setKeyboardOpen(bool open) {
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
`, '');
  const down = `    sync();
    if (keyboardDisabled(context) || !keyboardOpen()) {
        return false;
    }
    if (!inputReadCurrent({epoch, generation, focusSession}, context)) return false;
    readSurroundings(context);
    if (!inputReadCurrent({epoch, generation, focusSession}, context)) return false;`;
  const gate = `    const auto currentKey = [&] {
        const bool current = inputReadCurrent({epoch, generation, focusSession}, context);
        return current && composer_ && keyboardFocus == keyboardFocusGeneration_;
    };
    if (keyboardDisabled(context)) { recordKeyGate(2); return false; }
    if (!currentKey()) { recordKeyGate(3); return false; }
    readSurroundings(context);
    if (!currentKey()) { recordKeyGate(3); return false; }
    initializeKeyboardForInput(context);
    if (!currentKey()) { recordKeyGate(3); return false; }
    const bool open = keyboardOpen();
    if (!currentKey()) { recordKeyGate(3); return false; }
    if (!open) { recordKeyGate(4); return false; }
    recordKeyGate(0);`;
  s.replace(down, '    sync();\n' + gate);
  s.replace(`    if (keyboardDisabled(context) || !keyboardOpen()) {
        return false;
    }
    if (!inputReadCurrent({epoch, generation, focusSession}, context)) return false;
    readSurroundings(context);
    if (!inputReadCurrent({epoch, generation, focusSession}, context)) return false;`, gate);
  s.replace(`    if (!composer_ || !reconcileKeyFocus(context) || !composer_) {
        return false;
    }
    const uint64_t focusSession = focusSession_;
    const uint64_t epoch = activationEpoch_;
    if (context`, `    if (!composer_ || !reconcileKeyFocus(context) || !composer_) {
        recordKeyGate(1);
        return false;
    }
    const uint64_t focusSession = focusSession_;
    const uint64_t epoch = activationEpoch_;
    const uint64_t keyboardFocus = keyboardFocusGeneration_;
    if (context`);
  s.replace('    const auto &configuredVoiceKey = host.voice().key();', '    const uint64_t keyboardFocus = keyboardFocusGeneration_;\n    const auto &configuredVoiceKey = host.voice().key();');
  s.replace('        if (!nativeCandidatesAllowed() || (uiElementOnly_ && request.page.texts.empty())) {', `        const unsigned route = !nativeCandidatesAllowed() ? 1u : result.valid ? 2u : 3u;
        if (route != lastCandidateRoute_) {
            lastCandidateRoute_ = route;
            tsfStatus(TsfStatus::CandidateRoute, S_OK, route);
        }
        if (!nativeCandidatesAllowed() || (uiElementOnly_ && request.page.texts.empty())) {`);
  s.replace('            if (hostConversionPage_ && !window_->visible()) trace(L"TSF candidate native draw did not become visible");', '            if (hostConversionPage_) tsfStatus(TsfStatus::CandidatePaint, S_OK, window_->visible() ? 1u : 0u);');
  s.replace('            if (hostConversionPage_) trace(L"TSF candidate has no anchor in the active view");', '            if (hostConversionPage_) tsfStatus(TsfStatus::CandidateLayout, S_FALSE, result.layoutUnavailable ? 1u : 0u);');
  s.replace('#include "text_service_preview.inc"', '#include "text_service_preview.inc"\n#include "text_service_startup.inc"');
});

edit('windows/src/tsf/host_candidate_list.h', (s) => {
  s.replace('        if (!hasShowRequest_) nativeAllowed_ = show != FALSE;', '        // BeginUIElement returns the authoritative initial presentation choice.\n        nativeAllowed_ = show != FALSE;');
  s.replace('return connected_ && !integrated_ && !beginDenied_ && nativeAllowed_;', 'return connected_ && !beginDenied_ && nativeAllowed_;');
  s.replace('        hasShowRequest_ = true;\n', '');
  s.replace('    bool hasShowRequest_ = false;\n', '');
  s.replace(`        if (!integrated_) {
            integrated_ = true;
            if (onShowChanged) onShowChanged();
        }`, `        // Keyboard integration is NOT permission to hide the native UI.
        // Only BeginUIElement(pbShow) and explicit Show control presentation.
        integrated_ = true;`);
});

edit('windows/src/tsf/text_service_preview.inc', (s) => {
  s.replace('        BOOL show = uiElementOnly_ ? FALSE : TRUE;', '        // UIELEMENTENABLEDONLY selects capable TIPs; it is not a hide command.\n        // The host negotiates actual visibility through BeginUIElement.\n        BOOL show = TRUE;');
  s.replace('        trace(L"TSF candidate BeginUIElement result=" + std::to_wstring(hr) + L", native=" + std::to_wstring(show));', '        tsfStatus(TsfStatus::CandidateBegin, hr, show ? 1u : 0u);');
  s.replace('            trace(L"TSF candidate host first update result=" + std::to_wstring(updated));', '            tsfStatus(TsfStatus::CandidateUpdate, updated, 1);');
  s.replace('            if (FAILED(updated)) trace(L"TSF candidate host update failed: " + std::to_wstring(updated));', '            if (FAILED(updated)) tsfStatus(TsfStatus::CandidateUpdate, updated, 2);');
});

edit('windows/test.sh', (s) => {
  s.replace('\n"$OUT/wowtype-windows-tsf-contract-test"\n', '\n"$OUT/wowtype-windows-tsf-contract-test"\n"$CXX" "${FLAGS[@]}" windows/tests/keyboard_startup_test.cpp -o "$OUT/wowtype-keyboard-startup-test"\n"$OUT/wowtype-keyboard-startup-test"\n');
});
