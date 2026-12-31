// batch.hpp · runs a Program over every input of a Source, storing each result as soon as it is known.
#pragma once

#include <functional>
#include <optional>
#include <string>

#include "runtime/run.hpp"

namespace rudo {

// What happened with one input.
struct RunEvent {
    enum class State { Skipped, Accepted, Rejected };
    State state = State::Accepted;
    std::size_t index = 0, total = 0;  // index starts at 1; total 0 = unknown
    std::string id;
    int attempts = 0;
    bool clean = false;                 // Accepted: without retries or fallback model
    double seconds = 0;
    std::string reason;                 // Rejected
    bool skipped_was_accepted = false;  // Skipped: how it ended back then
    std::string path;                   // flows with several steps: "extract → validate"
    std::string record;                 // the JSON line that was stored (empty if Skipped)
};

struct BatchSummary {
    int total = 0;
    int accepted_first = 0, accepted_retry = 0, rejected = 0;  // of THIS run
    int skipped = 0, skipped_rejected = 0;                     // already done before (and how many were rejections)
    int tokens_in = 0, tokens_out = 0;
    double seconds = 0;
    bool interrupted = false;
    std::optional<Error> error;  // something fatal: it stopped here

    int accepted() const { return accepted_first + accepted_retry; }
    int processed() const { return accepted() + rejected; }
    int total_rejected() const { return rejected + skipped_rejected; }
};

using StopFn = std::function<bool()>;

struct BatchOptions {
    ExecContext* exec = nullptr;
    std::function<void(const RunEvent&)> on_event;
    StopFn should_stop;  // checked before each input (Ctrl+C)
    LineSink* trace = nullptr;
    StepProgressFn on_step;
};

// Processes the source in order. `done` is what the output file already had and `sink` is that file.
BatchSummary run_batch(const Program& p, Source& source, Engine& engine, const Journal& done, LineSink& sink, const BatchOptions& options = {});

// The output line of a finished input.
std::string make_result_record(const std::string& id, const std::string& fingerprint, const ProgramResult& r, double seconds);

}  // namespace rudo
