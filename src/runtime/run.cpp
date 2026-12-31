#include "runtime/run.hpp"

#include <algorithm>
#include <chrono>
#include <optional>

#include "core/text.hpp"
#include "lang/refs.hpp"
#include "lang/schema.hpp"
#include "lang/split.hpp"
#include "runtime/route.hpp"
#include "runtime/trace.hpp"
#include "runtime/values.hpp"

namespace rudo {
namespace {

using Clock = std::chrono::steady_clock;

double seconds_since(Clock::time_point start) { return std::chrono::duration<double>(Clock::now() - start).count(); }

// The text of each step in the file: from its `step` line to the one before the next `step`.
std::vector<std::string> step_texts(const Program& p) {
    const std::vector<std::string_view> lines = split_lines(p.text);
    std::vector<std::string> texts;
    for (int i = 0; i < p.step_count(); ++i) {
        const std::size_t from = static_cast<std::size_t>(std::max(1, p.step(i).kw_line) - 1);
        const std::size_t to = i + 1 < p.step_count() ? static_cast<std::size_t>(p.step(i + 1).kw_line - 1) : lines.size();
        std::string text;
        for (std::size_t line = from; line < std::min(to, lines.size()); ++line) text += std::string(lines[line]) + '\n';
        texts.push_back(std::move(text));
    }
    return texts;
}

// Processes ONE input. One instance per input.
class InputRun {
public:
    InputRun(const Program& p, Engine& engine, const Input& input, const RunEnv& env, Json::Object scope = {})
        : p_(p), engine_(engine), input_(input), env_(env), texts_(step_texts(p)),
          previous_fingerprint_(fingerprint("", engine.kind(), input.text)), once_fingerprints_{previous_fingerprint_},
          input_problem_(input.problem), scope_(std::move(scope)) {
        if (!env.caller.empty()) once_fingerprints_.insert(once_fingerprints_.begin(), env.caller);
        if (p.takes_fields() && input_problem_.empty()) read_fields();
    }

    Result<ProgramResult> run() {
        if (!input_problem_.empty()) {
            result_.reason = "the input is not valid: " + input_problem_;
            return std::move(result_);
        }
        for (int current = 0;;) {
            const Result<Next> next = run_step(current);
            if (!next) return std::unexpected(next.error());
            if (next->kind == Next::Kind::Reject) return std::move(result_);
            if (next->kind == Next::Kind::End) return finish_accepted();
            current = next->index;  // always a later step: validation guarantees it
        }
    }

    Result<ProgramResult> run_only(int index) {
        const Result<StepRecord> record = execute(index);
        if (!record) return std::unexpected(record.error());
        if (!record->accepted) reject_at(p_.step(index), record->reason);
        result_.steps.push_back(*record);
        return record->accepted ? finish_accepted() : std::move(result_);
    }

private:
    const Program& p_;
    Engine& engine_;
    const Input& input_;
    const RunEnv& env_;
    const std::vector<std::string> texts_;
    std::string previous_fingerprint_;
    std::vector<std::string> once_fingerprints_;  // those of a step with `effects = once` (see step_fingerprint)
    std::string input_problem_;
    Json::Object scope_;  // `step.field` of the accepted steps of the path; also `input` and `input.field` if the flow declares them
    ProgramResult result_;

    // The input of a flow with `input = { … }`: an object with those fields.
    void read_fields() {
        const Result<Json> json = parse(input_.text);
        if (!json) {
            input_problem_ = "it must be a JSON object (" + json.error().msg + ")";
        } else if (const auto problem = validate_response(*json, p_.input_fields)) {
            input_problem_ = *problem;
        } else {
            scope_.emplace_back("input", *json);
            for (const auto& [name, value] : fields_of(*json)) scope_.emplace_back("input." + name, value);
        }
    }

    // Runs a step (or takes it from the output file) and decides where to go. In a rejection, the
    // result already has the reason.
    Result<Next> run_step(int index) {
        const Step& s = p_.step(index);
        Result<StepRecord> record = execute(index);
        if (!record) return std::unexpected(record.error());

        if (!record->accepted) {
            const std::string reason = record->reason;
            result_.steps.push_back(std::move(*record));
            if (!s.on_reject) return reject_at(s, reason);
            return follow(s, to_next(p_, *s.on_reject));
        }
        // Routes see the fields of the step itself and those of the earlier ones as `step.field`.
        Json::Object values = fields_of(record->output);
        values.insert(values.end(), scope_.begin(), scope_.end());
        for (const auto& [name, value] : fields_of(record->output)) scope_.emplace_back(s.name + "." + name, value);
        result_.steps.push_back(std::move(*record));
        const Result<Next> next = decide_route(p_, index, values);
        return next ? follow(s, *next) : reject_at(s, next.error().msg);
    }

    Next follow(const Step& s, const Next& next) {
        if (next.kind == Next::Kind::Reject) result_.reason = "rejected by the route of `" + s.name + "`: " + next.reason;
        return next;
    }

    Next reject_at(const Step& s, const std::string& reason) {
        result_.reason = "step `" + s.name + "`: " + reason;
        result_.rejected_step = s.name;
        return {Next::Kind::Reject, -1, reason};
    }

    static const Json::Object& fields_of(const Json& output) {
        static const Json::Object kNone;
        const Json::Object* fields = as_object(&output);
        return fields ? *fields : kNone;
    }

    // --- one step ---

    Result<StepRecord> execute(int index) {
        const Step& s = p_.step(index);
        StepRecord record;
        record.name = s.name;
        record.fingerprint = step_fingerprint(index);

        if (!s.has_over()) notify(index, StepProgress::State::Started);
        if (!reuse(s, record)) {
            const auto start = Clock::now();
            if (const Result<void> ran = s.has_over() ? run_over(index, record) : run_once(s, record, scope_); !ran) return std::unexpected(ran.error());
            record.seconds = seconds_since(start);
            write_trace(s, record);
            if (const Result<void> stored = write_journal(s, record); !stored) return std::unexpected(stored.error());
        }
        notify(index, record.accepted ? StepProgress::State::Accepted : StepProgress::State::Rejected, 0, 0, record.seconds);
        result_.tokens_in += record.tokens_in;
        result_.tokens_out += record.tokens_out;
        return record;
    }

    // It depends on the step, on everything it uses from outside and on the previous fingerprint.
    //
    // A step with `effects = once` ignores the files of the programs and whatever they changed: correcting
    // one must not repeat a payment. So in a called flow it depends on the step that called it, not on the
    // input it got from it; that of the input is still accepted, because rudo 0.8.1 and earlier wrote it.
    std::string step_fingerprint(int index) {
        const Step& s = p_.step(index);
        const std::string& text = texts_[static_cast<std::size_t>(index)];
        previous_fingerprint_ = fingerprint(text, step_identity(s), previous_fingerprint_);
        for (std::string& once : once_fingerprints_) once = fingerprint(text, step_identity(s, ProgramFiles::Ignore), once);
        return s.effects == Effects::Once ? once_fingerprints_.front() : previous_fingerprint_;
    }

    void notify(int index, StepProgress::State state, std::size_t item = 0, std::size_t items = 0, double seconds = 0) const {
        if (!env_.on_step) return;
        env_.on_step({state, input_.id, p_.step(index).name, index + 1, p_.step_count(), static_cast<int>(item), static_cast<int>(items), seconds});
    }

    // The record of this step in the output file, if it exists and has the same fingerprint.
    const StepEntry* earlier_entry(const Step& s, const std::string& expected) const {
        if (!env_.steps_done) return nullptr;
        const auto it = env_.steps_done->find(step_key(input_.id, s.name));
        if (it == env_.steps_done->end()) return nullptr;
        const std::string& found = it->second.fingerprint;
        const bool same = s.effects == Effects::Once ? std::ranges::contains(once_fingerprints_, found) : found == expected;
        return same ? &it->second : nullptr;
    }

    // Resuming: a finished step (accepted or rejected) with the same fingerprint is not redone.
    bool reuse(const Step& s, StepRecord& record) const {
        const StepEntry* entry = earlier_entry(s, record.fingerprint);
        if (!entry || !entry->finished()) return false;
        static_cast<StepOutcome&>(record) = *entry;
        record.reused = true;
        return true;
    }

    // One execution of the step: a model, a program or another flow. `item` tells apart those of an `over`.
    Result<void> run_once(const Step& s, StepRecord& record, const Json::Object& values, std::size_t item = 0) {
        if (result_.calls >= kMaxCallsPerInput) {
            record.reason = "exceeded the maximum of " + std::to_string(kMaxCallsPerInput) + " calls per input";
            return {};
        }
        const Json scope = values;  // the conditions and the programs take it as JSON
        Result<StepOutcome> outcome = [&]() -> Result<StepOutcome> {
            switch (s.kind) {
                case StepKind::Exec:
                    return run_exec_step({s, env_.exec, input_.text, scope, env_.journal, input_.id, record.fingerprint, earlier_entry(s, record.fingerprint)});
                case StepKind::Flow: return call_flow(s, scope, item);
                case StepKind::Llm: break;
            }
            return run_llm_step(s, engine_, s.context_text + render(s.prompt, input_.text, scope), &scope);
        }();
        if (!outcome) return std::unexpected(outcome.error());
        static_cast<StepOutcome&>(record) = std::move(*outcome);
        result_.calls += record.attempts;
        return {};
    }

    // Runs the called flow with an input of its own, "<input>/<step>": its steps are recorded and
    // resumed like any other. Its response is the output of this step.
    Result<StepOutcome> call_flow(const Step& s, const Json& scope, std::size_t item) {
        const Input input{input_.id + "/" + s.name + (item ? "#" + std::to_string(item) : ""), 
                          s.data.empty() ? render(s.flow_input, input_.text, scope) : build_data(s.data, input_.text, scope)};
        RunEnv env = env_;
        env.on_step = {};
        env.caller = once_fingerprints_.front();
        Result<ProgramResult> called = InputRun(*s.called, engine_, input, env).run();
        if (!called) return std::unexpected(called.error());

        StepOutcome out;
        out.attempts = called->attempts();
        out.tokens_in = called->tokens_in;
        out.tokens_out = called->tokens_out;
        out.retried = !called->clean;
        out.reason = called->reason;
        if (!called->steps.empty()) out.raw = called->steps.back().raw;
        if (!called->accepted) return out;

        Json::Object fields;  // only what it always gives: the rest depends on the path it took
        for (const OutputField& f : s.output) {
            if (const Json* value = get(called->output, f.name)) fields.emplace_back(f.name, *value);
        }
        out.output = std::move(fields);
        out.reason = check_failure(s, out.output, &scope);
        out.accepted = out.reason.empty();
        return out;
    }

    // --- `over` ---

    // The step runs once per item (with {item}) and what it publishes are lists. If one item is
    // rejected, the whole step is rejected: half a list is not a result.
    Result<void> run_over(int index, StepRecord& record) {
        const Step& s = p_.step(index);
        const Result<Json::Array> items = items_of(s);
        if (!items) {
            record.reason = items.error().msg;
            return {};
        }
        std::vector<Json::Array> columns(s.output.size());
        for (std::size_t k = 0; k < items->size(); ++k) {
            notify(index, StepProgress::State::Started, k + 1, items->size());
            StepRecord one;
            one.fingerprint = record.fingerprint;
            if (Result<void> ran = run_once(s, one, with_item((*items)[k]), k + 1); !ran) return ran;
            if (!one.accepted) {
                record.reason = "item " + std::to_string(k + 1) + " of " + std::to_string(items->size()) + ": " + one.reason;
                record.add(std::move(one));
                return {};
            }
            for (std::size_t f = 0; f < s.output.size(); ++f) {
                const Json* value = get(one.output, s.output[f].name);
                columns[f].push_back(value ? *value : Json{});
            }
            record.add(std::move(one));
        }
        Json::Object lists;
        for (std::size_t f = 0; f < s.output.size(); ++f) lists.emplace_back(s.output[f].name, std::move(columns[f]));
        record.output = std::move(lists);
        record.accepted = true;
        return {};
    }

    // The scope with `item` and, if it is an object, each `item.field`.
    Json::Object with_item(const Json& item) const {
        Json::Object values = scope_;
        values.emplace_back("item", item);
        for (const auto& [name, value] : fields_of(item)) values.emplace_back("item." + name, value);
        return values;
    }

    // What a step with `over` goes through. The error is the reason to reject the step.
    Result<Json::Array> items_of(const Step& s) const {
        if (s.split_bytes > 0) return chunks_of(s);
        if (s.over.find('.') == std::string::npos) return items_of_step(s.over);
        const Json::Array* items = as_array(find_ref(scope_, s.over));
        if (!items) return fail("`" + s.over + "` is not a list");
        return *items;
    }

    // The lists published by another step with `over`, as one object per item.
    Json::Array items_of_step(const std::string& name) const {
        Json::Array items;
        for (const OutputField& f : p_.step(p_.index_of(name)).output) {
            const Json::Array* column = as_array(get(scope_, name + "." + f.name));
            if (!column) continue;
            items.resize(std::max(items.size(), column->size()), Json::Object{});
            for (std::size_t k = 0; k < column->size(); ++k) std::get<Json::Object>(items[k].v).emplace_back(f.name, (*column)[k]);
        }
        return items;
    }

    Result<Json::Array> chunks_of(const Step& s) const {
        const std::string* text = s.over == "input" ? &input_.text : as_string(find_ref(scope_, s.over));
        if (!text) return fail("`" + s.over + "` is not a text");
        const std::vector<std::string> chunks = split_text(*text, static_cast<std::size_t>(s.split_bytes));
        if (chunks.size() > static_cast<std::size_t>(s.split_max)) {
            return fail("the text gives " + std::to_string(chunks.size()) + " chunks of up to " + std::to_string(s.split_bytes) +
                        " bytes and the maximum is " + std::to_string(s.split_max) + ": it is not processed halfway");
        }
        return Json::Array(chunks.begin(), chunks.end());
    }

    // --- recording ---

    void write_trace(const Step& s, const StepRecord& record) const {
        if (!env_.trace) return;
        int call = 0;
        for (const AttemptTrace& t : record.trace) {
            if (!env_.trace->write_line(make_trace_line(input_.id, s.name, ++call, t))) return;
        }
    }

    // Stored NOW: if the run is interrupted here, the step is not redone. The only step of a flow
    // with one model call is not worth it, unless another flow called it: the line of the input says the same.
    Result<void> write_journal(const Step& s, const StepRecord& record) const {
        const bool is_the_whole_input = p_.step_count() == 1 && s.kind == StepKind::Llm && env_.caller.empty();
        if (!env_.journal || is_the_whole_input) return {};
        StepEntry entry;
        static_cast<StepOutcome&>(entry) = record;
        entry.fingerprint = record.fingerprint;
        entry.state = final_state(record.accepted);
        if (env_.journal->write_line(make_step_record(input_.id, s.name, entry, record.seconds))) return {};
        return fail_write();
    }

    // --- finishing ---

    // The response is the union of the outputs of the accepted steps: if two have a field with the
    // same name, the last one wins. "Clean" = nothing was retried or rescued.
    ProgramResult finish_accepted() {
        result_.accepted = true;
        result_.clean = true;
        Json::Object response;
        for (const StepRecord& step : result_.steps) {
            result_.clean &= step.accepted && !step.retried && !step.used_fallback;
            if (!step.accepted) continue;
            for (const auto& [name, value] : fields_of(step.output)) set(response, name, value);
        }
        result_.output = std::move(response);
        return std::move(result_);
    }
};

}  // namespace

int ProgramResult::attempts() const {
    int n = 0;
    for (const StepRecord& s : steps) n += s.attempts;
    return n;
}

std::string ProgramResult::path() const {
    std::vector<std::string> names;
    for (const StepRecord& s : steps) names.push_back(s.name);
    return join(names, " → ");
}

Result<ProgramResult> run_input(const Program& p, Engine& engine, const Input& input, const RunEnv& env) {
    return InputRun(p, engine, input, env).run();
}

Result<ProgramResult> run_single_step(const Program& p, int step, const Json::Object& given, Engine& engine, const Input& input, const RunEnv& env) {
    return InputRun(p, engine, input, env, given).run_only(step);
}

}  // namespace rudo
