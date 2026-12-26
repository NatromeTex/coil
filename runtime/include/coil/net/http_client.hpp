// Outgoing HTTP requests, over TLS for https. The runtime's own, for JWK
// sets and OAuth2.
#pragma once

#include <coil/net/tls.hpp>

#include <memory>

namespace coil {
namespace net {

struct Url {
    bool https = false;
    String host, path = "/"; // the path with its query
    int port = 80;

    static Url parse(const String &text) {
        Url u;
        std::size_t at = text.find("://");
        String scheme = x509::lower(text.substr(0, at == String::npos ? 0 : at));
        if (scheme != "http" && scheme != "https") throw IoError("not an http or https URL: '" + text + "'");
        u.https = scheme == "https";
        u.port = u.https ? 443 : 80;
        std::size_t begin = at + 3, end = text.find_first_of("/?#", begin);
        String authority = text.substr(begin, end == String::npos ? String::npos : end - begin);
        if (end != String::npos) {
            u.path = text.substr(end, text.find('#', end) == String::npos ? String::npos : text.find('#', end) - end);
            if (u.path.empty() || u.path[0] != '/') u.path = "/" + u.path;
        }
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
};

struct HttpReply {
    int status = 0;
    std::vector<std::pair<String, String>> headers; // names in lower case
    String body;
    const String *header(const String &name) const {
        for (const auto &h : headers) {
            if (h.first == name) return &h.second;
        }
        return nullptr;
    }
};

namespace detail {

class HttpExchange {
public:
    HttpExchange(const Url &u, int timeout_ms) {
        Stream s = connect(u.host, u.port, timeout_ms);
        s.timeout(timeout_ms);
        if (u.https) tls_ = std::make_unique<tls::Client>(std::move(s), u.host);
        else plain_ = std::move(s);
    }
    ~HttpExchange() {
        if (tls_) tls_->close();
    }
    HttpExchange(const HttpExchange &) = delete;
    HttpExchange &operator=(const HttpExchange &) = delete;

    HttpReply run(const String &method, const String &request, const String &body) {
        if (tls_) tls_->write(request + body);
        else plain_.write_all(request + body);
        HttpReply r;
        do {
            r = HttpReply();
            head(r);
        } while (r.status / 100 == 1);
        if (method == "HEAD" || r.status == 204 || r.status == 304) return r;
        const String *coding = r.header("transfer-encoding"), *length = r.header("content-length");
        if (coding && x509::lower(*coding).find("chunked") != String::npos) {
            for (;;) {
                String size = line();
                size = size.substr(0, size.find_first_of("; "));
                if (size.empty() || size.size() > 7 || size.find_first_not_of("0123456789abcdefABCDEF") != String::npos) {
                    throw IoError("a malformed answer");
                }
                std::size_t n = std::stoul(size, nullptr, 16);
                if (n == 0) break;
                r.body += exactly(n);
                if (!line().empty()) throw IoError("a malformed answer");
                limit(r.body.size());
            }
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
        }
        return r;
    }

private:
    static void limit(std::size_t n) {
        if (n > 16 * 1024 * 1024) throw IoError("the answer is too long");
    }
    bool fill() {
        String got = tls_ ? tls_->read() : plain_.read_some();
        in_ += got;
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
    void head(HttpReply &r) {
        String first = line();
        if (first.compare(0, 7, "HTTP/1.") != 0 || first.size() < 12) throw IoError("the server does not speak HTTP/1.1");
        r.status = std::atoi(first.c_str() + 9);
        for (String l = line(); !l.empty(); l = line()) {
            std::size_t colon = l.find(':');
            if (colon == String::npos || r.headers.size() > 200) throw IoError("a malformed answer");
            std::size_t from = l.find_first_not_of(" \t", colon + 1), to = l.find_last_not_of(" \t");
            r.headers.emplace_back(x509::lower(l.substr(0, colon)), from == String::npos ? String() : l.substr(from, to - from + 1));
        }
    }

    std::unique_ptr<tls::Client> tls_;
    Stream plain_;
    String in_;
};

} // namespace detail

// One request, on a connection of its own. Headers are given as they are.
// Throws IoError; every status is an answer. A GET follows redirects, but
// not from https to http.
inline HttpReply http(const String &method, const String &url, std::vector<std::pair<String, String>> headers = {},
                      const String &body = "", int timeout_ms = 30000) {
    Url u = Url::parse(url);
    for (int hops = 0;; hops++) {
        String request = method + " " + u.path + " HTTP/1.1\r\nHost: " + u.origin_host() + "\r\nConnection: close\r\n";
        for (const auto &h : headers) {
            if ((h.first + h.second).find_first_of("\r\n") != String::npos) throw IoError("a line break in a header");
            request += h.first + ": " + h.second + "\r\n";
        }
        if (!body.empty() || method == "POST") request += "Content-Length: " + std::to_string(body.size()) + "\r\n";
        HttpReply r = detail::HttpExchange(u, timeout_ms).run(method, request + "\r\n", body);
        const String *to = r.header("location");
        if (method != "GET" || !to || (r.status != 301 && r.status != 302 && r.status != 303 && r.status != 307 && r.status != 308)) return r;
        if (hops == 5) throw IoError("too many redirects");
        String next = *to;
        if (!next.empty() && next[0] == '/' && next.compare(0, 2, "//") != 0) {
            next = (u.https ? "https://" : "http://") + u.origin_host() + next;
        }
        Url target = Url::parse(next);
        if (u.https && !target.https) throw IoError("a redirect from https to http");
        if (target.host != u.host || target.port != u.port) headers.clear(); // they may hold a token
        u = target;
    }
}

} // namespace net
} // namespace coil
