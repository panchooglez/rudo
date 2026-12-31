// cases.hpp · the cases of `rudo test`: reads a `tests/<flow>.jsonl` and compares a value with the expected one.
//
//   {"id": "i01", "input_file": "inputs/i01.txt", "expect": {"total": 121}}      the whole flow
//   {"id": "i02", "input": "…", "expect_reject": true}                           it must be rejected
//   {"id": "i03", "input": "…"}                                                  no single right answer
//   {"id": "c01", "step": "compute", "given": {"extract.base": 100}, "expect": {"total": 121}}   one step
#pragma once

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/json.hpp"
#include "core/paths.hpp"
#include "lang/program.hpp"

namespace rudo {

// Something an `expect` can score: a field by its name (`total`) or that of a particular step
// (`extract.total`). The name without a step is only valid if no other step has it.
struct ExpectKey {
    std::string key;    // as written in `expect`
    std::string step;   // step it belongs to
    OutputField field;
};

std::vector<ExpectKey> expect_keys(const Program& p);
// Those of a case of a single step: its own fields.
std::vector<ExpectKey> expect_keys(const Step& step);

struct TestCase {
    std::string id;
    std::string input;  // the text to process
    Json::Object expect = {};  // the fields that are scored
    // true = the input has NO valid solution (an invoice that does not add up, unreadable, not an
    // invoice…): the right thing is to reject it. Accepting it is WRONG.
    bool expect_reject = false;
    // false = there is no deterministic answer (a summary, an opinion): it runs and is shown,
    // but does not count for the accuracy.
    bool scored = true;
    // A case of a single step: only that step runs, with these values from the earlier ones.
    std::string step = {};
    Json::Object given = {};

    bool is_single_step() const { return !step.empty(); }
};

// Numbers with a tolerance of 0.01; texts trimmed at both ends; bool and enum exact.
// A list matches if it has the same items in the same order, each with the rule of its type.
bool values_match(const OutputField& field, const Json& expected, const Json& actual);

// Reads the cases, one per line. Checks against the program that each field of `expect` and `given`
// exists and is of the declared type, and that no id is repeated. `read_input` returns the text of a file.
using ReadInputFn = std::function<std::optional<std::string>(const std::string&)>;
Result<std::vector<TestCase>> parse_cases(std::string_view text, const Program& program, const ReadInputFn& read_input);

// The cases of a file. The paths of `input_file` are relative to it, and errors carry its name.
Result<std::vector<TestCase>> read_cases(const fs::path& file, const Program& program);

}  // namespace rudo
