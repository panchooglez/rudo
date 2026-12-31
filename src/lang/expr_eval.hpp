// expr_eval.hpp · evaluates an already type-checked expression against a JSON response.
#pragma once

#include <cmath>
#include <optional>
#include <string>
#include <variant>
#include <vector>
#include "core/json.hpp"
#include "lang/expr_parse.hpp"
#include "lang/expr_types.hpp"

namespace rudo {

using Value = std::variant<double, std::string, bool>;

std::string show_number(double d);

std::string show_value(const Value& v);

// Names in the expression, without repetition and in order of appearance.
void collect_names(const Expr& e, std::vector<std::string>& out);

// Computes the value of the expression using the fields of `response` (a JSON object).
// Never throws: division by zero and overflows are ordinary errors.
Result<Value> evaluate(const Expr& e, const Json& response);

enum class CheckStatus {
    Passed,
    Failed,   // the rule was evaluated and gave false
    Errored,  // it could not be evaluated (division by zero, missing field…): counts as a failure
};

struct CheckOutcome {
    CheckStatus status = CheckStatus::Passed;
    // Empty if it passed. Otherwise, the sentence for the retry, for example:
    //   The check `abs(base + vat - total) < 0.01` failed with base=100, vat=21, total=212
    std::string reason;

    bool passed() const { return status == CheckStatus::Passed; }
};

// Runs the `check` rule on the model's response.
CheckOutcome run_check(const Expr& check, const Json& response);

}  // namespace rudo
