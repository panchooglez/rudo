// exec.hpp · runs an external program step.
//
// An `exec` step turns the output of earlier steps into arguments and stdin for a program of
// rudo.json, runs it and requires its stdout to be a JSON object that complies with the
// `output` of the step (and its `check`), just like the response of a model.
//
// Security, in layers (SECURITY.md):
//   - the .flow only names the program; its path, time and limits come from rudo.json;
//   - arguments travel as a list, never through a shell, and can only be literals or bounded
//     values (enum, number, bool): the free text of an input never reaches argv (validate.hpp);
//   - the binary is verified (sha256) right before launching it;
//   - empty environment, its own working folder, maximum time and output cap (process_*.cpp).
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "project/config.hpp"
#include "runtime/journal.hpp"
#include "runtime/process.hpp"
#include "runtime/step.hpp"

namespace rudo {

// What to do with a `once` step that started in an earlier execution and is not known to have finished.
enum class UncertainPolicy { Refuse, Retry, Skip };

struct ExecContext {
    const ProjectConfig* project = nullptr;
    ProcessRunner* runner = nullptr;
    fs::path workdir_root;  // empty: the temporary folder of the system
    UncertainPolicy uncertain = UncertainPolicy::Refuse;
    int launched = 0;       // launched processes (statistics)
};

// What run_exec_step needs to know about the current step.
struct ExecCall {
    const Step& step;
    ExecContext* ctx;
    const std::string& input;
    const Json& scope;                 // `step.field` of the earlier steps
    LineSink* journal;                 // null: there is no output file
    const std::string& input_id;
    const std::string& fingerprint;
    const StepEntry* prior = nullptr;  // what an earlier execution of this same step left (same fingerprint)
};

// How to launch a program: the binary, or its interpreter with the script in front.
ProcessSpec spec_for(const AllowedProgram& program, std::vector<std::string> args);

// A fresh working directory for one execution; deleted on exit.
class ScratchDir {
public:
    explicit ScratchDir(const fs::path& root = {});
    ~ScratchDir();
    ScratchDir(const ScratchDir&) = delete;
    ScratchDir& operator=(const ScratchDir&) = delete;

    bool ok() const { return ok_; }
    const fs::path& path() const { return path_; }

private:
    fs::path path_;
    bool ok_ = false;
};

// Runs a program step: builds the arguments, launches it (with retries) and judges its output.
Result<StepOutcome> run_exec_step(const ExecCall& call);

}  // namespace rudo
