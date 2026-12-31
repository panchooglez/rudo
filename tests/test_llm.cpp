// Tests that need no network: request, response, HTTP and fake model.
#include <string>

#include "platform/ollama_wire.hpp"
#include "doubles.hpp"
#include "minitest.hpp"
#include "platform/net.hpp"

using namespace rudo;

namespace {

bool contains(const std::string& s, std::string_view part) { return s.find(part) != std::string::npos; }

Json parse_ok(std::string_view text) {
    auto r = parse(text);
    if (!r) {
        std::printf("    invalid test JSON: %s\n", r.error().msg.c_str());
        ++minitest::failures_in_current();
        return Json{};
    }
    return *r;
}

}  // namespace

// --- request ---

TEST(the_request_carries_what_the_reference_says) {
    Request req;
    req.model = "qwen3:4b-instruct";
    req.prompt = "Extract this";
    req.ctx = 2048;
    req.max_out = 100;
    req.schema = parse_ok(R"({"type":"object"})");

    const Json body = build_body(req);
    CHECK_EQ(*as_string(get(body, "model")), std::string("qwen3:4b-instruct"));
    CHECK_EQ(*as_bool(get(body, "stream")), false);
    CHECK(get(body, "format") != nullptr);

    const Json* opts = get(body, "options");
    CHECK(opts != nullptr);
    if (opts) {
        CHECK_EQ(*as_number(get(*opts, "temperature")), 0.0);
        CHECK_EQ(*as_number(get(*opts, "seed")), 42.0);
        CHECK_EQ(*as_number(get(*opts, "num_ctx")), 2048.0);
        CHECK_EQ(*as_number(get(*opts, "num_predict")), 100.0);
    }

    req.temperature = 0.8;
    const Json varied = build_body(req, 7);
    CHECK_EQ(*as_number(get(*get(varied, "options"), "temperature")), 0.8);
    CHECK_EQ(*as_number(get(*get(varied, "options"), "seed")), 7.0);

    CHECK_EQ(*as_string(get(body, "prompt")), std::string("Extract this"));
    CHECK(get(body, "think") != nullptr && std::get_if<bool>(&get(body, "think")->v) && !std::get<bool>(get(body, "think")->v));
}

TEST(without_a_schema_there_is_no_format) {
    Request req;
    req.model = "m";
    req.prompt = "hello";
    CHECK(get(build_body(req), "format") == nullptr);
}

TEST(the_request_survives_json_with_odd_characters) {
    Request req;
    req.model = "m";
    req.prompt = "line 1\nline 2 \"in quotes\" \\ 😀";
    auto back = parse(dump(build_body(req)));
    CHECK(back.has_value());
    if (back) {
        CHECK_EQ(*as_string(get(*back, "prompt")), req.prompt);
    }
}

// --- response ---

TEST(reads_a_real_ollama_response) {
    const Json j = parse_ok(
        R"({"model":"qwen3:4b-instruct","created_at":"2026-12-17T01:23:13Z","response":"Hi! 😊 How","done":true,"done_reason":"length","total_duration":14012558700,"load_duration":13021129000,"prompt_eval_count":11,"prompt_eval_cached_count":0,"prompt_eval_duration":517697000,"eval_count":8,"eval_duration":458437000})");
    auto r = parse_reply(j);
    CHECK(r.has_value());
    if (r) {
        CHECK_EQ(r->content, std::string("Hi! 😊 How"));
        CHECK(r->truncated);
        CHECK_EQ(r->tokens_in, 11);
        CHECK_EQ(r->tokens_out, 8);
    }
}

TEST(missing_counters_are_zero) {
    auto r = parse_reply(parse_ok(R"({"response":"x","done":true})"));
    CHECK(r.has_value());
    if (r) {
        CHECK_EQ(r->tokens_in, 0);
        CHECK_EQ(r->tokens_out, 0);
        CHECK(!r->truncated);
    }
}

TEST(a_response_with_an_error_or_without_content_is_fatal) {
    auto e = parse_reply(parse_ok(R"({"error":"out of memory"})"));
    CHECK(!e.has_value());
    if (!e) {
        CHECK(e.error().fatal);
        CHECK(contains(e.error().msg, "out of memory"));
    }
    auto s = parse_reply(parse_ok(R"({"done":true})"));
    CHECK(!s.has_value());
    CHECK(!parse_reply(parse_ok("[1,2]")).has_value());
}

// --- HTTP ---------------------------------------------------------------------

TEST(the_http_request_is_1_0_with_connection_close) {
    const std::string req = build_post(11434, "/api/generate", "{\"a\":1}");
    CHECK(req.starts_with("POST /api/generate HTTP/1.0\r\n"));
    CHECK(contains(req, "Host: 127.0.0.1:11434\r\n"));
    CHECK(contains(req, "Content-Length: 7\r\n"));
    CHECK(contains(req, "Connection: close\r\n"));
    CHECK(req.ends_with("\r\n\r\n{\"a\":1}"));
}

TEST(the_get_request_has_no_body) {
    const std::string req = build_get(11434, "/api/tags");
    CHECK(req.starts_with("GET /api/tags HTTP/1.0\r\n"));
    CHECK(contains(req, "Host: 127.0.0.1:11434\r\n"));
    CHECK(req.ends_with("\r\n\r\n"));
}

TEST(reads_an_ordinary_http_response) {
    auto r = parse_http_response("HTTP/1.0 200 OK\r\nContent-Type: application/json\r\nContent-Length: 2\r\n\r\n{}");
    CHECK(r.has_value());
    if (r) {
        CHECK_EQ(r->status, 200);
        CHECK_EQ(r->body, std::string("{}"));
    }
}

TEST(headers_are_case_insensitive) {
    auto r = parse_http_response("HTTP/1.1 404 Not Found\r\ncontent-LENGTH:   3  \r\n\r\nabcEXTRA");
    CHECK(r.has_value());
    if (r) {
        CHECK_EQ(r->status, 404);
        CHECK_EQ(r->body, std::string("abc"));  // drops whatever is left over
    }
}

TEST(without_content_length_the_body_is_everything_received) {
    auto r = parse_http_response("HTTP/1.0 200 OK\r\n\r\nhello\r\n\r\nthere");
    CHECK(r.has_value());
    if (r) CHECK_EQ(r->body, std::string("hello\r\n\r\nthere"));
}

TEST(detects_cut_or_invalid_responses) {
    auto empty = parse_http_response("");
    CHECK(!empty.has_value());
    if (!empty) CHECK(empty.error().fatal);

    CHECK(!parse_http_response("HTTP/1.0 200 OK\r\nContent-Le").has_value());       // half the headers
    CHECK(!parse_http_response("HTTP/1.0 200 OK\r\nContent-Length: 10\r\n\r\nabc").has_value());  // half the body
    CHECK(!parse_http_response("SSH-2.0-OpenSSH\r\n\r\n").has_value());             // not HTTP
    CHECK(!parse_http_response("HTTP/1.0 abc\r\n\r\n").has_value());                // unreadable status
    CHECK(!parse_http_response("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n4\r\nabcd\r\n0\r\n\r\n").has_value());
}

// --- fake model ---

TEST(the_fake_model_answers_in_order_and_keeps_the_requests) {
    FakeEngine fake({FakeEngine::say("one"), FakeEngine::say("two", "length")});
    Request req;
    req.model = "fake";
    req.prompt = "p1";
    auto a = fake.generate(req);
    req.prompt = "p2";
    auto b = fake.generate(req);
    CHECK(a && b);
    if (a && b) {
        CHECK_EQ(a->content, std::string("one"));
        CHECK_EQ(b->content, std::string("two"));
        CHECK(b->truncated);
    }
    CHECK_EQ(fake.seen.size(), std::size_t{2});
    CHECK_EQ(fake.seen[1].prompt, std::string("p2"));
}

TEST(the_fake_model_runs_out_of_responses_with_a_clear_error) {
    FakeEngine fake({FakeEngine::say("only one")});
    Request req;
    CHECK(fake.generate(req).has_value());
    auto r = fake.generate(req);
    CHECK(!r.has_value());
    if (!r) CHECK(contains(r.error().msg, "no prepared responses left"));
}

TEST(the_fake_model_can_simulate_a_network_failure) {
    Error e;
    e.msg = "Ollama is down";
    e.fatal = true;
    FakeEngine fake({std::unexpected(e)});
    auto r = fake.generate(Request{});
    CHECK(!r.has_value());
    if (!r) CHECK(r.error().fatal);
}

TEST(it_is_used_through_the_interface) {
    FakeEngine fake({FakeEngine::say("ok")});
    Engine& client = fake;  // the engine only knows Engine
    auto r = client.generate(Request{});
    CHECK(r.has_value());
}

TEST(reads_the_list_of_downloaded_models) {
    const auto models = parse_model_list(parse_ok(R"({"models":[{"name":"qwen3:4b"},{"name":"fake:latest"},{"other":1}]})"));
    CHECK(models.has_value());
    if (models) {
        CHECK_EQ(models->size(), std::size_t{2});
        CHECK(has_model(*models, "qwen3:4b"));
        CHECK(!has_model(*models, "qwen3"));  // without a tag it is ":latest"
        CHECK(has_model(*models, "fake"));
    }
    CHECK(has_model({"host:5000/yo/m:latest"}, "host:5000/yo/m"));
    CHECK(!parse_model_list(parse_ok("{}")).has_value());
    CHECK(!parse_model_list(parse_ok(R"({"models":3})")).has_value());
}

int main() { return minitest::run_all(); }
