#include "runtime/exec.hpp"

#include <algorithm>
#include <cstdlib>
#include <format>
#include <optional>
#include <random>

#include "core/paths.hpp"
#include "core/text.hpp"
#include "lang/refs.hpp"
#include "project/programs.hpp"
#include "runtime/values.hpp"

namespace rudo {
namespace {

constexpr std::size_t kShownOutputBytes = 2000;  // of what a program wrote, for the output file
constexpr std::size_t kShownErrorBytes = 300;    // of its stderr, for the reason of a rejection

std::unexpected<Error> fail_process(std::string msg) { return fail_fatal(std::move(msg), Error::Source::Process); }

// The program the step asks for, or the fatal error explaining why it cannot be used.
Result<const AllowedProgram*> find_program(const ExecCall& call) {
    const Step& s = call.step;
    if (!call.ctx || !call.ctx->runner || !call.ctx->project) {
        return fail_process("step `" + s.name + "` runs program `" + s.exec + "`: no programs are available (is rudo.json missing?)");
    }
    const ProjectConfig& project = *call.ctx->project;
    const auto it = project.programs.find(s.exec);
    if (it == project.programs.end()) return fail_process("program `" + s.exec + "` is not in " + to_utf8(project.file));
    return &it->second;
}

// A `once` step that started and is not known to have finished: whether its effect happened is unknown.
// Returns the result of the step if it must stop here (fatal error or "not repeated"), or nothing to go on.
std::optional<Result<StepOutcome>> check_uncertain_start(const ExecCall& call) {
    const Step& s = call.step;
    if (s.effects != Effects::Once || !call.prior || call.prior->state != kStateStarted) return std::nullopt;
    switch (call.ctx->uncertain) {
        case UncertainPolicy::Refuse:
            return fail_process(
                "step `" + s.name + "` (effects = once) of input `" + call.input_id +
                "` started in an earlier execution and is not known to have finished: whether its effect happened is unknown. "
                "Check it and run again with --resume-uncertain retry (repeat it) or --resume-uncertain skip (assume it is done and reject the input)");
        case UncertainPolicy::Skip: {
            StepOutcome out;
            out.reason = "the step started in an earlier execution and is not known to have finished (effects = once): it is not repeated";
            return out;
        }
        case UncertainPolicy::Retry: break;
    }
    return std::nullopt;
}

// A literal or a bounded value of an earlier step. The value must fit, have no null character and, if it
// comes from a step and is not a number, not look like an option of the program. The error is the reason to reject the step.
Result<std::string> build_argument(const ExecArg& arg, const Json& scope) {
    std::string value = arg.text;
    bool looks_like_option = false;
    if (arg.kind == ExecArg::Kind::Ref) {
        const Json* v = find_ref(scope, arg.text);
        if (!v) return fail("could not build argument `" + arg.text + "`: that value does not exist");
        value = as_text(*v);
        looks_like_option = value.starts_with("-") && !as_number(v);
    }
    if (value.size() > kMaxExecArgBytes || value.find('\0') != std::string::npos || looks_like_option) {
        return fail("argument `" + arg.text + "` is not safe (too long, with a null character or starting with `-`)");
    }
    return value;
}

// What is asked of the process runner (without the working directory, which is new for each attempt).
Result<ProcessSpec> build_spec(const ExecCall& call, const AllowedProgram& program) {
    std::vector<std::string> args;
    for (const ExecArg& arg : call.step.args) {
        Result<std::string> value = build_argument(arg, call.scope);
        if (!value) return std::unexpected(value.error());
        args.push_back(std::move(*value));
    }
    ProcessSpec spec = spec_for(program, std::move(args));
    spec.stdin_data = call.step.data.empty() ? render(call.step.stdin_text, call.input, call.scope) : build_data(call.step.data, call.input, call.scope);
    if (call.step.timeout_sec > 0) spec.timeout_ms = call.step.timeout_sec * 1000;
    return spec;
}

// Write-ahead of a `once` step: if the process is interrupted, there is evidence that it started.
Result<void> write_started_marker(const ExecCall& call) {
    if (call.step.effects != Effects::Once || !call.journal) return {};
    StepEntry started;
    started.fingerprint = call.fingerprint;
    started.state = kStateStarted;
    if (call.journal->write_line(make_step_record(call.input_id, call.step.name, started, 0))) return {};
    return fail_write();
}

// Judges what a program did. The failure is empty if its output is valid.
Judgement judge_program(const ExecCall& call, const AllowedProgram& program, const ProcessSpec& spec, const ProcessResult& result) {
    const std::string who = "program `" + program.name + "`";
    switch (result.end) {
        case ProcessResult::End::TimedOut:
            return {.failure = who + " exceeded the maximum time (" + std::to_string(spec.timeout_ms / 1000) + " s) and was stopped"};
        case ProcessResult::End::OutputTooLarge:
            return {.failure = who + " wrote more than " + std::to_string(spec.max_output) + " bytes and was stopped"};
        case ProcessResult::End::Stopped: return {.failure = who + " was stopped"};
        case ProcessResult::End::Exited: break;
    }
    if (std::find(program.ok_exit.begin(), program.ok_exit.end(), result.exit_code) == program.ok_exit.end()) {
        const std::string why = clip(result.err, kShownErrorBytes);
        return {.failure = who + " ended with exit code " + std::to_string(result.exit_code) + (why.empty() ? "" : ": " + why)};
    }
    Judgement judgement = judge(call.step, Reply{result.out}, &call.scope);
    if (!judgement.ok()) judgement.failure = "the output of " + who + " is not valid. " + judgement.failure;
    return judgement;
}

// One attempt: launches the program and judges it. An Error is fatal (it could not even be launched).
Result<void> run_attempt(const ExecCall& call, const AllowedProgram& program, ProcessSpec& spec, StepOutcome& out) {
    if (const auto bad = verify_program(program)) return fail_process(*bad);
    const ScratchDir work(call.ctx->workdir_root);
    if (!work.ok()) return fail_process("Could not create a working folder for the program.");
    spec.cwd = to_utf8(work.path());

    out.retried |= out.attempts++ > 0;
    ++call.ctx->launched;
    const Result<ProcessResult> result = call.ctx->runner->run(spec);
    if (!result) return fail_process(result.error().msg);

    Judgement judgement = judge_program(call, program, spec, *result);
    out.raw = clip(result->out, kShownOutputBytes);
    out.trace.push_back({"program", program.name, "args: " + join(spec.args, " ") + "\nstdin: " + spec.stdin_data, result->out,
                         "exit code " + std::to_string(result->exit_code) + (result->err.empty() ? "" : ", stderr: " + result->err),
                         judgement.ok() ? "ok" : judgement.failure, 0, 0, result->seconds});
    out.accepted = judgement.ok();
    out.output = std::move(judgement.response);
    out.reason = std::move(judgement.failure);
    return {};
}

}  // namespace

ProcessSpec spec_for(const AllowedProgram& program, std::vector<std::string> args) {
    std::vector<std::string> inherited = program.env;
    ProcessSpec spec;
    if (program.is_script()) {
        const auto interpreter = find_executable(program.interpreter.front());
        spec.program = interpreter ? to_utf8(*interpreter) : program.interpreter.front();
        spec.args.assign(program.interpreter.begin() + 1, program.interpreter.end());
        spec.args.push_back(to_utf8(program.path));
        spec.args.insert(spec.args.end(), args.begin(), args.end());
        // An interpreter does not start with an empty environment.
        inherited.insert(inherited.end(), {"PATH", "SystemRoot"});
        spec.env = {{"PYTHONIOENCODING", "utf-8"}, {"PYTHONDONTWRITEBYTECODE", "1"}};
    } else {
        spec.program = to_utf8(program.path);
        spec.args = std::move(args);
    }
    for (const std::string& name : inherited) {
        if (const char* value = std::getenv(name.c_str())) spec.env.emplace_back(name, value);
    }
    spec.timeout_ms = program.timeout_sec * 1000;
    spec.max_output = program.max_output;
    spec.memory_limit = static_cast<std::size_t>(program.memory_mb) << 20;
    return spec;
}

ScratchDir::ScratchDir(const fs::path& root) {
    // Directly in the temporary folder, which every user can write to, and only if the name was free:
    // neither another user nor another rudo running now can share it.
    constexpr int kAttempts = 100;
    std::error_code ec;
    const fs::path base = root.empty() ? fs::temp_directory_path(ec) : root;
    if (ec) return;
    if (!root.empty()) fs::create_directories(root, ec);
    std::random_device random;
    for (int i = 0; i < kAttempts && !ok_; ++i) {
        path_ = base / std::format("rudo-{:08x}{:08x}", random(), random());
        ok_ = fs::create_directory(path_, ec);
        if (ec) return;
    }
    if (ok_) fs::permissions(path_, fs::perms::owner_all, ec);
}

ScratchDir::~ScratchDir() {
    if (!ok_) return;
    std::error_code ec;
    fs::remove_all(path_, ec);
}

Result<StepOutcome> run_exec_step(const ExecCall& call) {
    const Result<const AllowedProgram*> program = find_program(call);
    if (!program) return std::unexpected(program.error());
    if (auto stop = check_uncertain_start(call)) return *stop;

    StepOutcome out;
    Result<ProcessSpec> spec = build_spec(call, **program);
    if (!spec) {
        out.reason = spec.error().msg;
        return out;
    }
    if (const Result<void> marked = write_started_marker(call); !marked) return std::unexpected(marked.error());
    for (int attempt = 0; attempt <= call.step.retry && !out.accepted; ++attempt) {
        if (const Result<void> ran = run_attempt(call, **program, *spec, out); !ran) return std::unexpected(ran.error());
    }
    return out;  // if it was rejected, with the reason of the last attempt
}

}  // namespace rudo
