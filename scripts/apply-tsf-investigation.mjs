// INVESTIGATION ONLY. Run AFTER every v4 materialization script on an isolated
// Windows runner. This adds numeric observations, not a product fix. In particular
// it deliberately retains GetProperty, scopeKnown gating and synchronous reads.
// No extra TSF/COM probes, mode changes, retries, or compartment writes are added.
// Do not distribute this diagnostic build as a repaired installer.
import { edit } from './preview-edit.mjs';

edit('windows/src/tsf/text_service.h', (s) => {
  s.replace('    static void readInputScope(TfEditCookie ec, ITfContext *context, ITfRange *range, Surroundings &found);',
    '    void readInputScope(TfEditCookie ec, ITfContext *context, ITfRange *range, Surroundings &found);');
  s.replace('    void recordKeyGate(unsigned gate);', `    void recordKeyGate(unsigned gate);
    void recordInvestigation(unsigned area, unsigned stage, HRESULT result, HRESULT detail, unsigned flags);`);
  s.replace('    uint64_t keyboardFocusGeneration_ = 0;', `    uint64_t keyboardFocusGeneration_ = 0;
    // Separate from the TSF4 512-record process budget and candidate paint logs.
    struct InvestigationState {
        unsigned stage = ~0u;
        HRESULT result = E_UNEXPECTED;
        HRESULT detail = E_UNEXPECTED;
        unsigned flags = ~0u;
    };
    InvestigationState investigationState_[4]{};
    uint64_t investigationEpoch_ = ~uint64_t{0};
    unsigned investigationCount_ = 0;`);
});

edit('windows/src/tsf/text_service_startup.inc', (s) => {
  s.replace('void TextService::recordKeyGate(unsigned gate) {', `// Numeric-only, state-change-only diagnostics: at most 64 records per service
// activation, independent of tsfStatus's budget. area 0=startup, 1=surroundings,
// 2=input scope, 3=scope operation failures. No key codes, input text, titles,
// paths, or settings are logged.
void TextService::recordInvestigation(unsigned area, unsigned stage, HRESULT result, HRESULT detail, unsigned flags) {
    if (area >= 4) return;
    if (investigationEpoch_ != activationEpoch_) {
        investigationEpoch_ = activationEpoch_;
        investigationCount_ = 0;
        for (auto &state : investigationState_) state = InvestigationState{};
    }
    auto &state = investigationState_[area];
    if (state.stage == stage && state.result == result && state.detail == detail && state.flags == flags) return;
    state = InvestigationState{stage, result, detail, flags};
    if (investigationCount_ >= 64) return;
    ++investigationCount_;
    log(L"TSF5 probe=" + std::to_wstring(area) + L" stage=" + std::to_wstring(stage) +
        L" hr=" + std::to_wstring(static_cast<long>(result)) +
        L" detail=" + std::to_wstring(static_cast<long>(detail)) +
        L" flags=" + std::to_wstring(flags) + L" tid=" + std::to_wstring(GetCurrentThreadId()) +
        L" epoch=" + std::to_wstring(activationEpoch_));
}

void TextService::recordKeyGate(unsigned gate) {`);
  s.replace(`void TextService::initializeKeyboardForInput(ITfContext *context) {
    if (!activated_ || !composer_ || !context || !keySinkAdvised_) return;`, `void TextService::initializeKeyboardForInput(ITfContext *context) {
    unsigned diagnosticStage = 1;
    HRESULT diagnosticResult = S_OK, diagnosticDetail = E_UNEXPECTED;
    unsigned diagnosticExtra = 0;
    const auto diagnosticEpoch = activationEpoch_, diagnosticGeneration = focusGeneration_;
    const auto diagnosticSession = focusSession_, diagnosticKeyboardFocus = keyboardFocusGeneration_;
    const auto diagnosticClient = clientId_;
    const auto *diagnosticComposer = composer_.get();
    const auto *diagnosticThread = threadMgr_.Get();
    const auto *diagnosticFocus = focusContext_.Get();
    // The final report is deferred until function exit. It performs no COM
    // identity probes and cannot insert a log into GetForeground -> SetValue.
    const auto diagnosticReport = [&] {
        const bool stillCurrent = activated_ && threadFocused_ && keySinkAdvised_ && diagnosticComposer &&
            composer_.get() == diagnosticComposer && activationEpoch_ == diagnosticEpoch &&
            focusGeneration_ == diagnosticGeneration && focusSession_ == diagnosticSession &&
            keyboardFocusGeneration_ == diagnosticKeyboardFocus && clientId_ == diagnosticClient &&
            diagnosticThread && threadMgr_.Get() == diagnosticThread &&
            diagnosticFocus && focusContext_.Get() == diagnosticFocus;
        const unsigned flags = (around_.scopeKnown ? 1u : 0u) | (around_.password ? 2u : 0u) |
            (stillCurrent ? 4u : 0u) | (keyboardStartup_.pending() ? 8u : 0u) |
            (activated_ ? 16u : 0u) | (threadFocused_ ? 32u : 0u) | (composer_ ? 64u : 0u) |
            (context ? 128u : 0u) | (keySinkAdvised_ ? 256u : 0u) | diagnosticExtra;
        recordInvestigation(0, diagnosticStage, diagnosticResult, diagnosticDetail, flags);
    };
    struct DiagnosticReport {
        const decltype(diagnosticReport) &report;
        ~DiagnosticReport() { report(); }
    } diagnosticOnExit{diagnosticReport};
    if (!activated_ || !composer_ || !context || !keySinkAdvised_) return;`);
  s.replace(`    const auto ticket = keyboardStartup_.reserve();
    if (!ticket) return;`, `    diagnosticStage = 2;
    const auto ticket = keyboardStartup_.reserve();
    if (!ticket) return;
    diagnosticExtra |= 512u;`);
  s.replace('    if (!current() || !around_.scopeKnown || around_.password) return;', `    diagnosticStage = 3;
    if (!current()) return;
    diagnosticStage = 4;
    if (!around_.scopeKnown) return;
    diagnosticStage = 5;
    if (around_.password) return;`);
  s.replace('    HRESULT hr = input.As(&inputIdentity);', '    diagnosticStage = 10;\n    HRESULT hr = input.As(&inputIdentity);\n    diagnosticResult = hr;');
  s.replace('    hr = focus.As(&focusIdentity);', '    diagnosticStage = 11;\n    hr = focus.As(&focusIdentity);\n    diagnosticResult = hr;');
  s.replace('    hr = thread.As(&keystrokes);', '    diagnosticExtra |= 1024u; // canonical context identity matched\n    diagnosticStage = 12;\n    hr = thread.As(&keystrokes);\n    diagnosticResult = hr;');
  s.replace('    hr = thread.As(&compartments);', '    diagnosticStage = 13;\n    hr = thread.As(&compartments);\n    diagnosticResult = hr;');
  s.replace('    hr = compartments->GetCompartment(GUID_COMPARTMENT_KEYBOARD_OPENCLOSE, &keyboard);', '    diagnosticStage = 14;\n    hr = compartments->GetCompartment(GUID_COMPARTMENT_KEYBOARD_OPENCLOSE, &keyboard);\n    diagnosticResult = hr;');
  s.replace('    hr = input.As(&inputCompartments);', '    diagnosticStage = 15;\n    hr = input.As(&inputCompartments);\n    diagnosticResult = hr;');
  s.replace(`        ComPtr<ITfCompartment> compartment;
        hr = inputCompartments->GetCompartment(guid, &compartment);`, `        ComPtr<ITfCompartment> compartment;
        const unsigned diagnosticBase = IsEqualGUID(guid, GUID_COMPARTMENT_KEYBOARD_DISABLED) ? 20u : 30u;
        diagnosticStage = diagnosticBase;
        hr = inputCompartments->GetCompartment(guid, &compartment);
        diagnosticResult = hr;`);
  s.replace('        const HRESULT read = compartment->GetValue(&value);', `        diagnosticStage = diagnosticBase + 1;
        const HRESULT read = compartment->GetValue(&value);
        diagnosticResult = read;
        diagnosticDetail = static_cast<HRESULT>(value.vt);
        diagnosticExtra = (diagnosticExtra & ~4096u) | ((value.vt == VT_I4 && value.lVal != 0) ? 4096u : 0u);`);
  s.replace(`        VariantClear(&value);
        if (!current()) return;
        if (!absent && !enabled) {`, `        VariantClear(&value);
        diagnosticStage = diagnosticBase + 2;
        if (!current()) return;
        if (!absent && !enabled) {
            diagnosticStage = diagnosticBase + 3;`);
  s.replace('    hr = keystrokes->GetForeground(&foreground);', '    diagnosticStage = 40;\n    hr = keystrokes->GetForeground(&foreground);\n    diagnosticResult = hr;\n    diagnosticDetail = E_UNEXPECTED;');
  s.replace('    const bool owner = hr == S_OK && IsEqualCLSID(foreground, kClsidTextService);', '    const bool owner = hr == S_OK && IsEqualCLSID(foreground, kClsidTextService);\n    diagnosticExtra |= owner ? 2048u : 0u;');
  s.replace(`                                       around_.scopeKnown, around_.password)) {
        tsfStatus(TsfStatus::Startup, hr, 1);`, `                                       around_.scopeKnown, around_.password)) {
        diagnosticStage = 41;
        tsfStatus(TsfStatus::Startup, hr, 1);`);
  s.replace('    hr = keyboard->SetValue(client, &value);', '    diagnosticStage = 50;\n    hr = keyboard->SetValue(client, &value);\n    diagnosticResult = hr;');
  s.replace('    const HRESULT read = keyboard->GetValue(&observed);', '    diagnosticStage = 51;\n    const HRESULT read = keyboard->GetValue(&observed);\n    diagnosticResult = read;\n    diagnosticDetail = static_cast<HRESULT>(observed.vt);\n    diagnosticExtra = (diagnosticExtra & ~4096u) | ((observed.vt == VT_I4 && observed.lVal != 0) ? 4096u : 0u);');
  s.replace('    const HRESULT result = matches ? S_OK : FAILED(read) ? read : E_FAIL;', '    const HRESULT result = matches ? S_OK : FAILED(read) ? read : E_FAIL;\n    diagnosticStage = 60;\n    diagnosticResult = result;');
});

edit('windows/src/tsf/text_service.cpp', (s) => {
  // Retain the OLD GetProperty call intentionally: this build measures the v4
  // failure rather than silently fixing the InputScope API while investigating.
  s.replace(`void TextService::readInputScope(TfEditCookie ec, ITfContext *context, ITfRange *range, Surroundings &found) {
    ComPtr<ITfProperty> property;
    if (SUCCEEDED(context->GetProperty(kGuidPropInputScope, &property))) {`, `void TextService::readInputScope(TfEditCookie ec, ITfContext *context, ITfRange *range, Surroundings &found) {
    unsigned diagnosticStage = 1, diagnosticType = 0;
    HRESULT diagnosticProperty = E_UNEXPECTED, diagnosticValue = E_UNEXPECTED;
    HRESULT diagnosticOperation = E_UNEXPECTED;
    bool diagnosticObject = false;
    const auto diagnosticReport = [&] {
        const unsigned flags = (found.scopeKnown ? 1u : 0u) | (found.password ? 2u : 0u) |
            (diagnosticObject ? 4u : 0u) | (diagnosticType << 16);
        recordInvestigation(2, diagnosticStage, diagnosticProperty, diagnosticValue, flags);
        // Separate stream: repeated operation failures must not alternate with
        // the property record and consume the state-change-only log budget.
        if (diagnosticStage >= 3 && diagnosticOperation != S_OK)
            recordInvestigation(3, diagnosticStage + 10, diagnosticOperation, diagnosticValue, flags);
    };
    struct DiagnosticReport {
        const decltype(diagnosticReport) &report;
        ~DiagnosticReport() { report(); }
    } diagnosticOnExit{diagnosticReport};
    ComPtr<ITfProperty> property;
    diagnosticProperty = context->GetProperty(kGuidPropInputScope, &property);
    diagnosticObject = property != nullptr;
    if (SUCCEEDED(diagnosticProperty)) {`);
  s.replace(`        const HRESULT scopeResult = property->GetValue(ec, range, &value);
        if (SUCCEEDED(scopeResult)`, `        diagnosticStage = 2;
        const HRESULT scopeResult = property->GetValue(ec, range, &value);
        diagnosticValue = scopeResult;
        diagnosticType = value.vt;
        if (SUCCEEDED(scopeResult)`);
  s.replace(`            ComPtr<ITfInputScope> scope;
            if (SUCCEEDED(value.punkVal->QueryInterface(IID_PPV_ARGS(&scope)))) {`, `            ComPtr<ITfInputScope> scope;
            diagnosticStage = 3;
            diagnosticOperation = value.punkVal->QueryInterface(IID_PPV_ARGS(&scope));
            if (SUCCEEDED(diagnosticOperation)) {`);
  s.replace(`                if (SUCCEEDED(scope->GetInputScopes(&scopes, &count)) && (scopes || count == 0)) {`, `                diagnosticStage = 4;
                diagnosticOperation = scope->GetInputScopes(&scopes, &count);
                if (SUCCEEDED(diagnosticOperation) && (scopes || count == 0)) {`);

  s.replace(`void TextService::readSurroundings(ITfContext *context) {
    const uint64_t focusSession = focusSession_;
    const uint64_t generation = focusGeneration_;
    const uint64_t epoch = activationEpoch_;
    around_ = Surroundings{};`, `void TextService::readSurroundings(ITfContext *context) {
    const uint64_t focusSession = focusSession_;
    const uint64_t generation = focusGeneration_;
    const uint64_t epoch = activationEpoch_;
    unsigned diagnosticStage = 0;
    HRESULT diagnosticOuter = E_UNEXPECTED, diagnosticInner = E_UNEXPECTED;
    bool diagnosticEntered = false, diagnosticPublished = false;
    bool diagnosticFound = false, diagnosticKnownScope = false, diagnosticPassword = false;
    const auto diagnosticReport = [&] {
        const unsigned flags = (diagnosticEntered ? 1u : 0u) | (diagnosticFound ? 2u : 0u) |
            (diagnosticKnownScope ? 4u : 0u) | (diagnosticPassword ? 8u : 0u) |
            (around_.known ? 16u : 0u) | (around_.scopeKnown ? 32u : 0u) |
            (around_.password ? 64u : 0u) | (diagnosticPublished ? 128u : 0u) |
            (context ? 256u : 0u) | (activated_ ? 512u : 0u) | (threadFocused_ ? 1024u : 0u) |
            ((epoch == activationEpoch_ && generation == focusGeneration_ && focusSession == focusSession_) ? 2048u : 0u);
        recordInvestigation(1, diagnosticStage, diagnosticOuter, diagnosticInner, flags);
    };
    struct DiagnosticReport {
        const decltype(diagnosticReport) &report;
        ~DiagnosticReport() { report(); }
    } diagnosticOnExit{diagnosticReport};
    around_ = Surroundings{};`);
  s.replace(`    Surroundings found;
    HRESULT result = E_FAIL;
    const HRESULT hr = EditSession::run(
        context, clientId_, TF_ES_SYNC | TF_ES_READ,
        [&](TfEditCookie ec) -> HRESULT {
            ComPtr<ITfRange> range;`, `    Surroundings found;
    HRESULT result = E_FAIL;
    diagnosticStage = 1;
    const HRESULT hr = EditSession::run(
        context, clientId_, TF_ES_SYNC | TF_ES_READ,
        [&](TfEditCookie ec) -> HRESULT {
            diagnosticEntered = true;
            diagnosticStage = 2;
            ComPtr<ITfRange> range;`);
  s.replace(`            std::u16string before;
            if (FAILED(adjacentText(ec, range.Get(), true, before))) return E_FAIL;`, `            std::u16string before;
            diagnosticStage = 3;
            if (FAILED(adjacentText(ec, range.Get(), true, before))) return E_FAIL;`);
  s.replace(`                std::u16string after;
                if (FAILED(adjacentText(ec, range.Get(), false, after))) return E_FAIL;`, `                std::u16string after;
                diagnosticStage = 4;
                if (FAILED(adjacentText(ec, range.Get(), false, after))) return E_FAIL;`);
  s.replace(`            found.editable = emptySelection;
            readInputScope(ec, context, range.Get(), found);
            found.known = true;`, `            found.editable = emptySelection;
            diagnosticStage = 5;
            readInputScope(ec, context, range.Get(), found);
            diagnosticStage = 6;
            found.known = true;`);
  s.replace(`        &result);
    if (SUCCEEDED(hr) && SUCCEEDED(result) && found.known &&
        inputReadCurrent({epoch, generation, focusSession}, context)) {
        around_ = found;`, `        &result);
    diagnosticOuter = hr;
    diagnosticInner = result;
    diagnosticFound = found.known;
    diagnosticKnownScope = found.scopeKnown;
    diagnosticPassword = found.password;
    if (SUCCEEDED(hr) && SUCCEEDED(result) && found.known &&
        inputReadCurrent({epoch, generation, focusSession}, context)) {
        diagnosticPublished = true;
        diagnosticStage = 7;
        around_ = found;`);
});

// Decoder:
// probe=0 terminal stage: 1=ineligible entry, 2=no reservation,
// 3=pinned snapshot stale, 4=scope unknown, 5=sensitive scope,
// 10=input IUnknown QI, 11=focus IUnknown/identity, 12=keystroke mgr QI,
// 13=thread compartment mgr QI, 14=open compartment, 15=context mgr QI,
// 20/30=disabled/empty compartment, 21/31=value call, 22/32=post-clear stale,
// 23/33=value not explicitly clear/absent, 40=foreground call/stale,
// 41=permission predicate rejected, 50=SetValue failed/stale, 60=readback result.
// Startup flags: 1=scopeKnown,2=password,4=current pure snapshot,8=pending,
// 16=activated,32=thread focus,64=composer,128=context,256=key sink,
// 512=reservation acquired,1024=canonical identity matched,2048=owner,
// 4096=last VT_I4 value nonzero. detail=last variant type or E_UNEXPECTED.
// probe=1 stage: 0=local guard,1=sync request (body not entered),2=selection,
// 3=adjacent before,4=adjacent after,5=scope call,6=body done,7=published.
// hr=RequestEditSession outer; detail=phrSession. flags bits 0..11:
// entered,found.known,found.scopeKnown,found.password,around.known,
// around.scopeKnown,around.password,published,context,active,threadFocus,
// generation snapshot still matches. The two HRESULTs are intentionally separate.
// probe=2 stage:1=GetProperty,2=GetValue,3=scope QI,4=GetInputScopes;
// hr=GetProperty,detail=GetValue. probe=3 failure-only stage13/14 hr=QI/scopes result.
// Scope flags:1=known,2=password,4=property nonnull, high16=VARIANT vt.
// Instrumentation itself may perturb timing; green runs are NOT a product fix.
