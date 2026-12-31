#include "cli/options.hpp"

#include <charconv>
#include <cstdlib>

namespace rudo::cli {
namespace {

// A number without a sign; nothing if the text is anything else.
std::optional<int> whole_number(const std::string& text) {
    int number = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), number);
    if (error != std::errc() || end != text.data() + text.size() || number < 0) return std::nullopt;
    return number;
}

}  // namespace

Args::Spec with_common_options(Args::Spec own) {
    own.flags.insert(own.flags.end(), {"--json", "--allow-once"});
    own.options.insert(own.options.end(), {"--config", "--engine", "--trace", "--seed", "--model-timeout", "--resume-uncertain", "--model"});
    return own;
}

Result<Options> read_options(const Args& args) {
    Options o;
    o.json = args.has("--json");
    o.allow_once = args.has("--allow-once");
    o.config_file = args.value("--config");
    o.trace_file = args.value("--trace");
    const char* const from_environment = std::getenv("RUDO_ENGINE");
    o.engine = args.value("--engine", from_environment && *from_environment ? from_environment : "ollama");

    if (args.has("--seed")) {
        o.seed = whole_number(args.value("--seed"));
        if (!o.seed) return fail("--seed expects a non-negative integer, not `" + args.value("--seed") + "`.");
    }
    if (args.has("--model-timeout")) {
        o.model_timeout_sec = whole_number(args.value("--model-timeout"));
        if (!o.model_timeout_sec || *o.model_timeout_sec < 1 || *o.model_timeout_sec > kMaxModelTimeoutSec) {
            return fail("--model-timeout expects the seconds a call to the model can take, between 1 and " + std::to_string(kMaxModelTimeoutSec) + ", not `" +
                        args.value("--model-timeout") + "`.");
        }
    }
    if (args.has("--resume-uncertain")) {
        const std::string policy = args.value("--resume-uncertain");
        if (policy == "retry") o.uncertain = UncertainPolicy::Retry;
        else if (policy == "skip") o.uncertain = UncertainPolicy::Skip;
        else return fail("--resume-uncertain accepts `retry` or `skip`, not `" + policy + "`.");
    }
    return o;
}

Result<std::pair<std::string, std::string>> read_model_override(const std::string& text) {
    const std::size_t equals = text.find('=');
    if (equals == std::string::npos || equals == 0 || equals + 1 == text.size()) {
        return fail("--model expects `name=model`, such as small=qwen3:4b-instruct, not `" + text + "`.");
    }
    return std::pair(text.substr(0, equals), text.substr(equals + 1));
}

}  // namespace rudo::cli
