// validate.hpp · validation of a whole Program: which references exist and what type they have,
// that the route graph is acyclic and every step reachable, and how much the worst path costs.
//
// Everything is checked at load time, before calling any model or launching any program:
//   - `step.field` can only be used if that step ALWAYS runs before (on every path); `a.x | b.x`, if
//     one of them does;
//   - routes only jump forward: there are no cycles, so the program terminates;
//   - free text from the model or the input cannot reach the arguments of a program (it is passed
//     through stdin);
//   - the worst case of calls per input has a cap.
#pragma once

#include <vector>

#include "lang/program.hpp"

namespace rudo {

// Validates an already parsed program and adds the problems to `diagnostics`. Fills in what the rest of
// rudo needs to know: what each step with `over` publishes, the output of the program and its worst case.
void validate_program(Program& program, std::vector<Diagnostic>& diagnostics);

}  // namespace rudo
