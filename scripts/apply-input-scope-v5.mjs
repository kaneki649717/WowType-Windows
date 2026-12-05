// Scope-only v5 production correction. Run after complete v4 materialization and
// the v5 startup script (which adds TsfStatus::InputScope), BEFORE v5 privacy/tests.
// Do NOT combine with the v4 diagnostic script: it measures the old GetProperty.
// This does not change startup routing, Composer mode, privacy latching, or TSF
// disabled/read-only policy. Unknown remains unknown for every privacy consumer.
import { edit } from './preview-edit.mjs';

edit('windows/src/tsf/text_service.h', (s) => {
  s.replace('    static void readInputScope(TfEditCookie ec, ITfContext *context, ITfRange *range, Surroundings &found);',
    '    void readInputScope(TfEditCookie ec, ITfContext *context, ITfRange *range, Surroundings &found);\n    HRESULT lastScopeResult_ = E_UNEXPECTED;\n    unsigned lastScopeFlags_ = ~0u;');
});

edit('windows/src/tsf/text_service.cpp', (s) => {
  s.replace(`void TextService::readInputScope(TfEditCookie ec, ITfContext *context, ITfRange *range, Surroundings &found) {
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
}`, `void TextService::readInputScope(TfEditCookie ec, ITfContext *context, ITfRange *range, Surroundings &found) {
    unsigned stage = 1, valueType = VT_EMPTY;
    HRESULT observed = E_ABORT;
    const auto report = [&] {
        const unsigned flags = (stage << 16) | (valueType << 4) |
            (found.scopeKnown ? 1u : 0u) | (found.password ? 2u : 0u);
        if (observed != lastScopeResult_ || flags != lastScopeFlags_) {
            lastScopeResult_ = observed;
            lastScopeFlags_ = flags;
            tsfStatus(TsfStatus::InputScope, observed, flags);
        }
    };
    struct ScopeReport {
        const decltype(report) &emit;
        ~ScopeReport() { emit(); }
    } reportOnExit{report};
    const FocusReadIdentity identity{activationEpoch_, focusGeneration_, focusSession_};
    const ComPtr<ITfContext> input(context);
    const ComPtr<ITfRange> target(range);
    const auto current = [&] { return input && target && inputReadCurrent(identity, input.Get()); };
    if (!current()) return;

    // InputScope belongs to the application. GetProperty accesses a different,
    // text-service-owned property channel and fails on real Windows contexts.
    ComPtr<ITfReadOnlyProperty> property;
    stage = 2;
    const HRESULT propertyResult = input->GetAppProperty(kGuidPropInputScope, &property);
    observed = propertyResult;
    if (propertyResult != S_OK || !property || !current()) return;

    VARIANT value;
    VariantInit(&value);
    stage = 3;
    const HRESULT valueResult = property->GetValue(ec, target.Get(), &value);
    observed = valueResult;
    valueType = value.vt;
    bool known = false, password = false, noAutoSpace = false;
    // S_FALSE/VT_EMPTY can also mean a range spans different property values.
    // Missing/failed/empty metadata is UNKNOWN, never evidence of non-sensitive
    // input. Startup routing must not depend on this optional metadata.
    if (valueResult == S_OK && value.vt == VT_UNKNOWN && value.punkVal && current()) {
        ComPtr<ITfInputScope> scope;
        stage = 4;
        const HRESULT interfaceResult = value.punkVal->QueryInterface(IID_PPV_ARGS(&scope));
        observed = interfaceResult;
        if (interfaceResult == S_OK && scope && current()) {
            InputScope *scopes = nullptr;
            UINT count = 0;
            stage = 5;
            const HRESULT scopesResult = scope->GetInputScopes(&scopes, &count);
            observed = scopesResult;
            if (scopesResult == S_OK && scopes && count != 0 && current()) {
                known = true;
                for (UINT i = 0; i < count; ++i) {
                    switch (scopes[i]) {
                    case IS_PRIVATE:
                    case IS_NUMERIC_PASSWORD:
                    case IS_NUMERIC_PIN:
                    case IS_ALPHANUMERIC_PIN:
                    case IS_ALPHANUMERIC_PIN_SET:
                    case IS_PASSWORD:
                        password = true;
                        noAutoSpace = true;
                        break;
                    case IS_URL:
                    case IS_EMAIL_SMTPEMAILADDRESS:
                    case IS_EMAIL_USERNAME:
                    case IS_NUMBER:
                    case IS_DIGITS:
                    case IS_TELEPHONE_FULLTELEPHONENUMBER:
                        noAutoSpace = true;
                        break;
                    default:
                        break;
                    }
                }
            }
            // Providers can still return an allocation on an unsuccessful call.
            CoTaskMemFree(scopes);
        }
    }
    // Even VariantClear/Release can reenter TSF. Publish only after cleanup and
    // after confirming the input identity is still the one we started reading.
    VariantClear(&value);
    if (!current()) {
        stage = 6;
        observed = E_ABORT;
        return;
    }
    found.scopeKnown = known;
    found.password = password;
    found.noAutoSpace = noAutoSpace;
}`);

  s.replace(`void TextService::readSurroundings(ITfContext *context) {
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
}`, `void TextService::readSurroundings(ITfContext *context) {
    const FocusReadIdentity identity{activationEpoch_, focusGeneration_, focusSession_};
    around_ = Surroundings{};
    if (!context || !activated_ || !threadFocused_) return;
    const ComPtr<ITfContext> input(context);
    const TfClientId client = clientId_;
    const auto current = [&] { return inputReadCurrent(identity, input.Get()) && clientId_ == client; };
    if (!current()) return;

    Surroundings found;
    bool entered = false;
    HRESULT result = E_FAIL;
    const HRESULT hr = EditSession::run(
        input.Get(), client, TF_ES_SYNC | TF_ES_READ,
        [&](TfEditCookie ec) -> HRESULT {
            entered = true;
            if (!current()) return E_ABORT;
            ComPtr<ITfRange> range;
            const auto composition = composition_;
            const auto compositionContext = compositionContext_;
            if (!current()) return E_ABORT;
            const bool composing = composition && sameObject(compositionContext.Get(), input.Get());
            if (!current()) return E_ABORT;
            if (composing) {
                composition->GetRange(&range);
            } else {
                range = selectionRange(ec, input.Get());
            }
            if (!current()) return E_ABORT;
            if (!range) return E_FAIL;

            // Scope is independent of optional adjacent text. Never let a failed
            // Clone/Shift/GetText erase an already observed password/private scope.
            readInputScope(ec, input.Get(), range.Get(), found);
            if (!current()) return E_ABORT;
            if (found.password) return S_OK;

            bool emptySelection = true;
            if (!composing) {
                BOOL empty = FALSE;
                const HRESULT shape = range->IsEmpty(ec, &empty);
                if (!current()) return E_ABORT;
                if (shape != S_OK) return S_OK; // Scope is still valid.
                emptySelection = empty != FALSE;
            }
            // This means a collapsed caret suitable for pairing, NOT permission
            // to write. A nonempty selection can still be replaced by composition;
            // actual read-only/disabled policy belongs to the input/startup gate.
            found.editable = emptySelection;
            std::u16string before;
            const HRESULT beforeResult = adjacentText(ec, range.Get(), true, before);
            if (!current()) return E_ABORT;
            if (FAILED(beforeResult)) return S_OK;
            if (emptySelection) {
                std::u16string after;
                const HRESULT afterResult = adjacentText(ec, range.Get(), false, after);
                if (!current()) return E_ABORT;
                if (FAILED(afterResult)) return S_OK;
                found.next = firstUtf16Scalar(after);
            }
            found.prev = lastUtf16Scalar(before);
            found.known = true;
            return S_OK;
        },
        &result);
    // The optional text path deliberately returns S_OK with known=false. Only a
    // session that really ran and still targets this input may publish its scope.
    if (hr == S_OK && result == S_OK && entered && current()) {
        around_ = found;
        if (sampleClipboardPending_ && found.scopeKnown) {
            sampleClipboardPending_ = false;
            sampleClipboardReady_ = !found.password;
            if (sampleClipboardReady_) scheduleDeferred();
        }
    }
}`);
});

// InputScope event=14 flags: high16=terminal stage, bits4..15=VARIANT type,
// bit0=known, bit1=password. Stage1=initial identity,2=GetAppProperty,
// 3=GetValue,4=ITfInputScope QI,5=GetInputScopes,6=stale after cleanup.
// HRESULT belongs to that stage; reports are numeric and state-change-only.
