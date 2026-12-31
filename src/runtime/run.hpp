// run.hpp · runs a Program over one input: one step after another, following the routes.
//
// No disk, network or particular engine: responses come from an Engine and lines go to a LineSink, so
// it is fully tested with doubles. Each accepted step leaves its output in a scope that later steps
// see as `step.field`. A step that calls a flow runs it in the same way, with an input of its own.
#pragma once

#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "lang/program.hpp"
#include "runtime/engine.hpp"
#include "runtime/exec.hpp"
#include "runtime/journal.hpp"
#include "runtime/source.hpp"
#include "runtime/step.hpp"

namespace rudo {

struct StepRecord : StepOutcome {
    std::string name;
    std::string fingerprint;
    bool reused = false;  // comes from the output file (resumed), it did not run now
    double seconds = 0;
};

struct ProgramResult {
    bool accepted = false;
    std::string reason;          // rejected: "step `x`: reason"
    std::string rejected_step;   // rejected: the step that cut the path ("" if it was a `reject` route)
    Json output;                 // accepted: the union of the outputs of every step that ran
    std::vector<StepRecord> steps;
    int calls = 0;               // model calls and processes of this input
    int tokens_in = 0, tokens_out = 0;
    bool clean = false;          // accepted without retries or fallback model

    int attempts() const;
    std::string path() const;    // "extract → validate"
};

// Where an input is: notified when each step (and each item of an `over`) starts and when it ends.
struct StepProgress {
    enum class State { Started, Accepted, Rejected };
    State state = State::Started;
    std::string_view input, step;
    int index = 0, total = 0;        // the step, counting from 1, and how many the flow has
    int element = 0, elements = 0;   // the current item of an `over`; 0 if there is none
    double seconds = 0;              // when it ends
};
using StepProgressFn = std::function<void(const StepProgress&)>;

// Everything a run needs besides the flow, the input and the engine. All of it is optional.
struct RunEnv {
    ExecContext* exec = nullptr;  // null: program steps cannot run
    const StepDoneMap* steps_done = nullptr;
    LineSink* journal = nullptr;  // each finished step is recorded here immediately
    LineSink* trace = nullptr;    // each call is recorded here with its full prompt
    StepProgressFn on_step;
    std::string caller = {};  // if the flow runs as a step of another one, the fingerprint of that step
};

// Processes ONE input with the whole program. The Result only fails if something fatal prevents going
// on (the engine does not respond, a program cannot be launched, the output cannot be written).
Result<ProgramResult> run_input(const Program& p, Engine& engine, const Input& input, const RunEnv& env = {});

// Runs a single step as if the earlier ones had left `given` (flat object `step.field`).
Result<ProgramResult> run_single_step(const Program& p, int step, const Json::Object& given, Engine& engine, const Input& input,
                                      const RunEnv& env = {});

}  // namespace rudo
