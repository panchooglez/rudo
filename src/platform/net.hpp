// net.hpp · minimal HTTP against 127.0.0.1.
//
// Everything that does NOT depend on the system (building the request, reading the response) is
// here and is tested without a network. The only thing that touches sockets is `exchange`, which
// lives in net_win.cpp and net_posix.cpp.
#pragma once

#include <charconv>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>

#include "core/json.hpp"

namespace rudo {

struct Timeouts {
    int connect_ms = 3000;    // maximum to open the connection
    int io_ms = 300000;       // maximum without receiving data (inference returns nothing until it finishes)
};

struct HttpResponse {
    int status = 0;
    std::string body;
};

// Cap on what we accept to read, in case something answers without stopping.
inline constexpr std::size_t kMaxResponseBytes = 16u << 20;

// --- system dependent (net_win.cpp, net_posix.cpp) ---
// Connects to 127.0.0.1:port, sends `request` and reads until the server closes.
// All its errors have fatal = true and a message meant to be read.
Result<std::string> exchange(int port, const std::string& request, Timeouts timeouts);

// --- portable ---

Error net_error(std::string msg);

// HTTP/1.0 + Connection: close: the server does not use `chunked` and marks the end
// by closing, so reading until it closes is enough.
std::string build_post(int port, std::string_view path, std::string_view body);

std::string build_get(int port, std::string_view path);

Result<HttpResponse> parse_http_response(std::string_view raw);

Result<HttpResponse> http_post(int port, std::string_view path, std::string_view body,
                                      Timeouts timeouts = {});

Result<HttpResponse> http_get(int port, std::string_view path, Timeouts timeouts = {});

}  // namespace rudo
