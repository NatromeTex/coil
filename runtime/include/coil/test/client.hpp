// coil.test.RestTestClient: requests to the application that a test started,
// through its server, and assertions on the answers.
#pragma once

#include <coil/test/boot.hpp>
#include <coil/web/client.hpp>

namespace coil {
namespace test {

namespace client {

struct Exchange {
    String line; // "GET /items/1"
    net::HttpReply reply;
};
using Reply = std::shared_ptr<const Exchange>;

[[noreturn]] inline void failed(const Reply &r, const String &why) {
    String body = r->reply.body.substr(0, 2000);
    test::failed(why + "\n" + r->line + " answered " + std::to_string(r->reply.status) +
                 (body.empty() ? ", without a body" : ": " + body));
}

// "$.items[0].name", or without the "$."; null if there is none.
inline const web::JsonValue *find(const web::JsonValue &root, const String &path) {
    const web::JsonValue *v = &root;
    std::size_t i = 0;
    if (i < path.size() && path[i] == '$') i++;
    while (i < path.size()) {
        if (path[i] == '[') {
            std::size_t end = path.find(']', i);
            const String inside = end == String::npos ? String() : path.substr(i + 1, end - i - 1);
            i = end == String::npos ? path.size() : end + 1;
            if (inside.size() > 1 && (inside[0] == '\'' || inside[0] == '"')) {
                const String key = inside.substr(1, inside.size() - 2);
                const web::JsonValue *next = nullptr;
                for (const auto &m : v->members) next = m.first == key ? &m.second : next;
                v = next;
            } else {
                if (inside.empty() || inside.size() > 9 || inside.find_first_not_of("0123456789") != String::npos) {
                    throw Panic("IllegalArgumentException: jsonPath \"" + path + "\": only .name, ['name'] and [index] are supported");
                }
                const std::size_t at = std::stoul(inside);
                v = at < v->items.size() ? &v->items[at] : nullptr;
            }
        } else {
            if (path[i] == '.') i++;
            const std::size_t end = std::min(path.find_first_of(".[", i), path.size());
            const String key = path.substr(i, end - i);
            if (key.empty() || key == "*") {
                throw Panic("IllegalArgumentException: jsonPath \"" + path + "\": only .name, ['name'] and [index] are supported");
            }
            const web::JsonValue *next = nullptr;
            for (const auto &m : v->members) next = m.first == key ? &m.second : next;
            v = next;
            i = end;
        }
        if (!v) return nullptr;
    }
    return v;
}

inline bool same_number(const String &a, const String &b) { return a == b || std::strtod(a.c_str(), nullptr) == std::strtod(b.c_str(), nullptr); }

// Is `a` what is expected? Unless strict, objects may have more members, and
// arrays another order.
inline bool same(const web::JsonValue &e, const web::JsonValue &a, bool strict, const String &path, String &why) {
    const auto differs = [&](const String &what) {
        if (why.empty()) why = path + ": " + what;
        return false;
    };
    if (e.kind != a.kind) return differs("expected " + String(e.kind_name()) + " but was " + a.kind_name());
    switch (e.kind) {
    case web::JsonValue::NUL: return true;
    case web::JsonValue::BOOL: return e.boolean == a.boolean || differs(e.boolean ? "expected true but was false" : "expected false but was true");
    case web::JsonValue::NUMBER: return same_number(e.text, a.text) || differs("expected " + e.text + " but was " + a.text);
    case web::JsonValue::STRING: return e.text == a.text || differs("expected \"" + e.text + "\" but was \"" + a.text + "\"");
    case web::JsonValue::ARRAY:
        if (e.items.size() != a.items.size()) {
            return differs("expected " + std::to_string(e.items.size()) + " elements but was " + std::to_string(a.items.size()));
        }
        if (!strict) { // in any order
            std::vector<bool> taken(a.items.size());
            for (std::size_t i = 0; i < e.items.size(); i++) {
                std::size_t k = 0;
                String ignored = "-";
                while (k < a.items.size() && (taken[k] || !same(e.items[i], a.items[k], strict, path, ignored))) k++;
                if (k == a.items.size()) return differs("no element is like the expected [" + std::to_string(i) + "]");
                taken[k] = true;
            }
            return true;
        }
        for (std::size_t i = 0; i < e.items.size(); i++) {
            if (!same(e.items[i], a.items[i], strict, path + "[" + std::to_string(i) + "]", why)) return false;
        }
        return true;
    default:
        for (const auto &m : e.members) {
            const web::JsonValue *found = nullptr;
            for (const auto &o : a.members) found = o.first == m.first ? &o.second : found;
            if (!found) return differs("expected \"" + m.first + "\", which is missing");
            if (!same(m.second, *found, strict, path + "." + m.first, why)) return false;
        }
        if (strict && e.members.size() != a.members.size()) return differs("there are other members too");
        return true;
    }
}

inline web::JsonValue parse(const Reply &r) {
    try {
        return web::JsonParser(r->reply.body).parse();
    } catch (const web::JsonError &e) {
        failed(r, "The body is not JSON: " + e.message());
    }
}

inline String json_text(const Nullable<Any> &v) {
    web::JsonWriter w;
    web::write(w, v);
    return std::move(w.out);
}

template <class Self>
class Handle : public TestHandle<Self> {};

} // namespace client

class ResponseSpec;

template <class T>
class ExchangeResult : public client::Handle<ExchangeResult<T>> {
public:
    static constexpr const char *coil_qualified = "coil.test.RestTestClient.ExchangeResult";
    static constexpr const char *coil_simple = "ExchangeResult";
    ExchangeResult() = default;
    ExchangeResult(client::Reply r, Nullable<T> body) : reply_(std::move(r)), body_(std::move(body)) {}
    Nullable<Int> getStatus() { return Int(reply_->reply.status); }
    Nullable<String> getResponseHeader(const Nullable<String> &name) {
        const String *h = reply_->reply.header(net::x509::lower(rt::need(name, "header name is null")));
        return h ? Nullable<String>(*h) : Nullable<String>();
    }
    Nullable<T> getResponseBody() { return body_; }

private:
    client::Reply reply_;
    Nullable<T> body_;
};

template <class T>
class BodySpec : public client::Handle<BodySpec<T>> {
public:
    static constexpr const char *coil_qualified = "coil.test.RestTestClient.BodySpec";
    static constexpr const char *coil_simple = "BodySpec";
    BodySpec() = default;
    BodySpec(client::Reply r, Nullable<T> body) : reply_(std::move(r)), body_(std::move(body)) {}
    Nullable<BodySpec> isEqualTo(const Nullable<T> &expected) {
        // The object is a new one: without an equals(), its contents count.
        if (!test::arg(expected).like(rt::view(expected), rt::view(body_))) {
            client::failed(reply_, "Response body expected: " + Assertions::shown(rt::any_of(rt::view(expected))) + " but was: " +
                                       Assertions::shown(rt::any_of(rt::view(body_))));
        }
        return *this;
    }
    Nullable<ExchangeResult<T>> returnResult() { return ExchangeResult<T>(reply_, body_); }

private:
    client::Reply reply_;
    Nullable<T> body_;
};

class JsonPathAssertions;

class BodyContentSpec : public client::Handle<BodyContentSpec> {
public:
    static constexpr const char *coil_qualified = "coil.test.RestTestClient.BodyContentSpec";
    static constexpr const char *coil_simple = "BodyContentSpec";
    BodyContentSpec() = default;
    explicit BodyContentSpec(client::Reply r) : reply_(std::move(r)) {}
    Nullable<ExchangeResult<String>> isEmpty() {
        if (!reply_->reply.body.empty()) client::failed(reply_, "Expected an empty response body");
        return ExchangeResult<String>(reply_, null);
    }
    Nullable<BodyContentSpec> json(const Nullable<String> &expected) { return json(expected, Nullable<Boolean>(false)); }
    Nullable<BodyContentSpec> json(const Nullable<String> &expected, const Nullable<Boolean> &strict) {
        web::JsonValue want;
        try {
            want = web::JsonParser(rt::need(expected, "expected JSON is null")).parse();
        } catch (const web::JsonError &e) {
            throw Panic("IllegalArgumentException: the expected JSON is malformed: " + e.message());
        }
        String why;
        if (!client::same(want, client::parse(reply_), strict.get("strict"), "$", why)) client::failed(reply_, "JSON " + why);
        return *this;
    }
    Nullable<JsonPathAssertions> jsonPath(const Nullable<String> &path);
    Nullable<ExchangeResult<String>> returnResult() {
        return ExchangeResult<String>(reply_, web::client::extract<String>(reply_->reply));
    }

private:
    client::Reply reply_;
};

class JsonPathAssertions : public client::Handle<JsonPathAssertions> {
public:
    static constexpr const char *coil_qualified = "coil.test.RestTestClient.JsonPathAssertions";
    static constexpr const char *coil_simple = "JsonPathAssertions";
    JsonPathAssertions() = default;
    JsonPathAssertions(client::Reply r, String path) : reply_(std::move(r)), path_(std::move(path)) {
        const web::JsonValue root = client::parse(reply_);
        if (const web::JsonValue *v = client::find(root, path_)) {
            found_ = true;
            value_ = *v;
        }
    }
    Nullable<BodyContentSpec> isEqualTo(const Nullable<Any> &expected) {
        const String text = client::json_text(expected);
        const web::JsonValue want = web::JsonParser(text).parse();
        String why;
        if (!found_ && !expected.is_null()) fail("expected " + text + ", but there is no value");
        if (found_ && !client::same(want, value_, true, "", why)) fail("expected " + text + why);
        return done();
    }
    Nullable<BodyContentSpec> exists() {
        if (!found_ || value_.kind == web::JsonValue::NUL) fail("expected a value, but there is none");
        return done();
    }
    Nullable<BodyContentSpec> doesNotExist() {
        if (found_ && value_.kind != web::JsonValue::NUL) fail("expected no value, but there is one");
        return done();
    }
    Nullable<BodyContentSpec> isArray() {
        if (!found_ || value_.kind != web::JsonValue::ARRAY) fail("expected an array");
        return done();
    }
    Nullable<BodyContentSpec> isEmpty() {
        if (size()) fail("expected nothing in it");
        return done();
    }
    Nullable<BodyContentSpec> isNotEmpty() {
        if (!size()) fail("expected something in it");
        return done();
    }
    // Of an array: how many elements.
    Nullable<BodyContentSpec> hasSize(const Nullable<Int> &n) {
        const Int want = rt::need(n, "size is null");
        if (!found_ || value_.kind != web::JsonValue::ARRAY) fail("expected an array");
        if (Int(value_.items.size()) != want) {
            fail("expected " + rt::str(want) + " elements, but there are " + std::to_string(value_.items.size()));
        }
        return done();
    }

private:
    std::size_t size() const {
        if (!found_ || value_.kind == web::JsonValue::NUL) return 0;
        return value_.kind == web::JsonValue::ARRAY    ? value_.items.size()
               : value_.kind == web::JsonValue::OBJECT ? value_.members.size()
                                                       : value_.text.size() + (value_.kind == web::JsonValue::BOOL);
    }
    [[noreturn]] void fail(const String &why) const { client::failed(reply_, "JSON path \"" + path_ + "\": " + why); }
    Nullable<BodyContentSpec> done() const { return BodyContentSpec(reply_); }

    client::Reply reply_;
    String path_;
    bool found_ = false;
    web::JsonValue value_;
};

inline Nullable<JsonPathAssertions> BodyContentSpec::jsonPath(const Nullable<String> &path) {
    return JsonPathAssertions(reply_, rt::need(path, "path is null"));
}

class StatusAssertions : public client::Handle<StatusAssertions> {
public:
    static constexpr const char *coil_qualified = "coil.test.RestTestClient.StatusAssertions";
    static constexpr const char *coil_simple = "StatusAssertions";
    StatusAssertions() = default;
    explicit StatusAssertions(client::Reply r) : reply_(std::move(r)) {}
    Nullable<ResponseSpec> isEqualTo(const Nullable<Int> &status);
    Nullable<ResponseSpec> isOk();
    Nullable<ResponseSpec> isCreated();
    Nullable<ResponseSpec> isAccepted();
    Nullable<ResponseSpec> isNoContent();
    Nullable<ResponseSpec> isBadRequest();
    Nullable<ResponseSpec> isUnauthorized();
    Nullable<ResponseSpec> isForbidden();
    Nullable<ResponseSpec> isNotFound();
    Nullable<ResponseSpec> is2xxSuccessful();
    Nullable<ResponseSpec> is3xxRedirection();
    Nullable<ResponseSpec> is4xxClientError();
    Nullable<ResponseSpec> is5xxServerError();

private:
    Nullable<ResponseSpec> check(bool ok, const String &expected);
    client::Reply reply_;
};

class HeaderAssertions : public client::Handle<HeaderAssertions> {
public:
    static constexpr const char *coil_qualified = "coil.test.RestTestClient.HeaderAssertions";
    static constexpr const char *coil_simple = "HeaderAssertions";
    HeaderAssertions() = default;
    explicit HeaderAssertions(client::Reply r) : reply_(std::move(r)) {}
    Nullable<ResponseSpec> valueEquals(const Nullable<String> &name, const Nullable<String> &value);
    Nullable<ResponseSpec> exists(const Nullable<String> &name);
    Nullable<ResponseSpec> doesNotExist(const Nullable<String> &name);
    Nullable<ResponseSpec> contentType(const Nullable<String> &type);

private:
    const String *header(const Nullable<String> &name) const {
        return reply_->reply.header(net::x509::lower(rt::need(name, "header name is null")));
    }
    client::Reply reply_;
};

class ResponseSpec : public client::Handle<ResponseSpec> {
public:
    static constexpr const char *coil_qualified = "coil.test.RestTestClient.ResponseSpec";
    static constexpr const char *coil_simple = "ResponseSpec";
    ResponseSpec() = default;
    explicit ResponseSpec(client::Reply r) : reply_(std::move(r)) {}
    Nullable<StatusAssertions> expectStatus() { return StatusAssertions(reply_); }
    Nullable<HeaderAssertions> expectHeader() { return HeaderAssertions(reply_); }
    Nullable<BodyContentSpec> expectBody() { return BodyContentSpec(reply_); }
    template <class T>
    Nullable<BodySpec<T>> expectBody(const Nullable<lang::Class<T>> &) {
        return read<T>();
    }
    template <class T>
    Nullable<BodySpec<util::List<T>>> expectBodyList(const Nullable<lang::Class<T>> &) {
        return read<util::List<T>>();
    }

private:
    template <class T>
    BodySpec<T> read() {
        Nullable<T> body;
        try {
            body = web::client::extract<T>(reply_->reply);
        } catch (const Panic &e) {
            client::failed(reply_, e.what());
        }
        return BodySpec<T>(reply_, std::move(body));
    }
    client::Reply reply_;
};

inline Nullable<ResponseSpec> StatusAssertions::check(bool ok, const String &expected) {
    if (!ok) client::failed(reply_, "Status expected: <" + expected + "> but was: <" + std::to_string(reply_->reply.status) + ">");
    return ResponseSpec(reply_);
}
inline Nullable<ResponseSpec> StatusAssertions::isEqualTo(const Nullable<Int> &status) {
    const Int want = rt::need(status, "status is null");
    return check(reply_->reply.status == want, rt::str(want));
}
inline Nullable<ResponseSpec> StatusAssertions::isOk() { return isEqualTo(Int(200)); }
inline Nullable<ResponseSpec> StatusAssertions::isCreated() { return isEqualTo(Int(201)); }
inline Nullable<ResponseSpec> StatusAssertions::isAccepted() { return isEqualTo(Int(202)); }
inline Nullable<ResponseSpec> StatusAssertions::isNoContent() { return isEqualTo(Int(204)); }
inline Nullable<ResponseSpec> StatusAssertions::isBadRequest() { return isEqualTo(Int(400)); }
inline Nullable<ResponseSpec> StatusAssertions::isUnauthorized() { return isEqualTo(Int(401)); }
inline Nullable<ResponseSpec> StatusAssertions::isForbidden() { return isEqualTo(Int(403)); }
inline Nullable<ResponseSpec> StatusAssertions::isNotFound() { return isEqualTo(Int(404)); }
inline Nullable<ResponseSpec> StatusAssertions::is2xxSuccessful() { return check(reply_->reply.status / 100 == 2, "2xx"); }
inline Nullable<ResponseSpec> StatusAssertions::is3xxRedirection() { return check(reply_->reply.status / 100 == 3, "3xx"); }
inline Nullable<ResponseSpec> StatusAssertions::is4xxClientError() { return check(reply_->reply.status / 100 == 4, "4xx"); }
inline Nullable<ResponseSpec> StatusAssertions::is5xxServerError() { return check(reply_->reply.status / 100 == 5, "5xx"); }

inline Nullable<ResponseSpec> HeaderAssertions::valueEquals(const Nullable<String> &name, const Nullable<String> &value) {
    const String *h = header(name);
    const String &want = rt::need(value, "header value is null");
    if (!h || *h != want) {
        client::failed(reply_, "Response header '" + name.unchecked() + "' expected: <" + want + "> but was: <" + (h ? *h : "null") + ">");
    }
    return ResponseSpec(reply_);
}
inline Nullable<ResponseSpec> HeaderAssertions::exists(const Nullable<String> &name) {
    if (!header(name)) client::failed(reply_, "Response header '" + name.unchecked() + "' does not exist");
    return ResponseSpec(reply_);
}
inline Nullable<ResponseSpec> HeaderAssertions::doesNotExist(const Nullable<String> &name) {
    if (const String *h = header(name)) client::failed(reply_, "Response header '" + name.unchecked() + "' exists with value <" + *h + ">");
    return ResponseSpec(reply_);
}
// Without parameters, such as a charset, only the type counts.
inline Nullable<ResponseSpec> HeaderAssertions::contentType(const Nullable<String> &type) {
    const String *h = header(String("Content-Type"));
    const String &want = rt::need(type, "content type is null");
    String is = h ? *h : "null";
    if (is != want && (want.find(';') != String::npos || is.substr(0, is.find(';')) != want)) {
        client::failed(reply_, "Content type expected: <" + want + "> but was: <" + is + ">");
    }
    return ResponseSpec(reply_);
}

class RequestSpec : public client::Handle<RequestSpec> {
public:
    static constexpr const char *coil_qualified = "coil.test.RestTestClient.RequestSpec";
    static constexpr const char *coil_simple = "RequestSpec";
    RequestSpec() = default;
    RequestSpec(const char *method, String base) {
        d_->method = method;
        base_ = std::move(base);
    }
    template <class... V>
    Nullable<RequestSpec> uri(const Nullable<String> &pattern, const V &...values) {
        std::vector<String> texts{rt::str(values)...};
        d_->url = web::client::expand(rt::need(pattern, "uri() is null"), texts);
        return *this;
    }
    Nullable<RequestSpec> header(const Nullable<String> &name, const Nullable<util::List<String>> &values) {
        web::client::add_headers(d_->headers, name, values);
        return *this;
    }
    Nullable<RequestSpec> accept(const Nullable<String> &type) {
        web::client::add_header(d_->headers, String("Accept"), type);
        return *this;
    }
    Nullable<RequestSpec> contentType(const Nullable<String> &type) {
        web::client::add_header(d_->headers, String("Content-Type"), type);
        return *this;
    }
    Nullable<RequestSpec> cookie(const Nullable<String> &name, const Nullable<String> &value) {
        web::client::add_header(d_->headers, String("Cookie"),
                                rt::need(name, "cookie name is null") + "=" + rt::need(value, "cookie value is null"));
        return *this;
    }
    // Sent as Basic authentication.
    Nullable<RequestSpec> basicAuth(const Nullable<String> &name, const Nullable<String> &password) {
        const String text = rt::need(name, "username is null") + ":" + rt::need(password, "password is null");
        static const char digits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        String out;
        for (std::size_t i = 0; i < text.size(); i += 3) {
            std::uint32_t n = 0;
            for (std::size_t k = 0; k < 3; k++) n = n << 8 | (i + k < text.size() ? static_cast<unsigned char>(text[i + k]) : 0u);
            for (std::size_t k = 0; k < 4; k++) out += k > text.size() - i ? '=' : digits[n >> (18 - 6 * k) & 63];
        }
        web::client::add_header(d_->headers, String("Authorization"), String("Basic " + out));
        return *this;
    }
    Nullable<RequestSpec> body(const Nullable<Any> &value) {
        d_->body = value;
        return *this;
    }
    Nullable<ResponseSpec> exchange() {
        String body;
        web::client::Headers headers = d_->headers;
        web::client::serialize(*d_, headers, body);
        const String url = d_->url.empty() ? "/" : d_->url;
        auto x = std::make_shared<client::Exchange>();
        x->line = d_->method + " " + url;
        try {
            x->reply = net::send_request(d_->method, base_ + (url[0] == '/' ? "" : "/") + url, headers, body, net::HttpOptions());
        } catch (const std::exception &e) {
            test::failed(x->line + " got no answer: " + e.what());
        }
        return ResponseSpec(x);
    }

private:
    std::shared_ptr<web::client::Request> d_ = std::make_shared<web::client::Request>();
    String base_;
};

class RestTestClient : public client::Handle<RestTestClient> {
public:
    static constexpr const char *coil_qualified = "coil.test.RestTestClient";
    static constexpr const char *coil_simple = "RestTestClient";
    RestTestClient() = default;
    explicit RestTestClient(const boot::detail::State &s) {
        for (const auto &p : s.server_props) {
            if (p.first == "local.server.port") base_ = "http://127.0.0.1:" + p.second;
        }
        if (base_.empty()) throw Panic("IllegalStateException: RestTestClient needs an application with a web server");
    }
    Nullable<RequestSpec> get() { return RequestSpec("GET", base_); }
    Nullable<RequestSpec> head() { return RequestSpec("HEAD", base_); }
    Nullable<RequestSpec> post() { return RequestSpec("POST", base_); }
    Nullable<RequestSpec> put() { return RequestSpec("PUT", base_); }
    Nullable<RequestSpec> patch() { return RequestSpec("PATCH", base_); }
    Nullable<RequestSpec> delete_() { return RequestSpec("DELETE", base_); }
    Nullable<RequestSpec> options() { return RequestSpec("OPTIONS", base_); }

private:
    String base_;
};

} // namespace test
} // namespace coil
