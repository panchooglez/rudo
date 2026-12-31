#include "runtime/trace.hpp"

#include "core/jsonl.hpp"
#include "runtime/journal.hpp"

namespace rudo {
namespace {

std::string recorded_key(std::string_view model, std::string_view prompt) { return fingerprint(model, "", prompt); }

}  // namespace

std::string make_trace_line(std::string_view doc, std::string_view step, int call, const AttemptTrace& t) {
    Json::Object o{{"v", 1},           {"doc", doc},         {"step", step},      {"call", call},
                   {"kind", t.kind},   {t.kind, t.target},   {"input", t.input},  {"output", t.output}};
    if (!t.detail.empty()) o.emplace_back("detail", t.detail);
    o.emplace_back("result", t.verdict);
    o.emplace_back("tokens_in", t.tokens_in);
    o.emplace_back("tokens_out", t.tokens_out);
    o.emplace_back("seconds", rounded(t.seconds, 3));
    return dump(o);
}

ReplayEngine::ReplayEngine(std::string_view trace_contents) {
    for_each_json_line(trace_contents, [this](const Json& line) {
        const std::string* model = as_string(get(line, "model"));
        const std::string* input = as_string(get(line, "input"));
        const std::string* output = as_string(get(line, "output"));
        if (string_or(line, "kind", "") != "model" || !model || !input || !output) return;
        recorded_[recorded_key(*model, *input)].push_back(
            {.content = *output, .tokens_in = int_or(line, "tokens_in", 0), .tokens_out = int_or(line, "tokens_out", 0)});
        ++total_;
    });
}

Result<Reply> ReplayEngine::generate(const Request& request) {
    const auto it = recorded_.find(recorded_key(request.model, request.prompt));
    if (it == recorded_.end() || it->second.empty()) {
        return fail_fatal("The trace has no recorded response for this prompt (model `" + request.model +
                          "`): either the prompt changed since it was recorded, or it is requested more times than recorded. "
                          "Record the trace again with the real model.");
    }
    Reply reply = std::move(it->second.front());
    it->second.pop_front();
    return reply;
}

}  // namespace rudo
