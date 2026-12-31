// measurements.hpp · a measurement as a JSONL line, and how to compare two of them.
#pragma once

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "eval/evaluation.hpp"

namespace rudo {

struct MeasurementMeta {
    std::string date;         // ISO 8601, given by the caller (so the test is deterministic)
    std::string flow_name;
    std::string model;
    std::string fingerprint;  // of the .flow and the model: it changes if you change the prompt
    int total_cases = 0;      // cases in the file (may be more than those measured if it was interrupted)
};

// The line with the summary and the result of each case.
std::string make_measurement(const Evaluation& ev, const MeasurementMeta& meta);

// A complete measurement read back. Only the cases of the whole flow with an expected answer count.
struct Measurement {
    std::string date, model, fingerprint;
    int cases = 0, correct = 0, rejected = 0, wrong = 0;
    std::map<std::string, std::string> outcome_by_id;

    double accuracy() const { return cases ? static_cast<double>(correct) / cases : 0.0; }
    Interval interval() const { return wilson(correct, cases); }
};

std::optional<Measurement> read_measurement(const Json& line);

// The last complete measurement of a flow in a file. `selector` is the name of the flow, or
// `flow@model` for the last one with that model.
std::optional<Measurement> last_measurement(std::string_view contents, std::string_view selector);

// Do the intervals of two measurements overlap? If they do, the difference may be luck.
bool intervals_overlap(const Interval& a, const Interval& b);

// The cases whose result changed between two measurements: "f003: correct → wrong".
std::vector<std::string> changed_cases(const Measurement& before, const Evaluation& now);

}  // namespace rudo
