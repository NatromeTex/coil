// coil.web.RestClient (Spring's): outgoing requests, over
// <coil/net/http_client.hpp>. Included by programs that name it.
#pragma once

#include <coil/json/mapper.hpp>
#include <coil/net/http_client.hpp>

namespace coil {
namespace web {

namespace client {

using Headers = std::vector<std::pair<String, String>>;

[[noreturn]] inline void illegal(const String &message) { throw Panic("IllegalArgumentException: " + message); }

struct Config {
    String base;
    Headers headers;
    net::HttpOptions options;
};

inline const String *find(const Headers &headers, const String &name) {
    for (const auto &h : headers) {
        if (http::detail::iequals(h.first, name)) return &h.second;
    }
    return nullptr;
}

// Refuses what would end the header early, and the headers that the client
// writes itself. The messages never have a value: it may be a secret.
inline void add_header(Headers &headers, const Nullable<String> &name, const Nullable<String> &value) {
    const String &n = rt::need(name, "header() name is null");
    const String &v = rt::need(value, "header() value is null");
    bool token = !n.empty();
    for (unsigned char c : n) token = token && c > ' ' && c < 127 && !std::strchr("\"(),/:;<=>?@[\\]{}", c);
    if (!token) illegal("invalid header name");
    for (const char *own : {"host", "connection", "content-length", "transfer-encoding", "expect", "upgrade"}) {
        if (http::detail::iequals(n, own)) illegal("restricted header name: \"" + n + "\"");
    }
    if (v.find_first_of(String("\r\n\0", 3)) != String::npos) illegal("invalid header value for header \"" + n + "\"");
    headers.emplace_back(n, v);
}

inline void add_headers(Headers &headers, const Nullable<String> &name, const Nullable<util::List<String>> &values) {
    const auto items = rt::need(values, "header() values are null");
    for (const auto &v : items.coil_items()) add_header(headers, name, v);
}

// Percent-encodes what `keep` doesn't have, besides letters, digits and -._~
inline String encode(const String &text, const char *keep) {
    static const char hex[] = "0123456789ABCDEF";
    String out;
    for (unsigned char c : text) {
        bool plain = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                     (c && std::strchr("-._~", c)) || (c && std::strchr(keep, c));
        if (plain) {
            out += static_cast<char>(c);
        } else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
    }
    return out;
}

// {name} placeholders, filled in order; their values can't add to the URL's structure.
inline String expand(const String &pattern, const std::vector<String> &values) {
    static const char *const structure = ":/?#[]@!$&'()*+,;=%";
    String out, literal;
    std::size_t next = 0;
    for (std::size_t i = 0; i < pattern.size(); i++) {
        std::size_t end = pattern[i] == '{' ? pattern.find('}', i) : String::npos;
        if (end == String::npos) {
            literal += pattern[i];
            continue;
        }
        if (next == values.size()) illegal("Not enough variable values available to expand '" + pattern.substr(i + 1, end - i - 1) + "'");
        out += encode(literal, structure) + encode(values[next++], "");
        literal.clear();
        i = end;
    }
    return out + encode(literal, structure);
}

struct Request {
    std::shared_ptr<const Config> config;
    String method;
    String url; // expanded, without the base URL
    Headers headers;
    Nullable<Any> body;
    std::vector<std::pair<Nullable<util::function::Predicate<Int>>, Nullable<util::function::Consumer<http::ResponseEntity<String>>>>>
        handlers;
};

// The URL without its query, for messages.
inline String shown(const String &url) { return url.substr(0, url.find_first_of("?#")); }

inline void serialize(Request &r, Headers &headers, String &out) {
    if (r.body.is_null()) return;
    const Any value = r.body.unchecked();
    const String *type = find(headers, "Content-Type");
    const bool form = type && net::x509::lower(*type).find("application/x-www-form-urlencoded") != String::npos;
    const char *content = "application/json";
    if (const String *text = value.view().template as<String>()) {
        out = *text;
        content = "text/plain;charset=UTF-8";
    } else if (form) {
        const auto *map = value.view().template as<util::Map<String, String>>();
        if (!map) illegal("a form body is a Map<String, String> or a String");
        for (const auto &e : map->coil_entries()) {
            if (!out.empty()) out += '&';
            out += encode(rt::str(e.coil_key()), "");
            if (!e.coil_value().is_null()) out += "=" + encode(rt::str(e.coil_value()), "");
        }
    } else {
        JsonWriter w;
        write(w, value);
        out = std::move(w.out);
    }
    if (!type) headers.emplace_back("Content-Type", content);
}

struct StatusError : Panic {
    StatusError(const String &message, std::shared_ptr<const http::ResponseEntity<String>> answer)
        : Panic(message), answer_(std::move(answer)) {}
    const void *details() const override { return answer_.get(); }

private:
    std::shared_ptr<const http::ResponseEntity<String>> answer_;
};

template <class T>
http::ResponseEntity<T> entity_of(const net::HttpReply &reply, const Nullable<T> &body) {
    http::ResponseEntity<T> e(body, Int(reply.status));
    for (std::size_t i = 0; i < reply.headers.size(); i++) {
        e = e.header(reply.names[i], reply.headers[i].second).unchecked();
    }
    return e;
}

// Sends the request; a 4xx or 5xx answer is an exception, unless a handler of
// onStatus() takes the status and returns.
inline net::HttpReply perform(Request &r) {
    String url = r.url;
    const String lower = net::x509::lower(url.substr(0, 8));
    if (lower.compare(0, 7, "http://") != 0 && lower != "https://" && lower.compare(0, 6, "ipc://") != 0) {
        String base = r.config->base;
        if (base.empty()) illegal("URI is not absolute: \"" + shown(url) + "\"");
        if (!url.empty() && url[0] == '/' && base.back() == '/') base.pop_back();
        // Never let what follows the base become part of its host.
        else if (!url.empty() && url[0] != '/' && url[0] != '?' && base.back() != '/') base += '/';
        url = base + url;
    }
    Headers headers = r.headers;
    for (const auto &h : r.config->headers) {
        if (!find(r.headers, h.first)) headers.push_back(h);
    }
    String body;
    serialize(r, headers, body);
    if (!find(headers, "Accept")) headers.emplace_back("Accept", "*/*");
    if (!find(headers, "User-Agent")) headers.emplace_back("User-Agent", "Coil");
    try {
        net::Url::parse(url);
    } catch (const net::IoError &) {
        illegal("not an http or https URL: \"" + shown(url) + "\"");
    }
    net::HttpReply reply;
    try {
        reply = net::send_request(r.method, url, std::move(headers), body, r.config->options);
    } catch (const std::exception &e) { // IoError, or a failure in TLS's cryptography
        throw Panic("ResourceAccessException: I/O error on " + r.method + " request for \"" + shown(url) + "\": " + e.what());
    }
    if (reply.status < 400 && r.handlers.empty()) return reply;
    const auto answer = std::make_shared<const http::ResponseEntity<String>>(
        entity_of<String>(reply, reply.body.empty() ? Nullable<String>() : Nullable<String>(reply.body)));
    for (auto &h : r.handlers) {
        if (!h.first.get("statusPredicate").test(Int(reply.status)).get("test()")) continue;
        h.second.get("errorHandler").accept(Nullable<http::ResponseEntity<String>>(*answer));
        return reply;
    }
    if (reply.status < 400 || reply.status > 599) return reply;
    String text = reply.status < 500 ? "HttpClientErrorException: " : "HttpServerErrorException: ";
    text += rt::str(Int(reply.status)) + " " + (reply.reason.empty() ? String(http::reason_phrase(reply.status)) : reply.reason) + ": ";
    if (reply.body.empty()) text += "[no body]";
    else text += "\"" + (reply.body.size() > 200 ? reply.body.substr(0, 200) + "... (" + rt::str(static_cast<Int>(reply.body.size())) + " bytes)" : reply.body) + "\"";
    throw StatusError(text, answer);
}

template <class T>
Nullable<T> extract(const net::HttpReply &reply) {
    if constexpr (std::is_same_v<T, String>) {
        return reply.body.empty() ? Nullable<String>() : Nullable<String>(reply.body);
    } else {
        Nullable<T> out;
        if (reply.body.empty()) return out;
        const String *type = reply.header("content-type");
        const String content = type ? *type : "application/octet-stream";
        const auto fail = [&](const String &why) -> Panic {
            return Panic("RestClientException: Error while extracting response for type [" + String(rt::class_name_of<T>()) +
                         "] and content type [" + content + "]" + why);
        };
        if (net::x509::lower(content).find("json") == String::npos) throw fail(": not JSON");
        try {
            read(JsonParser(reply.body).parse(), out);
        } catch (const JsonError &e) {
            throw fail(": " + e.message());
        }
        return out;
    }
}

// Copies are the same object.
template <class Self, class Data>
class Handle : public Object {
public:
    static constexpr bool coil_handle = true;
    Handle() = default;
    explicit Handle(std::shared_ptr<Data> d) : d_(std::move(d)) {}
    String coil_str() const { return Self::coil_qualified; }
    bool coil_eq(const Self &o) const { return d_ == o.d_; }
    Int coil_hash() const { return static_cast<Int>(reinterpret_cast<std::uintptr_t>(d_.get()) >> 4); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<Self> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

protected:
    std::shared_ptr<Data> d_;
};

} // namespace client

// retrieve(): what to make of the answer. The request is sent then.
class ResponseSpec : public client::Handle<ResponseSpec, client::Request> {
public:
    static constexpr const char *coil_qualified = "coil.web.RestClient.ResponseSpec";
    using Handle::Handle;

    Nullable<ResponseSpec> onStatus(const Nullable<util::function::Predicate<Int>> &matches,
                                    const Nullable<util::function::Consumer<http::ResponseEntity<String>>> &handler) {
        d_->handlers.emplace_back(matches, handler);
        return *this;
    }
    template <class T>
    Nullable<T> body(const Nullable<lang::Class<T>> &) {
        return client::extract<T>(client::perform(*d_));
    }
    template <class T>
    Nullable<T> body(const Nullable<json::TypeReference<T>, true> &) {
        return client::extract<T>(client::perform(*d_));
    }
    template <class T>
    Nullable<http::ResponseEntity<T>> toEntity(const Nullable<lang::Class<T>> &) {
        return entity<T>();
    }
    template <class T>
    Nullable<http::ResponseEntity<T>> toEntity(const Nullable<json::TypeReference<T>, true> &) {
        return entity<T>();
    }
    Nullable<http::ResponseEntity<Any>> toBodilessEntity() {
        return client::entity_of<Any>(client::perform(*d_), Nullable<Any>());
    }

private:
    template <class T>
    http::ResponseEntity<T> entity() {
        const net::HttpReply reply = client::perform(*d_);
        return client::entity_of<T>(reply, client::extract<T>(reply));
    }
};

namespace client {

// What get() and post() have in common.
template <class Self>
class Spec : public Handle<Self, Request> {
public:
    using Handle<Self, Request>::Handle;

    template <class... A>
    Nullable<Self> uri(const Nullable<String> &pattern, const A &...values) {
        std::vector<String> texts{rt::str(values)...};
        this->d_->url = expand(rt::need(pattern, "uri() is null"), texts);
        return self();
    }
    Nullable<Self> header(const Nullable<String> &name, const Nullable<util::List<String>> &values) {
        add_headers(this->d_->headers, name, values);
        return self();
    }
    Nullable<Self> accept(const Nullable<String> &type) {
        add_header(this->d_->headers, String("Accept"), type);
        return self();
    }
    Nullable<ResponseSpec> retrieve() { return ResponseSpec(std::make_shared<Request>(*this->d_)); }

protected:
    Self self() { return static_cast<Self &>(*this); }
};

} // namespace client

class RequestHeadersSpec : public client::Spec<RequestHeadersSpec> {
public:
    static constexpr const char *coil_qualified = "coil.web.RestClient.RequestHeadersSpec";
    using Spec::Spec;
};

class RequestBodySpec : public client::Spec<RequestBodySpec> {
public:
    static constexpr const char *coil_qualified = "coil.web.RestClient.RequestBodySpec";
    using Spec::Spec;

    Nullable<RequestBodySpec> contentType(const Nullable<String> &type) {
        auto &h = d_->headers;
        for (std::size_t i = h.size(); i-- > 0;) {
            if (http::detail::iequals(h[i].first, "Content-Type")) h.erase(h.begin() + static_cast<std::ptrdiff_t>(i));
        }
        client::add_header(h, String("Content-Type"), type);
        return self();
    }
    Nullable<RequestBodySpec> body(const Nullable<Any> &value) {
        d_->body = value;
        return self();
    }
};

class RestClientBuilder;

// A value that never changes, so requests of one client can run at once.
class RestClient : public client::Handle<RestClient, const client::Config> {
public:
    static constexpr const char *coil_qualified = "coil.web.RestClient";
    using Handle::Handle;
    RestClient() : Handle(std::make_shared<const client::Config>()) {}

    static Nullable<RestClient> create() { return RestClient(); }
    static Nullable<RestClient> create(const Nullable<String> &base) {
        client::Config c;
        c.base = rt::need(base, "baseUrl is null");
        return RestClient(std::make_shared<const client::Config>(std::move(c)));
    }
    static Nullable<RestClientBuilder> builder();

    Nullable<RequestHeadersSpec> get() { return start<RequestHeadersSpec>("GET"); }
    Nullable<RequestHeadersSpec> head() { return start<RequestHeadersSpec>("HEAD"); }
    Nullable<RequestHeadersSpec> delete_() { return start<RequestHeadersSpec>("DELETE"); } // "delete" in Coil
    Nullable<RequestBodySpec> post() { return start<RequestBodySpec>("POST"); }
    Nullable<RequestBodySpec> put() { return start<RequestBodySpec>("PUT"); }
    Nullable<RequestBodySpec> patch() { return start<RequestBodySpec>("PATCH"); }
    Nullable<RequestBodySpec> method(const Nullable<http::HttpMethod> &m) {
        return start<RequestBodySpec>(rt::need(m, "HttpMethod must not be null").text());
    }

private:
    template <class S>
    S start(const String &method) {
        auto r = std::make_shared<client::Request>();
        r->config = d_;
        r->method = method;
        for (unsigned char c : method) {
            if (c < 'A' || c > 'Z') client::illegal("invalid HTTP method");
        }
        return S(std::move(r));
    }
};

// Unlike the client, a builder is a value that its methods change.
class RestClientBuilder : public Object {
public:
    static constexpr const char *coil_qualified = "coil.web.RestClient.Builder";

    Nullable<RestClientBuilder> baseUrl(const Nullable<String> &base) {
        c_.base = rt::need(base, "baseUrl is null");
        return *this;
    }
    Nullable<RestClientBuilder> defaultHeader(const Nullable<String> &name, const Nullable<util::List<String>> &values) {
        client::add_headers(c_.headers, name, values);
        return *this;
    }
    Nullable<RestClientBuilder> connectTimeout(const Nullable<util::Duration> &timeout) {
        c_.options.connect_ms = millis(timeout);
        return *this;
    }
    Nullable<RestClientBuilder> readTimeout(const Nullable<util::Duration> &timeout) {
        c_.options.read_ms = millis(timeout);
        return *this;
    }
    Nullable<RestClientBuilder> maxResponseSize(const Nullable<Int> &bytes) {
        Int n = rt::need(bytes, "maxResponseSize is null");
        if (n < 0) client::illegal("maxResponseSize must not be negative");
        c_.options.max_size = static_cast<std::size_t>(n);
        return *this;
    }
    Nullable<RestClient> build() { return RestClient(std::make_shared<const client::Config>(c_)); }

    String coil_str() const { return coil_qualified; }
    bool coil_eq(const RestClientBuilder &o) const { return this == &o; }
    Int coil_hash() const { return rt::jhash(c_.base); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<RestClientBuilder> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

private:
    static int millis(const Nullable<util::Duration> &d) {
        util::Duration v = rt::need(d, "timeout is null");
        Int ms = v.toMillis().unchecked();
        if (ms <= 0 || ms > 1000000000) client::illegal("a timeout must be from 1ms to 11 days");
        return static_cast<int>(ms);
    }
    client::Config c_;
};

inline Nullable<RestClientBuilder> RestClient::builder() { return RestClientBuilder(); }

} // namespace web
} // namespace coil
