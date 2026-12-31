// test_exec.cpp · external program steps, with a fake ProcessRunner. Nothing real is launched.
#include <filesystem>
#include <fstream>

#include "support.hpp"
#include "core/host.hpp"
#include "core/sha256.hpp"
#include "minitest.hpp"

using namespace rudo;

namespace {

struct ScriptClient : Engine {
    std::vector<std::string> replies;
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
        return c;
    }
};

// A fake "binary" on disk, so rudo.json can check that it exists and its fingerprint.
struct FakeBinary {
    fs::path path;
    std::string sha;
    explicit FakeBinary(const std::string& name, const std::string& content = "MZ-fake") {
        path = fs::temp_directory_path() / ("rudo_test_" + name + ".exe");
        std::ofstream(path, std::ios::binary) << content;
        sha = *sha256_of_file(path);
    }
    ~FakeBinary() {
        std::error_code ec;
        fs::remove(path, ec);
    }
};

ProjectConfig allow_with(const FakeBinary& b, const std::string& name = "calc_vat", bool pin = true) {
    ProjectConfig a;
    a.file = "rudo.json";
    AllowedProgram p;
    p.name = name;
    p.path = b.path;
    if (pin) p.sha256 = b.sha;
    p.timeout_sec = 7;
    p.max_output = 4096;
    a.programs[name] = p;
    return a;
}

const std::string kExecFlow = R"(flow vat
step extract
  model = "m"
  prompt = "Extract: {input}"
  output = { base: number, kind: enum("general", "reduced"), urgent: bool }
step compute
  exec = "calc_vat"
  args = ["--base", extract.base, "--kind", extract.kind, "--urgent", extract.urgent, "-x"]
  stdin = "doc={input}"
  effects = pure
  output = { vat: number, total: number }
  check = abs(total - (extract.base + vat)) < 0.01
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

bool has_error(const LoadedProgram& l, const std::string& part) {
    for (const auto& d : l.diagnostics) {
        if (!d.warning && d.msg.find(part) != std::string::npos) return true;
    }
    return false;
}
std::string errors_of(const LoadedProgram& l) {
    std::string s;
    for (const auto& d : l.diagnostics) s += (d.warning ? "warning " : "error ") + std::to_string(d.line) + ":" + std::to_string(d.col) + " " + d.msg + "\n";
    return s;
}
#define CHECK_ERR(l, part) CHECK_MSG(has_error(l, part), "missing `" part "`; got:\n" + errors_of(l))

ProcessResult ok_result(const std::string& out) {
    ProcessResult r;
    r.out = out;
    return r;
}

struct Rig {
    FakeBinary bin{"calc"};
    ProjectConfig project = allow_with(bin);
    FakeProcessRunner runner;
    ExecContext ctx;
    LoadedProgram prog;
    ScriptClient client;
    VectorSink sink;
    Rig(const std::string& flow = kExecFlow) : prog(must_load(flow)) {
        ctx.project = &project;
        ctx.runner = &runner;
        client.replies = {R"({"base":100,"kind":"general","urgent":true})"};
    }
    BatchSummary run(const std::string& doc = "invoice", const DoneMap& done = {}, const StepDoneMap& steps = {}) {
        return batch(*prog.program, {{"d1", doc}}, client, done, steps, sink, &ctx);
    }
};

}  // namespace

// --- SHA-256 and command line ---

TEST(sha256_known_vectors) {
    CHECK_EQ(Sha256::of(""), std::string("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));
    CHECK_EQ(Sha256::of("abc"), std::string("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    CHECK_EQ(Sha256::of("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"),
             std::string("248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"));
    const std::string million(1000000, 'a');
    CHECK_EQ(Sha256::of(million), std::string("cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0"));
    // Slicing the input does not change the result (block boundaries).
    Sha256 h;
    const std::string msg(200, 'x');
    for (std::size_t i = 0; i < msg.size(); i += 7) h.update(std::string_view(msg).substr(i, 7));
    CHECK_EQ(h.hex(), Sha256::of(msg));
}

namespace {

// The inverse rule of CommandLineToArgvW for arguments (without argv[0]), per Microsoft's documentation.
std::vector<std::string> split_command_line(const std::string& line) {
    std::vector<std::string> out;
    std::size_t i = 0;
    const auto n = line.size();
    while (i < n) {
        while (i < n && (line[i] == ' ' || line[i] == '\t')) ++i;
        if (i >= n) break;
        std::string arg;
        bool in_quotes = false;
        while (i < n && (in_quotes || (line[i] != ' ' && line[i] != '\t'))) {
            std::size_t backslashes = 0;
            while (i < n && line[i] == '\\') {
                ++backslashes;
                ++i;
            }
            if (i < n && line[i] == '"') {
                arg.append(backslashes / 2, '\\');
                if (backslashes % 2 == 0) in_quotes = !in_quotes;
                else arg += '"';
                ++i;
            } else {
                arg.append(backslashes, '\\');
                if (i < n) arg += line[i++];
            }
        }
        out.push_back(arg);
    }
    return out;
}

}  // namespace

TEST(the_windows_command_line_keeps_every_argument) {
    const std::vector<std::vector<std::string>> cases = {
        {"simple"},
        {"with space", "other"},
        {""},
        {"quote\"in the middle"},
        {"ends with backslash\\"},
        {"ends with backslashes\\\\"},
        {"backslash\\ and space"},
        {"\\\"", "\\\\\""},
        {"tab\tdentro"},
        {"--base", "100.5", "--kind", "general"},
        {"a&b|c>d<e^f%PATH%"},
        {"line\nnew"},
    };
    for (const auto& args : cases) {
        const std::string line = windows_command_line("C:\\bin\\x.exe", args);
        CHECK(split_command_line(line.substr(line.find(' ') == std::string::npos ? line.size() : line.find(' '))) == args || args.empty());
    }
    // A program with spaces goes in quotes.
    CHECK(windows_command_line("C:\\Program Files\\x.exe", {}).starts_with("\"C:\\Program Files\\x.exe\""));
}

// --- rudo.json ---

TEST(rudo_json_validates_every_field) {
    const auto ok = parse_project(R"({"programs":{"calc":{"path":"bin/calc.exe","sha256":"AB)" + std::string(62, '0') + R"(","timeout":10,"max_output":100,"ok_exit":[0,2],"env":["PATH"]}}})", "C:/proj/rudo.json");
    CHECK(ok.has_value());
    const AllowedProgram& p = ok->programs.at("calc");
    CHECK_EQ(p.timeout_sec, 10);
    CHECK_EQ(p.max_output, std::size_t{100});
    CHECK_EQ(p.ok_exit.size(), std::size_t{2});
    CHECK_EQ(p.sha256[0], 'a');  // normalized to lower case
    CHECK(p.path.is_absolute() || p.path.string().find("proj") != std::string::npos);  // relative to the file

    const auto bad = [](const std::string& body, const std::string& part) {
        const auto r = parse_project(body, "rudo.json");
        CHECK_MSG(!r.has_value() && r.error().msg.find(part) != std::string::npos, part + " <- " + (r ? "accepted" : r.error().msg));
    };
    bad("{", "invalid JSON");
    bad("[]", "expected an object");
    bad(R"({"x":1})", "unknown key `x`");
    bad(R"({"programs":{"a":{}}})", "missing `path`");
    bad(R"({"programs":{"a":{"path":"x.bat"}}})", "are not accepted");
    bad(R"({"programs":{"a":{"path":"x.cmd"}}})", "are not accepted");
    bad(R"({"programs":{"a":{"path":"x.py","interpreter":[]}}})", "`interpreter`");
    bad(R"({"contexts":{"a b":"x"}})", "the name can only contain");
    bad(R"({"programs":{"a b":{"path":"x.exe"}}})", "the name can only contain");
    bad(R"({"programs":{"a":{"path":"x.exe","sha256":"zz"}}})", "64 hexadecimal digits");
    bad(R"({"programs":{"a":{"path":"x.exe","timeout":0}}})", "`timeout`");
    bad(R"({"programs":{"a":{"path":"x.exe","timeout":1801}}})", "`timeout`");
    bad(R"({"programs":{"a":{"path":"x.exe","timeout":1.5}}})", "`timeout`");
    bad(R"({"programs":{"a":{"path":"x.exe","max_output":0}}})", "`max_output`");
    bad(R"({"programs":{"a":{"path":"x.exe","ok_exit":[]}}})", "`ok_exit`");
    bad(R"({"programs":{"a":{"path":"x.exe","ok_exit":[256]}}})", "`ok_exit`");
    bad(R"({"programs":{"a":{"path":"x.exe","env":["A=B"]}}})", "`env`");
    bad(R"({"programs":{"a":{"path":"x.exe","other":1}}})", "unknown key `other`");
    bad(R"({"programs":{"a":{"path":"x.exe"},"b":{"path":"y.exe"}}, "extra":1})", "unknown key `extra`");
}

TEST(verify_program_detects_a_missing_or_changed_binary) {
    FakeBinary b("verify");
    AllowedProgram p;
    p.name = "x";
    p.path = b.path;
    p.sha256 = b.sha;
    CHECK(!verify_program(p).has_value());
    std::ofstream(b.path, std::ios::binary | std::ios::app) << "!";  // someone changes the binary
    const auto bad = verify_program(p);
    CHECK(bad.has_value() && bad->find("has changed") != std::string::npos);
    p.path = b.path.string() + ".missing";
    CHECK(verify_program(p)->find("does not exist") != std::string::npos);
    p.path = b.path;
    p.sha256.clear();  // not pinned: it only checks that it exists
    CHECK(!verify_program(p).has_value());
}

TEST(project_problems_reports_names_that_are_not_there) {
    const LoadedProgram l = must_load(kExecFlow);
    FakeBinary b("names");
    const ProjectConfig a = allow_with(b, "other");
    const auto problems = project_problems(*l.program, a);
    CHECK_EQ(problems.size(), std::size_t{1});
    CHECK(problems[0].find("`calc_vat`, which is not in") != std::string::npos);
    CHECK(project_problems(*l.program, allow_with(b)).empty());
}

// --- .flow validation ---

TEST(an_exec_step_loads_and_counts_in_the_budget) {
    const LoadedProgram l = must_load(kExecFlow);
    CHECK_EQ(l.program->steps[1].kind, StepKind::Exec);
    CHECK_EQ(l.program->worst_llm_calls, 1);
    CHECK_EQ(l.program->worst_exec_calls, 1);
    CHECK_EQ(l.program->steps[1].args.size(), std::size_t{7});
}

TEST(free_text_from_the_model_or_the_document_does_not_reach_argv) {
    const std::string head = "flow f\nstep a\n  model = \"m\"\n  prompt = \"{input}\"\n  output = { s: string, n: number, e: enum(\"x\", \"-y\") , b: bool }\n";
    const auto with_args = [&](const std::string& args) {
        return load_program(head + "step b\n  exec = \"p\"\n  args = " + args + "\n  effects = pure\n  output = { r: number }\n");
    };
    CHECK_ERR(with_args("[a.s]"), "free text");
    CHECK_ERR(with_args("[input]"), "cannot go in the arguments");
    CHECK_ERR(with_args("[a.e]"), "starts with `-`");
    const LoadedProgram bounded = with_args("[a.n, a.b, \"--fixed\", 3, -4]");
    CHECK(bounded.ok() && bounded.program->step(1).args.back().text == "-4");
    CHECK_ERR(with_args("[a.nothing]"), "does not exist in the output");
    CHECK_ERR(with_args("[zzz.n]"), "is not a step");
    // free text can go through stdin
    CHECK(load_program(head + "step b\n  exec = \"p\"\n  stdin = \"{a.s} {input}\"\n  effects = pure\n  output = { r: number }\n").ok());
}

TEST(exec_requires_effects_and_once_does_not_allow_retry) {
    const std::string head = "flow f\nstep a\n  model = \"m\"\n  prompt = \"{input}\"\n  output = { n: number }\n";
    CHECK_ERR(load_program(head + "step b\n  exec = \"p\"\n  output = { r: number }\n"), "must declare `effects`");
    CHECK_ERR(load_program(head + "step b\n  exec = \"p\"\n  effects = once\n  retry = 1\n  output = { r: number }\n"), "does not allow `retry`");
    CHECK(load_program(head + "step b\n  exec = \"p\"\n  effects = idempotent\n  retry = 1\n  output = { r: number }\n").ok());
    CHECK_ERR(load_program(head + "  effects = once\n"), "always `pure`");
}

TEST(the_fields_of_one_kind_of_step_are_not_valid_in_the_other) {
    const std::string head = "flow f\nstep a\n  model = \"m\"\n  prompt = \"{input}\"\n  output = { n: number }\n";
    CHECK_ERR(load_program(head + "step b\n  exec = \"p\"\n  model = \"m\"\n  effects = pure\n  output = { r: number }\n"), "`model` is not used in a program step");
    CHECK_ERR(load_program(head + "step b\n  exec = \"p\"\n  prompt = \"x {input}\"\n  effects = pure\n  output = { r: number }\n"), "`prompt` is not used");
    CHECK_ERR(load_program(head + "step b\n  model = \"m\"\n  prompt = \"{input}\"\n  args = []\n  output = { r: number }\n"), "`args` is not used in a model step");
    CHECK_ERR(load_program(head + "step b\n  model = \"m\"\n  prompt = \"{input}\"\n  timeout = 5\n  output = { r: number }\n"), "`timeout` is not used");
    CHECK_ERR(load_program(head + "step b\n  exec = \"p\"\n  effects = pure\n  timeout = 1801\n  output = { r: number }\n"), "between 1 and 1800");
}

// --- running with the fake ProcessRunner ---

TEST(an_exec_step_builds_arguments_and_stdin_and_validates_the_output) {
    Rig rig;
    rig.runner = FakeProcessRunner([](const ProcessSpec&) -> Result<ProcessResult> { return ok_result(R"({"vat":21,"total":121})"); });
    rig.ctx.runner = &rig.runner;
    const BatchSummary s = rig.run();
    CHECK(!s.error);
    CHECK_EQ(s.accepted_first, 1);
    CHECK_EQ(rig.runner.calls.size(), std::size_t{1});
    const ProcessSpec& spec = rig.runner.calls[0];
    const std::vector<std::string> expected = {"--base", "100", "--kind", "general", "--urgent", "true", "-x"};
    CHECK(spec.args == expected);
    CHECK_EQ(spec.stdin_data, std::string("doc=invoice"));
    CHECK_EQ(spec.timeout_ms, 7000);
    CHECK_EQ(spec.max_output, std::size_t{4096});
    CHECK(spec.env.empty());           // nothing inherited
    CHECK(!spec.cwd.empty());          // its own working folder
    CHECK_EQ(spec.program, rig.bin.path.string());
    auto doc = parse(rig.sink.lines.back());
    CHECK_EQ(*as_number(get(*get(*doc, "response"), "total")), 121.0);
}

TEST(the_check_of_an_exec_step_sees_the_earlier_fields) {
    Rig rig;
    rig.runner = FakeProcessRunner([](const ProcessSpec&) -> Result<ProcessResult> { return ok_result(R"({"vat":21,"total":999})"); });
    rig.ctx.runner = &rig.runner;
    const BatchSummary s = rig.run();
    CHECK_EQ(s.rejected, 1);
    auto doc = parse(rig.sink.lines.back());
    const std::string why = *as_string(get(*doc, "reason"));
    CHECK(why.find("calc_vat") != std::string::npos && why.find("extract.base=100") != std::string::npos);
}

TEST(bad_json_error_code_time_and_excess_reject_the_document) {
    struct Case {
        std::function<ProcessResult()> make;
        std::string expect;
    };
    const std::vector<Case> cases = {
        {[] { return ok_result("not json"); }, "is not valid JSON"},
        {[] { return ok_result(R"({"vat":1})"); }, "missing field `total`"},
        {[] { ProcessResult r = ok_result(""); r.exit_code = 3; r.err = "boom"; return r; }, "exit code 3: boom"},
        {[] { ProcessResult r; r.end = ProcessResult::End::TimedOut; return r; }, "exceeded the maximum time (7 s)"},
        {[] { ProcessResult r; r.end = ProcessResult::End::OutputTooLarge; return r; }, "more than 4096 bytes"},
    };
    for (const Case& c : cases) {
        Rig rig;
        rig.runner = FakeProcessRunner([&](const ProcessSpec&) -> Result<ProcessResult> { return c.make(); });
        rig.ctx.runner = &rig.runner;
        const BatchSummary s = rig.run();
        CHECK_EQ(s.rejected, 1);
        auto doc = parse(rig.sink.lines.back());
        CHECK_MSG(as_string(get(*doc, "reason"))->find(c.expect) != std::string::npos, c.expect + " <- " + *as_string(get(*doc, "reason")));
    }
}

TEST(ok_exit_in_rudo_json_changes_which_codes_are_valid) {
    Rig rig;
    rig.project.programs["calc_vat"].ok_exit = {0, 5};
    rig.runner = FakeProcessRunner([](const ProcessSpec&) -> Result<ProcessResult> {
        ProcessResult r = ok_result(R"({"vat":21,"total":121})");
        r.exit_code = 5;
        return r;
    });
    rig.ctx.runner = &rig.runner;
    CHECK_EQ(rig.run().accepted_first, 1);
}

TEST(retry_in_exec_repeats_the_process) {
    const std::string text = kExecFlow + "  retry = 2\n";
    Rig rig(text);
    int n = 0;
    rig.runner = FakeProcessRunner([&](const ProcessSpec&) -> Result<ProcessResult> {
        ProcessResult r = ok_result(++n < 3 ? "garbage" : R"({"vat":21,"total":121})");
        return r;
    });
    rig.ctx.runner = &rig.runner;
    const BatchSummary s = rig.run();
    CHECK_EQ(rig.runner.calls.size(), std::size_t{3});
    CHECK_EQ(s.accepted_retry, 1);
}

TEST(a_program_that_cannot_be_launched_stops_everything_with_a_process_error) {
    Rig rig;
    rig.runner = FakeProcessRunner([](const ProcessSpec&) -> Result<ProcessResult> {
        Error e;
        e.msg = "could not be launched";
        return std::unexpected(e);
    });
    rig.ctx.runner = &rig.runner;
    const BatchSummary s = rig.run();
    CHECK(s.error.has_value());
    CHECK(s.error->fatal);
    CHECK(s.error->source == Error::Source::Process);
}

TEST(without_an_exec_context_nothing_runs) {
    LoadedProgram l = must_load(kExecFlow);
    ScriptClient c;
    c.replies = {R"({"base":100,"kind":"general","urgent":true})"};
    VectorSink sink;
    const BatchSummary s = batch(*l.program, {{"d1", "x"}}, c, {}, {}, sink, nullptr);
    CHECK(s.error.has_value());
    CHECK(s.error->msg.find("rudo.json") != std::string::npos);
}

TEST(a_changed_or_deleted_binary_is_detected_right_before_launching_it) {
    Rig rig;
    int calls = 0;
    rig.runner = FakeProcessRunner([&](const ProcessSpec&) -> Result<ProcessResult> {
        ++calls;
        return ok_result(R"({"vat":21,"total":121})");
    });
    rig.ctx.runner = &rig.runner;
    std::ofstream(rig.bin.path, std::ios::binary | std::ios::app) << "trojan";
    const BatchSummary s = rig.run();
    CHECK(s.error.has_value());
    CHECK(s.error->msg.find("has changed") != std::string::npos);
    CHECK_EQ(calls, 0);
}

TEST(the_working_directory_is_deleted_afterwards) {
    Rig rig;
    std::string cwd;
    rig.runner = FakeProcessRunner([&](const ProcessSpec& spec) -> Result<ProcessResult> {
        cwd = spec.cwd;
        CHECK(fs::is_directory(fs::path(std::u8string(cwd.begin(), cwd.end()))));
        return ok_result(R"({"vat":21,"total":121})");
    });
    rig.ctx.runner = &rig.runner;
    rig.run();
    CHECK(!cwd.empty());
    CHECK(!fs::exists(fs::path(std::u8string(cwd.begin(), cwd.end()))));
}

TEST(env_in_rudo_json_is_the_only_thing_inherited) {
    Rig rig;
    rig.project.programs["calc_vat"].env = {"RUDO_TEST_VAR_SET", "RUDO_TEST_VAR_UNSET"};
#ifdef _WIN32
    _putenv_s("RUDO_TEST_VAR_SET", "hello");
#else
    setenv("RUDO_TEST_VAR_SET", "hello", 1);
#endif
    rig.runner = FakeProcessRunner([](const ProcessSpec&) -> Result<ProcessResult> { return ok_result(R"({"vat":21,"total":121})"); });
    rig.ctx.runner = &rig.runner;
    rig.run();
    CHECK_EQ(rig.runner.calls[0].env.size(), std::size_t{1});
    CHECK_EQ(rig.runner.calls[0].env[0].second, std::string("hello"));
}

// --- effects: pure / idempotent / once ----------------------------------------------------------------------------

namespace {

const std::string kOnceFlow = R"(flow payment
step read
  model = "m"
  prompt = "{input}"
  output = { amount: number }
step pay
  exec = "calc_vat"
  args = ["--amount", read.amount]
  effects = once
  output = { id: string }
)";

}  // namespace

TEST(a_once_step_records_that_it_started_before_launching_the_process) {
    Rig rig(kOnceFlow);
    bool started_was_written = false;
    rig.runner = FakeProcessRunner([&](const ProcessSpec&) -> Result<ProcessResult> {
        for (const auto& l : rig.sink.lines) started_was_written |= l.find("\"started\"") != std::string::npos;
        return ok_result(R"({"id":"P-1"})");
    });
    rig.client.replies = {R"({"amount":50})"};
    rig.ctx.runner = &rig.runner;
    const BatchSummary s = rig.run();
    CHECK(started_was_written);
    CHECK_EQ(s.accepted_first, 1);
    // The file has: step read, "started", step pay accepted, document.
    CHECK_EQ(rig.sink.lines.size(), std::size_t{4});
}

TEST(a_pure_or_idempotent_step_writes_no_ahead_record) {
    Rig rig;
    rig.runner = FakeProcessRunner([](const ProcessSpec&) -> Result<ProcessResult> { return ok_result(R"({"vat":21,"total":121})"); });
    rig.ctx.runner = &rig.runner;
    rig.run();
    for (const auto& l : rig.sink.lines) CHECK(l.find("\"started\"") == std::string::npos);
}

TEST(resuming_an_interrupted_once_is_refused_by_default) {
    // First run: the process "dies" after writing "started" (simulated by keeping only those lines).
    Rig first(kOnceFlow);
    first.runner = FakeProcessRunner([&](const ProcessSpec&) -> Result<ProcessResult> { return ok_result(R"({"id":"P-1"})"); });
    first.client.replies = {R"({"amount":50})"};
    first.ctx.runner = &first.runner;
    first.run();
    std::string cut;  // everything up to "started", without the step result or the document
    for (const auto& l : first.sink.lines) {
        cut += l + "\n";
        if (l.find("\"started\"") != std::string::npos) break;
    }
    CHECK_EQ(read_steps(cut).at(step_key("d1", "pay")).state, std::string("started"));

    // Second: by default it refuses.
    Rig second(kOnceFlow);
    second.runner = FakeProcessRunner([&](const ProcessSpec&) -> Result<ProcessResult> { return ok_result(R"({"id":"P-2"})"); });
    second.client.replies = {R"({"amount":50})"};
    second.ctx.runner = &second.runner;
    const BatchSummary refused = second.run("invoice", read_done(cut), read_steps(cut));
    CHECK(refused.error.has_value());
    CHECK(refused.error->msg.find("--resume-uncertain") != std::string::npos);
    CHECK(second.runner.calls.empty());
    CHECK(second.client.seen.empty());  // step 1 was reused from the file

    // retry: it is repeated.
    Rig third(kOnceFlow);
    third.runner = FakeProcessRunner([&](const ProcessSpec&) -> Result<ProcessResult> { return ok_result(R"({"id":"P-3"})"); });
    third.ctx.runner = &third.runner;
    third.ctx.uncertain = UncertainPolicy::Retry;
    const BatchSummary retried = third.run("invoice", read_done(cut), read_steps(cut));
    CHECK(!retried.error);
    CHECK_EQ(third.runner.calls.size(), std::size_t{1});

    // skip: it is not repeated and the document is rejected.
    Rig fourth(kOnceFlow);
    fourth.runner = FakeProcessRunner([&](const ProcessSpec&) -> Result<ProcessResult> { return ok_result(R"({"id":"P-4"})"); });
    fourth.ctx.runner = &fourth.runner;
    fourth.ctx.uncertain = UncertainPolicy::Skip;
    const BatchSummary skipped = fourth.run("invoice", read_done(cut), read_steps(cut));
    CHECK(!skipped.error);
    CHECK(fourth.runner.calls.empty());
    CHECK_EQ(skipped.rejected, 1);
}

TEST(a_finished_once_is_not_repeated_when_resuming) {
    Rig first(kOnceFlow);
    first.runner = FakeProcessRunner([&](const ProcessSpec&) -> Result<ProcessResult> { return ok_result(R"({"id":"P-1"})"); });
    first.client.replies = {R"({"amount":50})"};
    first.ctx.runner = &first.runner;
    first.run();
    // Only the document line is lost.
    std::string cut;
    for (const auto& l : first.sink.lines) {
        if (l.find("\"doc\":") != std::string::npos) cut += l + "\n";
    }
    Rig second(kOnceFlow);
    second.runner = FakeProcessRunner([&](const ProcessSpec&) -> Result<ProcessResult> { return ok_result(R"({"id":"P-9"})"); });
    second.ctx.runner = &second.runner;
    const BatchSummary s = second.run("invoice", {}, read_steps(cut));
    CHECK(!s.error);
    CHECK(second.runner.calls.empty());
    CHECK_EQ(s.accepted_first + s.accepted_retry, 1);
    auto doc = parse(second.sink.lines.back());
    CHECK_EQ(*as_string(get(*get(*doc, "response"), "id")), std::string("P-1"));  // the result of the first time
}

TEST(a_negative_number_reaches_the_program) {
    Rig rig;
    rig.client.replies = {R"({"base":-2.5,"kind":"general","urgent":true})"};
    rig.runner = FakeProcessRunner([](const ProcessSpec&) -> Result<ProcessResult> { return ok_result(R"({"vat":0,"total":-2.5})"); });
    CHECK_EQ(rig.run().accepted(), 1);
    CHECK(rig.runner.calls.size() == 1 && rig.runner.calls[0].args.at(1) == "-2.5");
}

namespace {

constexpr const char* kPayFlow = R"(flow pay
step price
  exec = "calc_vat"
  effects = pure
  output = { amount: number }
  check = amount > 0
step pay
  exec = "calc_vat"
  args = [price.amount]
  effects = once
  output = { id: string }
  check = len(id) > 0
)";

// Runs a flow whose programs have this fingerprint, over what an earlier run left.
struct Payments {
    int prices = 0, payments = 0;
    std::string journal;

    BatchSummary run(Program program, const std::string& sha256) {
        for_each_step(program, [&](Step& s) {
            if (!s.exec.empty()) s.exec_sha256 = sha256;
        });
        Rig rig;
        rig.runner = FakeProcessRunner([&](const ProcessSpec& spec) -> Result<ProcessResult> {
            if (spec.args.empty()) return ok_result("{\"amount\":" + std::to_string(++prices) + "}");
            return ok_result("{\"id\":\"P-" + std::to_string(++payments) + "\"}");
        });
        const BatchSummary s = batch(program, {{"d1", "invoice"}}, rig.client, read_done(journal), read_steps(journal), rig.sink, &rig.ctx);
        journal += rig.sink.contents();
        return s;
    }
};

}  // namespace

TEST(a_program_that_changes_redoes_its_results_but_not_what_must_not_be_repeated) {
    const Program program = *must_load(kPayFlow).program;
    Payments p;
    CHECK_EQ(p.run(program, "").accepted(), 1);  // as rudo 0.8.1 stored it: without the fingerprint of the program
    CHECK_EQ(p.run(program, "one").accepted(), 1);
    CHECK(p.prices == 2 && p.payments == 1);
    CHECK_EQ(p.run(program, "one").skipped, 1);
    CHECK_EQ(p.run(program, "two").accepted(), 1);
    CHECK(p.prices == 3 && p.payments == 1);

    Program other = program;
    other.text += "# changed";
    other.step(1).stdin_text = "note";
    p.run(other, "two");
    CHECK_EQ(p.payments, 2);  // a change in the flow does repeat it, as always
}

TEST(nor_inside_a_called_flow_that_now_gets_another_input) {
    LoadOptions files;
    files.read_flow = [](const std::string&) -> std::optional<std::string> {
        return "flow send\nstep pay\n  exec = \"calc_vat\"\n  args = [1]\n  effects = once\n  output = { id: string }\n  check = len(id) > 0\n";
    };
    const LoadedProgram caller = load_program("flow main\nstep price\n  exec = \"calc_vat\"\n  effects = pure\n  output = { amount: number }\n  check = amount > 0\n"
                                              "step send\n  flow = \"send\"\n  input = \"{price.amount}\"\n", files);
    CHECK_MSG(caller.ok(), errors_of(caller));
    if (!caller.ok()) return;
    Payments p;
    CHECK_EQ(p.run(*caller.program, "one").accepted(), 1);
    CHECK_EQ(p.run(*caller.program, "two").accepted(), 1);
    CHECK(p.prices == 2 && p.payments == 1);
}

TEST(each_program_gets_a_folder_of_its_own) {
    const ScratchDir a, b;
    CHECK(a.ok() && b.ok() && a.path() != b.path());
    CHECK(fs::equivalent(a.path().parent_path(), fs::temp_directory_path()));  // no folder in between that another user may own
    fs::path gone;
    {
        const ScratchDir c;
        gone = c.path();
        CHECK(fs::is_directory(gone));
        if (!kWindows) CHECK((fs::status(gone).permissions() & fs::perms::all) == fs::perms::owner_all);
    }
    CHECK(!fs::exists(gone));
}

TEST(rudo_test_must_not_run_once_steps_by_accident_which_is_up_to_the_cli) {
    // The policy is in the CLI (it needs --allow-once); this only checks that the program declares it.
    const LoadedProgram l = must_load(kOnceFlow);
    CHECK(l.program->steps[1].effects == Effects::Once);
}

int main() { return minitest::run_all(); }
