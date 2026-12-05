#include "../src/tsf/keyboard_startup.h"
#include <cstdio>

using wowtype::tsf::KeyboardStartup;
int main() {
    unsigned assertions = 0, failures = 0;
    const auto check = [&](bool ok, const char *name) {
        ++assertions;
        if (!ok) ++failures;
        std::printf("%s %s\n", ok ? "ok" : "FAIL", name);
    };
    KeyboardStartup state;
    check(!state.pending() && !state.begin(true, true, true, false, true, false), "inactive has no startup write");
    state.activate();
    check(state.pending(), "activation leaves initialization pending until a real input context");
    check(!state.begin(false, true, true, false, true, false), "inactive service cannot initialize");
    check(!state.begin(true, false, true, false, true, false), "another foreground TIP cannot be changed");
    check(!state.begin(true, true, false, false, true, false), "stale or missing document cannot initialize");
    check(!state.begin(true, true, true, true, true, false), "disabled and empty contexts remain untouched");
    check(!state.begin(true, true, true, false, false, false), "unknown input scope stays untouched");
    check(!state.begin(true, true, true, false, true, true), "password context stays untouched");
    auto first = state.begin(true, true, true, false, true, false);
    check(first.has_value(), "first ordinary key can reopen a stale startup compartment");
    check(!state.begin(true, true, true, false, true, false), "reentrant compartment callbacks cannot start another write");
    state.finish(*first, false, true);
    check(state.pending(), "failed initialization is not marked ready");
    auto retry = state.begin(true, true, true, false, true, false);
    check(retry.has_value(), "the next real input can retry a failed write");
    state.finish(*retry, true, false);
    check(state.pending(), "a focus-changing completion cannot initialize a new context");
    auto ready = state.begin(true, true, true, false, true, false);
    state.finish(*ready, true, true);
    check(!state.pending(), "successful current initialization completes once");
    check(!state.begin(true, true, true, false, true, false), "later explicit keyboard close is not forcibly undone");
    state.activate();
    auto old = state.begin(true, true, true, false, true, false);
    state.deactivate();
    state.activate();
    auto fresh = state.begin(true, true, true, false, true, false);
    state.finish(*old, true, true);
    check(state.pending(), "old activation completion cannot consume new activation work");
    check(!state.begin(true, true, true, false, true, false), "old completion cannot clear a new in-flight guard");
    state.finish(*fresh, true, true);
    check(!state.pending(), "current activation completes normally");
    bool cycles = true;
    for (unsigned i = 0; i < 10000; ++i) {
        state.activate();
        auto ticket = state.begin(true, true, true, false, true, false);
        cycles = cycles && ticket.has_value();
        if (ticket) state.finish(*ticket, true, true);
        cycles = cycles && !state.pending();
        state.deactivate();
    }
    check(cycles, "ten thousand activation cycles remain independent");
    std::printf("Keyboard startup: %u assertions, %u failures\n", assertions, failures);
    return failures ? 1 : 0;
}
