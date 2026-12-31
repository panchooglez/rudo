#include "platform/net.hpp"

#include "core/text.hpp"

namespace rudo {

Error net_error(std::string msg) {
    Error e;
    e.msg = std::move(msg);
    e.fatal = true;
    return e;
}

std::string build_post(int port, std::string_view path, std::string_view body) {
    std::string r;
    r += "POST ";
    r += path;
    r += " HTTP/1.0\r\nHost: 127.0.0.1:" + std::to_string(port);
    r += "\r\nContent-Type: application/json\r\nContent-Length: " + std::to_string(body.size());
    r += "\r\nConnection: close\r\n\r\n";
    r += body;
    return r;
}

std::string build_get(int port, std::string_view path) {
    return "GET " + std::string(path) + " HTTP/1.0\r\nHost: 127.0.0.1:" + std::to_string(port) + "\r\nConnection: close\r\n\r\n";
}

namespace {

// Value (trimmed) of a header, or "" if it is missing.
// `name` is in lower case.
std::string header_value(std::string_view headers, std::string_view name) {
    std::size_t pos = 0;
    while (pos < headers.size()) {
        std::size_t eol = headers.find("\r\n", pos);
        if (eol == std::string_view::npos) eol = headers.size();
        const std::string_view line = headers.substr(pos, eol - pos);
        const std::size_t colon = line.find(':');
        if (colon != std::string_view::npos && to_lower(line.substr(0, colon)) == name) {
            std::string_view v = line.substr(colon + 1);
            while (!v.empty() && (v.front() == ' ' || v.front() == '\t')) v.remove_prefix(1);
            while (!v.empty() && (v.back() == ' ' || v.back() == '\t')) v.remove_suffix(1);
            return std::string(v);
        }
        pos = eol + 2;
    }
    return {};
}

}  // namespace

Result<HttpResponse> parse_http_response(std::string_view raw) {
    const std::size_t end = raw.find("\r\n\r\n");
    if (end == std::string_view::npos) {
        return fail_fatal(
            raw.empty() ? "Ollama closed the connection without responding."
                        : "Incomplete HTTP response: the connection was cut before the headers ended.");
    }
    const std::string_view head = raw.substr(0, end);
    std::string_view body = raw.substr(end + 4);

    const std::size_t eol = head.find("\r\n");
    const std::string_view status_line = head.substr(0, eol);
    const std::string_view headers = eol == std::string_view::npos ? std::string_view{} : head.substr(eol + 2);

    // "HTTP/1.0 200 OK"
    const std::size_t sp = status_line.find(' ');
    HttpResponse resp;
    if (!status_line.starts_with("HTTP/1.") || sp == std::string_view::npos ||
        std::from_chars(status_line.data() + sp + 1, status_line.data() + status_line.size(), resp.status).ec !=
            std::errc{}) {
        return fail_fatal("Invalid HTTP response: `" + std::string(status_line.substr(0, 60)) +
                                         "`. Are you sure that is the port of Ollama?");
    }

    if (to_lower(header_value(headers, "transfer-encoding")).find("chunked") != std::string::npos) {
        return fail_fatal("The server responded with `chunked`, which is not supported (HTTP/1.0 was requested).");
    }

    const std::string cl = header_value(headers, "content-length");
    if (!cl.empty()) {
        std::size_t n = 0;
        if (std::from_chars(cl.data(), cl.data() + cl.size(), n).ec != std::errc{}) {
            return fail_fatal("Invalid Content-Length: `" + cl + "`.");
        }
        if (body.size() < n) {
            return fail_fatal("Truncated response: expected " + std::to_string(n) +
                                             " bytes and got " + std::to_string(body.size()) + ".");
        }
        body = body.substr(0, n);
    }
    resp.body = std::string(body);
    return resp;
}

Result<HttpResponse> http_post(int port, std::string_view path, std::string_view body,
                                      Timeouts timeouts) {
    auto raw = exchange(port, build_post(port, path, body), timeouts);
    if (!raw) return std::unexpected(raw.error());
    return parse_http_response(*raw);
}

Result<HttpResponse> http_get(int port, std::string_view path, Timeouts timeouts) {
    auto raw = exchange(port, build_get(port, path), timeouts);
    if (!raw) return std::unexpected(raw.error());
    return parse_http_response(*raw);
}

}  // namespace rudo
