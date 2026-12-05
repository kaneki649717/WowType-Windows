#pragma once
#include <cstdint>
#include <optional>

namespace wowtype::tsf {

inline bool keyboardInitializationAllowed(bool active, bool ownsKeyboard, bool currentDocument,
                                           bool disabled, bool knownScope, bool password) {
    return active && ownsKeyboard && currentDocument && !disabled && knownScope && !password;
}

// One initialization per TIP activation, not a policy to force Chinese on focus.
// Reserve before COM probes: callbacks during the probes must not start another
// initialization. The caller must validate write permission AFTER those probes.
class KeyboardStartup {
public:
    void activate() { ++serial_; pending_ = true; writing_ = false; }
    void deactivate() { ++serial_; pending_ = false; writing_ = false; }
    bool pending() const { return pending_; }
    std::optional<uint64_t> reserve() {
        if (!pending_ || writing_) return {};
        writing_ = true;
        return serial_;
    }
    void finish(uint64_t ticket, bool succeeded, bool current) {
        if (ticket != serial_ || !writing_) return;
        writing_ = false;
        if (succeeded && current) pending_ = false;
    }
private:
    uint64_t serial_ = 0;
    bool pending_ = false;
    bool writing_ = false;
};

} // namespace wowtype::tsf
