// step.hpp · a model step: ask, judge the response and retry explaining what failed.
//
// It touches neither disk nor network: it talks to an Engine, so it is fully tested with FakeEngine.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "lang/program.hpp"
#include "runtime/engine.hpp"

namespace rudo {

// --- context budget ---
// Before calling, the prompt is estimated in tokens as bytes / 3 (rounded up), and
// estimate + max_out <= ctx  is required: texts the engine would silently cut are never sent.
inline constexpr int kBytesPerToken = 3;

int estimate_tokens(std::string_view prompt);

struct Budget {
    int prompt_tokens = 0, max_out = 0, ctx = 0;
    bool fits() const { return prompt_tokens + max_out <= ctx; }
    int needed() const { return prompt_tokens + max_out; }
};

Budget budget_for(const Step& step, std::string_view prompt);

// --- what a step leaves ---

// A call (to a model or a program) exactly as it happened, for the trace.
struct AttemptTrace {
    std::string kind = "model";   // "model" | "program"
    std::string target;            // the model, or the program
    std::string input;             // the full prompt, or the arguments and the stdin
    std::string output;            // what it answered (or the output of the program)
    std::string detail;            // program: exit code and stderr
    std::string verdict;           // "ok" or the reason why it was not valid
    int tokens_in = 0, tokens_out = 0;
    double seconds = 0;
};

// The result of running a step, either of model or of program.
struct StepOutcome {
    bool accepted = false;
    int attempts = 0;          // calls made (0 if none was reached)
    std::string reason;        // rejected: why the last attempt failed
    std::string raw;           // the last thing it answered, as is
    Json output;               // accepted: its fields, already checked
    int tokens_in = 0, tokens_out = 0;
    std::string model_used;    // the model that gave the final response (the main one or the fallback)
    bool used_fallback = false;
    bool retried = false;      // something in it was not right on the first try
    std::vector<AttemptTrace> trace;

    // Adds the cost and the trace of a later execution of the same step (the next item of an `over`).
    void add(StepOutcome&& later);
};

// --- judging a response ---

struct Judgement {
    std::string failure = {};  // empty = the response is valid
    Json response = {};        // the parsed response, if valid

    bool ok() const { return failure.empty(); }
};

// Why the `check` of the step does not accept this response; empty if it does or there is no `check`.
// `scope` holds the values of the earlier steps (flat object `step.field`), which `check` also sees.
std::string check_failure(const Step& step, const Json& response, const Json* scope);

// The checks go in this order and the first one that fails decides:
//   1. was it cut?   2. is it JSON?   3. does it follow the schema?   4. does it pass the check?
Judgement judge(const Step& step, const Reply& reply, const Json* scope = nullptr);

// The prompt of a retry: the original, the previous response and the specific reason.
std::string retry_prompt(std::string_view original, std::string_view previous_reply, std::string_view failure);

// A model step with its prompt already built: the main model and, if it is rejected and there is a
// `fallback_model`, the fallback with the same prompt from scratch. The counters add up both.
Result<StepOutcome> run_llm_step(const Step& step, Engine& engine, const std::string& prompt, const Json* scope = nullptr);

}  // namespace rudo
