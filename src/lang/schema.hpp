// schema.hpp · from `output` to JSON Schema (what the engine is asked for) and the check that the
// response complies with it: the engine is not trusted to respect it.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "core/json.hpp"
#include "lang/program.hpp"

namespace rudo {

// { supplier: string, status: enum("a","b") } →
// {"type":"object","properties":{…},"required":[all],"additionalProperties":false}
Json to_json_schema(const std::vector<OutputField>& fields);

// Checks that the response is an object with every field, of the declared type, and nothing else.
// Returns nothing if it is valid; otherwise EVERY problem, so the retry can fix them all at once.
std::optional<std::string> validate_response(const Json& response, const std::vector<OutputField>& fields);

}  // namespace rudo
