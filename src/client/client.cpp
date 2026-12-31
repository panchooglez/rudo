#include "client/client.hpp"

#include <algorithm>
#include <atomic>
#include <optional>
#include <string_view>

#include "core/paths.hpp"
#include "core/text.hpp"
#include "project/programs.hpp"
#include "runtime/process.hpp"

namespace rudo::client {
namespace {

constexpr int kExitNoModel = 3;  // docs/embedding.md

// Reads the events of `rudo run --json --progress` as they arrive, in chunks of any size.
class EventReader {
public:
    explicit EventReader(const Options& options) : options_(options) {}

    Answer answer;
    std::atomic<int> inputs = 0;  // how many answers there were

    void feed(std::string_view chunk) {
        pending_ += chunk;
        for (std::size_t end; (end = pending_.find('\n')) != std::string::npos; pending_.erase(0, end + 1)) {
            if (const Result<Json> event = parse(trim(std::string_view(pending_).substr(0, end)))) read(*event);
        }
    }

private:
    const Options& options_;
    std::string pending_;

    void read(const Json& event) {
        const std::string kind = string_or(event, "event", "");
        if (kind == "step" && options_.on_progress) options_.on_progress(progress(event));
        if (kind == "error") answer.reason = string_or(event, "message", "");
        if (kind != "input" || ++inputs > 1) return;
        answer.status = string_or(event, "status", "") == "accepted" ? Answer::Status::Accepted : Answer::Status::Rejected;
        answer.reason = string_or(event, "reason", "");
        if (const Json* response = get(event, "response")) answer.response = *response;
    }

    static Progress progress(const Json& event) {
        const double* seconds = as_number(get(event, "seconds"));
        return {string_or(event, "step", ""), string_or(event, "status", ""), int_or(event, "number", 0), int_or(event, "total", 0),
                int_or(event, "item", 0),     int_or(event, "items", 0),      seconds ? *seconds : 0};
    }
};

Answer failed(std::string reason, Answer::Status status = Answer::Status::Failed) { return {status, {}, std::move(reason)}; }

}  // namespace

double Progress::fraction() const {
    if (total <= 0) return 0;
    const bool started = status == "started";
    const double inside = items > 0 ? static_cast<double>(item - started) / items : started ? 0.0 : 1.0;
    return std::clamp((number - 1 + inside) / total, 0.0, 1.0);
}

Answer run(const std::string& flow, const Json& input, const Options& options) {
    const std::optional<fs::path> executable = find_executable(options.executable);
    if (!executable) return failed("Cannot find `" + options.executable + "`.");

    EventReader events(options);
    ProcessSpec spec;
    spec.trusted = true;
    spec.timeout_ms = 0;
    spec.program = to_utf8(*executable);
    spec.args = {"run", flow, "-", "--json", "--progress"};
    spec.args.insert(spec.args.end(), options.args.begin(), options.args.end());
    spec.stdin_data = as_string(&input) ? *as_string(&input) : dump(input);
    spec.cwd = options.folder;
    spec.on_output = [&](std::string_view chunk) { events.feed(chunk); };
    spec.should_stop = [&] { return options.stop.stop_requested() || events.inputs > 1; };

    const Result<ProcessResult> result = make_native_runner()->run(spec);
    if (!result) return failed(result.error().msg);
    if (events.inputs > 1) return failed("The flow divided this input into several, and here there is one answer: run it on a file with `rudo run`.");
    if (result->end == ProcessResult::End::Stopped) return failed("Stopped.", Answer::Status::Stopped);
    if (events.inputs == 1) return std::move(events.answer);
    if (result->exit_code == 0) return failed("The flow found no input in what it was given.");
    // Without an event that explains it (a wrong option, for example), what it said to people.
    const std::string reason = events.answer.reason.empty() ? std::string(trim(result->err)) : events.answer.reason;
    return failed(reason, result->exit_code == kExitNoModel ? Answer::Status::NoModel : Answer::Status::Failed);
}

}  // namespace rudo::client
