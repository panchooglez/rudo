#include "runtime/step.hpp"

#include <chrono>

#include "lang/schema.hpp"

namespace rudo {

int estimate_tokens(std::string_view prompt) { return static_cast<int>((prompt.size() + kBytesPerToken - 1) / kBytesPerToken); }

Budget budget_for(const Step& step, std::string_view prompt) { return {estimate_tokens(prompt), step.max_out, step.ctx}; }

void StepOutcome::add(StepOutcome&& later) {
    attempts += later.attempts;
    tokens_in += later.tokens_in;
    tokens_out += later.tokens_out;
    retried |= later.retried;
    used_fallback |= later.used_fallback;
    raw = std::move(later.raw);
    model_used = std::move(later.model_used);
    trace.insert(trace.end(), std::make_move_iterator(later.trace.begin()), std::make_move_iterator(later.trace.end()));
}

std::string check_failure(const Step& step, const Json& response, const Json* scope) {
    if (!step.check) return {};
    Json::Object names = *as_object(&response);
    if (const Json::Object* earlier = as_object(scope)) names.insert(names.end(), earlier->begin(), earlier->end());
    return run_check(*step.check, names).reason;
}

Judgement judge(const Step& step, const Reply& reply, const Json* scope) {
    if (reply.truncated) {
        return {.failure = "The response was cut when it reached the limit of " + std::to_string(step.max_out) + " tokens (max_out) before finishing."};
    }
    Result<Json> response = parse(reply.content);
    if (!response) {
        const Error& e = response.error();
        return {.failure = "The response is not valid JSON: " + e.msg + " (line " + std::to_string(e.line) + ", column " + std::to_string(e.col) + ")."};
    }
    if (const auto bad = validate_response(*response, step.output)) return {.failure = "The response does not follow the schema: " + *bad + "."};
    if (std::string failure = check_failure(step, *response, scope); !failure.empty()) return {.failure = std::move(failure)};
    return {.response = std::move(*response)};
}

std::string retry_prompt(std::string_view original, std::string_view previous_reply, std::string_view failure) {
    std::string p(original);
    p += "\n\n---\nYour previous response was:\n";
    p += previous_reply;
    p += "\n\nIt is not valid. ";
    p += failure;
    p += "\nFix the error and respond again, with only the requested JSON.";
    return p;
}

namespace {

std::string over_budget(const Budget& b) {
    return "the prompt takes about " + std::to_string(b.prompt_tokens) + " tokens (estimated at " + std::to_string(kBytesPerToken) +
           " bytes per token) and the output reserves " + std::to_string(b.max_out) + ": they add up to " + std::to_string(b.needed()) +
           " and ctx is " + std::to_string(b.ctx);
}

// Up to 1 + step.retry calls with `model`, adding to what `out` already has.
// Returns an error only if the engine does not respond: that spends no retries, it stops the program.
Result<void> attempt_model(const Step& step, const std::string& model, Engine& engine, const std::string& original, const Json* scope,
                           StepOutcome& out) {
    using Clock = std::chrono::steady_clock;
    out.model_used = model;
    const Json schema = to_json_schema(step.output);
    std::string prompt = original;

    for (int attempt = 0; attempt <= step.retry; ++attempt) {
        if (const Budget b = budget_for(step, prompt); !b.fits()) {
            if (attempt == 0) {
                out.reason = "It does not fit in the context: " + over_budget(b) + ". Raise ctx or split the text with `over = split(...)`. It was not sent to the model.";
            } else {
                out.reason += " It was not retried: the retry prompt does not fit in the context (" + over_budget(b) + ").";
            }
            return {};
        }

        const auto start = Clock::now();
        Result<Reply> reply = engine.generate({model, prompt, schema, step.ctx, step.max_out, step.temperature});
        if (!reply) {
            reply.error().source = Error::Source::Model;
            return std::unexpected(std::move(reply.error()));
        }
        const double seconds = std::chrono::duration<double>(Clock::now() - start).count();

        out.retried |= out.attempts++ > 0;
        out.tokens_in += reply->tokens_in;
        out.tokens_out += reply->tokens_out;
        out.raw = reply->content;

        Judgement judgement = judge(step, *reply, scope);
        out.trace.push_back({"model", model, prompt, reply->content, "", judgement.ok() ? "ok" : judgement.failure, reply->tokens_in,
                             reply->tokens_out, seconds});
        out.reason = judgement.failure;
        if (judgement.ok()) {
            out.accepted = true;
            out.output = std::move(judgement.response);
            return {};
        }
        prompt = retry_prompt(original, reply->content, judgement.failure);
    }
    return {};
}

}  // namespace

Result<StepOutcome> run_llm_step(const Step& step, Engine& engine, const std::string& prompt, const Json* scope) {
    StepOutcome out;
    if (Result<void> r = attempt_model(step, step.model, engine, prompt, scope, out); !r) return std::unexpected(r.error());
    if (out.accepted || !step.fallback_model || out.attempts == 0) return out;

    const std::string first_reason = out.reason;
    out.used_fallback = true;
    if (Result<void> r = attempt_model(step, *step.fallback_model, engine, prompt, scope, out); !r) return std::unexpected(r.error());
    if (!out.accepted) out.reason = "`" + step.model + "`: " + first_reason + " · `" + *step.fallback_model + "`: " + out.reason;
    return out;
}

}  // namespace rudo
