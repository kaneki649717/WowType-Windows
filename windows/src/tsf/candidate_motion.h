#pragma once

#include <algorithm>
#include <cstdint>

namespace wowtype::tsf {

inline float popupSmoothStep(float progress) {
    const float t = std::clamp(progress, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

inline int popupInterpolate(int from, int to, float progress) {
    const float t = popupSmoothStep(progress);
    return from + static_cast<int>((to - from) * t);
}

inline bool popupNeedsPaint(bool wasVisible, bool pageChanged, bool accentChanged, bool themeChanged,
                            bool darknessChanged, bool fontSizeChanged, bool layoutChanged, bool sizeChanged,
                            bool surfaceChanged) {
    return !wasVisible || pageChanged || accentChanged || themeChanged || darknessChanged || fontSizeChanged ||
           layoutChanged || sizeChanged || surfaceChanged;
}

enum class PopupMotionPhase { Hidden, Showing, Visible, Hiding, Committing };

struct PopupMotionFrame {
    float opacity = 0;
    float offsetY = 0;
    bool visible = false;
    bool interactive = false;
};

class PopupMotion {
public:
    PopupMotionPhase phase() const { return phase_; }
    bool active() const {
        return phase_ == PopupMotionPhase::Showing || exiting();
    }
    bool exiting() const {
        return phase_ == PopupMotionPhase::Hiding || phase_ == PopupMotionPhase::Committing;
    }
    bool interactive() const {
        return phase_ == PopupMotionPhase::Showing || phase_ == PopupMotionPhase::Visible;
    }
    PopupMotionFrame frame(std::uint64_t now) const {
        if (phase_ == PopupMotionPhase::Hidden) return {};
        if (phase_ == PopupMotionPhase::Visible) return {1, 0, true, true};
        const auto elapsed = now >= started_ ? now - started_ : 0;
        const float progress = duration_ ? static_cast<float>(elapsed) / duration_ : 1;
        const float eased = popupSmoothStep(progress);
        return {fromOpacity_ + (toOpacity_ - fromOpacity_) * eased,
                fromOffset_ + (toOffset_ - fromOffset_) * eased, true, interactive()};
    }
    void advance(std::uint64_t now) {
        if (active() && now >= started_ && now - started_ >= duration_) finish();
    }
    void finish() {
        if (!active()) return;
        phase_ = phase_ == PopupMotionPhase::Showing ? PopupMotionPhase::Visible : PopupMotionPhase::Hidden;
    }
    void rebase(float deltaY) {
        if (!active()) return;
        fromOffset_ += deltaY;
        toOffset_ += deltaY;
    }
    void show(std::uint64_t now, bool animate, float entranceOffset) {
        advance(now);
        if (!animate) { phase_ = PopupMotionPhase::Visible; return; }
        if (phase_ == PopupMotionPhase::Hidden) {
            begin(PopupMotionPhase::Showing, now, {0, entranceOffset, false, false}, 1, 0, 140);
        } else if (exiting()) {
            begin(PopupMotionPhase::Showing, now, frame(now), 1, 0, 140);
        }
    }
    void hide(std::uint64_t now, bool animate) {
        advance(now);
        if (!animate) { phase_ = PopupMotionPhase::Hidden; return; }
        if (phase_ == PopupMotionPhase::Hidden || exiting()) return;
        const auto current = frame(now);
        begin(PopupMotionPhase::Hiding, now, current, 0, current.offsetY, 140);
    }
    void commit(std::uint64_t now, bool animate, float caretOffset) {
        advance(now);
        if (phase_ == PopupMotionPhase::Hidden) return;
        if (!animate) { phase_ = PopupMotionPhase::Hidden; return; }
        if (phase_ != PopupMotionPhase::Committing) {
            begin(PopupMotionPhase::Committing, now, frame(now), 0, caretOffset, 120);
        }
    }

private:
    void begin(PopupMotionPhase phase, std::uint64_t now, const PopupMotionFrame &from,
               float toOpacity, float toOffset, std::uint64_t duration) {
        phase_ = phase;
        started_ = now;
        duration_ = duration;
        fromOpacity_ = from.opacity;
        fromOffset_ = from.offsetY;
        toOpacity_ = toOpacity;
        toOffset_ = toOffset;
    }

    PopupMotionPhase phase_ = PopupMotionPhase::Hidden;
    std::uint64_t started_ = 0;
    std::uint64_t duration_ = 0;
    float fromOpacity_ = 0;
    float toOpacity_ = 0;
    float fromOffset_ = 0;
    float toOffset_ = 0;
};

} // namespace wowtype::tsf
