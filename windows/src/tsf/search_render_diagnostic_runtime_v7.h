#pragma once
// Included only by the explicitly materialized diagnostic build.
#include "search_render_diagnostic_v7.h"

namespace wowtype::tsf::searchdiag::runtime {
extern Block g_block;
void initializeSearchIdentity() noexcept;
uint32_t beginShowAttempt() noexcept;
void render(Stage stage, HRESULT hr, DWORD error, uint32_t attempt, uint32_t bits, uint32_t aux = 0) noexcept;
void owner(Stage stage, HRESULT hr, uint32_t bits, uint32_t source) noexcept;
// Pure-field one-shot context. valid distinguishes a deliberately disabled
// attempt 0 from "ordinary call, use the current window's attempt". A paint
// consumes this BEFORE calling any COM, so nested WM_PAINT is ordinary/pass0.
struct Context { uint32_t attempt = 0, pass = 0; bool valid = false; };
inline Context consume(Context& field, uint32_t fallback) noexcept {
    const Context result = field.valid ? field : Context{fallback, 0, true};
    field = {};
    return result;
}
class ContextScope {
    Context& field_;
    Context previous_;
public:
    ContextScope(Context& field, uint32_t attempt, uint32_t pass = 0) noexcept : field_(field), previous_(field) { field_ = {attempt, pass, true}; }
    ~ContextScope() { field_ = previous_; }
    ContextScope(const ContextScope&) = delete;
    ContextScope& operator=(const ContextScope&) = delete;
};
} // namespace wowtype::tsf::searchdiag::runtime
