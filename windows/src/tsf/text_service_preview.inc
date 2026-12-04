// Included once by text_service.cpp, inside wowtype::tsf.

void TextService::endHostCandidates() {
    if (!hostCandidates_) return;
    auto element = std::move(hostCandidates_);
    auto manager = std::move(hostCandidateManager_);
    const DWORD id = hostCandidateId_;
    hostCandidateContext_.Reset();
    hostCandidateId_ = 0;
    element->disconnect();
    manager->EndUIElement(id);
}

bool TextService::nativeCandidatesAllowed() const {
    if (hostCandidates_ && hostCandidateEpoch_ == activationEpoch_ &&
        hostCandidateFocus_ == focusGeneration_ && hostCandidateContext_.Get() == focusContext_.Get()) {
        return hostCandidates_->nativeAllowed();
    }
    return !uiElementOnly_;
}

void TextService::syncHostCandidates() {
    const bool activePage = activated_ && threadFocused_ && focusContext_ && page_ &&
                            !page_->texts.empty() && !page_->translate && !popupRestorePending_;
    if (!activePage) {
        endHostCandidates();
        return;
    }
    const ComPtr<ITfContext> context = focusContext_;
    const auto epoch = activationEpoch_, focus = focusGeneration_, revision = popupRevision_;
    const auto current = [&] {
        return activated_ && threadFocused_ && epoch == activationEpoch_ && focus == focusGeneration_ &&
               revision == popupRevision_ && context.Get() == focusContext_.Get();
    };
    if (hostCandidates_ && (hostCandidateEpoch_ != epoch || hostCandidateFocus_ != focus ||
                           hostCandidateContext_.Get() != context.Get())) {
        endHostCandidates();
    }
    if (!current() || !editQueue_.empty()) return;

    if (!hostCandidates_) {
        if (hostCandidateFailedRevision_ == revision) return;
        auto thread = threadMgr_;
        ComPtr<ITfUIElementMgr> manager;
        ComPtr<ITfDocumentMgr> document;
        if (!thread || FAILED(thread.As(&manager)) || !current() ||
            FAILED(context->GetDocumentMgr(&document)) || !document || !current()) return;
        ComPtr<HostCandidateList> element;
        element.Attach(new (std::nothrow) HostCandidateList(document.Get()));
        if (!element) return;
        element->replace(*page_);
        BOOL show = uiElementOnly_ ? FALSE : TRUE;
        DWORD id = 0;
        const HRESULT hr = manager->BeginUIElement(element.Get(), &show, &id);
        if (FAILED(hr)) {
            hostCandidateFailedRevision_ = revision;
            if (debugLogging()) log(L"TSF candidate BeginUIElement failed: " + std::to_wstring(hr));
            return;
        }
        if (!current()) {
            manager->EndUIElement(id);
            return;
        }
        element->beginChoice(show);
        element->onShowChanged = [this] {
            hostVisibilityDirty_ = true;
            scheduleDeferred();
        };
        hostCandidateManager_ = manager;
        hostCandidates_ = element;
        hostCandidateContext_ = context;
        hostCandidateId_ = id;
        hostCandidateEpoch_ = epoch;
        hostCandidateFocus_ = focus;
        hostCandidateRevision_ = revision;
        hostVisibilityDirty_ = false;
        if (!element->nativeAllowed()) {
            if (window_) window_->hide();
            manager->UpdateUIElement(id);
        }
        return;
    }

    // A host can switch from our HWND to its own presentation while composing.
    auto element = hostCandidates_;
    auto manager = hostCandidateManager_;
    const DWORD id = hostCandidateId_;
    const bool visibilityChanged = std::exchange(hostVisibilityDirty_, false);
    const bool changed = revision != hostCandidateRevision_;
    if (changed) {
        element->replace(*page_);
        hostCandidateRevision_ = revision;
    }
    if (!element->nativeAllowed()) {
        if (window_) window_->hide();
        element->nativeVisible(false);
        if (changed || visibilityChanged) manager->UpdateUIElement(id);
    } else if (visibilityChanged) {
        requestPopup(false);
    }
}

bool TextService::reconcileKeyFocus(ITfContext *context) {
    if (!activated_ || !context) return false;
    if (threadFocused_ && context == focusContext_.Get()) return true;
    const auto thread = threadMgr_;
    const auto epoch = activationEpoch_;
    const auto session = focusSession_;
    const auto generation = focusGeneration_;
    const auto unchanged = [&] {
        return activated_ && epoch == activationEpoch_ && session == focusSession_ && generation == focusGeneration_;
    };
    BOOL focused = FALSE;
    ComPtr<ITfDocumentMgr> document;
    ComPtr<ITfContext> top;
    if (!thread || thread->IsThreadFocus(&focused) != S_OK || !focused || !unchanged() ||
        FAILED(thread->GetFocus(&document)) || !document || !unchanged() ||
        FAILED(document->GetTop(&top)) || !top || !unchanged() || !sameObject(context, top.Get()) || !unchanged()) {
        return false;
    }
    if (!threadFocused_) OnSetThreadFocus();
    const bool stillMatches = sameObject(context, focusContext_.Get());
    return activated_ && threadFocused_ && activationEpoch_ == epoch &&
           (stillMatches || focusSession_ == session);
}

void TextService::watchColdEngine() {
    if (!window_ || !activated_ || !threadFocused_ || !composer_ || composer_->hasEngine() ||
        !composer_->isComposing()) return;
    if (engineReadyDeadline_) return;
    engineReadyIdentity_ = {activationEpoch_, focusGeneration_, focusSession_};
    engineReadyDeadline_ = GetTickCount64() + 2500;
    window_->setTimer(kEngineReadyTimer, 32);
}

void TextService::stopWatchingEngine() {
    engineReadyDeadline_ = 0;
    if (window_) window_->killTimer(kEngineReadyTimer);
}

void TextService::pollColdEngine() {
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
}
