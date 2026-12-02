#pragma once

#include <optional>
#include <string>
#include <utility>

namespace wowtype {
class PendingClipboard {
public:
    void receive(std::string text) { text_ = std::move(text); }
    bool pending() const { return text_.has_value(); }
    template <class Write> bool retry(Write &&write) {
        if (!text_ || !write(*text_)) {
            return false;
        }
        text_.reset();
        return true;
    }
private:
    std::optional<std::string> text_;
};
} // namespace wowtype
