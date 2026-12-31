// test_program.cpp · programs with several steps: validation, execution, routes and resuming.
#include <sstream>

#include "lang/schema.hpp"
#include "lang/split.hpp"
#include "runtime/explain.hpp"
#include "runtime/trace.hpp"
#include "support.hpp"
#include "minitest.hpp"

using namespace rudo;

namespace {

// A fake model that answers according to the model and keeps the prompts it receives.
struct ScriptClient : Engine {
    std::vector<std::string> replies;  // one per call, in order
    std::vector<Request> seen;
    std::size_t next = 0;
    std::string_view kind() const override { return "fake"; }
    Result<Reply> generate(const Request& r) override {
        seen.push_back(r);
        if (next >= replies.size()) {
            Error e;
            e.msg = "no prepared response";
            e.fatal = true;
            return std::unexpected(e);
        }
        Reply c;
        c.content = replies[next++];
        c.tokens_in = 10;
        c.tokens_out = 5;
        return c;
    }
};

const std::string kTwoSteps = R"(flow chain
step extract
  model = "m1"
  prompt = "Extract from: {input}"
  output = { base: number, vat: number }
  check = base > 0
step total
  model = "m2"
  prompt = "Base {extract.base} and VAT {extract.vat}. Add them up."
  output = { total: number }
  check = abs(total - (extract.base + extract.vat)) < 0.01
)";

LoadedProgram must_load(const std::string& text) {
    LoadedProgram l = load_program(text);
    if (!l.ok()) {
        std::string all;
        for (const auto& d : l.diagnostics) all += std::to_string(d.line) + ":" + std::to_string(d.col) + " " + d.msg + "\n";
        CHECK_MSG(false, all);
    }
    return l;
}

bool has_error(const LoadedProgram& l, const std::string& part, int line = 0) {
    for (const auto& d : l.diagnostics) {
        if (!d.warning && d.msg.find(part) != std::string::npos && (line == 0 || d.line == line)) return true;
    }
    return false;
}

std::string errors_of(const LoadedProgram& l) {
    std::string s;
    for (const auto& d : l.diagnostics) s += (d.warning ? "warning " : "error ") + std::to_string(d.line) + ":" + std::to_string(d.col) + " " + d.msg + "\n";
    return s;
}

#define CHECK_ERR(l, part) CHECK_MSG(has_error(l, part), "missing `" part "`; got:\n" + errors_of(l))

}  // namespace

TEST(two_steps_load_and_the_fields_of_the_previous_one_are_visible) {
    const LoadedProgram l = must_load(kTwoSteps);
    CHECK_EQ(l.program->steps.size(), std::size_t{2});
    CHECK_EQ(l.program->steps[1].refs.size(), std::size_t{2});
    CHECK_EQ(l.program->worst_llm_calls, 2);
}

TEST(identifiers_with_dot_and_arrow_in_the_lexer) {
    auto toks = lex("a.b.c -> d [x]");
    CHECK(toks.has_value());
    CHECK_EQ((*toks)[0].text, std::string("a.b.c"));
    CHECK_EQ((*toks)[1].text, std::string("->"));
    CHECK_EQ((*toks)[3].text, std::string("["));
    // a dot without a letter after it is not part of the name
    CHECK(!lex("a. b").has_value());
}

TEST(invalid_references_are_detected_on_validation) {
    const std::string head = "flow f\nstep a\n  model = \"m\"\n  prompt = \"{input}\"\n  output = { x: number, t: string }\n";
    // unknown step
    CHECK_ERR(load_program(head + "step b\n  model = \"m\"\n  prompt = \"{zzz.x}\"\n  output = { y: number }\n"), "is not a step");
    // unknown field
    CHECK_ERR(load_program(head + "step b\n  model = \"m\"\n  prompt = \"{a.q}\"\n  output = { y: number }\n"), "does not exist in the output of step `a`");
    // the first step cannot use anyone
    CHECK_ERR(load_program("flow f\nstep a\n  model = \"m\"\n  prompt = \"{a.x} {input}\"\n  output = { x: number }\n"), "does not run before");
    // a step without {input} or references
    CHECK_ERR(load_program(head + "step b\n  model = \"m\"\n  prompt = \"nothing\"\n  output = { y: number }\n"), "does not contain {input}");
    // types in check with a field of another step
    CHECK_ERR(load_program(head + "step b\n  model = \"m\"\n  prompt = \"{a.x}\"\n  output = { y: number }\n  check = y == a.t\n"), "compares values of the same type");
    // check with an unknown step.field
    CHECK_ERR(load_program(head + "step b\n  model = \"m\"\n  prompt = \"{a.x}\"\n  output = { y: number }\n  check = y == a.nothing\n"), "does not exist");
    // repeated and reserved names
    CHECK_ERR(load_program(head + "step a\n  model = \"m\"\n  prompt = \"{input}\"\n  output = { y: number }\n"), "repeated");
    CHECK_ERR(load_program("flow f\nstep input\n  model = \"m\"\n  prompt = \"{input}\"\n  output = { y: number }\n"), "reserved word");
}

TEST(the_chain_passes_the_output_of_the_first_step_to_the_prompt_of_the_second) {
    const LoadedProgram l = must_load(kTwoSteps);
    ScriptClient c;
    c.replies = {R"({"base":100,"vat":21})", R"({"total":121})"};
    VectorSink sink;
    const std::vector<Input> docs = {{"d1", "invoice for 100"}};
    const BatchSummary s = batch(*l.program, docs, c, {}, {}, sink);
    CHECK(!s.error);
    CHECK_EQ(s.accepted_first, 1);
    CHECK_EQ(c.seen.size(), std::size_t{2});
    CHECK_EQ(c.seen[0].model, std::string("m1"));
    CHECK_EQ(c.seen[1].model, std::string("m2"));
    CHECK(c.seen[1].prompt.find("Base 100 and VAT 21") != std::string::npos);
    // one line per step and the document one, with the union of the outputs
    CHECK_EQ(sink.lines.size(), std::size_t{3});
    auto doc = parse(sink.lines.back());
    CHECK(doc.has_value());
    CHECK_EQ(*as_string(get(*doc, "status")), std::string("accepted"));
    const Json* out = get(*doc, "response");
    CHECK(out != nullptr);
    CHECK_EQ(*as_number(get(*out, "total")), 121.0);
    CHECK_EQ(*as_number(get(*out, "base")), 100.0);
}

TEST(the_check_of_the_second_step_sees_the_fields_of_the_first) {
    const LoadedProgram l = must_load(kTwoSteps);
    ScriptClient c;
    c.replies = {R"({"base":100,"vat":21})", R"({"total":999})"};
    VectorSink sink;
    const BatchSummary s = batch(*l.program, {{"d1", "x"}}, c, {}, {}, sink);
    CHECK_EQ(s.rejected, 1);
    auto doc = parse(sink.lines.back());
    CHECK_EQ(*as_string(get(*doc, "status")), std::string("rejected"));
    const std::string& why = *as_string(get(*doc, "reason"));
    CHECK(why.find("step `total`") != std::string::npos);
    CHECK(why.find("extract.base=100") != std::string::npos);
    CHECK_EQ(*as_string(get(*doc, "rejected_step")), std::string("total"));
}

TEST(a_rejection_in_the_first_step_does_not_call_the_second) {
    const LoadedProgram l = must_load(kTwoSteps);
    ScriptClient c;
    c.replies = {R"({"base":-1,"vat":0})"};
    VectorSink sink;
    const BatchSummary s = batch(*l.program, {{"d1", "x"}}, c, {}, {}, sink);
    CHECK_EQ(s.rejected, 1);
    CHECK_EQ(c.seen.size(), std::size_t{1});
}

TEST(retries_per_step_and_accounting) {
    const std::string text = kTwoSteps + "  retry = 1\n";
    const LoadedProgram l = must_load(text);
    ScriptClient c;
    c.replies = {R"({"base":100,"vat":21})", R"({"total":5})", R"({"total":121})"};
    VectorSink sink;
    const BatchSummary s = batch(*l.program, {{"d1", "x"}}, c, {}, {}, sink);
    CHECK_EQ(s.accepted_retry, 1);
    CHECK_EQ(s.tokens_in, 30);
    CHECK(c.seen[2].prompt.find("Your previous response was") != std::string::npos);
}

TEST(resumes_halfway_through_a_document_without_repeating_finished_steps) {
    const LoadedProgram l = must_load(kTwoSteps);
    // First run: the second step fails because Ollama is down (fatal error).
    ScriptClient c1;
    c1.replies = {R"({"base":100,"vat":21})"};
    VectorSink sink;
    const BatchSummary s1 = batch(*l.program, {{"d1", "x"}}, c1, {}, {}, sink);
    CHECK(s1.error.has_value());
    CHECK_EQ(sink.lines.size(), std::size_t{1});  // only the line of step 1
    // Second run: the first step is reused, the model is only called for the second one.
    ScriptClient c2;
    c2.replies = {R"({"total":121})"};
    VectorSink sink2;
    const StepDoneMap steps = read_steps(sink.contents());
    const BatchSummary s2 = batch(*l.program, {{"d1", "x"}}, c2, read_done(sink.contents()), steps, sink2);
    CHECK(!s2.error);
    CHECK_EQ(c2.seen.size(), std::size_t{1});
    CHECK_EQ(c2.seen[0].model, std::string("m2"));
    CHECK(c2.seen[0].prompt.find("Base 100 and VAT 21") != std::string::npos);
    CHECK_EQ(s2.accepted_first, 1);
}

TEST(changing_the_second_step_keeps_the_first_and_changing_the_first_redoes_everything) {
    const LoadedProgram l = must_load(kTwoSteps);
    ScriptClient c1;
    c1.replies = {R"({"base":100,"vat":21})", R"({"total":121})"};
    VectorSink sink;
    batch(*l.program, {{"d1", "x"}}, c1, {}, {}, sink);

    // The prompt of the second step changes.
    std::string edited = kTwoSteps;
    edited.replace(edited.find("Add them up."), 5, "Compute the sum.");
    const LoadedProgram l2 = must_load(edited);
    ScriptClient c2;
    c2.replies = {R"({"total":121})"};
    VectorSink sink2;
    batch(*l2.program, {{"d1", "x"}}, c2, read_done(sink.contents()), read_steps(sink.contents()), sink2);
    CHECK_EQ(c2.seen.size(), std::size_t{1});  // the first one was reused

    // The first one changes: both are redone.
    std::string edited1 = kTwoSteps;
    edited1.replace(edited1.find("Extract from"), 9, "Take from");
    const LoadedProgram l3 = must_load(edited1);
    ScriptClient c3;
    c3.replies = {R"({"base":100,"vat":21})", R"({"total":121})"};
    VectorSink sink3;
    batch(*l3.program, {{"d1", "x"}}, c3, read_done(sink.contents()), read_steps(sink.contents()), sink3);
    CHECK_EQ(c3.seen.size(), std::size_t{2});
}

TEST(a_finished_document_is_skipped_and_changing_it_redoes_it) {
    const LoadedProgram l = must_load(kTwoSteps);
    ScriptClient c1;
    c1.replies = {R"({"base":100,"vat":21})", R"({"total":121})"};
    VectorSink sink;
    batch(*l.program, {{"d1", "x"}}, c1, {}, {}, sink);
    ScriptClient c2;
    VectorSink sink2;
    const BatchSummary s = batch(*l.program, {{"d1", "x"}}, c2, read_done(sink.contents()), read_steps(sink.contents()), sink2);
    CHECK_EQ(s.skipped, 1);
    CHECK(c2.seen.empty());
    CHECK(sink2.lines.empty());
}

TEST(a_one_step_flow_only_writes_the_input_line) {
    const std::string text = "flow f\nstep a\n  model = \"m\"\n  prompt = \"{input}\"\n  output = { x: number }\n";
    const LoadedProgram l = must_load(text);
    const LoadedStep flow = load_step(text);
    ScriptClient c;
    c.replies = {R"({"x":1})"};
    VectorSink sink;
    batch(*l.program, {{"d1", "doc"}}, c, {}, {}, sink);
    CHECK_EQ(sink.lines.size(), std::size_t{1});
    auto rec = parse(sink.lines[0]);
    CHECK_EQ(*as_string(get(*rec, "fingerprint")), fingerprint(program_identity(*l.program), "fake", "doc"));
    CHECK(get(*rec, "steps") != nullptr);
    CHECK(flow.ok());
}

TEST(an_injected_prompt_is_not_interpreted_again) {
    const LoadedProgram l = must_load(kTwoSteps);
    ScriptClient c;
    c.replies = {R"({"base":100,"vat":21})", R"({"total":121})"};
    VectorSink sink;
    batch(*l.program, {{"d1", "{extract.base} {{ }} {input}"}}, c, {}, {}, sink);
    CHECK(c.seen[0].prompt.find("{extract.base} {{ }} {input}") != std::string::npos);
}

TEST(backward_or_self_routes_are_rejected_on_validation) {
    const std::string two = "flow f\nstep a\n  model = \"m\"\n  prompt = \"{input}\"\n  output = { x: number }\n";
    CHECK_ERR(load_program(two + "  next = a\n"), "comes before or is this same step");
    CHECK_ERR(load_program(two + "  next = zzz\n"), "is not a step");
    const std::string b = "step b\n  model = \"m\"\n  prompt = \"{input}\"\n  output = { y: number }\n  next = a\n";
    CHECK_ERR(load_program(two + b), "comes before or is this same step");
}

// --- routes, rejection, rescue, fallback and budget ---

namespace {

const std::string kTriage = R"(flow triage
step classify
  model = "m"
  prompt = "CLASSIFY {input}"
  output = { kind: enum("invoice", "complaint", "other"), amount: number }
  next = match kind {
    "invoice" -> pay,
    "complaint"   -> attend,
    else      -> end
  }
step pay
  model = "m"
  prompt = "PAY {classify.amount}"
  output = { ok: bool }
  next = end
step attend
  model = "m"
  prompt = "ATTEND {input}"
  output = { priority: enum("high", "low") }
)";

}  // namespace

TEST(match_picks_the_branch_by_the_enum) {
    const LoadedProgram l = must_load(kTriage);
    ScriptClient c;
    c.replies = {R"({"kind":"invoice","amount":50})", R"({"ok":true})"};
    VectorSink sink;
    batch(*l.program, {{"d", "x"}}, c, {}, {}, sink);
    CHECK_EQ(c.seen.size(), std::size_t{2});
    CHECK(c.seen[1].prompt.find("PAY 50") != std::string::npos);
    auto doc = parse(sink.lines.back());
    CHECK(get(*get(*doc, "response"), "ok") != nullptr);
    CHECK(get(*get(*doc, "response"), "priority") == nullptr);  // the path of `attend` did not run

    ScriptClient c2;
    c2.replies = {R"({"kind":"complaint","amount":0})", R"({"priority":"high"})"};
    VectorSink sink2;
    batch(*l.program, {{"d", "x"}}, c2, {}, {}, sink2);
    CHECK(c2.seen[1].prompt.find("ATTEND") != std::string::npos);

    ScriptClient c3;
    c3.replies = {R"({"kind":"other","amount":0})"};
    VectorSink sink3;
    const BatchSummary s3 = batch(*l.program, {{"d", "x"}}, c3, {}, {}, sink3);
    CHECK_EQ(c3.seen.size(), std::size_t{1});  // "else -> end": it ends accepted after the first step
    CHECK_EQ(s3.accepted_first, 1);
}

TEST(the_path_and_the_route_are_in_the_record) {
    const LoadedProgram l = must_load(kTriage);
    ScriptClient c;
    c.replies = {R"({"kind":"complaint","amount":0})", R"({"priority":"high"})"};
    VectorSink sink;
    batch(*l.program, {{"d", "x"}}, c, {}, {}, sink);
    auto doc = parse(sink.lines.back());
    const Json* steps = get(*doc, "steps");
    CHECK(steps != nullptr);
    const auto* arr = std::get_if<Json::Array>(&steps->v);
    CHECK(arr && arr->size() == 2);
    CHECK_EQ(*as_string(get((*arr)[1], "step")), std::string("attend"));
}

TEST(match_must_cover_the_whole_enum_or_have_else) {
    const std::string head = "flow f\nstep a\n  model = \"m\"\n  prompt = \"{input}\"\n  output = { t: enum(\"x\", \"y\", \"z\") }\n";
    const std::string tail = "step b\n  model = \"m\"\n  prompt = \"{input}\"\n  output = { q: number }\n";
    CHECK_ERR(load_program(head + "  next = match t { \"x\" -> b, \"y\" -> end }\n" + tail), "does not cover every value");
    CHECK_ERR(load_program(head + "  next = match t { \"x\" -> b, \"y\" -> end }\n" + tail), "missing z");
    CHECK(load_program(head + "  next = match t { \"x\" -> b, \"y\" -> end, \"z\" -> end }\n" + tail).ok());
    CHECK(load_program(head + "  next = match t { \"x\" -> b, else -> end }\n" + tail).ok());
    CHECK_ERR(load_program(head + "  next = match t { \"w\" -> b, else -> end }\n" + tail), "is not a value of `t`");
    CHECK_ERR(load_program(head + "  next = match t { \"x\" -> b, \"x\" -> end, else -> end }\n" + tail), "appears twice");
    CHECK_ERR(load_program(head + "  next = match nothing { else -> b }\n" + tail), "does not exist in output");
}

TEST(match_on_a_number_or_free_text_is_rejected_and_bool_is_valid) {
    const std::string tail = "step b\n  model = \"m\"\n  prompt = \"{input}\"\n  output = { q: number }\n";
    CHECK_ERR(load_program("flow f\nstep a\n  model = \"m\"\n  prompt = \"{input}\"\n  output = { n: number }\n  next = match n { else -> b }\n" + tail),
              "`match` decides on an enum or a bool");
    CHECK_ERR(load_program("flow f\nstep a\n  model = \"m\"\n  prompt = \"{input}\"\n  output = { s: string }\n  next = match s { else -> b }\n" + tail),
              "free text");
    CHECK(load_program("flow f\nstep a\n  model = \"m\"\n  prompt = \"{input}\"\n  output = { ok: bool }\n  next = match ok { true -> b, false -> end }\n" + tail).ok());
    CHECK_ERR(load_program("flow f\nstep a\n  model = \"m\"\n  prompt = \"{input}\"\n  output = { ok: bool }\n  next = match ok { true -> b }\n" + tail), "missing false");
}

TEST(when_evaluates_in_order_and_requires_else) {
    const std::string text = R"(flow f
step a
  model = "m"
  prompt = "{input}"
  output = { total: number }
  next = when total > 1000 -> review
         when total > 100  -> pay
         else -> end
step review
  model = "m"
  prompt = "REVIEW {a.total}"
  output = { ok: bool }
  next = end
step pay
  model = "m"
  prompt = "PAY {a.total}"
  output = { ok: bool }
)";
    const LoadedProgram l = must_load(text);
    const auto run_with = [&](const char* reply, const char* second) {
        ScriptClient c;
        c.replies = {reply, second};
        VectorSink sink;
        batch(*l.program, {{"d", "x"}}, c, {}, {}, sink);
        return c.seen.size() > 1 ? c.seen[1].prompt : std::string("(no second step)");
    };
    CHECK(run_with(R"({"total":5000})", R"({"ok":true})").find("REVIEW 5000") != std::string::npos);
    CHECK(run_with(R"({"total":500})", R"({"ok":true})").find("PAY 500") != std::string::npos);
    CHECK_EQ(run_with(R"({"total":5})", R"({"ok":true})"), std::string("(no second step)"));

    CHECK_ERR(load_program("flow f\nstep a\n  model = \"m\"\n  prompt = \"{input}\"\n  output = { t: number }\n  next = when t > 1 -> end\n"), "needs an `else");
    CHECK_ERR(load_program("flow f\nstep a\n  model = \"m\"\n  prompt = \"{input}\"\n  output = { t: number }\n  next = when t -> end else -> end\n"), "true or false");
    CHECK_ERR(load_program("flow f\nstep a\n  model = \"m\"\n  prompt = \"{input}\"\n  output = { t: number }\n  next = when zzz > 1 -> end else -> end\n"), "does not exist");
}

TEST(reject_in_a_route_rejects_the_document_with_its_reason) {
    const std::string text = R"(flow f
step a
  model = "m"
  prompt = "{input}"
  output = { kind: enum("ok", "spam") }
  next = match kind { "ok" -> end, "spam" -> reject "it is spam" }
)";
    const LoadedProgram l = must_load(text);
    ScriptClient c;
    c.replies = {R"({"kind":"spam"})"};
    VectorSink sink;
    const BatchSummary s = batch(*l.program, {{"d", "x"}}, c, {}, {}, sink);
    CHECK_EQ(s.rejected, 1);
    auto doc = parse(sink.lines.back());
    CHECK(as_string(get(*doc, "reason"))->find("it is spam") != std::string::npos);
}

TEST(on_reject_leads_to_a_rescue_step_which_cannot_read_the_rejected_one) {
    const std::string text = R"(flow f
step a
  model = "m"
  prompt = "A {input}"
  output = { n: number }
  check = n > 0
  on_reject = rescue
  next = finish
step rescue
  model = "m"
  prompt = "RESCUE {input}"
  output = { n: number }
  next = end
step finish
  model = "m"
  prompt = "FINISH {a.n}"
  output = { z: number }
)";
    // `finish` uses a.n and is only reachable from `a`: the rescue path ends before it.
    const LoadedProgram l = must_load(text);
    ScriptClient c;
    c.replies = {R"({"n":-5})", R"({"n":7})"};
    VectorSink sink;
    const BatchSummary s = batch(*l.program, {{"d", "x"}}, c, {}, {}, sink);
    CHECK_EQ(s.rejected, 0);
    CHECK_EQ(c.seen.size(), std::size_t{2});
    CHECK(c.seen[1].prompt.find("RESCUE") != std::string::npos);
    CHECK_EQ(s.accepted_retry, 1);  // a rescue does not count as "first try"

    // If the rescue goes on to a step that reads `a`, a cannot be proven to exist: error on validation.
    std::string bad = text;
    const std::string old_route = "  next = end\nstep finish";
    bad.replace(bad.find(old_route), old_route.size(), "  next = finish\nstep finish");
    CHECK_ERR(load_program(bad), "does not always run before");
}

TEST(on_reject_end_makes_no_sense) {
    CHECK_ERR(load_program("flow f\nstep a\n  model = \"m\"\n  prompt = \"{input}\"\n  output = { n: number }\n  on_reject = end\n"), "makes no sense");
}

TEST(a_step_that_some_path_skips_cannot_be_read_later) {
    const std::string text = R"(flow f
step a
  model = "m"
  prompt = "{input}"
  output = { t: enum("x", "y") }
  next = match t { "x" -> b, "y" -> c }
step b
  model = "m"
  prompt = "{input}"
  output = { v: number }
step c
  model = "m"
  prompt = "{input} {a.t}"
  output = { w: number }
  next = d
step d
  model = "m"
  prompt = "{b.v}"
  output = { z: number }
)";
    CHECK_ERR(load_program(text), "does not always run before");
}

TEST(an_unreachable_step_is_an_error) {
    const std::string text = R"(flow f
step a
  model = "m"
  prompt = "{input}"
  output = { n: number }
  next = c
step b
  model = "m"
  prompt = "{input}"
  output = { n: number }
step c
  model = "m"
  prompt = "{input}"
  output = { n: number }
)";
    CHECK_ERR(load_program(text), "cannot be reached by any route");
}

TEST(fallback_model_tries_another_model_if_the_main_one_is_rejected) {
    const std::string text = R"(flow f
step a
  model = "small"
  fallback_model = "large"
  prompt = "{input}"
  output = { n: number }
  check = n > 0
  retry = 1
)";
    const LoadedProgram l = must_load(text);
    CHECK_EQ(l.program->worst_llm_calls, 4);  // (1 + retry) × 2
    ScriptClient c;
    c.replies = {R"({"n":0})", R"({"n":0})", R"({"n":9})"};
    VectorSink sink;
    const BatchSummary s = batch(*l.program, {{"d", "x"}}, c, {}, {}, sink);
    CHECK_EQ(c.seen.size(), std::size_t{3});
    CHECK_EQ(c.seen[0].model, std::string("small"));
    CHECK_EQ(c.seen[1].model, std::string("small"));
    CHECK_EQ(c.seen[2].model, std::string("large"));
    CHECK(c.seen[2].prompt.find("Your previous response") == std::string::npos);  // the fallback starts from scratch
    CHECK_EQ(s.accepted_retry, 1);

    // If both fail, the reason tells about both.
    ScriptClient c2;
    c2.replies = {R"({"n":0})", R"({"n":0})", R"({"n":0})", R"({"n":0})"};
    VectorSink sink2;
    const BatchSummary s2 = batch(*l.program, {{"d", "x"}}, c2, {}, {}, sink2);
    CHECK_EQ(s2.rejected, 1);
    CHECK_EQ(c2.seen.size(), std::size_t{4});
    auto doc = parse(sink2.lines.back());
    const std::string why = *as_string(get(*doc, "reason"));
    CHECK(why.find("`small`") != std::string::npos && why.find("`large`") != std::string::npos);
}

TEST(the_worst_case_has_a_cap) {
    std::string text = "flow f\n";
    for (int i = 0; i < 22; ++i) {
        text += "step s" + std::to_string(i) + "\n  model = \"m\"\n  prompt = \"{input}\"\n  output = { n: number }\n  retry = 5\n  fallback_model = \"g\"\n";
    }
    const LoadedProgram l = load_program(text);
    CHECK_ERR(l, "the maximum is 256");
    CHECK_ERR(l, "264 calls");
}

TEST(more_than_32_steps_is_an_error) {
    std::string text = "flow f\n";
    for (int i = 0; i < 33; ++i) text += "step s" + std::to_string(i) + "\n  model = \"m\"\n  prompt = \"{input}\"\n  output = { n: number }\n";
    CHECK_ERR(load_program(text), "the maximum is 32");
}

TEST(the_budget_takes_the_most_expensive_path) {
    const LoadedProgram l = must_load(kTriage);
    CHECK_EQ(l.program->worst_llm_calls, 2);  // classify + (pay | attend)
}

TEST(a_condition_that_fails_to_evaluate_rejects_the_document_without_hanging) {
    const std::string text = R"(flow f
step a
  model = "m"
  prompt = "{input}"
  output = { n: number }
  next = when 10 / n > 1 -> end else -> end
)";
    const LoadedProgram l = must_load(text);
    ScriptClient c;
    c.replies = {R"({"n":0})"};
    VectorSink sink;
    const BatchSummary s = batch(*l.program, {{"d", "x"}}, c, {}, {}, sink);
    CHECK_EQ(s.rejected, 1);
    auto doc = parse(sink.lines.back());
    CHECK(as_string(get(*doc, "reason"))->find("division by zero") != std::string::npos);
}

TEST(a_rejected_step_without_on_reject_ends_the_document) {
    const LoadedProgram l = must_load(kTwoSteps);
    ScriptClient c;
    c.replies = {"this is not json"};
    VectorSink sink;
    const BatchSummary s = batch(*l.program, {{"d", "x"}}, c, {}, {}, sink);
    CHECK_EQ(s.rejected, 1);
    CHECK_EQ(c.seen.size(), std::size_t{1});
    auto doc = parse(sink.lines.back());
    CHECK_EQ(*as_string(get(*doc, "response")), std::string("this is not json"));  // the last thing the model said, to review it
}

TEST(a_rejected_step_is_resumed_as_rejected_without_calling_the_model_again) {
    const LoadedProgram l = must_load(kTwoSteps);
    ScriptClient c1;
    c1.replies = {R"({"base":100,"vat":21})", R"({"total":5})"};
    VectorSink sink;
    batch(*l.program, {{"d1", "x"}}, c1, {}, {}, sink);
    // The document line is lost (interrupted right before writing it): only the step lines remain.
    std::string only_steps;
    for (const auto& ln : sink.lines) {
        if (ln.find("\"doc\":") != std::string::npos) only_steps += ln + "\n";
    }
    CHECK_EQ(read_steps(only_steps).size(), std::size_t{2});
    ScriptClient c2;
    VectorSink sink2;
    const BatchSummary s = batch(*l.program, {{"d1", "x"}}, c2, {}, read_steps(only_steps), sink2);
    CHECK(c2.seen.empty());
    CHECK_EQ(s.rejected, 1);
    CHECK_EQ(s.accepted_first + s.accepted_retry, 0);
}

// --- metrics by step and of the chain ---

namespace {

std::vector<TestCase> make_cases(const Program& p, const std::string& jsonl) {
    auto cases = parse_cases(jsonl, p, [](const std::string& f) { return std::optional<std::string>("text of " + f); });
    if (!cases) {
        std::printf("    parse_cases: %s\n", cases.error().msg.c_str());
        CHECK(false);
        return {};
    }
    return *cases;
}

}  // namespace

TEST(expect_can_score_the_final_output_and_that_of_each_step) {
    const LoadedProgram l = must_load(kTwoSteps);
    const auto cases = make_cases(*l.program,
        R"({"id":"c1","input_file":"a.txt","expect":{"total":121,"extract.base":100,"vat":21}})" "\n");
    ScriptClient c;
    c.replies = {R"({"base":100,"vat":21})", R"({"total":121})"};
    const Evaluation ev = run_evaluation(*l.program, cases, c);
    CHECK_EQ(ev.correct, 1);
    CHECK_EQ(ev.steps.size(), std::size_t{2});
    CHECK_EQ(ev.steps[0].scored, 2);   // extract.base and vat (only declared by `extract`)
    CHECK_EQ(ev.steps[0].correct, 2);
    CHECK_EQ(ev.steps[1].scored, 1);
    CHECK_EQ(ev.steps[1].correct, 1);
}

TEST(a_wrong_result_tells_in_which_step_the_error_starts) {
    const LoadedProgram l = must_load(kTwoSteps);
    const auto cases = make_cases(*l.program, R"({"id":"c1","input_file":"a.txt","expect":{"extract.base":100,"total":121}})" "\n");
    // Step 1 is wrong (base 50) but step 2 is consistent with it: nobody notices.
    ScriptClient c;
    c.replies = {R"({"base":50,"vat":21})", R"({"total":71})"};
    const Evaluation ev = run_evaluation(*l.program, cases, c);
    CHECK_EQ(ev.wrong, 1);
    CHECK_EQ(ev.cases[0].origin_step, std::string("extract"));
    CHECK_EQ(ev.steps[0].wrong_reached_end, 1);
    CHECK_EQ(ev.steps[0].wrong_caught_later, 0);
    CHECK_EQ(ev.cases[0].path, std::string("extract → total"));
}

TEST(an_error_of_the_first_step_caught_by_the_second_counts_as_caught_later) {
    const LoadedProgram l = must_load(kTwoSteps);
    const auto cases = make_cases(*l.program, R"({"id":"c1","input_file":"a.txt","expect":{"extract.base":100}})" "\n");
    ScriptClient c;
    c.replies = {R"({"base":50,"vat":21})", R"({"total":999})"};  // the second one is wrong and its check rejects it
    const Evaluation ev = run_evaluation(*l.program, cases, c);
    CHECK_EQ(ev.rejected, 1);
    CHECK_EQ(ev.wrong, 0);
    CHECK_EQ(ev.steps[0].wrong_caught_later, 1);
    CHECK_EQ(ev.steps[1].rejected, 1);
}

TEST(expect_reject_in_a_program) {
    const LoadedProgram l = must_load(kTwoSteps);
    const auto cases = make_cases(*l.program, R"({"id":"c1","input_file":"a.txt","expect_reject":true})" "\n");
    ScriptClient c;
    c.replies = {R"({"base":100,"vat":21})", R"({"total":121})"};
    const Evaluation ev = run_evaluation(*l.program, cases, c);
    CHECK_EQ(ev.wrong, 1);
    CHECK_EQ(ev.cases[0].origin_step, std::string("(input)"));
}

TEST(a_field_name_repeated_in_two_steps_is_ambiguous_without_the_step) {
    const std::string text = R"(flow f
step a
  model = "m"
  prompt = "{input}"
  output = { total: number }
step b
  model = "m"
  prompt = "{a.total}"
  output = { total: number }
)";
    const LoadedProgram l = must_load(text);
    const auto bare = parse_cases(R"({"id":"c","input_file":"a.txt","expect":{"total":1}})", *l.program,
                                  [](const std::string&) { return std::optional<std::string>("x"); });
    CHECK(!bare.has_value());
    CHECK(bare.error().msg.find("does not exist in output") != std::string::npos);
    const auto dotted = parse_cases(R"({"id":"c","input_file":"a.txt","expect":{"a.total":1,"b.total":2}})", *l.program,
                                    [](const std::string&) { return std::optional<std::string>("x"); });
    CHECK(dotted.has_value());
}

TEST(the_measurement_of_a_program_stores_the_statistics_by_step) {
    const LoadedProgram l = must_load(kTwoSteps);
    const auto cases = make_cases(*l.program, R"({"id":"c1","input_file":"a.txt","expect":{"total":121}})" "\n");
    ScriptClient c;
    c.replies = {R"({"base":100,"vat":21})", R"({"total":121})"};
    const Evaluation ev = run_evaluation(*l.program, cases, c);
    MeasurementMeta m;
    m.date = "2025-01-01T00:00:00Z";
    m.flow_name = "chain";
    m.model = "m1+m2";
    m.fingerprint = "x";
    m.total_cases = 1;
    auto rec = parse(make_measurement(ev, m));
    CHECK(rec.has_value());
    const Json* steps = get(*rec, "steps");
    CHECK(steps != nullptr);
    CHECK_EQ(std::get<Json::Array>(steps->v).size(), std::size_t{2});
    CHECK(last_measurement(make_measurement(ev, m) + "\n", "chain").has_value());
}

TEST(a_one_step_program_measures_as_before_and_stores_no_steps) {
    const std::string text = "flow f\nstep a\n  model = \"m\"\n  prompt = \"{input}\"\n  output = { x: number }\n";
    const LoadedProgram l = must_load(text);
    const auto cases = make_cases(*l.program, R"({"id":"c1","input_file":"a.txt","expect":{"x":1}})" "\n");
    ScriptClient c;
    c.replies = {R"({"x":1})"};
    const Evaluation ev = run_evaluation(*l.program, cases, c);
    CHECK_EQ(ev.correct, 1);
    CHECK(ev.steps.empty());
    MeasurementMeta m;
    m.flow_name = "f";
    m.total_cases = 1;
    CHECK(get(*parse(make_measurement(ev, m)), "steps") == nullptr);
}

// --- trace, replay and explain ---

TEST(the_trace_stores_each_call_with_the_full_prompt_and_the_reason) {
    const std::string text = kTwoSteps + "  retry = 1\n";
    const LoadedProgram l = must_load(text);
    ScriptClient c;
    c.replies = {R"({"base":100,"vat":21})", R"({"total":5})", R"({"total":121})"};
    VectorSink sink, trace;
    batch(*l.program, {{"d1", "UNIQUE DOCUMENT"}}, c, {}, {}, sink, nullptr, {}, {}, &trace);
    CHECK_EQ(trace.lines.size(), std::size_t{3});
    auto first = parse(trace.lines[0]);
    CHECK_EQ(*as_string(get(*first, "step")), std::string("extract"));
    CHECK(as_string(get(*first, "input"))->find("UNIQUE DOCUMENT") != std::string::npos);
    CHECK_EQ(*as_string(get(*first, "result")), std::string("ok"));
    auto bad = parse(trace.lines[1]);
    CHECK_EQ(*as_string(get(*bad, "step")), std::string("total"));
    CHECK_EQ(*as_string(get(*bad, "output")), std::string(R"({"total":5})"));
    CHECK(as_string(get(*bad, "result"))->find("failed with") != std::string::npos);
    auto retried = parse(trace.lines[2]);
    CHECK(as_string(get(*retried, "input"))->find("Your previous response was") != std::string::npos);  // the complete retry prompt
    CHECK_EQ(*as_number(get(*retried, "call")), 2.0);
}

TEST(replaying_a_trace_gives_the_same_result_without_calling_the_model) {
    const LoadedProgram l = must_load(kTriage);
    ScriptClient real;
    real.replies = {R"({"kind":"invoice","amount":50})", R"({"ok":true})", R"({"kind":"complaint","amount":0})", R"({"priority":"high"})"};
    VectorSink sink, trace;
    const std::vector<Input> docs = {{"a", "one"}, {"b", "two"}};
    batch(*l.program, docs, real, {}, {}, sink, nullptr, {}, {}, &trace);

    ReplayEngine replay(trace.contents());
    CHECK_EQ(replay.recorded_count(), std::size_t{4});
    VectorSink again;
    const BatchSummary s = batch(*l.program, docs, replay, {}, {}, again);
    CHECK(!s.error);
    CHECK_EQ(again.lines.size(), sink.lines.size());
    for (std::size_t i = 0; i < sink.lines.size(); ++i) {
        // The same except for the seconds.
        auto a = parse(sink.lines[i]);
        auto b = parse(again.lines[i]);
        const char* key = get(*a, "response") ? "response" : "output";  // document lines / step lines
        CHECK(get(*a, key) && get(*b, key) && *get(*a, key) == *get(*b, key));
        CHECK_EQ(*as_string(get(*a, "status")), *as_string(get(*b, "status")));
    }
}

TEST(replaying_with_a_different_prompt_stops_and_explains_it) {
    const LoadedProgram l = must_load(kTriage);
    ScriptClient real;
    real.replies = {R"({"kind":"other","amount":0})"};
    VectorSink sink, trace;
    batch(*l.program, {{"a", "one"}}, real, {}, {}, sink, nullptr, {}, {}, &trace);
    ReplayEngine replay(trace.contents());
    VectorSink again;
    const BatchSummary s = batch(*l.program, {{"a", "ANOTHER DOCUMENT"}}, replay, {}, {}, again);
    CHECK(s.error.has_value());
    CHECK(s.error->msg.find("has no recorded response for this prompt") != std::string::npos);
}

TEST(a_trace_with_the_same_prompt_repeated_returns_the_responses_in_order) {
    ScriptClient real;
    real.replies = {R"({"n":1})", R"({"n":2})"};
    Request req;
    req.model = "m";
    req.prompt = "same";
    VectorSink trace;
    for (int i = 0; i < 2; ++i) {
        auto r = real.generate(req);
        trace.write_line(make_trace_line("d", "s", i + 1, {"model", "m", "same", r->content, "", "ok", 0, 0, 0}));
    }
    ReplayEngine replay(trace.contents());
    CHECK_EQ(replay.generate(req)->content, std::string(R"({"n":1})"));
    CHECK_EQ(replay.generate(req)->content, std::string(R"({"n":2})"));
    CHECK(!replay.generate(req).has_value());
}

TEST(explain_tells_the_path_the_reason_and_the_calls) {
    const LoadedProgram l = must_load(kTwoSteps);
    ScriptClient c;
    c.replies = {R"({"base":100,"vat":21})", R"({"total":5})"};
    VectorSink sink, trace;
    batch(*l.program, {{"fra1", "invoice text"}}, c, {}, {}, sink, nullptr, {}, {}, &trace);
    const std::string text = explain_input(sink.contents(), trace.contents(), "fra1");
    CHECK(text.find("rejected") != std::string::npos);
    CHECK(text.find("extract → total") != std::string::npos);
    CHECK(text.find("step total  rejected") != std::string::npos);
    CHECK(text.find("extract.base=100") != std::string::npos);
    CHECK(text.find("invoice text") != std::string::npos);  // the complete prompt from the trace
    CHECK(text.find("why it was not valid") != std::string::npos);
    CHECK(explain_input(sink.contents(), "", "missing").empty());
    // Without a trace, only what the output file has.
    CHECK(explain_input(sink.contents(), "", "fra1").find("Calls, from the trace") == std::string::npos);
}

// --- comparing flows ---

TEST(sign_test_known_values) {
    // Binomial(n, 1/2): P(X<=k) with values computed by hand.
    CHECK(std::abs(binomial_cdf_half(10, 0) - 1.0 / 1024) < 1e-12);
    CHECK(std::abs(binomial_cdf_half(10, 2) - 56.0 / 1024) < 1e-12);
    CHECK(std::abs(binomial_cdf_half(4, 4) - 1.0) < 1e-12);
    // two-sided p = 2·P(X<=min)
    CHECK(std::abs(sign_test_p(0, 10) - 2.0 / 1024) < 1e-12);
    CHECK(std::abs(sign_test_p(10, 0) - 2.0 / 1024) < 1e-12);
    CHECK(std::abs(sign_test_p(2, 8) - 2.0 * 56.0 / 1024) < 1e-12);
    CHECK_EQ(sign_test_p(5, 5), 1.0);   // tie: p is clipped to 1
    CHECK_EQ(sign_test_p(0, 0), 1.0);   // without discordant cases there is no evidence of anything
    // symmetric
    for (int a = 0; a < 15; ++a) {
        for (int b = 0; b < 15; ++b) CHECK(std::abs(sign_test_p(a, b) - sign_test_p(b, a)) < 1e-12);
    }
    // 9 against 3: n = 12, P(X<=3) = (1+12+66+220)/4096 → p = 598/4096
    CHECK(std::abs(sign_test_p(9, 3) - 598.0 / 4096) < 1e-12);
    // With a large n it neither overflows nor gives NaN
    const double big = sign_test_p(400, 300);
    CHECK(big > 0 && big < 0.001);
}

TEST(comparing_measurements_pairs_by_case) {
    Measurement a, b;
    a.outcome_by_id = {{"c1", "correct"}, {"c2", "correct"}, {"c3", "rejected"}, {"c4", "wrong"}};
    b.outcome_by_id = {{"c1", "correct"}, {"c2", "wrong"}, {"c3", "correct"}, {"c4", "correct"}};
    const auto c = compare_measurements(a, b);
    CHECK(c.has_value());
    CHECK_EQ(c->both, 1);
    CHECK_EQ(c->only_a, 1);
    CHECK_EQ(c->only_b, 2);
    CHECK_EQ(c->neither, 0);

    b.outcome_by_id.erase("c4");
    CHECK(!compare_measurements(a, b).has_value());
    b.outcome_by_id["other"] = "correct";
    const auto mismatch = compare_measurements(a, b);
    CHECK(!mismatch.has_value());
    CHECK(mismatch.error().msg.find("`c4`") != std::string::npos);
}

// --- lists and `over` ---

const std::string kMapReduce = R"(flow summary
step divide
  model = "m1"
  prompt = "Divide into topics: {input}"
  output = { topics: list(string, 4) }
  check = len(topics) >= 1
step summarize
  model = "m2"
  over = divide.topics
  prompt = "Summarize in one sentence: {item}"
  output = { sentence: string }
  check = len(sentence) > 2
step join
  model = "m3"
  prompt = "Join these sentences ({divide.topics}) into a headline:\n{summarize.sentence}"
  output = { headline: string }
  check = len(summarize.sentence) == len(divide.topics)
)";

TEST(a_list_is_declared_with_type_and_maximum) {
    const LoadedProgram l = must_load(kMapReduce);
    const OutputField& f = l.program->steps[0].output[0];
    CHECK(f.type == FieldType::List);
    CHECK(f.elem == FieldType::String);
    CHECK_EQ(f.max_items, 4);
}

TEST(a_list_of_enum_carries_its_options) {
    const LoadedProgram l = must_load("flow f\nstep a\n  model = \"m\"\n  prompt = \"{input}\"\n  output = { t: list(enum(\"x\", \"y\"), 3) }\n  check = len(t) >= 0\n");
    CHECK(l.program->steps[0].output[0].elem == FieldType::Enum);
    CHECK_EQ(l.program->steps[0].output[0].options.size(), std::size_t{2});
}

TEST(malformed_lists_give_clear_errors) {
    const std::string head = "flow f\nstep a\n  model = \"m\"\n  prompt = \"{input}\"\n  output = { t: ";
    const std::string tail = " }\n  check = true\n";
    CHECK_ERR(load_program(head + "list(string)" + tail), "needs a maximum number of items");
    CHECK_ERR(load_program(head + "list(string, 0)" + tail), "between 1 and 64");
    CHECK_ERR(load_program(head + "list(string, 99)" + tail), "between 1 and 64");
    CHECK_ERR(load_program(head + "list(list(string, 2), 3)" + tail), "cannot contain lists");
    CHECK_ERR(load_program(head + "list(float, 3)" + tail), "type `float` is unknown");
}

TEST(over_requires_a_list_from_an_earlier_step) {
    const std::string head = "flow f\nstep a\n  model = \"m\"\n  prompt = \"{input}\"\n  output = { n: number, t: list(string, 3) }\n  check = n > 0\n";
    const std::string body = "  model = \"m\"\n  prompt = \"{item}\"\n  output = { y: string }\n  check = len(y) > 0\n";
    CHECK_ERR(load_program(head + "step b\n  over = a.n\n" + body), "`over` needs a list");
    CHECK_ERR(load_program(head + "step b\n  over = a.nothing\n" + body), "does not exist in the output of step `a`");
    CHECK_ERR(load_program(head + "step b\n  over = zzz.t\n" + body), "is not a step");
    CHECK_ERR(load_program(head + "step b\n  prompt = \"{item}\"\n  model = \"m\"\n  output = { y: string }\n  check = len(y) > 0\n"), "`{item}` only exists in a step with `over`");
    CHECK_ERR(load_program(head + "step b\n  over = a.t\n  model = \"m\"\n  prompt = \"{item}\"\n  output = { y: list(string, 2) }\n  check = true\n"), "there are no lists of lists");
}

TEST(what_a_step_with_over_publishes_are_lists) {
    const LoadedProgram l = must_load(kMapReduce);
    const Step& s = l.program->steps[1];
    CHECK_EQ(s.published.size(), std::size_t{1});
    CHECK(s.published[0].type == FieldType::List);
    CHECK_EQ(s.published[0].max_items, 4);
    // a step with over and a later step that uses len(list) validate; {b.y} is a list, not a text
    const std::string head = "flow f\nstep a\n  model = \"m\"\n  prompt = \"{input}\"\n  output = { t: list(string, 3) }\n  check = len(t) > 0\nstep b\n  over = a.t\n  model = \"m\"\n  prompt = \"{item}\"\n  output = { y: string }\n  check = len(y) > 0\n";
    CHECK_ERR(load_program(head + "step c\n  model = \"m\"\n  prompt = \"{b.y}\"\n  output = { z: number }\n  check = len(b.y) > 1 and b.y == \"x\"\n"), "compares values of the same type");
}

TEST(the_worst_case_of_over_multiplies_by_the_maximum_of_the_list) {
    const LoadedProgram l = must_load(kMapReduce);
    // divide (1) + summarize (4 items × 1) + join (1)
    CHECK_EQ(l.program->worst_llm_calls, 6);
}

TEST(over_runs_the_step_once_per_item_and_publishes_lists) {
    const LoadedProgram l = must_load(kMapReduce);
    ScriptClient c;
    c.replies = {R"({"topics":["prices","deadlines","warranty"]})", R"({"sentence":"Prices go up."})", R"({"sentence":"Deadlines get shorter."})",
                 R"({"sentence":"The warranty stays."})", R"({"headline":"Everything changes"})"};
    VectorSink sink;
    const BatchSummary s = batch(*l.program, {{"d1", "long text"}}, c, {}, {}, sink);
    CHECK(!s.error);
    CHECK_EQ(s.accepted_first, 1);
    CHECK_EQ(c.seen.size(), std::size_t{5});
    CHECK(c.seen[1].prompt.find("Summarize in one sentence: prices") != std::string::npos);
    CHECK(c.seen[3].prompt.find("Summarize in one sentence: warranty") != std::string::npos);
    // {divide.topics} and {summarize.sentence} are written one item per line
    CHECK(c.seen[4].prompt.find("(prices\ndeadlines\nwarranty)") != std::string::npos);
    CHECK(c.seen[4].prompt.find("Prices go up.\nDeadlines get shorter.\nThe warranty stays.") != std::string::npos);
    auto doc = parse(sink.lines.back());
    const Json* out = get(*doc, "response");
    CHECK(out != nullptr);
    const auto* sentences = std::get_if<Json::Array>(&get(*out, "sentence")->v);
    CHECK(sentences != nullptr && sentences->size() == 3);
}

TEST(an_empty_list_does_not_call_the_model_in_the_step_with_over) {
    std::string text = kMapReduce;
    text.replace(text.find("len(topics) >= 1"), 16, "len(topics) >= 0");
    const LoadedProgram l = must_load(text);
    ScriptClient c;
    c.replies = {R"({"topics":[]})", R"({"headline":"nothing"})"};
    VectorSink sink;
    const BatchSummary s = batch(*l.program, {{"d1", "x"}}, c, {}, {}, sink);
    CHECK_EQ(s.accepted_first, 1);
    CHECK_EQ(c.seen.size(), std::size_t{2});  // divide and join: summarize has no items
}

TEST(if_an_item_is_rejected_the_whole_step_is_rejected) {
    const LoadedProgram l = must_load(kMapReduce);
    ScriptClient c;
    c.replies = {R"({"topics":["a","b"]})", R"({"sentence":"ok ok"})", R"({"sentence":"x"})"};  // the 2nd one fails the check (len > 2)
    VectorSink sink;
    const BatchSummary s = batch(*l.program, {{"d1", "x"}}, c, {}, {}, sink);
    CHECK_EQ(s.rejected, 1);
    CHECK(sink.contents().find("item 2 of 2") != std::string::npos);
}

TEST(the_model_cannot_exceed_the_maximum_of_the_list) {
    std::string text = kMapReduce;
    text.replace(text.find("check = len(topics) >= 1"), 24, "check = len(topics) >= 1\n  retry = 1");
    const LoadedProgram l = must_load(text);
    ScriptClient c;
    c.replies = {R"({"topics":["a","b","c","d","e"]})", R"({"topics":["a"]})", R"({"sentence":"one sentence"})", R"({"headline":"finish"})"};
    VectorSink sink;
    const BatchSummary s = batch(*l.program, {{"d1", "x"}}, c, {}, {}, sink);
    CHECK(c.seen.size() >= 2);
    if (c.seen.size() < 2) return;
    // the first attempt has 5 items (maximum 4): it is retried with the reason
    CHECK(c.seen[1].prompt.find("has 5 items and the maximum is 4") != std::string::npos);
    CHECK_EQ(s.accepted_retry, 1);
}

TEST(an_item_of_another_type_is_rejected) {
    OutputField f = OutputField::list_of(field_of(FieldType::Number), 3);
    f.name = "n";
    CHECK(!validate_response(*parse(R"({"n":[1,2,3]})"), {f}).has_value());
    CHECK(validate_response(*parse(R"({"n":[1,"two"]})"), {f})->find("item 2 of `n` must be a number") != std::string::npos);
    CHECK(validate_response(*parse(R"({"n":"one"})"), {f})->find("must be a list") != std::string::npos);
}

TEST(the_schema_of_a_list_is_an_array_with_a_maximum) {
    OutputField f = OutputField::list_of(field_of(FieldType::Number), 3);
    f.name = "n";
    const std::string schema = dump(to_json_schema({f}));
    CHECK(schema.find("\"type\":\"array\"") != std::string::npos);
    CHECK(schema.find("\"maxItems\":3") != std::string::npos);
    CHECK(schema.find("\"items\":{\"type\":\"number\"}") != std::string::npos);
}


// --- split: dividing the text inside the language ---

namespace {
const std::string kSplitFlow = R"(flow chunks
step look
  model = "m"
  over = split(input, 200, 4)
  prompt = "{item}"
  output = { n: number }
step finish
  model = "m"
  prompt = "{look.n} {input}"
  output = { total: number }
)";
}

TEST(split_divides_without_losing_anything_or_breaking_characters) {
    std::string text;
    for (int i = 0; i < 30; ++i) text += "Párrafo ñ " + std::to_string(i) + ". Another sentence here.\n\n";
    text += std::string(900, 'x') + std::string("ññññññññññññññññññññññññññññññññññññññññññññññññññññññññññññññññññññññññññññññññññññññññññññññññññññññ");
    for (const std::size_t limit : {50u, 201u, 1000u}) {
        std::string joined;
        for (const std::string& part : split_text(text, limit)) {
            CHECK(part.size() <= limit);
            CHECK(!part.empty());
            CHECK((static_cast<unsigned char>(part[0]) & 0xC0) != 0x80);
            joined += part;
        }
        CHECK_EQ(joined, text);
    }
    CHECK(split_text("", 100).empty());
}

TEST(over_split_calls_once_per_chunk_and_publishes_lists) {
    const LoadedProgram l = load_program(kSplitFlow);
    CHECK(l.ok());
    if (!l.ok()) return;
    CHECK_EQ(l.program->worst_llm_calls, 5);
    const std::string text = std::string(150, 'a') + "\n\n" + std::string(150, 'b');
    FakeEngine fake({FakeEngine::say(R"({"n":1})"), FakeEngine::say(R"({"n":2})"), FakeEngine::say(R"({"total":3})")});
    const auto r = run_input(*l.program, fake, {"d", text});
    CHECK(r.has_value() && r->accepted);
    CHECK_EQ(fake.seen.size(), std::size_t{3});
    CHECK_EQ(fake.seen[0].prompt, std::string(150, 'a') + "\n\n");
    CHECK_EQ(fake.seen[2].prompt, "1\n2 " + text);
}

TEST(over_split_rejects_if_there_are_more_chunks_than_the_maximum) {
    const LoadedProgram l = load_program(kSplitFlow);
    FakeEngine fake;
    const auto r = run_input(*l.program, fake, {"d", std::string(2000, 'a')});
    CHECK(r.has_value() && !r->accepted);
    CHECK(r->reason.find("it is not processed halfway") != std::string::npos);
    CHECK(fake.seen.empty());
}

TEST(malformed_split_gives_clear_errors) {
    const auto first_error = [](const std::string& over) {
        const LoadedProgram l = load_program("flow f\nstep a\n  model = \"m\"\n  over = " + over +
                                             "\n  prompt = \"{item}\"\n  output = { n: number }\n  check = n > 0\n");
        for (const Diagnostic& d : l.diagnostics) {
            if (!d.warning) return d.msg;
        }
        return std::string();
    };
    CHECK(first_error("split(input, 1500, 8)").empty());
    CHECK(first_error("split(input, 10, 8)").find("between 200 and 32000") != std::string::npos);
    CHECK(first_error("split(input, 1500, 65)").find("between 1 and 64") != std::string::npos);
    CHECK(first_error("split(input)").find("needs") != std::string::npos);
    CHECK(first_error("split(other.field, 1500, 8)").find("is not a step") != std::string::npos);
    CHECK(first_error("input").find("split(input, 1500, 32)") != std::string::npos);
}

int main() { return minitest::run_all(); }
