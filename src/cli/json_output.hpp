// json_output.hpp · `--json`: stdout is left for the events (one object per line) and everything meant
// for people goes to stderr. It is the interface for other clients (docs/embedding.md).
#pragma once

#include <cstdio>
#include <string>

#include "core/json.hpp"
#include "eval/evaluation.hpp"
#include "runtime/batch.hpp"

namespace rudo::cli {

// While it is alive and enabled, what the program prints goes to stderr and only `event` writes to stdout.
class JsonOutput {
public:
    explicit JsonOutput(bool enabled);
    ~JsonOutput();
    JsonOutput(const JsonOutput&) = delete;
    JsonOutput& operator=(const JsonOutput&) = delete;

    void event(const Json::Object& event) const { line(dump(event)); }
    void line(const std::string& json) const;

private:
    std::FILE* out_ = nullptr;
};

Json::Object error_event(const std::string& message);
// One input of `run`: the stored record, with `event` in front.
std::string input_event(const RunEvent& e);
// Where an input is (`run --json --progress`).
Json::Object step_event(const StepProgress& p);
// One case of `test`.
Json::Object case_event(const CaseResult& c);

}  // namespace rudo::cli
