#pragma once
#include <cstdint>
#include <optional>

namespace wowtype::tsf {

// A new TIP must initialize the shared keyboard compartment after its first
// real document and foreground ownership exist, not only during ActivateEx.
// This is a one-shot bootstrap, NOT a policy to force Chinese on every focus.
class KeyboardStartup {
public:
    void activate() { ++serial_; pending_ = true; writing_ = false; }
    void deactivate() { ++serial_; pending_ = false; writing_ = false; }
    bool pending() const { return pending_; }
    std::optional<uint64_t> begin(bool active, bool ownsKeyboard, bool currentDocument,
                                  bool disabled, bool knownScope, bool password) {
        if (!pending_ || writing_ || !active || !ownsKeyboard || !currentDocument ||
            disabled || !knownScope || password) return {};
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
