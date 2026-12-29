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
#include <unordered_map>
#ifdef __linux__
#include <sys/epoll.h>
#endif
#include <cerrno>
#include <charconv>
#include <cstring>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

#include <coil/net/socket.hpp>
#include <coil/web/media_types.hpp>
#include <coil/web/multipart.hpp>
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
    static inline const Nullable<Int> PARTIAL_CONTENT = Int(206);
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
    static inline const Nullable<Int> REQUESTED_RANGE_NOT_SATISFIABLE = Int(416);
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
    case 206: return "Partial Content";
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
    case 408: return "Request Timeout";
    case 409: return "Conflict";
    case 410: return "Gone";
    case 411: return "Length Required";
    case 413: return "Payload Too Large";
    case 415: return "Unsupported Media Type";
    case 416: return "Requested Range Not Satisfiable";
    case 418: return "I'm a teapot";
    case 422: return "Unprocessable Entity";
    case 426: return "Upgrade Required";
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

    // A body that the server hasn't read yet: a multipart one or a large one,
    // which the filters run without.
    std::shared_ptr<web::detail::BodySource> unread;
    std::shared_ptr<const web::detail::UploadLimits> limits;
    bool multipart = false;
    std::vector<std::shared_ptr<web::detail::Upload>> uploads; // the parts of a multipart body
    std::exception_ptr body_error;                             // why it couldn't be read

    // Reads the body, if that is still to do. Throws RequestError or BodyAborted.
    void load() {
        if (body_error) std::rethrow_exception(body_error);
        if (!unread) return;
        std::shared_ptr<web::detail::BodySource> source = std::move(unread);
        unread.reset();
        try {
            if (multipart) {
                web::detail::MultipartParser(*source, *limits, *header("Content-Type")).parse(uploads, params);
                return;
            }
            char buf[16 * 1024];
            while (std::size_t n = source->read(buf, sizeof buf)) {
                body.append(buf, n);
                if (web::detail::over(body.size(), limits->max_form)) {
                    throw web::detail::RequestError(413, "HttpMessageNotReadableException", "Request body is too large");
                }
            }

            add_form_params();
        } catch (const web::detail::RequestError &) {
            body_error = std::current_exception();
            throw;
        } catch (const web::detail::BodyAborted &) {
            body_error = std::current_exception();
            throw;
        } catch (const std::bad_alloc &) {
            throw;
        } catch (const std::exception &e) { // the temporary files
            auto error = web::detail::RequestError(500, "MultipartException",
                                                   "Failed to parse multipart servlet request: " + String(e.what()));
            body_error = std::make_exception_ptr(error);
            throw error;
        }
    }
    // For getParameter() and the like, which answer without a body that fails;
    // the dispatcher reports why.
    void try_load() {
        try {
            load();
        } catch (const std::exception &) {
        } catch (const web::detail::BodyAborted &) {
        }
    }
    // The request has ended: its temporary files go.
    void release() {
        unread.reset();
        for (const auto &u : uploads) u->release();
    }
    void add_form_params() {
        const String *type = header("Content-Type");
        if (type && boot::detail::lower(*type).find("application/x-www-form-urlencoded") == 0) add_params(body);
    }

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

// IMF-fixdate, as in "Sun, 06 Nov 1994 08:49:37 GMT".
inline String http_date(std::time_t t) {
    std::tm tm{};
    rt::utc_time(t, tm);
    static const char *const days[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    static const char *const months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                         "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    char buf[64];
    std::snprintf(buf, sizeof buf, "%s, %02d %s %04d %02d:%02d:%02d GMT", days[tm.tm_wday], tm.tm_mday,
                  months[tm.tm_mon], tm.tm_year + 1900, tm.tm_hour, tm.tm_min, tm.tm_sec);
    return buf;
}

// The seconds since 1970 of an IMF-fixdate.
inline std::optional<Int> parse_http_date(const String &text) {
    static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    char month[4] = "";
    int d = 0, y = 0, h = 0, m = 0, sec = 0;
    if (std::sscanf(text.c_str(), "%*[^,], %d %3s %d %d:%d:%d GMT", &d, month, &y, &h, &m, &sec) != 6) return std::nullopt;
    const char *at = std::strstr(months, month);
    if (!at || std::strlen(month) != 3 || (at - months) % 3 || d < 1 || d > 31 || y < 1601 || y > 9999) return std::nullopt;
    return rt::tm::epoch_day(y, (at - months) / 3 + 1, d) * 86400 + h * 3600 + m * 60 + sec;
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
        d_->try_load();
        auto v = d_->param_values(rt::need(name, "getParameter() name is null"));
        return v.empty() ? Nullable<String>() : Nullable<String>(v[0]);
    }
    Nullable<util::List<String>> getParameterValues(const Nullable<String> &name) {
        d_->try_load();
        auto v = d_->param_values(rt::need(name, "getParameterValues() name is null"));
        return v.empty() ? Nullable<util::List<String>>() : detail::strings(v);
    }
    Nullable<util::List<String>> getParameterNames() {
        d_->try_load();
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
        if (!v) return Int(-1);
        if (!d_->unread && !d_->multipart) return static_cast<Int>(d_->body.size());
        return static_cast<Int>(std::strtoll(v->c_str(), nullptr, 10)); // not read
    }
    Nullable<String> getRemoteAddr() { return d_->remote; }
    // "" for a multipart body, whose parts are all that is kept of it.
    Nullable<String> getBody() {
        if (!d_->multipart) d_->try_load();
        return d_->body;
    }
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

    // The answer that RestClient lends to its exception (rt::pending_details).
    static Nullable<ResponseEntity> pending() {
        const auto *p = static_cast<const ResponseEntity *>(rt::pending_details());
        return p ? *p : ResponseEntity();
    }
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
    Nullable<ResponseEntity> eTag(const Nullable<String> &tag) {
        String t = rt::need(tag, "eTag() value is null");
        if (t.compare(0, 1, "\"") != 0 && t.compare(0, 3, "W/\"") != 0) t = "\"" + t + "\"";
        return with("ETag", t);
    }
    Nullable<ResponseEntity> lastModified(const Nullable<util::Instant> &when) {
        util::Instant i = rt::need(when, "lastModified() value is null");
        return with("Last-Modified", detail::http_date(static_cast<std::time_t>(i.getEpochSecond().unchecked())));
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
    ResponseEntity with(const char *name, const String &value) const {
        ResponseEntity r = *this;
        auto &h = r.headers_;
        h.erase(std::remove_if(h.begin(), h.end(), [&](const auto &p) { return detail::iequals(p.first, name); }), h.end());
        h.emplace_back(name, value);
        return r;
    }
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
    std::size_t at = String::npos; // where the value that didn't fit starts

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
    std::size_t at = String::npos; // offset in the document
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
        v.at = i_;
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

// A value as messages quote it: never a whole document (Jackson's 256).
inline String shown(const String &text) { return text.size() <= 256 ? text : text.substr(0, 256) + "..."; }

[[noreturn]] inline void json_mismatch(const char *type, const JsonValue &v) {
    String token = v.kind == JsonValue::ARRAY    ? "Array value (token `JsonToken.START_ARRAY`)"
                   : v.kind == JsonValue::OBJECT ? "Object value (token `JsonToken.START_OBJECT`)"
                   : v.kind == JsonValue::STRING ? "String \"" + shown(v.text) + "\""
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
                throw JsonError("Numeric value (" + shown(text) + ") out of range of `Int`");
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
            throw JsonError("Cannot deserialize value of type `Boolean` from String \"" + shown(text) +
                            "\": only \"true\" or \"false\" recognized");
        }
    }
    try {
        boot::detail::convert(text, out);
    } catch (const Panic &) {
        throw JsonError(String("Cannot deserialize value of type `") + json_type((T *)nullptr) + "` from " +
                        (v.kind == JsonValue::STRING ? "String \"" + shown(text) + "\"" : String(v.kind_name()) + " value " + shown(text)) +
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
            throw JsonError(String("Cannot deserialize value of type `") + type + "` from String \"" + shown(v.text) +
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
// coil.json's JsonNode, ObjectNode and ArrayNode (<coil/json/mapper.hpp>): the value itself.
template <class T, class = void>
struct is_json_tree : std::false_type {};
template <class T>
struct is_json_tree<T, std::void_t<decltype(T::coil_tree(std::declval<const JsonValue &>()))>> : std::true_type {};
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
    } else if constexpr (detail::is_json_tree<T>::value) {
        out = T::coil_tree(v);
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
                        "` from String \"" + detail::shown(v.text) + "\": not one of the values accepted for Enum class");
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
    if constexpr (!detail::is_json_tree<T>::value) { // a tree keeps a JSON null
        if (v.kind == JsonValue::NUL) {
            out = null;
            return;
        }
    }
    try {
        read_into(v, out);
    } catch (JsonError &e) {
        if (e.at == String::npos) e.at = v.at;
        throw;
    }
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

// A request that a handler cannot be called for (400, unless said otherwise):
// Spring's DefaultHandlerExceptionResolver logs "Resolved [<type>: <message>]".
struct BadRequest : detail::RequestError {
    BadRequest(const String &type, const String &msg, Int status_ = 400) : RequestError(status_, type, msg) {}
    // Arguments that aren't valid.
    BadRequest(const String &type, const String &msg, validation::Errors e)
        : RequestError(400, type, msg), errors(std::make_shared<const validation::Errors>(std::move(e))) {}
    std::shared_ptr<const validation::Errors> errors;
    const void *details() const override { return errors.get(); }
};

// Spring's StreamingResponseBody: writes a response body on the worker's
// thread, after the filters. A lambda can be one.
class StreamingResponseBody : public virtual Poly {
public:
    virtual void writeTo(Nullable<io::OutputStream> out) = 0;
    StreamingResponseBody *coil_clone() const override = 0;
};

} // namespace web

template <>
struct is_poly<web::StreamingResponseBody> : std::true_type {};

namespace web {

template <class L>
class StreamingResponseBody_coil_fn final : public rt::LambdaBase<StreamingResponseBody> {
public:
    StreamingResponseBody_coil_fn(const char *owner, L f) : rt::LambdaBase<StreamingResponseBody>(owner), f_(std::move(f)) {}
    void writeTo(Nullable<io::OutputStream> out) override { f_(std::move(out)); }
    StreamingResponseBody_coil_fn *coil_clone() const override { return new StreamingResponseBody_coil_fn(*this); }

private:
    L f_;
};
template <class L>
StreamingResponseBody_coil_fn<L> StreamingResponseBody_coil_lambda(const char *owner, L f) {
    return StreamingResponseBody_coil_fn<L>(owner, std::move(f));
}

struct Response;

// A body that is sent once the handler has returned: a Resource's content, or
// what a StreamingResponseBody writes.
struct Payload {
    std::shared_ptr<io::detail::File> file; // a FileSystemResource's: sent by the server thread
    std::shared_ptr<io::Source> source;     // another Resource's: copied by the worker
    std::uint64_t length = 0;               // of those two
    std::function<void(Nullable<io::OutputStream>)> stream;
    std::vector<std::pair<String, String>> entity_headers; // left out of an error response
    // The error response for an exception from `stream`; call it inside catch (...).
    std::function<void(Response &)> failed;
};

namespace detail {

// What the server offers a connection that has switched protocols. It outlives
// the server when a session is kept after it.
class Upgraded;
class UpgradeHost {
public:
    virtual ~UpgradeHost() = default;
    virtual void changed(std::shared_ptr<Upgraded> connection) = 0; // any thread: update() it
    virtual bool run(std::function<void()> job) = 0;                // on a worker; false: not run
};

// A connection after "101 Switching Protocols" (<coil/web/websocket.hpp>). The
// server thread calls these; the object owns the socket from start() on.
class Upgraded : public std::enable_shared_from_this<Upgraded> {
public:
    virtual ~Upgraded() = default;
    virtual void start(net::socket_t fd, String input, std::shared_ptr<UpgradeHost> host) = 0;
    // Reads, writes and checks timeouts: what to poll the socket for next, or
    // -1 once it is closed.
    virtual int update(short revents, std::chrono::steady_clock::time_point now) = 0;
    virtual void going_away() = 0; // the server is stopping
    virtual void abort() = 0;      // close now
    net::socket_t fd = net::invalid;
    std::ptrdiff_t index = -1, slot = -1; // the server's: among all, and in the poll set
};

} // namespace detail

struct Response {
    Int status = 200;
    std::vector<std::pair<String, String>> headers; // Content-Type comes from content_type
    String content_type;                            // "" when there is no body
    String body;
    bool has_body = false;
    std::shared_ptr<Payload> payload; // in place of `body`
    std::shared_ptr<detail::Upgraded> upgrade; // with status 101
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
        req_->try_load();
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
        req_->try_load();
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
        req_->try_load();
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

    // @RequestParam MultipartFile, @RequestPart: the parts of a multipart body.
    Nullable<MultipartFile> part_file(const char *name, bool required) {
        for (const auto &u : req_->uploads) {
            if (u->is_file && u->name == name) return MultipartFile(u);
        }
        missing_part(name, required);
        return null;
    }
    Nullable<util::List<MultipartFile>> part_files(const char *name, bool required) {
        util::List<MultipartFile> files;
        bool any = false;
        for (const auto &u : req_->uploads) {
            if (!u->is_file || u->name != name) continue;
            files.add(Nullable<MultipartFile>(MultipartFile(u)));
            any = true;
        }
        if (any) return files;
        missing_part(name, required);
        return null;
    }
    // A part as text: a form field's value, or a file's content.
    Nullable<String> part_text(const char *name, bool required) {
        for (const auto &u : req_->uploads) {
            if (u->name != name) continue;
            if (u->size > 0 && detail::over(u->size, req_->limits->max_form)) detail::too_large();
            String text(static_cast<std::size_t>(u->size), '\0');
            std::size_t at = 0;
            while (at < text.size()) {
                std::size_t n = u->read_at(at, &text[at], text.size() - at);
                if (!n) break;
                at += n;
            }
            return text;
        }
        missing_part(name, required);
        return null;
    }
    // @RequestPart of any other type: the part as JSON.
    template <class T>
    Nullable<T> part_json(const char *name, bool required) {
        Nullable<String> text = part_text(name, required);
        if (text.is_null()) return null;
        Nullable<T> out;
        if (!text.unchecked().empty()) read_json(text.unchecked(), out);
        if (out.is_null() && required) {
            throw BadRequest("HttpMessageNotReadableException", "Required request body is missing");
        }
        return out;
    }

    Nullable<String> body(bool required) {
        req_->try_load();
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
        read_json(text.unchecked(), out);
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
        std::vector<std::pair<String, String>> own;
        for (const auto &h : e.coil_headers()) {
            if (http::detail::iequals(h.first, "Content-Type")) {
                entity_type_ = h.second;
            } else {
                own.push_back(h);
            }
        }
        response.headers.insert(response.headers.end(), own.begin(), own.end());
        body_of(e.coil_body());
        if (response.payload) response.payload->entity_headers = std::move(own);
        else if (!entity_type_.empty() && response.has_body) response.content_type = entity_type_;
    }

    template <class T>
    void reply(const Nullable<T> &v) {
        body_of(v);
    }

    Response response;

private:
    template <class T>
    static void read_json(const String &text, Nullable<T> &out) {
        try {
            JsonValue v = JsonParser(text).parse();
            read(v, out);
        } catch (const JsonError &e) {
            throw BadRequest("HttpMessageNotReadableException", String("JSON parse error: ") + e.message());
        }
    }

    void missing_part(const char *name, bool required) const {
        if (!required) return;
        if (!req_->multipart) throw BadRequest("MultipartException", "Current request is not a multipart request", 500);
        throw BadRequest("MissingServletRequestPartException", String("Required part '") + name + "' is not present.");
    }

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
        ObjView held = v.unchecked().view();
        if (const String *s = held.as<String>()) {
            text(*s);
        } else if (const io::Resource *r = held.as<io::Resource>()) {
            resource(const_cast<io::Resource &>(*r));
        } else if (held.as<StreamingResponseBody>()) {
            auto keep = std::make_shared<Any>(v.unchecked());
            stream([keep](Nullable<io::OutputStream> out) {
                const_cast<StreamingResponseBody &>(*keep->view().as<StreamingResponseBody>()).writeTo(std::move(out));
            });
        } else {
            json_of(v.unchecked());
        }
    }

    template <class T>
    void body_of(const Nullable<T> &v) {
        if (v.is_null()) return;
        if constexpr (std::is_base_of_v<io::Resource, T>) {
            resource(const_cast<T &>(v.unchecked()));
        } else if constexpr (std::is_base_of_v<StreamingResponseBody, T>) {
            auto keep = std::make_shared<Nullable<T>>(v);
            stream([keep](Nullable<io::OutputStream> out) { keep->get("body").writeTo(std::move(out)); });
        } else {
            json_of(v.unchecked());
        }
    }

    // What is wrong with the resource is thrown here, before anything is sent.
    void resource(io::Resource &resource) {
        auto p = std::make_shared<Payload>();
        if (auto *file = dynamic_cast<io::FileSystemResource *>(&resource)) {
            p->file = file->coil_open();
            p->length = p->file->size();
        } else {
            Int length = rt::need(resource.contentLength(), "contentLength() is null");
            if (length < 0) throw Panic("IllegalStateException: contentLength() of a Resource must not be negative");
            p->length = static_cast<std::uint64_t>(length);
            Nullable<io::InputStream> in = resource.getInputStream();
            p->source = in.get("getInputStream()").coil_source();
        }
        Nullable<String> name = resource.getFilename();
        payload(std::move(p), name.is_null() ? "application/octet-stream" : media_type_for(name.unchecked()));
    }
    void stream(std::function<void(Nullable<io::OutputStream>)> writer) {
        auto p = std::make_shared<Payload>();
        p->stream = std::move(writer);
        payload(std::move(p), "");
    }
    void payload(std::shared_ptr<Payload> p, const char *type) {
        response.has_body = true;
        response.body.clear();
        response.content_type = produces_ ? String(produces_) : !entity_type_.empty() ? entity_type_ : String(type);
        response.payload = std::move(p);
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
    String entity_type_; // a ResponseEntity's Content-Type header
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
    // WebMvcConfigurer.addResourceHandlers, here as dispatch() has this.
    std::shared_ptr<const ResourceHandlers> resources;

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
    // For specificity, as Spring's PathPattern comparator has it: the length
    // with each variable counted as one character, and the pattern that way.
    std::size_t length = 0;
    String shape;
    bool websocket = false; // a WebSocket handshake: a path pattern, without CORS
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
            std::move(cors), std::move(errors), 0, String()};
    for (std::size_t i = 0; i < pattern.size(); i++) {
        r.shape += pattern[i];
        if (pattern[i] != '{') continue;
        r.variables++;
        i = pattern.find('}', i);
    }
    r.length = r.shape.size();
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

// One segment against literal text and {name} variables, each of one or more
// characters (sema has checked that text separates them). As Spring's greedy
// regex would, each takes as much as it can: the literals are searched from the
// right, which never has to go back over a choice.
inline bool match_segment(const String &pat, const String &text, std::vector<std::pair<String, String>> &vars) {
    std::size_t open = pat.find('{'), close = pat.rfind('}');
    if (open == String::npos) return pat == text;
    std::size_t tail = pat.size() - close - 1;
    if (text.size() <= open + tail || text.compare(0, open, pat, 0, open) != 0 ||
        text.compare(text.size() - tail, tail, pat, close + 1, tail) != 0) {
        return false;
    }
    std::size_t end = text.size() - tail, first = vars.size();
    for (;;) {
        std::size_t brace = pat.rfind('{', close);
        String name = pat.substr(brace + 1, close - brace - 1);
        if (brace == open) {
            vars.emplace_back(std::move(name), text.substr(open, end - open));
            break;
        }
        std::size_t before = pat.rfind('}', brace), len = brace - before - 1;
        // Room for a character of each of the two variables around the literal.
        if (end < open + 2 + len) return false;
        std::size_t at = text.rfind(pat.substr(before + 1, len), end - 1 - len);
        if (at == String::npos || at <= open) return false;
        vars.emplace_back(std::move(name), text.substr(at + len, end - at - len));
        end = at;
        close = before;
    }
    std::reverse(vars.begin() + static_cast<std::ptrdiff_t>(first), vars.end());
    return true;
}

inline bool match(const Route &route, const std::vector<String> &segs, std::vector<std::pair<String, String>> &vars) {
    if (route.websocket) {
        String path;
        for (const String &s : segs) path += "/" + s;
        vars.clear();
        return path_matches(route.pattern, path);
    }
    if (route.segments.size() != segs.size()) return false;
    vars.clear();
    for (std::size_t i = 0; i < segs.size(); i++) {
        const String &p = route.segments[i];
        String text = http::detail::url_decode(segs[i], false);
        // A variable never holds a '/', even one sent as %2F.
        if (p.find('{') != String::npos && text.find('/') != String::npos) return false;
        if (!match_segment(p, text, vars)) return false;
    }
    return true;
}

inline bool allows(const Route &r, const String &method) {
    return !r.method || method == r.method || (method == "HEAD" && String(r.method) == "GET");
}

// Fewer variables, then the longer pattern, then an explicit method (Spring's
// order). The last comparison keeps declaration order out of it: of two equal
// patterns, the one with literal text earlier wins.
inline bool more_specific(const Route &a, const Route &b) {
    if (a.variables != b.variables) return a.variables < b.variables;
    if (a.length != b.length) return a.length > b.length;
    if (!a.method != !b.method) return a.method != nullptr;
    return a.shape < b.shape;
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
        const Route *b = l.best;
        if (!b || detail::more_specific(r, *b)) {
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

// Spring's ResourceHttpRequestHandler: the file of a static folder, which the
// server thread sends. False if there is none; `resp` then stays as it is.
inline bool static_resource(const ResourceHandlers::Found &found, const http::detail::RequestData &req, Response &resp) {
    std::shared_ptr<io::detail::File> file;
    std::uint64_t length = 0;
    String path;
    Int modified = 0;
    for (const String &location : found.mapping->locations) {
        path = resources::find_file(location, found.rest);
        if (path.empty()) continue;
        try {
            modified = io::detail::info(path).seconds;
            file = std::make_shared<io::detail::File>(path, io::detail::File::Read);
            length = file->size();
            break;
        } catch (const std::exception &) { // one that can't be read is not there
            file = nullptr;
        }
    }
    if (!file) return false;
    bool head_or_get = req.method == "GET" || req.method == "HEAD";
    if (req.method == "OPTIONS") {
        resp.headers.emplace_back("Allow", "GET,HEAD,OPTIONS");
        return true;
    }
    if (!head_or_get) {
        resp.headers.emplace_back("Allow", "GET,HEAD");
        return true;
    }
    resp.headers.emplace_back("Last-Modified", http::detail::http_date(static_cast<std::time_t>(modified)));
    if (const std::optional<Int> &cache = found.mapping->cache_period) {
        if (*cache > 0) resp.headers.emplace_back("Cache-Control", "max-age=" + rt::str(*cache));
        else if (*cache == 0) resp.headers.emplace_back("Cache-Control", "no-store");
    }
    resp.has_body = true;
    resp.content_type = media_type_for(path);
    resp.payload = std::make_shared<Payload>();
    resp.payload->file = std::move(file);
    resp.payload->length = length;
    return true;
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
    // A static folder, where no controller has the path.
    ResourceHandlers::Found resource;
    if (!path_found && eh.resources) resource = eh.resources->find(req->path);
    // AbstractHandlerMapping: CORS for a handler that has a configuration, and every preflight.
    // Not for WebSocket handshakes, whose origin the handshake checks.
    if ((path_found && !(best && best->websocket) && (cors::is_preflight(*req) || (best && (best->cors || global)))) ||
        (resource.mapping && (cors::is_preflight(*req) || global))) {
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
        if (resource.mapping) {
            cors::Headers kept = resp.headers;
            if (!static_resource(resource, *req, resp)) {
                // Spring's NoResourceFoundException.
                String text = "No static resource " + req->path.substr(req->path.find_first_not_of('/') == String::npos
                                                                          ? req->path.size()
                                                                          : req->path.find_first_not_of('/')) + ".";
                if (!advised("NoResourceFoundException", text)) {
                    detail::resolver_log().warn("Resolved [NoResourceFoundException: {}]", text);
                    detail::error_response(resp, 404, req->path, message ? &text : nullptr);
                }
                resp.headers.insert(resp.headers.begin(), kept.begin(), kept.end());
            } else if (!resp.payload && req->method != "OPTIONS") {
                String text = "Request method '" + req->method + "' is not supported";
                if (!advised("HttpRequestMethodNotSupportedException", text)) {
                    detail::resolver_log().warn("Resolved [HttpRequestMethodNotSupportedException: {}]", text);
                    detail::error_response(resp, 405, req->path, message ? &text : nullptr);
                }
                resp.headers.insert(resp.headers.begin(), kept.begin(), kept.end());
                resp.headers.emplace_back("Allow", "GET,HEAD");
            }
            return resp;
        }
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
    // Spring's checkMultipart: the body, now that there is a handler for it.
    // Its errors are for the advice classes, as no handler method is at fault.
    try {
        req->load();
    } catch (const detail::RequestError &e) {
        if (!resolve_error(nullptr, eh, x, resp, false)) {
            detail::resolver_log().warn("Resolved [{}]", String(e.what()));
            String text = e.what();
            text = text.substr(std::min(text.size(), text.find(": ") + 2));
            detail::error_response(resp, e.status, req->path, message ? &text : nullptr);
        }
        resp.headers.insert(resp.headers.begin(), cors_headers.begin(), cors_headers.end());
        return resp;
    } catch (const detail::BodyAborted &e) {
        detail::error_response(resp, e.status, req->path);
        return resp;
    }
    try {
        best->invoke(x);
        resp = std::move(x.response);
        if (resp.payload && resp.payload->stream) {
            resp.payload->failed = [best, &eh, req, message](Response &out) {
                Exchange failed(req, {}, nullptr);
                failed.include_message = message;
                if (resolve_error(best, eh, failed, out, true)) return;
                try {
                    throw;
                } catch (const std::exception &e) {
                    String text = e.what();
                    detail::dispatcher_log().error("Request processing failed: {} [{} {}]", text, req->method, req->path);
                    std::size_t colon = text.find(": ");
                    text = colon == String::npos ? String() : text.substr(colon + 2);
                    detail::error_response(out, 500, req->path, message ? &text : nullptr);
                }
            };
        }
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
            detail::error_response(resp, e.status, req->path, message ? &text : nullptr, errors ? e.errors.get() : nullptr);
        }
    } catch (const detail::RequestError &e) { // a part that is too large to read
        if (!resolve_error(best, eh, x, resp, false)) {
            detail::resolver_log().warn("Resolved [{}]", String(e.what()));
            detail::error_response(resp, e.status, req->path);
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

// ---- Ranges and conditional requests ------------------------------------------

namespace detail {

inline const String *response_header(const Response &r, const char *name) {
    for (const auto &h : r.headers) {
        if (http::detail::iequals(h.first, name)) return &h.second;
    }
    return nullptr;
}

// If-None-Match's list against an ETag, comparing weakly.
inline bool etag_listed(const String &list, const String &tag) {
    auto opaque = [](const String &t) { return t.compare(0, 2, "W/") == 0 ? t.substr(2) : t; };
    for (std::size_t i = 0; i <= list.size();) {
        std::size_t comma = std::min(list.find(',', i), list.size());
        String one = boot::detail::trim(list.substr(i, comma - i));
        if (one == "*" || (!one.empty() && opaque(one) == opaque(tag))) return true;
        i = comma + 1;
    }
    return false;
}

inline bool range_number(const String &text, std::uint64_t &out) {
    auto r = std::from_chars(text.data(), text.data() + text.size(), out);
    return !text.empty() && r.ec == std::errc() && r.ptr == text.data() + text.size();
}

// The satisfiable ranges of a Range header within `size` bytes, first and last
// position of each. False where Spring answers 416: one that isn't well formed,
// or starts past the end.
inline bool parse_ranges(const String &value, std::uint64_t size,
                         std::vector<std::pair<std::uint64_t, std::uint64_t>> &out) {
    if (value.compare(0, 6, "bytes=") != 0) return false;
    for (std::size_t i = 6; i < value.size();) {
        std::size_t comma = std::min(value.find(',', i), value.size());
        String one = boot::detail::trim(value.substr(i, comma - i));
        i = comma + 1;
        if (one.empty()) continue;
        std::size_t dash = one.find('-');
        if (dash == String::npos) return false;
        std::uint64_t first = 0, last = size ? size - 1 : 0, n = 0;
        if (dash == 0) { // the last n bytes
            if (!range_number(one.substr(1), n)) return false;
            first = n < size ? size - n : 0;
            if (n == 0) return false;
        } else {
            if (!range_number(one.substr(0, dash), first)) return false;
            if (dash + 1 < one.size()) {
                if (!range_number(one.substr(dash + 1), n) || n < first) return false;
                last = std::min(last, n);
            }
        }
        if (first >= size) return false;
        out.emplace_back(first, last);
    }
    return true;
}

// Spring's checkNotModified, then its handling of Range for a Resource: may
// turn a 200 into a 304, 206 or 416. `from` and `length`: what to send.
inline void negotiate(const http::detail::RequestData &req, Response &r, std::uint64_t &from, std::uint64_t &length) {
    bool resource = !r.payload->stream;
    if (resource && !response_header(r, "Accept-Ranges")) r.headers.emplace_back("Accept-Ranges", "bytes");
    if (r.status != 200) return;
    const String *etag = response_header(r, "ETag"), *modified = response_header(r, "Last-Modified");
    if (req.method == "GET" || req.method == "HEAD") {
        bool fresh = false;
        if (const String *match = req.header("If-None-Match")) {
            fresh = etag && etag_listed(*match, *etag);
        } else if (const String *since = req.header("If-Modified-Since")) {
            if (modified) {
                std::optional<Int> a = http::detail::parse_http_date(*modified), b = http::detail::parse_http_date(*since);
                fresh = a && b && *a <= *b;
            }
        }
        if (fresh) {
            r.status = 304;
            return;
        }
    }
    const String *range = req.header("Range");
    if (!resource || !range) return;
    if (const String *given = req.header("If-Range")) {
        // A range of another version would be of no use: the whole of this one.
        bool tag = given->compare(0, 1, "\"") == 0 || given->compare(0, 2, "W/") == 0;
        const String *mine = tag ? etag : modified;
        if (!mine || *mine != *given || given->compare(0, 2, "W/") == 0) return;
    }
    std::vector<std::pair<std::uint64_t, std::uint64_t>> ranges;
    String size = rt::str(Int(length));
    if (!parse_ranges(*range, length, ranges)) {
        r.status = 416;
        r.content_type.clear();
        r.headers.emplace_back("Content-Range", "bytes */" + size);
        length = 0;
        return;
    }
    if (ranges.size() != 1) return; // several at once: the whole content
    r.status = 206;
    from = ranges[0].first;
    length = ranges[0].second - from + 1;
    r.headers.emplace_back("Content-Range", "bytes " + rt::str(Int(from)) + "-" + rt::str(Int(ranges[0].second)) + "/" + size);
}

} // namespace detail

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

    // Instead of bind(): answers on a socket that already listens (coil.ipc).
    // `held` is released when it is closed.
    void listen_on(net::socket_t fd, std::shared_ptr<void> held) {
        listen_fd_ = fd;
        held_ = std::move(held);
        if (!net::wake_pair(wake_)) {
            int err = net::last_error();
            close_listener();
            throw fail("Could not create a pipe: " + net::error_string(err));
        }
        net::set_cloexec(listen_fd_);
        net::set_nonblocking(listen_fd_);
    }

    Int port() const { return port_; }

    // Starts answering on the port that bind() took.
    // server.max-http-request-header-size: call it before start().
    void header_limit(std::size_t octets) { max_header = octets; }
    // The settings for request bodies: call it before start().
    void upload_limits(const detail::UploadLimits &limits) {
        limits_ = std::make_shared<const detail::UploadLimits>(limits);
    }
    void start(std::size_t max_threads) {
        // Reading a body keeps a worker: half of them at most, so that slow
        // uploads can't stop the requests without one.
        upload_slots_ = static_cast<int>(std::max<std::size_t>(1, max_threads / 2));
        workers_ = std::make_unique<Workers>(max_threads);
        host_ = std::make_shared<Host>(this, workers_.get(), wake_[1]);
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
        bool complete = active_ + host_->jobs <= own_request_ && !cut_off_;
        workers_->finish(own);
        host_->end();
        if (!log) return;
        if (complete) shutdown_log.info("Graceful shutdown complete");
        else shutdown_log.warn("Graceful shutdown aborted with one or more requests still active");
    }

private:
    static Panic fail(const String &msg) { return Panic("WebServerException: " + msg); }

    // What a connection has still to send, in order: `bytes`, then `left` more
    // from a file. The server thread sends it as the client accepts it.
    // WebSocket and SSE output can queue here too.
    struct Outgoing {
        String bytes;
        std::size_t sent = 0; // of `bytes`
        std::shared_ptr<io::detail::File> file;
        std::uint64_t left = 0;
    };

    // The server thread reads requests. While a worker handles one (busy), the
    // connection is the worker's. A body that filters run without (a multipart
    // or a large one) is read by the worker.
    struct Conn {
        net::socket_t fd;
        String in;
        String remote;
        bool sent_continue = false;
        std::shared_ptr<http::detail::RequestData> req; // whose body is being collected
        detail::BodyDecoder body;                        // of that one, or of what to discard
        std::shared_ptr<detail::Upgraded> upgrade; // set by the worker after a 101
        bool discard = false;   // the response is sent, but not all of the body has come
        bool unread = false;    // closing with input still coming: do it gently
        bool lingering = false; // the sending side is shut: what still comes is dropped
        std::uint64_t discarded = 0;
        std::chrono::steady_clock::time_point linger_until, linger_end;
        bool eof = false;  // the peer has closed its side
        bool busy = false;
        bool keep = true;  // set by the worker: false closes the connection
        std::deque<Outgoing> out;
        std::chrono::steady_clock::time_point last; // when bytes last came or went
    };
    using ConnPtr = std::shared_ptr<Conn>;
    using UpgradedPtr = std::shared_ptr<detail::Upgraded>;

    // What upgraded connections ask of the server thread and the workers.
    // What the upgraded connections are polled for. They may be many and idle,
    // and poll() looks at every descriptor at each wake-up: Linux keeps them in
    // an epoll set, which is polled as one descriptor.
    class Watched {
    public:
        Watched() {
#ifdef __linux__
            epoll_ = ::epoll_create1(EPOLL_CLOEXEC);
#endif
        }
        ~Watched() {
#ifdef __linux__
            if (epoll_ >= 0) ::close(epoll_);
#endif
        }
        Watched(const Watched &) = delete;
        Watched &operator=(const Watched &) = delete;

        // events: what to wait for; 0 or less: nothing.
        void set(const UpgradedPtr &u, int events) {
#ifdef __linux__
            if (epoll_ >= 0) {
                epoll_event e{};
                if (events <= 0) {
                    if (u->slot < 0) return;
                    int fd = static_cast<int>(u->slot);
                    ::epoll_ctl(epoll_, EPOLL_CTL_DEL, fd, &e); // fails if closed: then it has gone
                    by_fd_.erase(fd);
                    u->slot = -1;
                    return;
                }
                e.events = (events & POLLIN ? std::uint32_t(EPOLLIN) : 0) |
                           (events & POLLOUT ? std::uint32_t(EPOLLOUT) : 0);
                e.data.fd = static_cast<int>(u->fd);
                if (::epoll_ctl(epoll_, u->slot < 0 ? EPOLL_CTL_ADD : EPOLL_CTL_MOD, e.data.fd, &e) == 0) {
                    by_fd_[e.data.fd] = u;
                    u->slot = e.data.fd;
                }
                return;
            }
#endif
            if (events <= 0) {
                if (u->slot < 0) return;
                auto i = static_cast<std::size_t>(u->slot);
                list_[i] = std::move(list_.back());
                fds_[i] = fds_.back();
                list_.pop_back();
                fds_.pop_back();
                if (i < list_.size()) list_[i]->slot = static_cast<std::ptrdiff_t>(i);
                u->slot = -1;
            } else if (u->slot < 0) {
                u->slot = static_cast<std::ptrdiff_t>(list_.size());
                list_.push_back(u);
                fds_.push_back(pollfd{u->fd, static_cast<short>(events), 0});
            } else {
                fds_[static_cast<std::size_t>(u->slot)].events = static_cast<short>(events);
            }
        }

        // Adds the entries to a poll's, and afterwards says which have news.
        void add_to(std::vector<pollfd> &fds) {
            at_ = fds.size();
#ifdef __linux__
            if (epoll_ >= 0) {
                fds.push_back({epoll_, POLLIN, 0});
                return;
            }
#endif
            fds.insert(fds.end(), fds_.begin(), fds_.end());
        }
        void ready(const std::vector<pollfd> &fds, std::vector<std::pair<UpgradedPtr, short>> &out) const {
#ifdef __linux__
            if (epoll_ >= 0) {
                if (!fds[at_].revents) return;
                epoll_event events[256]; // the rest come with the next poll
                int n = ::epoll_wait(epoll_, events, 256, 0);
                for (int i = 0; i < n; i++) {
                    auto found = by_fd_.find(events[i].data.fd);
                    if (found == by_fd_.end()) continue;
                    std::uint32_t got = events[i].events;
                    int r = (got & EPOLLIN ? POLLIN : 0) | (got & EPOLLOUT ? POLLOUT : 0) |
                            (got & EPOLLHUP ? POLLHUP : 0) | (got & EPOLLERR ? POLLERR : 0);
                    out.emplace_back(found->second, static_cast<short>(r));
                }
                return;
            }
#endif
            for (std::size_t k = 0; k < list_.size(); k++) {
                auto got = fds[at_ + k].revents;
                if (got) out.emplace_back(list_[k], got);
            }
        }

    private:
        std::vector<UpgradedPtr> list_; // fds_[i] is list_[i]'s
        std::vector<pollfd> fds_;
        std::size_t at_ = 0;
#ifdef __linux__
        int epoll_ = -1;
        std::unordered_map<int, UpgradedPtr> by_fd_;
#endif
    };

    class Host final : public detail::UpgradeHost, public std::enable_shared_from_this<Host> {
    public:
        Host(const Server *server, Workers *workers, net::socket_t wake)
            : server_(server), workers_(workers), wake_(wake) {}

        void changed(UpgradedPtr u) override {
            std::lock_guard<std::mutex> lk(m_);
            if (!server_) return;
            dirty_.push_back(std::move(u));
            if (dirty_.size() == 1) net::wake(wake_);
        }
        bool run(std::function<void()> job) override {
            std::lock_guard<std::mutex> lk(m_);
            if (!workers_) return false;
            jobs++;
            auto self = shared_from_this();
            try {
                workers_->submit([self, job, server = server_] {
                    handling() = server;
                    job();
                    handling() = nullptr;
                    self->done();
                });
            } catch (const std::exception &) { // no thread to be had
                jobs--;
                return false;
            }
            return true;
        }
        std::vector<UpgradedPtr> take() {
            std::lock_guard<std::mutex> lk(m_);
            std::vector<UpgradedPtr> out;
            out.swap(dirty_);
            return out;
        }
        // The server thread has ended: the workers stay for jobs still to come.
        void detach() {
            std::lock_guard<std::mutex> lk(m_);
            server_ = nullptr;
            dirty_.clear();
        }
        void end() { // the Workers go
            std::lock_guard<std::mutex> lk(m_);
            workers_ = nullptr;
        }
        std::atomic<int> jobs{0};

    private:
        void done() {
            std::lock_guard<std::mutex> lk(m_);
            jobs--;
            if (server_ && server_->stopping_) net::wake(wake_);
        }
        std::mutex m_;
        const Server *server_;
        Workers *workers_;
        net::socket_t wake_;
        std::vector<UpgradedPtr> dirty_;
    };

    std::size_t max_header = 8 * 1024;
    static constexpr std::size_t buffered_body = 64 * 1024; // what the server thread reads before a worker has the rest
    static constexpr int queued_seconds = 60;               // how long an upload waits for a worker
    static constexpr int keep_alive_seconds = 60;
    static constexpr int send_timeout_seconds = 60; // a client that accepts nothing for this long is dropped
    static constexpr std::size_t stream_buffer = 8 * 1024;

    // The rest of a body, read by the worker that has the connection.
    class Incoming final : public detail::BodySource {
    public:
        Incoming(Server &server, ConnPtr conn, const detail::BodyDecoder &body, std::int64_t length, bool expects)
            : server_(server), conn_(std::move(conn)), body_(body), length_(length), expects_(expects) {}
        ~Incoming() override { release_slot(); }

        std::size_t read(char *buf, std::size_t n) override {
            Conn &c = *conn_;
            auto now = std::chrono::steady_clock::now();
            if (start_ == std::chrono::steady_clock::time_point()) start_ = heard_ = now;
            for (;;) {
                if (body_.done()) {
                    release_slot();
                    return 0;
                }
                if (!c.in.empty()) {
                    std::size_t used = 0, got = 0;
                    if (!body_.feed(c.in.data(), c.in.size(), used, buf, n, got)) {
                        broken_ = true;
                        detail::bad_multipart();
                    }
                    c.in.erase(0, used);
                    received_ += used;
                    if (got) return got;
                    continue;
                }
                if (expects_) { // only now is the body wanted
                    expects_ = false;
                    if (!send_all(c.fd, "HTTP/1.1 100 Continue\r\n\r\n")) abort(400);
                }
                char chunk[16 * 1024];
                auto got = net::recv(c.fd, chunk, sizeof chunk);
                now = std::chrono::steady_clock::now();
                if (got > 0) {
                    c.in.append(chunk, static_cast<std::size_t>(got));
                    heard_ = now;
                } else if (got == 0) {
                    c.eof = true;
                    abort(400);
                } else if (!net::would_block(net::last_error())) {
                    abort(400);
                } else {
                    pollfd p{c.fd, POLLIN, 0};
                    net::poll(&p, 1, 200);
                    now = std::chrono::steady_clock::now();
                }
                // Stalled, slower than 1 KB a second after the first minute, or
                // in the way of a shutdown.
                auto seconds = std::chrono::duration_cast<std::chrono::seconds>(now - start_).count();
                if (now - heard_ > std::chrono::milliseconds(server_.limits_->timeout_ms) ||
                    (seconds > 60 && received_ < static_cast<std::uint64_t>(seconds - 60) * 1024)) {
                    abort(408);
                }
                if (server_.stopping_ && now > server_.stop_by_) abort(503);
            }
        }
        std::int64_t length() const override { return length_; }

        bool done() const { return body_.done(); }
        const detail::BodyDecoder &decoder() const { return body_; }
        // Whether what is left can be read and dropped, to keep the connection.
        bool can_swallow() const {
            std::int64_t max = server_.limits_->max_swallow;
            // A client that waits for "100 Continue" may or may not send the body now.
            return !broken_ && !expects_ && !detail::over(body_.remaining(), max);
        }
        void take_slot() { slot_ = true; }
        void release_slot() {
            if (!slot_) return;
            slot_ = false;
            server_.uploading_--;
            net::wake(server_.wake_[1]);
        }

    private:
        [[noreturn]] void abort(Int status) {
            broken_ = true;
            throw detail::BodyAborted{status};
        }

        Server &server_;
        ConnPtr conn_;
        detail::BodyDecoder body_;
        std::int64_t length_;
        bool expects_, broken_ = false, slot_ = false;
        std::uint64_t received_ = 0;
        std::chrono::steady_clock::time_point start_{}, heard_{};
    };

    struct Job {
        ConnPtr conn;
        std::shared_ptr<http::detail::RequestData> req;
        std::shared_ptr<Incoming> incoming;
        bool close;
        std::chrono::steady_clock::time_point since;
    };

    // The server whose request the calling thread handles.
    static const Server *&handling() {
        static thread_local const Server *server = nullptr;
        return server;
    }

    void close_listener() {
        net::close(listen_fd_);
        listen_fd_ = net::invalid;
        held_.reset();
    }

    void loop() {
        std::vector<ConnPtr> conns;
        std::vector<UpgradedPtr> sockets; // the upgraded connections
        Watched watched;                  // those that wait for their client
        auto update = [&](UpgradedPtr u, short got, std::chrono::steady_clock::time_point now) {
            if (u->index < 0) return;
            int events = u->update(got, now);
            watched.set(u, events);
            if (events >= 0) return;
            auto i = static_cast<std::size_t>(u->index);
            sockets[i] = std::move(sockets.back());
            sockets.pop_back();
            if (i < sockets.size()) sockets[i]->index = static_cast<std::ptrdiff_t>(i);
            u->index = -1;
        };
        bool going_away = false;
        std::chrono::steady_clock::time_point swept{};
        auto drop = [&](std::size_t &i) {
            net::close(conns[i]->fd);
            conns.erase(conns.begin() + static_cast<std::ptrdiff_t>(i));
            i--;
        };
        // Closes a connection; one that may still be sending a body lingers.
        auto close_conn = [&](std::size_t &i) {
            Conn &c = *conns[i];
            if (!c.unread || c.lingering || stopping_) return drop(i);
            net::shutdown_send(c.fd);
            c.lingering = true;
            c.discarded = 0;
            c.in.clear();
            auto now = std::chrono::steady_clock::now();
            c.linger_until = now + std::chrono::seconds(30);
            c.linger_end = now + std::chrono::seconds(5);
        };
        for (;;) {
            std::vector<ConnPtr> returned;
            {
                std::lock_guard<std::mutex> lk(m_);
                returned.swap(returned_);
            }
            for (const ConnPtr &c : returned) c->busy = false;
            for (const ConnPtr &c : returned) {
                if (!c->upgrade) continue;
                UpgradedPtr u = std::move(c->upgrade);
                conns.erase(std::find(conns.begin(), conns.end(), c));
                u->index = static_cast<std::ptrdiff_t>(sockets.size());
                sockets.push_back(u);
                u->start(c->fd, std::move(c->in), host_);
                if (going_away) u->going_away();
                update(u, 0, std::chrono::steady_clock::now());
                c->fd = net::invalid;
            }
            returned.erase(std::remove_if(returned.begin(), returned.end(),
                                          [](const ConnPtr &c) { return c->fd == net::invalid; }),
                           returned.end());
            start_waiting();
            for (std::size_t i = 0; i < conns.size(); i++) {
                Conn &c = *conns[i];
                if (c.busy || !c.out.empty()) continue;
                if (c.lingering && !stopping_) continue;
                bool back = std::find(returned.begin(), returned.end(), conns[i]) != returned.end();
                if (stopping_ || (back && (!c.keep || !serve(conns[i]) || (c.eof && !c.busy)))) close_conn(i);
            }
            auto time = std::chrono::steady_clock::now();
            for (UpgradedPtr &u : host_->take()) update(u, 0, time);
            bool sweep = time - swept >= std::chrono::seconds(1); // for their timeouts
            if (stopping_ && !going_away) {
                going_away = sweep = true;
                for (const UpgradedPtr &u : sockets) u->going_away();
            }
            if (sweep) {
                swept = time;
                for (const UpgradedPtr &u : std::vector<UpgradedPtr>(sockets)) update(u, 0, time);
            }

            if (stopping_) {
                close_listener();
                bool sending = std::any_of(conns.begin(), conns.end(),
                                           [](const ConnPtr &c) { return !c->busy && !c->out.empty(); });
                bool late = std::chrono::steady_clock::now() > stop_by_;
                std::lock_guard<std::mutex> lk(m_);
                bool idle = active_ + host_->jobs <= own_request_ && sockets.empty();
                if (late || (idle && returned_.empty() && !sending)) {
                    cut_off_ = sending || !sockets.empty();
                    break;
                }
            }

            std::vector<pollfd> fds;
            std::vector<ConnPtr> polled;
            fds.push_back({wake_[0], POLLIN, 0});
            bool listening = !stopping_;
            if (listening) fds.push_back({listen_fd_, POLLIN, 0});
            std::size_t first = fds.size();
            for (const ConnPtr &c : conns) {
                if (c->busy) continue;
                int events = c->out.empty() ? POLLIN : POLLOUT;
                // A body to discard is read while the answer goes out, or a
                // client that sends it all first would never read the answer.
                if (c->discard) events |= POLLIN;
                if (c->lingering && detail::over(c->discarded, limits_->max_swallow)) events = 0;
                fds.push_back({c->fd, static_cast<short>(events), 0});
                polled.push_back(c);
            }
            watched.add_to(fds);
            int n = net::poll(fds.data(), fds.size(), stopping_ ? 200 : 1000);
            if (n < 0) continue;
            if (fds[0].revents & POLLIN) net::drain(wake_[0]);
            std::vector<std::pair<UpgradedPtr, short>> ready;
            watched.ready(fds, ready);
            if (listening && !stopping_ && (fds[1].revents & POLLIN)) accept_all(conns);
            auto now = std::chrono::steady_clock::now();
            for (std::size_t k = 0; k < polled.size(); k++) {
                Conn &c = *polled[k];
                auto got = fds[first + k].revents;
                bool open = true;
                if (c.lingering) {
                    open = read_lingering(c, got != 0, now);
                } else if (!c.out.empty()) {
                    if (c.discard && (got & POLLIN)) open = read_some(c) && discard(c);
                    // One piece for each connection in turn.
                    if (open && (got & (POLLOUT | POLLHUP | POLLERR))) {
                        open = send_piece(c) && (!c.out.empty() || sent(polled[k]));
                    } else if (now - c.last > std::chrono::seconds(send_timeout_seconds)) {
                        open = false;
                    }
                } else if (stopping_) {
                    continue;
                } else if (got & (POLLIN | POLLHUP | POLLERR)) {
                    open = read_some(c) && serve(polled[k]) && (!c.eof || c.busy);
                } else if (now - c.last > std::chrono::seconds(keep_alive_seconds)) {
                    open = false;
                }
                if (open) continue;
                std::size_t i = static_cast<std::size_t>(std::find(conns.begin(), conns.end(), polled[k]) - conns.begin());
                if (c.lingering) drop(i);
                else close_conn(i);
            }
            for (const auto &r : ready) update(r.first, r.second, now);
        }
        for (const UpgradedPtr &u : sockets) u->abort();
        host_->detach();
        for (const Job &job : waiting_) net::close(job.conn->fd);
        for (const Job &job : waiting_) conns.erase(std::remove(conns.begin(), conns.end(), job.conn), conns.end());
        waiting_.clear();
        std::lock_guard<std::mutex> lk(m_);
        ended_ = true; // workers that are still busy close their connections
        for (const ConnPtr &c : conns) {
            if (!c->busy) net::close(c->fd); // a transfer that took too long
        }
        for (const ConnPtr &c : returned_) net::close(c->fd);
        returned_.clear();
        net::close(wake_[0]);
        net::close(wake_[1]);
    }

    // The queue has been sent: what comes next. False: close the connection.
    bool sent(const ConnPtr &c) {
        return c->keep && !stopping_ && serve(c) && (!c->eof || c->busy);
    }

    // Reads and drops what a lingering connection still sends: up to
    // max-swallow-size, then it gets a moment to read the response. False: done.
    bool read_lingering(Conn &c, bool readable, std::chrono::steady_clock::time_point now) const {
        if (!readable) return now <= c.linger_end;
        if (detail::over(c.discarded, limits_->max_swallow)) return false;
        char buf[16384];
        for (int i = 0; i < 16; i++) {
            auto n = net::recv(c.fd, buf, sizeof buf);
            if (n == 0 || (n < 0 && !net::would_block(net::last_error()))) return false;
            if (n < 0) break;
            c.discarded += static_cast<std::uint64_t>(n);
            if (detail::over(c.discarded, limits_->max_swallow)) break;
        }
        auto more = std::chrono::seconds(detail::over(c.discarded, limits_->max_swallow) ? 2 : 5);
        c.linger_end = std::min(now + more, c.linger_until);
        return now <= c.linger_until;
    }

    // Drops what c.in holds of a body that isn't wanted. False: close.
    bool discard(Conn &c) const {
        char buf[16384];
        std::size_t used = 0, got = 0;
        while (c.discard && !c.in.empty()) {
            if (!c.body.feed(c.in.data(), c.in.size(), used, buf, sizeof buf, got)) return false;
            c.in.erase(0, used);
            c.discarded += got;
            if (c.body.done()) {
                c.discard = false;
            } else if (detail::over(c.discarded, limits_->max_swallow)) {
                c.unread = true;
                return false;
            }
        }
        return true;
    }

    // Gives uploads that wait to workers, as others finish theirs.
    void start_waiting() {
        while (!waiting_.empty()) {
            Job &job = waiting_.front();
            bool late = std::chrono::steady_clock::now() - job.since > std::chrono::seconds(queued_seconds);
            if (!stopping_ && !late && uploading_ >= upload_slots_) return;
            Job next = std::move(job);
            waiting_.pop_front();
            if (stopping_ || late) {
                refuse(next.conn, 503);
            } else {
                uploading_++;
                next.incoming->take_slot();
                if (!start_job(next)) refuse(next.conn, 503);
            }
        }
    }
    // Answers a connection that was to go to a worker.
    void refuse(const ConnPtr &c, Int status) {
        reject(*c, status);
        c->busy = false;
        c->keep = false;
        std::lock_guard<std::mutex> lk(m_);
        returned_.push_back(c);
        net::wake(wake_[1]);
    }

    // Reads the next piece of a file into `o.bytes`. False: it has shrunk.
    static bool fill(Outgoing &o) {
        if (!o.left) return true;
        std::size_t at = o.bytes.size();
        std::size_t want = static_cast<std::size_t>(std::min<std::uint64_t>(io::detail::chunk, o.left));
        o.bytes.resize(at + want);
        std::size_t got = o.file->read(&o.bytes[at], want);
        o.bytes.resize(at + got);
        o.left -= got;
        return got > 0;
    }

    // Sends what the socket takes of the front of the queue. False: give up.
    static bool send_piece(Conn &c) {
        Outgoing &o = c.out.front();
        if (o.sent == o.bytes.size()) {
            o.bytes.clear();
            o.sent = 0;
            try {
                if (!fill(o)) return false;
            } catch (const std::exception &) {
                return false;
            }
        }
        if (o.sent < o.bytes.size()) {
            auto n = net::send(c.fd, o.bytes.data() + o.sent, o.bytes.size() - o.sent);
            if (n > 0) {
                o.sent += static_cast<std::size_t>(n);
                c.last = std::chrono::steady_clock::now();
            } else if (n == 0 || !net::would_block(net::last_error())) {
                return false;
            }
        }
        if (o.sent == o.bytes.size() && !o.left) c.out.pop_front();
        return true;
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
            } else if (ss.ss_family == AF_INET) { // a local socket has no address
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
                if (c.in.size() > max_header + buffered_body) return true; // serve() takes it first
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
        if (c.discard && !discard(c)) return false;
        if (c.discard || (c.in.empty() && !c.req)) return true;
        if (!c.req) {
            std::size_t end = c.in.find("\r\n\r\n");
            if (end == String::npos) {
                if (c.in.size() > max_header) return reject(c, 400);
                return true;
            }
            if (end > max_header) return reject(c, 400);
            auto req = std::make_shared<http::detail::RequestData>();
            req->remote = c.remote;
            req->limits = limits_;
            if (!parse_head(c.in.substr(0, end), *req)) return reject(c, 400);
            c.in.erase(0, end + 4);
            // Ambiguous framing is how requests are smuggled past a proxy.
            const String *te = nullptr, *cl = nullptr;
            for (const auto &h : req->headers) {
                if (http::detail::iequals(h.first, "Transfer-Encoding")) {
                    if (te) return reject(c, 400);
                    te = &h.second;
                } else if (http::detail::iequals(h.first, "Content-Length")) {
                    if (cl && *cl != h.second) return reject(c, 400);
                    cl = &h.second;
                }
            }
            if (te && cl) return reject(c, 400);
            if (te && !http::detail::iequals(boot::detail::trim(*te), "chunked")) return reject(c, 501);
            std::uint64_t n = 0;
            if (cl) {
                String t = boot::detail::trim(*cl);
                if (t.empty() || t.find_first_not_of("0123456789") != String::npos || t.size() > 18) return reject(c, 400);
                n = std::stoull(t);
            }
            const String *type = req->header("Content-Type");
            req->multipart = type && boot::detail::lower(*type).find("multipart/form-data") == 0;
            c.body = te ? detail::BodyDecoder::chunked() : detail::BodyDecoder::sized(n);
            if (c.body.done()) return submit(conn, std::move(req), false);
            if (req->multipart) return submit(conn, std::move(req), true);
            if (detail::over(n, limits_->max_form)) return reject(c, 413);
            if (n > buffered_body) return submit(conn, std::move(req), true);
            c.req = std::move(req);
        }
        // A small body is read here, without a worker.
        http::detail::RequestData &req = *c.req;
        char buf[16384];
        std::size_t used = 0, got = 0;
        while (!c.in.empty() && !c.body.done() && req.body.size() <= buffered_body) {
            if (!c.body.feed(c.in.data(), c.in.size(), used, buf, sizeof buf, got)) return reject(c, 400);
            c.in.erase(0, used);
            req.body.append(buf, got);
            if (detail::over(c.body.announced(), limits_->max_form)) return reject(c, 413);
        }
        if (c.body.done()) return submit(conn, std::move(c.req), false);
        if (req.body.size() > buffered_body) return submit(conn, std::move(c.req), true); // many chunks
        return expect_more(c, req);
    }

    // Gives a request to a worker; `lazy`: with the rest of its body to read.
    bool submit(const ConnPtr &conn, std::shared_ptr<http::detail::RequestData> req, bool lazy) {
        Conn &c = *conn;
        c.req.reset();
        bool expects = !c.sent_continue && wants_continue(*req);
        c.sent_continue = false;
        req->number = ++requests_;
        bool close = req->version == "HTTP/1.0";
        if (const String *connection = req->header("Connection")) {
            String v = boot::detail::lower(*connection);
            if (v.find("close") != String::npos) close = true;
            if (v.find("keep-alive") != String::npos) close = false;
        }
        Job job{conn, req, nullptr, close, std::chrono::steady_clock::now()};
        if (lazy) {
            std::int64_t length = c.body.is_chunked() ? -1 : static_cast<std::int64_t>(c.body.remaining());
            job.incoming = std::make_shared<Incoming>(*this, conn, c.body, length, expects);
            req->unread = job.incoming;
        } else {
            req->add_form_params();
        }
        c.busy = true;
        // All here already: reading it keeps no worker waiting.
        bool waits = lazy && (c.body.is_chunked() || c.in.size() < c.body.remaining());
        if (waits) {
            if (uploading_ >= upload_slots_ || !waiting_.empty()) {
                waiting_.push_back(std::move(job));
                return true;
            }
            uploading_++;
            job.incoming->take_slot();
        }
        if (start_job(job)) return true;
        c.busy = false;
        return reject(c, 503);
    }

    bool start_job(const Job &job) {
        active_++;
        try {
            workers_->submit([this, job] { handle(job.conn, job.req, job.incoming, job.close); });
        } catch (const std::exception &) { // no thread to be had
            active_--;
            return false;
        }
        return true;
    }

    // On a worker's thread.
    void handle(const ConnPtr &conn, const std::shared_ptr<http::detail::RequestData> &req,
                const std::shared_ptr<Incoming> &incoming, bool close) {
        handling() = this;
        try {
            Response resp = handler_ ? handler_(req) : dispatch(routes_, req, errors_);
            // A body that nobody read: discard a little of it, or close.
            if (incoming && !incoming->done() && !incoming->can_swallow()) close = true;
            conn->keep = deliver(*conn, *req, resp, close || stopping_);
            resp.upgrade.reset();
        } catch (const std::exception &e) {
            detail::dispatcher_log().error("Failed to send the response: {} [{} {}]", String(e.what()), req->method, req->path);
            conn->keep = false;
            conn->out.clear();
        } catch (...) { // no memory
            conn->keep = false;
            conn->out.clear();
        }
        handling() = nullptr;
        req->release(); // the temporary files: the catches above let nothing past
        if (incoming) {
            if (!incoming->done()) {
                conn->discard = conn->keep;
                conn->unread = !conn->keep;
                conn->body = incoming->decoder();
                conn->discarded = 0;
            }
            incoming->release_slot();
        }
        conn->last = std::chrono::steady_clock::now();
        std::unique_lock<std::mutex> lk(m_);
        active_--;
        if (ended_) {
            lk.unlock();
            // The server thread has gone (this request stopped it): send what
            // was queued for it from here.
            while (!conn->out.empty()) {
                pollfd p{conn->fd, POLLOUT, 0};
                if (net::poll(&p, 1, 10000) <= 0 || !send_piece(*conn)) break;
            }
            net::close(conn->fd);
            return;
        }
        returned_.push_back(conn);
        net::wake(wake_[1]);
    }

    // Sends a response, or queues it for the server thread. False: close the
    // connection after it.
    bool deliver(Conn &c, const http::detail::RequestData &req, Response &resp, bool close) {
        bool head = req.method == "HEAD";
        if (resp.upgrade && resp.status == 101) {
            if (close) { // stopping
                Response refused;
                refused.status = 503;
                return send_all(c.fd, render(refused, false, true)) && false;
            }
            String out = "HTTP/1.1 101 Switching Protocols\r\n";
            for (const auto &h : resp.headers) out += header_text(h.first) + ": " + header_text(h.second) + "\r\n";
            out += "Date: " + http::detail::http_date(std::time(nullptr)) + "\r\n\r\n";
            if (!send_all(c.fd, out)) return false;
            c.upgrade = resp.upgrade;
            return true;
        }
        if (!resp.payload) return send_all(c.fd, render(resp, head, close)) && !close;
        std::shared_ptr<Payload> p = resp.payload;
        std::uint64_t from = 0, length = p->length;
        detail::negotiate(req, resp, from, length);
        bool body = !head && resp.status >= 200 && resp.status != 204 && resp.status != 304 && resp.status != 416;
        if (p->stream) {
            if (body) return stream(c, req, resp, *p, close);
            std::optional<std::uint64_t> none;
            if (resp.status == 416) none = 0;
            return send_all(c.fd, render_head(resp, none, false, close)) && !close;
        }
        String out = render_head(resp, length, false, close);
        if (!body) return send_all(c.fd, out) && !close;
        net::set_opt(c.fd, IPPROTO_TCP, TCP_NODELAY, 1); // the last piece mustn't wait for more
        if (p->file) {
            p->file->seek(from);
            Outgoing o;
            o.bytes = std::move(out);
            o.file = p->file;
            o.left = length;
            if (!fill(o)) return false; // the headers go with the first piece
            c.out.push_back(std::move(o));
            return !close;
        }
        if (!send_all(c.fd, out)) return false;
        std::vector<char> buf(io::detail::chunk);
        while (from > 0 || length > 0) {
            std::uint64_t want = from > 0 ? from : length;
            std::size_t n = p->source->read(buf.data(), static_cast<std::size_t>(std::min<std::uint64_t>(buf.size(), want)));
            if (n == 0) return false; // shorter than its contentLength()
            if (from > 0) {
                from -= n;
                continue;
            }
            if (!send_all(c.fd, String(buf.data(), n))) return false;
            length -= n;
        }
        return !close;
    }

    // Runs a StreamingResponseBody. False: close the connection.
    bool stream(Conn &c, const http::detail::RequestData &req, Response &resp, const Payload &p, bool close) {
        bool chunked = req.version != "HTTP/1.0"; // else the end of the connection ends the body
        net::set_opt(c.fd, IPPROTO_TCP, TCP_NODELAY, 1);
        auto sink = std::make_shared<BodySink>(*this, c.fd, resp, chunked, close);
        try {
            p.stream(Nullable<io::OutputStream>(io::OutputStream(sink)));
            bool committed = sink->committed();
            return sink->finish() && !close && (chunked || !committed);
        } catch (const std::exception &e) {
            bool committed = sink->committed(), gone = sink->broken();
            sink->abandon();
            if (gone) return false; // the client has: not an error
            if (!committed) {
                Response error;
                if (p.failed) p.failed(error);
                else detail::error_response(error, 500, req.path);
                std::vector<std::pair<String, String>> kept; // the filters' headers
                for (const auto &h : resp.headers) {
                    if (std::find(p.entity_headers.begin(), p.entity_headers.end(), h) == p.entity_headers.end()) {
                        kept.push_back(h);
                    }
                }
                error.headers.insert(error.headers.begin(), kept.begin(), kept.end());
                if (error.payload) error.payload->failed = nullptr; // no second try
                return deliver(c, req, error, close);
            }
            detail::dispatcher_log().error("Request processing failed: {} [{} {}]", String(e.what()), req.method, req.path);
            if (!chunked) { // reset, so that the client can tell the body is cut short
                linger now{};
                now.l_onoff = 1;
                ::setsockopt(c.fd, SOL_SOCKET, SO_LINGER, reinterpret_cast<const char *>(&now), sizeof now);
            }
            return false;
        }
    }

    // StreamingResponseBody's OutputStream. Nothing is sent before the buffer
    // is first full or flushed, so that an exception until then can still be
    // answered properly.
    class BodySink final : public io::Sink {
    public:
        BodySink(const Server &server, net::socket_t fd, Response head, bool chunked, bool close)
            : server_(server), fd_(fd), head_(std::move(head)), chunked_(chunked), close_(close) {}

        void write(const char *data, std::size_t n) override {
            std::lock_guard<std::mutex> lk(m_);
            check();
            buffer_.append(data, n);
            if (buffer_.size() >= stream_buffer) send_buffer();
        }
        void flush() override {
            std::lock_guard<std::mutex> lk(m_);
            check();
            send_buffer();
        }

        bool committed() {
            std::lock_guard<std::mutex> lk(m_);
            return committed_;
        }
        bool broken() {
            std::lock_guard<std::mutex> lk(m_);
            return broken_;
        }
        // Ends the response; false if it couldn't be sent.
        bool finish() {
            std::lock_guard<std::mutex> lk(m_);
            done_ = true;
            if (broken_) return false;
            if (!committed_) return send(render_head(head_, buffer_.size(), false, close_) + buffer_);
            String out = framed();
            if (chunked_) out += "0\r\n\r\n";
            return send(out);
        }
        void abandon() {
            std::lock_guard<std::mutex> lk(m_);
            done_ = true;
            buffer_.clear();
        }

    private:
        void check() {
            if (done_) io::fail("IOException", "Stream closed");
            if (broken_) io::fail("IOException", "Broken pipe");
        }
        // The buffer as it goes out: a chunk, or as it is.
        String framed() {
            String out;
            if (!buffer_.empty() && chunked_) {
                char size[20];
                std::snprintf(size, sizeof size, "%zx\r\n", buffer_.size());
                out = size + buffer_ + "\r\n";
            } else {
                out = buffer_;
            }
            buffer_.clear();
            return out;
        }
        void send_buffer() {
            String out;
            if (!committed_) out = render_head(head_, std::nullopt, chunked_, close_ || !chunked_);
            committed_ = true;
            out += framed();
            if (!send(out)) {
                broken_ = true;
                io::fail("IOException", "Broken pipe");
            }
        }
        bool send(const String &data) {
            std::size_t off = 0;
            int idle = 0;
            while (off < data.size()) {
                // A body without end mustn't outlast the shutdown.
                if (server_.stopping_ && std::chrono::steady_clock::now() > server_.stop_by_) return false;
                auto n = net::send(fd_, data.data() + off, data.size() - off);
                if (n > 0) {
                    off += static_cast<std::size_t>(n);
                    idle = 0;
                } else if (n < 0 && net::would_block(net::last_error())) {
                    pollfd p{fd_, POLLOUT, 0};
                    int ready = net::poll(&p, 1, 1000);
                    if (ready < 0 && !net::would_block(net::last_error())) return false;
                    if (ready == 0 && ++idle >= send_timeout_seconds) return false;
                } else {
                    return false;
                }
            }
            return true;
        }

        const Server &server_;
        net::socket_t fd_;
        Response head_;
        bool chunked_, close_;
        std::mutex m_;
        String buffer_;
        bool committed_ = false, broken_ = false, done_ = false;
    };

    static bool wants_continue(const http::detail::RequestData &req) {
        const String *expect = req.header("Expect");
        return expect && req.version != "HTTP/1.0" &&
               http::detail::iequals(boot::detail::trim(*expect), "100-continue");
    }

    bool expect_more(Conn &c, const http::detail::RequestData &req) {
        if (!c.sent_continue && wants_continue(req)) {
            c.sent_continue = true;
            return send_all(c.fd, "HTTP/1.1 100 Continue\r\n\r\n");
        }
        return true;
    }

    bool reject(Conn &c, Int status) {
        Response r;
        r.status = status;
        send_all(c.fd, render(r, false, true));
        c.req.reset();
        c.unread = true; // the client may still be sending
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

    // Control characters become spaces, as in Tomcat: a line break in a value
    // (a file name, say) mustn't start another header.
    static String header_text(String text) {
        for (char &c : text) {
            if ((static_cast<unsigned char>(c) < 32 && c != '\t') || c == 127) c = ' ';
        }
        return text;
    }

    // `length` unknown: chunked, or ended by closing the connection.
    static String render_head(const Response &r, std::optional<std::uint64_t> length, bool chunked, bool close) {
        String out = "HTTP/1.1 " + rt::str(r.status) + " " + http::reason_phrase(r.status) + "\r\n";
        for (const auto &h : r.headers) {
            // The server frames the body itself.
            if (r.payload && (http::detail::iequals(h.first, "Content-Length") ||
                              http::detail::iequals(h.first, "Transfer-Encoding"))) {
                continue;
            }
            out += header_text(h.first) + ": " + header_text(h.second) + "\r\n";
        }
        bool no_body = r.status == 204 || r.status == 304 || (r.status >= 100 && r.status < 200);
        if (r.has_body && !no_body && !r.content_type.empty()) out += "Content-Type: " + header_text(r.content_type) + "\r\n";
        if (!no_body && length) out += "Content-Length: " + rt::str(Int(*length)) + "\r\n";
        if (!no_body && !length && chunked) out += "Transfer-Encoding: chunked\r\n";
        out += "Date: " + http::detail::http_date(std::time(nullptr)) + "\r\n";
        if (close) {
            out += "Connection: close\r\n";
        } else {
            out += "Keep-Alive: timeout=" + rt::str(Int(keep_alive_seconds)) + "\r\nConnection: keep-alive\r\n";
        }
        out += "\r\n";
        return out;
    }

    static String render(const Response &r, bool head, bool close) {
        String out = render_head(r, r.has_body ? r.body.size() : 0, false, close);
        bool no_body = r.status == 204 || r.status == 304 || (r.status >= 100 && r.status < 200);
        if (r.has_body && !head && !no_body) out += r.body;
        return out;
    }

    std::vector<Route> routes_;
    Handler handler_;
    ErrorHandling errors_;
    net::socket_t listen_fd_ = net::invalid;
    net::socket_t wake_[2] = {net::invalid, net::invalid};
    std::shared_ptr<void> held_; // listen_on()'s
    Int port_ = 0;
    std::thread thread_;
    std::unique_ptr<Workers> workers_;
    std::shared_ptr<Host> host_;
    std::uint64_t requests_ = 0;
    std::shared_ptr<const detail::UploadLimits> limits_ = std::make_shared<detail::UploadLimits>();
    int upload_slots_ = 1;
    std::atomic<int> uploading_{0}; // workers that are reading a body
    std::deque<Job> waiting_;       // uploads for which there is no slot yet

    std::atomic<int> active_{0}; // requests that workers have
    std::atomic<bool> stopping_{false};
    std::chrono::steady_clock::time_point stop_by_{}; // these two are set before stopping_
    int own_request_ = 0;
    bool cut_off_ = false; // by the server thread: a transfer didn't finish
    std::mutex m_;
    std::vector<ConnPtr> returned_; // by workers, to the server thread
    bool ended_ = false;            // the server thread has
};

} // namespace web
} // namespace coil
