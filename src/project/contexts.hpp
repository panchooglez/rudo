// contexts.hpp · a context: a folder of text files that is prepended to the prompt of a step.
#pragma once

#include <cstddef>
#include <string>

#include "core/error.hpp"
#include "core/paths.hpp"

namespace rudo {

inline constexpr std::size_t kMaxContextBytes = 1u << 20;

// The text of a context folder, ready to be prepended to a prompt. Hidden files are skipped.
Result<std::string> read_context(const std::string& name, const fs::path& folder);

}  // namespace rudo
