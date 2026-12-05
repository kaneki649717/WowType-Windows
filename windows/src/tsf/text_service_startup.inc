// Included once by text_service.cpp, inside wowtype::tsf.

void TextService::recordKeyGate(unsigned gate) {
    if (lastKeyGate_ == gate) return;
    lastKeyGate_ = gate;
    tsfStatus(TsfStatus::KeyGate, S_OK, gate);
}

STDMETHODIMP TextService::OnSetFocus(BOOL foreground) {
    CallbackScope scope(*this);
    // This callback can occur synchronously inside AdviseKeyEventSink, before
    // composer_ exists. Do not force a mode or mutate a compartment here.
    tsfStatus(TsfStatus::KeyboardFocus, S_OK, foreground ? 1u : 0u);
    return S_OK;
}

void TextService::initializeKeyboardForInput(ITfContext *context) {
    if (!keyboardStartup_.pending() || !composer_ || !context || !keySinkAdvised_) return;
    const FocusReadIdentity identity{activationEpoch_, focusGeneration_, focusSession_};
    auto thread = threadMgr_;
    if (!thread || !inputReadCurrent(identity, context) || !around_.scopeKnown || around_.password) return;
    ComPtr<ITfKeystrokeMgr> keystrokes;
    CLSID foreground{};
    HRESULT hr = thread.As(&keystrokes);
    if (SUCCEEDED(hr)) hr = keystrokes->GetForeground(&foreground);
    const bool owner = hr == S_OK && IsEqualCLSID(foreground, kClsidTextService);
    if (!owner) {
        tsfStatus(TsfStatus::Startup, hr, 1); // not our foreground keyboard
        return;
    }
    if (!inputReadCurrent(identity, context)) return;
    const bool disabled = keyboardDisabled(context);
    const auto ticket = keyboardStartup_.begin(activated_, owner,
        inputReadCurrent(identity, context), disabled, around_.scopeKnown, around_.password);
    if (!ticket) return;
    // English/Chinese stays entirely in Composer. Opening the TSF keyboard
    // enables routing; it does not select Chinese or rewrite user settings.
    hr = setKeyboardOpen(true);
    const bool current = inputReadCurrent(identity, context);
    keyboardStartup_.finish(*ticket, SUCCEEDED(hr), current);
    tsfStatus(TsfStatus::Startup, hr, current ? 2u : 3u);
}
