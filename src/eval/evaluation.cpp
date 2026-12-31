#include "eval/evaluation.hpp"

#include <algorithm>
#include <chrono>

namespace rudo {
namespace {

using Clock = std::chrono::steady_clock;

std::string shown(const Json* value) { return value ? dump(*value) : "(missing)"; }

class Evaluator {
public:
    Evaluator(const Program& p, Engine& engine, const EvaluationOptions& options) : p_(p), engine_(engine), options_(options), keys_(expect_keys(p)) {
        env_.exec = options.exec;
        env_.trace = options.trace;
        for (const Step& s : p.steps) evaluation_.steps.push_back({s.name});
    }

    Evaluation run(const std::vector<TestCase>& cases) {
        for (const TestCase& c : cases) {
            if (options_.should_stop && options_.should_stop()) {
                evaluation_.interrupted = true;
                break;
            }
            const auto start = Clock::now();
            const Result<ProgramResult> result = execute(c);
            if (!result) {
                evaluation_.error = result.error();
                break;
            }
            add(c, *result, std::chrono::duration<double>(Clock::now() - start).count());
            if (options_.on_case) options_.on_case(evaluation_.cases.back(), evaluation_.cases.size(), cases.size());
        }
        if (p_.step_count() == 1) evaluation_.steps.clear();
        return std::move(evaluation_);
    }

private:
    const Program& p_;
    Engine& engine_;
    const EvaluationOptions& options_;
    const std::vector<ExpectKey> keys_;
    RunEnv env_;
    Evaluation evaluation_;

    Result<ProgramResult> execute(const TestCase& c) {
        const Input input{c.id, c.input};
        if (c.is_single_step()) return run_single_step(p_, p_.index_of(c.step), c.given, engine_, input, env_);
        return run_input(p_, engine_, input, env_);
    }

    void add(const TestCase& c, const ProgramResult& result, double seconds) {
        CaseResult judged;
        judged.id = c.id;
        judged.step = c.step;
        judged.scored = c.scored;
        judged.attempts = result.attempts();
        judged.clean = result.clean;
        judged.path = result.path();
        judged.seconds = seconds;
        if (!c.scored) judge_unscored(result, judged);
        else if (c.expect_reject) judge_expected_rejection(result, judged);
        else judge_expected_fields(c, result, judged);

        evaluation_.tokens_in += result.tokens_in;
        evaluation_.tokens_out += result.tokens_out;
        evaluation_.seconds += seconds;
        evaluation_.max_case_seconds = std::max(evaluation_.max_case_seconds, seconds);
        if (c.is_single_step()) {
            ++evaluation_.step_cases;
            if (judged.outcome == Outcome::Correct) ++evaluation_.step_cases_correct;
        } else {
            count(judged);
            count_steps(result);
            if (result.accepted) count_fields(c, judged);
        }
        evaluation_.cases.push_back(std::move(judged));
    }

    // --- judging a case ---

    static void judge_unscored(const ProgramResult& result, CaseResult& judged) {
        judged.outcome = result.accepted ? Outcome::Unscored : Outcome::Rejected;
        judged.reason = result.reason;
        if (result.accepted) judged.output = dump(result.output);
    }

    static void judge_expected_rejection(const ProgramResult& result, CaseResult& judged) {
        judged.outcome = result.accepted ? Outcome::Wrong : Outcome::Correct;
        judged.reason = result.reason;
        if (!result.accepted) return;
        judged.origin_step = kOriginInput;
        judged.mismatches.push_back({kOriginInput, "should have been rejected", dump(result.output)});
    }

    void judge_expected_fields(const TestCase& c, const ProgramResult& result, CaseResult& judged) {
        const std::vector<ExpectKey> keys = c.is_single_step() ? expect_keys(p_.step(p_.index_of(c.step))) : keys_;
        std::size_t first_wrong = result.steps.size();  // position in the path of the first step with a wrong output
        std::string not_run;                            // a step with an expected field that did not run
        for (const auto& [name, expected] : c.expect) {
            const auto key = std::find_if(keys.begin(), keys.end(), [&](const ExpectKey& k) { return k.key == name; });
            const auto record = std::find_if(result.steps.begin(), result.steps.end(),
                                             [&](const StepRecord& s) { return s.name == key->step && s.accepted; });
            const bool ran = record != result.steps.end();
            const Json* got = ran ? get(record->output, key->field.name) : nullptr;
            const bool right = got && values_match(key->field, expected, *got);
            if (ran && !c.is_single_step()) count_scored_field(key->step, right, result.accepted);
            if (right) continue;
            judged.mismatches.push_back({name, shown(&expected), shown(got)});
            if (ran) first_wrong = std::min(first_wrong, static_cast<std::size_t>(record - result.steps.begin()));
            else if (not_run.empty()) not_run = key->step + " (it did not run)";
        }
        if (!result.accepted) {
            judged.outcome = Outcome::Rejected;
            judged.reason = result.reason;
            judged.mismatches.clear();
        } else if (judged.mismatches.empty()) {
            judged.outcome = Outcome::Correct;
        } else {
            judged.outcome = Outcome::Wrong;
            judged.origin_step = first_wrong < result.steps.size() ? result.steps[first_wrong].name : not_run;
        }
    }

    // --- counting ---

    void count(const CaseResult& judged) {
        if (judged.scored) ++evaluation_.scorable;
        switch (judged.outcome) {
            case Outcome::Correct:
                ++evaluation_.correct;
                if (judged.clean) ++evaluation_.correct_first;
                if (!judged.reason.empty()) ++evaluation_.correct_rejections;
                break;
            case Outcome::Rejected: ++evaluation_.rejected; break;
            case Outcome::Wrong: ++evaluation_.wrong; break;
            case Outcome::Unscored: ++evaluation_.unscored; break;
        }
    }

    StepStat& stat_of(const std::string& step) { return evaluation_.steps[static_cast<std::size_t>(p_.index_of(step))]; }

    void count_steps(const ProgramResult& result) {
        for (const StepRecord& record : result.steps) {
            StepStat& stat = stat_of(record.name);
            ++stat.reached;
            ++(record.accepted ? stat.accepted : stat.rejected);
        }
    }

    void count_scored_field(const std::string& step, bool right, bool input_accepted) {
        StepStat& stat = stat_of(step);
        ++stat.scored;
        ++(right ? stat.correct : input_accepted ? stat.wrong_reached_end : stat.wrong_caught_later);
    }

    void count_fields(const TestCase& c, const CaseResult& judged) {
        for (const auto& [name, expected] : c.expect) {
            FieldTally& tally = evaluation_.by_field[name];
            ++tally.accepted;
            const bool wrong = std::any_of(judged.mismatches.begin(), judged.mismatches.end(), [&](const FieldMismatch& m) { return m.field == name; });
            if (!wrong) ++tally.correct;
        }
    }
};

}  // namespace

const char* outcome_name(Outcome o) {
    switch (o) {
        case Outcome::Correct: return "correct";
        case Outcome::Rejected: return "rejected";
        case Outcome::Wrong: return "wrong";
        case Outcome::Unscored: return "unscored";
    }
    return "?";
}

Evaluation run_evaluation(const Program& p, const std::vector<TestCase>& cases, Engine& engine, const EvaluationOptions& options) {
    return Evaluator(p, engine, options).run(cases);
}

}  // namespace rudo
