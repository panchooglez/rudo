// cmd_run.cpp · `rudo run <flow> <input> [--out output.jsonl]`: processes the inputs.
#include <cstdio>
#include <memory>
#include <string>

#include "cli/commands.hpp"
#include "cli/exit_codes.hpp"
#include "cli/interrupt.hpp"
#include "cli/json_output.hpp"
#include "cli/reports.hpp"
#include "cli/screen.hpp"
#include "cli/session.hpp"
#include "cli/usage.hpp"
#include "core/text.hpp"
#include "project/requirements.hpp"
#include "runtime/batch.hpp"

namespace rudo::cli {
namespace {

struct RunArgs {
    std::string flow, input;
    std::string out;        // empty: the default one, or none if the input is stdin
    bool progress = false;  // --progress: with --json, one event per step
    Options options;
};

Result<RunArgs> read_run_args(const Args& args) {
    Result<Options> options = read_options(args);
    if (!options) return std::unexpected(options.error());
    RunArgs run{args.at(0), args.at(1), args.value("--out"), args.has("--progress"), std::move(*options)};
    for (const std::string& text : args.values("--model")) {
        const auto model = read_model_override(text);
        if (!model) return std::unexpected(model.error());
        run.options.models[model->first] = model->second;
    }
    return run;
}

// Where the results go: --out, `results/<flow>.jsonl` in a project, or `output.jsonl` here. Empty: nowhere.
fs::path output_path(const RunArgs& args, const FlowPaths& flow) {
    if (!args.out.empty()) return from_utf8(args.out);
    if (args.input == "-") return {};
    return flow.by_name() ? flow.results / from_utf8(flow.name + ".jsonl") : fs::path("output.jsonl");
}

// The output file: what it already had, and where to write the rest. Without a file, neither.
struct Output {
    Journal journal;
    std::unique_ptr<LineSink> sink;
};

struct NullSink : LineSink {
    bool write_line(const std::string&) override { return true; }
};

Result<Output> open_output(const fs::path& path) {
    if (path.empty()) return Output{{}, std::make_unique<NullSink>()};
    if (const Result<void> folder = create_folder_for(path); !folder) return std::unexpected(folder.error());
    const Result<PreparedOutput> earlier = prepare_output(path);
    if (!earlier) return std::unexpected(earlier.error());
    if (earlier->dropped_partial) {
        std::fprintf(stderr, "Warning: the last line of `%s` was left half written and has been discarded.\n", to_utf8(path).c_str());
    }
    auto sink = std::make_unique<FileSink>(path);
    if (!sink->is_open()) return fail("Cannot write to `" + to_utf8(path) + "`.");
    return Output{read_journal(earlier->contents), std::move(sink)};
}

void print_start(const LoadedFlow& flow, std::size_t inputs, const fs::path& out) {
    std::string text = style().bold(flow.paths.name);
    if (inputs) text += " · " + counted(static_cast<long long>(inputs), "input", "inputs");
    if (const std::vector<std::string> models = used_models(flow.program); !models.empty()) text += " · " + join(models);
    print(text);
    if (!out.empty()) print(style().dim("results in " + shown(out)));
    print();
}

// Without an input, what this flow takes says more than the usage of the command.
Error missing_input(const RunArgs& args, const LoadedFlow& flow) {
    const InputHelp help = input_help(args.flow, flow.program, flow.paths.inputs);
    return {"What should `" + flow.paths.name + "` process? For this flow, one input is " + help.what + ".\n\n  " + help.example +
            "\n\nWith `-` instead of a file, it reads stdin."};
}

// A table read as a single text is seldom what was meant.
void warn_about_whole_file(const std::string& input, const Program& program) {
    if (program.takes_fields() || program.input_format != "text") return;
    const std::string extension = to_lower(to_utf8(from_utf8(input).extension()));
    const std::string format = extension == ".csv" || extension == ".tsv" ? "csv" : extension == ".jsonl" ? "jsonl" : "";
    if (format.empty()) return;
    std::fprintf(stderr, "Note: `%s` is read whole, as one input. To have one per %s, write `input = %s` before the first step of the flow.\n\n", input.c_str(),
                 format == "csv" ? "row" : "line", format.c_str());
}

// How the command ends according to what happened in the batch.
Result<int> finish(const BatchSummary& s) {
    if (s.error) {
        std::fprintf(stderr, "\n%s stored. Run the same command again to continue where it stopped.\n", counted(s.processed(), "result", "results").c_str());
        return std::unexpected(*s.error);
    }
    if (s.interrupted) {
        std::fprintf(stderr, "\nInterrupted. Run the same command again to continue where it stopped.\n");
        return kExitInterrupted;
    }
    return s.total_rejected() > 0 ? kExitRejected : kExitOk;
}

Result<int> run(const RunArgs& args, const JsonOutput& json) {
    const Result<FlowPaths> paths = locate_flow(args.flow);
    if (!paths) return std::unexpected(paths.error());
    Result<LoadedFlow> flow = load_flow(*paths, args.options);
    if (!flow) return std::unexpected(flow.error());
    if (args.input.empty()) return std::unexpected(missing_input(args, *flow));
    if (const Result<void> models = check_model_overrides(flow->program, args.options); !models) return std::unexpected(models.error());
    Result<ProgramSetup> programs = prepare_programs(*flow, args.options);
    if (!programs) return std::unexpected(programs.error());
    const Result<std::unique_ptr<Source>> source = open_source(args.input, *flow, *programs);
    if (!source) return std::unexpected(source.error());
    const fs::path out = output_path(args, *paths);
    const Result<Output> output = open_output(out);
    if (!output) return std::unexpected(output.error());
    const Result<EngineSetup> engine = prepare_engine(*flow, args.options);
    if (!engine) return std::unexpected(engine.error());

    warn_about_whole_file(args.input, flow->program);
    if (!engine->note.empty()) print(style().dim(engine->note));
    print_start(*flow, (*source)->size(), out);
    json.event({{"event", "start"}, {"flow", flow->program.name}});

    BatchOptions options;
    options.exec = &programs->context;
    options.trace = engine->trace.get();
    options.should_stop = stop_requested;
    options.on_event = [&](const RunEvent& e) {
        print_event(e);
        json.line(input_event(e));
    };
    if (args.progress) options.on_step = [&](const StepProgress& p) { json.event(step_event(p)); };

    BatchSummary summary;
    {
        const InterruptGuard interrupts;
        summary = run_batch(flow->program, **source, *engine->engine, output->journal, *output->sink, options);
    }
    print_batch_summary(summary, out.empty() ? "" : shown(out));
    json.event({{"event", "end"},
                {"inputs", summary.total},
                {"accepted", summary.accepted()},
                {"rejected", summary.rejected},
                {"skipped", summary.skipped}});
    return finish(summary);
}

}  // namespace

int cmd_run(int argc, char** argv) {
    const Result<Args> args =
        Args::parse(argc, argv, with_common_options({.flags = {"--progress"}, .options = {"--out"}, .min_positional = 1, .max_positional = 2}));
    if (!args) return usage(argv[1], args.error());
    const Result<RunArgs> run_args = read_run_args(*args);
    if (!run_args) return report(run_args.error());

    const JsonOutput json(run_args->options.json);
    const Result<int> code = run(*run_args, json);
    if (code) return *code;
    json.event(error_event(code.error().msg));
    return report(code.error());
}

}  // namespace rudo::cli
