// rudo.json (scripts, fingerprints, contexts), input formats and cases without an expected answer.
#include <string>

#include "minitest.hpp"
#include "support.hpp"
#include "core/host.hpp"
#include "core/version.hpp"
#include "project/layout.hpp"
#include "project/contexts.hpp"
#include "project/programs.hpp"
#include "project/requirements.hpp"
#include "runtime/formats.hpp"

using namespace rudo;

namespace {

std::vector<Input> split(const char* format, const std::string& text) {
    const auto r = splitter_for(format)(Input{"f", text});
    return r ? *r : std::vector<Input>{};
}

const char* kFlow = R"(flow f
step one
  model  = "m"
  prompt = "{input}"
  output = { n: number }
  check  = n > 0
)";

}  // namespace

TEST(a_script_is_accepted_with_its_interpreter) {
    const auto a = parse_project(R"({"programs":{"p":{"path":"x.py"}}})", "rudo.json");
    CHECK(a.has_value());
    CHECK(!a->programs.at("p").interpreter.empty());
}

TEST(a_bat_is_not_accepted) { CHECK(!parse_project(R"({"programs":{"p":{"path":"x.bat"}}})", "rudo.json")); }

TEST(fingerprints_are_pinned_once_and_detect_changes) {
    TempDir dir;
    dir.write("x.py", "print(1)\n");
    const std::string text = R"({"programs":{"p":{"path":"x.py"}}})";
    auto allow = parse_project(text, dir.path / "rudo.json");
    CHECK(allow.has_value());
    const auto updated = pin_programs(*allow, text, {"p"});
    CHECK(updated.has_value());
    auto again = parse_project(*updated, dir.path / "rudo.json");
    CHECK(again.has_value());
    CHECK_EQ(again->programs.at("p").sha256, allow->programs.at("p").sha256);
    CHECK(!pin_programs(*again, *updated, {"p"}));
    dir.write("x.py", "print(1)\r\n");  // line endings do not change the fingerprint of a script
    CHECK(sha256_of_file(dir.path / "x.py", true) == std::optional<std::string>(again->programs.at("p").sha256));
    dir.write("x.py", "print(2)\n");
    CHECK(sha256_of_file(dir.path / "x.py", true) != std::optional<std::string>(again->programs.at("p").sha256));
}

TEST(the_fingerprint_of_a_binary_is_per_platform) {
    TempDir dir;
    dir.write("x.exe", "bin");
    const std::string other(64, 'a');
    const std::string text = R"({"programs":{"p":{"path":"x.exe","sha256":{"other":")" + other + R"("}}}})";
    auto allow = parse_project(text, dir.path / "rudo.json");
    CHECK(allow.has_value());
    CHECK(allow->programs.at("p").sha256.empty());
    const auto updated = pin_programs(*allow, text, {"p"});
    CHECK(updated.has_value());
    CHECK(updated->find(other) != std::string::npos);
    CHECK(updated->find(kPlatform) != std::string::npos);
}

TEST(the_context_joins_the_folder_in_order) {
    TempDir dir;
    dir.write("rules/b.md", "second");
    dir.write("rules/a.md", "first");
    dir.write("rules/.hidden", "no");
    const auto c = read_context("rules", dir.path / "rules");
    CHECK(c.has_value());
    CHECK(c->find("first") < c->find("second"));
    CHECK(c->find(".hidden") == std::string::npos);
    CHECK(!read_context("x", dir.path / "missing"));
}

TEST(the_flow_declares_input_and_context) {
    const auto l = load_program("flow f\ninput = csv\nstep a\n  model = \"m\"\n  context = \"rules\"\n  prompt = \"{input}\"\n  output = { n: number }\n  check = n > 0\n");
    CHECK(l.ok());
    CHECK_EQ(l.program->input_format, std::string("csv"));
    CHECK_EQ(l.program->steps[0].context, std::string("rules"));
    const auto e = load_program(std::string("flow f\ninput = exec \"divide\"\n") + std::string(kFlow).substr(7));
    CHECK(e.ok());
    CHECK_EQ(used_programs(*e.program).size(), std::size_t{1});
    CHECK(!load_program("flow f\ninput = pdf\nstep a\n  model = \"m\"\n  prompt = \"{input}\"\n  output = { n: number }\n").ok());
}

TEST(input_formats) {
    CHECK_EQ(split("lines", "a\r\n\nb\n").size(), std::size_t{2});
    CHECK_EQ(split("paragraphs", "a\nb\n\n\nc").size(), std::size_t{2});
    const auto j = split("jsonl", "{\"id\":\"x\",\"text\":\"hello\"}\n{\"n\":1}\n");
    CHECK_EQ(j.size(), std::size_t{2});
    CHECK_EQ(j[0].id, std::string("x"));
    CHECK_EQ(j[0].text, std::string("hello"));
    const auto c = split("csv", "id,note\n1,\"a, with \"\"quotes\"\"\nand a break\"\n");
    CHECK_EQ(c.size(), std::size_t{1});
    CHECK_EQ(c[0].text, std::string("id: 1\nnote: a, with \"quotes\"\nand a break\n"));
    CHECK(!splitter_for("csv")(Input{"f", "a,b\n1\n"}));
    CHECK_EQ(split("csv", "a;\"b,c\"\n1,5;2\n").at(0).text, std::string("a: 1,5\nb,c: 2\n"));  // a semicolon in the header
    CHECK_EQ(split("csv", "a\tb\n1\t2\n").at(0).text, std::string("a: 1\nb: 2\n"));
    CHECK(!splitter_for("jsonl")(Input{"f", "{"}));
}

TEST(a_wrong_part_of_a_file_does_not_stop_the_others) {
    const auto csv = split("csv", "a,b\n1,2\n3\n4,5\n");
    CHECK_EQ(csv.size(), std::size_t{3});
    CHECK_EQ(csv.at(1).id, std::string("f#2"));  // it keeps its place
    CHECK_EQ(csv.at(1).problem, std::string("row 3 has 1 columns and the header 2"));
    CHECK(csv.at(0).problem.empty() && csv.at(2).problem.empty() && csv.at(2).id == "f#3");
    const auto lines = split("jsonl", "{\"text\":\"x\"}\n{oops\n");
    CHECK(lines.size() == 2 && lines[0].problem.empty() && contains(lines[1].problem, "line 2 is not JSON"));
    const Splitter objects = object_splitter({field_of(FieldType::String)});
    const auto some = objects(Input{"f", "{\"n\":\"x\"}\n{oops\n"});
    CHECK(some && some->size() == 2 && contains((*some)[1].problem, "line 2 is not JSON"));
    CHECK(!objects(Input{"f", "{\n  \"n\": oops\n}"}));  // nothing in it is right: it is not what the flow takes
}

TEST(a_wrong_input_is_rejected_without_spending_a_call) {
    const auto l = load_program(kFlow);
    FakeEngine engine({FakeEngine::say("{\"n\":1}")});
    VectorSink sink;
    const BatchSummary s = batch(*l.program, {{"a", "3", "row 3 is wrong"}, {"b", "x"}}, engine, {}, {}, sink);
    CHECK(!s.error && s.rejected == 1 && s.accepted() == 1);
    CHECK_EQ(string_or(*parse(sink.lines.at(0)), "reason", ""), std::string("the input is not valid: row 3 is wrong"));
}

TEST(files_are_read_as_utf8_text) {
    const auto read = [](std::string text) {
        TextSource source(std::make_unique<MemorySource>(std::vector<Input>{{"f", std::move(text)}}));
        return **source.next();
    };
    CHECK_EQ(read("\xEF\xBB\xBF{}").text, std::string("{}"));
    CHECK(read("a\xC3\xB1o").problem.empty());
    CHECK(contains(read("one\na\xF1o").problem, "not a UTF-8 text (line 2)"));

    auto files = std::make_unique<TextSource>(std::make_unique<MemorySource>(std::vector<Input>{{"f", "a\xF1o"}}));
    CHECK_EQ(files->size(), std::size_t{1});
    SplitSource divided(std::move(files), splitter_for("lines"));
    const auto next = divided.next();
    CHECK(!next && contains(next.error().msg, "`f`: it is not a UTF-8 text"));
}

TEST(a_case_without_expect_does_not_count_for_the_accuracy) {
    const auto l = load_program(kFlow);
    CHECK(l.ok());
    const auto cases = parse_cases("{\"id\":\"a\",\"input\":\"x\",\"expect\":{\"n\":1}}\n{\"id\":\"b\",\"input\":\"y\"}\n",
                                   *l.program, [](const std::string&) { return std::optional<std::string>(); });
    CHECK(cases.has_value());
    CHECK(!(*cases)[1].scored);
    FakeEngine engine({FakeEngine::say("{\"n\":1}"), FakeEngine::say("{\"n\":1}")});
    const Evaluation ev = run_evaluation(*l.program, *cases, engine);
    CHECK_EQ(ev.scorable, 1);
    CHECK_EQ(ev.unscored, 1);
    CHECK_EQ(ev.correct, 1);
    CHECK(ev.accuracy() == 1.0);
}

// --- the project file and its layout ---

TEST(a_complete_project_file_is_read) {
    const auto p = parse_project(R"({"name":"shop","version":"0.1.0","rudo":">=0.6","models":{"small":"qwen3:4b"},"model_timeout":900,"programs":{},"contexts":{"rules":"contexts/rules"}})",
                                 "shop/rudo.json");
    CHECK(p.has_value());
    CHECK_EQ(p->name, std::string("shop"));
    CHECK_EQ(p->models.at("small"), std::string("qwen3:4b"));
    CHECK_EQ(p->model_timeout_sec, 900);
    CHECK(p->contexts.at("rules") == fs::path("shop") / "contexts/rules");
}

TEST(mistakes_in_the_project_file_name_the_file) {
    const auto problem = [](const std::string& text) {
        const auto p = parse_project(text, "rudo.json");
        return p ? std::string() : p.error().msg;
    };
    CHECK(contains(problem(R"({"modles":{}})"), "modles"));
    CHECK(contains(problem(R"({"models":{"small":3}})"), "small"));
    CHECK(contains(problem(R"({"model_timeout":0})"), "`model_timeout` must be an integer between 1 and 86400"));
    CHECK(contains(problem(R"({"rudo":">=99.0"})"), "needs rudo >=99.0"));
    CHECK(contains(problem(R"({"rudo":"latest"})"), "minimum version"));
    CHECK(contains(problem(R"({"programs":{"p":{"path":"a.exe","memory_mb":1}}})"), "memory_mb"));
    CHECK(contains(problem("{"), "rudo.json"));
}

TEST(versions_are_compared_by_number) {
    CHECK(!version_problem(">=0.6", "0.6.0"));
    CHECK(!version_problem(">=0.6", "0.10.0"));
    CHECK(!version_problem(">= 0.6.1", "1.0.0"));
    CHECK(version_problem(">=0.6.1", "0.6.0").has_value());
    CHECK(version_problem("0.6", "0.6.0").has_value());
}

TEST(a_project_finds_its_flows_from_any_folder) {
    TempDir dir;
    dir.write("rudo.json", "{}");
    dir.write("flows/b.flow", "");
    dir.write("flows/a.flow", "");
    dir.write("flows/billing/extract.flow", "");
    dir.write("flows/notes.txt", "");
    const ProjectLayout project(dir.path);
    std::vector<std::string> names;
    for (const FlowPaths& flow : project.all_flows()) names.push_back(flow.name);
    CHECK_EQ(names.size(), std::size_t{3});
    CHECK(names == std::vector<std::string>({"a", "b", "billing/extract"}));
    const FlowPaths flow = project.flow("billing/extract");
    CHECK(flow.cases == dir.path / "tests" / "billing/extract.jsonl");
    CHECK(recording_for(flow.cases) == dir.path / "tests" / "billing" / "recordings" / "extract.jsonl");
    CHECK(flow.by_name());
    const auto found = find_project_file(dir.path / "flows" / "billing");
    CHECK(found && fs::equivalent(*found, dir.path / "rudo.json"));
}

TEST(names_that_rudo_json_does_not_declare_are_reported) {
    const auto l = load_program("flow f\nstep a\n  model = \"m\"\n  context = \"rules\"\n  prompt = \"{input}\"\n  output = { n: number }\n"
                                "step b\n  exec = \"calc\"\n  args = [a.n]\n  effects = pure\n  output = { t: number }\n");
    CHECK(l.ok());
    const auto empty = parse_project("{}", "rudo.json");
    CHECK_EQ(undeclared_names(*l.program, *empty).size(), std::size_t{2});
    const auto complete = parse_project(R"({"programs":{"calc":{"path":"missing.exe"}},"contexts":{"rules":"rules"}})", "rudo.json");
    CHECK(undeclared_names(*l.program, *complete).empty());
    CHECK_EQ(project_problems(*l.program, *complete).size(), std::size_t{1});  // declared, but the file is not there
}

TEST(env_can_be_the_system_one) {
    const auto p = parse_project(R"({"programs":{"a":{"path":"a","env":"system"}}})", "rudo.json");
    CHECK(p && p->programs.at("a").env.size() == kSystemVariables.size());
    CHECK(!parse_project(R"({"programs":{"a":{"path":"a","env":"all"}}})", "rudo.json"));
}

int main() { return minitest::run_all(); }
