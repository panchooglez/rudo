// ollama_wire.hpp · the Ollama protocol (/api/generate): from Request to JSON and from JSON to Reply. No network.
#pragma once

#include <algorithm>
#include <string>
#include <vector>

#include "runtime/engine.hpp"

namespace rudo {

// Default seed. It is fixed: the same input must give the same output. In a step with
// `temperature` above 0, another seed (`--seed`) gives another version, also repeatable.
inline constexpr int kSeed = 42;

Json build_body(const Request& r, int seed = kSeed);

// Ollama omits some counters (e.g. if the prompt was cached): missing ones are 0.
Result<Reply> parse_reply(const Json& j);

// The downloaded models, from the response of /api/tags.
Result<std::vector<std::string>> parse_model_list(const Json& j);

// Is `model` among the downloaded ones? Without a tag, Ollama understands `:latest`.
bool has_model(const std::vector<std::string>& installed, std::string model);

}  // namespace rudo
