// explain.hpp · tells in words what happened to an input, step by step (`rudo explain`).
#pragma once

#include <string>
#include <string_view>

#include "core/style.hpp"

namespace rudo {

// From the output file (and the trace, if given). Empty if the input is not in the file.
std::string explain_input(std::string_view output_contents, std::string_view trace_contents, const std::string& id,
                          const Style& style = {});

}  // namespace rudo
