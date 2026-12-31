// parser.hpp · reads a .flow file; validate.hpp checks that it makes sense.
//
//   file      = "flow" IDENT { flowfield } step { step } ;
//   flowfield = "input" "=" format | "text" IDENT "=" STRING | "type" IDENT "=" type ;
//   step      = "step" IDENT { field } ;
//   field     = IDENT "=" value ;
//
// `load_program` returns every problem it finds, with line and column:
//   - a syntax error stops the reading (going on would mean guessing);
//   - semantic errors (a missing field, a reference that does not exist, a prompt without
//     data, a graph with cycles…) are all collected.
// Warnings do not prevent the file from being used.
//
// Everything is checked at load time (names, types, routes, limits): a `doctor` error is
// always better than a surprise in the middle of a `run`.
#pragma once

#include <functional>
#include <optional>
#include <string>
#include <string_view>

#include "lang/program.hpp"

namespace rudo {

// What a flow may need from outside its own file.
struct LoadOptions {
    ModelAliases models;
    // The text of another flow, for the steps that call it (`flow = "name"`). Empty: there is none.
    std::function<std::optional<std::string>(const std::string& name)> read_flow;
};

// Reads and validates a program, and the flows it calls. Returns every problem, sorted by position;
// `program` is empty if any of them is more than a warning.
LoadedProgram load_program(std::string_view text, const LoadOptions& options = {});

}  // namespace rudo
