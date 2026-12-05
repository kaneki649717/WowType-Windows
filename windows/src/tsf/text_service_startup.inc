// Included once by text_service.cpp, inside wowtype::tsf.

void TextService::recordKeyGate(unsigned gate) {
    if (lastKeyGate_ == gate) return;
    lastKeyGate_ = gate;
    tsfStatus(TsfStatus::KeyGate, S_OK, gate);
}

STDMETHODIMP TextService::OnSetFocus(BOOL foreground) {
    CallbackScope scope(*this);
    // This can run inside AdviseKeyEventSink, before composer_ exists, or inside
    // any later compartment call. Invalidate the caller's ownership snapshot,
    // but do not clear its in-flight guard or rearm a completed bootstrap.
    ++keyboardFocusGeneration_;
    tsfStatus(TsfStatus::KeyboardFocus, S_OK, foreground ? 1u : 0u);
    return S_OK;
}

void TextService::initializeKeyboardForInput(ITfContext *context) {
    if (!activated_ || !composer_ || !context || !keySinkAdvised_) return;
    // Reserve before the first external probe, not merely before SetValue:
    // even QueryInterface/GetValue can synchronously deliver another key.
    const auto ticket = keyboardStartup_.reserve();
    if (!ticket) return;
    struct Reservation {
        KeyboardStartup &startup;
        uint64_t ticket;
        ~Reservation() { startup.finish(ticket, false, false); }
    } reservation{keyboardStartup_, *ticket};

    const auto epoch = activationEpoch_;
    const auto generation = focusGeneration_;
    const auto session = focusSession_;
    const auto keyboardFocus = keyboardFocusGeneration_;
    const TfClientId client = clientId_;
    const auto *composer = composer_.get();
    const auto thread = threadMgr_;
    const auto focus = focusContext_;
    const ComPtr<ITfContext> input(context);
    // Keep this predicate COM-free. A final QueryInterface here would open a
    // new reentry window between the foreground check and the actual write.
    const auto current = [&] {
        return activated_ && threadFocused_ && keySinkAdvised_ && composer &&
               composer_.get() == composer && epoch == activationEpoch_ &&
               generation == focusGeneration_ && session == focusSession_ &&
               keyboardFocus == keyboardFocusGeneration_ && client == clientId_ &&
               thread && threadMgr_.Get() == thread.Get() &&
               focus && focusContext_.Get() == focus.Get();
    };
    if (!current() || !around_.scopeKnown || around_.password) return;

    // COM interface pointer aliases are valid; compare pinned IUnknowns once,
    // then use only the captured generations/pointers for subsequent fences.
    ComPtr<IUnknown> inputIdentity, focusIdentity;
    HRESULT hr = input.As(&inputIdentity);
    if (hr != S_OK || !inputIdentity || !current()) return;
    hr = focus.As(&focusIdentity);
    if (hr != S_OK || !focusIdentity || !current() || inputIdentity != focusIdentity) return;

    ComPtr<ITfKeystrokeMgr> keystrokes;
    hr = thread.As(&keystrokes);
    if (hr != S_OK || !keystrokes || !current()) return;
    ComPtr<ITfCompartmentMgr> compartments;
    hr = thread.As(&compartments);
    if (hr != S_OK || !compartments || !current()) return;
    ComPtr<ITfCompartment> keyboard;
    hr = compartments->GetCompartment(GUID_COMPARTMENT_KEYBOARD_OPENCLOSE, &keyboard);
    if (hr != S_OK || !keyboard || !current()) return;

    // A startup write is stricter than the legacy read-only key gate: an
    // unreadable disabled/empty-context value is NOT evidence of permission.
    ComPtr<ITfCompartmentMgr> inputCompartments;
    hr = input.As(&inputCompartments);
    if (hr != S_OK || !inputCompartments || !current()) return;
    for (const GUID &guid : {GUID_COMPARTMENT_KEYBOARD_DISABLED, GUID_COMPARTMENT_EMPTYCONTEXT}) {
        ComPtr<ITfCompartment> compartment;
        hr = inputCompartments->GetCompartment(guid, &compartment);
        if (hr != S_OK || !compartment || !current()) return;
        VARIANT value;
        VariantInit(&value);
        const HRESULT read = compartment->GetValue(&value);
        const bool absent = (read == S_FALSE || read == S_OK) && value.vt == VT_EMPTY;
        const bool enabled = read == S_OK && value.vt == VT_I4 && value.lVal == 0;
        // Clear even unexpected types; Release from VariantClear can reenter.
        VariantClear(&value);
        if (!current()) return;
        if (!absent && !enabled) {
            tsfStatus(TsfStatus::Startup, FAILED(read) ? read : S_FALSE, 2);
            return;
        }
    }

    // Acquire everything before the authoritative foreground probe. There is
    // no external COM call between this last ownership check and SetValue.
    CLSID foreground{};
    hr = keystrokes->GetForeground(&foreground);
    const bool owner = hr == S_OK && IsEqualCLSID(foreground, kClsidTextService);
    if (!current()) return;
    if (!keyboardInitializationAllowed(activated_, owner, true, false,
                                       around_.scopeKnown, around_.password)) {
        tsfStatus(TsfStatus::Startup, hr, 1);
        return;
    }
    // Composer's explicit English/Chinese choice is untouched. A shared
    // OPENCLOSE=false set before the first key cannot be distinguished from
    // stale activation state; only closes AFTER a completed bootstrap are
    // guaranteed not to be reopened by this one-shot initializer.
    VARIANT value;
    VariantInit(&value);
    value.vt = VT_I4;
    value.lVal = TRUE;
    hr = keyboard->SetValue(client, &value);
    if (hr != S_OK || !current()) {
        tsfStatus(TsfStatus::Startup, hr, current() ? 2u : 3u);
        return;
    }

    VARIANT observed;
    VariantInit(&observed);
    const HRESULT read = keyboard->GetValue(&observed);
    const bool matches = read == S_OK && observed.vt == VT_I4 && observed.lVal != 0;
    VariantClear(&observed);
    const bool stillCurrent = current();
    keyboardStartup_.finish(*ticket, matches, stillCurrent);
    const HRESULT result = matches ? S_OK : FAILED(read) ? read : E_FAIL;
    // Do not roll back a write if SetValue reentered a focus/profile switch:
    // that would be a second mutation of a compartment another TIP now owns.
    tsfStatus(TsfStatus::Startup, result, stillCurrent ? 2u : 3u);
}
