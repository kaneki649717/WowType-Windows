#include "candidate_window.h"

#include <dwmapi.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>

#include "globals.h"
#include "../common/look.h"
#include "dpi_scope.h"
#include "tsf_contract.h"

using Microsoft::WRL::ComPtr;

namespace wowtype::tsf {

namespace {

constexpr wchar_t kClassName[] = L"WowTypeCandidateWindow";
constexpr float kPad = 5.0f;
constexpr float kItemPadY = 1.0f;
constexpr float kArrowWidth = 18.0f;

struct Palette {
    D2D1_COLOR_F background, border, text, muted, highlight, highlightText;
};

Palette palette(bool dark, const std::string &accentName) {
    const auto &accent = look::accent(accentName);
    const uint32_t highlight = dark ? accent.light : accent.strong;
    if (dark) {
        return {D2D1::ColorF(0x2B2B2B), D2D1::ColorF(0x454545), D2D1::ColorF(0xF2F2F2),
                D2D1::ColorF(0x9A9A9A), D2D1::ColorF(highlight), D2D1::ColorF(0x1F1F1F)};
    }
    return {D2D1::ColorF(0xFFFFFF), D2D1::ColorF(0xD0D0D0), D2D1::ColorF(0x1F1F1F),
            D2D1::ColorF(0x8A8A8A), D2D1::ColorF(highlight), D2D1::ColorF(0xFFFFFF)};
}

/// 系统的「应用模式」是深色时候选框也用深色。
bool systemDark() {
    DWORD value = 1;
    DWORD size = sizeof value;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &value, &size) != ERROR_SUCCESS) {
        return false;
    }
    return value == 0;
}

bool animationsEnabled() {
    BOOL enabled = FALSE;
    return SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0) && enabled;
}

bool contains(const D2D1_RECT_F &r, float x, float y) { return x >= r.left && x < r.right && y >= r.top && y < r.bottom; }

} // namespace

CandidateWindow::~CandidateWindow() {
    if (hwnd_) {
        SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
        DestroyWindow(hwnd_);
    }
}

bool CandidateWindow::ensureWindow() {
    ThreadDpiScope dpiScope;
    if (hwnd_) {
        return true;
    }
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof wc;
    // CS_IME：输入法的界面窗口；CS_DROPSHADOW：系统画的阴影
    wc.style = CS_IME | CS_DROPSHADOW | CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = windowProc;
    wc.hInstance = g_module;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClassName;
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        log(L"注册候选框窗口类失败 " + std::to_wstring(GetLastError()));
        return false;
    }
    hwnd_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_LAYERED, kClassName, L"",
                            WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, g_module, nullptr);
    if (!hwnd_) {
        log(L"建候选框失败 " + std::to_wstring(GetLastError()));
        return false;
    }
    SetWindowLongPtrW(hwnd_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    SetLayeredWindowAttributes(hwnd_, 0, 255, LWA_ALPHA);
    // Windows 11 上要圆角（Windows 10 不认这个属性，失败也没关系）
    const DWORD round = 1; // DWMWCP_DONOTROUND
    DwmSetWindowAttribute(hwnd_, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &round, sizeof round);
    return true;
}

bool CandidateWindow::ensureResources() {
    if (!d2d_ && FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d_.GetAddressOf()))) {
        return false;
    }
    if (!dwrite_ && FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                               reinterpret_cast<IUnknown **>(dwrite_.GetAddressOf())))) {
        return false;
    }
    if (!formatsValid_ || formatStyle_.layoutFontSize != style_.layoutFontSize ||
        formatStyle_.textSize() != style_.textSize() || formatStyle_.numberSize() != style_.numberSize()) {
        formatsValid_ = false;
        layoutValid_ = false;
        textFormat_.Reset();
        smallFormat_.Reset();
        numberFormat_.Reset();
        measureFormat_.Reset();
        measureSmallFormat_.Reset();
        const auto create = [&](float size, ComPtr<IDWriteTextFormat> &format) {
            const HRESULT hr = dwrite_->CreateTextFormat(L"Microsoft YaHei UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"zh-cn", format.GetAddressOf());
            if (FAILED(hr)) return false;
            return SUCCEEDED(format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP));
        };
        const float base = static_cast<float>(style_.layoutFontSize);
        if (!create(base, measureFormat_) || !create(base * 0.72f, measureSmallFormat_)) return false;
        if (style_.textSize() == base) textFormat_ = measureFormat_;
        else if (!create(style_.textSize(), textFormat_)) return false;
        if (style_.textSize() == base) smallFormat_ = measureSmallFormat_;
        else if (!create(style_.textSize() * 0.72f, smallFormat_)) return false;
        if (style_.numberSize() == base * 0.72f) numberFormat_ = measureSmallFormat_;
        else if (!create(style_.numberSize(), numberFormat_)) return false;
        formatStyle_ = style_;
        formatsValid_ = true;
    }
    return true;
}

CandidateWindow::TextRun CandidateWindow::makeText(const std::wstring &text, IDWriteTextFormat *format,
                                                   IDWriteTextFormat *measureFormat) const {
    TextRun run;
    if (text.empty() || FAILED(dwrite_->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()), format,
                                                        10000.0f, 1000.0f, run.layout.GetAddressOf()))) return run;
    DWRITE_TEXT_METRICS metrics{};
    if (FAILED(run.layout->GetMetrics(&metrics))) return run;
    const float naturalWidth = std::max(1.0f, std::ceil(metrics.widthIncludingTrailingWhitespace) + 0.01f);
    const float naturalHeight = std::max(1.0f, std::ceil(metrics.height) + 0.01f);
    if (FAILED(run.layout->SetMaxWidth(naturalWidth)) || FAILED(run.layout->SetMaxHeight(naturalHeight))) return run;
    DWRITE_OVERHANG_METRICS overhang{};
    if (SUCCEEDED(run.layout->GetOverhangMetrics(&overhang))) {
        run.ink = D2D1::RectF(-overhang.left, -overhang.top,
                              naturalWidth + overhang.right, naturalHeight + overhang.bottom);
    } else {
        run.ink = D2D1::RectF(metrics.left, metrics.top,
                              metrics.left + metrics.widthIncludingTrailingWhitespace, metrics.top + metrics.height);
    }
    if (measureFormat && measureFormat != format) {
        ComPtr<IDWriteTextLayout> measured;
        if (FAILED(dwrite_->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()), measureFormat,
                                             10000.0f, 1000.0f, measured.GetAddressOf())) ||
            FAILED(measured->GetMetrics(&metrics))) return run;
    }
    run.width = metrics.widthIncludingTrailingWhitespace;
    run.height = metrics.height;
    return run;
}

void CandidateWindow::fitText(TextRun &run, float x, float y, float width, float height, bool centered,
                              float scaleLimit) const {
    run.box = D2D1::RectF(x, y, x + width, y + height);
    run.centered = centered;
    const auto placement = fitCandidateInk(run.ink.left, run.ink.top, run.ink.right - run.ink.left,
                                           run.ink.bottom - run.ink.top, x, y, width, height,
                                           scaleLimit, centered);
    run.origin = D2D1::Point2F(placement.x, placement.y);
    run.scale = placement.scale;
    run.drawable = run.layout && placement.drawable;
}

void CandidateWindow::revealCursor() {
    const auto current = std::find_if(items_.begin(), items_.end(), [this](const Item &item) {
        return item.index == page_.cursor;
    });
    if (current != items_.end()) {
        if (current->rect.top < scrollOffset_) scrollOffset_ = current->rect.top;
        if (current->rect.bottom > scrollOffset_ + height_) scrollOffset_ = current->rect.bottom - height_;
        scrollOffset_ = popupScroll(scrollOffset_, 0, contentHeight_, height_);
    }
}

void CandidateWindow::discardTarget() {
    brush_.Reset();
    target_.Reset();
}

void CandidateWindow::layout(float maxWidth, float maxHeight, bool revealCursor) {
    const float contentWidth = std::max(1.0f, maxWidth - 2 * kPad);
    items_.clear();
    lines_.clear();
    const float padX = style_.itemPadding();
    const float gap = style_.itemGap();
    const float probe = makeText(L"中Ag", measureFormat_.Get()).height;
    lineHeight_ = std::max(probe, static_cast<float>(style_.layoutFontSize) * 1.18f);
    const float rowHeight = lineHeight_ + 2 * kItemPadY;
    float y = kPad;
    float width = 0;

    const auto addLine = [&](const std::wstring &text, bool muted) {
        if (text.empty()) {
            return;
        }
        auto run = makeText(text, textFormat_.Get(), measureFormat_.Get());
        width = std::max(width, run.width);
        lines_.push_back({std::move(run), muted, y});
        y += lineHeight_;
    };
    if (page_.translate) {
        addLine(widen(page_.translate->title), true);
        addLine(widen(page_.translate->source), false);
    }
    if (page_.aux) {
        addLine(widen(*page_.aux), true);
    }
    if (!lines_.empty() && !page_.texts.empty()) {
        y += 4;
    }

    // 候选：先量好每一个
    const int count = static_cast<int>(page_.texts.size());
    for (int i = 0; i < count; ++i) {
        Item item;
        item.index = i;
        if (page_.labels) {
            // 网格里数字选光标所在行的第几个：序号按列编
            const int number = page_.expanded ? (i % CandidatePage::columns) + 1 : i + 1;
            const auto digit = std::to_wstring(number % 10);
            item.label = makeText(digit + (style_.numberDot ? L"." : L""), numberFormat_.Get());
            const auto reserved = makeText(digit + L".", measureSmallFormat_.Get());
            item.label.width = reserved.width;
            item.label.height = reserved.height;
        }
        item.text = makeText(widen(page_.texts[static_cast<std::size_t>(i)]), textFormat_.Get(), measureFormat_.Get());
        if (static_cast<std::size_t>(i) < page_.comments.size()) {
            item.comment = makeText(widen(page_.comments[static_cast<std::size_t>(i)]), smallFormat_.Get(), measureSmallFormat_.Get());
        }
        item.labelWidth = item.label.layout ? item.label.width + 3 : 0;
        item.textWidth = item.text.width;
        item.commentWidth = item.comment.layout ? item.comment.width + 4 : 0;
        items_.push_back(std::move(item));
    }
    std::vector<float> widths;
    for (const auto &item : items_) {
        widths.push_back(std::min(contentWidth, item.labelWidth + item.textWidth + item.commentWidth + 2 * padX));
    }

    hasArrows_ = page_.hasPrev || page_.hasNext;
    if (page_.expanded) {
        // 网格：每列一样宽
        float column = 0;
        for (const float w : widths) {
            column = std::max(column, w);
        }
        constexpr int columns = CandidatePage::columns;
        const float gridGap = std::min(std::max(0.0f, static_cast<float>(style_.spacing) - 4.0f),
                                        contentWidth / (2 * columns));
        column = std::min(column, (contentWidth - gridGap * (columns - 1)) / columns);
        for (int i = 0; i < count; ++i) {
            const int row = i / columns;
            const int col = i % columns;
            const float x = kPad + col * (column + gridGap);
            items_[static_cast<std::size_t>(i)].rect = D2D1::RectF(x, y + row * (rowHeight + gap), x + column, y + row * (rowHeight + gap) + rowHeight);
        }
        const int rows = (count + columns - 1) / columns;
        width = std::max(width, std::max(0.0f, std::min(count, columns) * (column + gridGap) - gridGap));
        y += rows * rowHeight + std::max(0, rows - 1) * gap;
    } else if (page_.vertical) {
        float column = 0;
        for (const float w : widths) {
            column = std::max(column, w);
        }
        for (int i = 0; i < count; ++i) {
            items_[static_cast<std::size_t>(i)].rect = D2D1::RectF(kPad, y, kPad + column, y + rowHeight);
            y += rowHeight + (i + 1 < count ? gap : 0.0f);
        }
        width = std::max(width, column);
    } else if (count > 0) {
        float x = kPad;
        for (int i = 0; i < count; ++i) {
            const float itemWidth = widths[static_cast<std::size_t>(i)];
            if (x > kPad && x + itemWidth > kPad + contentWidth) {
                width = std::max(width, x - kPad - gap);
                x = kPad;
                y += rowHeight;
            }
            items_[static_cast<std::size_t>(i)].rect = D2D1::RectF(x, y, x + itemWidth, y + rowHeight);
            x += itemWidth + gap;
        }
        float rowWidth = x - kPad - gap;
        if (hasArrows_) {
            if (rowWidth + 6 + 2 * kArrowWidth > contentWidth) {
                width = std::max(width, rowWidth);
                rowWidth = 0;
                y += rowHeight;
            }
            prevArrow_ = D2D1::RectF(kPad + rowWidth + 6, y, kPad + rowWidth + 6 + kArrowWidth, y + rowHeight);
            nextArrow_ = D2D1::RectF(prevArrow_.right, y, prevArrow_.right + kArrowWidth, y + rowHeight);
            rowWidth += 6 + 2 * kArrowWidth;
        }
        width = std::max(width, rowWidth);
        y += rowHeight;
    }
    if (hasArrows_ && (page_.expanded || page_.vertical)) {
        // 竖排、网格：箭头放在最下面靠右
        const float right = kPad + width;
        prevArrow_ = D2D1::RectF(right - 2 * kArrowWidth, y, right - kArrowWidth, y + rowHeight);
        nextArrow_ = D2D1::RectF(right - kArrowWidth, y, right, y + rowHeight);
        y += rowHeight;
    }
    if (page_.translate && !page_.translate->status.empty()) {
        y += 2;
        addLine(widen(page_.translate->status), true);
    }
    width_ = std::min(maxWidth, std::max(width + 2 * kPad, 40.0f));
    contentHeight_ = y + kPad;
    height_ = std::min(contentHeight_, maxHeight);
    scrollOffset_ = popupScroll(scrollOffset_, 0, contentHeight_, height_);
    for (auto &line : lines_) {
        fitText(line.run, kPad, line.y, std::max(1.0f, width_ - 2 * kPad), lineHeight_);
    }
    std::vector<TextRun *> runs;
    std::vector<CandidateInkSlot> slots;
    runs.reserve(items_.size() * 3);
    slots.reserve(items_.size() * 3);
    const auto queueText = [&](TextRun &run, float x, float y, float width, float height, bool centered = false) {
        run.box = D2D1::RectF(x, y, x + width, y + height);
        run.centered = centered;
        runs.push_back(&run);
        slots.push_back({run.ink.left, run.ink.top, run.ink.right - run.ink.left,
                         run.ink.bottom - run.ink.top, x, y, width, height, centered});
    };
    for (auto &item : items_) {
        const float h = item.rect.bottom - item.rect.top;
        float x = item.rect.left + padX;
        const float labelWidth = std::min(item.labelWidth, std::max(0.0f, item.rect.right - padX - x));
        queueText(item.label, x, item.rect.top + kItemPadY, std::max(0.0f, labelWidth - 3), h - 2 * kItemPadY, true);
        x += labelWidth;
        const float available = std::max(0.0f, item.rect.right - padX - x);
        const float commentWidth = std::min(available * 0.35f, item.commentWidth);
        const float textWidth = std::min(item.textWidth, std::max(0.0f, available - commentWidth));
        queueText(item.text, x, item.rect.top + kItemPadY, textWidth, h - 2 * kItemPadY);
        x += textWidth;
        queueText(item.comment, x + 4, item.rect.top + kItemPadY, commentWidth - 4, h - 2 * kItemPadY);
    }
    const auto placements = placeCandidateInkSlots(slots);
    for (std::size_t i = 0; i < runs.size(); ++i) {
        auto &run = *runs[i];
        const auto &placement = placements[i];
        run.origin = D2D1::Point2F(placement.x, placement.y);
        run.scale = placement.scale;
        run.drawable = run.layout && placement.drawable;
    }
    if (hasArrows_) {
        prevArrowText_ = makeText(L"‹", measureFormat_.Get());
        nextArrowText_ = makeText(L"›", measureFormat_.Get());
        const float h = prevArrow_.bottom - prevArrow_.top;
        fitText(prevArrowText_, prevArrow_.left + 4, prevArrow_.top, kArrowWidth - 4, h);
        fitText(nextArrowText_, nextArrow_.left + 4, nextArrow_.top, kArrowWidth - 4, h);
    }
    if (revealCursor) this->revealCursor();
    maxLayoutWidth_ = maxWidth;
    maxLayoutHeight_ = maxHeight;
    layoutValid_ = true;
}

void CandidateWindow::show(const CandidatePage &page, const RECT &anchor, const CandidateStyle &style,
                           const std::string &accentName, const std::string &themeName) {
    ThreadDpiScope dpiScope;
    if (!ensureWindow()) return;
    const auto now = GetTickCount64();
    motion_.advance(now);
    const bool wasVisible = visible();
    const RECT previousTarget = animationTarget_;
    const bool pageChanged = !(page_ == page);
    const bool accentChanged = accentName_ != accentName;
    const bool themeChanged = themeName_ != themeName;
    const CandidateStyle nextStyle = style.normalized();
    const bool styleChanged = style_ != nextStyle;
    const bool fontSizeChanged = style_.layoutFontSize != nextStyle.layoutFontSize;
    const bool textChanged = style_.textSize() != nextStyle.textSize() || style_.numberSize() != nextStyle.numberSize() ||
                             style_.numberDot != nextStyle.numberDot;
    const bool spacingChanged = style_.spacing != nextStyle.spacing;
    const bool previousDark = dark_;
    const UINT previousDpi = dpi_;
    anchor_ = anchor;
    accentName_ = accentName;
    themeName_ = themeName;
    const HMONITOR selectedMonitor = MonitorFromRect(&anchor, MONITOR_DEFAULTTONEAREST);
    MONITORINFO monitor{};
    monitor.cbSize = sizeof monitor;
    if (!GetMonitorInfoW(selectedMonitor, &monitor)) { hide(); return; }
    const RECT work = monitor.rcWork;
    if (work.right <= work.left || work.bottom <= work.top) { hide(); return; }
    positioning_ = true;
    if (monitor_ != selectedMonitor) {
        const HWND probe = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kClassName, L"", WS_POPUP,
                                           std::clamp(anchor.left, work.left, work.right - 1),
                                           std::clamp(anchor.bottom, work.top, work.bottom - 1),
                                           1, 1, nullptr, nullptr, g_module, nullptr);
        if (!probe) {
            positioning_ = false;
            hide();
            return;
        }
        const UINT selectedDpi = GetDpiForWindow(probe);
        DestroyWindow(probe);
        if (!selectedDpi) {
            positioning_ = false;
            hide();
            return;
        }
        monitor_ = selectedMonitor;
        dpi_ = selectedDpi;
    }
    workArea_ = work;
    const float scale = dpi_ / 96.0f;
    const bool reveal = !wasVisible || page.cursor != page_.cursor || page.texts != page_.texts;
    CandidatePage oldLayoutPage = page_;
    oldLayoutPage.cursor = page.cursor;
    const bool contentChanged = !(oldLayoutPage == page);
    page_ = page;
    style_ = nextStyle;
    dark_ = look::dark(themeName_, systemDark());
    if (!ensureResources()) { positioning_ = false; hide(); return; }
    const float maxWidth = (work.right - work.left) / scale;
    const float maxHeight = (work.bottom - work.top) / scale;
    const bool layoutChanged = !layoutValid_ || contentChanged || fontSizeChanged || textChanged || spacingChanged ||
                               maxWidth != maxLayoutWidth_ || maxHeight != maxLayoutHeight_;
    const float previousWidth = width_;
    const float previousHeight = height_;
    if (layoutChanged) {
        layout(maxWidth, maxHeight, reveal);
    } else if (reveal) {
        revealCursor();
    }
    const bool sizeChanged = !positioned_ || previousWidth != width_ || previousHeight != height_;
    const auto position = placePopup({anchor.left, anchor.top, anchor.right, anchor.bottom},
                                    {work.left, work.top, work.right, work.bottom},
                                    static_cast<int>(std::ceil(width_ * scale)),
                                    static_cast<int>(std::ceil(height_ * scale)),
                                    std::max(1, static_cast<int>(std::ceil(2 * scale))));
    animationTarget_ = RECT{position.x, position.y, position.x + position.width, position.y + position.height};
    const int direction = position.y >= anchor.bottom ? -1 : 1;
    const int desiredOffset = direction * std::max(1, static_cast<int>(std::ceil(5 * scale)));
    caretMotionOffset_ = static_cast<float>(std::clamp<LONG>(position.y + desiredOffset, work.top,
                                                      work.bottom - position.height) - position.y);
    if (motion_.exiting()) motion_.rebase(static_cast<float>(previousTarget.top - animationTarget_.top));
    motion_.show(now, animationsEnabled(), caretMotionOffset_);
    if (target_) {
        const auto size = target_->GetPixelSize();
        if ((size.width != static_cast<UINT32>(position.width) || size.height != static_cast<UINT32>(position.height)) &&
            FAILED(target_->Resize(D2D1::SizeU(static_cast<UINT32>(position.width), static_cast<UINT32>(position.height))))) {
            discardTarget();
        } else {
            target_->SetDpi(static_cast<float>(dpi_), static_cast<float>(dpi_));
        }
    }
    if (!updateRegion(position.width, position.height)) {
        positioning_ = false;
        hide();
        return;
    }
    updateAnimation(!wasVisible);
    positioning_ = false;
    const bool surfaceChanged = previousDpi != dpi_ || !target_ ||
                                previousTarget.right - previousTarget.left != position.width ||
                                previousTarget.bottom - previousTarget.top != position.height;
    if (popupNeedsPaint(wasVisible, pageChanged, accentChanged, themeChanged, previousDark != dark_,
                        fontSizeChanged || styleChanged, layoutChanged, sizeChanged, surfaceChanged)) {
        InvalidateRect(hwnd_, nullptr, FALSE);
        if (!wasVisible || surfaceChanged) UpdateWindow(hwnd_);
    }
}

void CandidateWindow::hide(bool animate) {
    if (!hwnd_) return;
    motion_.hide(GetTickCount64(), animate && animationsEnabled());
    updateAnimation();
}

void CandidateWindow::animateCommit() {
    if (!hwnd_) return;
    motion_.commit(GetTickCount64(), animationsEnabled(), caretMotionOffset_);
    updateAnimation();
}

void CandidateWindow::updateAnimation(bool showWindow) {
    const auto now = GetTickCount64();
    motion_.advance(now);
    if (motion_.active() && !animationTimer_) {
        animationTimer_ = SetTimer(hwnd_, kAnimationTimer, 16, nullptr) != 0;
        if (!animationTimer_) motion_.finish();
    }
    if (!motion_.active() && animationTimer_) {
        KillTimer(hwnd_, kAnimationTimer);
        animationTimer_ = false;
    }
    const auto frame = motion_.frame(now);
    if (!frame.visible) {
        ShowWindow(hwnd_, SW_HIDE);
        return;
    }
    const BYTE alpha = static_cast<BYTE>(std::lround(std::clamp(frame.opacity, 0.0f, 1.0f) * 255));
    if (alpha != opacity_) {
        SetLayeredWindowAttributes(hwnd_, 0, alpha, LWA_ALPHA);
        opacity_ = alpha;
    }
    RECT rect = animationTarget_;
    const int height = rect.bottom - rect.top;
    rect.top = std::clamp(rect.top + static_cast<int>(std::lround(frame.offsetY)), workArea_.top,
                          workArea_.bottom - height);
    rect.bottom = rect.top + height;
    if (showWindow || !positioned_ || !EqualRect(&rect, &positionedRect_)) {
        const bool sameSize = positioned_ && rect.right - rect.left == positionedRect_.right - positionedRect_.left &&
                              height == positionedRect_.bottom - positionedRect_.top;
        const bool establishZOrder = showWindow || !positioned_;
        if (!SetWindowPos(hwnd_, HWND_TOPMOST, rect.left, rect.top, rect.right - rect.left, height,
                          SWP_NOACTIVATE | SWP_NOREDRAW | (sameSize ? SWP_NOSIZE : 0) |
                          (showWindow ? SWP_SHOWWINDOW : 0) | (establishZOrder ? 0 : SWP_NOZORDER))) {
            motion_.hide(now, false);
            KillTimer(hwnd_, kAnimationTimer);
            animationTimer_ = false;
            ShowWindow(hwnd_, SW_HIDE);
            positioned_ = false;
            return;
        }
        positionedRect_ = rect;
        positioned_ = true;
    }
}

void CandidateWindow::setTimer(UINT_PTR id, UINT ms) {
    if (ensureWindow()) {
        SetTimer(hwnd_, id, ms, nullptr);
    }
}

void CandidateWindow::killTimer(UINT_PTR id) {
    if (hwnd_) {
        KillTimer(hwnd_, id);
    }
}

bool CandidateWindow::prepare() { return ensureWindow(); }

bool CandidateWindow::defer(std::function<void()> task) {
    if (deferred_) return true;
    if (!hwnd_) return false;
    deferred_ = std::move(task);
    if (!PostMessageW(hwnd_, kDeferredMessage, 0, 0)) {
        deferred_ = {};
        return false;
    }
    return true;
}

bool CandidateWindow::updateRegion(int width, int height) {
    const int diameter = candidateRegionDiameter(style_, width, height, dpi_);
    if (width == regionWidth_ && height == regionHeight_ && diameter == regionDiameter_) return true;
    HRGN region = diameter > 0 ? CreateRoundRectRgn(0, 0, width + 1, height + 1, diameter, diameter)
                                : CreateRectRgn(0, 0, width, height);
    if (!region) return false;
    if (!SetWindowRgn(hwnd_, region, FALSE)) {
        DeleteObject(region);
        log(L"候选框裁角失败 " + std::to_wstring(GetLastError()));
        return false;
    }
    regionWidth_ = width;
    regionHeight_ = height;
    regionDiameter_ = diameter;
    return true;
}

void CandidateWindow::paint() {
    if (!ensureResources()) {
        return;
    }
    RECT client{};
    GetClientRect(hwnd_, &client);
    const UINT dpi = dpi_;
    if (!target_) {
        const auto props = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE),
            static_cast<float>(dpi), static_cast<float>(dpi));
        const auto hwndProps = D2D1::HwndRenderTargetProperties(
            hwnd_, D2D1::SizeU(static_cast<UINT32>(client.right), static_cast<UINT32>(client.bottom)));
        if (FAILED(d2d_->CreateHwndRenderTarget(props, hwndProps, target_.GetAddressOf()))) {
            return;
        }
    }
    const Palette colors = palette(dark_, accentName_);
    if (!brush_ && FAILED(target_->CreateSolidColorBrush(colors.text, brush_.GetAddressOf()))) return;
    target_->BeginDraw();
    target_->Clear(colors.background);
    brush_->SetColor(colors.border);
    const float outerRadius = style_.radius(width_ - 1, height_ - 1);
    target_->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(0.5f, 0.5f, width_ - 0.5f, height_ - 0.5f),
                                                   outerRadius, outerRadius), brush_.Get(), 1.0f);

    target_->PushAxisAlignedClip(D2D1::RectF(1, 1, width_ - 1, height_ - 1), D2D1_ANTIALIAS_MODE_ALIASED);
    target_->SetTransform(D2D1::Matrix3x2F::Translation(0, -scrollOffset_));
    const auto draw = [&](const TextRun &run, const D2D1_COLOR_F &color) {
        if (!run.drawable) return;
        brush_->SetColor(color);
        target_->SetTransform(D2D1::Matrix3x2F::Scale(run.scale, run.scale) *
                              D2D1::Matrix3x2F::Translation(run.origin.x, run.origin.y - scrollOffset_));
        target_->DrawTextLayout(D2D1::Point2F(0, 0), run.layout.Get(), brush_.Get(), D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
        target_->SetTransform(D2D1::Matrix3x2F::Translation(0, -scrollOffset_));
    };
    for (const auto &line : lines_) draw(line.run, line.muted ? colors.muted : colors.text);
    for (const auto &item : items_) {
        const bool current = item.index == page_.cursor;
        if (current) {
            brush_->SetColor(colors.highlight);
            const float radius = style_.radius(item.rect.right - item.rect.left, item.rect.bottom - item.rect.top);
            target_->FillRoundedRectangle(D2D1::RoundedRect(item.rect, radius, radius), brush_.Get());
        }
        draw(item.label, current ? colors.highlightText : colors.muted);
        draw(item.text, current ? colors.highlightText : colors.text);
        draw(item.comment, current ? colors.highlightText : colors.muted);
    }
    if (hasArrows_) {
        draw(prevArrowText_, page_.hasPrev ? colors.text : colors.border);
        draw(nextArrowText_, page_.hasNext ? colors.text : colors.border);
    }
    target_->SetTransform(D2D1::Matrix3x2F::Identity());
    target_->PopAxisAlignedClip();
    if (target_->EndDraw() == D2DERR_RECREATE_TARGET) {
        discardTarget();
    }
}

const CandidateWindow::Item *CandidateWindow::itemAt(LPARAM lParam) const {
    if (!motion_.interactive()) return nullptr;
    const UINT dpi = dpi_;
    const float x = GET_X_LPARAM(lParam) * 96.0f / dpi;
    const float y = GET_Y_LPARAM(lParam) * 96.0f / dpi + scrollOffset_;
    for (const auto &item : items_) {
        if (contains(item.rect, x, y)) {
            return &item;
        }
    }
    return nullptr;
}

void CandidateWindow::showForgetMenu(LPARAM lParam) {
    const Item *item = itemAt(lParam);
    if (!item || !canForget || !onForget) {
        return;
    }
    const int index = item->index;
    if (!canForget(index)) {
        return;
    }
    HMENU menu = CreatePopupMenu();
    if (!menu) {
        return;
    }
    // 字样和 Linux、macOS 一样；Tab 后面是右对齐的快捷键提示
    const std::wstring title = widen(Composer::forgetMenuTitle) + L"\tCtrl+Delete";
    constexpr UINT kForget = 1;
    AppendMenuW(menu, MF_STRING, kForget, title.c_str());
    POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
    ClientToScreen(hwnd_, &pt);
    // 候选框在应用的线程里，应用本来就在前台：不 SetForegroundWindow，免得抢走输入框的焦点、结束组字
    const UINT chosen = static_cast<UINT>(TrackPopupMenuEx(
        menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON | TPM_LEFTALIGN | TPM_TOPALIGN, pt.x, pt.y, hwnd_,
        nullptr));
    DestroyMenu(menu);
    if (chosen == kForget && motion_.interactive() && onForget) {
        onForget(index);
    }
}

LRESULT CALLBACK CandidateWindow::windowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    auto *self = reinterpret_cast<CandidateWindow *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self) {
        return self->handle(message, wParam, lParam);
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

LRESULT CandidateWindow::handle(UINT message, WPARAM wParam, LPARAM lParam) {
    ThreadDpiScope dpiScope;
    switch (message) {
    case kDeferredMessage: {
        auto task = std::move(deferred_);
        deferred_ = {};
        if (task) task();
        return 0;
    }
    case WM_MOUSEACTIVATE:
        // 点候选框不抢应用的焦点
        return motion_.interactive() ? MA_NOACTIVATE : MA_NOACTIVATEANDEAT;
    case WM_NCHITTEST:
        if (!motion_.interactive()) return HTTRANSPARENT;
        break;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(hwnd_, &ps);
        paint();
        EndPaint(hwnd_, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_LBUTTONUP: {
        if (!motion_.interactive()) return 0;
        const UINT dpi = dpi_;
        const float x = GET_X_LPARAM(lParam) * 96.0f / dpi;
        const float y = GET_Y_LPARAM(lParam) * 96.0f / dpi + scrollOffset_;
        if (hasArrows_ && contains(prevArrow_, x, y)) {
            if (page_.hasPrev && onPage) {
                onPage(false);
            }
            return 0;
        }
        if (hasArrows_ && contains(nextArrow_, x, y)) {
            if (page_.hasNext && onPage) {
                onPage(true);
            }
            return 0;
        }
        for (const auto &item : items_) {
            if (contains(item.rect, x, y)) {
                if (onSelect) {
                    onSelect(item.index);
                }
                break;
            }
        }
        return 0;
    }
    case WM_RBUTTONUP:
        if (!motion_.interactive()) return 0;
        showForgetMenu(lParam);
        return 0;
    case WM_MOUSEWHEEL:
        if (!motion_.interactive()) return 0;
        if (contentHeight_ > height_) {
            scrollOffset_ = popupScroll(scrollOffset_, -GET_WHEEL_DELTA_WPARAM(wParam) / 120.0f * lineHeight_ * 3,
                                        contentHeight_, height_);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        if (onPage) {
            onPage(GET_WHEEL_DELTA_WPARAM(wParam) < 0);
        }
        return 0;
    case WM_TIMER:
        if (wParam == kAnimationTimer) {
            if (!animationsEnabled()) motion_.finish();
            updateAnimation();
            return 0;
        }
        if (onTimer) {
            onTimer(wParam);
        }
        return 0;
    case WM_SETTINGCHANGE:
        if (!animationsEnabled()) { motion_.finish(); updateAnimation(); }
        if (!positioning_ && motion_.interactive()) {
            const CandidatePage page = page_;
            show(page, anchor_, style_, accentName_, themeName_);
        }
        return 0;
    case WM_DPICHANGED:
        discardTarget();
        dpi_ = HIWORD(wParam) ? HIWORD(wParam) : 96;
        if (!positioning_ && motion_.interactive()) {
            const CandidatePage page = page_;
            show(page, anchor_, style_, accentName_, themeName_);
        }
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd_, message, wParam, lParam);
}

} // namespace wowtype::tsf
