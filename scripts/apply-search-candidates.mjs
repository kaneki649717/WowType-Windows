// Apply only the Search-host changes on top of the verified v2 preview code.
import { edit } from './preview-edit.mjs';

edit('windows/src/tsf/text_service.h', (s) => {
  s.replace('enum class Kind { Insert, Mark, MoveCaret, DeletePair }', 'enum class Kind { Insert, Mark, MoveCaret, DeletePair, FinishMark }');
  s.replace('        bool persistAfter = false;\n', '        bool persistAfter = false;\n        std::optional<FocusReadIdentity> hostFocus;\n');
  s.replace('    void flush(ITfContext *context);', '    void flush(ITfContext *context, std::optional<FocusReadIdentity> hostFocus = {});');
  s.replace('    void endHostCandidates();', `    bool liveHostFocus(const FocusReadIdentity &focus, ITfContext *context) const;
    void drainHostCandidateAction();
    HRESULT finishHostReading(TfEditCookie ec, ITfContext *context);
    void endHostCandidates();`);
  s.replace('    DWORD hostCandidateId_ = 0;', `    struct HostAction {
        HostCandidateAction kind;
        UINT index;
        FocusReadIdentity focus;
        uint64_t revision;
    };
    std::optional<HostAction> hostAction_;
    uint64_t lastHostActionRevision_ = 0;
    DWORD hostCandidateId_ = 0;`);
});

edit('windows/src/tsf/text_service.cpp', (s) => {
  s.replace('void TextService::flush(ITfContext *context) {', 'void TextService::flush(ITfContext *context, std::optional<FocusReadIdentity> hostFocus) {');
  s.replace('        batch->epoch = activationEpoch_;\n        editQueue_.push', '        batch->epoch = activationEpoch_;\n        batch->hostFocus = hostFocus;\n        editQueue_.push');
  s.replace('    syncHostCandidates();\n    publishPopup();', '    syncHostCandidates();\n    if (hostAction_ && editQueue_.empty()) drainHostCandidateAction();\n    publishPopup();');
  s.replace('HRESULT TextService::applyOps(TfEditCookie ec, const std::shared_ptr<EditBatch> &batch) {\n    ITfContext *context = batch->context.Get();', `HRESULT TextService::applyOps(TfEditCookie ec, const std::shared_ptr<EditBatch> &batch) {
    ITfContext *context = batch->context.Get();
    if (batch->hostFocus && !liveHostFocus(*batch->hostFocus, context)) return S_OK;`);
  s.replace('        if (batch->cancelled) return S_OK;\n        HRESULT hr = E_FAIL;', '        if (batch->cancelled || (batch->hostFocus && !inputReadCurrent(*batch->hostFocus, context))) return S_OK;\n        HRESULT hr = E_FAIL;');
  s.replace('        case Op::Kind::DeletePair: hr = applyDeletePair(ec, context, op.previous, op.next); break;', '        case Op::Kind::DeletePair: hr = applyDeletePair(ec, context, op.previous, op.next); break;\n        case Op::Kind::FinishMark: hr = finishHostReading(ec, context); break;');
  s.replace('                textAnchor = measure(caret.Get());\n            }\n        }\n    }\n    if (!popupCurrent', `                textAnchor = measure(caret.Get());
            }
        }
        // A TSF store may expose the composing endpoint but not its full marked range or selection.
        if (!textAnchor && composing && range && popupCurrent(*request)) {
            ComPtr<ITfRange> edge;
            if (SUCCEEDED(range->Clone(&edge)) && edge && popupCurrent(*request) &&
                SUCCEEDED(edge->Collapse(ec, TF_ANCHOR_END)) && popupCurrent(*request) && measure(edge.Get())) {
                RECT extent{};
                if (popupCurrent(*request) && SUCCEEDED(result.view->GetScreenExt(&extent))) {
                    textAnchor = extent.right > extent.left && extent.bottom > extent.top &&
                                 rect.right >= extent.left && rect.left < extent.right &&
                                 rect.bottom > extent.top && rect.top < extent.bottom;
                }
            }
        }
    }
    if (!popupCurrent`);
  s.replace('            window_->show(request.page, result.anchor, request.style, request.accent, request.theme, result.owner);', '            window_->show(request.page, result.anchor, request.style, request.accent, request.theme, result.owner);\n            if (hostConversionPage_ && !window_->visible()) trace(L"TSF candidate native draw did not become visible");');
  s.replace('            anchorUpdatedAt_ = 0;\n            window_->hide();\n            if (hostCandidates_) hostCandidates_->nativeVisible(false);', '            anchorUpdatedAt_ = 0;\n            if (hostConversionPage_) trace(L"TSF candidate has no anchor in the active view");\n            window_->hide();\n            if (hostCandidates_) hostCandidates_->nativeVisible(false);');
});

edit('windows/src/tsf/text_service_preview.inc', (s) => {
  s.replace('void TextService::endHostCandidates() {\n    if (!hostCandidates_) return;', 'void TextService::endHostCandidates() {\n    hostAction_.reset();\n    if (!hostCandidates_) return;');
  s.replace('        const HRESULT hr = manager->BeginUIElement(element.Get(), &show, &id);\n        if (FAILED(hr)) {', '        const HRESULT hr = manager->BeginUIElement(element.Get(), &show, &id);\n        trace(L"TSF candidate BeginUIElement result=" + std::to_wstring(hr) + L", native=" + std::to_wstring(show));\n        if (FAILED(hr)) {');
  s.replace('        hostCandidateRevision_ = revision;\n        hostVisibilityDirty_ = false;', `        hostCandidateRevision_ = revision;
        element->onAction = [this, identity = element.Get()](HostCandidateAction kind, UINT index) {
            if (hostCandidates_.Get() != identity || !activated_ || !threadFocused_ || !focusContext_ ||
                hostCandidateContext_.Get() != focusContext_.Get() || hostCandidateFocus_ != focusGeneration_ ||
                hostCandidateEpoch_ != activationEpoch_ || hostCandidateRevision_ != popupRevision_ ||
                lastHostActionRevision_ == popupRevision_ || hostAction_ || !page_ || !hostConversionPage_ ||
                popupRestorePending_ || (kind == HostCandidateAction::Select && index >= page_->texts.size())) return false;
            hostAction_ = HostAction{kind, index, {activationEpoch_, focusGeneration_, focusSession_}, popupRevision_};
            lastHostActionRevision_ = popupRevision_;
            scheduleDeferred();
            return true;
        };
        hostVisibilityDirty_ = false;`);
  s.replace('            manager->UpdateUIElement(id);\n', '            const HRESULT updated = manager->UpdateUIElement(id);\n            trace(L"TSF candidate host first update result=" + std::to_wstring(updated));\n');
  s.replace('    if (changed) {\n        element->replace(*page_);\n        hostCandidateRevision_ = revision;\n    }', '    const bool sameSnapshot = !changed || !element->replace(*page_);\n    if (changed) hostCandidateRevision_ = revision;');
  s.replace('        if (changed || visibilityChanged) manager->UpdateUIElement(id);', '        if (!sameSnapshot || visibilityChanged) {\n            const HRESULT updated = manager->UpdateUIElement(id);\n            if (FAILED(updated)) trace(L"TSF candidate host update failed: " + std::to_wstring(updated));\n        }');
  s.replace('bool TextService::reconcileKeyFocus(ITfContext *context) {', `bool TextService::liveHostFocus(const FocusReadIdentity &focus, ITfContext *context) const {
    auto thread = threadMgr_;
    BOOL focused = FALSE;
    ComPtr<ITfDocumentMgr> document;
    ComPtr<ITfContext> top;
    return thread && inputReadCurrent(focus, context) &&
           thread->IsThreadFocus(&focused) == S_OK && focused &&
           SUCCEEDED(thread->GetFocus(&document)) && document &&
           SUCCEEDED(document->GetTop(&top)) && top && sameObject(context, top.Get()) &&
           inputReadCurrent(focus, context);
}

void TextService::drainHostCandidateAction() {
    const auto action = std::exchange(hostAction_, std::nullopt);
    if (!action) return;
    CoreScope lock(*this);
    auto context = focusContext_;
    if (!context || !composer_ || action->revision != popupRevision_ || !hostConversionPage_ ||
        !liveHostFocus(action->focus, context.Get()) || keyboardDisabled(context.Get()) || !keyboardOpen()) return;
    readSurroundings(context.Get());
    if (!composer_ || !composer_->isComposing() || !ops_.empty() || around_.password ||
        action->revision != popupRevision_ || !inputReadCurrent(action->focus, context.Get())) return;
    switch (action->kind) {
        case HostCandidateAction::Select:
            composer_->select(static_cast<int>(action->index));
            break;
        case HostCandidateAction::Abort:
            composer_->cancel();
            break;
        case HostCandidateAction::CommitReading:
            if (!composition_ || compositionEpoch_ != activationEpoch_ ||
                !sameObject(compositionContext_.Get(), context.Get()) ||
                !inputReadCurrent(action->focus, context.Get()) || !composer_) return;
            composer_->cancel();
            ops_.clear();
            ops_.emplace_back(Op::Kind::FinishMark, std::wstring(), 0);
            break;
    }
    flush(context.Get(), action->focus);
}

HRESULT TextService::finishHostReading(TfEditCookie ec, ITfContext *context) {
    auto composition = composition_;
    const FocusReadIdentity focus{activationEpoch_, focusGeneration_, focusSession_};
    if (!composition || compositionEpoch_ != activationEpoch_ ||
        !sameObject(compositionContext_.Get(), context) || !inputReadCurrent(focus, context)) return S_OK;
    ComPtr<ITfRange> range;
    const HRESULT got = composition->GetRange(&range);
    if (FAILED(got) || !range) return FAILED(got) ? got : E_FAIL;
    if (!inputReadCurrent(focus, context) || composition_ != composition) return S_OK;
    setAttribute(ec, context, range.Get(), false);
    if (!inputReadCurrent(focus, context) || composition_ != composition) return S_OK;
    // The host asked for the exact preedit, not a re-encoded copy of the key buffer.
    finishingComposition_ = true;
    const HRESULT ended = composition->EndComposition(ec);
    finishingComposition_ = false;
    if (SUCCEEDED(ended) && composition_ == composition) {
        composition_.Reset();
        compositionContext_.Reset();
    }
    return ended;
}

bool TextService::reconcileKeyFocus(ITfContext *context) {`);
});
