// support.hpp · shortcuts for the tests over the rudo API: one-step flows and in-memory batches.
#pragma once

#include <chrono>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "doubles.hpp"
#include "eval/comparison.hpp"
#include "eval/evaluation.hpp"
#include "eval/measurements.hpp"
#include "lang/parser.hpp"
#include "project/contexts.hpp"
#include "project/programs.hpp"
#include "project/requirements.hpp"
#include "runtime/batch.hpp"
#include "runtime/run.hpp"
#include "runtime/values.hpp"

namespace rudo {

// A flow with a single step, with the step at hand.
struct OneStep {
    Program program;
    std::string name;
    Step step;
};

struct LoadedStep {
    std::optional<OneStep> flow;
    std::vector<Diagnostic> diagnostics;
    bool ok() const { return flow.has_value(); }
};

inline LoadedStep load_step(std::string_view text) {
    LoadedProgram loaded = load_program(text);
    LoadedStep out;
    out.diagnostics = std::move(loaded.diagnostics);
    if (loaded.program) {
        const Step first = loaded.program->steps[0];
        const std::string name = loaded.program->name;
        out.flow = OneStep{std::move(*loaded.program), name, first};
    }
    return out;
}

inline bool contains(const std::string& s, std::string_view part) { return s.find(part) != std::string::npos; }

// A field of a type, without a name.
inline OutputField field_of(FieldType type) {
    OutputField field;
    field.type = type;
    return field;
}

// The output file, in memory.
struct VectorSink : LineSink {
    std::vector<std::string> lines;
    int fail_after = -1;  // after how many lines it starts to fail (-1 = never)

    bool write_line(const std::string& line) override {
        if (fail_after >= 0 && static_cast<int>(lines.size()) >= fail_after) return false;
        lines.push_back(line);
        return true;
    }
    std::string contents() const {
        std::string all;
        for (const std::string& line : lines) all += line + "\n";
        return all;
    }
};

// Temporary directory, deleted on exit.
struct TempDir {
    fs::path path = fs::temp_directory_path() / ("rudo_test_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));

    TempDir() { fs::create_directories(path); }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;

    fs::path write(const std::string& name, const std::string& content) const {
        const fs::path file = path / name;
        fs::create_directories(file.parent_path());
        std::ofstream(file, std::ios::binary) << content;
        return file;
    }
};

// A model step over a text.
inline Result<StepOutcome> process(const Step& step, Engine& engine, std::string_view text) {
    return run_llm_step(step, engine, render(step.prompt, std::string(text), Json(Json::Object{})));
}

inline DoneMap read_done(std::string_view contents) { return read_journal(contents).done; }
inline StepDoneMap read_steps(std::string_view contents) { return read_journal(contents).steps; }

// A batch over in-memory inputs.
inline BatchSummary batch(const Program& p, const std::vector<Input>& inputs, Engine& engine, const DoneMap& done, const StepDoneMap& steps,
                          LineSink& sink, ExecContext* exec = nullptr, const std::function<void(const RunEvent&)>& on_event = {},
                          const StopFn& should_stop = {}, LineSink* trace = nullptr) {
    MemorySource source(inputs);
    return run_batch(p, source, engine, Journal{done, steps}, sink, {exec, on_event, should_stop, trace, {}});
}

inline BatchSummary batch(const OneStep& f, const std::vector<Input>& inputs, Engine& engine, const DoneMap& done, LineSink& sink,
                          const std::function<void(const RunEvent&)>& on_event = {}, const StopFn& should_stop = {}) {
    return batch(f.program, inputs, engine, done, StepDoneMap{}, sink, nullptr, on_event, should_stop);
}

inline Evaluation measure(const OneStep& f, const std::vector<TestCase>& cases, Engine& engine, const StopFn& should_stop = {}) {
    EvaluationOptions options;
    options.should_stop = should_stop;
    return run_evaluation(f.program, cases, engine, options);
}

}  // namespace rudo
