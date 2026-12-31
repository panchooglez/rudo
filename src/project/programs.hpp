// programs.hpp · the files behind the programs of rudo.json: that they exist and have not changed.
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "project/config.hpp"

namespace rudo {

// SHA-256 of a file; empty if it cannot be read. With `as_text`, `\r` is ignored: a script has the same
// fingerprint with Windows or Unix line endings.
std::optional<std::string> sha256_of_file(const fs::path& path, bool as_text = false);

// The path of an interpreter: as is if it includes a folder; otherwise it is looked up in the PATH.
std::optional<fs::path> find_executable(const std::string& name);

// Why this program cannot run now (it is missing, its interpreter is, or it has changed), or nothing.
std::optional<std::string> verify_program(const AllowedProgram& program);

// Writes the missing fingerprints of `names` into the text of rudo.json. Returns the new text, or nothing
// if none was missing. It also stores them in `config`, to require them from now on.
std::optional<std::string> pin_programs(ProjectConfig& config, std::string_view text, const std::vector<std::string>& names);

// The same for one program, even if it already had a fingerprint: accepts the file as it is now.
std::optional<std::string> repin_program(ProjectConfig& config, std::string_view text, const std::string& name);

}  // namespace rudo
