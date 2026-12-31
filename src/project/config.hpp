// config.hpp · the project file, `rudo.json`.
//
//   {
//     "name": "invoices",  "version": "1.0.0",  "rudo": ">=0.6",
//     "models":   { "small": "qwen3:4b-instruct" },  "model_timeout": 600,
//     "programs": { "rates": { "path": "programs/rates" },
//                   "clean": { "path": "programs/clean.py", "timeout": 10 } },
//     "contexts": { "rules": "contexts/rules" }
//   }
//
// It is the ONLY thing that decides what a flow can run: the .flow just gives a name.
// Every key is optional and every path is relative to this file (docs/projects.md).
#pragma once

#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/error.hpp"
#include "core/paths.hpp"
#include "lang/program.hpp"

namespace rudo {

inline constexpr const char* kProjectFile = "rudo.json";
inline constexpr std::size_t kDefaultExecOutput = 1u << 20;
inline constexpr std::size_t kMaxExecOutput = 16u << 20;
inline constexpr int kDefaultMemoryMb = 512;
inline constexpr int kMinMemoryMb = 16;
inline constexpr int kMaxMemoryMb = 65536;
inline constexpr int kDefaultModelTimeoutSec = 300;
inline constexpr int kMaxModelTimeoutSec = 86400;

// A program that flows may launch by its name.
struct AllowedProgram {
    std::string name;
    fs::path path;                         // on Windows ".exe" may be omitted
    std::vector<std::string> interpreter;  // how to launch a script; empty = binary
    std::string sha256;                    // the one for this platform; empty = not pinned yet
    int timeout_sec = kDefaultExecTimeoutSec;
    int memory_mb = kDefaultMemoryMb;
    std::size_t max_output = kDefaultExecOutput;
    std::vector<int> ok_exit{0};
    std::vector<std::string> env;          // variables it inherits

    bool is_script() const { return !interpreter.empty(); }
};

struct ProjectConfig {
    fs::path file;
    std::string name, version;
    ModelAliases models;
    int model_timeout_sec = kDefaultModelTimeoutSec;
    std::map<std::string, AllowedProgram> programs;
    std::map<std::string, fs::path> contexts;

    fs::path root() const { return file.has_parent_path() ? file.parent_path() : fs::path("."); }
};

// Reads the text of a `rudo.json`. Errors carry the name of the file.
Result<ProjectConfig> parse_project(std::string_view text, const fs::path& file);

// Looks for rudo.json in `start` and its parent folders (the first one found wins).
std::optional<fs::path> find_project_file(fs::path start);

}  // namespace rudo
