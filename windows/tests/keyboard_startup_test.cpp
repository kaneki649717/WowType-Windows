#include "../src/tsf/keyboard_startup.h"
#include <cstdio>

using wowtype::tsf::KeyboardStartup;
using wowtype::tsf::keyboardInitializationAllowed;
int main() {
    unsigned assertions = 0, failures = 0;
    const auto check = [&](bool ok, const char *name) {
        ++assertions;
        if (!ok) ++failures;
        std::printf("%s %s\n", ok ? "ok" : "FAIL", name);
    };
    check(keyboardInitializationAllowed(true, true, true, false, true, false), "current ordinary input permits startup write");
    check(!keyboardInitializationAllowed(false, true, true, false, true, false), "inactive service cannot initialize");
    check(!keyboardInitializationAllowed(true, false, true, false, true, false), "another foreground TIP cannot be changed");
    check(!keyboardInitializationAllowed(true, true, false, false, true, false), "stale or missing document cannot initialize");
    check(!keyboardInitializationAllowed(true, true, true, true, true, false), "disabled and empty contexts remain untouched");
    check(!keyboardInitializationAllowed(true, true, true, false, false, false), "unknown input scope stays untouched");
    check(!keyboardInitializationAllowed(true, true, true, false, true, true), "password context stays untouched");
    KeyboardStartup state;
    check(!state.pending() && !state.reserve(), "inactive has no startup reservation");
    state.activate();
    check(state.pending(), "activation leaves initialization pending until a real input context");
    auto first = state.reserve();
    check(first.has_value(), "reserve before any external COM probes");
    check(!state.reserve(), "reentrant COM probes cannot reserve a second initialization");
    state.finish(*first, false, true);
    check(state.pending(), "failed initialization is not marked ready");
    auto retry = state.reserve();
    check(retry.has_value(), "the next real input can retry a failed write");
    state.finish(*retry, true, false);
    check(state.pending(), "a focus-changing completion cannot initialize a new context");
    auto ready = state.reserve();
    state.finish(*ready, true, true);
    check(!state.pending(), "successful current initialization completes once");
    check(!state.reserve(), "later explicit keyboard close is not forcibly undone");
    state.activate();
    auto old = state.reserve();
    state.deactivate();
    state.activate();
    auto fresh = state.reserve();
    state.finish(*old, true, true);
    check(state.pending(), "old activation completion cannot consume new activation work");
    check(!state.reserve(), "old completion cannot clear a new in-flight guard");
    state.finish(*fresh, true, true);
    check(!state.pending(), "current activation completes normally");
    bool cycles = true;
    for (unsigned i = 0; i < 10000; ++i) {
        state.activate();
        auto ticket = state.reserve();
        cycles = cycles && ticket.has_value();
        if (ticket) state.finish(*ticket, true, true);
        cycles = cycles && !state.pending();
        state.deactivate();
    }
    check(cycles, "ten thousand activation cycles remain independent");
    std::printf("Keyboard startup: %u assertions, %u failures\n", assertions, failures);
    return failures ? 1 : 0;
}
