// doubles.hpp · the engine and the process runner of the tests: they answer what they are told.
#pragma once

#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "runtime/engine.hpp"
#include "runtime/process.hpp"

namespace rudo {

// Test engine with fixed responses, in order. It keeps the requests it receives.
class FakeEngine : public Engine {
public:
    explicit FakeEngine(std::vector<Result<Reply>> replies = {}) : replies_(std::move(replies)) {}

    static Reply say(std::string content, std::string_view done_reason = "stop", int tokens_in = 10, int tokens_out = 5) {
        return Reply{std::move(content), done_reason == "length", tokens_in, tokens_out};
    }

    std::string_view kind() const override { return "fake"; }

    Result<Reply> generate(const Request& req) override {
        seen.push_back(req);
        if (next_ >= replies_.size()) {
            return fail("FakeEngine: no prepared responses left (call no. " + std::to_string(next_ + 1) + ").");
        }
        return replies_[next_++];
    }

    std::vector<Request> seen;

private:
    std::vector<Result<Reply>> replies_;
    std::size_t next_ = 0;
};

// A ProcessRunner for tests: answers whatever `handler` says and keeps what it was asked.
class FakeProcessRunner : public ProcessRunner {
public:
    using Handler = std::function<Result<ProcessResult>(const ProcessSpec&)>;
    explicit FakeProcessRunner(Handler h = {}) : handler_(std::move(h)) {}

    Result<ProcessResult> run(const ProcessSpec& spec) override {
        calls.push_back(spec);
        if (handler_) return handler_(spec);
        return ProcessResult{};
    }

    std::vector<ProcessSpec> calls;

private:
    Handler handler_;
};

}  // namespace rudo
