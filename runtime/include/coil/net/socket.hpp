// Portable TCP sockets: the platform layer under coil.web's server and
// coil.data's database clients.
#pragma once

#include <coil/runtime.hpp>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <stdexcept>
#include <string>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#if !defined(_WIN32_WINNT) || _WIN32_WINNT < 0x0600
#undef _WIN32_WINNT
#define _WIN32_WINNT 0x0600 // WSAPoll, inet_pton, inet_ntop
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#ifdef _MSC_VER
#pragma comment(lib, "ws2_32.lib") // MinGW: coil passes -lws2_32
#endif
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace coil {

// The socket layer, per platform. Linux has SOCK_CLOEXEC, pipe2 and accept4;
// other POSIX systems (macOS) set the same flags with fcntl after the call;
// Windows uses Winsock, with a loopback UDP pair standing in for the pipe.
namespace net {

#ifdef _WIN32
using socket_t = SOCKET;
inline const socket_t invalid = INVALID_SOCKET;
#else
using socket_t = int;
inline const socket_t invalid = -1;
#endif

#ifdef MSG_NOSIGNAL
inline constexpr int send_flags = MSG_NOSIGNAL;
#else
inline constexpr int send_flags = 0; // macOS: SO_NOSIGPIPE; Windows: no SIGPIPE
#endif

// Winsock needs WSAStartup before the first call; it stays up until exit.
inline void init() {
#ifdef _WIN32
    static const bool ok = [] {
        WSADATA data;
        return ::WSAStartup(MAKEWORD(2, 2), &data) == 0;
    }();
    (void)ok;
#endif
}

inline int last_error() {
#ifdef _WIN32
    return ::WSAGetLastError();
#else
    return errno;
#endif
}

inline bool would_block(int err) {
#ifdef _WIN32
    return err == WSAEWOULDBLOCK || err == WSAEINTR;
#else
    return err == EAGAIN || err == EWOULDBLOCK || err == EINTR;
#endif
}

inline bool addr_in_use(int err) {
#ifdef _WIN32
    return err == WSAEADDRINUSE || err == WSAEACCES; // WSAEACCES: SO_EXCLUSIVEADDRUSE conflict
#else
    return err == EADDRINUSE;
#endif
}

inline String error_string(int err) {
#ifdef _WIN32
    char buf[512] = "";
    DWORD n = ::FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr,
                               static_cast<DWORD>(err), 0, buf, sizeof buf, nullptr);
    while (n > 0 && (buf[n - 1] == '\r' || buf[n - 1] == '\n' || buf[n - 1] == '.')) buf[--n] = '\0';
    return n > 0 ? String(buf) : "error " + std::to_string(err);
#else
    return std::strerror(err);
#endif
}

inline void close(socket_t s) {
    if (s == invalid) return;
#ifdef _WIN32
    ::closesocket(s);
#else
    ::close(s);
#endif
}

inline void set_opt(socket_t s, int level, int name, int value) {
    ::setsockopt(s, level, name, reinterpret_cast<const char *>(&value), sizeof value);
}

inline void set_nonblocking(socket_t s) {
#ifdef _WIN32
    u_long on = 1;
    ::ioctlsocket(s, FIONBIO, &on);
#else
    ::fcntl(s, F_SETFL, ::fcntl(s, F_GETFL) | O_NONBLOCK);
#endif
}

// Not inherited by child processes; no SIGPIPE where the platform needs a socket option.
inline void set_cloexec(socket_t s) {
#ifdef _WIN32
    ::SetHandleInformation(reinterpret_cast<HANDLE>(s), HANDLE_FLAG_INHERIT, 0);
#else
    ::fcntl(s, F_SETFD, ::fcntl(s, F_GETFD) | FD_CLOEXEC);
#endif
#ifdef SO_NOSIGPIPE
    set_opt(s, SOL_SOCKET, SO_NOSIGPIPE, 1);
#endif
}

// Lets a restarted server rebind at once. On Windows SO_REUSEADDR would let
// another process steal the port, so it asks for exclusive use instead.
inline void set_reuse_addr(socket_t s) {
#ifdef _WIN32
    set_opt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, 1);
#else
    set_opt(s, SOL_SOCKET, SO_REUSEADDR, 1);
#endif
}

inline socket_t tcp_socket(int domain) {
    init();
#if defined(SOCK_CLOEXEC)
    return ::socket(domain, SOCK_STREAM | SOCK_CLOEXEC, 0);
#else
    socket_t s = ::socket(domain, SOCK_STREAM, 0);
    if (s != invalid) set_cloexec(s);
    return s;
#endif
}

inline socket_t accept(socket_t listen_fd, sockaddr *addr, socklen_t *len) {
#ifdef __linux__
    return ::accept4(listen_fd, addr, len, SOCK_CLOEXEC | SOCK_NONBLOCK);
#else
    socket_t s = ::accept(listen_fd, addr, len);
    if (s != invalid) {
        set_cloexec(s);
        set_nonblocking(s);
    }
    return s;
#endif
}

inline std::ptrdiff_t recv(socket_t s, char *buf, std::size_t n) {
#ifdef _WIN32
    return ::recv(s, buf, static_cast<int>(std::min<std::size_t>(n, 1 << 30)), 0);
#else
    return ::recv(s, buf, n, 0);
#endif
}

inline std::ptrdiff_t send(socket_t s, const char *buf, std::size_t n) {
#ifdef _WIN32
    return ::send(s, buf, static_cast<int>(std::min<std::size_t>(n, 1 << 30)), send_flags);
#else
    return ::send(s, buf, n, send_flags);
#endif
}

inline int poll(pollfd *fds, std::size_t n, int timeout_ms) {
#ifdef _WIN32
    return ::WSAPoll(fds, static_cast<ULONG>(n), timeout_ms);
#else
    return ::poll(fds, static_cast<nfds_t>(n), timeout_ms);
#endif
}

// No more will be sent: the peer reads the end, while it can still send.
inline void shutdown_send(socket_t s) {
#ifdef _WIN32
    ::shutdown(s, SD_SEND);
#else
    ::shutdown(s, SHUT_WR);
#endif
}

// A pair that wakes poll(): [0] is polled, a byte written to [1] makes it readable.
// Windows' WSAPoll only takes sockets, so there it is two connected loopback UDP sockets.
inline bool wake_pair(socket_t fds[2]) {
#ifdef _WIN32
    init();
    fds[0] = ::socket(AF_INET, SOCK_DGRAM, 0);
    fds[1] = ::socket(AF_INET, SOCK_DGRAM, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int len = sizeof a;
    bool ok = fds[0] != invalid && fds[1] != invalid &&
              ::bind(fds[0], reinterpret_cast<sockaddr *>(&a), sizeof a) == 0 &&
              ::getsockname(fds[0], reinterpret_cast<sockaddr *>(&a), &len) == 0 &&
              ::connect(fds[1], reinterpret_cast<sockaddr *>(&a), sizeof a) == 0;
    if (!ok) {
        close(fds[0]);
        close(fds[1]);
        fds[0] = fds[1] = invalid;
        return false;
    }
    for (int i = 0; i < 2; ++i) {
        set_cloexec(fds[i]);
        set_nonblocking(fds[i]);
    }
    return true;
#elif defined(__linux__)
    return ::pipe2(fds, O_CLOEXEC | O_NONBLOCK) == 0;
#else
    if (::pipe(fds) != 0) return false;
    for (int i = 0; i < 2; ++i) {
        ::fcntl(fds[i], F_SETFD, FD_CLOEXEC);
        ::fcntl(fds[i], F_SETFL, ::fcntl(fds[i], F_GETFL) | O_NONBLOCK);
    }
    return true;
#endif
}

inline void wake(socket_t w) {
    char c = 1;
#ifdef _WIN32
    ::send(w, &c, 1, 0);
#else
    [[maybe_unused]] auto n = ::write(w, &c, 1);
#endif
}

// Takes what wake() wrote, so that the next poll() waits again.
inline void drain(socket_t r) {
    char buf[64];
#ifdef _WIN32
    while (::recv(r, buf, sizeof buf, 0) > 0) {
    }
#else
    while (::read(r, buf, sizeof buf) > 0) {
    }
#endif
}

// ---- Client connections (coil.data's database drivers) ---------------------

// A connected, blocking TCP stream that owns its socket. Reads and writes
// either finish or throw IoError (the drivers turn it into SQLState 08006).
class IoError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// A read or write that took longer than timeout() allows.
class TimeoutError : public IoError {
public:
    using IoError::IoError;
};

inline bool timed_out(int err) {
#ifdef _WIN32
    return err == WSAETIMEDOUT || err == WSAEWOULDBLOCK;
#else
    return err == EAGAIN || err == EWOULDBLOCK;
#endif
}

class Stream {
public:
    Stream() = default;
    explicit Stream(socket_t s) : s_(s) {}
    Stream(const Stream &) = delete;
    Stream &operator=(const Stream &) = delete;
    Stream(Stream &&o) noexcept : s_(o.s_), written_(o.written_) { o.s_ = invalid; }
    Stream &operator=(Stream &&o) noexcept {
        if (this != &o) {
            close();
            s_ = o.s_;
            written_ = o.written_;
            o.s_ = invalid;
        }
        return *this;
    }
    ~Stream() { close(); }

    bool is_open() const { return s_ != invalid; }
    void close() {
        net::close(s_);
        s_ = invalid;
    }

    void write_all(const void *data, std::size_t n) {
        const char *p = static_cast<const char *>(data);
        while (n > 0) {
            std::ptrdiff_t k = net::send(s_, p, n);
            if (k < 0) {
                int e = last_error();
                if (e == EINTR) continue;
                if (timed_out(e)) throw TimeoutError("write timed out");
                throw IoError("write failed: " + error_string(e));
            }
            p += k;
            written_ += static_cast<std::size_t>(k);
            n -= static_cast<std::size_t>(k);
        }
    }
    void write_all(const std::string &s) { write_all(s.data(), s.size()); }

    void read_exact(void *data, std::size_t n) {
        char *p = static_cast<char *>(data);
        while (n > 0) {
            std::ptrdiff_t k = net::recv(s_, p, n);
            if (k == 0) throw IoError("connection closed by the server");
            if (k < 0) {
                int e = last_error();
                if (e == EINTR) continue;
                if (timed_out(e)) throw TimeoutError("read timed out");
                throw IoError("read failed: " + error_string(e));
            }
            p += k;
            n -= static_cast<std::size_t>(k);
        }
    }
    std::string read_exact(std::size_t n) {
        std::string s(n, '\0');
        if (n) read_exact(&s[0], n);
        return s;
    }

    // What has arrived, waiting for it if need be; "" at the end.
    std::string read_some() {
        char buf[16384];
        for (;;) {
            std::ptrdiff_t k = net::recv(s_, buf, sizeof buf);
            if (k >= 0) return std::string(buf, static_cast<std::size_t>(k));
            int e = last_error();
            if (e == EINTR) continue;
            if (timed_out(e)) throw TimeoutError("read timed out");
            throw IoError("read failed: " + error_string(e));
        }
    }
    // How much has been sent so far.
    std::size_t written() const { return written_; }
    // Whether there is something to read now, or the end: an idle connection
    // that the other side has closed.
    bool readable() const {
        pollfd p{};
        p.fd = s_;
        p.events = POLLIN;
        return net::poll(&p, 1, 0) != 0;
    }
    // Reads and writes that wait longer than this fail.
    void timeout(int ms) {
#ifdef _WIN32
        DWORD t = static_cast<DWORD>(ms);
#else
        timeval t{};
        t.tv_sec = ms / 1000;
        t.tv_usec = (ms % 1000) * 1000;
#endif
        ::setsockopt(s_, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char *>(&t), sizeof t);
        ::setsockopt(s_, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char *>(&t), sizeof t);
    }

private:
    socket_t s_ = invalid;
    std::size_t written_ = 0;
};

// A service's name, as in ipc://auth-service: it becomes a file name, so it
// can't have anything else.
inline bool valid_service_name(const std::string &name) {
    if (name.empty() || name.size() > 63 || name[0] < 'a' || name[0] > 'z' || name.back() == '-') return false;
    for (char c : name) {
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) return false;
    }
    return true;
}

// How to reach a service by name. coil.ipc sets it; null without it.
using LocalConnector = Stream (*)(const std::string &service, int timeout_ms);
inline LocalConnector &local_connector() {
    static LocalConnector connector = nullptr;
    return connector;
}

// Connects to host:port, trying each address getaddrinfo gives, waiting at
// most timeout_ms for each (0: the system's own limit). Throws IoError with a
// message like "Connection refused (localhost:5432)".
inline Stream connect(const std::string &host, int port, int timeout_ms) {
    init();
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo *res = nullptr;
    std::string service = std::to_string(port);
    int rc = ::getaddrinfo(host.c_str(), service.c_str(), &hints, &res);
    if (rc != 0) throw IoError("unknown host '" + host + "'");
    std::string err = "no address";
    for (addrinfo *a = res; a; a = a->ai_next) {
        socket_t s = tcp_socket(a->ai_family);
        if (s == invalid) {
            err = error_string(last_error());
            continue;
        }
        bool ok;
        if (timeout_ms > 0) {
            set_nonblocking(s);
            ok = ::connect(s, a->ai_addr, static_cast<socklen_t>(a->ai_addrlen)) == 0;
            if (!ok) {
                int e = last_error();
#ifdef _WIN32
                bool pending = e == WSAEWOULDBLOCK;
#else
                bool pending = e == EINPROGRESS;
#endif
                if (pending) {
                    pollfd pfd{};
                    pfd.fd = s;
                    pfd.events = POLLOUT;
                    int n = net::poll(&pfd, 1, timeout_ms);
                    if (n == 1) {
                        int so = 0;
                        socklen_t len = sizeof so;
                        ::getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char *>(&so), &len);
                        ok = so == 0;
                        if (!ok) err = error_string(so);
                    } else {
                        err = n == 0 ? "connect timed out" : error_string(last_error());
                    }
                } else {
                    err = error_string(e);
                }
            }
            if (ok) { // back to blocking
#ifdef _WIN32
                u_long off = 0;
                ::ioctlsocket(s, FIONBIO, &off);
#else
                ::fcntl(s, F_SETFL, ::fcntl(s, F_GETFL) & ~O_NONBLOCK);
#endif
            }
        } else {
            ok = ::connect(s, a->ai_addr, static_cast<socklen_t>(a->ai_addrlen)) == 0;
            if (!ok) err = error_string(last_error());
        }
        if (ok) {
            ::freeaddrinfo(res);
            set_opt(s, IPPROTO_TCP, TCP_NODELAY, 1);
            return Stream(s);
        }
        close(s);
    }
    ::freeaddrinfo(res);
    throw IoError(err + " (" + host + ":" + service + ")");
}

} // namespace net

} // namespace coil
