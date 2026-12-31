#include "runtime/journal.hpp"

#include <cstdint>

namespace rudo {

std::unexpected<Error> fail_write() {
    return fail_fatal("Could not write to the output file (disk full or no permission?).", Error::Source::Output);
}

std::string fingerprint(std::string_view a, std::string_view b, std::string_view c) {
    std::uint64_t h = 14695981039346656037ull;
    const auto mix = [&h](std::string_view s) {
        for (const char ch : s) {
            h ^= static_cast<unsigned char>(ch);
            h *= 1099511628211ull;
        }
    };
    constexpr std::string_view separator("\0", 1);
    mix(a);
    mix(separator);
    mix(b);
    mix(separator);
    mix(c);

    std::string out(16, '0');
    for (auto digit = out.rbegin(); digit != out.rend(); ++digit, h >>= 4) *digit = "0123456789abcdef"[h & 15];
    return out;
}

double seconds_rounded(double s) { return rounded(s, 2); }

std::string step_key(std::string_view input, std::string_view step) {
    std::string key(input);
    key += '\0';
    key += step;
    return key;
}

std::string make_step_record(std::string_view input, std::string_view step, const StepEntry& e, double seconds) {
    Json::Object o{{"v", 2}, {"doc", input}, {"step", step}, {"fingerprint", e.fingerprint}, {"status", e.state}, {"attempts", e.attempts}};
    if (e.state == kStateAccepted) o.emplace_back("output", e.output);
    if (e.state == kStateRejected) o.emplace_back("reason", e.reason);
    if (!e.model_used.empty()) o.emplace_back("model", e.model_used);
    if (e.used_fallback) o.emplace_back("fallback", true);
    if (e.retried) o.emplace_back("retried", true);
    o.emplace_back("tokens_in", e.tokens_in);
    o.emplace_back("tokens_out", e.tokens_out);
    o.emplace_back("seconds", seconds_rounded(seconds));
    return dump(o);
}

Journal read_journal(std::string_view contents) {
    Journal journal;
    for_each_json_line(contents, [&](const Json& line) {
        StepEntry e;
        e.fingerprint = string_or(line, "fingerprint", "");
        e.state = string_or(line, "status", "");
        if (e.fingerprint.empty() || (!e.finished() && e.state != kStateStarted)) return;
        e.accepted = e.state == kStateAccepted;

        if (const std::string* id = as_string(get(line, "id"))) {  // the final line of an input
            if (e.finished()) journal.done[*id] = {e.fingerprint, e.accepted};
            return;
        }
        const std::string* input = as_string(get(line, "doc"));
        const std::string* step = as_string(get(line, "step"));
        if (!input || !step) return;
        if (const Json* output = get(line, "output")) e.output = *output;
        e.reason = string_or(line, "reason", "");
        e.attempts = int_or(line, "attempts", 0);
        e.tokens_in = int_or(line, "tokens_in", 0);
        e.tokens_out = int_or(line, "tokens_out", 0);
        e.model_used = string_or(line, "model", "");
        e.used_fallback = bool_or(line, "fallback", false);
        e.retried = bool_or(line, "retried", false);
        journal.steps[step_key(*input, *step)] = std::move(e);
    });
    return journal;
}

}  // namespace rudo
