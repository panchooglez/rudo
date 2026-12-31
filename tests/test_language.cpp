// test_language.cpp · named models, shared texts, declared types, objects, joined branches and flows
// that call other flows.
#include <cstdlib>
#include <map>
#include <string>

#include "core/text.hpp"
#include "lang/schema.hpp"
#include "minitest.hpp"
#include "runtime/explain.hpp"
#include "support.hpp"

using namespace rudo;

namespace {

using Files = std::map<std::string, std::string>;

LoadedProgram load(const std::string& text, const Files& flows = {}, ModelAliases models = {}) {
    LoadOptions options;
    options.models = std::move(models);
    options.read_flow = [flows](const std::string& name) -> std::optional<std::string> {
        const auto it = flows.find(name);
        return it == flows.end() ? std::nullopt : std::optional(it->second);
    };
    return load_program(text, options);
}

std::string errors_of(const LoadedProgram& l) {
    std::string all;
    for (const Diagnostic& d : l.diagnostics) {
        if (!d.warning) all += std::to_string(d.line) + ": " + d.msg + "\n";
    }
    return all;
}

Program must_load(const std::string& text, const Files& flows = {}, ModelAliases models = {}) {
    LoadedProgram l = load(text, flows, std::move(models));
    if (!l.ok()) {  // the rest of the test makes no sense without the flow
        std::printf("    the test flow does not load:\n%s", errors_of(l).c_str());
        std::exit(1);
    }
    return std::move(*l.program);
}

#define CHECK_ERROR(loaded, part)                                                             \
    do {                                                                                      \
        const std::string errors = errors_of(loaded);                                         \
        CHECK_MSG(contains(errors, part), "missing `" + std::string(part) + "`; got:\n" + errors); \
    } while (false)

std::vector<Result<Reply>> replies(const std::vector<std::string>& texts) {
    std::vector<Result<Reply>> all;
    for (const std::string& text : texts) all.push_back(FakeEngine::say(text));
    return all;
}

std::string response_of(const Result<ProgramResult>& r) {
    if (!r) return "error: " + r.error().msg;
    return r->accepted ? dump(r->output) : "rejected: " + r->reason;
}

const std::string kOneStep = "flow f\nstep a\n  model = \"small\"\n  prompt = \"{input}\"\n  output = { n: number }\n  check = n > 0\n";

}  // namespace

// --- named models ---

TEST(a_model_name_is_replaced_by_its_model) {
    CHECK_EQ(must_load(kOneStep, {}, {{"small", "qwen3:4b"}}).steps[0].model, std::string("qwen3:4b"));
    CHECK_EQ(must_load(kOneStep).steps[0].model, std::string("small"));  // not declared: it is the name of a model
    const std::string fallback = kOneStep + "  fallback_model = \"big\"\n";
    CHECK_EQ(*must_load(fallback, {}, {{"big", "qwen3:14b"}}).steps[0].fallback_model, std::string("qwen3:14b"));
}

TEST(another_model_changes_the_identity_of_the_flow) {
    CHECK(program_identity(must_load(kOneStep, {}, {{"small", "x"}})) != program_identity(must_load(kOneStep, {}, {{"small", "y"}})));
}

// --- shared texts ---

TEST(a_shared_text_goes_into_every_prompt_that_names_it) {
    const Program p = must_load(R"(flow f
text tone = """
Be brief. Write {{ and }} as they are.
"""
step a
  model = "m"
  prompt = "{tone} {input}"
  output = { n: number }
  check = n > 0
step b
  model = "m"
  prompt = "{tone} {a.n}"
  output = { m: number }
  check = m > 0
)");
    FakeEngine engine(replies({R"({"n":1})", R"({"m":2})"}));
    CHECK_EQ(response_of(run_input(p, engine, {"d", "hello"})), std::string(R"({"n":1,"m":2})"));
    CHECK_EQ(engine.seen[0].prompt, std::string("Be brief. Write { and } as they are. hello"));
    CHECK_EQ(engine.seen[1].prompt, std::string("Be brief. Write { and } as they are. 1"));
}

TEST(shared_texts_have_clear_errors) {
    const std::string step = "step a\n  model = \"m\"\n  prompt = \"{tone} {input}\"\n  output = { n: number }\n";
    CHECK_ERROR(load("flow f\n" + step), "`{tone}` is not a valid placeholder");
    CHECK(!load("flow f\ntext tone = \"a\"\ntext tone = \"b\"\n" + step).ok());
    CHECK(!load("flow f\ntext input = \"a\"\n" + step).ok());
}

// --- declared types and lists of objects ---

const std::string kLines = R"(flow lines
type line = { name: string, amount: number }
step read
  model = "m"
  prompt = "{input}"
  output = { lines: list(line, 3) }
  check = len(lines) > 0
step label
  model = "m"
  over = read.lines
  prompt = "{item.name} costs {item.amount}"
  output = { kind: enum("tool", "paper") }
  check = item.amount > 0
step close
  model = "m"
  over = label
  prompt = "{item.kind}"
  output = { ok: bool }
  check = ok
)";

TEST(a_list_of_objects_is_read_checked_and_walked) {
    const Program p = must_load(kLines);
    CHECK_EQ(p.worst_llm_calls, 7);
    FakeEngine engine(replies({R"({"lines":[{"name":"Drill","amount":80},{"name":"Paper","amount":5}]})", R"({"kind":"tool"})", R"({"kind":"paper"})",
                               R"({"ok":true})", R"({"ok":true})"}));
    const auto r = run_input(p, engine, {"d", "x"});
    CHECK_EQ(response_of(r), std::string(R"({"lines":[{"name":"Drill","amount":80},{"name":"Paper","amount":5}],"kind":["tool","paper"],"ok":[true,true]})"));
    CHECK_EQ(engine.seen.size(), std::size_t{5});
    if (engine.seen.size() < 5) return;
    CHECK_EQ(engine.seen[1].prompt, std::string("Drill costs 80"));
    CHECK_EQ(engine.seen[4].prompt, std::string("paper"));  // `over = label`: the items of that step
}

TEST(the_check_sees_the_fields_of_the_item) {
    const Program p = must_load(kLines);
    FakeEngine engine(replies({R"({"lines":[{"name":"Gift","amount":0}]})", R"({"kind":"tool"})"}));
    CHECK(contains(response_of(run_input(p, engine, {"d", "x"})), "step `label`: item 1 of 1"));
}

TEST(the_schema_of_an_object_is_strict_and_problems_are_located) {
    const std::vector<OutputField> output = must_load(kLines).steps[0].output;
    const std::string schema = dump(to_json_schema(output));
    CHECK(contains(schema, R"("items":{"type":"object")"));
    CHECK(contains(schema, R"("required":["name","amount"])"));
    CHECK(!validate_response(*parse(R"({"lines":[{"name":"a","amount":1}]})"), output));
    const auto problem = validate_response(*parse(R"({"lines":[{"name":"a","amount":"1"}]})"), output);
    CHECK_MSG(problem && contains(*problem, "amount"), problem.value_or("no problem"));
    CHECK(validate_response(*parse(R"({"lines":[{"name":"a"}]})"), output));
    CHECK(validate_response(*parse(R"({"lines":[{"name":"a","amount":1,"x":1}]})"), output));
}

TEST(objects_have_clear_errors) {
    const auto with_type = [](const std::string& type) {
        return load("flow f\nstep a\n  model = \"m\"\n  prompt = \"{input}\"\n  output = { x: " + type + " }\n");
    };
    CHECK_ERROR(with_type("list({ a: list(string, 2) }, 3)"), "there are no lists inside lists");
    CHECK_ERROR(with_type("list(line, 3)"), "`line` is unknown");
    std::string wrong_field = kLines;
    wrong_field.replace(wrong_field.find("{item.name}"), 11, "{item.nam}");
    CHECK_ERROR(load(wrong_field), "`nam` does not exist in the item (available: name, amount)");
}

TEST(over_a_step_needs_a_step_with_over) {
    std::string text = kLines;
    text.replace(text.find("over = label"), 12, "over = read");
    CHECK_ERROR(load(text), "`over` expects a list from an earlier step");
}

// --- joining branches ---

const std::string kBranches = R"(flow branches
step sort
  model = "m"
  prompt = "{input}"
  output = { kind: enum("a", "b") }
  next = match kind { "a" -> left  "b" -> right }
step left
  model = "m"
  prompt = "left {input}"
  output = { total: number }
  check = total > 0
  next = close
step right
  model = "m"
  prompt = "right {input}"
  output = { total: number }
  check = total > 0
step close
  model = "m"
  prompt = "total: {left.total | right.total}"
  output = { twice: number }
  check = twice == 2 * (left.total | right.total)
)";

TEST(alternatives_join_the_branches_again) {
    const Program p = must_load(kBranches);
    for (const char* kind : {"a", "b"}) {
        FakeEngine engine(replies({std::string(R"({"kind":")") + kind + "\"}", R"({"total":7})", R"({"twice":14})"}));
        const auto r = run_input(p, engine, {"d", "x"});
        CHECK_MSG(r && r->accepted, response_of(r));
        CHECK_EQ(engine.seen.back().prompt, std::string("total: 7"));
    }
    FakeEngine engine(replies({R"({"kind":"a"})", R"({"total":7})", R"({"twice":15})"}));
    CHECK(contains(response_of(run_input(p, engine, {"d", "x"})), "step `close`"));
}

TEST(alternatives_must_cover_every_path_with_one_type) {
    std::string one = kBranches;
    one.replace(one.find("{left.total | right.total}"), 26, "{left.total}");
    CHECK_ERROR(load(one), "write both: `a.field | b.field`");

    std::string types = kBranches;
    types.replace(types.find("output = { total: number }\n  check = total > 0\n  next"), 45, "output = { total: string }\n  check = len(total) > 0");
    CHECK(!load(types).ok());

    std::string skipping = kBranches;
    skipping.replace(skipping.find("\"b\" -> right"), 12, "\"b\" -> close");
    CHECK(!load(skipping).ok());
}

TEST(the_output_of_a_flow_is_what_every_path_gives) {
    const Program p = must_load(kBranches);
    std::vector<std::string> names;
    for (const OutputField& f : p.output) names.push_back(f.name);
    CHECK_EQ(join(names), std::string("kind, total, twice"));
}

// --- flows that call flows ---

const std::string kCalled = R"(flow classify
step read
  model = "m"
  prompt = "classify: {input}"
  output = { kind: enum("a", "b") }
  check = kind == "a" or kind == "b"
step rate
  model = "m"
  prompt = "rate: {read.kind}"
  output = { score: number }
  check = score > 0
)";

const std::string kCaller = R"(flow main
step cut
  model = "m"
  prompt = "{input}"
  output = { parts: list(string, 3) }
  check = len(parts) > 0
step each
  flow = "classify"
  over = cut.parts
step whole
  flow = "classify"
  input = "all of {input}"
  check = score < 10
)";

TEST(a_flow_calls_another_as_one_more_step) {
    const Program p = must_load(kCaller, {{"classify", kCalled}});
    CHECK_EQ(p.worst_llm_calls, 1 + 3 * 2 + 2);
    FakeEngine engine(replies({R"({"parts":["x","y"]})", R"({"kind":"a"})", R"({"score":1})", R"({"kind":"b"})", R"({"score":2})", R"({"kind":"a"})", R"({"score":3})"}));
    VectorSink out, trace;
    RunEnv env;
    env.journal = &out;
    env.trace = &trace;
    const auto r = run_input(p, engine, {"d", "text"}, env);
    CHECK_EQ(response_of(r), std::string(R"({"parts":["x","y"],"kind":"a","score":3})"));
    CHECK_EQ(engine.seen[1].prompt, std::string("classify: x"));
    CHECK_EQ(engine.seen[5].prompt, std::string("classify: all of text"));
    CHECK_EQ(r->calls, 7);

    // The inner steps are recorded under `<input>/<step>` and are not repeated.
    CHECK(contains(out.contents(), R"("d/each#1")"));
    CHECK(contains(out.contents(), R"("d/whole")"));
    const StepDoneMap done = read_steps(out.contents());
    FakeEngine nobody;
    RunEnv resumed;
    resumed.steps_done = &done;
    CHECK_EQ(response_of(run_input(p, nobody, {"d", "text"}, resumed)), response_of(r));
    CHECK(nobody.seen.empty());
}

TEST(with_over_the_lists_of_the_called_flow_stay_inside_it) {
    const Files flows{{"lines", "flow lines\nstep write\n  model = \"m\"\n  prompt = \"{input}\"\n  output = { rows: list(string, 3) }\n  check = len(rows) > 0\n"
                                "step join\n  model = \"m\"\n  prompt = \"{write.rows}\"\n  output = { text: string }\n  check = len(text) > 0\n"}};
    const std::string cut = "flow main\nstep cut\n  model = \"m\"\n  prompt = \"{input}\"\n  output = { parts: list(string, 3) }\n  check = true\n";
    const Program p = must_load(cut + "step each\n  flow = \"lines\"\n  over = cut.parts\n", flows);
    FakeEngine engine(replies({R"({"parts":["x","y"]})", R"({"rows":["1","2"]})", R"({"text":"a"})", R"({"rows":["3"]})", R"({"text":"b"})"}));
    CHECK_EQ(response_of(run_input(p, engine, {"d", "text"}, {})), std::string(R"({"parts":["x","y"],"text":["a","b"]})"));
    CHECK_EQ(engine.seen[2].prompt, std::string("1\n2"));
    CHECK_ERROR(load(cut + "step each\n  flow = \"lines\"\n  over = cut.parts\n  check = len(rows) > 0\n", flows), "rows");
}

TEST(an_interruption_inside_a_called_flow_continues_there) {
    const Program p = must_load(kCaller, {{"classify", kCalled}});
    FakeEngine first(replies({R"({"parts":["x"]})", R"({"kind":"a"})"}));  // then it runs out: like a crash
    VectorSink out;
    RunEnv env;
    env.journal = &out;
    CHECK(!run_input(p, first, {"d", "text"}, env));
    const StepDoneMap done = read_steps(out.contents());
    FakeEngine second(replies({R"({"score":1})", R"({"kind":"a"})", R"({"score":3})"}));
    env.steps_done = &done;
    const auto r = run_input(p, second, {"d", "text"}, env);
    CHECK_MSG(r && r->accepted, response_of(r));
    CHECK_EQ(second.seen[0].prompt, std::string("rate: a"));
}

TEST(a_rejection_of_the_called_flow_rejects_the_step) {
    const Program p = must_load(kCaller, {{"classify", kCalled}});
    FakeEngine engine(replies({R"({"parts":["x"]})", R"({"kind":"a"})", R"({"score":0})"}));
    const std::string response = response_of(run_input(p, engine, {"d", "text"}));
    CHECK_MSG(contains(response, "step `each`: item 1 of 1: step `rate`"), response);
}

TEST(the_check_of_the_step_judges_the_called_flow) {
    const Program p = must_load(kCaller, {{"classify", kCalled}});
    FakeEngine engine(replies({R"({"parts":["x"]})", R"({"kind":"a"})", R"({"score":1})", R"({"kind":"a"})", R"({"score":11})"}));
    const std::string response = response_of(run_input(p, engine, {"d", "text"}));
    CHECK_MSG(contains(response, "step `whole`: ") && contains(response, "score=11"), response);
}

TEST(changing_the_called_flow_changes_the_identity_of_the_caller) {
    std::string edited = kCalled;
    edited.replace(edited.find("rate: "), 6, "score: ");
    CHECK(program_identity(must_load(kCaller, {{"classify", kCalled}})) != program_identity(must_load(kCaller, {{"classify", edited}})));
}

TEST(calls_between_flows_have_clear_errors_and_no_cycles) {
    CHECK_ERROR(load(kCaller), "`classify`");
    CHECK_ERROR(load(kCaller, {{"classify", "flow classify\nstep a\n  modle = 1\n"}}), "classify");
    const std::string self = "flow f\nstep a\n  flow = \"f2\"\n";
    const LoadedProgram cycle = load(self, {{"f2", "flow f2\nstep b\n  flow = \"f3\"\n"}, {"f3", "flow f3\nstep c\n  flow = \"f2\"\n"}});
    CHECK_ERROR(cycle, "f2");
    CHECK(!cycle.ok());
}

TEST(the_maximum_of_each_kind_of_call_is_told_apart) {
    // The left branch has most calls and the right one most calls to the model.
    const Program p = must_load(R"(flow f
step pick
  model  = "m"
  prompt = "{input}"
  output = { way: enum("left", "right") }
  check  = true
  next   = match way { "left" -> run "right" -> ask }
step run
  exec    = "p"
  effects = pure
  retry   = 6
  output  = { n: number }
  check   = n > 0
  next    = end
step ask
  model  = "m"
  prompt = "{input}"
  retry  = 1
  output = { n: number }
  check  = n > 0
)");
    CHECK_EQ(p.worst_llm_calls, 3);
    CHECK_EQ(p.worst_exec_calls, 7);
    CHECK_EQ(p.worst_calls, 8);  // no path makes the 10
}

TEST(a_long_call_counts_for_the_maximum_of_the_caller) {
    std::string caller = kCaller;
    caller.replace(caller.find("list(string, 3)"), 15, "list(string, 64)");
    std::string called = kCalled;
    for (int at = 0; (at = static_cast<int>(called.find("  check", static_cast<std::size_t>(at)))) >= 0; at += 20) called.insert(static_cast<std::size_t>(at), "  retry = 2\n");
    CHECK_ERROR(load(caller, {{"classify", called}}), "and the maximum is 256");
}

TEST(explain_shows_the_steps_of_the_called_flow) {
    const Program p = must_load("flow main\nstep whole\n  flow = \"classify\"\n", {{"classify", kCalled}});
    FakeEngine engine(replies({R"({"kind":"a"})", R"({"score":0})"}));
    VectorSink out;
    batch(p, {{"d", "text"}}, engine, {}, {}, out);
    const std::string text = explain_input(out.contents(), "", "d");
    CHECK_MSG(contains(text, "whole/read") && contains(text, "whole/rate"), text);
}

// --- routes in a step with `over` ---

TEST(a_route_of_a_step_with_over_sees_its_lists) {
    const auto with_condition = [](const std::string& condition) {
        return load("flow f\nstep a\n  model = \"m\"\n  over = split(input, 200, 4)\n  prompt = \"{item}\"\n  output = { n: number }\n  check = n > 0\n"
                    "  next = when " + condition + " -> b  else -> end\n"
                    "step b\n  model = \"m\"\n  prompt = \"{a.n}\"\n  output = { t: number }\n  check = t > 0\n");
    };
    CHECK_MSG(with_condition("len(n) > 1").ok(), errors_of(with_condition("len(n) > 1")));
    CHECK(!with_condition("n > 1").ok());         // after the step, `n` is a list
    CHECK(!with_condition("len(item) > 1").ok());  // and there is no item
}

// --- inputs with fields and JSON data ---

constexpr const char* kPrice = R"(flow price
input = { zone: enum("near", "far"), weights: list(number, 4), note: string }
step rate
  model  = "m"
  over   = input.weights
  prompt = "{input.zone} {item}"
  output = { cost: number }
  check  = cost >= 0
)";

Program calling_price(const std::string& input) { return must_load("flow main\ninput = { place: enum(\"near\"), kilos: list(number, 3), text: string }\nstep whole\n  flow = \"price\"\n  input = " + input + "\n", {{"price", kPrice}}); }
std::string errors_calling_price(const std::string& input) {
    return errors_of(load("flow main\ninput = { place: enum(\"near\"), kilos: list(number, 5), text: string }\nstep whole\n  flow = \"price\"\n  input = " + input + "\n", {{"price", kPrice}}));
}

TEST(a_flow_with_fields_can_call_another_one) {
    const Program p = calling_price(R"({ zone: input.place, weights: input.kilos, note: "x" })");
    FakeEngine engine(replies({R"({"cost":1})", R"({"cost":2})"}));
    const auto r = run_input(p, engine, {"d", R"({"place":"near","kilos":[3,4.5],"text":"t"})"});
    CHECK_EQ(response_of(r), std::string(R"({"cost":[1,2]})"));
    CHECK_EQ(engine.seen.at(1).prompt, std::string("near 4.5"));
}

TEST(what_is_sent_to_a_flow_is_checked_on_load) {
    CHECK(contains(errors_calling_price(R"({ zone: input.place, weights: input.kilos, note: "x" })"), "`input.kilos` is a list with other values"));  // up to 5 items, not 4
    CHECK(contains(errors_calling_price(R"({ zone: input.text, note: 3, other: input.text })"), "`input.text` is a text"));
    CHECK(contains(errors_calling_price(R"({ zone: input.text, note: 3, other: input.text })"), "field `note` must be a text"));
    CHECK(contains(errors_calling_price(R"({ zone: input.text, note: 3, other: input.text })"), "`other` is not in the input of flow `price`"));
    CHECK(contains(errors_calling_price(R"({ zone: input.text, note: 3, other: input.text })"), "missing `weights`"));
    CHECK(contains(errors_calling_price(R"("{input.text}")"), "takes an object with these fields: zone, weights, note"));
}

TEST(errors_in_fields_and_data) {
    const auto with_step = [](const std::string& input, const std::string& stdin_value) {
        return load("flow f\n" + input + "step a\n  exec = \"p\"\n  effects = pure\n  stdin = " + stdin_value + "\n  output = { n: number }\n  check = n > 0\n");
    };
    const std::string fields = "input = { t: string, n: number }\n";
    CHECK_MSG(with_step(fields, "{ input.t, n: input.n, all: input, yes: true, half: 0.5 }").ok(), errors_of(with_step(fields, "{ input.t, n: input.n, all: input, yes: true, half: 0.5 }")));
    const LoadedProgram negative = with_step("", "{ n: -1.5, m: - 2 }");
    CHECK_MSG(negative.ok(), errors_of(negative));
    if (negative.ok()) CHECK_EQ(build_data(negative.program->step(0).data, "", Json::Object{}), std::string(R"({"n":-1.5,"m":-2})"));
    CHECK_ERROR(with_step("", "{ n: -x }"), "must be a reference");
    CHECK_MSG(with_step("", "{ all: input }").ok(), errors_of(with_step("", "{ all: input }")));
    CHECK_ERROR(with_step(fields, "{ input.x }"), "`x` does not exist in the input (available: t, n)");
    CHECK_ERROR(with_step("", "{ input.x }"), "the input is a text and has no fields");
    CHECK_ERROR(with_step(fields, "{ input.t, t: 1 }"), "field `t` is repeated in `stdin`");
    CHECK_ERROR(with_step(fields, "{ i: item }"), "only exists in a step with `over`");
    CHECK_ERROR(with_step(fields, "{ }"), "expected `name: value` or `step.field`");
    CHECK_ERROR(with_step("input = { }\n", "\"\""), "`input` needs at least one field");
}

TEST(the_text_of_a_field_never_reaches_a_command_line) {
    CHECK_ERROR(load("flow f\ninput = { t: string }\nstep a\n  exec = \"p\"\n  effects = pure\n  args = [input.t]\n  output = { n: number }\n  check = n > 0\n"),
                "is free text and cannot go in the arguments");
}

int main() { return minitest::run_all(); }
