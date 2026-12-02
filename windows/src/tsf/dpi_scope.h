#pragma once

#include <windows.h>

namespace wowtype::tsf {

class ThreadDpiScope {
public:
    ThreadDpiScope() : previous_(SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)) {}
    ~ThreadDpiScope() { if (previous_) SetThreadDpiAwarenessContext(previous_); }
    ThreadDpiScope(const ThreadDpiScope &) = delete;
    ThreadDpiScope &operator=(const ThreadDpiScope &) = delete;
private:
    DPI_AWARENESS_CONTEXT previous_ = nullptr;
};

} // namespace wowtype::tsf
