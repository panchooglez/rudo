// reports.hpp · what `run` and `test` tell on the console.
#pragma once

#include <string>
#include <vector>

#include "eval/comparison.hpp"
#include "eval/evaluation.hpp"
#include "runtime/batch.hpp"

namespace rudo::cli {

// One line per input, with its response (or the reason, if it was rejected).
void print_event(const RunEvent& e);
// One line per case of `rudo test` (with the path, the step where the error starts and the fields that differ).
void print_case(const CaseResult& c, std::size_t index, std::size_t total);

// The final summary of `rudo run`. `out_path` is empty if nothing was stored.
void print_batch_summary(const BatchSummary& s, const std::string& out_path);

// The summary of `rudo test`: accuracy with its interval, totals, by field and by step, what to review, times.
void print_evaluation_summary(const Evaluation& ev, std::size_t total_cases);

// What changed since the previous measurement of the same flow.
void print_change(const Measurement& before, const Evaluation& now, bool same_flow_and_model);

// One row per flow and model measured.
struct TableRow {
    std::string flow, model;
    std::string note;  // why there are no numbers
    int cases = 0, scorable = 0, correct = 0, rejected = 0, wrong = 0;
    int step_cases = 0, step_cases_correct = 0;
    double seconds_per_case = 0;
    bool compared = false;  // the model is one of those being compared
};
TableRow row_for(const std::string& flow, const std::string& model, const Evaluation& ev);
void print_results_table(const std::vector<TableRow>& rows);

// The two measurements that `rudo compare` puts side by side.
void print_measurements(const std::string& name_a, const Measurement& a, const std::string& name_b, const Measurement& b);

// Paired cases, the exact sign test and what can be concluded.
void print_comparison(const Comparison& c);

}  // namespace rudo::cli
