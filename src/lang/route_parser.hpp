// route_parser.hpp · reads where execution goes after a step: `next` and `on_reject`.
//
//   next   = target
//          | "match" REF "{" arm { "," arm } [","] "}"        arm = ( STRING | "true" | "false" | "else" ) "->" target
//          | "when" expr "->" target { "when" expr "->" target } "else" "->" target ;
//   target = IDENT | "end" | "reject" STRING ;
#pragma once

#include "lang/syntax.hpp"

namespace rudo {

Target read_target(SyntaxReader& reader);
Route read_route(SyntaxReader& reader);

}  // namespace rudo
