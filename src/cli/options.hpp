// options.hpp · the options that several commands share.
#pragma once

#include <optional>
#include <string>

#include "cli/args.hpp"
#include "lang/program.hpp"
#include "runtime/exec.hpp"

namespace rudo::cli {

struct Options {
    std::string engine;       // --engine or RUDO_ENGINE: `ollama[:port]` or `replay:<trace>`
    std::string trace_file;   // --trace: each call with its full prompt
    std::string config_file;  // --config: another rudo.json
    bool allow_once = false;  // --allow-once (test): run steps whose effects cannot be undone
    std::optional<int> seed;  // --seed: another seed for the model
    std::optional<int> model_timeout_sec;  // --model-timeout: it wins over rudo.json
    bool json = false;        // --json: events on stdout, one per line; everything else on stderr
    UncertainPolicy uncertain = UncertainPolicy::Refuse;  // --resume-uncertain
    ModelAliases models;      // --model name=model: it wins over rudo.json
};

// The spec of a command that accepts them, plus its own flags and options.
Args::Spec with_common_options(Args::Spec own);

// Reads them, except `--model`, which `test` accepts several times (see read_model_override).
Result<Options> read_options(const Args& args);

// `small=qwen3:4b` → {"small", "qwen3:4b"}
Result<std::pair<std::string, std::string>> read_model_override(const std::string& text);

}  // namespace rudo::cli
