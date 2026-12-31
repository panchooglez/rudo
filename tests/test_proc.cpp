// test_proc.cpp · the REAL process runner (platform/process_*.cpp) against rudo_helper: arguments,
// stdin, environment, maximum time, output cap, process tree and a complete end-to-end flow.
#ifdef _WIN32
#include <windows.h>
#else
#include <csignal>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <thread>

#include "support.hpp"
#include "minitest.hpp"

using namespace rudo;

namespace {

ProcessSpec helper(std::vector<std::string> args) {
    ProcessSpec s;
    s.program = RUDO_HELPER;
    s.args = std::move(args);
    s.timeout_ms = 10000;
    return s;
}

Json parsed(const ProcessResult& r) {
    auto j = parse(r.out);
    if (!j) {
        std::printf("    output is not JSON: `%.200s`\n", r.out.c_str());
        CHECK(false);
        return Json{};
    }
    return *j;
}

std::unique_ptr<ProcessRunner> runner() { return make_native_runner(); }

}  // namespace

TEST(launches_a_program_and_collects_stdout_and_exit_code) {
    auto r = runner()->run(helper({"echo", R"({"hello":1})"}));
    CHECK(r.has_value());
    CHECK_EQ(r->out, std::string(R"({"hello":1})"));
    CHECK_EQ(r->exit_code, 0);
    CHECK(r->end == ProcessResult::End::Exited);
}

TEST(arguments_arrive_as_they_are_even_if_dangerous) {
    const std::vector<std::string> nasty = {
        "with space", "", "quote\"in the middle", "ends with backslash\\", "ends with backslashes\\\\", "a&b|c>d<e^f", "%PATH%", "$(whoami)", "`id`",
        "line\nnew", "tab\tinside", "\\\"", "--option=value", "*.txt", "'single'", "¿ñandú? ü 日本語",
    };
    std::vector<std::string> args = {"args"};
    args.insert(args.end(), nasty.begin(), nasty.end());
    auto r = runner()->run(helper(args));
    CHECK(r.has_value());
    const Json j = parsed(*r);
    const auto* arr = std::get_if<Json::Array>(&get(j, "args")->v);
    CHECK(arr != nullptr);
    if (arr) {
        CHECK_EQ(arr->size(), nasty.size());
        for (std::size_t i = 0; i < nasty.size() && i < arr->size(); ++i) {
            const std::string* got = as_string(&(*arr)[i]);
            // The argument with ñ arrives in the console code page, not UTF-8: only the ASCII part is compared.
            if (got && std::all_of(nasty[i].begin(), nasty[i].end(), [](char c) { return static_cast<unsigned char>(c) < 0x80; })) {
                CHECK_MSG(*got == nasty[i], "argument " + std::to_string(i) + ": expected `" + nasty[i] + "` and got `" + *got + "`");
            }
        }
    }
}

TEST(a_shell_metacharacter_is_not_interpreted) {
    const auto marker = std::filesystem::temp_directory_path() / "rudo_injection.txt";
    std::filesystem::remove(marker);
    auto r = runner()->run(helper({"args", "x & echo pwned > \"" + marker.string() + "\"", "| calc", "&& dir"}));
    CHECK(r.has_value());
    CHECK(!std::filesystem::exists(marker));
}

TEST(stdin_arrives_whole_even_if_large) {
    ProcessSpec s = helper({"stdin"});
    s.stdin_data = std::string(300000, 'x') + "\nñ \"end\"";
    auto r = runner()->run(s);
    CHECK(r.has_value());
    CHECK_EQ(*as_number(get(parsed(*r), "bytes")), static_cast<double>(s.stdin_data.size()));
}

TEST(without_stdin_the_child_sees_the_end_of_input) {
    auto r = runner()->run(helper({"stdin"}));
    CHECK(r.has_value());
    CHECK_EQ(*as_number(get(parsed(*r), "bytes")), 0.0);
}

TEST(the_environment_is_empty_except_for_what_was_asked) {
    ProcessSpec s = helper({"env"});
    auto r = runner()->run(s);
    CHECK(r.has_value());
    CHECK_EQ(*as_number(get(parsed(*r), "n")), 0.0);

    s.env = {{"MY_VARIABLE", "value"}};
    r = runner()->run(s);
    CHECK(r.has_value());
    CHECK_EQ(*as_number(get(parsed(*r), "n")), 1.0);
    CHECK(as_string(get(parsed(*r), "vars"))->find("MY_VARIABLE=value") != std::string::npos);
}

TEST(the_working_folder_is_the_one_asked_for) {
    const auto dir = std::filesystem::temp_directory_path() / "rudo_cwd_test";
    std::filesystem::create_directories(dir);
    ProcessSpec s = helper({"cwd"});
    s.cwd = dir.string();
    auto r = runner()->run(s);
    CHECK(r.has_value());
    CHECK(as_string(get(parsed(*r), "cwd"))->find("rudo_cwd_test") != std::string::npos);
    std::filesystem::remove_all(dir);
}

TEST(the_exit_code_and_stderr_are_collected) {
    auto r = runner()->run(helper({"exit", "7"}));
    CHECK(r.has_value());
    CHECK_EQ(r->exit_code, 7);
    CHECK_EQ(r->err, std::string("test failure"));
}

TEST(the_maximum_time_stops_the_process) {
    ProcessSpec s = helper({"sleep", "30000"});
    s.timeout_ms = 400;
    const auto t0 = std::chrono::steady_clock::now();
    auto r = runner()->run(s);
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    CHECK(r.has_value());
    CHECK(r->end == ProcessResult::End::TimedOut);
    CHECK(secs < 5.0);
}

TEST(the_output_cap_stops_and_does_not_hang) {
    ProcessSpec s = helper({"huge", "50000000"});
    s.max_output = 100000;
    s.timeout_ms = 20000;
    const auto t0 = std::chrono::steady_clock::now();
    auto r = runner()->run(s);
    CHECK(r.has_value());
    CHECK(r->end == ProcessResult::End::OutputTooLarge);
    CHECK(r->out.size() <= s.max_output);
    CHECK(std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() < 15.0);
}

TEST(a_child_that_fills_stdout_and_stderr_without_reading_stdin_does_not_block) {
    ProcessSpec s = helper({"noread_write"});
    s.stdin_data = std::string(1000000, 'z');  // more than fits in the pipe
    s.max_output = 4u << 20;
    auto r = runner()->run(s);
    CHECK(r.has_value());
    CHECK(r->end == ProcessResult::End::Exited);
    CHECK_EQ(r->out.size(), std::size_t{64 * 8192});
    CHECK_EQ(r->err.size(), std::size_t{64 * 8192});
}

TEST(a_child_that_does_not_read_its_stdin_is_stopped_by_time_and_does_not_hang) {
    ProcessSpec s = helper({"hang_stdin"});
    s.stdin_data = std::string(5000000, 'q');
    s.timeout_ms = 500;
    const auto t0 = std::chrono::steady_clock::now();
    auto r = runner()->run(s);
    CHECK(r.has_value());
    CHECK(r->end == ProcessResult::End::TimedOut);
    CHECK(std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() < 8.0);
}

TEST(grandchild_processes_die_with_the_child) {
    const auto marker = std::filesystem::temp_directory_path() / "rudo_grandchild.txt";
    std::filesystem::remove(marker);
    auto r = runner()->run(helper({"child", marker.string()}));
    CHECK(r.has_value());
    CHECK(r->out.find("launched") != std::string::npos);
    std::this_thread::sleep_for(std::chrono::milliseconds(2800));  // the grandchild would write the file after 1.5 s if it were still alive
    CHECK(!std::filesystem::exists(marker));
    std::filesystem::remove(marker);
}

#ifdef __linux__
TEST(grandchildren_in_another_session_die_too) {
    const auto marker = std::filesystem::temp_directory_path() / "rudo_stray.txt";
    std::filesystem::remove(marker);
    CHECK(runner()->run(helper({"stray", marker.string()})).has_value());
    ProcessSpec hung = helper({"stray", marker.string(), "wait"});
    hung.timeout_ms = 300;
    const auto r = runner()->run(hung);
    CHECK(r.has_value() && r->end == ProcessResult::End::TimedOut);
    std::this_thread::sleep_for(std::chrono::milliseconds(2800));
    CHECK(!std::filesystem::exists(marker));
    std::filesystem::remove(marker);
}

TEST(the_children_of_the_host_program_are_left_alone) {
    const pid_t own = ::fork();
    if (own == 0) {
        ::pause();
        ::_exit(0);
    }
    CHECK(runner()->run(helper({"stray", "/dev/null"})).has_value());
    CHECK_EQ(::waitpid(own, nullptr, WNOHANG), 0);  // still running
    ::kill(own, SIGKILL);
    ::waitpid(own, nullptr, 0);
}
#endif

TEST(the_memory_limit_is_applied) {
    ProcessSpec s = helper({"alloc"});
    s.memory_limit = 64u << 20;
    auto r = runner()->run(s);
    CHECK(r.has_value());
    if (r->exit_code == 0 && r->end == ProcessResult::End::Exited) {
        const double total = *as_number(get(parsed(*r), "total"));
        CHECK(total <= 200.0 * (1 << 20));  // with a 64 MiB cap it cannot have reserved gigabytes
    }
}

TEST(an_unknown_program_is_a_fatal_process_error) {
    ProcessSpec s;
    s.program = (std::filesystem::temp_directory_path() / "missing" / "nothing.exe").string();
    auto r = runner()->run(s);
    CHECK(!r.has_value());
    CHECK(r.error().fatal);
    CHECK(r.error().source == Error::Source::Process);
}

TEST(the_path_is_not_searched) {
    ProcessSpec s;
#ifdef _WIN32
    s.program = "cmd.exe";  // relative: without an absolute path it must not be found
#else
    s.program = "sh";
#endif
    s.args = {"/c", "echo", "hello"};
    auto r = runner()->run(s);
    CHECK(!r.has_value());
}

TEST(many_runs_in_a_row_do_not_accumulate_handles) {
    auto rn = runner();
    for (int i = 0; i < 60; ++i) {
        auto r = rn->run(helper({"echo", "x"}));
        CHECK(r.has_value());
        if (!r) return;
    }
#ifdef _WIN32
    DWORD handles = 0;
    GetProcessHandleCount(GetCurrentProcess(), &handles);
#else
    const auto handles = std::distance(std::filesystem::directory_iterator("/dev/fd"), std::filesystem::directory_iterator{});
#endif
    CHECK(handles < 200);
}

// --- end to end: a two-step flow with a fake model and a real program ---

namespace {

struct ScriptClient : Engine {
    std::vector<std::string> replies;
    std::size_t next = 0;
    std::string_view kind() const override { return "fake"; }
    Result<Reply> generate(const Request&) override {
        Reply c;
        c.content = next < replies.size() ? replies[next++] : "{}";
        return c;
    }
};

}  // namespace

TEST(complete_flow_with_a_fake_model_and_a_real_program) {
    const std::filesystem::path exe = RUDO_HELPER;
    // `calc` is a program of the helper: the flow calls it with the base and kind the "model" extracted.
    const std::string text = R"(flow vat
step extract
  model = "m"
  prompt = "{input}"
  output = { base: number, kind: enum("general", "reduced") }
  check = base > 0
step compute
  exec = "helper"
  args = ["calc", extract.base, extract.kind]
  effects = pure
  output = { vat: number, total: number }
  check = abs(extract.base + vat - total) < 0.01
)";
    LoadedProgram l = load_program(text);
    CHECK(l.ok());
    ProjectConfig allow;
    allow.file = "rudo.json";
    AllowedProgram p;
    p.name = "helper";
    p.path = exe;
    p.sha256 = *sha256_of_file(exe);
    allow.programs["helper"] = p;
    auto native = runner();
    ExecContext ctx;
    ctx.project = &allow;
    ctx.runner = native.get();

    ScriptClient c;
    c.replies = {R"({"base":100,"kind":"general"})"};
    VectorSink sink;
    const BatchSummary s = batch(*l.program, {{"d", "x"}}, c, {}, {}, sink, &ctx);
    CHECK(!s.error);
    CHECK_EQ(s.accepted_first, 1);
    auto doc = parse(sink.lines.back());
    CHECK_EQ(*as_number(get(*get(*doc, "response"), "vat")), 21.0);
    CHECK_EQ(*as_number(get(*get(*doc, "response"), "total")), 121.0);

    // With another kind the result changes: the program decides it, not the model.
    ScriptClient c2;
    c2.replies = {R"({"base":200,"kind":"reduced"})"};
    VectorSink sink2;
    batch(*l.program, {{"d", "x"}}, c2, {}, {}, sink2, &ctx);
    CHECK_EQ(*as_number(get(*get(*parse(sink2.lines.back()), "response"), "vat")), 20.0);

    // If someone changes the binary, it does not run.
    allow.programs["helper"].sha256 = std::string(64, '0');
    ScriptClient c3;
    c3.replies = {R"({"base":100,"kind":"general"})"};
    VectorSink sink3;
    const BatchSummary s3 = batch(*l.program, {{"d", "x"}}, c3, {}, {}, sink3, &ctx);
    CHECK(s3.error.has_value() && s3.error->msg.find("has changed") != std::string::npos);
}

int main() { return minitest::run_all(); }
