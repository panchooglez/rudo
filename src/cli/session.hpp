// session.hpp · what is prepared BEFORE spending a single call: the flow, what it asks of rudo.json,
// the engine and the source of inputs.
//
// It is the only place that knows the concrete implementations: a new engine or source is
// registered here and nowhere else. Every problem is an Error whose message is meant to be read.
#pragma once

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "cli/options.hpp"
#include "platform/files.hpp"
#include "project/config.hpp"
#include "project/layout.hpp"
#include "runtime/engine.hpp"
#include "runtime/exec.hpp"
#include "runtime/process.hpp"
#include "runtime/source.hpp"

namespace rudo::cli {

// The project of the current folder (or of a parent of it).
Result<ProjectLayout> current_project();

// The flow a person names: `invoices.flow` is a file; `extract` is flows/extract.flow of the project.
Result<FlowPaths> locate_flow(const std::string& argument);

// Reads the rudo.json that applies to a flow: the one of --config or the first one found from its folder
// upwards. Empty if there is none.
Result<std::optional<ProjectConfig>> read_project(const fs::path& flow, const Options& options);

// A flow ready to run, with the rudo.json that applies to it.
struct LoadedFlow {
    FlowPaths paths;
    Program program;
    std::optional<ProjectConfig> project;
};

// Reads a flow and the ones it calls, without printing anything. `diagnostics` gets errors and warnings.
Result<LoadedFlow> read_flow(const FlowPaths& paths, const Options& options, std::vector<Diagnostic>& diagnostics);
// The same, printing the diagnostics the way a compiler would.
Result<LoadedFlow> load_flow(const FlowPaths& paths, const Options& options);
// Every `--model name=…` must be used by some step: a typo would measure or run another model.
Result<void> check_model_overrides(const Program& program, const Options& options);
int print_diagnostics(const fs::path& file, const std::vector<Diagnostic>& diagnostics);  // returns how many are warnings

// What program steps need. The flow must outlive it and stay in its place.
struct ProgramSetup {
    std::unique_ptr<ProcessRunner> runner;
    ExecContext context;
};
// Verifies the programs, pins the missing fingerprints and reads the contexts into the flow.
Result<ProgramSetup> prepare_programs(LoadedFlow& flow, const Options& options);

struct EngineSetup {
    std::unique_ptr<Engine> engine;
    std::unique_ptr<FileSink> trace;
    std::string note;  // something worth saying before starting
};
Result<EngineSetup> prepare_engine(const LoadedFlow& flow, const Options& options);
// The port of an `ollama[:port]`; empty if the engine is another one or the port is not valid.
std::optional<int> ollama_port(const std::string& engine);

// The source of inputs: a folder, a file or `-` (stdin), divided according to `input = …`.
Result<std::unique_ptr<Source>> open_source(const std::string& input, const LoadedFlow& flow, ProgramSetup& programs);

// Replaces the contents of a file.
Result<void> write_file(const fs::path& path, const std::string& contents);

// Creates the folder of a file that is going to be written.
Result<void> create_folder_for(const fs::path& file);

}  // namespace rudo::cli
