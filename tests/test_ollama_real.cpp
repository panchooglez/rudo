// Integration test against the REAL Ollama of this machine.
//
// It is not part of `ctest`: it needs Ollama running and the model downloaded, and
// takes a few seconds. Run it by hand:
//
//     ./build/test_ollama_real
//
// Model: qwen3:4b-instruct, or the one in the RUDO_MODEL variable.
// If Ollama is not running or the model is missing, it says so and exits with code 0
// without testing anything (it is not a failure of the code).
#include <cstdlib>
#include <string>

#include "minitest.hpp"
#include "platform/ollama.hpp"

using namespace rudo;

namespace {

std::string model_name() {
    const char* m = std::getenv("RUDO_MODEL");
    return m && *m ? m : "qwen3:4b-instruct";
}

bool contains(const std::string& s, std::string_view part) { return s.find(part) != std::string::npos; }

Request request(std::string prompt, int max_out = 64) {
    Request r;
    r.model = model_name();
    r.prompt = std::move(prompt);
    r.max_out = max_out;
    return r;
}

Timeouts slow() { return Timeouts{3000, 120000}; }  // the first call loads the model

// Is Ollama running and does it have the model? Returns "" if all is well, or the reason.
std::string unavailable_reason() {
    auto raw = exchange(11434, "GET /api/tags HTTP/1.0\r\nHost: 127.0.0.1:11434\r\nConnection: close\r\n\r\n",
                        Timeouts{1000, 5000});
    if (!raw) return raw.error().msg;
    auto http = parse_http_response(*raw);
    if (!http || http->status != 200) return "Ollama answered something unexpected at /api/tags.";
    auto json = parse(http->body);
    if (!json) return "/api/tags did not return JSON.";
    const auto* models = get(*json, "models") ? std::get_if<Json::Array>(&get(*json, "models")->v) : nullptr;
    if (models) {
        for (const Json& m : *models) {
            const std::string* name = as_string(get(m, "name"));
            if (name && *name == model_name()) return "";
        }
    }
    return "model `" + model_name() + "` is not downloaded (ollama pull " + model_name() + ").";
}

}  // namespace

TEST(free_response) {
    auto r = OllamaEngine(11434, slow()).generate(request("Answer only with the word: ready"));
    CHECK(r.has_value());
    if (!r) {
        std::printf("    %s\n", r.error().msg.c_str());
        return;
    }
    CHECK(!r->content.empty());
    CHECK(!r->truncated);
    CHECK(r->tokens_in > 0);
    CHECK(r->tokens_out > 0);
}

TEST(the_schema_forces_valid_json) {
    Request req = request("The invoice adds up to 121 euros in total. Return the total.", 64);
    auto schema = parse(R"({"type":"object","properties":{"total":{"type":"number"}},"required":["total"]})");
    CHECK(schema.has_value());
    if (schema) req.schema = *schema;

    auto r = OllamaEngine(11434, slow()).generate(req);
    CHECK(r.has_value());
    if (!r) return;
    auto json = parse(r->content);
    CHECK(json.has_value());
    if (json) CHECK(as_number(get(*json, "total")) != nullptr);
    if (!json) std::printf("    response: %s\n", r->content.c_str());
}

TEST(same_request_same_response) {
    // temperature 0 + fixed seed: it must be deterministic.
    const Request req = request("Name three colors, separated by commas.", 32);
    OllamaEngine client(11434, slow());
    auto a = client.generate(req);
    auto b = client.generate(req);
    CHECK(a.has_value() && b.has_value());
    if (a && b) CHECK_EQ(a->content, b->content);
}

TEST(a_low_output_limit_gives_done_reason_length) {
    // What rudo must treat as a "cut response".
    auto r = OllamaEngine(11434, slow()).generate(request("Count from one to fifty, in words.", 3));
    CHECK(r.has_value());
    if (r) {
        CHECK(r->truncated);
        CHECK(r->tokens_out <= 4);
    }
}

TEST(accents_and_emoji_travel_untouched) {
    auto r = OllamaEngine(11434, slow()).generate(request("Repeat exactly this word and nothing else: canción", 16));
    CHECK(r.has_value());
    if (r) {
        CHECK(contains(r->content, "canción"));
        if (!contains(r->content, "canción")) std::printf("    response: %s\n", r->content.c_str());
    }
}

TEST(an_unknown_model_gives_a_clear_fatal_error) {
    Request req = request("hello");
    req.model = "model-that-does-not-exist:1b";
    auto r = OllamaEngine(11434, slow()).generate(req);
    CHECK(!r.has_value());
    if (!r) {
        CHECK(r.error().fatal);
        CHECK(contains(r.error().msg, "ollama pull model-that-does-not-exist:1b"));
    }
}

int main() {
    const std::string why = unavailable_reason();
    if (!why.empty()) {
        std::printf("SKIPPED: not tested against a real Ollama: %s\n", why.c_str());
        return 0;
    }
    std::printf("Real Ollama, model %s\n\n", model_name().c_str());
    return minitest::run_all();
}
