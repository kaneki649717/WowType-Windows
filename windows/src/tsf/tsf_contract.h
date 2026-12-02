#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <limits>
#include <memory>
#include <optional>
#include <string_view>

namespace wowtype::tsf {

inline constexpr bool highSurrogate(uint32_t unit) { return unit >= 0xD800 && unit <= 0xDBFF; }
inline constexpr bool lowSurrogate(uint32_t unit) { return unit >= 0xDC00 && unit <= 0xDFFF; }
inline constexpr uint32_t surrogateScalar(uint32_t high, uint32_t low) {
    return 0x10000u + ((high - 0xD800u) << 10) + low - 0xDC00u;
}

inline uint32_t firstUtf16Scalar(std::u16string_view text) {
    if (text.empty()) return 0;
    const uint32_t first = text.front();
    if (highSurrogate(first)) {
        return text.size() > 1 && lowSurrogate(text[1]) ? surrogateScalar(first, text[1]) : 0xFFFDu;
    }
    return lowSurrogate(first) ? 0xFFFDu : first;
}

inline uint32_t lastUtf16Scalar(std::u16string_view text) {
    if (text.empty()) return 0;
    const uint32_t last = text.back();
    if (lowSurrogate(last)) {
        return text.size() > 1 && highSurrogate(text[text.size() - 2])
                   ? surrogateScalar(text[text.size() - 2], last) : 0xFFFDu;
    }
    return highSurrogate(last) ? 0xFFFDu : last;
}

inline int firstUtf16Width(std::u16string_view text) {
    return text.empty() ? 0 : (text.size() > 1 && highSurrogate(text[0]) && lowSurrogate(text[1]) ? 2 : 1);
}

inline int lastUtf16Width(std::u16string_view text) {
    return text.empty() ? 0 : (text.size() > 1 && highSurrogate(text[text.size() - 2]) && lowSurrogate(text.back()) ? 2 : 1);
}

struct RangeTextRead {
    std::size_t count;
    bool end;
    bool valid;
};

template <class Character, class Reader>
bool rangeTextMatches(std::basic_string_view<Character> expected, Reader read) {
    Character buffer[128]{};
    std::size_t offset = 0;
    for (;;) {
        const auto result = read(buffer, sizeof(buffer) / sizeof(Character));
        if (!result.valid || result.count > sizeof(buffer) / sizeof(Character) ||
            result.count > expected.size() - offset ||
            expected.substr(offset, result.count) != std::basic_string_view<Character>(buffer, result.count)) {
            return false;
        }
        offset += result.count;
        if (result.end) return offset == expected.size();
        if (result.count == 0) return false;
    }
}

inline bool canUpdatePopup(bool threadFocused, bool cancelled, bool generationMatches, bool contextMatches) {
    return threadFocused && !cancelled && generationMatches && contextMatches;
}

struct FocusReadIdentity {
    uint64_t epoch;
    uint64_t generation;
    uint64_t session;
};

inline bool focusReadIsCurrent(const FocusReadIdentity &read, const FocusReadIdentity &current,
                               bool activated, bool focused, bool contextMatches) {
    return activated && focused && contextMatches && read.epoch == current.epoch &&
           read.generation == current.generation && read.session == current.session;
}

inline bool popupLayoutMayRecover(bool noLayout, bool succeeded, bool hasExtent) {
    return noLayout || (succeeded && !hasExtent);
}

inline bool popupAnchorIsRecent(bool valid, uint64_t now, uint64_t lastSuccess, uint64_t graceMs) {
    return valid && now >= lastSuccess && now - lastSuccess <= graceMs;
}

inline uint32_t hardwareKeyCode(uint32_t lParam) {
    return ((lParam >> 16) & 0xFFu) | ((lParam & 0x01000000u) ? 0xE000u : 0u);
}

inline bool sameHardwareKey(uint32_t firstVirtual, uint32_t firstParam, uint32_t secondVirtual, uint32_t secondParam) {
    return firstVirtual == secondVirtual && ((firstParam ^ secondParam) & 0x01FF0000u) == 0;
}

struct PopupRect { int left, top, right, bottom; };
struct PopupPlacement { int x, y, width, height; };

inline PopupPlacement placePopup(const PopupRect &anchor, const PopupRect &work, int width, int height, int gap) {
    const int availableWidth = std::max(1, work.right - work.left);
    const int availableHeight = std::max(1, work.bottom - work.top);
    width = std::clamp(width, 1, availableWidth);
    height = std::clamp(height, 1, availableHeight);
    const int x = std::clamp(anchor.left, work.left, work.right - width);
    const int64_t below = static_cast<int64_t>(anchor.bottom) + gap;
    const int64_t above = static_cast<int64_t>(anchor.top) - height - gap;
    const int64_t preferred = below + height <= work.bottom ? below : above;
    const int y = static_cast<int>(std::clamp(preferred, static_cast<int64_t>(work.top),
                                             static_cast<int64_t>(work.bottom - height)));
    return {x, y, width, height};
}

inline float popupScroll(float current, float delta, float contentHeight, float viewportHeight) {
    return std::clamp(current + delta, 0.0f, std::max(0.0f, contentHeight - viewportHeight));
}

struct PopupReadTicket {
    uint64_t serial;
    uint64_t generation;
};

class PopupReadGate {
public:
    bool request(uint64_t generation, bool contentChanged) {
        if (!contentChanged && (pending_ || active_)) return false;
        pending_ = generation;
        return true;
    }
    std::optional<PopupReadTicket> begin() {
        if (active_ || !pending_ || serial_ == std::numeric_limits<uint64_t>::max()) return {};
        active_ = PopupReadTicket{++serial_, *pending_};
        pending_.reset();
        return active_;
    }
    bool current(const PopupReadTicket &ticket) const {
        return active_ && active_->serial == ticket.serial && active_->generation == ticket.generation;
    }
    bool finish(const PopupReadTicket &ticket) {
        if (!current(ticket)) return false;
        active_.reset();
        return true;
    }
    void cancel() {
        pending_.reset();
        active_.reset();
    }
    bool active() const { return active_.has_value(); }
    bool pending() const { return pending_.has_value(); }
private:
    std::optional<uint64_t> pending_;
    std::optional<PopupReadTicket> active_;
    uint64_t serial_ = 0;
};

template <class Batch> class SerialEditQueue {
public:
    void push(std::shared_ptr<Batch> batch) { queued_.push_back(std::move(batch)); }
    std::shared_ptr<Batch> begin() {
        if (active_ || queued_.empty()) return {};
        active_ = queued_.front();
        queued_.pop_front();
        return active_;
    }
    void complete(const std::shared_ptr<Batch> &batch) {
        if (active_ == batch) active_.reset();
    }
    bool retry(const std::shared_ptr<Batch> &batch) {
        if (!active_ || active_ != batch) return false;
        queued_.push_front(std::move(active_));
        return true;
    }
    bool active() const { return static_cast<bool>(active_); }
    bool pending() const { return !queued_.empty(); }
    bool empty() const { return !active_ && queued_.empty(); }
    void markAllForPersistence() {
        if (active_) active_->persistAfter = true;
        for (auto &batch : queued_) batch->persistAfter = true;
    }
    template <class Predicate> void discard(Predicate predicate) {
        if (active_ && predicate(*active_)) active_->cancelled = true;
        for (auto it = queued_.begin(); it != queued_.end();) {
            if (predicate(**it)) it = queued_.erase(it);
            else ++it;
        }
    }
private:
    std::deque<std::shared_ptr<Batch>> queued_;
    std::shared_ptr<Batch> active_;
};

} // namespace wowtype::tsf
