// cmd_doctor.cpp · `rudo doctor [<flow>...]`: will this work here? Checks what is written (rudo.json, each
// flow and its cases) and what the computer has (Ollama, models, programs and contexts). Without flows,
// the whole project. With --static, only what is written. It runs nothing and writes nothing.
#include <algorithm>
#include <optional>
#include <string>
#include <vector>

#include "cli/commands.hpp"
#include "cli/exit_codes.hpp"
#include "cli/json_output.hpp"
#include "cli/screen.hpp"
#include "cli/session.hpp"
#include "cli/usage.hpp"
#include "core/host.hpp"
#include "core/text.hpp"
#include "core/version.hpp"
#include "eval/cases.hpp"
#include "platform/ollama.hpp"
#include "project/contexts.hpp"
#include "project/programs.hpp"
#include "project/requirements.hpp"

namespace rudo::cli {
namespace {

using Diagnostics = std::vector<Diagnostic>;

bool has_errors(const Diagnostics& diagnostics) {
    return std::any_of(diagnostics.begin(), diagnostics.end(), [](const Diagnostic& d) { return !d.warning; });
}

// "read, price · at most 4 model calls and 1 program call per input"
std::string describe_steps(const Program& p) {
    std::vector<std::string> names;
    for (const Step& s : p.steps) names.push_back(s.name);
    std::string text = join(names) + " · at most " + counted(p.worst_llm_calls, "model call", "model calls");
    if (p.worst_exec_calls) text += " and " + counted(p.worst_exec_calls, "program call", "program calls");
    return text + " per input";
}

class Doctor {
public:
    Doctor(const Options& options, const JsonOutput& json, bool only_files) : options_(options), json_(json), only_files_(only_files) {}

    void check_engine(int port) {
        models_ = ollama_models(port);
        if (*models_) {
            const std::string has = counted(static_cast<long long>((*models_)->size()), "model", "models");
            title(kGood, "Ollama", "responds at 127.0.0.1:" + std::to_string(port) + " and has " + has);
        } else {
            title(kBad, "Ollama", models_->error().msg);
            detail("If you do not have it: https://ollama.com/download");
        }
        json_.event({{"event", "engine"}, {"ready", models_->has_value()}, {"message", *models_ ? "" : models_->error().msg}});
    }

    // What rudo.json declares: it can be read, and its programs and contexts are there.
    void check_project_file(const fs::path& file) {
        Diagnostics problems;
        const auto add = [&](const std::string& msg) { problems.push_back({msg}); };
        const auto text = read_file(file);
        const Result<ProjectConfig> project = text ? parse_project(*text, file) : fail("Cannot open `" + to_utf8(file) + "`.");
        if (!project) {
            add(project.error().msg);
        } else if (!only_files_) {
            for (const auto& [name, program] : project->programs) {
                if (const auto bad = verify_program(program)) add(*bad);
            }
            for (const auto& [name, folder] : project->contexts) {
                if (const auto context = read_context(name, folder); !context) add(context.error().msg);
            }
        }
        std::string has;
        if (project && !project->programs.empty()) has = counted(static_cast<long long>(project->programs.size()), "program", "programs");
        if (project && !project->contexts.empty()) {
            has += (has.empty() ? "" : " and ") + counted(static_cast<long long>(project->contexts.size()), "context", "contexts");
        }
        conclude(kProjectFile, has, file, problems, {});
    }

    // Without a model in any flow, Ollama is not needed.
    void skip_engine() const { title(kGood, "Ollama", "not needed: no flow uses a model"); }

    // `alone`: nobody else has checked the programs and contexts of its rudo.json.
    void check_flow(const FlowPaths& paths, bool alone) {
        Diagnostics diagnostics;
        const Result<LoadedFlow> flow = read_flow(paths, options_, diagnostics);
        if (!flow && diagnostics.empty()) diagnostics.push_back({flow.error().msg});
        std::vector<std::string> missing_models;
        if (flow) {
            check_names(*flow, alone && !only_files_, diagnostics);
            check_cases(*flow, diagnostics);
            missing_models = check_models(flow->program, diagnostics);
        }
        conclude(paths.name, shown(paths.flow), paths.flow, diagnostics, missing_models);
        if (flow && !has_errors(diagnostics)) describe(paths, *flow);
    }

    // Tells how it went and decides the exit code.
    int finish() const {
        const bool no_engine = models_ && !*models_;
        print();
        if (problems_) print(style().red(style().bold(counted(problems_, "problem", "problems") + ".")));
        else if (no_engine) print(style().yellow("The files are right, but Ollama does not respond."));
        else if (only_files_) print(style().green("The files are right.") + " This computer was not checked (--static).");
        else print(style().green("Everything is ready."));
        if (problems_) return kExitUsage;
        return no_engine ? kExitEngine : kExitOk;
    }

private:
    const Options& options_;
    const JsonOutput& json_;
    const bool only_files_;
    std::optional<Result<std::vector<std::string>>> models_;  // those of Ollama, if it was asked
    int problems_ = 0;

    // A thing that was checked: `✓ extract   flows/extract.flow`
    static void title(std::string_view mark, const std::string& name, const std::string& text) {
        const Style& s = style();
        const std::string shown_mark = mark == kGood ? s.green(mark) : mark == kBad ? s.red(mark) : s.yellow(mark);
        print(shown_mark + " " + (text.empty() ? s.bold(name) : s.bold(pad_right(name, 14)) + "  " + s.dim(text)));
    }
    static void detail(const std::string& text) { print("    " + text); }

    static void check_names(const LoadedFlow& flow, bool in_place, Diagnostics& diagnostics) {
        const Program& program = flow.program;
        if (!flow.project) {
            if (used_programs(program).empty() && used_contexts(program).empty()) return;
            // To run it, it is missing; to read the flow, it is not.
            diagnostics.push_back({std::string("cannot find ") + kProjectFile + ", which declares its programs and contexts", 0, 0, !in_place});
            return;
        }
        for (const std::string& problem : in_place ? project_problems(program, *flow.project) : undeclared_names(program, *flow.project)) {
            diagnostics.push_back({problem});
        }
        if (!in_place) return;
        for (const std::string& name : used_contexts(program)) {
            const auto it = flow.project->contexts.find(name);
            if (it == flow.project->contexts.end()) continue;  // already among the problems
            if (const Result<std::string> context = read_context(name, it->second); !context) diagnostics.push_back({context.error().msg});
        }
    }

    static void check_cases(const LoadedFlow& flow, Diagnostics& diagnostics) {
        std::error_code ec;
        if (flow.paths.cases.empty() || !fs::exists(flow.paths.cases, ec)) return;
        if (const auto cases = read_cases(from_utf8(shown(flow.paths.cases)), flow.program); !cases) diagnostics.push_back({cases.error().msg});
    }

    std::vector<std::string> check_models(const Program& program, Diagnostics& diagnostics) const {
        std::vector<std::string> missing;
        if (!models_ || !*models_) return missing;
        for (const std::string& model : used_models(program)) {
            if (has_model(**models_, model)) continue;
            missing.push_back(model);
            diagnostics.push_back({"missing model `" + model + "`. Download it with: ollama pull " + model});
        }
        return missing;
    }

    void conclude(const std::string& name, const std::string& text, const fs::path& file, const Diagnostics& diagnostics,
                  const std::vector<std::string>& missing_models) {
        title(has_errors(diagnostics) ? kBad : diagnostics.empty() ? kGood : kWarn, name, text);
        Json::Array items;
        for (const Diagnostic& d : diagnostics) {
            problems_ += !d.warning;
            const std::string where = d.line ? shown(file) + ":" + std::to_string(d.line) + ":" + std::to_string(d.col) + ": " : "";
            detail(style().dim(where) + (d.warning ? style().yellow("warning: ") : "") + d.msg);
            items.push_back(Json::Object{{"line", d.line}, {"column", d.col}, {"warning", d.warning}, {"message", d.msg}});
        }
        Json::Array models;
        for (const std::string& model : missing_models) models.push_back(model);
        json_.event({{"event", "check"}, {"file", to_utf8(file)}, {"ready", !has_errors(diagnostics)}, {"diagnostics", std::move(items)}, {"missing_models", std::move(models)}});
    }

    static void describe(const FlowPaths& paths, const LoadedFlow& flow) {
        const Program& program = flow.program;
        const InputHelp input = input_help(paths.by_name() ? paths.name : shown(paths.flow), program, paths.inputs);
        const auto line = [](std::string_view what, const std::string& text) {
            if (!text.empty()) detail(style().dim(pad_right(what, 10)) + text);
        };
        line("input", input.what);
        line("steps", describe_steps(program));
        line("models", join(used_models(program)));
        line("programs", join(used_programs(program)));
        line("contexts", join(used_contexts(program)));
        line("try", style().cyan(input.example));
    }
};

// Does any of these flows call a model? One that cannot be read counts: it is not known.
bool need_a_model(const std::vector<FlowPaths>& flows, const Options& options) {
    return flows.empty() || std::any_of(flows.begin(), flows.end(), [&](const FlowPaths& paths) {
        Diagnostics diagnostics;
        const Result<LoadedFlow> flow = read_flow(paths, options, diagnostics);
        return !flow || !used_models(flow->program).empty();
    });
}

Result<int> diagnose(const Args& args, const Options& options, const JsonOutput& json) {
    const bool only_files = args.has("--static");
    const std::optional<int> port = ollama_port(options.engine);
    if (!only_files && !port) return fail("doctor checks an Ollama (`ollama[:port]`), not `" + options.engine + "`. To check only the files, use --static.");

    std::vector<FlowPaths> flows;
    std::optional<fs::path> project_file;
    if (args.positional().empty()) {
        const Result<ProjectLayout> project = current_project();
        if (project) {
            flows = project->all_flows();
            project_file = project->root() / kProjectFile;
        } else if (only_files) {
            return std::unexpected(project.error());  // there is nothing to check
        }
    }
    for (const std::string& name : args.positional()) {
        const Result<FlowPaths> flow = locate_flow(name);
        if (!flow) return std::unexpected(flow.error());
        flows.push_back(*flow);
    }

    print(style().bold("rudo " + std::string(rudo_version())) + " (" + kPlatform + " " + kArchitecture + ")\n");
    Doctor doctor(options, json, only_files);
    if (!only_files) {
        if (need_a_model(flows, options)) doctor.check_engine(*port);
        else doctor.skip_engine();
    }
    if (project_file) doctor.check_project_file(*project_file);
    for (const FlowPaths& flow : flows) doctor.check_flow(flow, !project_file);
    return doctor.finish();
}

}  // namespace

int cmd_doctor(int argc, char** argv) {
    constexpr std::size_t kNoLimit = 10000;
    const Result<Args> args = Args::parse(argc, argv, {.flags = {"--static", "--json"}, .options = {"--engine", "--config"}, .max_positional = kNoLimit});
    if (!args) return usage(argv[1], args.error());
    const Result<Options> options = read_options(*args);
    if (!options) return report(options.error());

    const JsonOutput json(options->json);
    const Result<int> code = diagnose(*args, *options, json);
    if (code) return *code;
    json.event(error_event(code.error().msg));
    return report(code.error());
}

}  // namespace rudo::cli
