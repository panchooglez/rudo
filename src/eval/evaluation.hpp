// evaluation.hpp · `rudo test`: measures how often a flow is right against cases solved by hand.
//
// No disk or network: the cases arrive already read and the responses come from an Engine. Each case
// ends in one of these results:
//   correct    accepted and every field of `expect` matches (or it was rejected and should be)
//   wrong      it was accepted and some field does not match what was expected
//   rejected   the flow set it aside (a check caught it): you review it
//   unscored   accepted, but the case has no expected answer (it is subjective)
//
// The cases of a single step are counted apart: they say if that step works, not how often the flow is right.
#pragma once

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "eval/cases.hpp"
#include "eval/stats.hpp"
#include "runtime/batch.hpp"
#include "runtime/run.hpp"

namespace rudo {

// The origin of a failure that belongs to no step: the input should have been rejected.
inline constexpr const char* kOriginInput = "(input)";

enum class Outcome { Correct, Rejected, Wrong, Unscored };

const char* outcome_name(Outcome o);

struct FieldMismatch {
    std::string field, expected, got;
};

struct CaseResult {
    std::string id;
    Outcome outcome = Outcome::Rejected;
    int attempts = 0;
    bool clean = false;                     // without retries or fallback model
    double seconds = 0;
    std::string reason;                     // Rejected
    std::vector<FieldMismatch> mismatches;  // Wrong
    std::string origin_step;                // Wrong: the first step of the path whose output was wrong
    std::string path;                       // the path followed
    std::string output;                     // Unscored: what it answered, to read it
    bool scored = true;                     // false: the case has no expected answer
    std::string step;                       // the case is of this single step
};

struct FieldTally {
    int accepted = 0;  // accepted cases that score this field
    int correct = 0;
};

// How a step did across the cases (only flows with several steps).
struct StepStat {
    std::string name;
    int reached = 0;  // cases in which it ran
    int accepted = 0, rejected = 0;
    int scored = 0, correct = 0;  // accepted whose output has an `expect`, and how many were right
    int wrong_caught_later = 0;   // output wrongly accepted, but a later step rejected the input
    int wrong_reached_end = 0;    // output wrongly accepted and the input ended up accepted: a wrong case
};

struct Evaluation {
    std::vector<CaseResult> cases;
    std::vector<StepStat> steps;  // empty if the flow has a single step
    // Of the cases of the whole flow:
    int correct = 0, correct_first = 0, correct_rejections = 0, rejected = 0, wrong = 0, unscored = 0;
    int scorable = 0;  // cases with an expected answer: the denominator of the accuracy
    // Of the cases of a single step:
    int step_cases = 0, step_cases_correct = 0;
    std::map<std::string, FieldTally> by_field;
    int tokens_in = 0, tokens_out = 0;
    double seconds = 0, max_case_seconds = 0;
    bool interrupted = false;
    std::optional<Error> error;  // something fatal: it stopped here

    int measured() const { return static_cast<int>(cases.size()); }
    // Accuracy = correct / scorable. A rejected case counts as not right: reviewing it costs effort.
    double accuracy() const { return scorable ? static_cast<double>(correct) / scorable : 0.0; }
    double step_accuracy() const { return step_cases ? static_cast<double>(step_cases_correct) / step_cases : 0.0; }
    Interval interval() const { return wilson(correct, scorable); }
    double mean_seconds() const { return measured() ? seconds / measured() : 0.0; }
};

struct EvaluationOptions {
    ExecContext* exec = nullptr;
    std::function<void(const CaseResult&, std::size_t index, std::size_t total)> on_case;
    StopFn should_stop;
    LineSink* trace = nullptr;
};

Evaluation run_evaluation(const Program& p, const std::vector<TestCase>& cases, Engine& engine, const EvaluationOptions& options = {});

}  // namespace rudo
