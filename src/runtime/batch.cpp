#include "runtime/batch.hpp"

#include <chrono>

namespace rudo {
namespace {

using Clock = std::chrono::steady_clock;

double seconds_since(Clock::time_point start) { return std::chrono::duration<double>(Clock::now() - start).count(); }

class Batch {
public:
    Batch(const Program& p, Source& source, Engine& engine, const Journal& done, LineSink& sink, const BatchOptions& options)
        : p_(p), source_(source), engine_(engine), done_(done), sink_(sink), options_(options), identity_(program_identity(p)),
          env_{options.exec, &done.steps, &sink, options.trace, options.on_step} {}

    BatchSummary run() {
        const auto start = Clock::now();
        for (;;) {
            if (options_.should_stop && options_.should_stop()) {
                summary_.interrupted = true;
                break;
            }
            const Result<std::optional<Input>> input = source_.next();
            if (!input) {
                summary_.error = input.error();
                break;
            }
            if (!*input) break;
            if (const Result<void> processed = process(**input); !processed) {
                summary_.error = processed.error();
                break;
            }
        }
        summary_.seconds = seconds_since(start);
        return summary_;
    }

private:
    const Program& p_;
    Source& source_;
    Engine& engine_;
    const Journal& done_;
    LineSink& sink_;
    const BatchOptions& options_;
    const std::string identity_;
    const RunEnv env_;
    BatchSummary summary_;

    // If it fails, nothing of this input is stored: it will be redone on the next run.
    Result<void> process(const Input& input) {
        RunEvent event;
        event.index = static_cast<std::size_t>(++summary_.total);
        event.total = source_.size();
        event.id = input.id;
        const std::string input_fingerprint = fingerprint(identity_, engine_.kind(), input.problem.empty() ? input.text : input.text + '\0' + input.problem);
        const auto earlier = done_.done.find(input.id);
        if (earlier != done_.done.end() && earlier->second.fingerprint == input_fingerprint) {
            skip(earlier->second, event);
        } else {
            const auto start = Clock::now();
            const Result<ProgramResult> result = run_input(p_, engine_, input, env_);
            if (!result) return std::unexpected(result.error());
            event.seconds = seconds_since(start);
            event.record = make_result_record(input.id, input_fingerprint, *result, event.seconds);
            if (!sink_.write_line(event.record)) return fail_write();
            count(*result, event);
        }
        if (options_.on_event) options_.on_event(event);
        return {};
    }

    void skip(const DoneEntry& earlier, RunEvent& event) {
        ++summary_.skipped;
        if (!earlier.accepted) ++summary_.skipped_rejected;
        event.state = RunEvent::State::Skipped;
        event.skipped_was_accepted = earlier.accepted;
    }

    void count(const ProgramResult& result, RunEvent& event) {
        summary_.tokens_in += result.tokens_in;
        summary_.tokens_out += result.tokens_out;
        ++(!result.accepted ? summary_.rejected : result.clean ? summary_.accepted_first : summary_.accepted_retry);
        event.state = result.accepted ? RunEvent::State::Accepted : RunEvent::State::Rejected;
        event.attempts = result.attempts();
        event.clean = result.clean;
        event.reason = result.reason;
        if (p_.step_count() > 1) event.path = result.path();
    }
};

}  // namespace

BatchSummary run_batch(const Program& p, Source& source, Engine& engine, const Journal& done, LineSink& sink, const BatchOptions& options) {
    return Batch(p, source, engine, done, sink, options).run();
}

std::string make_result_record(const std::string& id, const std::string& fingerprint, const ProgramResult& r, double seconds) {
    Json::Object o{{"id", id}, {"fingerprint", fingerprint}, {"status", final_state(r.accepted)}, {"attempts", r.attempts()}};
    if (r.accepted) {
        o.emplace_back("response", r.output);
    } else {
        const std::string last_response = r.steps.empty() ? "" : r.steps.back().raw;
        o.emplace_back("reason", r.reason);
        o.emplace_back("response", last_response.empty() ? Json{} : Json{last_response});  // to review it by hand
        if (!r.rejected_step.empty()) o.emplace_back("rejected_step", r.rejected_step);
    }
    o.emplace_back("tokens_in", r.tokens_in);
    o.emplace_back("tokens_out", r.tokens_out);
    o.emplace_back("seconds", seconds_rounded(seconds));
    Json::Array steps;
    for (const StepRecord& s : r.steps) {
        steps.push_back(Json::Object{{"step", s.name}, {"status", final_state(s.accepted)}, {"attempts", s.attempts}});
    }
    o.emplace_back("steps", std::move(steps));
    return dump(o);
}

}  // namespace rudo
