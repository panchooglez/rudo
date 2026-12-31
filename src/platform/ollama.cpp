#include "platform/ollama.hpp"

namespace rudo {
namespace {

// Ollama explains its errors in {"error": "…"}; anything else is shown as it came.
std::unexpected<Error> http_failure(const Request& request, const HttpResponse& http) {
    const Result<Json> body = parse(http.body);
    std::string detail = body ? string_or(*body, "error", "") : "";
    if (detail.empty()) detail = http.body.substr(0, 200);
    if (http.status == 404) {
        return fail_fatal("Model `" + request.model + "` does not exist in Ollama. Download it with: ollama pull " + request.model +
                          (detail.empty() ? "" : "  (" + detail + ")"));
    }
    return fail_fatal("Ollama responded HTTP " + std::to_string(http.status) + (detail.empty() ? "." : ": " + detail));
}

}  // namespace

OllamaEngine::OllamaEngine(int port, Timeouts timeouts, int seed) : port_(port), timeouts_(timeouts), seed_(seed) {
    // The seed is part of the fingerprint: changing it does not reuse what was already done.
    if (seed != kSeed) kind_ += " seed " + std::to_string(seed);
}

Result<Reply> OllamaEngine::generate(const Request& request) {
    const Result<HttpResponse> http = http_post(port_, "/api/generate", dump(build_body(request, seed_)), timeouts_);
    if (!http) return std::unexpected(http.error());
    if (http->status != 200) return http_failure(request, *http);
    const Result<Json> body = parse(http->body);
    if (!body) {
        const Error& e = body.error();
        return fail_fatal("The response from Ollama is not valid JSON (" + e.msg + " at " + std::to_string(e.line) + ":" + std::to_string(e.col) + ").");
    }
    return parse_reply(*body);
}

Result<std::vector<std::string>> ollama_models(int port) {
    constexpr Timeouts kQuick{.connect_ms = 3000, .io_ms = 10000};
    const Result<HttpResponse> http = http_get(port, "/api/tags", kQuick);
    if (!http) return std::unexpected(http.error());
    if (http->status != 200) return fail_fatal("Ollama responded HTTP " + std::to_string(http->status) + ".");
    const Result<Json> json = parse(http->body);
    if (!json) return fail_fatal("The response from Ollama is not valid JSON (" + json.error().msg + ").");
    return parse_model_list(*json);
}

}  // namespace rudo
