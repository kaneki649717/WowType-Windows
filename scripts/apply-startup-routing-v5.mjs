// Applied after all v4 scripts, BEFORE scope/privacy scripts. Real Windows
// cold-start probes reproduce v4's closed-keyboard failure with unreadable scope.
import { edit } from './preview-edit.mjs';

edit('windows/src/tsf/keyboard_startup.h', (s) => {
  s.replace('bool disabled, bool knownScope, bool password)', 'bool disabled, bool /*knownScope*/, bool password)');
  s.replace('return active && ownsKeyboard && currentDocument && !disabled && knownScope && !password;', `// InputScope governs privacy-sensitive features, not whether a writable
    // focused text context can receive ordinary local keyboard composition.
    // Unknown is never promoted to Known; NO_LEARN/NO_TRANSLATE still apply.
    return active && ownsKeyboard && currentDocument && !disabled && !password;`);
});

edit('windows/src/tsf/tsf_status.h', (s) => {
  s.replace('    CandidateUpdate, CandidateRoute, CandidateLayout, CandidatePaint', '    CandidateUpdate, CandidateRoute, CandidateLayout, CandidatePaint, InputScope, ContextStatus');
});

edit('windows/src/tsf/text_service.h', (s) => {
  s.replace('    unsigned lastCandidateRoute_ = ~0u;', '    unsigned lastCandidateRoute_ = ~0u;\n    HRESULT lastContextStatusResult_ = E_UNEXPECTED;\n    DWORD lastContextStatusFlags_ = ~0u;');
});

edit('windows/src/tsf/text_service_startup.inc', (s) => {
  s.replace('    if (!current() || !around_.scopeKnown || around_.password) return;', `    // A host may legally omit InputScope or deny optional surrounding-text
    // reads. These are not keyboard-disable requests. Preserve Unknown for all
    // learning/translation/clipboard policies, but do not deadlock routing.
    if (!current() || around_.password) return;`);
  s.replace('    ComPtr<ITfKeystrokeMgr> keystrokes;\n    hr = thread.As(&keystrokes);', `    // Context editability is supplied by TSF, independent of a collapsed
    // selection or whether optional neighboring text can be read.
    TF_STATUS status{};
    hr = input->GetStatus(&status);
    if (!current()) return;
    if (hr != lastContextStatusResult_ || status.dwDynamicFlags != lastContextStatusFlags_) {
        lastContextStatusResult_ = hr;
        lastContextStatusFlags_ = status.dwDynamicFlags;
        tsfStatus(TsfStatus::ContextStatus, hr, status.dwDynamicFlags);
    }
    if (hr != S_OK || (status.dwDynamicFlags & (TF_SD_READONLY | TF_SD_LOADING))) return;

    ComPtr<ITfKeystrokeMgr> keystrokes;
    hr = thread.As(&keystrokes);`);
});

edit('windows/src/tsf/text_service.cpp', (s) => {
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
  const next = gate.replace('    initializeKeyboardForInput(context);', `    if (around_.password) { recordKeyGate(5); return false; }
    initializeKeyboardForInput(context);`);
  s.replace('    sync();\n' + gate, '    sync();\n' + next);
  s.replace('    const uint64_t generation = focusGeneration_;\n' + gate,
            '    const uint64_t generation = focusGeneration_;\n' + next);
});
