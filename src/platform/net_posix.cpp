// net_posix.cpp · Linux and macOS sockets. Equivalent to net_win.cpp.
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <string>

#include "platform/net.hpp"

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0  // macOS uses SO_NOSIGPIPE
#endif

namespace rudo {
namespace {

struct Socket {
    int fd;
    explicit Socket(int f) : fd(f) {}
    ~Socket() {
        if (fd >= 0) ::close(fd);
    }
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;
};

std::string seconds(int ms) {
    const int tenths = (ms + 50) / 100;
    std::string s = std::to_string(tenths / 10);
    if (tenths % 10) s += "." + std::to_string(tenths % 10);
    return s;
}

Error cannot_connect(int port, int code) {
    std::string msg = "Cannot connect to Ollama at 127.0.0.1:" + std::to_string(port) + ". Is it running? Try: ollama serve";
    if (code != 0 && code != ECONNREFUSED) msg += std::string(" (") + std::strerror(code) + ")";
    return net_error(std::move(msg));
}

Error timed_out(int ms) {
    return net_error("Ollama did not respond in " + seconds(ms) +
                     " s. If the model is large it may be loading: check `ollama ps`. To wait longer, use --model-timeout or `model_timeout` in rudo.json.");
}

Error io_error(const char* doing, int ms) {
    if (errno == EAGAIN || errno == EWOULDBLOCK) return timed_out(ms);
    return net_error(std::string("Error while ") + doing + " Ollama: " + std::strerror(errno) + ".");
}

}  // namespace

Result<std::string> exchange(int port, const std::string& request, Timeouts timeouts) {
    Socket sock(::socket(AF_INET, SOCK_STREAM, 0));
    if (sock.fd < 0) return std::unexpected(net_error(std::string("Could not create the socket: ") + std::strerror(errno)));
    ::fcntl(sock.fd, F_SETFD, FD_CLOEXEC);
#ifdef SO_NOSIGPIPE
    const int on = 1;
    ::setsockopt(sock.fd, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof on);
#endif

    sockaddr_in addr{};  // only 127.0.0.1, no name resolution
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<uint16_t>(port));
    ::inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);

    const int flags = ::fcntl(sock.fd, F_GETFL, 0);
    ::fcntl(sock.fd, F_SETFL, flags | O_NONBLOCK);
    if (::connect(sock.fd, reinterpret_cast<const sockaddr*>(&addr), sizeof addr) != 0) {
        if (errno != EINPROGRESS) return std::unexpected(cannot_connect(port, errno));
        pollfd p{sock.fd, POLLOUT, 0};
        const int n = ::poll(&p, 1, timeouts.connect_ms);
        if (n == 0) {
            return std::unexpected(net_error("Ollama did not accept the connection at 127.0.0.1:" + std::to_string(port) + " after " +
                                             seconds(timeouts.connect_ms) + " s."));
        }
        int so_error = 0;
        socklen_t len = sizeof so_error;
        ::getsockopt(sock.fd, SOL_SOCKET, SO_ERROR, &so_error, &len);
        if (n < 0 || so_error != 0) return std::unexpected(cannot_connect(port, so_error));
    }
    ::fcntl(sock.fd, F_SETFL, flags);

    const timeval io{timeouts.io_ms / 1000, static_cast<suseconds_t>((timeouts.io_ms % 1000) * 1000)};
    ::setsockopt(sock.fd, SOL_SOCKET, SO_RCVTIMEO, &io, sizeof io);
    ::setsockopt(sock.fd, SOL_SOCKET, SO_SNDTIMEO, &io, sizeof io);

    for (std::size_t sent = 0; sent < request.size();) {
        const ssize_t n = ::send(sock.fd, request.data() + sent, request.size() - sent, MSG_NOSIGNAL);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) return std::unexpected(io_error("sending the request to", timeouts.io_ms));
        sent += static_cast<std::size_t>(n);
    }

    std::string response;
    char buf[8192];
    for (;;) {
        const ssize_t n = ::recv(sock.fd, buf, sizeof buf, 0);
        if (n == 0) break;
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) return std::unexpected(io_error("reading the response from", timeouts.io_ms));
        response.append(buf, static_cast<std::size_t>(n));
        if (response.size() > kMaxResponseBytes) {
            return std::unexpected(net_error("The response from Ollama exceeds " + std::to_string(kMaxResponseBytes >> 20) + " MiB; aborting."));
        }
    }
    return response;
}

}  // namespace rudo
