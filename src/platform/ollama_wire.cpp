#include "platform/ollama_wire.hpp"

#include <algorithm>

namespace rudo {

Json build_body(const Request& r, int seed) {
    // No hidden reasoning: it spends the output budget of the step. It goes through /api/generate because
    // /api/chat does not respect `think: false` when there is also a `format`.
    Json::Object body{{"model", r.model}, {"prompt", r.prompt}, {"stream", false}, {"think", false}};
    if (!r.schema.is_null()) body.emplace_back("format", r.schema);
    body.emplace_back("options", Json::Object{{"temperature", r.temperature}, {"seed", seed}, {"num_ctx", r.ctx}, {"num_predict", r.max_out}});
    return body;
}

Result<Reply> parse_reply(const Json& j) {
    if (const std::string* error = as_string(get(j, "error"))) return fail_fatal("Ollama returned an error: " + *error);
    const std::string* content = as_string(get(j, "response"));
    if (!content) return fail_fatal("The response from Ollama lacks the `response` field.");
    // Ollama omits some counters (e.g. if the prompt was cached): missing ones are 0.
    return Reply{.content = *content,
                 .truncated = string_or(j, "done_reason", "") == "length",
                 .tokens_in = int_or(j, "prompt_eval_count", 0),
                 .tokens_out = int_or(j, "eval_count", 0)};
}

Result<std::vector<std::string>> parse_model_list(const Json& j) {
    const Json::Array* models = as_array(get(j, "models"));
    if (!models) return fail_fatal("The response from Ollama lacks the list of models.");
    std::vector<std::string> names;
    for (const Json& model : *models) {
        if (const std::string* name = as_string(get(model, "name"))) names.push_back(*name);
    }
    return names;
}

bool has_model(const std::vector<std::string>& installed, std::string model) {
    const std::size_t slash = model.rfind('/');
    if (model.find(':', slash == std::string::npos ? 0 : slash) == std::string::npos) model += ":latest";
    return std::find(installed.begin(), installed.end(), model) != installed.end();
}

}  // namespace rudo
