// trace.hpp · each call with its full prompt and response, and an engine that replays them.
//
// A trace explains why the model answered what it did (`rudo explain`) and lets a flow be tested again
// without the model (`--engine replay:<trace>`, `rudo test --replay`).
#pragma once

#include <deque>
#include <map>
#include <string>
#include <string_view>

#include "runtime/engine.hpp"
#include "runtime/step.hpp"

namespace rudo {

std::string make_trace_line(std::string_view doc, std::string_view step, int call, const AttemptTrace& t);

// The engine that answers what a trace recorded. The key is (model, prompt): if the same prompt is
// requested several times, it returns the responses in the order they were recorded.
class ReplayEngine : public Engine {
public:
    explicit ReplayEngine(std::string_view trace_contents);

    std::string_view kind() const override { return "replay"; }
    Result<Reply> generate(const Request& request) override;
    std::size_t recorded_count() const { return total_; }

private:
    std::map<std::string, std::deque<Reply>> recorded_;
    std::size_t total_ = 0;
};

}  // namespace rudo
