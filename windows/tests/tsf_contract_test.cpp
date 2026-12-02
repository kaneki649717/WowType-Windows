#include "../src/tsf/tsf_contract.h"
#include "../src/tsf/candidate_motion.h"
#include "../src/common/candidate_style.h"
#include <limits>

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace wowtype::tsf;

namespace {
int failures = 0;
int assertions = 0;
void check(bool passed, const char *name) {
    ++assertions;
    std::printf("%s %s\n", passed ? "ok  " : "FAIL", name);
    if (!passed) ++failures;
}
struct Batch {
    int context;
    std::vector<std::string> operations;
    bool cancelled = false;
    bool persistAfter = false;
    uint64_t epoch = 0;
};

void focusReadContract() {
    const FocusReadIdentity first{4, 9, 17};
    check(focusReadIsCurrent(first, first, true, true, true),
          "a fresh focused read can publish its surroundings and scope");
    check(!focusReadIsCurrent(first, first, true, false, true),
          "losing thread focus rejects an outstanding surroundings read");
    check(!focusReadIsCurrent(first, {4, 9, 19}, true, true, true),
          "same-context loss and regain cannot revive a pre-loss safe scope or key");
    check(!focusReadIsCurrent(first, {4, 9, 18}, true, true, true),
          "a same-context document focus notification invalidates the old read");
    check(!focusReadIsCurrent(first, {5, 9, 17}, true, true, true),
          "reactivation rejects an old read even when context and focus counters match");
    check(!focusReadIsCurrent(first, {4, 10, 17}, true, true, true),
          "switching the document context invalidates a pending key read");
    check(!focusReadIsCurrent(first, first, true, true, false) &&
          !focusReadIsCurrent(first, first, false, true, true),
          "different COM context identity and deactivation both reject stale input reads");
    bool isolated = true;
    for (uint64_t cycle = 0; cycle < 10000; ++cycle) {
        const FocusReadIdentity before{4, 9, 17 + cycle * 2};
        const FocusReadIdentity after{4, 9, 19 + cycle * 2};
        isolated = isolated && !focusReadIsCurrent(before, after, true, true, true) &&
                   focusReadIsCurrent(after, after, true, true, true);
    }
    check(isolated, "ten thousand same-context focus round trips reject old reads and accept fresh ones");
}

void candidateStyleContract() {
    using wowtype::CandidateStyle;
    using wowtype::fitCandidateInk;
    using wowtype::candidateRegionDiameter;
    CandidateStyle style;
    check(style.layoutFontSize == 17 && style.textSize() == 17 && std::fabs(style.numberSize() - 12.24f) < 0.001f,
          "new visual controls preserve automatic legacy sizes");
    check(style.spacing == 8 && style.numberDot && style.cornerRadius == 4,
          "new visual controls preserve legacy spacing labels and radius");
    const auto clamped = CandidateStyle{99, -1, 99, -1, 99, false}.normalized();
    check(clamped.layoutFontSize == 40 && clamped.textFontSize == 0 && clamped.numberFontSize == 40 &&
              clamped.spacing == 0 && clamped.cornerRadius == 24 && !clamped.numberDot,
          "candidate style independently clamps every untrusted size");
    bool independent = true;
    for (int base = 10; base <= 40; ++base) {
        for (int size = 0; size <= 40; ++size) {
            CandidateStyle text{base, size, 0, 8, 4, true};
            CandidateStyle number{base, 0, size, 8, 4, true};
            independent = independent && text.layoutFontSize == base && number.layoutFontSize == base &&
                text.spacing == 8 && number.spacing == 8 && text.numberSize() == base * 0.72f &&
                number.textSize() == static_cast<float>(base) && text.cornerRadius == 4 && number.cornerRadius == 4;
        }
    }
    check(independent, "independent glyph and number sizes never change layout font spacing or geometry radius");
    bool gaps = true;
    for (int gap = 0; gap <= 40; ++gap) {
        style.spacing = gap;
        gaps = gaps && style.itemGap() >= 0 && style.itemPadding() >= 0 &&
               2 * style.itemPadding() + style.itemGap() == gap;
    }
    check(gaps, "all spacing values preserve the requested content gap without overlapping item rectangles");
    style = CandidateStyle{};
    const auto small = fitCandidateInk(1, 2, 7, 10, 20, 30, 18, 22);
    check(small.drawable && small.scale == 1 && small.x + 1 == 20 && small.y + 2 == 36,
          "smaller glyphs retain requested size and center their ink in an unchanged slot");
    const auto large = fitCandidateInk(-2, -3, 36, 44, 20, 30, 18, 22);
    check(large.drawable && large.scale == 0.5f && large.x - 1 == 20 && large.y - 1.5f == 30,
          "oversize glyphs uniformly fit the original slot without ellipsis or changing the box");
    const auto digit = fitCandidateInk(2, 4, 6, 10, 10, 20, 12, 24, 1, true);
    check(digit.drawable && digit.x + 2 == 13 && digit.y + 4 == 27,
          "number ink has equal top bottom and horizontal margins independent of its baseline");
    bool contained = true;
    for (int size = 1; size <= 40; ++size) for (int base = 10; base <= 40; ++base) {
        const float w = base * 2.13f, h = base * 1.18f;
        const float iw = size * 2.13f, ih = size * 1.18f;
        const auto fit = fitCandidateInk(-1.2f, 2.8f, iw, ih, 5, 9, w, h, 1, true);
        const float l = fit.x - 1.2f * fit.scale, t = fit.y + 2.8f * fit.scale;
        contained = contained && fit.drawable && fit.scale > 0 && fit.scale <= 1 &&
            l >= 4.999f && t >= 8.999f && l + iw * fit.scale <= 5 + w + 0.001f &&
            t + ih * fit.scale <= 9 + h + 0.001f && std::fabs((t - 9) - (9 + h - t - ih * fit.scale)) < 0.001f;
    }
    check(contained, "all independent sizes fit fixed layout slots with centered ink across the supported range");
    const auto limited = fitCandidateInk(0, 0, 9, 12, 0, 0, 15, 20, 0.6f);
    check(limited.drawable && std::fabs(limited.scale - 0.6f) < 0.001f,
          "an explicit per-slot scale limit is respected without changing the slot bounds");
    check(!fitCandidateInk(0, 0, 9, 12, 0, 0, 0, 20).drawable &&
          !fitCandidateInk(0, 0, 9, 12, 0, 0, 15, -1).drawable &&
          !fitCandidateInk(0, 0, 0, 12, 0, 0, 15, 20).drawable,
          "empty and clipped slots never draw into adjacent candidates");
    check(!fitCandidateInk(0, 0, std::numeric_limits<float>::infinity(), 12, 0, 0, 15, 20).drawable &&
          !fitCandidateInk(0, 0, 9, 12, 0, 0, 15, 20, std::numeric_limits<float>::quiet_NaN()).drawable,
          "invalid glyph metrics cannot create a nonfinite native drawing transform");
    style.cornerRadius = 0;
    check(style.radius(400, 30) == 0 && candidateRegionDiameter(style, 400, 30, 96) == 0,
          "zero corner radius applies square geometry to both outer and selected frames");
    style.cornerRadius = 24;
    check(style.radius(400, 30) == 15 && style.radius(100, 22) == 11,
          "outer and selected rectangles both become capsules at the maximum slider value");
    check(candidateRegionDiameter(style, 400, 30, 96) == 30 &&
          candidateRegionDiameter(style, 600, 45, 144) == 45 &&
          candidateRegionDiameter(style, 800, 60, 192) == 60,
          "window region diameter scales correctly at 100 150 and 200 percent DPI");
    style.cornerRadius = 4;
    check(candidateRegionDiameter(style, 400, 30, 96) == 8 &&
          candidateRegionDiameter(style, 600, 45, 144) == 12 &&
          candidateRegionDiameter(style, 800, 60, 192) == 16,
          "default window radius remains stable in DIP across monitors");
    check(candidateRegionDiameter(style, 0, 30, 96) == 0 && candidateRegionDiameter(style, 400, 30, 0) == 0,
          "invalid window bounds never create an oversized native region");
    check(popupLayoutMayRecover(true, false, false) && popupLayoutMayRecover(false, true, false),
          "no-layout and transient empty success can reuse only a qualified existing anchor");
    check(!popupLayoutMayRecover(false, false, false) && !popupLayoutMayRecover(false, true, true),
          "hard layout failure cannot keep an obsolete popup visible");
}


void candidateInkBatchContract() {
    using wowtype::CandidateInkPlacement;
    using wowtype::CandidateInkSlot;
    using wowtype::CandidateStyle;
    using wowtype::placeCandidateInkSlots;
    const auto near = [](float a, float b) { return std::fabs(a - b) < 0.002f; };
    const auto same = [&](const CandidateInkPlacement &a, const CandidateInkPlacement &b) {
        return a.drawable == b.drawable && near(a.x, b.x) && near(a.y, b.y) && near(a.scale, b.scale);
    };
    const auto contained = [&](const CandidateInkSlot &slot, const CandidateInkPlacement &placed) {
        if (!placed.drawable || !std::isfinite(placed.x) || !std::isfinite(placed.y) ||
            !std::isfinite(placed.scale) || placed.scale <= 0 || placed.scale > 1) return false;
        const float left = placed.x + slot.inkLeft * placed.scale;
        const float top = placed.y + slot.inkTop * placed.scale;
        const float right = left + slot.inkWidth * placed.scale;
        const float bottom = top + slot.inkHeight * placed.scale;
        return left >= slot.x - 0.002f && top >= slot.y - 0.002f &&
               right <= slot.x + slot.width + 0.002f && bottom <= slot.y + slot.height + 0.002f &&
               near((top + bottom) * 0.5f, slot.y + slot.height * 0.5f) &&
               (!slot.centered || near((left + right) * 0.5f, slot.x + slot.width * 0.5f));
    };
    const CandidateInkSlot word{-2, 1, 40, 20, 10, 12, 32, 24, false};
    const CandidateInkSlot narrow{0, -1, 80, 20, 60, 12, 24, 24, false};
    check(placeCandidateInkSlots({}).empty(), "an empty candidate batch produces no drawing placements");
    const auto before = placeCandidateInkSlots({word});
    const auto crowded = placeCandidateInkSlots({word, narrow});
    const auto after = placeCandidateInkSlots({word});
    check(before.size() == 1 && crowded.size() == 2 && after.size() == 1,
          "candidate placement preserves page cardinality across A to A plus outlier to A");
    if (before.size() != 1 || crowded.size() != 2 || after.size() != 1) return;
    check(before[0].drawable && same(before[0], crowded[0]) && same(before[0], after[0]) &&
              crowded[1].drawable && crowded[1].scale < crowded[0].scale,
          "adding then removing a narrow long candidate cannot change the first candidate origin scale or visibility");
    check(contained(word, crowded[0]) && contained(narrow, crowded[1]),
          "independently fitted long candidates remain inside their own slots with centered ink");

    const CandidateInkSlot tallEmoji{-3, -7, 25, 88, 120, 12, 32, 24, false};
    const CandidateInkSlot hardLines{0, -2, 160, 72, 180, 12, 32, 24, false};
    const auto fallbackPage = placeCandidateInkSlots({word, tallEmoji, hardLines});
    check(fallbackPage.size() == 3 && same(before[0], fallbackPage[0]),
          "synthetic tall emoji and hard-line-break metrics cannot shrink an unrelated candidate");
    check(fallbackPage.size() == 3 && fallbackPage[1].scale < before[0].scale &&
              fallbackPage[2].scale < before[0].scale && contained(tallEmoji, fallbackPage[1]) &&
              contained(hardLines, fallbackPage[2]),
          "tall fallback and multiline ink adapt only inside their own unchanged single-row slots");

    CandidateInkSlot zeroWidth = narrow;
    zeroWidth.width = 0;
    CandidateInkSlot negativeHeight = narrow;
    negativeHeight.height = -1;
    CandidateInkSlot noInk = narrow;
    noInk.inkHeight = 0;
    CandidateInkSlot nonfinite = narrow;
    nonfinite.inkLeft = std::numeric_limits<float>::quiet_NaN();
    CandidateInkSlot infinite = narrow;
    infinite.inkWidth = std::numeric_limits<float>::infinity();
    const auto invalidPage = placeCandidateInkSlots({word, zeroWidth, negativeHeight, noInk, nonfinite, infinite, narrow});
    check(invalidPage.size() == 7 && same(before[0], invalidPage[0]) && same(crowded[1], invalidPage[6]),
          "invalid neighboring slots preserve the placement and order of both surviving candidates");
    bool invalidHidden = invalidPage.size() == 7;
    if (invalidHidden) for (std::size_t i = 1; i < 6; ++i) invalidHidden = !invalidPage[i].drawable && invalidHidden;
    check(invalidHidden, "invalid batch entries remain non-drawable instead of poisoning another entry scale");
    const auto reordered = placeCandidateInkSlots({hardLines, narrow, word, tallEmoji});
    check(reordered.size() == 4 && fallbackPage.size() == 3 && same(reordered[0], fallbackPage[2]) &&
              same(reordered[1], crowded[1]) && same(reordered[2], before[0]) && same(reordered[3], fallbackPage[1]),
          "permuting a page only permutes its output placements without selecting a different shared scale");
    const auto duplicated = placeCandidateInkSlots({word, narrow, word});
    check(duplicated.size() == 3 && same(duplicated[0], before[0]) && same(duplicated[1], crowded[1]) &&
              same(duplicated[2], before[0]),
          "duplicating a candidate cannot change either copy or its constrained neighbor");

    const CandidateInkSlot number{1, 4, 6, 10, 44, 12, 12, 24, true};
    const CandidateInkSlot comment{-1, 0, 56, 14, 100, 12, 24, 24, false};
    const std::vector<CandidateInkSlot> roles{word, number, comment};
    const auto rolePage = placeCandidateInkSlots(roles);
    bool sameRoleIsolated = true;
    for (const auto &role : roles) {
        auto constrained = role;
        constrained.inkWidth *= 30;
        constrained.inkHeight *= 6;
        constrained.x += 300;
        const auto solo = placeCandidateInkSlots({role});
        const auto withPeer = placeCandidateInkSlots({role, constrained});
        const auto restored = placeCandidateInkSlots({role});
        sameRoleIsolated = solo.size() == 1 && withPeer.size() == 2 && restored.size() == 1 &&
            same(solo[0], withPeer[0]) && same(solo[0], restored[0]) &&
            withPeer[1].scale < solo[0].scale && contained(constrained, withPeer[1]) && sameRoleIsolated;
    }
    check(sameRoleIsolated,
          "body number and comment placements each remain stable when an extreme peer appears and disappears");
    bool crossRoleIsolated = rolePage.size() == roles.size();
    bool crossRoleContained = crossRoleIsolated;
    for (std::size_t changed = 0; changed < roles.size(); ++changed) {
        auto page = roles;
        page[changed].inkWidth *= 30;
        page[changed].inkHeight *= 6;
        const auto placed = placeCandidateInkSlots(page);
        if (placed.size() != roles.size() || rolePage.size() != roles.size()) {
            crossRoleIsolated = false;
            crossRoleContained = false;
            continue;
        }
        for (std::size_t i = 0; i < roles.size(); ++i) {
            if (i != changed) crossRoleIsolated = same(placed[i], rolePage[i]) && crossRoleIsolated;
            crossRoleContained = contained(page[i], placed[i]) && crossRoleContained;
        }
    }
    check(crossRoleIsolated, "a constrained body number or comment never changes the other drawing roles");
    check(crossRoleContained, "each drawing role retains its own bounds and alignment when a neighboring role grows");

    const std::vector<CandidateInkSlot> dpiSlots{word, number, comment, tallEmoji, hardLines, narrow};
    const auto logical = placeCandidateInkSlots(dpiSlots);
    bool dpiEquivalent = logical.size() == dpiSlots.size();
    bool dpiContained = dpiEquivalent;
    for (const float factor : {1.0f, 1.5f, 2.0f}) {
        auto physical = dpiSlots;
        for (auto &slot : physical) {
            slot.inkLeft *= factor;
            slot.inkTop *= factor;
            slot.inkWidth *= factor;
            slot.inkHeight *= factor;
            slot.x *= factor;
            slot.y *= factor;
            slot.width *= factor;
            slot.height *= factor;
        }
        const auto placed = placeCandidateInkSlots(physical);
        if (placed.size() != dpiSlots.size() || logical.size() != dpiSlots.size()) {
            dpiEquivalent = false;
            dpiContained = false;
            continue;
        }
        for (std::size_t i = 0; i < placed.size(); ++i) {
            dpiEquivalent = placed[i].drawable == logical[i].drawable && near(placed[i].scale, logical[i].scale) &&
                near(placed[i].x, logical[i].x * factor) && near(placed[i].y, logical[i].y * factor) && dpiEquivalent;
            dpiContained = contained(physical[i], placed[i]) && dpiContained;
        }
    }
    check(dpiEquivalent, "100 150 and 200 percent geometry scales origins without changing per-slot fit ratios");
    check(dpiContained, "DPI-scaled negative bearings and centered labels remain inside their corresponding slots");

    bool automaticEquivalent = true;
    for (int base = 10; base <= 40; ++base) {
        const CandidateStyle automatic{base, 0, 0, 8, 4, true};
        const CandidateStyle explicitSize{base, base, 0, 8, 4, true};
        const auto syntheticSlot = [](const CandidateStyle &style) {
            return CandidateInkSlot{-style.textSize() * 0.1f, -style.textSize() * 0.2f,
                style.textSize() * 2.5f, style.textSize() * 1.4f, 5, 9,
                style.layoutFontSize * 2.13f, style.layoutFontSize * 1.18f, false};
        };
        const auto autoSlot = syntheticSlot(automatic);
        const auto explicitSlot = syntheticSlot(explicitSize);
        const auto automaticPage = placeCandidateInkSlots({autoSlot, narrow});
        const auto explicitPage = placeCandidateInkSlots({explicitSlot, narrow});
        const auto alone = placeCandidateInkSlots({autoSlot});
        automaticEquivalent = automaticPage.size() == 2 && explicitPage.size() == 2 && alone.size() == 1 &&
            same(automaticPage[0], explicitPage[0]) && same(automaticPage[1], explicitPage[1]) &&
            same(automaticPage[0], alone[0]) && automaticEquivalent;
    }
    check(automaticEquivalent,
          "automatic text size and an explicit size equal to the layout base have identical isolated geometry");
    std::vector<CandidateInkSlot> extremes;
    for (int base = 10; base <= 40; ++base) for (int size = 1; size <= 40; ++size) {
        extremes.push_back({-size * 0.2f, -size * 0.4f, size * 3.1f, size * 1.6f,
                            -20, 13, base * 2.13f, base * 1.18f, size % 2 == 0});
    }
    extremes.push_back({-3, -7, 1000000, 1000, 0, 0, 1, 1, true});
    const auto extremeFits = placeCandidateInkSlots(extremes);
    bool allContained = extremeFits.size() == extremes.size();
    if (allContained) for (std::size_t i = 0; i < extremes.size(); ++i) {
        allContained = contained(extremes[i], extremeFits[i]) && allContained;
    }
    check(allContained,
          "supported font extremes and million-unit synthetic ink retain independent finite contained placements");
}

void popupReadGateContract() {
    PopupReadGate gate;
    const PopupReadGate &observed = gate;
    check(!observed.active() && !observed.pending() && !gate.begin(),
          "idle popup gate has no read to dispatch");
    int acceptedLayouts = gate.request(7, false) ? 1 : 0;
    for (int i = 0; i < 10000; ++i) acceptedLayouts += gate.request(100 + i, false) ? 1 : 0;
    check(acceptedLayouts == 1 && observed.pending() && !observed.active(),
          "pending layout notifications coalesce without replacing the first generation");
    const auto first = gate.begin();
    check(first && first->serial != 0 && first->generation == 7 && observed.active() && !observed.pending(),
          "popup dispatch takes one pending generation and owns one read ticket");
    if (!first) return;
    int readRequests = 1;
    for (int i = 0; i < 10000; ++i) {
        acceptedLayouts += gate.request(7, false) ? 1 : 0;
        if (gate.begin()) ++readRequests;
    }
    const bool firstCompleted = gate.finish(*first);
    if (gate.begin()) ++readRequests;
    check(firstCompleted && acceptedLayouts == 1 && readRequests == 1 &&
              !observed.active() && !observed.pending(),
          "10000 reentrant read and native UI layout notifications produce one read only");
    check(!gate.current(*first) && !gate.finish(*first),
          "completed popup ticket cannot be applied or completed twice");

    check(gate.request(10, false), "new idle layout schedules another popup read");
    const auto delayed = gate.begin();
    check(delayed && delayed->serial > first->serial && delayed->generation == 10,
          "a later popup read receives a strictly newer serial");
    if (!delayed) return;
    int delayedLayouts = 0;
    for (int i = 0; i < 10000; ++i) delayedLayouts += gate.request(10, false) ? 1 : 0;
    check(delayedLayouts == 0 && observed.active() && !observed.pending() &&
              gate.current(*delayed) && !gate.begin(),
          "delayed popup completion keeps all layout notifications inside the active read");
    int contentRequests = 0;
    for (uint64_t generation = 11; generation <= 1010; ++generation) {
        contentRequests += gate.request(generation, true) ? 1 : 0;
    }
    check(contentRequests == 1000 && observed.active() && observed.pending() &&
              gate.current(*delayed) && !gate.begin(),
          "content updates retain one pending read while the old callback is delayed");
    bool layoutsRejected = true;
    for (int i = 0; i < 10000; ++i) layoutsRejected = !gate.request(10, false) && layoutsRejected;
    check(layoutsRejected && gate.finish(*delayed) && !observed.active() && observed.pending(),
          "finishing an old read preserves the latest content update despite stale layouts");
    const auto latest = gate.begin();
    check(latest && latest->generation == 1010 && latest->serial > delayed->serial && !observed.pending(),
          "delayed content updates collapse to the latest pending generation");
    if (!latest) return;
    check(!gate.current(*delayed) && !gate.finish(*delayed) && gate.current(*latest),
          "late completion of the old read cannot clear the new active read");
    check(!gate.current({latest->serial + 1, latest->generation}) &&
              !gate.finish({latest->serial + 1, latest->generation}) && gate.current(*latest),
          "a foreign read serial cannot use or release the active generation");
    check(!gate.current({latest->serial, latest->generation + 1}) &&
              !gate.finish({latest->serial, latest->generation + 1}) && gate.current(*latest),
          "a foreign generation cannot use or release the active serial");
    check(gate.finish(*latest) && !observed.active() && !observed.pending(),
          "latest content completion leaves no replayable popup work");

    check(gate.request(2000, true) && gate.request(2001, true) && gate.request(42, true),
          "pending content accepts replacement before dispatch");
    const auto newestArrival = gate.begin();
    check(newestArrival && newestArrival->generation == 42 && gate.finish(*newestArrival),
          "latest arrival wins even when generation values are not numerically ordered");
    if (!newestArrival) return;
    gate.request(70, true);
    const auto cancelled = gate.begin();
    if (!cancelled) {
        check(false, "cancellation test acquires an active popup read");
        return;
    }
    gate.request(71, true);
    gate.cancel();
    check(!observed.active() && !observed.pending() && !gate.begin() &&
              !gate.current(*cancelled) && !gate.finish(*cancelled),
          "focus cancellation removes both active and queued popup work");
    gate.request(80, true);
    const auto replacement = gate.begin();
    check(replacement && replacement->serial > cancelled->serial && replacement->generation == 80,
          "focus replacement never reuses the cancelled callback serial");
    if (!replacement) return;
    check(!gate.current(*cancelled) && !gate.finish(*cancelled) && gate.current(*replacement),
          "previous focus generation cannot touch the replacement active read");
    gate.finish(*replacement);
    gate.request(80, true);
    const auto sameGeneration = gate.begin();
    check(sameGeneration && sameGeneration->serial > replacement->serial &&
              !gate.finish(*replacement) && gate.current(*sameGeneration),
          "same-generation late completion still requires the exact read serial");
    if (!sameGeneration) return;
    gate.cancel();
    gate.cancel();
    gate.request(90, true);
    gate.cancel();
    check(!observed.active() && !observed.pending() && !gate.begin() &&
              !gate.finish(*sameGeneration),
          "repeated cancellation also drops pending-only work without reviving callbacks");
}

void serialQueueWorkContract() {
    SerialEditQueue<Batch> queue;
    const SerialEditQueue<Batch> &observed = queue;
    check(observed.empty() && !observed.active() && !observed.pending(),
          "work-pending queries report an idle serial edit queue");
    auto first = std::make_shared<Batch>(Batch{1, {"first"}});
    auto second = std::make_shared<Batch>(Batch{2, {"second"}});
    queue.push(first);
    check(!observed.empty() && !observed.active() && observed.pending(),
          "queued-only edit work remains visible before dispatch");
    const auto active = queue.begin();
    check(active == first && !observed.empty() && observed.active() && !observed.pending(),
          "active-only edit work remains visible while its completion is delayed");
    queue.push(second);
    check(!observed.empty() && observed.active() && observed.pending() && !queue.begin(),
          "queued edits cannot start while another edit owns the host request");
    queue.complete(first);
    check(!observed.empty() && !observed.active() && observed.pending(),
          "finishing an edit leaves queued work ready for the next dispatch");
    check(queue.begin() == second && !observed.pending() && !observed.empty(),
          "next dispatch transfers queued work into the active-only state");
    queue.complete(first);
    check(observed.active() && !observed.empty() && !observed.pending(),
          "late edit completion cannot make outstanding work appear idle");
    queue.complete(second);
    check(observed.empty() && !observed.active() && !observed.pending(),
          "work-pending queries become idle only after the final completion");

    PopupReadGate popup;
    std::vector<int> expected;
    std::vector<int> applied;
    for (int i = 0; i < 64; ++i) {
        expected.push_back(i);
        queue.push(std::make_shared<Batch>(Batch{i, {"write"}}));
    }
    bool serial = true;
    for (int i = 0; i < 64; ++i) {
        const auto batch = queue.begin();
        if (!batch) {
            serial = false;
            break;
        }
        popup.request(i, true);
        const auto ticket = popup.begin();
        for (int layout = 0; layout < 100; ++layout) {
            serial = !popup.request(i, false) && !queue.begin() && serial;
        }
        serial = ticket && popup.finish(*ticket) && serial;
        applied.push_back(batch->context);
        queue.complete(batch);
    }
    check(serial && applied == expected && observed.empty() && !popup.active() && !popup.pending(),
          "popup layout reentry preserves all 64 serial writes in FIFO order");
}

void cancelledPopupReadContinuationContract() {
    PopupReadGate gate;
    gate.request(1, true);
    const auto cancelled = gate.begin();
    check(cancelled.has_value(), "cancelled-read continuation starts with an outstanding callback");
    if (!cancelled) return;
    gate.request(2, true);
    gate.cancel();
    gate.request(3, true);
    gate.request(4, true);
    const auto replacement = gate.begin();
    check(replacement && replacement->generation == 4 && replacement->serial > cancelled->serial &&
              !gate.pending(),
          "cancelling an active read drops its old pending content and starts the latest new content");
    if (!replacement) return;
    std::vector<uint64_t> dispatched{replacement->generation};
    gate.request(5, true);
    gate.request(6, true);
    check(!gate.finish(*cancelled) && gate.current(*replacement) && gate.pending() && !gate.begin(),
          "cancelled read completion cannot release its replacement or erase newer pending content");
    gate.finish(*replacement);
    const auto latest = gate.begin();
    check(latest && latest->generation == 6 && latest->serial > replacement->serial,
          "replacement completion continues with its latest pending content in order");
    if (!latest) return;
    dispatched.push_back(latest->generation);
    gate.request(7, true);
    gate.cancel();
    gate.request(8, true);
    const auto restarted = gate.begin();
    check(restarted && restarted->generation == 8 && restarted->serial > latest->serial,
          "a second cancellation discards intermediate content without blocking a new read");
    if (!restarted) return;
    dispatched.push_back(restarted->generation);
    gate.request(9, true);
    check(!gate.finish(*replacement) && !gate.finish(*latest) && gate.current(*restarted) && gate.pending(),
          "callbacks from both earlier reads leave a restarted read and its pending update intact");
    gate.finish(*restarted);
    const auto last = gate.begin();
    check(last && last->generation == 9 && last->serial > restarted->serial,
          "new content queued after repeated cancellation still becomes the next read");
    if (!last) return;
    dispatched.push_back(last->generation);
    check(gate.finish(*last) && dispatched == std::vector<uint64_t>{4, 6, 8, 9} &&
              !gate.active() && !gate.pending() && !gate.begin(),
          "cancelled and superseded content never replays between the four surviving reads");
}

void serialQueueEpochFailureContract() {
    SerialEditQueue<Batch> queue;
    const auto makeBatch = [](int context, uint64_t epoch, const char *operation) {
        auto batch = std::make_shared<Batch>(Batch{context, {operation}});
        batch->epoch = epoch;
        return batch;
    };
    const auto failed = makeBatch(1, 10, "failed old edit");
    const auto dependent = makeBatch(1, 10, "dependent old edit");
    const auto otherOld = makeBatch(2, 10, "other context old edit");
    const auto firstNew = makeBatch(1, 11, "same context new edit");
    const auto secondNew = makeBatch(2, 11, "other context new edit");
    const auto thirdNew = makeBatch(1, 11, "same context dependent new edit");
    const auto laterEpoch = makeBatch(1, 12, "later activation edit");
    queue.push(failed);
    queue.push(dependent);
    queue.push(otherOld);
    check(queue.begin() == failed, "epoch failure test acquires the old activation write first");
    queue.markAllForPersistence();
    queue.push(firstNew);
    queue.push(secondNew);
    queue.push(thirdNew);
    queue.push(laterEpoch);
    const auto failedScope = [&failed](const Batch &entry) {
        return entry.epoch == failed->epoch && entry.context == failed->context;
    };
    queue.complete(failed);
    queue.discard(failedScope);
    check(!queue.active() && queue.pending() && !queue.empty(),
          "request rejection releases its active write while retaining unrelated queued work");
    check(queue.begin() == otherOld && otherOld->persistAfter && !otherOld->cancelled,
          "rejection removes same-epoch same-context dependents but preserves another old context");
    queue.discard(failedScope);
    queue.complete(failed);
    queue.complete(failed);
    check(queue.active() && !queue.begin() && !otherOld->cancelled,
          "repeated old failure cleanup and late completion cannot release another context write");
    std::vector<std::string> applied = otherOld->operations;
    queue.complete(otherOld);
    check(queue.begin() == firstNew && !firstNew->persistAfter && !firstNew->cancelled,
          "same-context writes from the next activation retain their own persistence and cancellation state");
    queue.discard(failedScope);
    queue.complete(failed);
    check(queue.active() && queue.pending() && !queue.begin() && !firstNew->cancelled,
          "old activation rejection and late callback cannot touch the new activation active write");
    applied.insert(applied.end(), firstNew->operations.begin(), firstNew->operations.end());
    queue.complete(firstNew);
    bool serial = true;
    for (const auto &expected : {secondNew, thirdNew, laterEpoch}) {
        const auto batch = queue.begin();
        if (!batch) {
            serial = false;
            break;
        }
        serial = batch == expected && !batch->cancelled && !batch->persistAfter && serial;
        queue.discard(failedScope);
        queue.complete(failed);
        serial = queue.active() && !queue.begin() && serial;
        applied.insert(applied.end(), batch->operations.begin(), batch->operations.end());
        queue.complete(batch);
    }
    check(serial && applied == std::vector<std::string>{"other context old edit", "same context new edit",
              "other context new edit", "same context dependent new edit", "later activation edit"} && queue.empty(),
          "all surviving writes preserve FIFO across three activation epochs after a failed request");
    queue.discard(failedScope);
    queue.complete(failed);
    queue.complete(otherOld);
    queue.complete(firstNew);
    check(queue.empty() && !queue.active() && !queue.pending() && !queue.begin(),
          "late callbacks after the final cross-epoch write cannot replay discarded or completed edits");
}


void serialQueueRetryContract() {
    SerialEditQueue<Batch> queue;
    const auto first = std::make_shared<Batch>(Batch{1, {"first frozen edit"}});
    const auto second = std::make_shared<Batch>(Batch{2, {"second frozen edit"}});
    const auto third = std::make_shared<Batch>(Batch{3, {"third frozen edit"}});
    const auto fourth = std::make_shared<Batch>(Batch{4, {"fourth frozen edit"}});
    check(!queue.retry(first) && !queue.retry({}) && queue.empty(),
          "retry without an active request cannot create queued work");
    queue.push(first);
    queue.push(second);
    queue.push(third);
    check(queue.begin() == first && !queue.retry(second) && queue.active() && !queue.begin(),
          "another batch cannot retry or release the current active write");
    check(queue.retry(first) && !queue.active() && queue.pending() && !queue.empty(),
          "blocked write retry transfers its active batch back to pending work");
    check(!queue.retry(first) && queue.begin() == first,
          "a repeated retry before redispatch cannot enqueue a second copy");
    check(first->operations == std::vector<std::string>{"first frozen edit"} &&
              !first->cancelled && !first->persistAfter,
          "retry preserves frozen operations and batch state for the next request attempt");
    queue.complete(first);
    check(queue.begin() == second && !queue.retry(first) && queue.active() && !queue.begin(),
          "late retry from an earlier batch cannot touch the new active batch");
    queue.markAllForPersistence();
    check(queue.retry(second) && !queue.active() && queue.pending(),
          "retry also preserves an active batch marked for post-application persistence");
    queue.push(fourth);
    bool serial = true;
    for (int attempt = 0; attempt < 1000; ++attempt) {
        const auto batch = queue.begin();
        serial = batch == second && batch && batch->persistAfter && !batch->cancelled && serial;
        if (!batch) break;
        serial = queue.retry(batch) && !queue.active() && queue.pending() && serial;
    }
    check(serial && queue.begin() == second && second->persistAfter,
          "1000 blocked attempts keep the retried write ahead of every later queued write");
    std::vector<int> applied{first->context, second->context};
    queue.complete(second);
    check(queue.begin() == third && !queue.retry(second) && queue.active(),
          "completion after retries advances once and rejects the previous batch late retry");
    applied.push_back(third->context);
    queue.complete(third);
    check(queue.begin() == fourth && !fourth->persistAfter,
          "writes appended during retries retain FIFO and their own persistence state");
    applied.push_back(fourth->context);
    queue.complete(fourth);
    check(applied == std::vector<int>{1, 2, 3, 4} && queue.empty() && !queue.begin(),
          "retry never duplicates a write or lets later writes overtake it");
    check(!queue.retry(first) && !queue.retry(second) && !queue.retry(fourth) && queue.empty(),
          "late retries after the queue drains cannot revive completed writes");
}

}

int main() {
    const std::u16string emoji = {0xD83D, 0xDE00};
    const std::u16string extension = {0xD840, 0xDC00};
    check(firstUtf16Scalar(emoji) == 0x1F600 && lastUtf16Scalar(emoji) == 0x1F600,
          "surrogate pair is one scalar in both directions");
    check(firstUtf16Width(emoji) == 2 && lastUtf16Width(emoji) == 2, "surrogate cursor step uses two units");
    check(firstUtf16Scalar(extension) == 0x20000 && lastUtf16Scalar(extension) == 0x20000,
          "extension Han scalar survives surrounding read");
    check(firstUtf16Scalar(u"a") == 'a' && lastUtf16Scalar(u"a") == 'a', "BMP surrounding character");
    check(firstUtf16Scalar(u"") == 0 && lastUtf16Scalar(u"") == 0, "empty surrounding is explicit zero");
    check(firstUtf16Width(u"") == 0 && lastUtf16Width(u"") == 0, "empty surrounding cannot move caret");
    const std::u16string high = {0xD83D};
    const std::u16string low = {0xDE00};
    const std::u16string malformed = {0xD83D, 'a'};
    check(firstUtf16Scalar(high) == 0xFFFD && lastUtf16Scalar(high) == 0xFFFD, "isolated high surrogate replaced");
    check(firstUtf16Scalar(low) == 0xFFFD && lastUtf16Scalar(low) == 0xFFFD, "isolated low surrogate replaced");
    check(firstUtf16Scalar(malformed) == 0xFFFD && lastUtf16Scalar(malformed) == 'a', "malformed pair preserves next BMP");
    check(firstUtf16Width(malformed) == 1 && lastUtf16Width(malformed) == 1, "malformed surrogate consumes one unit");
    const std::u16string boundary = {0xDE00, 'x'};
    check(firstUtf16Scalar(boundary) == 0xFFFD && lastUtf16Scalar(boundary) == 'x', "split surrounding boundary is not scalar");
    const auto matches = [](std::u16string_view actual, std::u16string_view expected, std::size_t chunk) {
        std::size_t offset = 0;
        return rangeTextMatches<char16_t>(expected, [&](char16_t *buffer, std::size_t capacity) {
            const auto count = std::min({actual.size() - offset, capacity, chunk});
            std::copy_n(actual.data() + offset, count, buffer);
            offset += count;
            return RangeTextRead{count, offset == actual.size(), true};
        });
    };
    check(matches(u"ni'hao", u"ni'hao", 128), "unchanged preedit can avoid a redundant text write");
    check(!matches(u"ni'hao", u"nihao", 128), "changed preedit still requires a text write");
    check(!matches(u"ni'hao!", u"ni'hao", 128), "longer host text cannot be mistaken for a matching prefix");
    check(!matches(u"ni", u"nihao", 128), "shorter host text cannot be mistaken for an unchanged mark");
    check(matches(u"", u"", 128), "empty range matches empty text");
    check(matches(u"ni'hao", u"ni'hao", 1), "partial TSF reads are compared until the end of the range");
    check(matches(emoji, emoji, 1), "split surrogate reads preserve exact UTF-16 preedit matching");
    check(matches(std::u16string(400, u'n'), std::u16string(400, u'n'), 128), "preedit matching spans fixed-size read buffers");
    check(!rangeTextMatches<char16_t>(u"n", [](char16_t *, std::size_t) {
              return RangeTextRead{0, false, true};
          }), "non-progressing host reads fall back to an explicit text update");
    check(!rangeTextMatches<char16_t>(u"n", [](char16_t *, std::size_t) {
              return RangeTextRead{0, true, false};
          }), "failed optional host reads cannot suppress required text writes");
    check(!rangeTextMatches<char16_t>(u"n", [](char16_t *, std::size_t capacity) {
              return RangeTextRead{capacity + 1, false, true};
          }), "invalid host read lengths are rejected before accessing the buffer");
    check(canUpdatePopup(true, false, true, true), "focused current context can update popup");
    check(!canUpdatePopup(false, false, true, true), "async stale batch cannot show popup after thread focus loss");
    check(!canUpdatePopup(true, true, true, true), "cancelled edit batch cannot update popup");
    check(!canUpdatePopup(true, false, false, true), "previous focus generation cannot update popup");
    check(!canUpdatePopup(true, false, true, false), "different text context cannot update popup");
    check(popupAnchorIsRecent(true, 1200, 900, 500), "valid popup anchor survives transient no-layout notification");
    check(!popupAnchorIsRecent(false, 1200, 900, 500), "missing popup anchor cannot be retained");
    check(!popupAnchorIsRecent(true, 1401, 900, 500), "stale popup anchor expires after layout grace");
    check(!popupAnchorIsRecent(true, 899, 900, 500), "clock reversal cannot retain an invalid future anchor");
    check(!popupNeedsPaint(true, false, false, false, false, false, false, false, false),
          "unchanged layout notification does not invalidate candidate window");
    check(popupNeedsPaint(false, false, false, false, false, false, false, false, false),
          "hidden candidate is repainted when shown");
    check(popupNeedsPaint(true, false, true, false, false, false, false, false, false),
          "accent change repaints candidate palette");
    check(popupNeedsPaint(true, false, false, true, false, false, false, false, false),
          "theme change repaints candidate palette");
    check(popupNeedsPaint(true, false, false, false, false, false, true, false, false),
          "DPI or content layout change repaints candidate");
    check(popupNeedsPaint(true, false, false, false, false, false, false, false, true),
          "DPI pixel extent or recreated surface forces candidate repaint");
    check(hardwareKeyCode(0x001C0001u) == 0x1C, "main Enter scan");
    check(hardwareKeyCode(0x011C0001u) == 0xE01C, "keypad Enter preserves extended scan");
    check(sameHardwareKey(0x41, 0x001E0001u, 0x41, 0x401E0002u), "Test and Key match despite repeat metadata");
    check(!sameHardwareKey(0x0D, 0x001C0001u, 0x0D, 0x011C0001u), "extended Enter cannot match main Enter");
    check(!sameHardwareKey(0x10, 0x002A0001u, 0x10, 0x00360001u), "left and right Shift scans remain distinct");
    check(!sameHardwareKey(0x41, 0x001E0001u, 0x42, 0x001E0001u), "different virtual key cannot consume pending key");
    auto position = placePopup({-1900, 900, -1900, 920}, {-1920, 0, 0, 1040}, 600, 300, 2);
    check(position.x == -1900 && position.y == 598 && position.width == 600,
          "negative monitor coordinates and above-caret placement");
    position = placePopup({1850, 1000, 1850, 1020}, {0, 0, 1920, 1040}, 8000, 9000, 3);
    check(position.x == 0 && position.y == 0 && position.width == 1920 && position.height == 1040,
          "oversized popup is bounded in both dimensions");
    position = placePopup({1900, 100, 1901, 120}, {0, 0, 1920, 1040}, 600, 300, 2);
    check(position.x == 1320 && position.y == 122, "right-edge popup remains in work area");
    position = placePopup({3000, -3000, 3000, -2990}, {0, 0, 1920, 1040}, 600, 300, 2);
    check(position.x == 1320 && position.y == 0, "offscreen anchor is clamped to selected work area");
    for (const int dpi : {96, 144, 192}) {
        position = placePopup({1800, 1000, 1801, 1020}, {0, 0, 1920, 1040}, 900 * dpi / 96, 700 * dpi / 96, 2);
        check(position.x >= 0 && position.y >= 0 && position.x + position.width <= 1920 &&
              position.y + position.height <= 1040, "100/150/200 percent placement is bounded");
    }
    check(popupScroll(0, 100, 1000, 200) == 100 && popupScroll(790, 100, 1000, 200) == 800,
          "scroll remains within content bottom");
    check(popupScroll(5, -100, 1000, 200) == 0 && popupScroll(100, 0, 100, 200) == 0,
          "scroll resets at top and when content fits");
    check(popupSmoothStep(0.0f) == 0.0f && popupSmoothStep(1.0f) == 1.0f,
          "popup animation easing endpoints");
    check(popupInterpolate(10, 110, 0.5f) == 60 && popupInterpolate(10, 110, -1.0f) == 10 &&
              popupInterpolate(10, 110, 2.0f) == 110,
          "popup animation interpolation is bounded");
    PopupMotion motion;
    auto motionFrame = motion.frame(0);
    check(!motionFrame.visible && !motionFrame.interactive && !motion.active(), "popup starts hidden without a timer");
    motion.show(100, true, -5);
    motionFrame = motion.frame(100);
    check(motionFrame.visible && motionFrame.interactive && motionFrame.opacity == 0 && motionFrame.offsetY == -5,
          "entrance starts transparent at its caret-side offset");
    motionFrame = motion.frame(170);
    check(motionFrame.opacity == 0.5f && motionFrame.offsetY == -2.5f, "entrance reaches smooth midpoint after 70ms");
    motion.show(170, true, -5);
    check(motion.frame(170).opacity == motionFrame.opacity && motion.frame(170).offsetY == motionFrame.offsetY,
          "candidate refresh preserves entrance progress without an alpha jump");
    motion.advance(240);
    check(motion.phase() == PopupMotionPhase::Visible && !motion.active() && motion.frame(240).opacity == 1,
          "entrance reaches its final state at 140ms");
    motion.hide(300, true);
    check(!motion.interactive() && motion.frame(300).visible && motion.frame(300).opacity == 1,
          "fadeout immediately disables stale candidate interaction");
    motionFrame = motion.frame(370);
    motion.hide(370, true);
    check(motion.frame(370).opacity == 0.5f && motion.frame(370).opacity == motionFrame.opacity,
          "repeated hide does not restart the 140ms fadeout");
    motion.show(370, true, -5);
    check(motion.interactive() && motion.frame(370).opacity == motionFrame.opacity &&
              motion.frame(370).offsetY == motionFrame.offsetY,
          "new composition reverses fadeout from the current visible frame");
    motion.advance(510);
    check(motion.phase() == PopupMotionPhase::Visible, "interrupted fadeout restores a visible popup");
    motion.commit(600, true, -5);
    motionFrame = motion.frame(660);
    check(!motionFrame.interactive && motionFrame.opacity == 0.5f && motionFrame.offsetY == -2.5f,
          "successful commit lifts toward the caret while fading over 120ms");
    motion.hide(660, true);
    check(motion.phase() == PopupMotionPhase::Committing && motion.frame(660).offsetY == motionFrame.offsetY,
          "candidate clear preserves the successful commit animation");
    motion.rebase(-20);
    const auto movedFrame = motion.frame(660);
    motion.show(660, true, -5);
    check(motion.frame(660).opacity == motionFrame.opacity && motion.frame(660).offsetY == movedFrame.offsetY,
          "commit interruption preserves screen position when the anchor changes");
    motion.hide(661, false);
    check(motion.phase() == PopupMotionPhase::Hidden && !motion.frame(661).visible && !motion.active(),
          "focus loss cancels every animation immediately");
    motion.show(700, false, -5);
    check(motion.phase() == PopupMotionPhase::Visible && motion.frame(700).opacity == 1 && !motion.active(),
          "reduced motion shows the final frame without a timer");
    motion.commit(710, false, -5);
    check(!motion.frame(710).visible && !motion.active(), "reduced motion commit hides immediately");
    motion.show(800, true, 5);
    motion.finish();
    check(motion.phase() == PopupMotionPhase::Visible && motion.frame(800).opacity == 1,
          "entrance timer failure settles to the visible endpoint");
    motion.hide(900, true);
    motion.finish();
    check(!motion.frame(900).visible && !motion.active(), "fadeout timer failure settles to the hidden endpoint");
    motion.show(1000, false, -5);
    motion.commit(1010, true, 5);
    motion.advance(1129);
    check(motion.active() && motion.frame(1129).visible, "commit remains active before its 120ms endpoint");
    motion.advance(1130);
    check(!motion.active() && !motion.frame(1130).visible, "commit hides exactly at its 120ms endpoint");
    motion.show(1200, true, -5);
    float previousAlpha = -1;
    bool monotonic = true;
    for (std::uint64_t time = 1200; time <= 1340; time += 5) {
        const auto frame = motion.frame(time);
        monotonic = monotonic && frame.opacity >= previousAlpha && frame.opacity >= 0 && frame.opacity <= 1;
        previousAlpha = frame.opacity;
        motion.show(time, true, -5);
    }
    check(monotonic && motion.phase() == PopupMotionPhase::Visible,
          "rapid candidate refreshes complete entrance monotonically");
    motion.hide(1400, true);
    motion.advance(1540);
    check(!motion.frame(1540).visible && !motion.interactive(), "ordinary dismissal completes after 140ms");
    focusReadContract();
    candidateStyleContract();
    candidateInkBatchContract();
    popupReadGateContract();
    serialQueueWorkContract();
    cancelledPopupReadContinuationContract();
    serialQueueEpochFailureContract();
    serialQueueRetryContract();
    SerialEditQueue<Batch> queue;
    auto first = std::make_shared<Batch>(Batch{1, {"n", "ni"}});
    auto next = std::make_shared<Batch>(Batch{2, {"h", "hao"}});
    queue.push(first);
    auto locked = queue.begin();
    queue.push(next);
    check(locked == first && locked->context == 1 && locked->operations.back() == "ni",
          "delayed old context keeps frozen operations");
    check(!queue.begin(), "second context cannot overtake outstanding lock");
    queue.complete(first);
    check(queue.begin() == next && next->context == 2, "next context begins only after first completes");
    queue.complete(first);
    check(queue.active(), "stale completion cannot release newer batch");
    queue.complete(next);
    check(!queue.active() && !queue.begin(), "completed batches cannot replay");
    auto rejected = std::make_shared<Batch>(Batch{1, {"commit"}});
    auto dependent = std::make_shared<Batch>(Batch{1, {"move"}});
    auto other = std::make_shared<Batch>(Batch{2, {"safe"}});
    queue.push(rejected);
    queue.push(dependent);
    queue.push(other);
    check(queue.begin() == rejected, "failure test acquires rejected batch");
    queue.discard([](const Batch &batch) { return batch.context == 1; });
    check(rejected->cancelled && queue.active(), "context cancellation invalidates delayed callback");
    queue.complete(rejected);
    check(queue.begin() == other, "failure discards same-context dependent edits only");
    queue.complete(other);
    check(!queue.begin(), "discarded commit and caret move cannot replay");
    auto persisting = std::make_shared<Batch>(Batch{1, {"commit"}});
    auto queuedPersisting = std::make_shared<Batch>(Batch{2, {"commit"}});
    queue.push(persisting);
    check(queue.begin() == persisting, "persistence test acquires the outstanding edit");
    queue.push(queuedPersisting);
    queue.markAllForPersistence();
    check(persisting->persistAfter && queuedPersisting->persistAfter,
          "deactivation marks active and queued edits to persist after application");
    queue.complete(persisting);
    check(queue.begin() == queuedPersisting && queuedPersisting->persistAfter,
          "persistence marker survives an asynchronous queued handoff");
    queue.complete(queuedPersisting);
    auto future = std::make_shared<Batch>(Batch{3, {"new"}});
    queue.push(future);
    check(queue.begin() == future && !future->persistAfter,
          "old deactivation cannot mark a future edit batch");
    queue.complete(future);
    std::printf("TSF contract %s (%d assertions)\n", failures ? "FAILED" : "OK", assertions);
    return failures ? 1 : 0;
}
