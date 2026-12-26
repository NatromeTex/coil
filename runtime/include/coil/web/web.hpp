// coil.http and coil.web: Request, ResponseEntity, HttpStatus, MediaType, the
// JSON writer, the dispatcher (Spring's DispatcherServlet) and the HTTP/1.1
// server (Spring Boot's embedded Tomcat). Included by <coil/runtime.hpp>.
//
// coil.boot starts one Server per application context that has controllers.
// A thread of its own reads the requests, and Workers handle them, so handlers
// run concurrently.
#pragma once

#include <coil/runtime.hpp>
#include <coil/boot/convert.hpp>

#include <algorithm>
#include <cerrno>
#include <charconv>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>

#include <coil/net/socket.hpp>
#include <coil/web/workers.hpp>

namespace coil {
namespace http {

// Spring's HttpStatus values, as Int constants (Coil has no enums yet).
class HttpStatus {
public:
    static inline const Nullable<Int> CONTINUE = Int(100);
    static inline const Nullable<Int> OK = Int(200);
    static inline const Nullable<Int> CREATED = Int(201);
    static inline const Nullable<Int> ACCEPTED = Int(202);
    static inline const Nullable<Int> NO_CONTENT = Int(204);
    static inline const Nullable<Int> MOVED_PERMANENTLY = Int(301);
    static inline const Nullable<Int> FOUND = Int(302);
    static inline const Nullable<Int> SEE_OTHER = Int(303);
    static inline const Nullable<Int> NOT_MODIFIED = Int(304);
    static inline const Nullable<Int> TEMPORARY_REDIRECT = Int(307);
    static inline const Nullable<Int> PERMANENT_REDIRECT = Int(308);
    static inline const Nullable<Int> BAD_REQUEST = Int(400);
    static inline const Nullable<Int> UNAUTHORIZED = Int(401);
    static inline const Nullable<Int> FORBIDDEN = Int(403);
    static inline const Nullable<Int> NOT_FOUND = Int(404);
    static inline const Nullable<Int> METHOD_NOT_ALLOWED = Int(405);
    static inline const Nullable<Int> NOT_ACCEPTABLE = Int(406);
    static inline const Nullable<Int> CONFLICT = Int(409);
    static inline const Nullable<Int> GONE = Int(410);
    static inline const Nullable<Int> PAYLOAD_TOO_LARGE = Int(413);
    static inline const Nullable<Int> UNSUPPORTED_MEDIA_TYPE = Int(415);
    static inline const Nullable<Int> IM_A_TEAPOT = Int(418);
    static inline const Nullable<Int> UNPROCESSABLE_ENTITY = Int(422);
    static inline const Nullable<Int> TOO_MANY_REQUESTS = Int(429);
    static inline const Nullable<Int> INTERNAL_SERVER_ERROR = Int(500);
    static inline const Nullable<Int> NOT_IMPLEMENTED = Int(501);
    static inline const Nullable<Int> BAD_GATEWAY = Int(502);
    static inline const Nullable<Int> SERVICE_UNAVAILABLE = Int(503);
    static inline const Nullable<Int> GATEWAY_TIMEOUT = Int(504);
};

inline const char *reason_phrase(Int code) {
    switch (code) {
    case 100: return "Continue";
    case 200: return "OK";
    case 201: return "Created";
    case 202: return "Accepted";
    case 204: return "No Content";
    case 301: return "Moved Permanently";
    case 302: return "Found";
    case 303: return "See Other";
    case 304: return "Not Modified";
    case 307: return "Temporary Redirect";
    case 308: return "Permanent Redirect";
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 406: return "Not Acceptable";
    case 409: return "Conflict";
    case 410: return "Gone";
    case 411: return "Length Required";
    case 413: return "Payload Too Large";
    case 415: return "Unsupported Media Type";
    case 418: return "I'm a teapot";
    case 422: return "Unprocessable Entity";
    case 429: return "Too Many Requests";
    case 431: return "Request Header Fields Too Large";
    case 500: return "Internal Server Error";
    case 501: return "Not Implemented";
    case 502: return "Bad Gateway";
    case 503: return "Service Unavailable";
    case 504: return "Gateway Timeout";
    case 505: return "HTTP Version Not Supported";
    default: return "";
    }
}

namespace detail {

inline bool iequals(const String &a, const String &b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); i++) {
        char x = a[i], y = b[i];
        if (x >= 'A' && x <= 'Z') x = static_cast<char>(x - 'A' + 'a');
        if (y >= 'A' && y <= 'Z') y = static_cast<char>(y - 'A' + 'a');
        if (x != y) return false;
    }
    return true;
}

// %XX decoding; `plus` also turns '+' into ' ' (form encoding).
inline String url_decode(const String &s, bool plus) {
    String out;
    out.reserve(s.size());
    auto hex = [](char c) {
        return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
    };
    for (std::size_t i = 0; i < s.size(); i++) {
        if (s[i] == '%' && i + 2 < s.size() && hex(s[i + 1]) >= 0 && hex(s[i + 2]) >= 0) {
            out += static_cast<char>(hex(s[i + 1]) * 16 + hex(s[i + 2]));
            i += 2;
        } else if (plus && s[i] == '+') {
            out += ' ';
        } else {
            out += s[i];
        }
    }
    return out;
}

// One parsed request.
struct RequestData {
    String method, path, query, version, remote;
    bool has_query = false;
    std::vector<std::pair<String, String>> headers; // as received
    String body;
    std::vector<std::pair<String, String>> params; // query, then a form body
    std::uint64_t number = 0;
    std::vector<std::pair<String, Any>> attributes; // Request.setAttribute

    const Any *attribute(const String &name) const {
        for (const auto &a : attributes) {
            if (a.first == name) return &a.second;
        }
        return nullptr;
    }

    const String *header(const String &name) const {
        for (const auto &h : headers) {
            if (iequals(h.first, name)) return &h.second;
        }
        return nullptr;
    }

    std::vector<String> param_values(const String &name) const {
        std::vector<String> out;
        for (const auto &p : params) {
            if (p.first == name) out.push_back(p.second);
        }
        return out;
    }

    void add_params(const String &text) {
        std::size_t i = 0;
        while (i <= text.size()) {
            std::size_t amp = text.find('&', i);
            String part = text.substr(i, amp == String::npos ? String::npos : amp - i);
            if (!part.empty()) {
                std::size_t eq = part.find('=');
                String k = url_decode(part.substr(0, eq), true);
                String v = eq == String::npos ? String() : url_decode(part.substr(eq + 1), true);
                params.emplace_back(k, v);
            }
            if (amp == String::npos) break;
            i = amp + 1;
        }
    }
};

inline Nullable<util::List<String>> strings(const std::vector<String> &v) {
    util::List<String> l;
    for (const String &s : v) l.add(Nullable<String>(s));
    return l;
}

namespace net = ::coil::net;

} // namespace detail

// coil.http.Request (the Servlet API's HttpServletRequest): a handle on the
// request being handled.
class Request : public Object {
public:
    static constexpr bool coil_handle = true;
    Request() = default;
    explicit Request(std::shared_ptr<detail::RequestData> d) : d_(std::move(d)) {}

    Nullable<String> getMethod() { return d_->method; }
    Nullable<String> getRequestURI() { return d_->path; }
    Nullable<String> getQueryString() { return d_->has_query ? Nullable<String>(d_->query) : Nullable<String>(); }
    Nullable<String> getParameter(const Nullable<String> &name) {
        auto v = d_->param_values(rt::need(name, "getParameter() name is null"));
        return v.empty() ? Nullable<String>() : Nullable<String>(v[0]);
    }
    Nullable<util::List<String>> getParameterValues(const Nullable<String> &name) {
        auto v = d_->param_values(rt::need(name, "getParameterValues() name is null"));
        return v.empty() ? Nullable<util::List<String>>() : detail::strings(v);
    }
    Nullable<util::List<String>> getParameterNames() {
        std::vector<String> names;
        for (const auto &p : d_->params) {
            if (std::find(names.begin(), names.end(), p.first) == names.end()) names.push_back(p.first);
        }
        return detail::strings(names);
    }
    Nullable<String> getHeader(const Nullable<String> &name) {
        const String *v = d_->header(rt::need(name, "getHeader() name is null"));
        return v ? Nullable<String>(*v) : Nullable<String>();
    }
    Nullable<util::List<String>> getHeaderNames() {
        std::vector<String> names;
        for (const auto &h : d_->headers) {
            String n = boot::detail::lower(h.first);
            if (std::find(names.begin(), names.end(), n) == names.end()) names.push_back(n);
        }
        return detail::strings(names);
    }
    Nullable<String> getContentType() { return getHeader(String("Content-Type")); }
    Nullable<Int> getContentLength() {
        const String *v = d_->header("Content-Length");
        return v ? static_cast<Int>(d_->body.size()) : Int(-1);
    }
    Nullable<String> getRemoteAddr() { return d_->remote; }
    Nullable<String> getBody() { return d_->body; }
    Nullable<String> getServletPath() { return d_->path; }
    Nullable<Any> getAttribute(const Nullable<String> &name) {
        const Any *a = d_->attribute(rt::need(name, "getAttribute() name is null"));
        return a ? Nullable<Any>(*a) : Nullable<Any>();
    }
    void setAttribute(const Nullable<String> &name, const Nullable<Any> &value) {
        const String &n = rt::need(name, "setAttribute() name is null");
        if (value.is_null()) return removeAttribute(n);
        for (auto &a : d_->attributes) {
            if (a.first == n) {
                a.second = value.unchecked();
                return;
            }
        }
        d_->attributes.emplace_back(n, value.unchecked());
    }
    void removeAttribute(const Nullable<String> &name) {
        const String &n = rt::need(name, "removeAttribute() name is null");
        auto &v = d_->attributes;
        v.erase(std::remove_if(v.begin(), v.end(), [&](const auto &a) { return a.first == n; }), v.end());
    }
    const std::shared_ptr<detail::RequestData> &coil_data() const { return d_; }

    String coil_str() const { return "Request[" + d_->method + " " + d_->path + "]"; }
    bool coil_eq(const Request &o) const { return d_ == o.d_; }
    Int coil_hash() const { return static_cast<Int>(d_->number); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<Request> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

private:
    std::shared_ptr<detail::RequestData> d_;
};

// coil.http.ResponseEntity<T>: a status, headers and an optional body.
template <class T>
class ResponseEntity : public Object {
public:
    ResponseEntity() = default;
    explicit ResponseEntity(const Nullable<Int> &status) : status_(check(status)) {}
    ResponseEntity(const Nullable<T> &body, const Nullable<Int> &status) : status_(check(status)), body_(body) {}

    static Nullable<ResponseEntity> ok(const Nullable<T> &body) { return ResponseEntity(body, Int(200)); }
    static Nullable<ResponseEntity> ok() { return ResponseEntity(Int(200)); }
    static Nullable<ResponseEntity> status(const Nullable<Int> &code) { return ResponseEntity(code); }
    static Nullable<ResponseEntity> noContent() { return ResponseEntity(Int(204)); }
    static Nullable<ResponseEntity> notFound() { return ResponseEntity(Int(404)); }
    static Nullable<ResponseEntity> badRequest() { return ResponseEntity(Int(400)); }
    static Nullable<ResponseEntity> internalServerError() { return ResponseEntity(Int(500)); }

    Nullable<Int> getStatusCode() { return status_; }
    Nullable<T> getBody() { return body_; }
    Nullable<Boolean> hasBody() { return !body_.is_null(); }
    Nullable<util::Map<String, String>> getHeaders() {
        util::Map<String, String> m;
        for (const auto &h : headers_) m.put(h.first, h.second);
        return m;
    }
    // A copy with one more header (Spring's builder, as a value).
    Nullable<ResponseEntity> header(const Nullable<String> &name, const Nullable<String> &value) {
        ResponseEntity r = *this;
        r.headers_.emplace_back(rt::need(name, "header() name is null"), rt::need(value, "header() value is null"));
        return r;
    }
    Nullable<ResponseEntity> body(const Nullable<T> &b) {
        ResponseEntity r = *this;
        r.body_ = b;
        return r;
    }

    // Spring: <200 OK OK,hello,[X-Id:"1"]>
    String coil_str() const {
        String s = "<" + rt::str(status_) + " " + reason_phrase(status_) + " " + reason_phrase(status_);
        if (!body_.is_null()) s += "," + rt::str(body_);
        s += ",[";
        for (std::size_t i = 0; i < headers_.size(); i++) {
            if (i) s += ", ";
            s += headers_[i].first + ":\"" + headers_[i].second + "\"";
        }
        return s + "]>";
    }
    bool coil_eq(const ResponseEntity &o) const {
        return status_ == o.status_ && headers_ == o.headers_ && rt::str(body_) == rt::str(o.body_);
    }
    Int coil_hash() const { return rt::jhash(coil_str()); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<ResponseEntity> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

    Int coil_status() const { return status_; }
    const Nullable<T> &coil_body() const { return body_; }
    const std::vector<std::pair<String, String>> &coil_headers() const { return headers_; }

private:
    static Int check(const Nullable<Int> &status) {
        Int s = rt::need(status, "status code is null");
        if (s < 100 || s > 999) throw Panic("IllegalArgumentException: Status code '" + rt::str(s) + "' should be a three-digit positive integer");
        return s;
    }
    Int status_ = 200;
    Nullable<T> body_;
    std::vector<std::pair<String, String>> headers_;
};

} // namespace http

namespace web {

// Spring's MediaType *_VALUE constants.
class MediaType {
public:
    static inline const Nullable<String> ALL_VALUE = String("*/*");
    static inline const Nullable<String> APPLICATION_JSON_VALUE = String("application/json");
    static inline const Nullable<String> APPLICATION_XML_VALUE = String("application/xml");
    static inline const Nullable<String> APPLICATION_FORM_URLENCODED_VALUE = String("application/x-www-form-urlencoded");
    static inline const Nullable<String> APPLICATION_OCTET_STREAM_VALUE = String("application/octet-stream");
    static inline const Nullable<String> TEXT_PLAIN_VALUE = String("text/plain");
    static inline const Nullable<String> TEXT_HTML_VALUE = String("text/html");
    static inline const Nullable<String> TEXT_XML_VALUE = String("text/xml");
};

// ---- JSON (Jackson's defaults) ------------------------------------------------

class JsonWriter {
public:
    String out;

    void begin_object() { open('{'); }
    void end_object() { close('}'); }
    void begin_array() { open('['); }
    void end_array() { close(']'); }

    void key(const String &k) {
        if (!first_.empty()) {
            if (!first_.back()) out += ',';
            first_.back() = false;
        }
        quoted(k);
        out += ':';
        after_key_ = true;
    }
    void raw(const String &text) {
        prefix();
        out += text;
    }
    void string(const String &s) {
        prefix();
        quoted(s);
    }
    // A property of a generated coil_json().
    template <class V>
    void property(const char *name, const V &v) {
        key(name);
        write(*this, v);
    }

private:
    void prefix() {
        if (after_key_) {
            after_key_ = false;
        } else if (!first_.empty()) {
            if (!first_.back()) out += ',';
            first_.back() = false;
        }
    }
    void open(char c) {
        prefix();
        out += c;
        first_.push_back(true);
    }
    void close(char c) {
        out += c;
        first_.pop_back();
    }
    void quoted(const String &s) {
        out += '"';
        for (unsigned char c : s) {
            switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof buf, "\\u%04x", c);
                    out += buf;
                } else {
                    out += static_cast<char>(c);
                }
            }
        }
        out += '"';
    }
    std::vector<bool> first_;
    bool after_key_ = false;
};

inline void write(JsonWriter &w, const String &s) { w.string(s); }
inline void write(JsonWriter &w, Boolean b) { w.raw(b ? "true" : "false"); }
inline void write(JsonWriter &w, Int v) { w.raw(rt::str(v)); }
// JSON has no NaN and infinities: they are strings, as in Jackson.
inline void write(JsonWriter &w, Double v) {
    if (v - v == 0) w.raw(rt::str(v));
    else w.string(rt::str(v));
}
inline void write(JsonWriter &w, Float v) {
    if (v - v == 0) w.raw(rt::str(v));
    else w.string(rt::str(v));
}
inline void write(JsonWriter &w, Char c) { w.string(rt::str(c)); }

template <class T, class = void>
struct has_json : std::false_type {};
template <class T>
struct has_json<T, std::void_t<decltype(std::declval<T &>().coil_json(std::declval<JsonWriter &>()))>> : std::true_type {};

template <class T>
void write(JsonWriter &w, const Nullable<T> &v);
template <class T>
void write(JsonWriter &w, const util::List<T> &l);
template <class T>
void write(JsonWriter &w, const util::Set<T> &l);
template <class K, class V>
void write(JsonWriter &w, const util::Map<K, V> &m);
template <class T>
void write(JsonWriter &w, const lang::Array<T> &a);

// What the Object holds.
inline void write(JsonWriter &w, const Any &v) {
    ObjView held = v.view();
    held.ops->json(held.p, w);
}

// Classes of a hierarchy: the properties of the object's own class. Other
// user classes: their properties; library values: their toString().
template <class T>
void write(JsonWriter &w, const T &v) {
    if constexpr (std::is_base_of_v<Poly, T>) {
        Poly &object = const_cast<Poly &>(static_cast<const Poly &>(v));
        if (!object.coil_json_any(w)) w.string(object.coil_str());
    } else if constexpr (has_json<T>::value) {
        const_cast<T &>(v).coil_json(w);
    } else {
        w.string(rt::str(v));
    }
}

template <class T>
void write(JsonWriter &w, const Nullable<T> &v) {
    if (v.is_null()) {
        w.raw("null");
    } else {
        write(w, v.unchecked());
    }
}

template <class T>
void write(JsonWriter &w, const util::List<T> &l) {
    w.begin_array();
    for (const auto &e : l.coil_items()) write(w, e);
    w.end_array();
}

template <class T>
void write(JsonWriter &w, const lang::Array<T> &a) {
    w.begin_array();
    for (const auto &e : a.coil_items()) write(w, e);
    w.end_array();
}

template <class T>
void write(JsonWriter &w, const util::Set<T> &l) {
    w.begin_array();
    for (const auto &e : l.coil_items()) write(w, e);
    w.end_array();
}

template <class K, class V>
void write(JsonWriter &w, const util::Map<K, V> &m) {
    w.begin_object();
    for (const auto &e : m.coil_entries()) {
        w.key(rt::str(e.coil_key()));
        write(w, e.coil_value());
    }
    w.end_object();
}

} // namespace web

namespace rt {
template <class U>
void write_json(const void *p, web::JsonWriter &w) {
    web::write(w, *static_cast<const U *>(p));
}
} // namespace rt

namespace web {

// ---- JSON request bodies (Jackson's defaults, as Spring Boot configures them) ----
// A parsed document, then read into the parameter's type. Unknown properties
// are ignored (Spring Boot turns FAIL_ON_UNKNOWN_PROPERTIES off). Scalars are
// coerced as Jackson does: "5" -> 5, 2.0 -> 2, numbers and booleans -> String.

struct JsonError : Panic {
    explicit JsonError(const String &msg) : Panic(msg) {}
    std::vector<String> chain; // outermost first: t.Person["address"]

    String message() const {
        String m = what();
        if (chain.empty()) return m;
        m += " (through reference chain: ";
        for (std::size_t i = 0; i < chain.size(); i++) m += (i ? "->" : "") + chain[i];
        return m + ")";
    }
};

class JsonValue {
public:
    enum Kind { NUL, BOOL, NUMBER, STRING, ARRAY, OBJECT };
    Kind kind = NUL;
    bool boolean = false;
    String text; // NUMBER: the literal; STRING: the decoded string
    std::vector<JsonValue> items;
    std::vector<std::pair<String, JsonValue>> members;

    const char *kind_name() const {
        switch (kind) {
        case NUL: return "null";
        case BOOL: return "Boolean";
        case NUMBER: return "Number";
        case STRING: return "String";
        case ARRAY: return "Array";
        default: return "Object";
        }
    }
};

class JsonParser {
public:
    explicit JsonParser(const String &s) : s_(s) {}

    JsonValue parse() {
        JsonValue v = value(0);
        ws();
        if (i_ != s_.size()) fail("Unexpected character ('" + String(1, s_[i_]) + "'): expected end-of-input");
        return v;
    }

private:
    [[noreturn]] void fail(const String &msg) {
        Int line = 1, col = 1;
        for (std::size_t k = 0; k < i_ && k < s_.size(); k++) {
            if (s_[k] == '\n') {
                line++;
                col = 1;
            } else {
                col++;
            }
        }
        throw JsonError(msg + " at [line: " + rt::str(line) + ", column: " + rt::str(col) + "]");
    }
    void ws() {
        while (i_ < s_.size() && (s_[i_] == ' ' || s_[i_] == '\t' || s_[i_] == '\n' || s_[i_] == '\r')) i_++;
    }
    JsonValue value(int depth) {
        if (depth > 512) fail("Document nesting depth exceeds the maximum allowed (512)");
        ws();
        if (i_ >= s_.size()) fail("Unexpected end-of-input: expected a value");
        JsonValue v;
        char c = s_[i_];
        if (c == '{') {
            v.kind = JsonValue::OBJECT;
            i_++;
            ws();
            if (i_ < s_.size() && s_[i_] == '}') {
                i_++;
                return v;
            }
            for (;;) {
                ws();
                if (i_ >= s_.size() || s_[i_] != '"') fail("Unexpected character: was expecting double-quote to start field name");
                String k = string();
                ws();
                if (i_ >= s_.size() || s_[i_] != ':') fail("Unexpected character: was expecting a colon to separate field name and value");
                i_++;
                JsonValue m = value(depth + 1);
                v.members.emplace_back(std::move(k), std::move(m));
                ws();
                if (i_ < s_.size() && s_[i_] == ',') {
                    i_++;
                    continue;
                }
                if (i_ < s_.size() && s_[i_] == '}') {
                    i_++;
                    return v;
                }
                fail("Unexpected character: was expecting comma to separate Object entries");
            }
        }
        if (c == '[') {
            v.kind = JsonValue::ARRAY;
            i_++;
            ws();
            if (i_ < s_.size() && s_[i_] == ']') {
                i_++;
                return v;
            }
            for (;;) {
                v.items.push_back(value(depth + 1));
                ws();
                if (i_ < s_.size() && s_[i_] == ',') {
                    i_++;
                    continue;
                }
                if (i_ < s_.size() && s_[i_] == ']') {
                    i_++;
                    return v;
                }
                fail("Unexpected character: was expecting comma to separate Array entries");
            }
        }
        if (c == '"') {
            v.kind = JsonValue::STRING;
            v.text = string();
            return v;
        }
        if (c == '-' || (c >= '0' && c <= '9')) {
            v.kind = JsonValue::NUMBER;
            std::size_t start = i_;
            if (s_[i_] == '-') i_++;
            if (i_ >= s_.size() || !digit()) fail("Unexpected character: expected digit for valid numeric value");
            if (s_[i_] == '0' && i_ + 1 < s_.size() && s_[i_ + 1] >= '0' && s_[i_ + 1] <= '9') {
                fail("Invalid numeric value: Leading zeroes not allowed");
            }
            while (i_ < s_.size() && digit()) i_++;
            if (i_ < s_.size() && s_[i_] == '.') {
                i_++;
                if (i_ >= s_.size() || !digit()) fail("Unexpected character: Decimal point not followed by a digit");
                while (i_ < s_.size() && digit()) i_++;
            }
            if (i_ < s_.size() && (s_[i_] == 'e' || s_[i_] == 'E')) {
                i_++;
                if (i_ < s_.size() && (s_[i_] == '+' || s_[i_] == '-')) i_++;
                if (i_ >= s_.size() || !digit()) fail("Unexpected character: Exponent indicator not followed by a digit");
                while (i_ < s_.size() && digit()) i_++;
            }
            v.text = s_.substr(start, i_ - start);
            return v;
        }
        if (word("true")) {
            v.kind = JsonValue::BOOL;
            v.boolean = true;
            return v;
        }
        if (word("false")) {
            v.kind = JsonValue::BOOL;
            return v;
        }
        if (word("null")) return v;
        fail("Unrecognized token: was expecting (JSON String, Number, Array, Object or token 'null', 'true' or 'false')");
    }
    bool digit() const { return s_[i_] >= '0' && s_[i_] <= '9'; }
    bool word(const char *w) {
        std::size_t n = std::strlen(w);
        if (s_.compare(i_, n, w) != 0) return false;
        i_ += n;
        return true;
    }
    unsigned hex4() {
        if (i_ + 4 > s_.size()) fail("Unexpected end-of-input in character escape sequence");
        unsigned u = 0;
        for (int k = 0; k < 4; k++) {
            char h = s_[i_++];
            u <<= 4;
            if (h >= '0' && h <= '9') u |= unsigned(h - '0');
            else if (h >= 'a' && h <= 'f') u |= unsigned(h - 'a' + 10);
            else if (h >= 'A' && h <= 'F') u |= unsigned(h - 'A' + 10);
            else fail("Unexpected character: expected a hex-digit for character escape sequence");
        }
        return u;
    }
    static void utf8(String &out, unsigned cp) {
        if (cp < 0x80) {
            out += char(cp);
        } else if (cp < 0x800) {
            out += char(0xC0 | (cp >> 6));
            out += char(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            out += char(0xE0 | (cp >> 12));
            out += char(0x80 | ((cp >> 6) & 0x3F));
            out += char(0x80 | (cp & 0x3F));
        } else {
            out += char(0xF0 | (cp >> 18));
            out += char(0x80 | ((cp >> 12) & 0x3F));
            out += char(0x80 | ((cp >> 6) & 0x3F));
            out += char(0x80 | (cp & 0x3F));
        }
    }
    String string() {
        i_++; // opening quote
        String out;
        for (;;) {
            if (i_ >= s_.size()) fail("Unexpected end-of-input: was expecting closing quote for a string value");
            unsigned char c = static_cast<unsigned char>(s_[i_++]);
            if (c == '"') return out;
            if (c < 0x20) fail("Illegal unquoted character: has to be escaped using backslash to be included in string value");
            if (c != '\\') {
                out += char(c);
                continue;
            }
            if (i_ >= s_.size()) fail("Unexpected end-of-input in character escape sequence");
            char e = s_[i_++];
            switch (e) {
            case '"': out += '"'; break;
            case '\\': out += '\\'; break;
            case '/': out += '/'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case 'u': {
                unsigned cp = hex4();
                if (cp >= 0xD800 && cp < 0xDC00 && i_ + 1 < s_.size() && s_[i_] == '\\' && s_[i_ + 1] == 'u') {
                    std::size_t save = i_;
                    i_ += 2;
                    unsigned lo = hex4();
                    if (lo >= 0xDC00 && lo < 0xE000) {
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    } else {
                        i_ = save;
                    }
                }
                utf8(out, cp);
                break;
            }
            default: fail(String("Unrecognized character escape '") + e + "'");
            }
        }
    }

    const String &s_;
    std::size_t i_ = 0;
};

namespace detail {
template <class T, class = void>
struct has_coil_qualified : std::false_type {};
template <class T>
struct has_coil_qualified<T, std::void_t<decltype(T::coil_qualified)>> : std::true_type {};

// Jackson's names for the types in its messages.
inline const char *json_type(const Int *) { return "Int"; }
inline const char *json_type(const Double *) { return "Double"; }
inline const char *json_type(const Float *) { return "Float"; }
inline const char *json_type(const Boolean *) { return "Boolean"; }
inline const char *json_type(const Char *) { return "Char"; }
inline const char *json_type(const String *) { return "String"; }
template <class T>
const char *json_type(const T *) {
    if constexpr (std::is_class_v<T>) {
        if constexpr (has_coil_qualified<T>::value) return T::coil_qualified;
    }
    return "Object";
}

[[noreturn]] inline void json_mismatch(const char *type, const JsonValue &v) {
    String token = v.kind == JsonValue::ARRAY    ? "Array value (token `JsonToken.START_ARRAY`)"
                   : v.kind == JsonValue::OBJECT ? "Object value (token `JsonToken.START_OBJECT`)"
                   : v.kind == JsonValue::STRING ? "String \"" + v.text + "\""
                                                 : String(v.kind_name()) + " value";
    throw JsonError(String("Cannot deserialize value of type `") + type + "` from " + token);
}

// Builtins: a scalar converted as @Value converts text ("5" -> 5).
template <class T>
void json_scalar(const JsonValue &v, Nullable<T> &out) {
    if (v.kind == JsonValue::ARRAY || v.kind == JsonValue::OBJECT) json_mismatch(json_type((T *)nullptr), v);
    String text = v.kind == JsonValue::BOOL ? String(v.boolean ? "true" : "false") : v.text;
    if constexpr (std::is_same_v<T, Int>) {
        // ACCEPT_FLOAT_AS_INT: 2.7 -> 2
        if (v.kind == JsonValue::NUMBER && text.find_first_of(".eE") != String::npos) {
            double d = std::strtod(text.c_str(), nullptr);
            if (!(d >= -9.2233720368547758e18 && d < 9.2233720368547758e18)) {
                throw JsonError("Numeric value (" + text + ") out of range of `Int`");
            }
            out = static_cast<Int>(d);
            return;
        }
    }
    if constexpr (std::is_same_v<T, Boolean>) {
        // Jackson takes "true" / "false" only, not Spring's yes/on/1.
        if (v.kind == JsonValue::NUMBER) json_mismatch("Boolean", v);
        if (v.kind == JsonValue::STRING) {
            String t;
            for (char ch : text) t += char(ch >= 'A' && ch <= 'Z' ? ch - 'A' + 'a' : ch);
            if (t == "true" || t == "false") {
                out = t == "true";
                return;
            }
            throw JsonError("Cannot deserialize value of type `Boolean` from String \"" + text +
                            "\": only \"true\" or \"false\" recognized");
        }
    }
    try {
        boot::detail::convert(text, out);
    } catch (const Panic &) {
        throw JsonError(String("Cannot deserialize value of type `") + json_type((T *)nullptr) + "` from " +
                        (v.kind == JsonValue::STRING ? "String \"" + text + "\"" : String(v.kind_name()) + " value " + text) +
                        ": not a valid `" + json_type((T *)nullptr) + "` value");
    }
}

// Library values that are written as text.
template <class T>
constexpr bool is_text_value =
    std::is_same_v<T, util::Date> || std::is_same_v<T, util::DateTime> || std::is_same_v<T, util::Instant> ||
    std::is_same_v<T, util::Duration> || std::is_same_v<T, util::UUID>;

template <class T>
constexpr const char *text_value_name() {
    if constexpr (std::is_same_v<T, util::Date>) return "Date";
    else if constexpr (std::is_same_v<T, util::DateTime>) return "DateTime";
    else if constexpr (std::is_same_v<T, util::Instant>) return "Instant";
    else if constexpr (std::is_same_v<T, util::Duration>) return "Duration";
    else return "UUID";
}

template <class T>
void json_text_value(const JsonValue &v, Nullable<T> &out) {
    const char *type = text_value_name<T>();
    if (v.kind == JsonValue::STRING) {
        if (v.text.find_first_not_of(" \t\r\n") == String::npos) { // Jackson: no value
            out = null;
            return;
        }
        try {
            if constexpr (std::is_same_v<T, util::UUID>) out = T::fromString(v.text);
            else out = T::parse(v.text);
        } catch (const Panic &e) {
            throw JsonError(String("Cannot deserialize value of type `") + type + "` from String \"" + v.text +
                            "\": " + e.what());
        }
        return;
    }
    // Seconds, with a fraction if there is one.
    if constexpr (std::is_same_v<T, util::Instant> || std::is_same_v<T, util::Duration>) {
        if (v.kind == JsonValue::NUMBER && v.text.find_first_of("eE") == String::npos) {
            std::size_t dot = v.text.find('.');
            String fraction = dot == String::npos ? String("") : String(v.text.substr(dot + 1, 9));
            fraction.resize(9, '0');
            Int nanos = std::strtoll(fraction.c_str(), nullptr, 10);
            errno = 0;
            Int seconds = std::strtoll(v.text.c_str(), nullptr, 10);
            if (errno == 0) {
                out = T::make(seconds, v.text[0] == '-' ? -nanos : nanos);
                return;
            }
        }
    }
    json_mismatch(type, v);
}

// A record's constructor threw while reading it: Jackson's
// ValueInstantiationException, "problem:" and the exception's message.
inline JsonError cannot_construct(const char *type, const Panic &e) {
    String m = e.what();
    std::size_t colon = m.find(": ");
    String problem = colon == String::npos ? String() : m.substr(colon + 2);
    return JsonError(String("Cannot construct instance of `") + type + "`, problem: " + problem);
}

template <class T, class = void>
struct is_enum : std::false_type {};
template <class T>
struct is_enum<T, std::void_t<decltype(T::coil_enum)>> : std::true_type {};

template <class T, class = void>
struct has_json_read : std::false_type {};
template <class T>
struct has_json_read<T, std::void_t<decltype(std::declval<T &>().coil_json_read(std::declval<const JsonValue &>()))>>
    : std::true_type {};
template <class T, class = void>
struct has_json_new : std::false_type {};
template <class T>
struct has_json_new<T, std::void_t<decltype(T::coil_json_new())>> : std::true_type {};
} // namespace detail

template <class T>
void read(const JsonValue &v, Nullable<T> &out);

template <class T>
void read_elems(const JsonValue &v, std::vector<Nullable<T>> &out, const char *type) {
    if (v.kind != JsonValue::ARRAY) detail::json_mismatch(type, v);
    for (const auto &e : v.items) {
        Nullable<T> x;
        read(e, x);
        out.push_back(std::move(x));
    }
}

template <class T>
void read_into(const JsonValue &v, Nullable<util::List<T>> &out) {
    std::vector<Nullable<T>> xs;
    read_elems(v, xs, "coil.util.List");
    util::List<T> l;
    for (auto &x : xs) l.add(x);
    out = std::move(l);
}

template <class T>
void read_into(const JsonValue &v, Nullable<lang::Array<T>> &out) {
    std::vector<Nullable<T>> xs;
    read_elems(v, xs, "coil.lang.Array");
    out = lang::Array<T>(std::move(xs));
}

template <class T>
void read_into(const JsonValue &v, Nullable<util::Set<T>> &out) {
    std::vector<Nullable<T>> xs;
    read_elems(v, xs, "coil.util.Set");
    util::Set<T> s;
    for (auto &x : xs) s.add(x);
    out = std::move(s);
}

template <class K, class V>
void read_into(const JsonValue &v, Nullable<util::Map<K, V>> &out) {
    if (v.kind != JsonValue::OBJECT) detail::json_mismatch("coil.util.Map", v);
    util::Map<K, V> m;
    for (const auto &p : v.members) {
        Nullable<K> k;
        JsonValue key;
        key.kind = JsonValue::STRING;
        key.text = p.first;
        read(key, k);
        Nullable<V> x;
        read(p.second, x);
        m.put(k, x);
    }
    out = std::move(m);
}

// An Object: a Map<String, Object>, List<Object>, String, Int, Double or Boolean.
inline void read_any(const JsonValue &v, Nullable<Any> &out) {
    switch (v.kind) {
    case JsonValue::NUL: out = null; break;
    case JsonValue::BOOL: out = Any(Boolean(v.boolean)); break;
    case JsonValue::STRING: out = Any(v.text); break;
    case JsonValue::NUMBER: {
        errno = 0;
        Int whole = std::strtoll(v.text.c_str(), nullptr, 10);
        if (errno == 0 && v.text.find_first_of(".eE") == String::npos) out = Any(whole);
        else out = Any(Double(std::strtod(v.text.c_str(), nullptr)));
        break;
    }
    case JsonValue::ARRAY: {
        Nullable<util::List<Any>> list;
        read_into(v, list);
        out = Any(list.unchecked());
        break;
    }
    case JsonValue::OBJECT: {
        Nullable<util::Map<String, Any>> map;
        read_into(v, map);
        out = Any(map.unchecked());
        break;
    }
    }
}

template <class T>
void read_into(const JsonValue &v, Nullable<T> &out) {
    if constexpr (std::is_same_v<T, Int> || std::is_same_v<T, Double> || std::is_same_v<T, Float> ||
                  std::is_same_v<T, Boolean> || std::is_same_v<T, Char> || std::is_same_v<T, String>) {
        detail::json_scalar(v, out);
    } else if constexpr (detail::is_text_value<T>) {
        detail::json_text_value(v, out);
    } else if constexpr (std::is_same_v<T, Any>) {
        read_any(v, out);
    } else if constexpr (detail::is_enum<T>::value) {
        // An enum: the name of one of its constants.
        if (v.kind != JsonValue::STRING) detail::json_mismatch(detail::json_type((T *)nullptr), v);
        auto constants = T::values(); // kept: the loop reads into it
        for (const auto &k : constants.unchecked().coil_items()) {
            if (v.text == k.unchecked().coil_name) {
                out = k;
                return;
            }
        }
        throw JsonError(String("Cannot deserialize value of type `") + detail::json_type((T *)nullptr) +
                        "` from String \"" + v.text + "\": not one of the values accepted for Enum class");
    } else if constexpr (detail::has_json_read<T>::value) {
        if (v.kind != JsonValue::OBJECT) detail::json_mismatch(detail::json_type((T *)nullptr), v);
        if constexpr (detail::has_json_new<T>::value) {
            T obj = T::coil_json_new();
            obj.coil_json_read(v);
            out = std::move(obj);
        } else {
            throw JsonError(String("Cannot construct instance of `") + detail::json_type((T *)nullptr) +
                            "` (no Creators, like default constructor, exist)");
        }
    } else {
        throw JsonError(String("Cannot deserialize value of type `") + detail::json_type((T *)nullptr) + "`");
    }
}

template <class T>
void read(const JsonValue &v, Nullable<T> &out) {
    if (v.kind == JsonValue::NUL) {
        out = null;
        return;
    }
    read_into(v, out);
}

// A property of a generated coil_json_read(): a field or a setter's argument.
template <class T>
void read_property(const JsonValue &v, Nullable<T> &out, const char *cls, const char *name) {
    try {
        read(v, out);
    } catch (JsonError &e) {
        e.chain.insert(e.chain.begin(), String(cls) + "[\"" + name + "\"]");
        throw;
    }
}
// ---- Handling a request ---------------------------------------------------------

// A request that a handler cannot be called for (400): Spring's
// DefaultHandlerExceptionResolver logs "Resolved [<type>: <message>]".
struct BadRequest : Panic {
    BadRequest(const String &type, const String &msg) : Panic(type + ": " + msg) {}
    // Arguments that aren't valid.
    BadRequest(const String &type, const String &msg, validation::Errors e)
        : Panic(type + ": " + msg), errors(std::make_shared<const validation::Errors>(std::move(e))) {}
    std::shared_ptr<const validation::Errors> errors;
    const void *details() const override { return errors.get(); }
};

struct Response {
    Int status = 200;
    std::vector<std::pair<String, String>> headers; // Content-Type comes from content_type
    String content_type;                            // "" when there is no body
    String body;
    bool has_body = false;
};

namespace detail {
inline void error_response(Response &r, Int status, const String &path, const String *message = nullptr,
                           const validation::Errors *errors = nullptr);
}

} // namespace web

namespace http {

// coil.http.Response (the Servlet API's HttpServletResponse): a handle on the
// response being written, for filters and handler methods.
class PrintWriter;

class Response : public Object {
public:
    static constexpr bool coil_handle = true;
    Response() = default;
    Response(web::Response *r, String path) : r_(r), path_(std::move(path)) {}

    void setStatus(const Nullable<Int> &code) { res().status = rt::need(code, "setStatus() code is null"); }
    Nullable<Int> getStatus() { return res().status; }
    void setHeader(const Nullable<String> &name, const Nullable<String> &value) {
        const String &n = rt::need(name, "setHeader() name is null");
        if (detail::iequals(n, "Content-Type")) return setContentType(value);
        auto &h = res().headers;
        h.erase(std::remove_if(h.begin(), h.end(), [&](const auto &p) { return detail::iequals(p.first, n); }), h.end());
        if (!value.is_null()) h.emplace_back(n, value.unchecked());
    }
    void addHeader(const Nullable<String> &name, const Nullable<String> &value) {
        const String &n = rt::need(name, "addHeader() name is null");
        if (detail::iequals(n, "Content-Type")) return setContentType(value);
        if (!value.is_null()) res().headers.emplace_back(n, value.unchecked());
    }
    Nullable<String> getHeader(const Nullable<String> &name) {
        const String &n = rt::need(name, "getHeader() name is null");
        if (detail::iequals(n, "Content-Type")) return getContentType();
        for (const auto &h : res().headers) {
            if (detail::iequals(h.first, n)) return h.second;
        }
        return null;
    }
    Nullable<Boolean> containsHeader(const Nullable<String> &name) { return !getHeader(name).is_null(); }
    void setContentType(const Nullable<String> &type) { res().content_type = type.is_null() ? String() : type.unchecked(); }
    Nullable<String> getContentType() {
        return res().content_type.empty() ? Nullable<String>() : Nullable<String>(res().content_type);
    }
    void setCharacterEncoding(const Nullable<String> &charset) {
        String &t = res().content_type;
        if (charset.is_null() || t.empty()) return;
        std::size_t semi = t.find(';');
        t = t.substr(0, semi) + ";charset=" + charset.unchecked();
    }
    // An error page: Spring Boot's JSON error body, as for any other error.
    void sendError(const Nullable<Int> &code) {
        web::detail::error_response(res(), rt::need(code, "sendError() code is null"), path_);
        committed_ = true;
    }
    void sendError(const Nullable<Int> &code, const Nullable<String> &) { sendError(code); }
    void sendRedirect(const Nullable<String> &location) {
        web::Response &r = res();
        r = web::Response();
        r.status = 302;
        r.headers.emplace_back("Location", rt::need(location, "sendRedirect() location is null"));
        committed_ = true;
    }
    Nullable<PrintWriter> getWriter();
    Nullable<Boolean> isCommitted() { return committed_ || res().has_body; }

    String coil_str() const { return "Response[" + rt::str(r_ ? r_->status : Int(0)) + "]"; }
    bool coil_eq(const Response &o) const { return r_ == o.r_; }
    Int coil_hash() const { return static_cast<Int>(reinterpret_cast<std::uintptr_t>(r_) >> 4); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<Response> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

    web::Response &res() {
        if (!r_) throw Panic("IllegalStateException: the response is no longer being written");
        return *r_;
    }

private:
    web::Response *r_ = nullptr;
    String path_;
    bool committed_ = false;
};

// java.io.PrintWriter, as Response.getWriter() gives it: writes the body.
class PrintWriter : public Object {
public:
    static constexpr bool coil_handle = true;
    PrintWriter() = default;
    explicit PrintWriter(web::Response *r) : r_(r) {}

    void write(const Nullable<String> &s) { append(rt::str(s)); }
    void print(const Nullable<String> &s) { append(rt::str(s)); }
    void println(const Nullable<String> &s) { append(rt::str(s) + "\n"); }
    void println() { append("\n"); }
    void flush() {}
    void close() {}

    String coil_str() const { return "PrintWriter"; }
    bool coil_eq(const PrintWriter &o) const { return r_ == o.r_; }
    Int coil_hash() const { return static_cast<Int>(reinterpret_cast<std::uintptr_t>(r_) >> 4); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<PrintWriter> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

private:
    void append(const String &s) {
        if (!r_) throw Panic("IllegalStateException: the response is no longer being written");
        r_->has_body = true;
        r_->body += s;
        if (r_->content_type.empty()) r_->content_type = "text/plain;charset=UTF-8";
    }
    web::Response *r_ = nullptr;
};

inline Nullable<PrintWriter> Response::getWriter() {
    committed_ = true;
    return PrintWriter(&res());
}

#ifdef DELETE
#undef DELETE // <windows.h>'s
#endif

// Spring's HttpMethod: GET, POST, ... (a class with constants).
class HttpMethod : public Object {
public:
    static constexpr bool coil_handle = true; // copies are the same constant
    static constexpr const char *coil_qualified = "coil.http.HttpMethod";
    static const Nullable<HttpMethod> GET, HEAD, POST, PUT, PATCH, DELETE, OPTIONS, TRACE;

    HttpMethod() = default;
    explicit HttpMethod(String name) : name_(std::move(name)) {}

    static Nullable<HttpMethod> valueOf(const Nullable<String> &name) {
        return HttpMethod(rt::need(name, "Name must not be null"));
    }
    Nullable<String> name() { return name_; }
    Nullable<Boolean> matches(const Nullable<String> &method) { return !method.is_null() && method.unchecked() == name_; }

    String coil_str() const { return name_; }
    bool coil_eq(const HttpMethod &o) const { return name_ == o.name_; }
    Int coil_hash() const { return rt::jhash(name_); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<HttpMethod> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

    const String &text() const { return name_; }

private:
    String name_;
};

inline const Nullable<HttpMethod> HttpMethod::GET = HttpMethod("GET");
inline const Nullable<HttpMethod> HttpMethod::HEAD = HttpMethod("HEAD");
inline const Nullable<HttpMethod> HttpMethod::POST = HttpMethod("POST");
inline const Nullable<HttpMethod> HttpMethod::PUT = HttpMethod("PUT");
inline const Nullable<HttpMethod> HttpMethod::PATCH = HttpMethod("PATCH");
inline const Nullable<HttpMethod> HttpMethod::DELETE = HttpMethod("DELETE");
inline const Nullable<HttpMethod> HttpMethod::OPTIONS = HttpMethod("OPTIONS");
inline const Nullable<HttpMethod> HttpMethod::TRACE = HttpMethod("TRACE");

// The Servlet API's FilterChain: doFilter() runs the rest of the chain.
class FilterChain : public Object {
public:
    static constexpr bool coil_handle = true;
    using Next = std::function<void(Nullable<Request>, Nullable<Response>)>;
    FilterChain() = default;
    explicit FilterChain(std::shared_ptr<Next> next) : next_(std::move(next)) {}

    void doFilter(const Nullable<Request> &request, const Nullable<Response> &response) {
        if (!next_) throw Panic("IllegalStateException: the filter chain has ended");
        (*next_)(request, response);
    }

    String coil_str() const { return "FilterChain"; }
    bool coil_eq(const FilterChain &o) const { return next_ == o.next_; }
    Int coil_hash() const { return static_cast<Int>(reinterpret_cast<std::uintptr_t>(next_.get()) >> 4); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<FilterChain> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

private:
    std::shared_ptr<Next> next_;
};

// The Servlet API's Filter. A project class can implement it, or extend
// coil.web.OncePerRequestFilter; a lambda can be one.
class Filter : public virtual Poly {
public:
    virtual void doFilter(Nullable<Request> request, Nullable<Response> response, Nullable<FilterChain> chain) = 0;
    Filter *coil_clone() const override = 0;
};

} // namespace http

template <>
struct is_poly<http::Filter> : std::true_type {};

namespace http {

template <class L>
class Filter_coil_fn final : public rt::LambdaBase<Filter> {
public:
    Filter_coil_fn(const char *owner, L f) : rt::LambdaBase<Filter>(owner), f_(std::move(f)) {}
    void doFilter(Nullable<Request> a, Nullable<Response> b, Nullable<FilterChain> c) override { f_(a, b, c); }
    Filter_coil_fn *coil_clone() const override { return new Filter_coil_fn(*this); }

private:
    L f_;
};
template <class L>
Filter_coil_fn<L> Filter_coil_lambda(const char *owner, L f) {
    return Filter_coil_fn<L>(owner, std::move(f));
}

} // namespace http

namespace web {

// Spring's OncePerRequestFilter: doFilterInternal() runs once for a request,
// however many chains the filter is in.
class OncePerRequestFilter : public virtual http::Filter {
public:
    void doFilter(Nullable<http::Request> request, Nullable<http::Response> response,
                  Nullable<http::FilterChain> chain) override {
        http::Request &req = request.get("request");
        String mark = String(coil_class_name()) + ".FILTERED";
        if (!req.getAttribute(mark).is_null() || shouldNotFilter(request).get("shouldNotFilter()")) {
            chain.get("chain").doFilter(request, response);
            return;
        }
        req.setAttribute(mark, Nullable<Any>(Any(rt::view(Boolean(true)))));
        doFilterInternal(request, response, chain);
    }
    virtual void doFilterInternal(Nullable<http::Request> request, Nullable<http::Response> response,
                                  Nullable<http::FilterChain> chain) = 0;
    virtual Nullable<Boolean> shouldNotFilter(Nullable<http::Request>) { return false; }
    OncePerRequestFilter *coil_clone() const override = 0;
};

} // namespace web

template <>
struct is_poly<web::OncePerRequestFilter> : std::true_type {};

} // namespace coil

#include <coil/web/cors.hpp>

namespace coil {
namespace web {

// What a generated handler adapter (coil_routeN) works with.
class Exchange {
public:
    Exchange(std::shared_ptr<http::detail::RequestData> req, const std::vector<std::pair<String, String>> &vars,
             const char *produces)
        : req_(std::move(req)), vars_(vars), produces_(produces) {}

    // The application's settings, set for its handler methods.
    std::function<Nullable<String>(const String &)> settings;
    Nullable<String> property(const char *key) const { return settings ? settings(key) : Nullable<String>(); }

    Nullable<http::Request> request() { return http::Request(req_); }
    // The response as a handler method's coil.http.Response parameter.
    Nullable<http::Response> response_handle() { return http::Response(&response, req_->path); }
    const std::shared_ptr<http::detail::RequestData> &data() const { return req_; }

    static bool whole(const String &text, Int &out) {
        auto r = std::from_chars(text.data(), text.data() + text.size(), out);
        return r.ec == std::errc() && r.ptr == text.data() + text.size();
    }

    template <class T>
    Nullable<T> path_var(const char *name, const char *type) {
        for (const auto &v : vars_) {
            if (v.first == name) return convert<T>(name, type, v.second);
        }
        return null; // the compiler checks that the path declares it
    }

    template <class T>
    Nullable<T> param(const char *name, const char *type, bool required, const char *def) {
        std::vector<String> values = req_->param_values(name);
        if (values.empty()) {
            if (def) return convert<T>(name, type, def);
            if (required) {
                throw BadRequest("MissingServletRequestParameterException", String("Required request parameter '") + name +
                                                                                "' for method parameter type " + type +
                                                                                " is not present");
            }
            return null;
        }
        String joined;
        for (std::size_t i = 0; i < values.size(); i++) joined += (i ? "," : "") + values[i];
        return convert<T>(name, type, joined);
    }

    template <class T>
    Nullable<T> header(const char *name, const char *type, bool required, const char *def) {
        const String *v = req_->header(name);
        if (!v) {
            if (def) return convert<T>(name, type, def);
            if (required) {
                throw BadRequest("MissingRequestHeaderException", String("Required request header '") + name +
                                                                      "' for method parameter type " + type +
                                                                      " is not present");
            }
            return null;
        }
        return convert<T>(name, type, *v);
    }

    // ?page=1&size=20&sort=name,desc (Spring Data's PageableHandlerMethodArgumentResolver).
    Nullable<data::Sort> sort_param(Nullable<data::Sort> fallback) {
        data::Sort all;
        for (const String &one : req_->param_values("sort")) {
            std::vector<String> parts(1);
            for (char c : one) {
                if (c == ',') parts.emplace_back();
                else if (c != ' ') parts.back() += c;
            }
            bool descending = false;
            if (parts.size() > 1) {
                String last;
                for (char c : parts.back()) last += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if (last == "asc" || last == "desc") {
                    descending = last == "desc";
                    parts.pop_back();
                }
            }
            for (const String &p : parts) {
                if (p.empty()) continue;
                Nullable<data::Sort> by = data::Sort::by(util::List<String>::coil_of(p));
                if (descending) by = by.get("sort").descending();
                all = all.and_(by).unchecked();
            }
        }
        return all.orders().empty() ? fallback : Nullable<data::Sort>(all);
    }
    // Values that aren't numbers, or are out of range, are left out, as in Spring.
    Nullable<data::Pageable> pageable_param(Int page, Int size, const Nullable<data::Sort> &sort) {
        auto setting = [this](const char *key, Int def) {
            Nullable<String> v = property(key);
            Int n = def;
            return !v.is_null() && whole(v.unchecked(), n) && n > 0 ? n : def;
        };
        if (size < 1) size = setting("coil.data.web.pageable.default-page-size", 20);
        Int max = setting("coil.data.web.pageable.max-page-size", 2000), n = 0;
        Nullable<String> one = property("coil.data.web.pageable.one-indexed-parameters");
        std::vector<String> pages = req_->param_values("page"), sizes = req_->param_values("size");
        if (!pages.empty() && whole(pages[0], n)) page = !one.is_null() && one.unchecked() == "true" ? n - 1 : n;
        if (!sizes.empty() && whole(sizes[0], n) && n > 0) size = n;
        if (page < 0) page = 0;
        if (size > max) size = max;
        if (page > std::numeric_limits<Int>::max() / size) page = 0;
        return data::PageRequest::of(page, size, sort_param(sort));
    }

    Nullable<String> body(bool required) {
        if (req_->body.empty()) {
            if (required) throw BadRequest("HttpMessageNotReadableException", "Required request body is missing");
            return null;
        }
        return req_->body;
    }

    // @RequestBody of any other type: the body as JSON, read as Jackson does.
    template <class T>
    Nullable<T> json_body(bool required) {
        Nullable<String> text = body(required);
        if (text.is_null()) return null;
        Nullable<T> out;
        try {
            JsonValue v = JsonParser(text.unchecked()).parse();
            read(v, out);
        } catch (const JsonError &e) {
            throw BadRequest("HttpMessageNotReadableException", String("JSON parse error: ") + e.message());
        }
        if (out.is_null() && required) {
            throw BadRequest("HttpMessageNotReadableException", "Required request body is missing");
        }
        return out;
    }

    // @Valid on a @RequestBody. `kept`: a BindingResult parameter follows, which gets the errors.
    template <class T>
    void validate_body(const Nullable<T> &body, const char *object, int index, const char *handler, bool kept) {
        validation::Walk w{String(object)};
        w.into(body);
        if (kept) {
            binding_ = validation::BindingResult(object, std::move(w.errors));
            return;
        }
        if (w.errors.empty()) return;
        String m = "Validation failed for argument [" + rt::str(Int(index)) + "] in " + handler;
        if (w.errors.size() > 1) m += " with " + rt::str(Int(w.errors.size())) + " errors";
        m += ":";
        for (const validation::FieldError &e : w.errors) m += " [" + e.coil_str() + "]";
        throw BadRequest("MethodArgumentNotValidException", m, std::move(w.errors));
    }
    Nullable<validation::BindingResult> binding_result() { return binding_; }
    // The constraints on the other parameters.
    void validate_params(validation::Walk &w) {
        if (w.errors.empty()) return;
        throw BadRequest("HandlerMethodValidationException", "400 BAD_REQUEST \"Validation failure\"", std::move(w.errors));
    }

    // @ResponseStatus on the handler: what it returns may still replace it.
    void status(Int code) { response.status = code; }
    // The same with a reason: an error, whatever the handler returned.
    void error(Int code, const char *reason) {
        std::vector<std::pair<String, String>> headers = std::move(response.headers);
        String r = reason;
        detail::error_response(response, code, req_->path, error_message(r));
        response.headers.insert(response.headers.begin(), headers.begin(), headers.end());
    }
    // server.error.include-message: the text, or null.
    const String *error_message(const String &m) const { return include_message ? &m : nullptr; }
    bool include_message = false;

    // void handler: an empty 200 (Coil decision).
    void reply_void() {}

    void reply(const Nullable<String> &s) {
        if (!s.is_null()) text(s.unchecked());
    }

    template <class T>
    void reply(const Nullable<http::ResponseEntity<T>> &r) {
        if (r.is_null()) return;
        const auto &e = r.unchecked();
        response.status = e.coil_status();
        String type;
        for (const auto &h : e.coil_headers()) {
            if (http::detail::iequals(h.first, "Content-Type")) {
                type = h.second;
            } else {
                response.headers.push_back(h);
            }
        }
        body_of(e.coil_body());
        if (!type.empty() && response.has_body) response.content_type = type;
    }

    template <class T>
    void reply(const Nullable<T> &v) {
        body_of(v);
    }

    Response response;

private:
    template <class T>
    Nullable<T> convert(const char *name, const char *type, const String &text) {
        Nullable<T> out;
        try {
            boot::detail::convert(text, out);
        } catch (const Panic &e) {
            throw BadRequest("MethodArgumentTypeMismatchException",
                             String("Method parameter '") + name + "': Failed to convert value of type 'String' to required type '" +
                                 type + "'; " + e.what());
        }
        return out;
    }

    void text(const String &s) {
        response.has_body = true;
        response.body = s;
        String type = produces_ ? String(produces_) : String("text/plain");
        if (type.find("charset") == String::npos) type += ";charset=UTF-8";
        response.content_type = type;
    }

    void body_of(const Nullable<String> &s) { reply(s); }
    // Text if the Object is a String, as in Spring.
    void body_of(const Nullable<Any> &v) {
        if (v.is_null()) return;
        if (const String *s = v.unchecked().view().as<String>()) text(*s);
        else json_of(v.unchecked());
    }

    template <class T>
    void body_of(const Nullable<T> &v) {
        if (!v.is_null()) json_of(v.unchecked());
    }

    template <class T>
    void json_of(const T &v) {
        JsonWriter w;
        write(w, v);
        response.has_body = true;
        response.body = std::move(w.out);
        response.content_type = produces_ ? produces_ : "application/json";
    }

    std::shared_ptr<http::detail::RequestData> req_;
    std::vector<std::pair<String, String>> vars_;
    const char *produces_;
    validation::BindingResult binding_;
};

// An exception that left a handler, and its causes: outermost first.
struct ErrorChain {
    std::vector<rt::Caught> levels;

    ErrorChain() { // inside catch (...)
        levels.emplace_back();
        while (levels.size() < 32) {
            Poly *p = levels.back().object();
            std::shared_ptr<const Any> cause = p ? p->coil_cause() : nullptr;
            if (!cause) break;
            levels.emplace_back(std::move(cause));
        }
    }
    // An @ExceptionHandler's parameter: the outermost exception of its type.
    template <class T>
    Nullable<T> get() const {
        for (const rt::Caught &c : levels) {
            if (c.is<T>()) return c.get<T>();
        }
        return null;
    }
};

// The @ExceptionHandler methods of a class: runs the one for the exception
// `level` of the chain, if there is one.
using ErrorHandler = std::function<bool(Exchange &, const ErrorChain &, std::size_t level)>;

// What the application does about errors: its @RestControllerAdvice classes
// and server.error.*.
struct ErrorHandling {
    enum Include { Never, Always, OnParam };
    std::vector<ErrorHandler> advice;
    Include message = Never, binding_errors = Never;

    static bool includes(Include i, const http::detail::RequestData &req, const char *param) {
        if (i != OnParam) return i == Always;
        std::vector<String> v = req.param_values(param); // Spring Boot: present and not "false"
        return !v.empty() && !http::detail::iequals(v[0], "false");
    }
};

// One handler method's mapping.
struct Route {
    const char *method; // nullptr: every method (@RouteMapping)
    String pattern;     // "/users/{id}"
    std::vector<String> segments;
    int variables = 0;
    const char *produces;
    String handler; // "t.Ctrl.get", for messages
    std::function<void(Exchange &)> invoke;
    std::shared_ptr<const cors::Rules> cors; // @CrossOrigin, if any
    ErrorHandler errors;                     // its controller's @ExceptionHandler methods, if any
};

inline std::vector<String> split_path(const String &path) {
    std::vector<String> segs;
    std::size_t i = 1;
    for (;;) {
        std::size_t slash = path.find('/', i);
        segs.push_back(path.substr(i, slash == String::npos ? String::npos : slash - i));
        if (slash == String::npos) break;
        i = slash + 1;
    }
    return segs;
}

inline Route make_route(const char *method, const String &pattern, const char *produces, const String &handler,
                        std::function<void(Exchange &)> invoke, std::shared_ptr<const cors::Rules> cors = nullptr,
                        ErrorHandler errors = nullptr) {
    Route r{method,           pattern,         split_path(pattern), 0, produces, handler, std::move(invoke),
            std::move(cors), std::move(errors)};
    for (const String &s : r.segments) r.variables += !s.empty() && s[0] == '{';
    return r;
}

namespace detail {

inline const Logger &resolver_log() {
    static const Logger log("coil.web.DefaultHandlerExceptionResolver");
    return log;
}

inline const Logger &dispatcher_log() {
    static const Logger log("coil.web.DispatcherServlet");
    return log;
}

// 2026-12-05T10:15:30.123+00:00, as Spring Boot's error attributes print it.
inline String timestamp() {
    using namespace std::chrono;
    auto now = system_clock::now();
    std::time_t secs = system_clock::to_time_t(now);
    auto ms = duration_cast<milliseconds>(now.time_since_epoch()).count() % 1000;
    std::tm tm{};
    rt::utc_time(secs, tm);
    char buf[48];
    std::strftime(buf, sizeof buf, "%Y-%m-%dT%H:%M:%S", &tm);
    char out[64];
    std::snprintf(out, sizeof out, "%s.%03d+00:00", buf, static_cast<int>(ms));
    return out;
}

// Spring Boot's BasicErrorController body.
inline void error_response(Response &r, Int status, const String &path, const String *message,
                           const validation::Errors *errors) {
    r = Response();
    r.status = status;
    JsonWriter w;
    w.begin_object();
    w.property("timestamp", timestamp());
    w.property("status", status);
    w.property("error", String(http::reason_phrase(status)));
    if (message) w.property("message", *message);
    if (errors) {
        util::List<validation::FieldError> l;
        for (const validation::FieldError &e : *errors) l.add(e);
        w.property("errors", l);
    }
    w.property("path", path);
    w.end_object();
    r.has_body = true;
    r.body = std::move(w.out);
    r.content_type = "application/json";
}

inline bool match(const Route &route, const std::vector<String> &segs, std::vector<std::pair<String, String>> &vars) {
    if (route.segments.size() != segs.size()) return false;
    vars.clear();
    for (std::size_t i = 0; i < segs.size(); i++) {
        const String &p = route.segments[i];
        if (!p.empty() && p[0] == '{') {
            if (segs[i].empty()) return false;
            vars.emplace_back(p.substr(1, p.size() - 2), http::detail::url_decode(segs[i], false));
        } else if (p != http::detail::url_decode(segs[i], false)) {
            return false;
        }
    }
    return true;
}

inline bool allows(const Route &r, const String &method) {
    return !r.method || method == r.method || (method == "HEAD" && String(r.method) == "GET");
}

} // namespace detail

// Exceptions that a layer around the dispatcher handles itself (coil.security's
// AccessDeniedException, AuthenticationException): dispatch() lets them through.
using PassThrough = bool (*)(const std::exception &);
inline PassThrough &pass_through() {
    static PassThrough f = nullptr;
    return f;
}

// Lets the application answer for the exception being handled, as Spring's
// HandlerExceptionResolvers do: the controller's own @ExceptionHandler methods,
// those of the advice classes, then the exception's @ResponseStatus.
// Call it inside catch (...). `x`: the exchange that failed. `status`: also
// use the exception's own status.
inline bool resolve_error(const Route *route, const ErrorHandling &eh, Exchange &x, Response &resp, bool status_too) {
    if (!rt::make_throwable()) return false; // the program has no exception classes
    ErrorChain chain;
    const http::detail::RequestData &req = *x.data();
    bool message = ErrorHandling::includes(eh.message, req, "message");
    std::vector<const ErrorHandler *> handlers;
    if (route && route->errors) handlers.push_back(&route->errors);
    for (const ErrorHandler &h : eh.advice) handlers.push_back(&h);
    for (const ErrorHandler *h : handlers) {
        for (std::size_t level = 0; level < chain.levels.size(); level++) {
            Exchange y(x.data(), {}, nullptr);
            y.include_message = message;
            y.response.headers = x.response.headers; // as the servlet's response keeps them
            try {
                if (!(*h)(y, chain, level)) continue;
            } catch (const std::exception &e) {
                detail::dispatcher_log().warn("Failure in @ExceptionHandler: {} [{} {}]", String(e.what()), req.method, req.path);
                return false; // the original exception goes on
            }
            resp = std::move(y.response);
            return true;
        }
    }
    for (const rt::Caught &c : chain.levels) {
        if (!status_too) break;
        Int status = 0;
        String reason;
        Poly *p = c.object();
        if (!p || !p->coil_status(status, reason)) continue;
        if (message && reason.empty()) { // the exception's own message, as in Spring Boot
            String text = p->coil_str();
            std::size_t colon = text.find(": ");
            if (colon != String::npos) reason = text.substr(colon + 2);
        }
        detail::error_response(resp, status, req.path, message ? &reason : nullptr);
        return true;
    }
    return false;
}

// The handler for a request: the most specific route for its path and
// method (a CORS preflight's: the method it asks about).
struct Lookup {
    const Route *best = nullptr;
    std::vector<std::pair<String, String>> vars;
    bool path_found = false;
    std::vector<const Route *> on_path;
};

inline Lookup lookup(const std::vector<Route> &routes, const http::detail::RequestData &req) {
    Lookup l;
    std::vector<String> segs = split_path(req.path);
    std::vector<std::pair<String, String>> vars;
    const String &method = cors::is_preflight(req) ? *req.header("Access-Control-Request-Method") : req.method;
    for (const Route &r : routes) {
        if (!detail::match(r, segs, vars)) continue;
        l.path_found = true;
        l.on_path.push_back(&r);
        if (!detail::allows(r, method)) continue;
        // More specific first: fewer variables, then an explicit method.
        const Route *b = l.best;
        if (!b || r.variables < b->variables || (r.variables == b->variables && r.method && !b->method)) {
            l.best = &r;
            l.vars = vars;
        }
    }
    return l;
}

// The CORS configuration of a request: the global mapping for its path,
// combined with its handler's @CrossOrigin. Unset if it has neither.
inline std::optional<cors::Rules> cors_config(const Lookup &l, const cors::Mappings *global,
                                              const http::detail::RequestData &req) {
    const cors::Rules *g = global ? global->find(req.path) : nullptr;
    const cors::Rules *h = l.best ? l.best->cors.get() : nullptr;
    if (g && h) return cors::combine(*g, *h);
    if (g) return *g;
    if (h) return *h;
    return std::nullopt;
}

// Spring's DispatcherServlet: picks the handler, runs it, and turns failures
// into error responses. `global`: the CORS mappings of WebMvcConfigurer beans;
// `before`: the headers that filters gave the response.
inline Response dispatch(const std::vector<Route> &routes, const std::shared_ptr<http::detail::RequestData> &req,
                         const ErrorHandling &eh, const cors::Mappings *global = nullptr,
                         const cors::Headers *before = nullptr) {
    Response resp;
    // An error that no handler method ran into: only advice can answer it.
    auto advised = [&](const char *type, const String &text) {
        if (eh.advice.empty()) return false;
        Exchange x(req, {}, nullptr);
        try {
            throw BadRequest(type, text);
        } catch (const BadRequest &) {
            return resolve_error(nullptr, eh, x, resp, false);
        }
    };
    bool message = ErrorHandling::includes(eh.message, *req, "message");
    Lookup l = lookup(routes, *req);
    const Route *best = l.best;
    bool path_found = l.path_found;
    std::vector<const Route *> &on_path = l.on_path;
    // AbstractHandlerMapping: CORS for a handler that has a configuration, and every preflight.
    if (path_found && (cors::is_preflight(*req) || (best && (best->cors || global)))) {
        std::optional<cors::Rules> config = cors_config(l, global, *req);
        try {
            if (config) cors::validate_credentials(*config);
        } catch (const std::exception &e) {
            detail::dispatcher_log().error("Request processing failed: {} [{} {}]", String(e.what()), req->method, req->path);
            detail::error_response(resp, 500, req->path);
            return resp;
        }
        if (!cors::process(config ? &*config : nullptr, *req, resp, before) || cors::is_preflight(*req)) return resp;
    }
    if (!best) {
        if (!path_found) {
            if (advised("NoHandlerFoundException", "No endpoint " + req->method + " " + req->path + ".")) return resp;
            detail::resolver_log().warn("Resolved [NoHandlerFoundException: No endpoint {} {}.]", req->method, req->path);
            String text = "No endpoint " + req->method + " " + req->path + ".";
            detail::error_response(resp, 404, req->path, message ? &text : nullptr);
            return resp;
        }
        // Spring answers OPTIONS itself and lists the methods in Allow.
        static const char *const order[] = {"GET", "HEAD", "POST", "PUT", "PATCH", "DELETE", "OPTIONS"};
        String allow;
        for (const char *m : order) {
            bool ok = String(m) == "OPTIONS";
            for (const Route *r : on_path) ok = ok || detail::allows(*r, m);
            if (ok) allow += (allow.empty() ? "" : ",") + String(m);
        }
        if (req->method == "OPTIONS") {
            resp.headers.emplace_back("Allow", allow);
            return resp;
        }
        String text = "Request method '" + req->method + "' is not supported";
        if (advised("HttpRequestMethodNotSupportedException", text)) return resp;
        detail::resolver_log().warn("Resolved [HttpRequestMethodNotSupportedException: {}]", text);
        detail::error_response(resp, 405, req->path, message ? &text : nullptr);
        resp.headers.emplace_back("Allow", allow);
        return resp;
    }
    Exchange x(req, l.vars, best->produces);
    x.include_message = message;
    cors::Headers cors_headers = std::move(resp.headers); // set before the handler runs, so kept on errors too
    try {
        best->invoke(x);
        resp = std::move(x.response);
    } catch (const BadRequest &e) {
        if (!resolve_error(best, eh, x, resp, false)) {
            detail::resolver_log().warn("Resolved [{}]", String(e.what()));
            String text = e.what();
            if (e.errors && !e.errors->empty()) {
                text = "Validation failed for object='" + validation::FieldError(e.errors->front()).getObjectName().unchecked() +
                       "'. Error count: " + rt::str(Int(e.errors->size()));
            } else {
                text = text.substr(std::min(text.size(), text.find(": ") + 2));
            }
            bool errors = e.errors && ErrorHandling::includes(eh.binding_errors, *req, "errors");
            detail::error_response(resp, 400, req->path, message ? &text : nullptr, errors ? e.errors.get() : nullptr);
        }
    } catch (const std::exception &e) {
        if (resolve_error(best, eh, x, resp, true)) {
            resp.headers.insert(resp.headers.begin(), cors_headers.begin(), cors_headers.end());
            return resp;
        }
        if (pass_through() && pass_through()(e)) throw;
        String text = e.what();
        detail::dispatcher_log().error("Request processing failed: {} [{} {}]", text, req->method, req->path);
        text = text.find(": ") == String::npos ? String() : text.substr(text.find(": ") + 2);
        detail::error_response(resp, 500, req->path, message ? &text : nullptr);
    }
    resp.headers.insert(resp.headers.begin(), cors_headers.begin(), cors_headers.end());
    return resp;
}

// ---- The HTTP/1.1 server --------------------------------------------------------

namespace net = http::detail::net;

class Server {
public:
    // handler: what answers a request; dispatch() over the routes if empty.
    using Handler = std::function<Response(const std::shared_ptr<http::detail::RequestData> &)>;
    explicit Server(std::vector<Route> routes, Handler handler = nullptr, ErrorHandling errors = {})
        : routes_(std::move(routes)), handler_(std::move(handler)), errors_(std::move(errors)) {}
    ~Server() { stop(false); }
    Server(const Server &) = delete;
    Server &operator=(const Server &) = delete;

    // Throws if the port is taken.
    void bind(const String &address, Int port) {
        listen_fd_ = net::tcp_socket(AF_INET6);
        bool v6 = listen_fd_ != net::invalid;
        if (!v6) listen_fd_ = net::tcp_socket(AF_INET);
        if (listen_fd_ == net::invalid) throw fail("Could not create a socket: " + net::error_string(net::last_error()));
        net::set_reuse_addr(listen_fd_);
        sockaddr_storage ss{};
        socklen_t len;
        if (v6) {
            net::set_opt(listen_fd_, IPPROTO_IPV6, IPV6_V6ONLY, 0);
            auto *a = reinterpret_cast<sockaddr_in6 *>(&ss);
            a->sin6_family = AF_INET6;
            a->sin6_port = htons(static_cast<std::uint16_t>(port));
            a->sin6_addr = in6addr_any;
            if (!address.empty() && address != "0.0.0.0" && address != "::") {
                in_addr a4{};
                if (::inet_pton(AF_INET6, address.c_str(), &a->sin6_addr) != 1) {
                    if (::inet_pton(AF_INET, address.c_str(), &a4) != 1) {
                        net::close(listen_fd_);
                        throw fail("Invalid server.address '" + address + "'");
                    }
                    // ::ffff:a.b.c.d
                    std::memset(&a->sin6_addr, 0, sizeof a->sin6_addr);
                    a->sin6_addr.s6_addr[10] = 0xff;
                    a->sin6_addr.s6_addr[11] = 0xff;
                    std::memcpy(&a->sin6_addr.s6_addr[12], &a4, 4);
                }
            }
            len = sizeof(sockaddr_in6);
        } else {
            auto *a = reinterpret_cast<sockaddr_in *>(&ss);
            a->sin_family = AF_INET;
            a->sin_port = htons(static_cast<std::uint16_t>(port));
            a->sin_addr.s_addr = htonl(INADDR_ANY);
            if (!address.empty() && address != "0.0.0.0" && ::inet_pton(AF_INET, address.c_str(), &a->sin_addr) != 1) {
                net::close(listen_fd_);
                throw fail("Invalid server.address '" + address + "'");
            }
            len = sizeof(sockaddr_in);
        }
        if (::bind(listen_fd_, reinterpret_cast<sockaddr *>(&ss), len) != 0) {
            int err = net::last_error();
            net::close(listen_fd_);
            listen_fd_ = net::invalid;
            if (net::addr_in_use(err)) {
                throw Panic("PortInUseException: Web server failed to start. Port " + rt::str(port) +
                            " was already in use.");
            }
            throw fail("Could not bind to port " + rt::str(port) + ": " + net::error_string(err));
        }
        if (::listen(listen_fd_, 128) != 0) {
            int err = net::last_error();
            net::close(listen_fd_);
            listen_fd_ = net::invalid;
            throw fail("Could not listen: " + net::error_string(err));
        }
        len = sizeof ss;
        ::getsockname(listen_fd_, reinterpret_cast<sockaddr *>(&ss), &len);
        port_ = ss.ss_family == AF_INET6 ? ntohs(reinterpret_cast<sockaddr_in6 *>(&ss)->sin6_port)
                                         : ntohs(reinterpret_cast<sockaddr_in *>(&ss)->sin_port);
        if (!net::wake_pair(wake_)) {
            int err = net::last_error();
            net::close(listen_fd_);
            listen_fd_ = net::invalid;
            throw fail("Could not create a pipe: " + net::error_string(err));
        }
        net::set_nonblocking(listen_fd_);
    }

    Int port() const { return port_; }

    // Starts answering on the port that bind() took.
    // server.max-http-request-header-size: call it before start().
    void header_limit(std::size_t octets) { max_header = octets; }
    void start(std::size_t max_threads) {
        workers_ = std::make_unique<Workers>(max_threads);
        thread_ = std::thread([this] { loop(); });
    }

    // Graceful: the requests being handled complete, for up to half a minute.
    // One of them may be what stops the server; that one isn't waited for.
    void stop(bool log = true) {
        if (!thread_.joinable()) {
            close_listener();
            return;
        }
        static const Logger shutdown_log("coil.web.server.GracefulShutdown");
        if (log) shutdown_log.info("Commencing graceful shutdown. Waiting for active requests to complete");
        bool own = handling() == this;
        stop_by_ = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        own_request_ = own ? 1 : 0;
        stopping_ = true;
        net::wake(wake_[1]);
        thread_.join();
        bool complete = active_ <= own_request_;
        workers_->finish(own);
        if (!log) return;
        if (complete) shutdown_log.info("Graceful shutdown complete");
        else shutdown_log.warn("Graceful shutdown aborted with one or more requests still active");
    }

private:
    static Panic fail(const String &msg) { return Panic("WebServerException: " + msg); }

    // The server thread reads requests. While a worker handles one (busy), the
    // connection is the worker's.
    struct Conn {
        net::socket_t fd;
        String in;
        String remote;
        bool sent_continue = false;
        bool eof = false;  // the peer has closed its side
        bool busy = false;
        bool keep = true;  // set by the worker: false closes the connection
        std::chrono::steady_clock::time_point last;
    };
    using ConnPtr = std::shared_ptr<Conn>;

    std::size_t max_header = 8 * 1024;
    static constexpr std::size_t max_body = 2 * 1024 * 1024;
    static constexpr int keep_alive_seconds = 60;

    // The server whose request the calling thread handles.
    static const Server *&handling() {
        static thread_local const Server *server = nullptr;
        return server;
    }

    void close_listener() {
        net::close(listen_fd_);
        listen_fd_ = net::invalid;
    }

    void loop() {
        std::vector<ConnPtr> conns;
        auto drop = [&](std::size_t &i) {
            net::close(conns[i]->fd);
            conns.erase(conns.begin() + static_cast<std::ptrdiff_t>(i));
            i--;
        };
        for (;;) {
            std::vector<ConnPtr> returned;
            {
                std::lock_guard<std::mutex> lk(m_);
                returned.swap(returned_);
            }
            for (const ConnPtr &c : returned) c->busy = false;
            for (std::size_t i = 0; i < conns.size(); i++) {
                Conn &c = *conns[i];
                if (c.busy) continue;
                bool back = std::find(returned.begin(), returned.end(), conns[i]) != returned.end();
                if (stopping_ || (back && (!c.keep || !serve(conns[i]) || (c.eof && !c.busy)))) drop(i);
            }
            if (stopping_) {
                close_listener();
                if (active_ <= own_request_ || std::chrono::steady_clock::now() > stop_by_) break;
            }

            std::vector<pollfd> fds;
            std::vector<ConnPtr> polled;
            fds.push_back({wake_[0], POLLIN, 0});
            if (!stopping_) fds.push_back({listen_fd_, POLLIN, 0});
            std::size_t first = fds.size();
            for (const ConnPtr &c : conns) {
                if (c->busy) continue;
                fds.push_back({c->fd, POLLIN, 0});
                polled.push_back(c);
            }
            int n = net::poll(fds.data(), fds.size(), 1000);
            if (n < 0) continue;
            if (fds[0].revents & POLLIN) net::drain(wake_[0]);
            if (stopping_) continue;
            if (fds[1].revents & POLLIN) accept_all(conns);
            auto now = std::chrono::steady_clock::now();
            for (std::size_t k = 0; k < polled.size(); k++) {
                Conn &c = *polled[k];
                bool open = true;
                if (fds[first + k].revents & (POLLIN | POLLHUP | POLLERR)) {
                    open = read_some(c) && serve(polled[k]) && (!c.eof || c.busy);
                } else if (now - c.last > std::chrono::seconds(keep_alive_seconds)) {
                    open = false;
                }
                if (open) continue;
                std::size_t i = static_cast<std::size_t>(std::find(conns.begin(), conns.end(), polled[k]) - conns.begin());
                drop(i);
            }
        }
        std::lock_guard<std::mutex> lk(m_);
        ended_ = true; // workers that are still busy close their connections
        for (const ConnPtr &c : returned_) net::close(c->fd);
        returned_.clear();
        net::close(wake_[0]);
        net::close(wake_[1]);
    }

    void accept_all(std::vector<ConnPtr> &conns) {
        for (;;) {
            sockaddr_storage ss{};
            socklen_t len = sizeof ss;
            net::socket_t fd = net::accept(listen_fd_, reinterpret_cast<sockaddr *>(&ss), &len);
            if (fd == net::invalid) return;
            char host[INET6_ADDRSTRLEN] = "";
            if (ss.ss_family == AF_INET6) {
                auto *a = reinterpret_cast<sockaddr_in6 *>(&ss);
                if (IN6_IS_ADDR_V4MAPPED(&a->sin6_addr)) {
                    ::inet_ntop(AF_INET, &a->sin6_addr.s6_addr[12], host, sizeof host);
                } else {
                    ::inet_ntop(AF_INET6, &a->sin6_addr, host, sizeof host);
                }
            } else {
                ::inet_ntop(AF_INET, &reinterpret_cast<sockaddr_in *>(&ss)->sin_addr, host, sizeof host);
            }
            auto c = std::make_shared<Conn>();
            c->fd = fd;
            c->remote = host;
            c->last = std::chrono::steady_clock::now();
            conns.push_back(std::move(c));
        }
    }

    // False on a read error.
    bool read_some(Conn &c) const {
        char buf[16384];
        for (;;) {
            auto n = net::recv(c.fd, buf, sizeof buf);
            if (n > 0) {
                c.in.append(buf, static_cast<std::size_t>(n));
                c.last = std::chrono::steady_clock::now();
                if (c.in.size() > max_header + max_body + 64 * 1024) return true; // serve() rejects it
                continue;
            }
            if (n == 0) {
                c.eof = true;
                return true;
            }
            return net::would_block(net::last_error());
        }
    }

    static bool send_all(net::socket_t fd, const String &data) {
        std::size_t off = 0;
        while (off < data.size()) {
            auto n = net::send(fd, data.data() + off, data.size() - off);
            if (n > 0) {
                off += static_cast<std::size_t>(n);
            } else if (n < 0 && net::would_block(net::last_error())) {
                pollfd p{fd, POLLOUT, 0};
                if (net::poll(&p, 1, 10000) <= 0) return false;
            } else {
                return false;
            }
        }
        return true;
    }

    // Gives the next complete request in c.in, if there is one, to a worker.
    // The ones after it wait, as answers go out in order. False: close the
    // connection.
    bool serve(const ConnPtr &conn) {
        Conn &c = *conn;
        if (c.in.empty()) return true;
        std::size_t end = c.in.find("\r\n\r\n");
        if (end == String::npos) {
            if (c.in.size() > max_header) return reject(c, 400);
            return true;
        }
        if (end > max_header) return reject(c, 400);
        auto req = std::make_shared<http::detail::RequestData>();
        req->remote = c.remote;
        if (!parse_head(c.in.substr(0, end), *req)) return reject(c, 400);
        std::size_t pos = end + 4;
        const String *te = req->header("Transfer-Encoding");
        const String *cl = req->header("Content-Length");
        if (te && !http::detail::iequals(boot::detail::trim(*te), "chunked")) return reject(c, 501);
        if (te) {
            int r = dechunk(c.in, pos, req->body);
            if (r < 0) return reject(c, r == -2 ? 413 : 400);
            if (r == 0) return expect_more(c, *req);
        } else if (cl) {
            String t = boot::detail::trim(*cl);
            if (t.empty() || t.find_first_not_of("0123456789") != String::npos || t.size() > 12) return reject(c, 400);
            std::size_t n = static_cast<std::size_t>(std::stoull(t));
            if (n > max_body) return reject(c, 413);
            if (c.in.size() - pos < n) return expect_more(c, *req);
            req->body = c.in.substr(pos, n);
            pos += n;
        }
        c.in.erase(0, pos);
        c.sent_continue = false;
        req->number = ++requests_;
        const String *ctype = req->header("Content-Type");
        if (ctype && boot::detail::lower(*ctype).find("application/x-www-form-urlencoded") == 0) {
            req->add_params(req->body);
        }
        bool close = req->version == "HTTP/1.0";
        if (const String *connection = req->header("Connection")) {
            String v = boot::detail::lower(*connection);
            if (v.find("close") != String::npos) close = true;
            if (v.find("keep-alive") != String::npos) close = false;
        }
        c.busy = true;
        active_++;
        try {
            workers_->submit([this, conn, req, close] { handle(conn, req, close); });
        } catch (const std::exception &) { // no thread to be had
            c.busy = false;
            active_--;
            return reject(c, 503);
        }
        return true;
    }

    // On a worker's thread.
    void handle(const ConnPtr &conn, const std::shared_ptr<http::detail::RequestData> &req, bool close) {
        handling() = this;
        try {
            Response resp = handler_ ? handler_(req) : dispatch(routes_, req, errors_);
            close = close || stopping_;
            conn->keep = send_all(conn->fd, render(resp, req->method == "HEAD", close)) && !close;
        } catch (...) { // no memory
            conn->keep = false;
        }
        handling() = nullptr;
        conn->last = std::chrono::steady_clock::now();
        std::lock_guard<std::mutex> lk(m_);
        active_--;
        if (ended_) {
            net::close(conn->fd);
            return;
        }
        returned_.push_back(conn);
        net::wake(wake_[1]);
    }

    bool expect_more(Conn &c, const http::detail::RequestData &req) {
        const String *expect = req.header("Expect");
        if (expect && !c.sent_continue && http::detail::iequals(boot::detail::trim(*expect), "100-continue")) {
            c.sent_continue = true;
            return send_all(c.fd, "HTTP/1.1 100 Continue\r\n\r\n");
        }
        return true;
    }

    bool reject(Conn &c, Int status) {
        Response r;
        r.status = status;
        send_all(c.fd, render(r, false, true));
        return false;
    }

    static bool parse_head(const String &head, http::detail::RequestData &req) {
        std::size_t eol = head.find("\r\n");
        String line = head.substr(0, eol);
        std::size_t s1 = line.find(' '), s2 = line.rfind(' ');
        if (s1 == String::npos || s2 == s1) return false;
        req.method = line.substr(0, s1);
        String target = line.substr(s1 + 1, s2 - s1 - 1);
        req.version = line.substr(s2 + 1);
        if (req.method.empty() || req.version.compare(0, 5, "HTTP/") != 0) return false;
        for (char ch : req.method) {
            if (ch < 'A' || ch > 'Z') return false;
        }
        if (target.compare(0, 7, "http://") == 0) { // absolute-form
            std::size_t slash = target.find('/', 7);
            target = slash == String::npos ? "/" : target.substr(slash);
        }
        if (target.empty() || target[0] != '/') return false;
        std::size_t q = target.find('?');
        req.path = target.substr(0, q);
        if (q != String::npos) {
            req.has_query = true;
            req.query = target.substr(q + 1);
            req.add_params(req.query);
        }
        std::size_t pos = eol == String::npos ? head.size() : eol + 2;
        while (pos < head.size()) {
            std::size_t e = head.find("\r\n", pos);
            if (e == String::npos) e = head.size();
            String h = head.substr(pos, e - pos);
            std::size_t colon = h.find(':');
            if (colon == String::npos || colon == 0) return false;
            req.headers.emplace_back(h.substr(0, colon), boot::detail::trim(h.substr(colon + 1)));
            pos = e + 2;
        }
        return true;
    }

    // Decodes a chunked body starting at `pos`. 1: complete (pos moves past
    // it), 0: incomplete, -1: malformed, -2: too large.
    static int dechunk(const String &in, std::size_t &pos, String &body) {
        std::size_t p = pos;
        String out;
        for (;;) {
            std::size_t eol = in.find("\r\n", p);
            if (eol == String::npos) return 0;
            String size_text = in.substr(p, eol - p);
            std::size_t semi = size_text.find(';');
            size_text = boot::detail::trim(size_text.substr(0, semi));
            if (size_text.empty() || size_text.size() > 8 || size_text.find_first_not_of("0123456789abcdefABCDEF") != String::npos) {
                return -1;
            }
            std::size_t n = std::stoul(size_text, nullptr, 16);
            p = eol + 2;
            if (n == 0) {
                // trailers, up to an empty line
                for (;;) {
                    std::size_t e = in.find("\r\n", p);
                    if (e == String::npos) return 0;
                    bool empty = e == p;
                    p = e + 2;
                    if (empty) break;
                }
                body = std::move(out);
                pos = p;
                return 1;
            }
            if (out.size() + n > max_body) return -2;
            if (in.size() < p + n + 2) return 0;
            out.append(in, p, n);
            if (in.compare(p + n, 2, "\r\n") != 0) return -1;
            p += n + 2;
        }
    }

    static String http_date() {
        std::time_t now = std::time(nullptr);
        std::tm tm{};
        rt::utc_time(now, tm);
        static const char *const days[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
        static const char *const months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                             "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
        char buf[64];
        std::snprintf(buf, sizeof buf, "%s, %02d %s %04d %02d:%02d:%02d GMT", days[tm.tm_wday], tm.tm_mday,
                      months[tm.tm_mon], tm.tm_year + 1900, tm.tm_hour, tm.tm_min, tm.tm_sec);
        return buf;
    }

    static String render(const Response &r, bool head, bool close) {
        String out = "HTTP/1.1 " + rt::str(r.status) + " " + http::reason_phrase(r.status) + "\r\n";
        for (const auto &h : r.headers) out += h.first + ": " + h.second + "\r\n";
        bool no_body = r.status == 204 || r.status == 304 || (r.status >= 100 && r.status < 200);
        if (r.has_body && !no_body && !r.content_type.empty()) out += "Content-Type: " + r.content_type + "\r\n";
        if (!no_body) out += "Content-Length: " + rt::str(Int(r.has_body ? r.body.size() : 0)) + "\r\n";
        out += "Date: " + http_date() + "\r\n";
        if (close) {
            out += "Connection: close\r\n";
        } else {
            out += "Keep-Alive: timeout=" + rt::str(Int(keep_alive_seconds)) + "\r\nConnection: keep-alive\r\n";
        }
        out += "\r\n";
        if (r.has_body && !head && !no_body) out += r.body;
        return out;
    }

    std::vector<Route> routes_;
    Handler handler_;
    ErrorHandling errors_;
    net::socket_t listen_fd_ = net::invalid;
    net::socket_t wake_[2] = {net::invalid, net::invalid};
    Int port_ = 0;
    std::thread thread_;
    std::unique_ptr<Workers> workers_;
    std::uint64_t requests_ = 0;
    std::atomic<int> active_{0}; // requests that workers have
    std::atomic<bool> stopping_{false};
    std::chrono::steady_clock::time_point stop_by_{}; // these two are set before stopping_
    int own_request_ = 0;
    std::mutex m_;
    std::vector<ConnPtr> returned_; // by workers, to the server thread
    bool ended_ = false;            // the server thread has
};

} // namespace web
} // namespace coil
