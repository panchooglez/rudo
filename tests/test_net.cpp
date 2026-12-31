// Network tests, against a fake server on 127.0.0.1.
// Ollama is not needed.
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#include <csignal>
#endif

#include <chrono>
#include <functional>
#include <string>
#include <thread>

#include "minitest.hpp"
#include "platform/ollama.hpp"

using namespace rudo;

namespace {

bool contains(const std::string& s, std::string_view part) { return s.find(part) != std::string::npos; }

#ifdef _WIN32
void wsa() {
    static const int rc = [] {
        WSADATA d;
        return WSAStartup(MAKEWORD(2, 2), &d);
    }();
    (void)rc;
}
void stop_listening(SOCKET s) { closesocket(s); }
using AddressLength = int;
#else
using SOCKET = int;
constexpr SOCKET INVALID_SOCKET = -1;
void wsa() { std::signal(SIGPIPE, SIG_IGN); }
void closesocket(SOCKET s) { ::close(s); }
void stop_listening(SOCKET s) { ::shutdown(s, SHUT_RDWR); }  // unblocks the accept
using AddressLength = socklen_t;
#endif

SOCKET listen_on_free_port(int& port) {
    wsa();
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    inet_pton(AF_INET, "127.0.0.1", &a.sin_addr);
    a.sin_port = 0;  // let the system choose
    bind(s, reinterpret_cast<sockaddr*>(&a), sizeof a);
    AddressLength len = sizeof a;
    getsockname(s, reinterpret_cast<sockaddr*>(&a), &len);
    port = ntohs(a.sin_port);
    listen(s, 1);
    return s;
}

// A port where certainly nobody listens.
int closed_port() {
    int port = 0;
    SOCKET s = listen_on_free_port(port);
    closesocket(s);
    return port;
}

// Reads the whole request (headers + body). It must be read completely: if the
// server closes with unread data, Windows sends an RST and the client may
// lose the response.
std::string read_request(SOCKET c) {
    std::string buf;
    char tmp[4096];
    for (;;) {
        const std::size_t he = buf.find("\r\n\r\n");
        if (he != std::string::npos) {
            std::size_t cl = 0;
            const std::size_t p = buf.find("Content-Length: ");
            if (p != std::string::npos) cl = static_cast<std::size_t>(std::stoul(buf.substr(p + 16)));
            if (buf.size() >= he + 4 + cl) break;
        }
        const int n = recv(c, tmp, sizeof tmp, 0);
        if (n <= 0) break;
        buf.append(tmp, static_cast<std::size_t>(n));
    }
    return buf;
}

void send_all(SOCKET c, const std::string& s) { send(c, s.data(), static_cast<int>(s.size()), 0); }

std::string http_reply(const std::string& body, const std::string& status = "200 OK") {
    return "HTTP/1.0 " + status + "\r\nContent-Type: application/json\r\nContent-Length: " +
           std::to_string(body.size()) + "\r\n\r\n" + body;
}

// Accepts ONE connection and hands it to the handler. The destructor waits for it to finish.
class FakeServer {
public:
    explicit FakeServer(std::function<void(SOCKET)> handler) {
        listener_ = listen_on_free_port(port_);
        thread_ = std::thread([this, handler = std::move(handler)] {
            SOCKET c = accept(listener_, nullptr, nullptr);
            if (c == INVALID_SOCKET) return;
            handler(c);
            closesocket(c);
        });
    }
    ~FakeServer() {
        stop_listening(listener_);  // if nobody connected, unblocks the accept
        thread_.join();
#ifndef _WIN32
        closesocket(listener_);
#endif
    }
    int port() const { return port_; }

private:
    SOCKET listener_ = INVALID_SOCKET;
    int port_ = 0;
    std::thread thread_;
};

Request sample_request() {
    Request r;
    r.model = "qwen3:4b-instruct";
    r.prompt = "hello";
    return r;
}

}  // namespace

TEST(reads_until_the_server_closes) {
    std::string seen;
    Result<HttpResponse> r = std::unexpected(Error{});
    {
        FakeServer server([&](SOCKET c) {
            seen = read_request(c);
            send_all(c, http_reply(R"({"ok":true})"));
        });
        r = http_post(server.port(), "/api/generate", R"({"x":1})");
    }
    CHECK(r.has_value());
    if (r) {
        CHECK_EQ(r->status, 200);
        CHECK_EQ(r->body, std::string(R"({"ok":true})"));
    }
    CHECK(seen.starts_with("POST /api/generate HTTP/1.0\r\n"));
    CHECK(seen.ends_with(R"({"x":1})"));
}

TEST(joins_a_response_that_arrives_in_pieces) {
    const std::string body = std::string(20000, 'a');  // larger than the read buffer
    const std::string full = http_reply(body);
    Result<HttpResponse> r = std::unexpected(Error{});
    {
        FakeServer server([&](SOCKET c) {
            read_request(c);
            send_all(c, full.substr(0, 10));
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
            send_all(c, full.substr(10, 5000));
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
            send_all(c, full.substr(5010));
        });
        r = http_post(server.port(), "/x", "{}");
    }
    CHECK(r.has_value());
    if (r) CHECK_EQ(r->body.size(), body.size());
}

TEST(a_closed_port_gives_an_understandable_error) {
    const int port = closed_port();
    auto r = http_post(port, "/x", "{}");
    CHECK(!r.has_value());
    if (!r) {
        CHECK(r.error().fatal);
        CHECK(contains(r.error().msg, "Cannot connect to Ollama"));
        CHECK(contains(r.error().msg, "ollama serve"));
        CHECK(contains(r.error().msg, std::to_string(port)));
    }
}

TEST(if_the_server_does_not_answer_the_timeout_fires) {
    Result<HttpResponse> r = std::unexpected(Error{});
    {
        FakeServer server([&](SOCKET c) {
            read_request(c);
            std::this_thread::sleep_for(std::chrono::milliseconds(1500));  // does not answer
        });
        r = http_post(server.port(), "/x", "{}", Timeouts{3000, 300});
    }
    CHECK(!r.has_value());
    if (!r) {
        CHECK(r.error().fatal);
        CHECK(contains(r.error().msg, "did not respond"));
    }
}

TEST(the_client_gives_up_before_the_server_finishes) {
    // Measures only the client side: the server takes 1.5 s and the client waits 0.3 s.
    std::chrono::milliseconds client_ms{0};
    {
        FakeServer server([&](SOCKET c) {
            read_request(c);
            std::this_thread::sleep_for(std::chrono::milliseconds(1500));
        });
        const auto t0 = std::chrono::steady_clock::now();
        (void)http_post(server.port(), "/x", "{}", Timeouts{3000, 300});
        client_ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0);
    }
    CHECK(client_ms.count() >= 250);
    CHECK(client_ms.count() < 1200);
}

TEST(a_server_that_closes_without_responding) {
    Result<HttpResponse> r = std::unexpected(Error{});
    {
        FakeServer server([&](SOCKET c) { read_request(c); });
        r = http_post(server.port(), "/x", "{}");
    }
    CHECK(!r.has_value());
    if (!r) CHECK(contains(r.error().msg, "without responding"));
}

TEST(the_ollama_client_reads_a_complete_response) {
    std::string seen;
    Result<Reply> r = std::unexpected(Error{});
    {
        FakeServer server([&](SOCKET c) {
            seen = read_request(c);
            send_all(c, http_reply(R"({"response":"{\"total\":121}","done":true,"done_reason":"stop","prompt_eval_count":30,"eval_count":9,"eval_duration":500000000})"));
        });
        r = OllamaEngine(server.port()).generate(sample_request());
    }
    CHECK(r.has_value());
    if (r) {
        CHECK_EQ(r->content, std::string(R"({"total":121})"));
        CHECK(!r->truncated);
        CHECK_EQ(r->tokens_in, 30);
        CHECK_EQ(r->tokens_out, 9);
    }
    // What the server received is a valid request.
    const auto sep = seen.find("\r\n\r\n");
    auto body = parse(seen.substr(sep == std::string::npos ? 0 : sep + 4));
    CHECK(body.has_value());
    if (body) CHECK_EQ(*as_string(get(*body, "model")), std::string("qwen3:4b-instruct"));
}

TEST(the_ollama_client_explains_that_the_model_is_missing) {
    Result<Reply> r = std::unexpected(Error{});
    {
        FakeServer server([&](SOCKET c) {
            read_request(c);
            send_all(c, http_reply(R"({"error":"model \"qwen3:4b-instruct\" not found, try pulling it first"})", "404 Not Found"));
        });
        r = OllamaEngine(server.port()).generate(sample_request());
    }
    CHECK(!r.has_value());
    if (!r) {
        CHECK(r.error().fatal);
        CHECK(contains(r.error().msg, "does not exist in Ollama"));
        CHECK(contains(r.error().msg, "ollama pull qwen3:4b-instruct"));
    }
}

TEST(the_ollama_client_with_other_http_errors) {
    Result<Reply> r = std::unexpected(Error{});
    {
        FakeServer server([&](SOCKET c) {
            read_request(c);
            send_all(c, http_reply(R"({"error":"llama runner process has terminated"})", "500 Internal Server Error"));
        });
        r = OllamaEngine(server.port()).generate(sample_request());
    }
    CHECK(!r.has_value());
    if (!r) {
        CHECK(r.error().fatal);
        CHECK(contains(r.error().msg, "HTTP 500"));
        CHECK(contains(r.error().msg, "llama runner process has terminated"));
    }
}

TEST(the_ollama_client_with_a_body_that_is_not_json) {
    Result<Reply> r = std::unexpected(Error{});
    {
        FakeServer server([&](SOCKET c) {
            read_request(c);
            send_all(c, http_reply("<html>hello</html>"));
        });
        r = OllamaEngine(server.port()).generate(sample_request());
    }
    CHECK(!r.has_value());
    if (!r) CHECK(contains(r.error().msg, "is not valid JSON"));
}

TEST(the_ollama_client_without_a_server) {
    auto r = OllamaEngine(closed_port()).generate(sample_request());
    CHECK(!r.has_value());
    if (!r) {
        CHECK(r.error().fatal);
        CHECK(contains(r.error().msg, "ollama serve"));
    }
}

int main() { return minitest::run_all(); }
