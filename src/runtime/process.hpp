// process.hpp · launching an external program.
//
// This file only has types and the interface: no operating system, so everything that depends on it is
// tested with a fake. The real implementations are in
// process_win.cpp and process_posix.cpp, just as the network is in net_win.cpp and net_posix.cpp.
#pragma once

#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/json.hpp"

namespace rudo {

struct ProcessSpec {
    std::string program;                // absolute path of the executable (UTF-8)
    std::vector<std::string> args;      // without argv[0]; each one is ONE argument: they never go through a shell
    std::string stdin_data;
    int timeout_ms = 30000;             // 0 = no limit
    std::size_t max_output = 1u << 20;  // cap in bytes for stdout and, separately, for stderr
    std::size_t memory_limit = 512u << 20;
    std::string cwd;                    // working directory (UTF-8); empty = the current one
    std::vector<std::pair<std::string, std::string>> env;  // the COMPLETE environment of the child (nothing is inherited)

    // For rudo itself, launched by another program (client/client.hpp): it inherits the whole environment
    // and has no memory or desktop limits. Never for the programs of a flow.
    bool trusted = false;
    std::function<void(std::string_view)> on_output;  // gets stdout as it arrives, instead of `ProcessResult::out`; from another thread
    std::function<bool()> should_stop;                // checked all the time: true kills the program and whatever it launched
};

struct ProcessResult {
    enum class End { Exited, TimedOut, OutputTooLarge, Stopped };
    End end = End::Exited;
    int exit_code = 0;
    std::string out, err;
    double seconds = 0;
};

// run() only fails if the program could not even be launched (missing, no permission…). A program
// that ends with an error, runs out of time or writes too much is an ordinary ProcessResult.
struct ProcessRunner {
    virtual ~ProcessRunner() = default;
    virtual Result<ProcessResult> run(const ProcessSpec& spec) = 0;
};

// The Windows command line for `program args...`, following the rules of CommandLineToArgvW:
// each argument reaches the program as is, with its spaces, quotes and backslashes.
std::string windows_command_line(const std::string& program, const std::vector<std::string>& args);

// The implementation for this platform (process_win.cpp or process_posix.cpp).
std::unique_ptr<ProcessRunner> make_native_runner();

}  // namespace rudo
