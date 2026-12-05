// Investigation-only materialization. Never include this script in a deliverable.
// Log at most twelve numeric before/after snapshots; never a key code or text.
import { edit } from './preview-edit.mjs';
edit('windows/src/tsf/text_service.h', s => {
  s.replace('    unsigned lastKeyGate_ = ~0u;', '    unsigned lastKeyGate_ = ~0u;\n    unsigned coldDiagnosticOrdinal_ = 0;');
});
edit('windows/src/tsf/text_service.cpp', s => {
  s.replace('    lastKeyGate_ = lastCandidateRoute_ = ~0u;', '    lastKeyGate_ = lastCandidateRoute_ = ~0u;\n    coldDiagnosticOrdinal_ = 0;');
  s.replace('        eaten = composer_->handle(*key);', `        const auto diagnosticState = [&] {
            return (host.engine() ? 1u : 0u) | (composer_->hasEngine() ? 2u : 0u) |
                   (composer_->isComposing() ? 4u : 0u) |
                   (static_cast<unsigned>(composer_->mode()) << 4);
        };
        const unsigned before = diagnosticState();
        eaten = composer_->handle(*key);
        const unsigned after = diagnosticState();
        if (++coldDiagnosticOrdinal_ <= 12) {
            log(L"TSF5 cold seq=" + std::to_wstring(coldDiagnosticOrdinal_) +
                L" before=" + std::to_wstring(before) + L" after=" + std::to_wstring(after) +
                L" handled=" + std::to_wstring(eaten ? 1u : 0u));
        }`);
});
