#include "cli/reports.hpp"

#include <algorithm>
#include <format>

#include "cli/screen.hpp"
#include "core/text.hpp"

namespace rudo::cli {
namespace {

constexpr std::size_t kIdWidth = 22;
const std::string kIndent = "      ";

// "[ 3/12]": the index aligned with the total.
std::string progress_tag(std::size_t index, std::size_t total) {
    if (total == 0) return "[" + pad_left(std::to_string(index), 3) + "]";
    const std::string all = std::to_string(total);
    return "[" + pad_left(std::to_string(index), all.size()) + "/" + all + "]";
}

// The start of the line of an input or a case: `✓ [ 3/12] march.txt   `. The mark comes with its colour.
std::string line_start(const std::string& mark, std::size_t index, std::size_t total, const std::string& id) {
    return mark + " " + style().dim(progress_tag(index, total)) + " " + pad_right(id, kIdWidth) + "  ";
}

// The columns left in the line after `used`. Outside a terminal nothing is cut.
std::size_t columns_after(std::size_t used) {
    constexpr std::size_t kUnlimited = 100000;
    if (screen().columns <= 0) return kUnlimited;
    const auto columns = static_cast<std::size_t>(screen().columns);
    return used + 1 < columns ? columns - used - 1 : 0;
}

void print_heading(const std::string& text) { print("\n" + style().bold(text)); }

// `   45  correct    all on the first try`, dim if there are none.
void print_count(int count, const std::string& name, const std::string& note) {
    const std::string number = pad_left(std::to_string(count), 5) + "  ";
    if (count == 0) return print(style().dim(number + name));
    print(style().bold(number) + pad_right(name, 10) + (note.empty() ? "" : "  " + style().dim(note)));
}

std::string tokens(int in, int out) { return std::to_string(in) + " tokens in, " + std::to_string(out) + " out"; }

double ratio(int part, int total) { return total ? static_cast<double>(part) / total : 0.0; }

std::string colored_bar(double value) {
    const std::string cells = bar(value);
    return value >= 0.9 ? style().green(cells) : value >= 0.6 ? style().yellow(cells) : style().red(cells);
}

std::string outcome_mark(Outcome outcome) {
    switch (outcome) {
        case Outcome::Correct: return style().green(kGood);
        case Outcome::Wrong: return style().red(kBad);
        case Outcome::Rejected: return style().yellow(kWarn);
        case Outcome::Unscored: return style().cyan(kUnknown);
    }
    return " ";
}

bool has_several_steps(const std::string& path) { return path.contains("→"); }

// Why a case is not right, one thing per line.
std::vector<std::string> details(const CaseResult& c) {
    std::vector<std::string> lines;
    if (c.outcome == Outcome::Rejected) lines.push_back(c.reason);
    for (const FieldMismatch& m : c.mismatches) lines.push_back(m.field + ": expected " + style().green(m.expected) + ", got " + style().red(m.got));
    if (c.outcome == Outcome::Wrong && has_several_steps(c.path) && c.origin_step != kOriginInput) {
        lines.push_back("the error starts in step `" + c.origin_step + "`");
    }
    return lines;
}

void print_accuracy(const Evaluation& ev) {
    if (ev.scorable == 0) return print("No case of the whole flow has an expected answer: there is no accuracy to compute.");
    const Interval interval = ev.interval();
    print(style().bold("Accuracy  " + percent(ev.accuracy())) + "  " + colored_bar(ev.accuracy()) + "  " + std::to_string(ev.correct) + " of " +
          std::to_string(ev.scorable));
    std::string margin = std::format("The real one is probably between {:.0f} and {:.0f} % (95 % interval).", interval.low * 100.0, interval.high * 100.0);
    if (ev.scorable < 100) margin += " More cases would narrow it.";
    print(style().dim(margin));
}

// With a single field it would repeat the accuracy.
void print_by_field(const Evaluation& ev) {
    if (ev.by_field.size() < 2) return;
    std::size_t width = 0;
    for (const auto& [name, tally] : ev.by_field) width = std::max(width, display_width(name));
    print_heading("By field, in the accepted cases");
    for (const auto& [name, tally] : ev.by_field) {
        const double right = ratio(tally.correct, tally.accepted);
        const std::string value = tally.accepted ? pad_left(percent(right), 7) + "  " + colored_bar(right) : pad_left("-", 7);
        print("  " + pad_right(name, width) + "  " + value + "  " + std::to_string(tally.correct) + " of " + std::to_string(tally.accepted));
    }
}

void print_by_step(const Evaluation& ev) {
    if (ev.steps.empty()) return;
    std::size_t width = 4;
    bool any_wrong = false;
    for (const StepStat& st : ev.steps) {
        width = std::max(width, display_width(st.name));
        any_wrong |= st.wrong_caught_later + st.wrong_reached_end > 0;
    }
    print_heading("By step");
    std::string header = "  " + pad_right("step", width) + "  reached  accepted  rejected   correct";
    if (any_wrong) header += "  wrong, caught later  wrong, reached the end";
    print(style().dim(header));
    for (const StepStat& st : ev.steps) {
        const std::string correct = st.scored ? std::to_string(st.correct) + " of " + std::to_string(st.scored) : "-";
        std::string line = std::format("  {}  {:>7}  {:>8}  {:>8}  {:>8}", pad_right(st.name, width), st.reached, st.accepted, st.rejected, correct);
        if (any_wrong) line += std::format("  {:>19}  {:>22}", st.wrong_caught_later, st.wrong_reached_end);
        print(line);
    }
}

// In a long test the ones that are not right have scrolled out of sight.
void print_to_review(const Evaluation& ev) {
    constexpr int kFitOnScreen = 10, kMaxListed = 20;
    const int bad = static_cast<int>(std::count_if(ev.cases.begin(), ev.cases.end(), [](const CaseResult& c) {
        return c.outcome == Outcome::Wrong || c.outcome == Outcome::Rejected;
    }));
    if (bad == 0 || ev.measured() <= kFitOnScreen) return;
    print_heading("To review");
    int listed = 0;
    for (const CaseResult& c : ev.cases) {
        if (c.outcome != Outcome::Wrong && c.outcome != Outcome::Rejected) continue;
        if (listed++ == kMaxListed) return print(style().dim("  and " + std::to_string(bad - kMaxListed) + " more, above"));
        print("  " + outcome_mark(c.outcome) + " " + pad_right(c.id, kIdWidth) + "  " + join(details(c), " · "));
    }
}

}  // namespace

void print_event(const RunEvent& e) {
    using State = RunEvent::State;
    const std::string took = pad_left(duration(e.seconds), 6);
    switch (e.state) {
        case State::Skipped:
            print(line_start(style().dim(kNothing), e.index, e.total, e.id) + style().dim(std::string("already done: ") + (e.skipped_was_accepted ? "accepted" : "rejected")));
            break;
        case State::Accepted: {
            const std::string tries = e.clean ? "" : "after " + counted(e.attempts, "call", "calls") + "  ";
            const std::size_t used = 2 + progress_tag(e.index, e.total).size() + 1 + std::max(display_width(e.id), kIdWidth) + 2 + took.size() + 2 + tries.size();
            const Result<Json> record = parse(e.record);
            const Json* const response = record ? get(*record, "response") : nullptr;
            print(line_start(style().green(kGood), e.index, e.total, e.id) + style().dim(took) + "  " + style().yellow(tries) +
                  (response ? response_line(*response, columns_after(used)) : ""));
            break;
        }
        case State::Rejected:
            print(line_start(style().red(kBad), e.index, e.total, e.id) + style().dim(took) + "  " + style().red("rejected") +
                  (e.attempts == 0 ? " without asking the model" : " after " + counted(e.attempts, "attempt", "attempts")));
            print(kIndent + e.reason);
            break;
    }
}

void print_case(const CaseResult& c, std::size_t index, std::size_t total) {
    std::string line = line_start(outcome_mark(c.outcome), index, total, c.id) + pad_right(outcome_name(c.outcome), 8) + "  " + style().dim(pad_left(duration(c.seconds), 6));
    if (!c.clean && c.attempts > 1) line += "  " + style().yellow(counted(c.attempts, "attempt", "attempts"));
    if (has_several_steps(c.path)) line += "  " + style().dim(c.path);
    print(line);
    for (const std::string& detail : details(c)) print(kIndent + detail);
    if (c.outcome == Outcome::Correct && !c.reason.empty()) print(kIndent + style().dim("rejected, as expected: " + c.reason));
    if (c.outcome == Outcome::Unscored) print(kIndent + "got: " + c.output);
}

void print_batch_summary(const BatchSummary& s, const std::string& out_path) {
    print_heading(counted(s.total, "input", "inputs"));
    print_count(s.accepted(), "accepted", s.accepted_retry ? std::to_string(s.accepted_retry) + " after retrying" : "all on the first try");
    print_count(s.rejected, "rejected", "review them by hand" + (out_path.empty() ? "" : "; the reasons are also in " + out_path));
    if (s.skipped) {
        print_count(s.skipped, "skipped", "done in an earlier run" + (s.skipped_rejected ? ", " + std::to_string(s.skipped_rejected) + " of them rejected" : std::string()));
    }
    print(style().dim("  " + duration(s.seconds) + " · " + tokens(s.tokens_in, s.tokens_out)));
}

void print_evaluation_summary(const Evaluation& ev, std::size_t total_cases) {
    print_to_review(ev);
    print();
    if (static_cast<std::size_t>(ev.measured()) != total_cases) {
        print(style().yellow("Incomplete: " + std::to_string(ev.measured()) + " of " + counted(static_cast<long long>(total_cases), "case", "cases")));
    }
    print_accuracy(ev);
    print();
    const int retried = ev.correct - ev.correct_first - ev.correct_rejections;
    std::vector<std::string> notes;
    if (retried) notes.push_back(std::to_string(retried) + " after retrying");
    if (ev.correct_rejections) notes.push_back(std::to_string(ev.correct_rejections) + " rejected, as expected");
    print_count(ev.correct, "correct", notes.empty() ? "all on the first try" : join(notes));
    print_count(ev.wrong, "wrong", "accepted, but not what was expected: nobody would notice");
    print_count(ev.rejected, "rejected", "a check caught them: you review them");
    if (ev.unscored) print_count(ev.unscored, "unscored", "no expected answer: read them above");
    if (ev.step_cases) print_count(ev.step_cases, "of a step", std::to_string(ev.step_cases_correct) + " correct; they do not count above");
    print_by_field(ev);
    print_by_step(ev);
    print("\n" + style().dim(duration(ev.mean_seconds()) + " per case (at most " + duration(ev.max_case_seconds) + ") · " + duration(ev.seconds) + " in total · " +
                             tokens(ev.tokens_in, ev.tokens_out)));
}

void print_change(const Measurement& before, const Evaluation& now, bool same_flow_and_model) {
    if (before.cases != now.scorable) {
        print("\nThere is a previous measurement, but with " + std::to_string(before.cases) + " cases instead of " + std::to_string(now.scorable) + ": they are not comparable.");
        return;
    }
    print_heading("Against the previous measurement");
    print(style().dim("  " + before.date + (same_flow_and_model ? ", same flow and model" : ", another version of the flow or another model")));
    const auto line = [](const char* name, int was, int is, bool more_is_better) {
        const std::string change = std::format("{} → {}", was, is);
        const bool better = more_is_better == (is > was);
        print("  " + pad_right(name, 10) + (was == is ? style().dim(change) : better ? style().green(change) : style().red(change)));
    };
    line("correct", before.correct, now.correct, true);
    line("wrong", before.wrong, now.wrong, false);
    line("rejected", before.rejected, now.rejected, false);
    if (now.correct != before.correct && intervals_overlap(now.interval(), before.interval())) {
        print("  The intervals overlap: the difference may be luck, not a real improvement.");
    }
    for (const std::string& change : changed_cases(before, now)) print("  " + change);
    print();
}

TableRow row_for(const std::string& flow, const std::string& model, const Evaluation& ev) {
    TableRow row;
    row.flow = flow;
    row.model = model;
    row.cases = ev.measured();
    row.scorable = ev.scorable;
    row.correct = ev.correct;
    row.rejected = ev.rejected;
    row.wrong = ev.wrong;
    row.step_cases = ev.step_cases;
    row.step_cases_correct = ev.step_cases_correct;
    row.seconds_per_case = ev.mean_seconds();
    if (ev.error || ev.interrupted) row.note = "incomplete";
    return row;
}

void print_results_table(const std::vector<TableRow>& rows) {
    constexpr std::size_t kMaxModelWidth = 40;
    std::size_t flow_width = 4, model_width = 5;
    for (const TableRow& row : rows) {
        flow_width = std::max(flow_width, display_width(row.flow));
        model_width = std::max(model_width, std::min(display_width(row.model), kMaxModelWidth));
    }
    print_heading("Results");
    print(style().dim("  " + pad_right("flow", flow_width) + "  " + pad_right("model", model_width) + "  cases  correct  wrong  rejected  accuracy  s/case"));
    for (const TableRow& row : rows) {
        std::string line = "  " + pad_right(row.flow, flow_width) + "  " + pad_right(fit(row.model, kMaxModelWidth), model_width);
        if (row.cases > 0) {
            const std::string accuracy = row.scorable ? percent(ratio(row.correct, row.scorable)) : "-";
            line += std::format("  {:>5}  {:>7}  {:>5}  {:>8}  ", row.cases, row.correct, row.wrong, row.rejected) + style().bold(pad_left(accuracy, 8)) +
                    std::format("  {:>6.1f}", row.seconds_per_case);
        }
        if (row.step_cases) line += "  " + style().dim(std::format("(single steps: {} of {})", row.step_cases_correct, row.step_cases));
        if (!row.note.empty()) line += "  " + style().yellow(row.note);
        print(line);
    }
}

void print_measurements(const std::string& name_a, const Measurement& a, const std::string& name_b, const Measurement& b) {
    const std::size_t width = std::max(display_width(name_a), display_width(name_b));
    const auto line = [width](const char* tag, const std::string& name, const Measurement& m) {
        const Interval interval = m.interval();
        print("  " + style().bold(tag) + "  " + pad_right(name, width) + "  " + pad_left(percent(m.accuracy()), 7) + "  " + colored_bar(m.accuracy()) +
              std::format("  {} correct, {} wrong, {} rejected", m.correct, m.wrong, m.rejected));
        print(style().dim("     " + pad_right("", width) + std::format("  95 % interval {:.0f} – {:.0f} % · measured {}", interval.low * 100, interval.high * 100, m.date)));
    };
    line("A", name_a, a);
    line("B", name_b, b);
}

void print_comparison(const Comparison& c) {
    print(std::format("\n  both right {} · neither {} · only A {} · only B {}", c.both, c.neither, c.only_a, c.only_b));
    const int discordant = c.only_a + c.only_b;
    if (discordant == 0) return print("\n" + style().bold("They do not differ in any case."));
    const std::string better = c.only_a > c.only_b ? "A" : c.only_a < c.only_b ? "B" : "Neither";
    if (c.p < 0.05) {
        print("\n" + style().bold(style().green(better + " is better.")) + std::format(" It is hardly luck (exact sign test, p = {:.4f}, below 0.05).", c.p));
        return;
    }
    print("\n" + style().bold(style().yellow("Not conclusive.")) +
          std::format(" {} is right in more cases, but they only differ in {}: it may be luck (exact sign test, p = {:.4f}, not below 0.05).", better, discordant, c.p));
}

}  // namespace rudo::cli
