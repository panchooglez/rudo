#include "cli/session.hpp"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <iterator>

#include "cli/screen.hpp"
#include "core/text.hpp"
#include "lang/parser.hpp"
#include "platform/ollama.hpp"
#include "project/contexts.hpp"
#include "project/programs.hpp"
#include "project/requirements.hpp"
#include "runtime/formats.hpp"
#include "runtime/trace.hpp"

namespace rudo::cli {
namespace {

fs::path folder_of(const fs::path& file) { return file.has_parent_path() ? file.parent_path() : fs::path("."); }

bool asks_nothing_of_the_project(const Program& program) { return used_programs(program).empty() && used_contexts(program).empty(); }

Result<void> pin_missing_fingerprints(ProjectConfig& project, const std::vector<std::string>& programs) {
    const std::optional<std::string> text = read_file(project.file);
    const std::optional<std::string> updated = text ? pin_programs(project, *text, programs) : std::nullopt;
    if (!updated) return {};
    if (const Result<void> written = write_file(project.file, *updated); !written) return written;
    std::fprintf(stderr, "Program fingerprints stored in %s\n", shown(project.file).c_str());
    return {};
}

Result<void> read_contexts(Program& program, const ProjectConfig& project) {
    std::map<std::string, std::string> texts;
    for (const std::string& name : used_contexts(program)) {
        Result<std::string> text = read_context(name, project.contexts.at(name));
        if (!text) return std::unexpected(text.error());
        texts[name] = std::move(*text);
    }
    for_each_step(program, [&](Step& s) {
        if (!s.context.empty()) s.context_text = texts.at(s.context);
    });
    return {};
}

// How long a call to the model can take: --model-timeout, rudo.json or the default.
Timeouts model_timeouts(const LoadedFlow& flow, const Options& options) {
    const int in_project = flow.project ? flow.project->model_timeout_sec : kDefaultModelTimeoutSec;
    Timeouts timeouts;
    timeouts.io_ms = options.model_timeout_sec.value_or(in_project) * 1000;
    return timeouts;
}

Result<std::unique_ptr<ReplayEngine>> open_recording(const std::string& file) {
    const auto text = read_file(from_utf8(file));
    if (!text) return fail("There is no recording in `" + shown(from_utf8(file)) + "`. Create it with `rudo test --record`, or with `--trace` in `rudo run`.");
    auto engine = std::make_unique<ReplayEngine>(*text);
    if (engine->recorded_count() == 0) return fail("The trace `" + file + "` has no recorded model response.");
    return engine;
}

}  // namespace

Result<ProjectLayout> current_project() {
    std::error_code ec;
    const auto file = find_project_file(fs::current_path(ec));
    if (!file) return fail(std::string("There is no ") + kProjectFile + " in this folder or its parents. Create a project with: rudo new <folder>");
    return ProjectLayout(file->parent_path());
}

Result<FlowPaths> locate_flow(const std::string& argument) {
    const fs::path path = from_utf8(argument);
    std::error_code ec;
    if (path.extension() == ".flow" || fs::is_regular_file(path, ec)) {
        FlowPaths paths;
        paths.name = to_utf8(path.stem());
        paths.flow = path;
        return paths;
    }
    const Result<ProjectLayout> project = current_project();
    if (!project) return fail("`" + argument + "` is not a .flow file. " + project.error().msg);
    const FlowPaths paths = project->flow(argument);
    if (fs::is_regular_file(paths.flow, ec)) return paths;
    std::string names;
    for (const FlowPaths& flow : project->all_flows()) names += (names.empty() ? "" : ", ") + flow.name;
    return fail("The project has no flow `" + argument + "` (available: " + (names.empty() ? "none" : names) + ").");
}

Result<std::optional<ProjectConfig>> read_project(const fs::path& flow, const Options& options) {
    const std::optional<fs::path> file = options.config_file.empty() ? find_project_file(folder_of(flow)) : from_utf8(options.config_file);
    if (!file) return std::nullopt;
    const auto text = read_file(*file);
    if (!text) return fail("Cannot open `" + to_utf8(*file) + "`.");
    Result<ProjectConfig> project = parse_project(*text, *file);
    if (!project) return std::unexpected(project.error());
    return std::move(*project);
}

Result<LoadedFlow> read_flow(const FlowPaths& paths, const Options& options, std::vector<Diagnostic>& diagnostics) {
    LoadedFlow flow;
    flow.paths = paths;
    const std::string shown = to_utf8(paths.flow);
    const auto text = read_file(paths.flow);
    if (!text) return fail("Cannot open `" + shown + "`.");
    Result<std::optional<ProjectConfig>> project = read_project(paths.flow, options);
    if (!project) return std::unexpected(project.error());
    flow.project = std::move(*project);

    LoadOptions load;
    load.models = options.models;
    if (flow.project) load.models.insert(flow.project->models.begin(), flow.project->models.end());  // --model wins
    load.read_flow = [folder = folder_of(paths.flow)](const std::string& name) { return read_file(folder / from_utf8(name + ".flow")); };
    LoadedProgram loaded = load_program(*text, load);
    diagnostics = std::move(loaded.diagnostics);
    if (!loaded.program) return fail("`" + shown + "` is not valid.");
    flow.program = std::move(*loaded.program);
    return flow;
}

Result<LoadedFlow> load_flow(const FlowPaths& paths, const Options& options) {
    std::vector<Diagnostic> diagnostics;
    Result<LoadedFlow> flow = read_flow(paths, options, diagnostics);
    print_diagnostics(paths.flow, diagnostics);
    return flow;
}

Result<void> check_model_overrides(const Program& program, const Options& options) {
    const std::vector<std::string> models = used_models(program);
    for (const auto& [name, model] : options.models) {
        if (std::find(models.begin(), models.end(), model) == models.end()) {
            return fail("No step uses the model `" + name + "` that --model replaces (the flow uses: " + join(models) + ").");
        }
    }
    return {};
}

int print_diagnostics(const fs::path& file, const std::vector<Diagnostic>& diagnostics) {
    int warnings = 0;
    for (const Diagnostic& d : diagnostics) {
        const std::string position = d.line ? ":" + std::to_string(d.line) + ":" + std::to_string(d.col) : "";
        std::fprintf(stderr, "%s%s: %s%s\n", to_utf8(file).c_str(), position.c_str(), d.warning ? "warning: " : "", d.msg.c_str());
        warnings += d.warning;
    }
    return warnings;
}

Result<ProgramSetup> prepare_programs(LoadedFlow& flow, const Options& options) {
    if (asks_nothing_of_the_project(flow.program)) return ProgramSetup{};
    if (!flow.project) {
        return fail(std::string("Cannot find ") + kProjectFile +
                    " (it is looked up next to the .flow and in the parent folders). Create it or give one with --config.");
    }
    ProjectConfig& project = *flow.project;
    if (const auto problems = project_problems(flow.program, project); !problems.empty()) {
        std::string all;
        for (const std::string& problem : problems) all += (all.empty() ? "" : "\n") + problem;
        return fail(all);
    }
    if (const Result<void> pinned = pin_missing_fingerprints(project, used_programs(flow.program)); !pinned) return std::unexpected(pinned.error());
    for_each_step(flow.program, [&](Step& s) {
        if (!s.exec.empty()) s.exec_sha256 = project.programs.at(s.exec).sha256;
    });
    if (const Result<void> read = read_contexts(flow.program, project); !read) return std::unexpected(read.error());

    ProgramSetup setup;
    setup.runner = make_native_runner();
    setup.context.project = &project;
    setup.context.runner = setup.runner.get();
    setup.context.uncertain = options.uncertain;
    return setup;
}

std::optional<int> ollama_port(const std::string& engine) {
    constexpr std::string_view kPrefix = "ollama:";
    if (engine == "ollama") return kOllamaPort;
    if (!engine.starts_with(kPrefix)) return std::nullopt;
    const std::string_view text = std::string_view(engine).substr(kPrefix.size());
    int port = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), port);
    if (error != std::errc() || end != text.data() + text.size() || port < 1 || port > 65535) return std::nullopt;
    return port;
}

Result<EngineSetup> prepare_engine(const LoadedFlow& flow, const Options& options) {
    constexpr std::string_view kReplay = "replay:";
    EngineSetup setup;
    if (const auto port = ollama_port(options.engine)) {
        setup.engine = std::make_unique<OllamaEngine>(*port, model_timeouts(flow, options), options.seed.value_or(kSeed));  // always on 127.0.0.1
    } else if (options.engine.starts_with(kReplay) && options.engine.size() > kReplay.size()) {
        const std::string file = options.engine.substr(kReplay.size());
        if (options.trace_file == file) return fail("Cannot record the trace over the one being replayed.");
        Result<std::unique_ptr<ReplayEngine>> recording = open_recording(file);
        if (!recording) return std::unexpected(recording.error());
        setup.note = "replaying " + std::to_string((*recording)->recorded_count()) + " responses from " + file + " (no model)";
        setup.engine = std::move(*recording);
    } else {
        return fail("Invalid engine `" + options.engine + "`. Engines: ollama[:port], replay:<trace>.");
    }
    if (options.trace_file.empty()) return setup;

    const fs::path trace = from_utf8(options.trace_file);
    if (const Result<void> emptied = write_file(trace, ""); !emptied) return std::unexpected(emptied.error());  // the trace is that of THIS run
    setup.trace = std::make_unique<FileSink>(trace);
    return setup;
}

Result<std::unique_ptr<Source>> open_source(const std::string& input, const LoadedFlow& flow, ProgramSetup& programs) {
    std::unique_ptr<Source> files;
    if (input == "-") {
        std::string text((std::istreambuf_iterator<char>(std::cin)), std::istreambuf_iterator<char>());
        files = std::make_unique<MemorySource>(std::vector<Input>{{"stdin", std::move(text)}});
    } else {
        Result<std::unique_ptr<Source>> source = FileSource::open(from_utf8(input));
        if (!source) return source;
        files = std::move(*source);
    }
    const Program& program = flow.program;
    if (program.input_format == "exec") {  // the program gets the bytes of the file: it may not be a text
        return std::make_unique<SplitSource>(std::move(files), program_splitter(flow.project->programs.at(program.input_program), *programs.runner));
    }
    files = std::make_unique<TextSource>(std::move(files));
    Splitter split = program.takes_fields() ? object_splitter(program.input_fields) : splitter_for(program.input_format);
    if (!split) return files;
    return std::make_unique<SplitSource>(std::move(files), std::move(split));
}

Result<void> write_file(const fs::path& path, const std::string& contents) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << contents;
    out.close();
    if (!out) return fail("Cannot write to `" + to_utf8(path) + "`.");
    return {};
}

Result<void> create_folder_for(const fs::path& file) {
    std::error_code ec;
    if (file.has_parent_path()) fs::create_directories(file.parent_path(), ec);
    if (ec) return fail("Cannot create the folder `" + to_utf8(file.parent_path()) + "`: " + ec.message());
    return {};
}

}  // namespace rudo::cli
