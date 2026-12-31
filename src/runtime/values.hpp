// values.hpp · how the values of the steps get into prompts, stdin and arguments.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "core/json.hpp"
#include "lang/program.hpp"

namespace rudo {

// A value as text: texts as they are, numbers in their shortest form, a list with one item per line
// (a line break inside an item becomes a space, so how many there are is never ambiguous).
std::string as_text(const Json& v);

// A template with {input} and the references of `scope`, a flat object `{"step.field": …}`.
std::string render(std::string_view text, const std::string& input, const Json& scope);

// The JSON object of `stdin = { … }` or `input = { … }`, on one line.
std::string build_data(const std::vector<DataField>& fields, const std::string& input, const Json& scope);

}  // namespace rudo
