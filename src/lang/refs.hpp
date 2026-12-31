// refs.hpp · references to values: `step.field`, `item`, `item.field`, and alternatives.
//
// `a.total | b.total` is the total of whichever of the two steps ran: it joins again the branches that a
// `match` or an `on_reject` separated.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "core/json.hpp"
#include "lang/lexer.hpp"

namespace rudo {

// The parts of a reference: one, or several separated by `|`.
std::vector<std::string> alternatives(std::string_view ref);

// Are all its parts `step.field` (or `item.field`), with valid names?
bool is_field_reference(std::string_view ref);

// The value of a reference in a flat object `{"step.field": …}`: the first alternative that exists.
const Json* find_ref(const Json& scope, std::string_view ref);
const Json* find_ref(const Json::Object& scope, std::string_view ref);

// Reads a reference that starts at the current identifier. In canonical form: "a.x | b.x".
std::string take_reference(TokenCursor& cursor);

}  // namespace rudo
