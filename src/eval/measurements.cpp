#include "eval/measurements.hpp"

#include "core/jsonl.hpp"

namespace rudo {
namespace {

Json::Object case_record(const CaseResult& c) {
    Json::Object o{{"id", c.id}, {"result", outcome_name(c.outcome)}};
    if (!c.origin_step.empty()) o.emplace_back("origin", c.origin_step);
    if (!c.scored) o.emplace_back("scorable", false);
    if (!c.step.empty()) o.emplace_back("step", c.step);
    return o;
}

Json::Object step_record(const StepStat& s) {
    return {{"step", s.name},     {"reached", s.reached}, {"accepted", s.accepted}, {"rejected", s.rejected},
            {"scored", s.scored}, {"correct", s.correct}, {"wrong_caught_later", s.wrong_caught_later}, {"wrong_reached_end", s.wrong_reached_end}};
}

}  // namespace

std::string make_measurement(const Evaluation& ev, const MeasurementMeta& meta) {
    const Interval interval = ev.interval();
    Json::Object o{{"date", meta.date},
                   {"flow", meta.flow_name},
                   {"model", meta.model},
                   {"fingerprint", meta.fingerprint},
                   {"cases", ev.measured()},
                   {"complete", !ev.interrupted && !ev.error && ev.measured() == meta.total_cases},
                   {"scorable", ev.scorable},
                   {"correct", ev.correct},
                   {"rejected", ev.rejected},
                   {"wrong", ev.wrong},
                   {"unscored", ev.unscored},
                   {"accuracy", rounded(ev.accuracy(), 4)},
                   {"ci95_low", rounded(interval.low, 4)},
                   {"ci95_high", rounded(interval.high, 4)},
                   {"seconds", rounded(ev.seconds, 2)}};
    if (ev.step_cases) {
        o.emplace_back("step_cases", ev.step_cases);
        o.emplace_back("step_cases_correct", ev.step_cases_correct);
    }
    if (!ev.steps.empty()) {
        Json::Array steps;
        for (const StepStat& s : ev.steps) steps.push_back(step_record(s));
        o.emplace_back("steps", std::move(steps));
    }
    Json::Array details;
    for (const CaseResult& c : ev.cases) details.push_back(case_record(c));
    o.emplace_back("details", std::move(details));
    return dump(o);
}

std::optional<Measurement> read_measurement(const Json& line) {
    for (const char* key : {"flow", "date", "fingerprint"}) {
        if (!as_string(get(line, key))) return std::nullopt;
    }
    for (const char* key : {"scorable", "correct", "rejected", "wrong"}) {
        if (!as_number(get(line, key))) return std::nullopt;
    }
    if (!bool_or(line, "complete", false)) return std::nullopt;

    Measurement m;
    m.date = string_or(line, "date", "");
    m.model = string_or(line, "model", "");
    m.fingerprint = string_or(line, "fingerprint", "");
    m.cases = int_or(line, "scorable", 0);
    m.correct = int_or(line, "correct", 0);
    m.rejected = int_or(line, "rejected", 0);
    m.wrong = int_or(line, "wrong", 0);
    if (const Json::Array* details = as_array(get(line, "details"))) {
        for (const Json& c : *details) {
            const std::string* id = as_string(get(c, "id"));
            const std::string* result = as_string(get(c, "result"));
            if (id && result && bool_or(c, "scorable", true) && !get(c, "step")) m.outcome_by_id[*id] = *result;
        }
    }
    return m;
}

std::optional<Measurement> last_measurement(std::string_view contents, std::string_view selector) {
    const std::size_t at = selector.find('@');
    const std::string_view flow = selector.substr(0, at);
    const std::string_view model = at == std::string_view::npos ? std::string_view{} : selector.substr(at + 1);
    std::optional<Measurement> last;
    for_each_json_line(contents, [&](const Json& line) {
        if (string_or(line, "flow", "") != flow || (!model.empty() && string_or(line, "model", "") != model)) return;
        if (auto m = read_measurement(line)) last = std::move(m);
    });
    return last;
}

bool intervals_overlap(const Interval& a, const Interval& b) { return a.low <= b.high && b.low <= a.high; }

std::vector<std::string> changed_cases(const Measurement& before, const Evaluation& now) {
    std::vector<std::string> changes;
    for (const CaseResult& c : now.cases) {
        const auto it = before.outcome_by_id.find(c.id);
        if (it == before.outcome_by_id.end() || !c.scored || it->second == outcome_name(c.outcome)) continue;
        changes.push_back(c.id + ": " + it->second + " → " + outcome_name(c.outcome));
    }
    return changes;
}

}  // namespace rudo
