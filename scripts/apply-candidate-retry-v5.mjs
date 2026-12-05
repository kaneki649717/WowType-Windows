// Isolated candidate retry correction. Run ONLY AFTER complete v5 preparation
// (prepare-startup-scope-v5.sh and apply-input-privacy-v5.mjs). This script is not
// wired into the existing package workflows. The dedicated SDK workflow proves
// the same compiled assertions red before fixes and green after fixes.
// --tests-only: install header regressions, leave product unchanged.
// --fixes-only: apply product corrections after the red test. No test changes.
// no arguments: both, for an explicitly approved materialization.
import { edit } from './preview-edit.mjs';

const args = process.argv.slice(2);
if (args.length > 1 || args.some(arg => !['--tests-only', '--fixes-only'].includes(arg))) {
  throw new Error('Usage: node scripts/apply-candidate-retry-v5.mjs [--tests-only|--fixes-only]');
}
const testsOnly = args.includes('--tests-only');
const fixesOnly = args.includes('--fixes-only');

if (!fixesOnly) {
  edit('windows/tests/tsf_contract_test.cpp', s => {
    s.replace('void serialQueueWorkContract() {', `// A completed retry budget belongs to one read cycle, not the entire page.
// Calls the actual production gate, including the original anti-hot-loop rule.
void popupIndependentLayoutCycleContract() {
    PopupReadGate gate;
    constexpr uint64_t revision = 7;
    gate.request(revision, true);
    const auto first = gate.begin();
    gate.noteLayoutChange(revision);
    check(first && gate.finish(*first, true) && gate.pending(),
          "first missing layout consumes one coalesced follow-up");
    const auto retry = gate.begin();
    gate.noteLayoutChange(revision);
    check(retry && gate.finish(*retry, true) && !gate.pending(),
          "same-cycle recursive layout remains bounded");

    // Later, an independent OS layout event starts a NEW idle read, with the
    // same candidate revision. A second real event arrives after GetTextExt
    // returned NOLAYOUT but before the deferred publication releases the ticket.
    gate.request(revision, false);
    const auto later = gate.begin();
    gate.noteLayoutChange(revision);
    check(!gate.request(revision, false), "active real layout is coalesced, not dispatched recursively");
    check(later && gate.finish(*later, true) && gate.pending(),
          "idle layout cycle restores one retry budget for unchanged candidate revision");
    const auto recovered = gate.begin();
    check(recovered.has_value(), "new idle-cycle event is not lost behind old revision budget");
    if (!recovered) return;
    gate.noteLayoutChange(revision);
    check(gate.finish(*recovered, true) && !gate.pending(),
          "new-cycle follow-up still cannot self-trigger a third read");

    bool bounded = true;
    for (unsigned cycle = 0; cycle < 1000; ++cycle) {
        bounded = gate.request(revision, false) && bounded;
        const auto next = gate.begin();
        for (unsigned event = 0; event < 100; ++event) {
            gate.noteLayoutChange(revision);
            bounded = !gate.request(revision, false) && bounded;
        }
        bounded = next && gate.finish(*next, true) && gate.pending() && bounded;
        const auto follow = gate.begin();
        gate.noteLayoutChange(revision);
        bounded = follow && gate.finish(*follow, true) && !gate.pending() && bounded;
    }
    check(bounded, "1000 independent cycles each allow exactly one retry without a hot loop");
}

void serialQueueWorkContract() {`);
    s.replace('    popupMissingLayoutRetryContract();', '    popupMissingLayoutRetryContract();\n    popupIndependentLayoutCycleContract();');
  });
}

if (!testsOnly) {
  edit('windows/src/tsf/tsf_contract.h', s => {
    s.replace(`        if (!contentChanged && (pending_ || active_)) return false;
        pending_ = generation;`, `        if (!contentChanged && (pending_ || active_)) return false;
        // Only an idle-origin request starts a new external layout cycle. The
        // pending follow-up created by finish() bypasses request(), so recursive
        // GetTextExt/layout feedback still gets at most ONE retry per cycle.
        if (!pending_ && !active_) layoutRetryGeneration_.reset();
        pending_ = generation;`);
  });
  edit('windows/src/tsf/text_service.h', s => {
    s.replace('    bool hostVisibilityDirty_ = false;', `    bool hostVisibilityDirty_ = false;
    // Snapshot revision controls actions; notification debt is independent.
    bool hostCandidateNotifyPending_ = false;
    bool hostCandidateNotifyRetryUsed_ = false;
    uint64_t hostCandidateNotifySerial_ = 0;`);
  });
  edit('windows/src/tsf/text_service_preview.inc', s => {
    s.replace('void TextService::endHostCandidates() {\n    hostAction_.reset();', `void TextService::endHostCandidates() {
    hostCandidateNotifyPending_ = false;
    hostCandidateNotifyRetryUsed_ = false;
    ++hostCandidateNotifySerial_;
    hostAction_.reset();`);
    s.replace('    if (!current() || !editQueue_.empty()) return;\n\n    if (!hostCandidates_) {', `    if (!current() || !editQueue_.empty()) return;

    const auto notifyHost = [&](const ComPtr<HostCandidateList> &element,
                                const ComPtr<ITfUIElementMgr> &manager, DWORD id, unsigned eventFlags) {
        if (!hostCandidateNotifyPending_ || !current()) return;
        const uint64_t serial = hostCandidateNotifySerial_, session = focusSession_;
        const CandidatePage sentPage = *page_;
        const HRESULT updated = manager->UpdateUIElement(id);
        if (eventFlags == 1u || FAILED(updated)) tsfStatus(TsfStatus::CandidateUpdate, updated, eventFlags);
        // COM may reenter, end/recreate this element, change focus or publish a
        // newer page. Never acknowledge (or resurrect debt for) another call.
        if (!current() || focusSession_ != session || hostCandidates_.Get() != element.Get() ||
            hostCandidateManager_.Get() != manager.Get() || hostCandidateId_ != id ||
            hostCandidateEpoch_ != epoch || hostCandidateFocus_ != focus ||
            hostCandidateContext_.Get() != context.Get() || hostCandidateRevision_ != revision ||
            hostCandidateNotifySerial_ != serial) return;
        const bool snapshotCurrent = page_ && hostConversionPage_ && !popupRestorePending_ &&
                                     !hostVisibilityDirty_ && sentPage == *page_;
        if (SUCCEEDED(updated) && snapshotCurrent) {
            hostCandidateNotifyPending_ = false;
            hostCandidateNotifyRetryUsed_ = false;
        } else if (!hostCandidateNotifyRetryUsed_) {
            // One automatic retry, then retain debt for the next genuine event.
            // A permanently failing/invalid ID must not cause a deferred hot loop.
            hostCandidateNotifyRetryUsed_ = true;
            scheduleDeferred();
        }
    };

    if (!hostCandidates_) {`);
    s.replace(`        element->onShowChanged = [this] {
            hostVisibilityDirty_ = true;
            scheduleDeferred();
        };`, `        element->onShowChanged = [this, identity = element.Get()] {
            if (hostCandidates_.Get() != identity) return;
            hostVisibilityDirty_ = true;
            ++hostCandidateNotifySerial_;
            scheduleDeferred();
        };`);
    s.replace(`            const HRESULT updated = manager->UpdateUIElement(id);
            tsfStatus(TsfStatus::CandidateUpdate, updated, 1);`, `            hostCandidateNotifyPending_ = true;
            hostCandidateNotifyRetryUsed_ = false;
            ++hostCandidateNotifySerial_;
            notifyHost(element, manager, id, 1u);`);
    s.replace(`    const bool sameSnapshot = !changed || !element->replace(*page_);
    if (changed) hostCandidateRevision_ = revision;`, `    // An equal revision is not sufficient after reentrant host callbacks; the
    // real snapshot decides whether data changed. Keep action identity current
    // even when the host notification fails, with separate retry debt below.
    const bool snapshotChanged = element->replace(*page_);
    if (changed) hostCandidateRevision_ = revision;
    if (snapshotChanged || visibilityChanged) {
        hostCandidateNotifyPending_ = true;
        hostCandidateNotifyRetryUsed_ = false;
        ++hostCandidateNotifySerial_;
    }`);
    s.replace(`        if (!sameSnapshot || visibilityChanged) {
            const HRESULT updated = manager->UpdateUIElement(id);
            if (FAILED(updated)) tsfStatus(TsfStatus::CandidateUpdate, updated, 2);
        }`, '        notifyHost(element, manager, id, 2u);');
  });
}
console.log(`Candidate retry materialization mode=${testsOnly ? 'tests-only' : fixesOnly ? 'fixes-only' : 'combined'}; NOT runtime/Search acceptance.`);
