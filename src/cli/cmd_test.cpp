// cmd_test.cpp · `rudo test [<flow> [<cases.jsonl>]]`: measures how often the flows are right against
// cases solved by hand. Without a flow, all those of the project that have cases.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <format>
#include <optional>
#include <string>

#include "cli/commands.hpp"
#include "cli/exit_codes.hpp"
#include "cli/interrupt.hpp"
#include "cli/json_output.hpp"
#include "cli/reports.hpp"
#include "cli/screen.hpp"
#include "cli/session.hpp"
#include "cli/test_args.hpp"
#include "cli/usage.hpp"
#include "core/text.hpp"
#include "eval/comparison.hpp"
#include "eval/evaluation.hpp"
#include "eval/measurements.hpp"
#include "platform/files.hpp"
#include "project/requirements.hpp"

namespace rudo::cli {
namespace {

// A flow with the files of its test.
struct Target {
    FlowPaths flow;
    fs::path cases, measurements;
};

// A flow measured with a model, for the final table and the comparison.
struct Measured {
    TableRow row;
    std::string line;       // the stored measurement
    int code = kExitOk;
    bool stop = false;      // the engine failed or the person interrupted: do not go on with the rest
};

std::string now_iso8601() {
    return std::format("{:%Y-%m-%dT%H:%M:%SZ}", std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now()));
}

// What identifies the models of a flow in the measurement: "qwen3:4b" or "qwen3:4b+exec:validate".
std::string models_label(const Program& program) {
    std::vector<std::string> labels;
    for (const Step& s : program.steps) {
        switch (s.kind) {
            case StepKind::Llm: labels.push_back(s.model); break;
            case StepKind::Exec: labels.push_back("exec:" + s.exec); break;
            case StepKind::Flow: labels.push_back("flow:" + s.flow); break;
        }
    }
    return join(labels, "+");
}

// `rudo test` would run a `once` step once per case, with its real effects.
Result<void> check_effects(const Program& program, bool allowed) {
    std::string name;
    for_each_step(program, [&](const Step& s) {
        if (s.kind == StepKind::Exec && s.effects == Effects::Once) name = s.name;
    });
    if (allowed || name.empty()) return {};
    return fail("Step `" + name + "` has `effects = once`: `rudo test` would run it once per case, with its real effects. " +
                "If that is what you want, add --allow-once.");
}

bool uses_model(const Program& program, const std::string& model) {
    const std::vector<std::string> models = used_models(program);
    return std::find(models.begin(), models.end(), model) != models.end();
}

class TestCommand {
public:
    TestCommand(const TestArgs& args, const JsonOutput& json) : args_(args), json_(json) {}

    Result<int> run() { return args_.whole_project() ? test_project() : test_one(); }

private:
    const TestArgs& args_;
    const JsonOutput& json_;

    Result<int> test_one() {
        const Result<FlowPaths> flow = locate_flow(args_.flow);
        if (!flow) return std::unexpected(flow.error());
        if (args_.cases.empty() && !flow->by_name()) return fail("The cases are missing: rudo test " + args_.flow + " <cases.jsonl>");
        const Target target = target_for(*flow);
        const Result<std::vector<Measured>> results = test_target(target);
        if (!results) return std::unexpected(results.error());
        if (results->size() > 1) print_model_comparison(*results);
        return worst_code(*results);
    }

    Result<int> test_project() {
        const Result<ProjectLayout> project = current_project();
        if (!project) return std::unexpected(project.error());
        std::vector<Measured> all;
        std::vector<std::string> without_cases;
        std::error_code ec;
        for (const FlowPaths& flow : project->all_flows()) {
            if (!fs::exists(flow.cases, ec)) {
                without_cases.push_back(flow.name);
                continue;
            }
            if (!all.empty()) print();
            Result<std::vector<Measured>> results = test_target(target_for(flow));
            if (!results) {  // this flow cannot be tested; the others can
                std::fprintf(stderr, "%s\n", results.error().msg.c_str());
                json_.event(error_event(flow.name + ": " + results.error().msg));
                results = std::vector{failed_row(flow.name, results.error())};
            } else if (results->size() > 1) {
                print_model_comparison(*results);
            }
            all.insert(all.end(), results->begin(), results->end());
            if (all.back().stop) break;
        }
        if (all.empty()) return fail("No flow of the project has cases: they go in tests/<flow>.jsonl.");
        if (all.size() > 1 || all.back().row.cases == 0) print_table(all);
        if (!without_cases.empty()) print("\n" + style().dim("Without cases: " + join(without_cases)));
        return worst_code(all);
    }

    Target target_for(const FlowPaths& flow) const {
        Target target{flow, args_.cases.empty() ? flow.cases : from_utf8(args_.cases), from_utf8(args_.out)};
        if (args_.out.empty()) target.measurements = flow.by_name() ? flow.results / "measurements.jsonl" : fs::path("measurements.jsonl");
        return target;
    }

    static Measured failed_row(const std::string& flow, const Error& error) {
        Measured failed;
        failed.row.flow = flow;
        failed.row.note = "could not be tested";
        failed.code = exit_for(error);
        failed.stop = error.fatal;
        return failed;
    }

    static int worst_code(const std::vector<Measured>& results) {
        int code = kExitOk;
        for (const Measured& m : results) {
            if (m.stop) return m.code;
            if (code == kExitOk || m.code == kExitUsage) code = m.code;
        }
        return code;
    }

    // One measurement or, with several models, one with each.
    Result<std::vector<Measured>> test_target(const Target& target) {
        std::vector<Measured> results;
        for (const std::string& model : args_.compares() ? args_.compared_models : std::vector<std::string>{""}) {
            Options options = args_.options;
            if (!model.empty()) options.models[args_.compared_name] = model;
            Result<Measured> measured = measure(target, options);
            if (!measured) return std::unexpected(measured.error());
            results.push_back(std::move(*measured));
            if (results.back().stop) break;
            if (args_.whole_project() && !results.back().row.compared) break;  // the compared name is not in this flow
        }
        return results;
    }

    Result<Measured> measure(const Target& target, Options options) {
        const fs::path recording = recording_for(target.cases);
        const fs::path new_recording = fs::path(recording) += ".new";  // the old one stays until this one is complete
        if (args_.replay) options.engine = "replay:" + to_utf8(recording);
        if (args_.record) {
            if (const Result<void> folder = create_folder_for(recording); !folder) return std::unexpected(folder.error());
            options.trace_file = to_utf8(new_recording);
        }

        Result<LoadedFlow> flow = load_flow(target.flow, options);
        if (!flow) return std::unexpected(flow.error());
        const Program& program = flow->program;
        if (!args_.whole_project()) {
            if (const Result<void> models = check_model_overrides(program, options); !models) return std::unexpected(models.error());
        }
        if (const Result<void> effects = check_effects(program, options.allow_once); !effects) return std::unexpected(effects.error());
        const Result<std::vector<TestCase>> cases = read_cases(from_utf8(shown(target.cases)), program);
        if (!cases) return std::unexpected(cases.error());
        Result<ProgramSetup> programs = prepare_programs(*flow, options);
        if (!programs) return std::unexpected(programs.error());
        Result<EngineSetup> engine = prepare_engine(*flow, options);
        if (!engine) return std::unexpected(engine.error());

        MeasurementMeta meta;
        meta.flow_name = program.name;
        meta.model = models_label(program);
        meta.fingerprint = fingerprint(program_identity(program), engine->engine->kind(), "");
        meta.total_cases = static_cast<int>(cases->size());
        print(style().bold(target.flow.name) + " · " + counted(meta.total_cases, "case", "cases") + " · " + meta.model);
        if (!engine->note.empty()) print(style().dim(engine->note));
        print();
        json_.event({{"event", "start"}, {"flow", program.name}, {"model", meta.model}, {"cases", meta.total_cases}});

        const Evaluation evaluation = evaluate(program, *cases, *engine, *programs);
        Measured measured = conclude(target, evaluation, meta);
        measured.row.compared = args_.compares() && uses_model(program, options.models.at(args_.compared_name));
        if (args_.record) {
            engine->trace.reset();  // closes the file
            if (const Result<void> kept = keep_recording(new_recording, recording, complete(evaluation, meta)); !kept) return std::unexpected(kept.error());
        }
        return measured;
    }

    Evaluation evaluate(const Program& program, const std::vector<TestCase>& cases, const EngineSetup& engine, ProgramSetup& programs) {
        EvaluationOptions options;
        options.exec = &programs.context;
        options.trace = engine.trace.get();
        options.should_stop = stop_requested;
        options.on_case = [&](const CaseResult& c, std::size_t index, std::size_t total) {
            print_case(c, index, total);
            json_.event(case_event(c));
        };
        const InterruptGuard interrupts;
        return run_evaluation(program, cases, *engine.engine, options);
    }

    static bool complete(const Evaluation& ev, const MeasurementMeta& meta) {
        return !ev.interrupted && !ev.error && ev.measured() == meta.total_cases;
    }

    // Tells the result, stores it and decides the exit code.
    Measured conclude(const Target& target, const Evaluation& ev, MeasurementMeta& meta) {
        Measured measured;
        measured.row = row_for(target.flow.name, meta.model, ev);
        if (ev.measured() > 0) {
            print_evaluation_summary(ev, static_cast<std::size_t>(meta.total_cases));
            if (complete(ev, meta) && !args_.compares()) compare_with_previous(target, ev, meta);
            meta.date = now_iso8601();
            measured.line = make_measurement(ev, meta);
            store(target.measurements, measured.line);
            json_.event({{"event", "end"}, {"measurement", *parse(measured.line)}});
        }
        measured.code = exit_code(ev);
        measured.stop = ev.error || ev.interrupted;
        return measured;
    }

    static void compare_with_previous(const Target& target, const Evaluation& ev, const MeasurementMeta& meta) {
        const auto text = read_file(target.measurements);
        const auto previous = text ? last_measurement(*text, meta.flow_name) : std::nullopt;
        if (previous && ev.scorable) print_change(*previous, ev, previous->fingerprint == meta.fingerprint);
    }

    static void store(const fs::path& file, const std::string& line) {
        const bool stored = create_folder_for(file) && prepare_output(file)  // repairs a half-written last line
                            && FileSink(file).write_line(line);
        if (stored) print(style().dim("Measurement stored in " + shown(file)));
        else std::fprintf(stderr, "\nCould not store the measurement in `%s`.\n", to_utf8(file).c_str());
    }

    static Result<void> keep_recording(const fs::path& fresh, const fs::path& recording, bool is_complete) {
        std::error_code ec;
        if (!is_complete) {
            fs::remove(fresh, ec);
            std::fprintf(stderr, "The recording was not stored: the test did not finish.\n");
            return {};
        }
        fs::rename(fresh, recording, ec);
        if (ec) return fail("Cannot write `" + to_utf8(recording) + "`: " + ec.message());
        print(style().dim("Responses recorded in " + shown(recording)));
        return {};
    }

    int exit_code(const Evaluation& ev) const {
        if (ev.error) {
            std::fprintf(stderr, "\n%s\n", ev.error->msg.c_str());
            json_.event(error_event(ev.error->msg));
            return exit_for(*ev.error);
        }
        if (ev.interrupted) {
            std::fprintf(stderr, "\nInterrupted: the measurement is incomplete and cannot be used to compare.\n");
            return kExitInterrupted;
        }
        if (!args_.min_accuracy) return kExitOk;
        if (!ev.scorable && !ev.step_cases) {
            if (args_.whole_project()) return kExitOk;  // the table shows that this flow has no accuracy
            std::fprintf(stderr, "\n--min-acc needs at least one case with `expect`.\n");
            return kExitUsage;
        }
        const bool flow_is_enough = !ev.scorable || reaches_minimum("Accuracy", ev.accuracy());
        const bool steps_are_enough = !ev.step_cases || reaches_minimum("Accuracy of the single-step cases", ev.step_accuracy());
        return flow_is_enough && steps_are_enough ? kExitOk : kExitRejected;
    }

    bool reaches_minimum(const char* what, double accuracy) const {
        if (accuracy >= *args_.min_accuracy) return true;
        std::fprintf(stderr, "\n%s %s below the required minimum (%s).\n", what, percent(accuracy).c_str(), percent(*args_.min_accuracy).c_str());
        return false;
    }

    static void print_table(const std::vector<Measured>& results) {
        std::vector<TableRow> rows;
        for (const Measured& m : results) rows.push_back(m.row);
        print_results_table(rows);
    }

    // The table of the models and each one against the first.
    static void print_model_comparison(const std::vector<Measured>& results) {
        print_table(results);
        const auto read = [](const Measured& m) {
            const auto line = parse(m.line);
            return line ? read_measurement(*line) : std::nullopt;
        };
        const auto first = read(results.front());
        for (std::size_t i = 1; first && i < results.size(); ++i) {
            const auto other = read(results[i]);
            const Result<Comparison> comparison = other ? compare_measurements(*first, *other) : fail("incomplete measurement");
            if (!comparison) continue;  // interrupted or without cases to score: the table is all there is
            print("\n" + style().bold("A = " + results.front().row.model + ", B = " + results[i].row.model));
            print_comparison(*comparison);
        }
    }
};

}  // namespace

int cmd_test(int argc, char** argv) {
    const Result<Args> args = Args::parse(argc, argv, test_spec());
    if (!args) return usage(argv[1], args.error());
    const Result<TestArgs> test_args = parse_test_args(*args);
    if (!test_args) return report(test_args.error());

    const JsonOutput json(test_args->options.json);
    const Result<int> code = TestCommand(*test_args, json).run();
    if (code) return *code;
    json.event(error_event(code.error().msg));
    return report(code.error());
}

}  // namespace rudo::cli
