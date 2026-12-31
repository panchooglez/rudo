// expr_types.hpp · writes an expression back as text and checks its types when the file is loaded,
// so `supplier > 3` is a `doctor` error and not a surprise in the middle of a `run`.
#pragma once

#include <algorithm>
#include <string>
#include <vector>
#include "lang/expr_parse.hpp"

namespace rudo {

// A text in quotes, as it is written in a .flow.
std::string quote(const std::string& s);

// The expression as it would be written, with the fewest parentheses that keep the meaning.
// Used by the retry messages: "The check `…` failed with…".
std::string format_expr(const Expr& e);

enum class ExprType { Number, String, Bool, List };

const char* noun(ExprType t);

struct Variable {
    std::string name;
    std::optional<ExprType> type;  // empty = unknown, and the reason is already reported
};

struct TypeCheck {
    std::vector<Error> errors;       // every problem, with its position
    std::optional<ExprType> type;    // type of the whole expression; empty if it could not be determined
};

// Checks names and types of an expression. `vars` are the fields of `output`.
TypeCheck check_types(const Expr& root, const std::vector<Variable>& vars);

}  // namespace rudo
