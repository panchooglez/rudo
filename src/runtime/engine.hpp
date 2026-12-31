// engine.hpp · the inference engine as rudo sees it: it is asked for text and returns text.
//
// Nothing here belongs to a particular engine. Each engine (platform/ollama.hpp, the replay of a
// trace in trace.hpp) translates `Request` into its protocol and its response into `Reply`. To add
// another one, implement `Engine` and give it a name in cli/session.cpp.
#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/json.hpp"

namespace rudo {

struct Request {
    std::string model, prompt;
    Json schema;  // JSON Schema the response must follow; null = free response
    int ctx = 4096, max_out = 512;
    double temperature = 0;
};

struct Reply {
    std::string content;
    bool truncated = false;  // it was cut when it reached max_out
    int tokens_in = 0, tokens_out = 0;
};

struct Engine {
    virtual ~Engine() = default;
    // The engine family ("ollama"…). It is part of the fingerprint: changing engines redoes the work.
    virtual std::string_view kind() const = 0;
    // Only fails if there is no way to get a response (engine down, unknown model…).
    virtual Result<Reply> generate(const Request&) = 0;
};

}  // namespace rudo
