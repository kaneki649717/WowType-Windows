// Apply only after the v4 preview, v5 startup, and v5 scope edits on the cloud runner.
// This changes tests only. The tests still include the production startup .inc.
// The native cold-start probe has already observed an active, foreground WowType
// with OPENCLOSE=0 and unavailable InputScope; unknown scope is not permission to
// read private text or learn, but no longer a reason to skip an otherwise safe
// one-shot keyboard initialization. READONLY/LOADING/failed GetStatus stay closed.
import { edit } from './preview-edit.mjs';

edit('windows/tests/keyboard_startup_com_test.cpp', (s) => {
  s.replace(
    '    unsigned lastKeyGate_ = ~0u;\n',
    '    unsigned lastKeyGate_ = ~0u;\n    HRESULT lastContextStatusResult_ = E_UNEXPECTED;\n    DWORD lastContextStatusFlags_ = ~0u;\n');
  s.replace(
    '    FakeContext(Hooks &h, FakeCompartment *d, FakeCompartment *e) : hooks_(h), disabled_(d), empty_(e) {}\n',
    `    FakeContext(Hooks &h, FakeCompartment *d, FakeCompartment *e) : hooks_(h), disabled_(d), empty_(e) {}
    TF_STATUS status{};
    HRESULT statusResult = S_OK;
    HRESULT STDMETHODCALLTYPE GetStatus(TF_STATUS *out) override {
        if (!out) return E_POINTER;
        *out = status;
        const HRESULT injected = hooks_.enter("context.GetStatus");
        return injected == S_OK ? statusResult : injected;
    }
`);
  s.replace(
    '    ContextAlias(Hooks &h, FakeContext *identity) : hooks_(h), identity_(identity) {}\n',
    `    ContextAlias(Hooks &h, FakeContext *identity) : hooks_(h), identity_(identity) {}
    HRESULT STDMETHODCALLTYPE GetStatus(TF_STATUS *out) override {
        return identity_->GetStatus(out);
    }
`);
  s.replace(
    '        "thread.AddRef", "focus.AddRef", "input.AddRef", "input.QI.identity", "focus.QI.identity",\n',
    '        "thread.AddRef", "focus.AddRef", "input.AddRef", "input.QI.identity", "focus.QI.identity", "context.GetStatus",\n');
  s.replace(
    '        "input.QI.identity", "focus.QI.identity", "thread.QI.keys", "thread.QI.compartments",\n',
    '        "input.QI.identity", "focus.QI.identity", "context.GetStatus", "thread.QI.keys", "thread.QI.compartments",\n');
  s.replace(
    `        check(f.keyboard->writes == 0, "ineligible local/foreground condition=" + std::to_string(condition) + " makes no write");`,
    `        const bool eligibleUnknownScope = condition == 4;
        check(f.keyboard->writes == (eligibleUnknownScope ? 1 : 0) &&
              f.service.keyboardStartup_.pending() == !eligibleUnknownScope,
              "local/foreground condition=" + std::to_string(condition) +
              (eligibleUnknownScope ? " unknown ordinary scope permits safe startup" : " ineligible input makes no write"));`);
  s.replace('void failedWritesCanRetry() {\n', `void contextStatusAndUnknownScope() {
    struct StatusCase { HRESULT result; DWORD dynamicFlags; bool allowed; };
    const StatusCase cases[] = {
        {S_OK, 0, true},
        {E_FAIL, 0, false},
        {S_FALSE, 0, false},
        {S_OK, TF_SD_READONLY, false},
        {S_OK, TF_SD_LOADING, false},
        {S_OK, TF_SD_READONLY | TF_SD_LOADING, false}
    };
    for (bool knownScope : {false, true}) {
        for (const auto &test : cases) {
            Fixture f;
            f.service.around_.scopeKnown = knownScope;
            f.focus->statusResult = test.result;
            f.focus->status.dwDynamicFlags = test.dynamicFlags;
            auto *composer = f.service.composer_.get();
            const std::string name = "context status hr=" + std::to_string(test.result) +
                " dynamic=" + std::to_string(test.dynamicFlags) + " scope-known=" + std::to_string(knownScope);
            f.run();
            check(std::find(f.hooks.calls.begin(), f.hooks.calls.end(), "context.GetStatus") != f.hooks.calls.end(),
                  name + " uses the real SDK GetStatus boundary through the context alias");
            check(f.keyboard->writes == (test.allowed ? 1 : 0) &&
                  f.service.keyboardStartup_.pending() == !test.allowed,
                  name + " requires an exact S_OK writable, non-loading context");
            check(f.service.composer_.get() == composer && composer->english &&
                  f.service.around_.scopeKnown == knownScope && !f.service.around_.password,
                  name + " never fabricates scope knowledge or changes composer mode");
            f.focus->statusResult = S_OK;
            f.focus->status = TF_STATUS{};
            f.run();
            check(f.keyboard->writes == 1 && !f.service.keyboardStartup_.pending(),
                  name + " blocked status can retry while completed initialization stays one-shot");
        }
    }
    {
        Fixture f;
        f.service.around_.scopeKnown = false;
        f.run();
        check(f.keyboard->writes == 1 && !f.service.keyboardStartup_.pending(),
              "unknown ordinary scope can initialize without becoming known");
        f.keyboard->number = 0;
        f.service.around_.scopeKnown = true;
        f.focusRoundTrip();
        f.run();
        check(f.keyboard->writes == 1 && f.keyboard->number == 0,
              "later known scope and focus do not re-open a completed externally closed keyboard");
    }
}

void failedWritesCanRetry() {
`);
  s.replace('        strictPermissionsAndFailures();\n        failedWritesCanRetry();',
            '        strictPermissionsAndFailures();\n        contextStatusAndUnknownScope();\n        failedWritesCanRetry();');
});

edit('windows/tests/keyboard_startup_test.cpp', (s) => {
  s.replace(
    '    check(!keyboardInitializationAllowed(true, true, true, false, false, false), "unknown input scope stays untouched");',
    '    check(keyboardInitializationAllowed(true, true, true, false, false, false), "unknown ordinary scope does not block otherwise safe startup");');
});
