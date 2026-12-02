#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

namespace wowtype {

struct CandidateStyle {
    int layoutFontSize = 17;
    int textFontSize = 0;
    int numberFontSize = 0;
    int spacing = 8;
    int cornerRadius = 4;
    bool numberDot = true;

    CandidateStyle normalized() const {
        return {std::clamp(layoutFontSize, 10, 40), std::clamp(textFontSize, 0, 40),
                std::clamp(numberFontSize, 0, 40), std::clamp(spacing, 0, 40),
                std::clamp(cornerRadius, 0, 24), numberDot};
    }
    float textSize() const { return textFontSize ? static_cast<float>(textFontSize) : static_cast<float>(layoutFontSize); }
    float numberSize() const { return numberFontSize ? static_cast<float>(numberFontSize) : layoutFontSize * 0.72f; }
    float itemPadding() const { return std::min(spacing, 8) * 0.5f; }
    float itemGap() const { return static_cast<float>(std::max(0, spacing - 8)); }
    float radius(float width, float height) const {
        return std::max(0.0f, std::min({static_cast<float>(cornerRadius), width * 0.5f, height * 0.5f}));
    }
    bool operator==(const CandidateStyle &other) const {
        return layoutFontSize == other.layoutFontSize && textFontSize == other.textFontSize &&
               numberFontSize == other.numberFontSize && spacing == other.spacing &&
               cornerRadius == other.cornerRadius && numberDot == other.numberDot;
    }
    bool operator!=(const CandidateStyle &other) const { return !(*this == other); }
};

inline int candidateRegionDiameter(const CandidateStyle &style, int width, int height, unsigned dpi) {
    if (width <= 0 || height <= 0 || dpi == 0) return 0;
    const float scale = dpi / 96.0f;
    return std::min({width, height, static_cast<int>(std::lround(2 * style.radius(width / scale, height / scale) * scale))});
}

struct CandidateInkPlacement {
    float x = 0;
    float y = 0;
    float scale = 1;
    bool drawable = false;
};

inline CandidateInkPlacement fitCandidateInk(float left, float top, float inkWidth, float inkHeight,
                                              float x, float y, float width, float height,
                                              float scaleLimit = 1.0f, bool centered = false) {
    if (!std::isfinite(left) || !std::isfinite(top) || !std::isfinite(inkWidth) || !std::isfinite(inkHeight) ||
        !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(width) || !std::isfinite(height) ||
        !std::isfinite(scaleLimit) || inkWidth <= 0 || inkHeight <= 0 || width <= 0 || height <= 0 || scaleLimit <= 0) return {};
    const float scale = std::min({1.0f, scaleLimit, width / inkWidth, height / inkHeight});
    return {x + (centered ? (width - inkWidth * scale) * 0.5f : 0.0f) - left * scale,
            y + (height - inkHeight * scale) * 0.5f - top * scale, scale, true};
}

struct CandidateInkSlot {
    float inkLeft = 0, inkTop = 0, inkWidth = 0, inkHeight = 0;
    float x = 0, y = 0, width = 0, height = 0;
    bool centered = false;
};

inline std::vector<CandidateInkPlacement> placeCandidateInkSlots(const std::vector<CandidateInkSlot> &slots) {
    std::vector<CandidateInkPlacement> placements;
    placements.reserve(slots.size());
    for (const auto &slot : slots) {
        placements.push_back(fitCandidateInk(slot.inkLeft, slot.inkTop, slot.inkWidth, slot.inkHeight,
                                             slot.x, slot.y, slot.width, slot.height, 1.0f, slot.centered));
    }
    return placements;
}

} // namespace wowtype
