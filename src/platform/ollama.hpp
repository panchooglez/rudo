// ollama.hpp · the Ollama engine, at 127.0.0.1.
#pragma once

#include <string>
#include <vector>

#include "platform/net.hpp"
#include "platform/ollama_wire.hpp"

namespace rudo {

inline constexpr int kOllamaPort = 11434;

class OllamaEngine : public Engine {
public:
    explicit OllamaEngine(int port = kOllamaPort, Timeouts timeouts = {}, int seed = kSeed);

    std::string_view kind() const override { return kind_; }
    Result<Reply> generate(const Request& request) override;

private:
    int port_;
    Timeouts timeouts_;
    int seed_;
    std::string kind_ = "ollama";
};

// The models Ollama has downloaded. It loads none of them.
Result<std::vector<std::string>> ollama_models(int port);

}  // namespace rudo
