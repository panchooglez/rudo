// paths.hpp · paths in UTF-8 on every system, and whole files in memory.
//
// On Windows, `path::string()` and the `path(std::string)` constructor use the local code page and
// break accents: everything rudo reads or shows goes through these two functions.
#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace rudo {

namespace fs = std::filesystem;

fs::path from_utf8(std::string_view s);
std::string to_utf8(const fs::path& p);
std::string to_generic_utf8(const fs::path& p);  // with `/` on every system

// The contents of a file; empty if it is a folder or cannot be read.
std::optional<std::string> read_file(const fs::path& path);

}  // namespace rudo
