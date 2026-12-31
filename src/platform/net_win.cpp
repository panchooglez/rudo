// net_win.cpp · Windows sockets (Winsock). Equivalent to net_posix.cpp.
#include <winsock2.h>
#include <ws2tcpip.h>

#include <algorithm>
#include <climits>
#include <string>

#include "platform/net.hpp"

namespace rudo {
namespace {

// Winsock is initialized once; the system releases it when the process ends.
int wsa_startup() {
    static const int rc = [] {
        WSADATA data;
        return WSAStartup(MAKEWORD(2, 2), &data);
    }();
    return rc;
}

class Socket {
public:
    explicit Socket(SOCKET s) : s_(s) {}
    ~Socket() {
        if (s_ != INVALID_SOCKET) closesocket(s_);
    }
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;
    SOCKET get() const { return s_; }

private:
    SOCKET s_;
};

std::string seconds(int ms) {
    const int tenths = (ms + 50) / 100;  // one decimal
    std::string s = std::to_string(tenths / 10);
    if (tenths % 10) s += "." + std::to_string(tenths % 10);
    return s;
}

Error cannot_connect(int port, int code) {
    std::string msg = "Cannot connect to Ollama at 127.0.0.1:" + std::to_string(port) +
                      ". Is it running? Try: ollama serve";
    if (code != 0 && code != WSAECONNREFUSED) msg += " (network error " + std::to_string(code) + ")";
    return net_error(std::move(msg));
}

Error timed_out(int ms) {
    return net_error("Ollama did not respond in " + seconds(ms) +
                     " s. If the model is large it may be loading: check `ollama ps`. To wait longer, use --model-timeout or `model_timeout` in rudo.json.");
}

}  // namespace

Result<std::string> exchange(int port, const std::string& request, Timeouts timeouts) {
    if (const int rc = wsa_startup(); rc != 0) {
        return std::unexpected(net_error("Could not initialize Winsock (error " + std::to_string(rc) + ")."));
    }

    Socket sock(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    if (sock.get() == INVALID_SOCKET) {
        return std::unexpected(net_error("Could not create the socket (error " + std::to_string(WSAGetLastError()) + ")."));
    }

    // Only 127.0.0.1, no name resolution.
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<u_short>(port));
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);

    // Connection with a maximum time: non-blocking + select.
    u_long nonblocking = 1;
    ioctlsocket(sock.get(), FIONBIO, &nonblocking);
    if (connect(sock.get(), reinterpret_cast<const sockaddr*>(&addr), sizeof addr) == SOCKET_ERROR) {
        const int err = WSAGetLastError();
        if (err != WSAEWOULDBLOCK) return std::unexpected(cannot_connect(port, err));

        fd_set writable, failed;
        FD_ZERO(&writable);
        FD_ZERO(&failed);
        FD_SET(sock.get(), &writable);
        FD_SET(sock.get(), &failed);
        timeval tv{timeouts.connect_ms / 1000, (timeouts.connect_ms % 1000) * 1000};
        const int n = select(0, nullptr, &writable, &failed, &tv);
        if (n == 0) {
            return std::unexpected(net_error("Ollama did not accept the connection at 127.0.0.1:" + std::to_string(port) +
                                             " after " + seconds(timeouts.connect_ms) + " s."));
        }
        if (n == SOCKET_ERROR) return std::unexpected(cannot_connect(port, WSAGetLastError()));

        int so_error = 0;
        int len = sizeof so_error;
        getsockopt(sock.get(), SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&so_error), &len);
        if (so_error != 0 || FD_ISSET(sock.get(), &failed)) return std::unexpected(cannot_connect(port, so_error));
    }

    // Back to blocking, with a maximum time without data on each read/write.
    nonblocking = 0;
    ioctlsocket(sock.get(), FIONBIO, &nonblocking);
    const DWORD io = static_cast<DWORD>(timeouts.io_ms);
    setsockopt(sock.get(), SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&io), sizeof io);
    setsockopt(sock.get(), SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&io), sizeof io);

    // Send everything.
    std::size_t sent = 0;
    while (sent < request.size()) {
        const int chunk = static_cast<int>(std::min<std::size_t>(request.size() - sent, INT_MAX));
        const int n = send(sock.get(), request.data() + sent, chunk, 0);
        if (n == SOCKET_ERROR) {
            const int err = WSAGetLastError();
            if (err == WSAETIMEDOUT) return std::unexpected(timed_out(timeouts.io_ms));
            return std::unexpected(net_error("Error while sending the request to Ollama (network error " +
                                             std::to_string(err) + ")."));
        }
        sent += static_cast<std::size_t>(n);
    }

    // Read until the server closes (HTTP/1.0 + Connection: close).
    std::string response;
    char buf[8192];
    for (;;) {
        const int n = recv(sock.get(), buf, sizeof buf, 0);
        if (n == 0) break;
        if (n == SOCKET_ERROR) {
            const int err = WSAGetLastError();
            if (err == WSAETIMEDOUT) return std::unexpected(timed_out(timeouts.io_ms));
            return std::unexpected(net_error("Error while reading the response from Ollama (network error " +
                                             std::to_string(err) + ")."));
        }
        response.append(buf, static_cast<std::size_t>(n));
        if (response.size() > kMaxResponseBytes) {
            return std::unexpected(net_error("The response from Ollama exceeds " +
                                             std::to_string(kMaxResponseBytes >> 20) + " MiB; aborting."));
        }
    }
    return response;
}

}  // namespace rudo
