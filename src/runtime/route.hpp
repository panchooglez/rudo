// route.hpp · where execution goes after an accepted step (`next`, `match`, `when`).
//
// No disk, network or model: it only looks at the program and the values already computed.
#pragma once

#include <string>

#include "core/json.hpp"
#include "lang/program.hpp"

namespace rudo {

// A target resolved at run time.
struct Next {
    enum class Kind { Step, End, Reject } kind = Kind::End;
    int index = -1;
    std::string reason;
};

Next to_next(const Program& p, const Target& t);

// Decides where execution goes after step `i` was accepted. `values` has its own fields and those of the
// earlier steps as `step.field`. The error says why the route could not be evaluated (a division by zero
// in a `when`, for example).
Result<Next> decide_route(const Program& p, int i, const Json& values);

}  // namespace rudo
