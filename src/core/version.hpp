// version.hpp · the version of rudo and the comparison a project asks for (`"rudo": ">=0.6"`).
#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace rudo {

std::string_view rudo_version();  // "1.2.3"

// Why `version` does not meet `requirement` (">=0.4" or ">=0.4.2"), or nothing if it does.
std::optional<std::string> version_problem(std::string_view requirement, std::string_view version = rudo_version());

}  // namespace rudo
