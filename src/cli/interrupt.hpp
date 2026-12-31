// interrupt.hpp · Ctrl+C: the first one asks to stop after the current input; the second stops right now.
#pragma once

namespace rudo::cli {

// While it is alive, the first Ctrl+C only raises `stop_requested()`.
class InterruptGuard {
public:
    InterruptGuard();
    ~InterruptGuard();
    InterruptGuard(const InterruptGuard&) = delete;
    InterruptGuard& operator=(const InterruptGuard&) = delete;
};

bool stop_requested();

}  // namespace rudo::cli
