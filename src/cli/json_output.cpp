#include "cli/json_output.hpp"

#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

namespace rudo::cli {
namespace {

constexpr int kStdout = 1, kStderr = 2;

// A new stream over the current stdout, which then becomes stderr.
std::FILE* take_stdout() {
    std::fflush(stdout);
#ifdef _WIN32
    std::FILE* const out = _fdopen(_dup(kStdout), "w");
    _dup2(kStderr, kStdout);
#else
    std::FILE* const out = fdopen(dup(kStdout), "w");
    dup2(kStderr, kStdout);
#endif
    return out;
}

const char* state_name(StepProgress::State state) {
    switch (state) {
        case StepProgress::State::Started: return "started";
        case StepProgress::State::Accepted: return "accepted";
        case StepProgress::State::Rejected: return "rejected";
    }
    return "?";
}

}  // namespace

JsonOutput::JsonOutput(bool enabled) {
    if (enabled) out_ = take_stdout();
}

JsonOutput::~JsonOutput() {
    if (out_) std::fclose(out_);
}

void JsonOutput::line(const std::string& json) const {
    if (!out_) return;
    std::fputs((json + "\n").c_str(), out_);
    std::fflush(out_);
}

Json::Object error_event(const std::string& message) { return {{"event", "error"}, {"message", message}}; }

std::string input_event(const RunEvent& e) {
    if (e.state == RunEvent::State::Skipped) {
        return dump(Json::Object{{"event", "input"}, {"id", e.id}, {"status", "skipped"}, {"previous", final_state(e.skipped_was_accepted)}});
    }
    return "{\"event\":\"input\"," + e.record.substr(1);
}

Json::Object step_event(const StepProgress& p) {
    Json::Object o{{"event", "step"}, {"id", p.input}, {"step", p.step}, {"status", state_name(p.state)}, {"number", p.index}, {"total", p.total}};
    if (p.elements > 0) {
        o.emplace_back("item", p.element);
        o.emplace_back("items", p.elements);
    }
    if (p.state != StepProgress::State::Started) o.emplace_back("seconds", seconds_rounded(p.seconds));
    return o;
}

Json::Object case_event(const CaseResult& c) {
    Json::Object o{{"event", "case"}, {"id", c.id}, {"result", outcome_name(c.outcome)}};
    if (!c.step.empty()) o.emplace_back("step", c.step);
    if (!c.reason.empty()) o.emplace_back("reason", c.reason);
    if (c.mismatches.empty()) return o;
    Json::Array mismatches;
    for (const FieldMismatch& m : c.mismatches) {
        mismatches.push_back(Json::Object{{"field", m.field}, {"expected", m.expected}, {"got", m.got}});
    }
    o.emplace_back("mismatches", std::move(mismatches));
    return o;
}

}  // namespace rudo::cli
