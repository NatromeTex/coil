// Outgoing HTTP requests, over TLS for https. The runtime's own, for
// coil.web.RestClient, JWK sets and OAuth2. Connections are kept alive and
// shared by the program.
#pragma once

#include <coil/net/tls.hpp>

#include <chrono>
#include <condition_variable>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

#ifndef _WIN32
#include <pthread.h>
#include <signal.h>
#endif

namespace coil {
namespace net {

struct Url {
    bool https = false;
    bool ipc = false; // ipc://<service>: host is the service's name
    String host, path = "/"; // the path with its query
    int port = 80;

    static Url parse(const String &text) {
        Url u;
        std::size_t at = text.find("://");
        String scheme = x509::lower(text.substr(0, at == String::npos ? 0 : at));
        u.ipc = scheme == "ipc";
        if (scheme != "http" && scheme != "https" && !u.ipc) throw IoError("not an http, https or ipc URL: '" + text + "'");
        u.https = scheme == "https";
        u.port = u.https ? 443 : 80;
        std::size_t begin = at + 3, end = text.find_first_of("/?#", begin);
        String authority = text.substr(begin, end == String::npos ? String::npos : end - begin);
        if (end != String::npos) {
            u.path = text.substr(end, text.find('#', end) == String::npos ? String::npos : text.find('#', end) - end);
            if (u.path.empty() || u.path[0] != '/') u.path = "/" + u.path;
        }
        if (u.ipc && !valid_service_name(authority)) throw IoError("a bad service name in '" + text + "'");
        std::size_t colon = authority.rfind(':'), bracket = authority.find(']');
        if (colon != String::npos && (bracket == String::npos || colon > bracket)) {
            String p = authority.substr(colon + 1);
            if (p.empty() || p.size() > 5 || p.find_first_not_of("0123456789") != String::npos) throw IoError("a bad port in '" + text + "'");
            u.port = std::stoi(p);
            authority.erase(colon);
        }
        if (!authority.empty() && authority[0] == '[' && authority.back() == ']') authority = authority.substr(1, authority.size() - 2);
        u.host = authority;
        bool ok = !u.host.empty() && u.port > 0 && u.port < 65536;
        for (char c : u.host + u.path) ok = ok && static_cast<unsigned char>(c) > ' ' && c != 127;
        if (!ok || u.host.find('@') != String::npos) throw IoError("a bad URL: '" + text + "'");
        return u;
    }
    String origin_host() const {
        String h = host.find(':') == String::npos ? host : "[" + host + "]";
        return port == (https ? 443 : 80) ? h : h + ":" + std::to_string(port);
    }
    String origin() const { return (ipc ? "ipc://" : https ? "https://" : "http://") + origin_host(); }
};

struct HttpReply {
    int status = 0;
    String reason;
    std::vector<std::pair<String, String>> headers; // names in lower case
    std::vector<String> names;                      // the same names as they were sent
    String body;
    const String *header(const String &name) const {
        for (const auto &h : headers) {
            if (h.first == name) return &h.second;
        }
        return nullptr;
    }
};

struct HttpOptions {
    int connect_ms = 30000, read_ms = 30000;
    std::size_t max_size = 16 * 1024 * 1024; // of the answer's body
    bool redirects = true;                   // whether a GET follows them
};

namespace detail {

class Connection {
public:
    Connection(const Url &u, int connect_ms, int read_ms) {
        if (u.ipc && !local_connector()) throw IoError("ipc:// URLs need coil.ipc: the program has no @IpcService");
        Stream s = u.ipc ? local_connector()(u.host, connect_ms) : connect(u.host, u.port, connect_ms);
        s.timeout(read_ms);
        if (u.https) tls_ = std::make_unique<tls::Client>(std::move(s), u.host);
        else plain_ = std::move(s);
    }
    ~Connection() {
        if (tls_) tls_->close();
    }
    Connection(const Connection &) = delete;
    Connection &operator=(const Connection &) = delete;

    const Stream &stream() const { return tls_ ? tls_->stream() : plain_; }
    // Still open and quiet, so it can carry another request.
    bool idle() const { return in_.empty() && !(tls_ && tls_->buffered()) && !stream().readable(); }
    void timeout(int ms) { const_cast<Stream &>(stream()).timeout(ms); }
    bool answered() const { return answered_; } // something of the last answer was read
    bool reusable() const { return reusable_; }

    HttpReply run(const String &method, const String &request, std::size_t max_size) {
        answered_ = reusable_ = false;
        max_ = max_size;
        if (tls_) tls_->write(request);
        else plain_.write_all(request);
        HttpReply r;
        bool http11 = true;
        do {
            r = HttpReply();
            http11 = head(r);
        } while (r.status / 100 == 1);
        const String *coding = r.header("transfer-encoding"), *length = r.header("content-length");
        const String *connection = r.header("connection");
        String keep = connection ? x509::lower(*connection) : String();
        bool persistent = keep.find("close") == String::npos && (http11 || keep.find("keep-alive") != String::npos);
        if (method == "HEAD" || r.status == 204 || r.status == 304) {
        } else if (coding && x509::lower(*coding).find("chunked") != String::npos) {
            for (;;) {
                String size = line();
                size = size.substr(0, size.find_first_of("; "));
                if (size.empty() || size.size() > 7 || size.find_first_not_of("0123456789abcdefABCDEF") != String::npos) {
                    throw IoError("a malformed answer");
                }
                std::size_t n = std::stoul(size, nullptr, 16);
                if (n == 0) break;
                limit(r.body.size() + n);
                r.body += exactly(n);
                if (!line().empty()) throw IoError("a malformed answer");
            }
            for (int i = 0; !line().empty(); i++) { // trailers
                if (i > 200) throw IoError("a malformed answer");
            }
            persistent = persistent && !length;
        } else if (length) {
            if (length->empty() || length->size() > 9 || length->find_first_not_of("0123456789") != String::npos) {
                throw IoError("a malformed answer");
            }
            std::size_t n = std::stoul(*length);
            limit(n);
            r.body = exactly(n);
        } else {
            while (fill()) limit(in_.size());
            r.body = std::move(in_);
            in_.clear();
            persistent = false;
        }
        reusable_ = persistent && in_.empty() && r.status != 101;
        return r;
    }

private:
    void limit(std::size_t n) const {
        if (n > max_) throw IoError("the answer is too long");
    }
    bool fill() {
        String got = tls_ ? tls_->read() : plain_.read_some();
        in_ += got;
        answered_ = answered_ || !got.empty();
        return !got.empty();
    }
    String line() {
        std::size_t end;
        while ((end = in_.find('\n')) == String::npos) {
            if (in_.size() > 64 * 1024) throw IoError("a malformed answer");
            if (!fill()) throw IoError("the answer is cut short");
        }
        String l = in_.substr(0, end && in_[end - 1] == '\r' ? end - 1 : end);
        in_.erase(0, end + 1);
        return l;
    }
    String exactly(std::size_t n) {
        while (in_.size() < n) {
            if (!fill()) throw IoError("the answer is cut short");
        }
        String s = in_.substr(0, n);
        in_.erase(0, n);
        return s;
    }
    bool head(HttpReply &r) {
        String first = line();
        if (first.compare(0, 7, "HTTP/1.") != 0 || first.size() < 12) throw IoError("the server does not speak HTTP/1.1");
        r.status = std::atoi(first.c_str() + 9);
        if (first.size() > 13) r.reason = first.substr(13);
        for (String l = line(); !l.empty(); l = line()) {
            std::size_t colon = l.find(':');
            if (colon == String::npos || r.headers.size() > 200) throw IoError("a malformed answer");
            std::size_t from = l.find_first_not_of(" \t", colon + 1), to = l.find_last_not_of(" \t");
            r.names.push_back(l.substr(0, colon));
            r.headers.emplace_back(x509::lower(r.names.back()), from == String::npos ? String() : l.substr(from, to - from + 1));
        }
        return first[7] != '0';
    }

    std::unique_ptr<tls::Client> tls_;
    Stream plain_;
    String in_;
    std::size_t max_ = 0;
    bool answered_ = false, reusable_ = false;
};

// The idle connections, by origin. A thread of its own closes those that have
// been idle for a while, and ends when there are none.
class Pool {
public:
    static Pool &instance() {
        static Pool *p = new Pool; // never destroyed: its thread may use it while the process exits
        return *p;
    }
    std::unique_ptr<Connection> take(const String &origin) {
        std::unique_ptr<Connection> c;
        std::vector<std::unique_ptr<Connection>> dead; // closed outside the lock
        std::lock_guard<std::mutex> lk(m_);
        const auto found = idle_.find(origin);
        if (found == idle_.end()) return c;
        auto &list = found->second;
        while (!list.empty() && !c) {
            if (Clock::now() - list.back().since < keep && list.back().c->idle()) c = std::move(list.back().c);
            else dead.push_back(std::move(list.back().c));
            list.pop_back();
        }
        return c;
    }
    void put(const String &origin, std::unique_ptr<Connection> c) {
        std::unique_ptr<Connection> old;
        std::lock_guard<std::mutex> lk(m_);
        auto &list = idle_[origin];
        if (list.size() >= 8) {
            old = std::move(list.front().c);
            list.erase(list.begin());
        }
        list.push_back(Idle{std::move(c), Clock::now()});
        if (!closing_) {
            closing_ = true;
            std::thread([this] { close_idle(); }).detach();
        }
    }

private:
    using Clock = std::chrono::steady_clock;
    static constexpr std::chrono::seconds keep{30};
    struct Idle {
        std::unique_ptr<Connection> c;
        Clock::time_point since;
    };
    void close_idle() {
#ifndef _WIN32
        sigset_t all; // signals are for the thread that closes the application
        sigfillset(&all);
        pthread_sigmask(SIG_BLOCK, &all, nullptr);
#endif
        for (;;) {
            std::vector<std::unique_ptr<Connection>> dead;
            std::unique_lock<std::mutex> lk(m_);
            Clock::time_point now = Clock::now(), next = now + keep;
            bool any = false;
            for (auto &entry : idle_) {
                auto &list = entry.second;
                while (!list.empty() && now - list.front().since >= keep) {
                    dead.push_back(std::move(list.front().c));
                    list.erase(list.begin());
                }
                if (!list.empty()) {
                    any = true;
                    next = std::min(next, list.front().since + keep);
                }
            }
            if (!any) {
                idle_.clear();
                closing_ = false;
                return;
            }
            cv_.wait_until(lk, next);
        }
    }

    std::mutex m_;
    std::condition_variable cv_;
    std::map<String, std::vector<Idle>> idle_;
    bool closing_ = false;
};

// One request to one URL, on a kept connection if there is one. A request that
// the server can't have seen, or that may be repeated, is sent again if the
// kept connection turns out to be closed.
inline HttpReply exchange(const Url &u, const String &method, const String &request, const HttpOptions &o) {
    const String origin = u.origin();
    const bool repeatable = method == "GET" || method == "HEAD" || method == "PUT" || method == "DELETE" ||
                            method == "OPTIONS" || method == "TRACE";
    std::unique_ptr<Connection> c = Pool::instance().take(origin);
    for (;;) {
        const bool kept = c != nullptr;
        if (!c) c = std::make_unique<Connection>(u, o.connect_ms, o.read_ms);
        else c->timeout(o.read_ms);
        const std::size_t before = c->stream().written();
        try {
            HttpReply r = c->run(method, request, o.max_size);
            if (c->reusable()) Pool::instance().put(origin, std::move(c));
            return r;
        } catch (const TimeoutError &) { // the server may be working on it
            throw;
        } catch (const IoError &) {
            if (!kept || c->answered() || (!repeatable && c->stream().written() != before)) throw;
            c.reset();
        }
    }
}

} // namespace detail

// A request. Headers are given as they are. Throws IoError; every status is an
// answer. A GET follows redirects, but not from https to http.
inline HttpReply send_request(const String &method, const String &url, std::vector<std::pair<String, String>> headers,
                              const String &body, const HttpOptions &options) {
    Url u = Url::parse(url);
    for (int hops = 0;; hops++) {
        String request = method + " " + u.path + " HTTP/1.1\r\nHost: " + u.origin_host() + "\r\n";
        for (const auto &h : headers) {
            if ((h.first + h.second).find_first_of("\r\n") != String::npos) throw IoError("a line break in a header");
            request += h.first + ": " + h.second + "\r\n";
        }
        if (!body.empty() || method == "POST" || method == "PUT" || method == "PATCH") {
            request += "Content-Length: " + std::to_string(body.size()) + "\r\n";
        }
        HttpReply r = detail::exchange(u, method, request + "\r\n" + body, options);
        const String *to = r.header("location");
        if (!options.redirects || method != "GET" || !to || (r.status != 301 && r.status != 302 && r.status != 303 && r.status != 307 && r.status != 308)) return r;
        if (hops == 5) throw IoError("too many redirects");
        String next = *to;
        if (!next.empty() && next[0] == '/' && next.compare(0, 2, "//") != 0) next = u.origin() + next;
        Url target = Url::parse(next);
        // Or a server outside could send requests to the services inside.
        if (u.ipc != target.ipc) throw IoError("a redirect between ipc and the network");
        if (u.https && !target.https) throw IoError("a redirect from https to http");
        if (target.host != u.host || target.port != u.port) headers.clear(); // they may hold a token
        u = target;
    }
}

inline HttpReply http(const String &method, const String &url, std::vector<std::pair<String, String>> headers = {},
                      const String &body = "", int timeout_ms = 30000) {
    HttpOptions o;
    o.connect_ms = o.read_ms = timeout_ms;
    return send_request(method, url, std::move(headers), body, o);
}

} // namespace net
} // namespace coil
