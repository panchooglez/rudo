#include "cli/interrupt.hpp"

#include <atomic>
#include <csignal>
#include <cstdio>

namespace rudo::cli {
namespace {

std::atomic<bool> g_stop_requested{false};

extern "C" void on_sigint(int) {
    g_stop_requested = true;
    std::signal(SIGINT, SIG_DFL);
    std::fputs("\nCtrl+C: finishing the current input and stopping (another Ctrl+C stops right now).\n", stderr);
}

}  // namespace

InterruptGuard::InterruptGuard() { std::signal(SIGINT, on_sigint); }
InterruptGuard::~InterruptGuard() { std::signal(SIGINT, SIG_DFL); }

bool stop_requested() { return g_stop_requested.load(); }

}  // namespace rudo::cli
