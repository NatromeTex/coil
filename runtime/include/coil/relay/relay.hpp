// coil.relay: RelayClient, which works as OkHttp's client does, over
// <coil/net/http_client.hpp>. Every status is an answer; only a request that
// gets none throws. Included by programs that name it.
#pragma once

#include <coil/io/io.hpp>
#include <coil/net/http_client.hpp>
#include <coil/util/collections.hpp>
#include <coil/util/time.hpp>

#include <memory>
#include <utility>
#include <vector>

namespace coil {
namespace relay {

class Request;
class Response;
class Interceptor;

namespace detail {

using Headers = std::vector<std::pair<String, String>>;

[[noreturn]] inline void illegal(const String &message) { throw Panic("IllegalArgumentException: " + message); }

inline bool same_name(const String &a, const String &b) { return net::x509::lower(a) == net::x509::lower(b); }

// Refuses what would end the header early, and the headers that the client
// writes itself. The messages never have a value: it may be a secret.
inline std::pair<String, String> header(const Nullable<String> &name, const Nullable<String> &value) {
    const String &n = rt::need(name, "header name is null");
    const String &v = rt::need(value, "header value is null");
    bool token = !n.empty();
    for (unsigned char c : n) token = token && c > ' ' && c < 127 && !std::strchr("\"(),/:;<=>?@[\\]{}", c);
    if (!token) illegal("invalid header name");
    for (const char *own : {"host", "connection", "content-length", "transfer-encoding", "expect", "upgrade"}) {
        if (same_name(n, own)) illegal("restricted header name: \"" + n + "\"");
    }
    if (v.find_first_of(String("\r\n\0", 3)) != String::npos) illegal("invalid header value for header \"" + n + "\"");
    return {n, v};
}

inline void remove(Headers &headers, const String &name) {
    for (std::size_t i = headers.size(); i-- > 0;) {
        if (same_name(headers[i].first, name)) headers.erase(headers.begin() + static_cast<std::ptrdiff_t>(i));
    }
}

inline Nullable<String> last(const Headers &headers, const Nullable<String> &name) {
    const String &n = rt::need(name, "header name is null");
    Nullable<String> out;
    for (const auto &h : headers) {
        if (same_name(h.first, n)) out = h.second;
    }
    return out;
}

inline util::List<String> all(const Headers &headers, const Nullable<String> &name) {
    const String &n = rt::need(name, "header name is null");
    util::List<String> out;
    for (const auto &h : headers) {
        if (same_name(h.first, n)) out.add(Nullable<String>(h.second));
    }
    return out;
}

// Copies are the same object.
template <class Self, class Data>
class Handle : public Object {
public:
    static constexpr bool coil_handle = true;
    Handle() : d_(std::make_shared<Data>()) {}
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

struct BodyData {
    String type, content;
};
struct FormData {
    String encoded;
};

inline String form_encode(const String &text) {
    static const char hex[] = "0123456789ABCDEF";
    String out;
    for (unsigned char c : text) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || (c && std::strchr("-._*", c))) {
            out += static_cast<char>(c);
        } else if (c == ' ') {
            out += '+';
        } else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
    }
    return out;
}

} // namespace detail

class RequestBody : public detail::Handle<RequestBody, detail::BodyData> {
public:
    static constexpr const char *coil_qualified = "coil.relay.RequestBody";
    using Handle::Handle;
    static Nullable<RequestBody> create(const Nullable<String> &content, const Nullable<String> &type) {
        RequestBody b;
        b.d_->content = rt::need(content, "RequestBody.create() content is null");
        if (!type.is_null()) b.d_->type = detail::header(String("Content-Type"), type).second;
        return b;
    }
    Nullable<String> contentType() {
        Nullable<String> out;
        if (!d_->type.empty()) out = d_->type;
        return out;
    }
    Nullable<Int> contentLength() { return static_cast<Int>(d_->content.size()); }
    const detail::BodyData &data() const { return *d_; }
};

class FormBody {
public:
    class Builder;
};

class FormBody::Builder : public detail::Handle<FormBody::Builder, detail::FormData> {
public:
    static constexpr const char *coil_qualified = "coil.relay.FormBody.Builder";
    using Handle::Handle;
    Nullable<Builder> add(const Nullable<String> &name, const Nullable<String> &value) {
        String &out = d_->encoded;
        if (!out.empty()) out += '&';
        out += detail::form_encode(rt::need(name, "add() name is null")) + "=" +
               detail::form_encode(rt::need(value, "add() value is null"));
        return *this;
    }
    Nullable<RequestBody> build() {
        return RequestBody::create(d_->encoded, String("application/x-www-form-urlencoded"));
    }
};

namespace detail {
struct RequestData {
    String url, method = "GET";
    Headers headers;
    Nullable<RequestBody> body;
};
} // namespace detail

class Request : public detail::Handle<Request, detail::RequestData> {
public:
    static constexpr const char *coil_qualified = "coil.relay.Request";
    class Builder;
    using Handle::Handle;
    Nullable<String> url() { return d_->url; }
    Nullable<String> method() { return d_->method; }
    Nullable<String> header(const Nullable<String> &name) { return detail::last(d_->headers, name); }
    Nullable<util::List<String>> headers(const Nullable<String> &name) { return detail::all(d_->headers, name); }
    Nullable<RequestBody> body() { return d_->body; }
    Nullable<Builder> newBuilder();
    const detail::RequestData &data() const { return *d_; }
};

class Request::Builder : public detail::Handle<Request::Builder, detail::RequestData> {
public:
    static constexpr const char *coil_qualified = "coil.relay.Request.Builder";
    using Handle::Handle;
    Nullable<Builder> url(const Nullable<String> &url) {
        const String &u = rt::need(url, "url() is null");
        try {
            net::Url::parse(u);
        } catch (const net::IoError &) {
            detail::illegal("not an http, https or ipc URL: \"" + u.substr(0, u.find_first_of("?#")) + "\"");
        }
        d_->url = u;
        return *this;
    }
    Nullable<Builder> header(const Nullable<String> &name, const Nullable<String> &value) {
        auto h = detail::header(name, value);
        detail::remove(d_->headers, h.first);
        d_->headers.push_back(std::move(h));
        return *this;
    }
    Nullable<Builder> addHeader(const Nullable<String> &name, const Nullable<String> &value) {
        d_->headers.push_back(detail::header(name, value));
        return *this;
    }
    Nullable<Builder> removeHeader(const Nullable<String> &name) {
        detail::remove(d_->headers, rt::need(name, "removeHeader() name is null"));
        return *this;
    }
    Nullable<Builder> get() { return set("GET", Nullable<RequestBody>()); }
    Nullable<Builder> head() { return set("HEAD", Nullable<RequestBody>()); }
    Nullable<Builder> delete_() { return set("DELETE", Nullable<RequestBody>()); }
    Nullable<Builder> post(const Nullable<RequestBody> &body) { return with_body("POST", body); }
    Nullable<Builder> put(const Nullable<RequestBody> &body) { return with_body("PUT", body); }
    Nullable<Builder> patch(const Nullable<RequestBody> &body) { return with_body("PATCH", body); }
    Nullable<Builder> method(const Nullable<String> &method, const Nullable<RequestBody> &body) {
        const String &m = rt::need(method, "method() is null");
        bool ok = !m.empty();
        for (char c : m) ok = ok && c >= 'A' && c <= 'Z';
        if (!ok) detail::illegal("invalid method");
        return set(m, body);
    }
    // Each build() is a request of its own.
    Nullable<Request> build() {
        if (d_->url.empty()) throw Panic("IllegalStateException: url == null");
        return Request(std::make_shared<detail::RequestData>(*d_));
    }

private:
    Nullable<Builder> with_body(const char *method, const Nullable<RequestBody> &body) {
        rt::need(body, "a POST, PUT or PATCH needs a body");
        return set(method, body);
    }
    Nullable<Builder> set(const String &method, const Nullable<RequestBody> &body) {
        d_->method = method;
        d_->body = body;
        return *this;
    }
};

inline Nullable<Request::Builder> Request::newBuilder() {
    return Request::Builder(std::make_shared<detail::RequestData>(*d_));
}

namespace detail {
// What an answer and its body share.
struct ResponseData : io::HandleState {
    net::HttpReply reply;
    Nullable<Request> request;
};

// Response and ResponseBody, both Closeable.
template <class Self>
class Closeable : public io::Handle {
public:
    static constexpr bool coil_handle = true;
    Closeable() = default;
    explicit Closeable(std::shared_ptr<ResponseData> d) : io::Handle(std::move(d)) {}
    void close() override {
        std::lock_guard<std::recursive_mutex> lk(state_->m);
        state_->closed = true;
    }
    const char *coil_class_name() const override { return Self::coil_qualified; }
    bool coil_eq(const Self &o) const { return state_ == o.state_; }
    Nullable<Boolean> equals(const Nullable<Self> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

protected:
    ResponseData &data() const { return static_cast<ResponseData &>(*state_); }
    std::shared_ptr<ResponseData> shared() const { return std::static_pointer_cast<ResponseData>(state_); }
};
} // namespace detail

// The body is read when the answer comes, so it can be asked for again.
class ResponseBody : public detail::Closeable<ResponseBody> {
public:
    static constexpr const char *coil_qualified = "coil.relay.ResponseBody";
    using Closeable::Closeable;
    ResponseBody *coil_clone() const override { return new ResponseBody(*this); }
    Nullable<String> string() {
        if (data().closed) throw Panic("IllegalStateException: closed");
        return data().reply.body;
    }
    Nullable<String> contentType() {
        const String *type = data().reply.header("content-type");
        Nullable<String> out;
        if (type) out = *type;
        return out;
    }
    Nullable<Int> contentLength() { return static_cast<Int>(data().reply.body.size()); }
};

class Response : public detail::Closeable<Response> {
public:
    static constexpr const char *coil_qualified = "coil.relay.Response";
    using Closeable::Closeable;
    Response *coil_clone() const override { return new Response(*this); }
    Nullable<Int> code() { return Int(data().reply.status); }
    Nullable<String> message() { return data().reply.reason; }
    Nullable<Boolean> isSuccessful() { return data().reply.status >= 200 && data().reply.status < 300; }
    Nullable<String> header(const Nullable<String> &name) { return detail::last(data().reply.headers, name); }
    Nullable<util::List<String>> headers(const Nullable<String> &name) { return detail::all(data().reply.headers, name); }
    Nullable<ResponseBody> body() { return ResponseBody(shared()); }
    Nullable<Request> request() { return data().request; }
};

// An interceptor, as OkHttp's: sees each request on its way out and its answer on the
// way back. A project class can implement it; a lambda can be one.
class Interceptor : public virtual Poly {
public:
    class Chain;
    virtual Nullable<Response> intercept(Nullable<Chain> chain) = 0;
    Interceptor *coil_clone() const override = 0;
};

} // namespace relay

template <>
struct is_poly<relay::Interceptor> : std::true_type {};

namespace relay {

namespace detail {
struct ClientData {
    net::HttpOptions options;
    std::vector<Nullable<Interceptor>> interceptors;
    ClientData() { options.connect_ms = options.read_ms = 10000; } // as OkHttp's
};
struct ChainData {
    std::shared_ptr<ClientData> client;
    Nullable<Request> request;
    std::size_t next = 0;
};
Response proceed(const std::shared_ptr<ClientData> &client, const Request &request, std::size_t next);
} // namespace detail

class Interceptor::Chain : public detail::Handle<Interceptor::Chain, detail::ChainData> {
public:
    static constexpr const char *coil_qualified = "coil.relay.Interceptor.Chain";
    using Handle::Handle;
    Nullable<Request> request() { return d_->request; }
    Nullable<Response> proceed(const Nullable<Request> &request) {
        return detail::proceed(d_->client, rt::need(request, "proceed() request is null"), d_->next);
    }
};

namespace detail {

inline Response proceed(const std::shared_ptr<ClientData> &client, const Request &request, std::size_t next) {
    if (next < client->interceptors.size()) {
        auto chain = std::make_shared<ChainData>();
        chain->client = client;
        chain->request = request;
        chain->next = next + 1;
        Nullable<Interceptor> interceptor = client->interceptors[next];
        Nullable<Response> answer = interceptor.get("interceptor").intercept(Interceptor::Chain(chain));
        return rt::need(answer, "intercept() returned null");
    }
    const RequestData &r = request.data();
    Headers headers = r.headers;
    String body;
    if (!r.body.is_null()) {
        const BodyData &b = r.body.unchecked().data();
        body = b.content;
        bool typed = false;
        for (const auto &h : headers) typed = typed || same_name(h.first, "Content-Type");
        if (!typed && !b.type.empty()) headers.emplace_back("Content-Type", b.type);
    }
    auto response = std::make_shared<ResponseData>();
    try {
        response->reply = net::send_request(r.method, r.url, std::move(headers), body, client->options);
    } catch (const std::exception &e) { // IoError, or a failure in TLS's cryptography
        throw Panic("IOException: " + r.method + " " + r.url.substr(0, r.url.find_first_of("?#")) + ": " + e.what());
    }
    response->request = request;
    return Response(response);
}

struct CallData {
    std::shared_ptr<ClientData> client;
    Nullable<Request> request;
    std::atomic<bool> used{false};
};

} // namespace detail

class Call : public detail::Handle<Call, detail::CallData> {
public:
    static constexpr const char *coil_qualified = "coil.relay.Call";
    using Handle::Handle;
    Nullable<Request> request() { return d_->request; }
    Nullable<Response> execute() {
        if (d_->used.exchange(true)) throw Panic("IllegalStateException: Already Executed");
        return detail::proceed(d_->client, rt::need(d_->request, "request is null"), 0);
    }
};

// A client never changes, so calls of one run at once. Connections are kept
// and reused, and shared by the program's clients.
class RelayClient : public detail::Handle<RelayClient, detail::ClientData> {
public:
    static constexpr const char *coil_qualified = "coil.relay.RelayClient";
    class Builder;
    using Handle::Handle;
    Nullable<Call> newCall(const Nullable<Request> &request) {
        auto call = std::make_shared<detail::CallData>();
        call->client = d_;
        call->request = rt::need(request, "newCall() request is null");
        return Call(call);
    }
    Nullable<Builder> newBuilder();
};

class RelayClient::Builder : public detail::Handle<RelayClient::Builder, detail::ClientData> {
public:
    static constexpr const char *coil_qualified = "coil.relay.RelayClient.Builder";
    using Handle::Handle;
    Nullable<Builder> connectTimeout(const Nullable<util::Duration> &d) {
        d_->options.connect_ms = millis(d);
        return *this;
    }
    Nullable<Builder> readTimeout(const Nullable<util::Duration> &d) {
        d_->options.read_ms = millis(d);
        return *this;
    }
    Nullable<Builder> followRedirects(const Nullable<Boolean> &follow) {
        d_->options.redirects = rt::need(follow, "followRedirects() is null");
        return *this;
    }
    Nullable<Builder> maxResponseSize(const Nullable<Int> &octets) {
        const Int n = rt::need(octets, "maxResponseSize() is null");
        if (n < Int(0)) detail::illegal("maxResponseSize must not be negative");
        d_->options.max_size = static_cast<std::size_t>(n);
        return *this;
    }
    Nullable<Builder> addInterceptor(const Nullable<Interceptor> &interceptor) {
        rt::need(interceptor, "addInterceptor() is null");
        d_->interceptors.push_back(interceptor);
        return *this;
    }
    Nullable<RelayClient> build() { return RelayClient(std::make_shared<detail::ClientData>(*d_)); }

private:
    static int millis(const Nullable<util::Duration> &d) {
        util::Duration value = rt::need(d, "timeout is null");
        const long long ms = static_cast<long long>(value.toMillis().unchecked());
        if (ms < 0 || ms > 2147483647) detail::illegal("timeout out of range");
        return static_cast<int>(ms);
    }
};

inline Nullable<RelayClient::Builder> RelayClient::newBuilder() {
    return RelayClient::Builder(std::make_shared<detail::ClientData>(*d_));
}


template <class L>
class Interceptor_coil_fn final : public rt::LambdaBase<Interceptor> {
public:
    Interceptor_coil_fn(const char *owner, L f) : rt::LambdaBase<Interceptor>(owner), f_(std::move(f)) {}
    Nullable<Response> intercept(Nullable<Chain> a) override { return f_(a); }
    Interceptor_coil_fn *coil_clone() const override { return new Interceptor_coil_fn(*this); }

private:
    L f_;
};
template <class L>
Interceptor_coil_fn<L> Interceptor_coil_lambda(const char *owner, L f) {
    return Interceptor_coil_fn<L>(owner, std::move(f));
}

} // namespace relay
} // namespace coil
