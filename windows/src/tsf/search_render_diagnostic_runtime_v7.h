#pragma once
// Included only by the explicitly materialized diagnostic build.
#include "search_render_diagnostic_v7.h"

namespace wowtype::tsf::searchdiag::runtime {
extern Block g_block;
void initializeSearchIdentity() noexcept;
uint32_t beginShowAttempt() noexcept;
void render(Stage stage, HRESULT hr, DWORD error, uint32_t attempt, uint32_t bits, uint32_t aux = 0) noexcept;
void owner(Stage stage, HRESULT hr, uint32_t bits, uint32_t source) noexcept;
// The original paint consumes the pending pass exactly once. Nested WM_PAINT
// therefore has pass 0, not a fabricated first/second reveal pass. Field-only.
class PaintPassScope {
    uint32_t& field_;
    uint32_t previous_;
public:
    PaintPassScope(uint32_t& field, uint32_t pass) noexcept : field_(field), previous_(field) { field_ = pass; }
    ~PaintPassScope() { field_ = previous_; }
    PaintPassScope(const PaintPassScope&) = delete;
    PaintPassScope& operator=(const PaintPassScope&) = delete;
};
} // namespace wowtype::tsf::searchdiag::runtime
