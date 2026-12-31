// exit_codes.hpp · the exit codes of `rudo` (docs/embedding.md), and how a command ends with an error.
#pragma once

#include <cstdio>

#include "core/error.hpp"

namespace rudo::cli {

inline constexpr int kExitOk = 0;
inline constexpr int kExitUsage = 1;        // usage error or file error
inline constexpr int kExitRejected = 2;     // some inputs were rejected (run), or --min-acc was not reached (test)
inline constexpr int kExitEngine = 3;       // the engine does not respond
inline constexpr int kExitProcess = 4;      // an external program could not run
inline constexpr int kExitOutput = 5;       // the results could not be written
inline constexpr int kExitInterrupted = 130;  // as in any terminal: 128 + SIGINT

// The exit code for an error that cuts the run short.
inline int exit_for(const Error& e) {
    if (e.source == Error::Source::Process) return kExitProcess;
    if (e.source == Error::Source::Output) return kExitOutput;
    return e.fatal ? kExitEngine : kExitUsage;
}

// Prints the error and returns its exit code (to write `return report(error);`).
inline int report(const Error& e) {
    std::fprintf(stderr, "%s\n", e.msg.c_str());
    return exit_for(e);
}

}  // namespace rudo::cli
