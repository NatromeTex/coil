// CORS: Spring's CorsConfiguration, the sources and registry that hold
// them, @CrossOrigin, and DefaultCorsProcessor, which checks a request
// against a configuration and writes the Access-Control-* headers.
// Part of <coil/web/web.hpp>.
#pragma once

#include <optional>

namespace coil {
namespace web {

namespace detail {

// ---- Path patterns ---------------------------------------------------------------
// Spring's path patterns, for CORS mappings and coil.security's request matchers.

inline std::vector<String> path_segments(const String &path) {
    std::vector<String> out;
    std::size_t i = 0;
    while (i < path.size()) {
        if (path[i] == '/') {
            i++;
            continue;
        }
        std::size_t e = path.find('/', i);
        out.push_back(path.substr(i, e == String::npos ? String::npos : e - i));
        if (e == String::npos) break;
        i = e;
    }
    return out;
}

// One segment against a pattern segment: * and ? as globs, and each {name} in
// it as one or more characters.
inline bool segment_matches(const String &pattern, const String &seg) {
    String pat;
    for (std::size_t i = 0; i < pattern.size(); i++) {
        std::size_t close = pattern[i] == '{' ? pattern.find('}', i) : String::npos;
        if (close == String::npos) {
            pat += pattern[i];
        } else {
            pat += "?*";
            i = close;
        }
    }
    std::size_t p = 0, s = 0, star = String::npos, mark = 0;
    while (s < seg.size()) {
        if (p < pat.size() && (pat[p] == '?' || pat[p] == seg[s])) {
            p++;
            s++;
        } else if (p < pat.size() && pat[p] == '*') {
            star = p++;
            mark = s;
        } else if (star != String::npos) {
            p = star + 1;
            s = ++mark;
        } else {
            return false;
        }
    }
    while (p < pat.size() && pat[p] == '*') p++;
    return p == pat.size();
}

inline bool segments_match(const std::vector<String> &pat, std::size_t i, const std::vector<String> &path, std::size_t k) {
    if (i == pat.size()) return k == path.size();
    if (pat[i] == "**" || (pat[i].size() > 3 && pat[i].compare(0, 2, "{*") == 0)) {
        for (std::size_t j = k; j <= path.size(); j++) {
            if (segments_match(pat, i + 1, path, j)) return true;
        }
        return false;
    }
    return k < path.size() && segment_matches(pat[i], path[k]) && segments_match(pat, i + 1, path, k + 1);
}

// "/api/**" (also "/api"), "/users/*", "/users/{id}".
inline bool path_matches(const String &pattern, const String &path) {
    if (pattern == "/**") return true;
    bool slash = path.size() > 1 && path.back() == '/', pslash = pattern.size() > 1 && pattern.back() == '/';
    if (slash != pslash && !(pattern.size() >= 3 && pattern.compare(pattern.size() - 3, 3, "/**") == 0)) return false;
    // Decoded, as routes match them: "/%61dmin" is "/admin".
    std::vector<String> segs = path_segments(path);
    for (String &s : segs) s = http::detail::url_decode(s, false);
    return segments_match(path_segments(pattern), 0, segs, 0);
}

} // namespace detail

namespace cors {

using Headers = std::vector<std::pair<String, String>>;

// What a CorsConfiguration holds. An unset list is nullopt; the lists that
// applyPermitDefaultValues() sets are marked, as combine() replaces them.
struct Rules {
    std::optional<std::vector<String>> origins, patterns, methods, headers, exposed;
    bool default_origins = false, default_methods = false, default_headers = false;
    std::optional<bool> credentials;
    std::optional<Int> max_age;
};

inline String trim_slash(String s) {
    while (!s.empty() && s.back() == '/') s.pop_back();
    return s;
}

inline bool iequal(const String &a, const String &b) { return http::detail::iequals(a, b); }

inline bool contains(const std::vector<String> &v, const String &s) {
    return std::find(v.begin(), v.end(), s) != v.end();
}

inline String upper(String s) { return boot::detail::upper(std::move(s)); }

// "a, b" -> a and b (Spring's parseCommaDelimitedOrigin, and request header lists).
inline std::vector<String> split_commas(const String &text) {
    std::vector<String> out;
    std::size_t i = 0;
    while (i <= text.size()) {
        std::size_t c = text.find(',', i);
        String part = boot::detail::trim(text.substr(i, c == String::npos ? String::npos : c - i));
        if (!part.empty()) out.push_back(part);
        if (c == String::npos) break;
        i = c + 1;
    }
    return out;
}

inline String join(const std::vector<String> &v, const char *sep) {
    String out;
    for (std::size_t i = 0; i < v.size(); i++) out += (i ? sep : "") + v[i];
    return out;
}

// Adding to a list applyPermitDefaultValues() set keeps it, as a list of one's own.
inline void add_to(std::optional<std::vector<String>> &list, bool &is_default, const String &v) {
    if (!list) list.emplace();
    is_default = false;
    list->push_back(v);
}

inline void apply_permit_defaults(Rules &r) {
    if (!r.origins && !r.patterns) {
        r.origins = std::vector<String>{"*"};
        r.default_origins = true;
    }
    if (!r.methods) {
        r.methods = std::vector<String>{"GET", "HEAD", "POST"};
        r.default_methods = true;
    }
    if (!r.headers) {
        r.headers = std::vector<String>{"*"};
        r.default_headers = true;
    }
    if (!r.max_age) r.max_age = 1800;
}

// Spring's combine(source, other) of two lists: nullopt if both are unset.
// A list applyPermitDefaultValues() set gives way to the other one.
inline void combine_list(std::optional<std::vector<String>> &out, bool &out_default,
                         const std::optional<std::vector<String>> &source, bool source_default,
                         const std::optional<std::vector<String>> &other, bool other_default) {
    if (!other) {
        out = source;
        out_default = source_default;
    } else if (!source || source_default) {
        out = other;
        out_default = other_default;
    } else if (other_default) {
        out = source;
        out_default = false;
    } else if (contains(*source, "*") || contains(*other, "*")) {
        out = std::vector<String>{"*"};
        out_default = false;
    } else {
        std::vector<String> v = *source;
        for (const String &s : *other) {
            if (!contains(v, s)) v.push_back(s);
        }
        out = v;
        out_default = false;
    }
}

// CorsConfiguration.combine(): `b`'s settings added to `a`'s, as a handler's
// @CrossOrigin to the global mapping for its path.
inline Rules combine(const Rules &a, const Rules &b) {
    Rules r = a;
    bool unused = false;
    combine_list(r.patterns, unused, a.patterns, false, b.patterns, false);
    combine_list(r.origins, r.default_origins, a.origins, a.default_origins, b.origins, b.default_origins);
    if (r.default_origins && r.patterns && !r.patterns->empty()) {
        r.origins.reset();
        r.default_origins = false;
    }
    combine_list(r.methods, r.default_methods, a.methods, a.default_methods, b.methods, b.default_methods);
    combine_list(r.headers, r.default_headers, a.headers, a.default_headers, b.headers, b.default_headers);
    combine_list(r.exposed, unused, a.exposed, false, b.exposed, false);
    if (b.credentials) r.credentials = b.credentials;
    if (b.max_age) r.max_age = b.max_age;
    return r;
}

inline void validate_credentials(const Rules &r) {
    if (r.credentials.value_or(false) && r.origins && contains(*r.origins, "*")) {
        throw Panic("IllegalArgumentException: When allowCredentials is true, allowedOrigins cannot contain the special "
                    "value \"*\" since that cannot be set on the \"Access-Control-Allow-Origin\" response header. To "
                    "allow credentials to a set of origins, list them explicitly or consider using "
                    "\"allowedOriginPatterns\" instead.");
    }
}

// An origin pattern: * for any text, and a port list at the end, ":[8080,8081]" or ":[*]".
inline bool glob(const String &pat, std::size_t p, const String &s, std::size_t i) {
    for (; p < pat.size(); p++, i++) {
        if (pat[p] == '*') {
            for (std::size_t k = i; k <= s.size(); k++) {
                if (glob(pat, p + 1, s, k)) return true;
            }
            return false;
        }
        if (i >= s.size() || std::tolower(static_cast<unsigned char>(pat[p])) != std::tolower(static_cast<unsigned char>(s[i]))) {
            return false;
        }
    }
    return i == s.size();
}

inline bool origin_pattern_matches(const String &pattern, const String &origin) {
    if (pattern == "*") return true;
    String pat = trim_slash(pattern);
    std::size_t open = pat.rfind(":[");
    if (open == String::npos || pat.back() != ']') return glob(pat, 0, origin, 0);
    String base = pat.substr(0, open), ports = pat.substr(open + 2, pat.size() - open - 3);
    std::size_t colon = origin.rfind(':');
    bool has_port = colon != String::npos && origin.find("://") != String::npos && colon > origin.find("://") + 2;
    String host = has_port ? origin.substr(0, colon) : origin, port = has_port ? origin.substr(colon + 1) : String();
    if (!glob(base, 0, host, 0)) return false;
    if (ports == "*") return true;
    if (!has_port) return false;
    for (const String &p : split_commas(ports)) {
        if (p == port) return true;
    }
    return false;
}

// CorsConfiguration.checkOrigin: the Access-Control-Allow-Origin value, or nullopt.
inline std::optional<String> check_origin(const Rules &r, const String &origin) {
    if (boot::detail::trim(origin).empty()) return std::nullopt;
    String o = trim_slash(origin);
    if (r.origins && !r.origins->empty()) {
        if (contains(*r.origins, "*")) {
            validate_credentials(r);
            return String("*");
        }
        for (const String &a : *r.origins) {
            if (iequal(o, a)) return origin;
        }
    }
    if (r.patterns) {
        for (const String &p : *r.patterns) {
            if (origin_pattern_matches(p, o)) return origin;
        }
    }
    return std::nullopt;
}

// checkHttpMethod: the methods to list, or nullopt. Unset methods are GET and HEAD.
inline std::optional<std::vector<String>> check_method(const Rules &r, const String &method) {
    if (method.empty()) return std::nullopt;
    if (r.methods && contains(*r.methods, "*")) return std::vector<String>{method};
    std::vector<String> allowed = r.methods ? *r.methods : std::vector<String>{"GET", "HEAD"};
    for (String &m : allowed) m = upper(m);
    if (!contains(allowed, method)) return std::nullopt;
    return allowed;
}

// checkHeaders: the request headers that may be sent, or nullopt.
inline std::optional<std::vector<String>> check_headers(const Rules &r, const std::vector<String> &requested) {
    if (requested.empty()) return std::vector<String>{};
    if (!r.headers || r.headers->empty()) return std::nullopt;
    bool any = contains(*r.headers, "*");
    std::vector<String> out;
    for (const String &h : requested) {
        if (any) {
            out.push_back(h);
            continue;
        }
        for (const String &a : *r.headers) {
            if (iequal(h, a)) {
                out.push_back(h);
                break;
            }
        }
    }
    if (out.empty()) return std::nullopt;
    return out;
}

// scheme, host and port of "http://example.com:8080"; "" when it isn't a URL.
inline bool parse_origin(const String &origin, String &scheme, String &host, int &port) {
    std::size_t sep = origin.find("://");
    if (sep == String::npos) return false;
    scheme = boot::detail::lower(origin.substr(0, sep));
    String rest = origin.substr(sep + 3);
    std::size_t slash = rest.find('/');
    if (slash != String::npos) rest = rest.substr(0, slash);
    port = scheme == "https" ? 443 : 80;
    std::size_t colon = rest.rfind(':');
    if (colon != String::npos && rest.find(']', colon) == String::npos) {
        port = std::atoi(rest.substr(colon + 1).c_str());
        rest = rest.substr(0, colon);
    }
    host = boot::detail::lower(rest);
    return true;
}

// CorsUtils.isCorsRequest: an Origin that is not the server's own.
inline bool is_cors_request(const http::detail::RequestData &req) {
    const String *origin = req.header("Origin");
    if (!origin) return false;
    String scheme, host;
    int port = 0;
    if (!parse_origin(*origin, scheme, host, port)) return true;
    const String *h = req.header("Host");
    if (!h) return true;
    String server = boot::detail::lower(*h);
    int server_port = 80;
    std::size_t colon = server.rfind(':');
    if (colon != String::npos && server.find(']', colon) == String::npos) {
        server_port = std::atoi(server.substr(colon + 1).c_str());
        server = server.substr(0, colon);
    }
    return !(scheme == "http" && host == server && port == server_port);
}

// CorsUtils.isPreFlightRequest
inline bool is_preflight(const http::detail::RequestData &req) {
    return req.method == "OPTIONS" && req.header("Origin") && req.header("Access-Control-Request-Method");
}

inline bool has_header(const Headers &hs, const char *name, const char *value = nullptr) {
    for (const auto &h : hs) {
        if (http::detail::iequals(h.first, name) && (!value || h.second == value)) return true;
    }
    return false;
}

// DefaultCorsProcessor.processRequest: false when the request is rejected,
// which leaves a 403 in `resp`. `before` are headers that the response
// already has (from a filter).
inline bool process(const Rules *config, const http::detail::RequestData &req, Response &resp,
                    const Headers *before = nullptr) {
    static const char *const vary[] = {"Origin", "Access-Control-Request-Method", "Access-Control-Request-Headers"};
    for (const char *v : vary) {
        if (!has_header(resp.headers, "Vary", v) && !(before && has_header(*before, "Vary", v))) {
            resp.headers.emplace_back("Vary", v);
        }
    }
    if (!is_cors_request(req)) return true;
    if (has_header(resp.headers, "Access-Control-Allow-Origin") ||
        (before && has_header(*before, "Access-Control-Allow-Origin"))) {
        return true;
    }
    bool preflight = is_preflight(req);
    auto reject = [&resp] {
        resp.status = 403;
        resp.has_body = true;
        resp.body = "Invalid CORS request";
        resp.content_type.clear();
        return false;
    };
    if (!config) return preflight ? reject() : true;
    std::optional<String> origin = check_origin(*config, *req.header("Origin"));
    if (!origin) return reject();
    String method = preflight ? *req.header("Access-Control-Request-Method") : req.method;
    std::optional<std::vector<String>> methods = check_method(*config, method);
    if (!methods) return reject();
    std::vector<String> requested;
    if (preflight) {
        if (const String *h = req.header("Access-Control-Request-Headers")) requested = split_commas(*h);
    } else {
        for (const auto &h : req.headers) requested.push_back(h.first);
    }
    std::optional<std::vector<String>> headers = check_headers(*config, requested);
    if (preflight && !headers) return reject();
    resp.headers.emplace_back("Access-Control-Allow-Origin", *origin);
    if (preflight) resp.headers.emplace_back("Access-Control-Allow-Methods", join(*methods, ","));
    if (preflight && !headers->empty()) resp.headers.emplace_back("Access-Control-Allow-Headers", join(*headers, ", "));
    if (config->exposed && !config->exposed->empty()) {
        resp.headers.emplace_back("Access-Control-Expose-Headers", join(*config->exposed, ", "));
    }
    if (config->credentials.value_or(false)) resp.headers.emplace_back("Access-Control-Allow-Credentials", "true");
    if (preflight && config->max_age) resp.headers.emplace_back("Access-Control-Max-Age", rt::str(*config->max_age));
    return true;
}

// @CrossOrigin's attributes, as the compiler checked them.
struct Spec {
    std::vector<String> origins, patterns, methods, headers, exposed;
    int credentials; // -1: not given
    Int max_age;     // -1: not given
};

inline void add_spec(Rules &r, const Spec &s) {
    for (const String &o : s.origins) add_to(r.origins, r.default_origins, trim_slash(o));
    for (const String &p : s.patterns) {
        bool unused = false;
        add_to(r.patterns, unused, trim_slash(p));
    }
    for (const String &m : s.methods) add_to(r.methods, r.default_methods, m);
    for (const String &h : s.headers) add_to(r.headers, r.default_headers, h);
    for (const String &h : s.exposed) {
        bool unused = false;
        add_to(r.exposed, unused, h);
    }
    if (s.credentials >= 0) r.credentials = s.credentials == 1;
    if (s.max_age >= 0) r.max_age = s.max_age;
}

// A handler's configuration: its class's @CrossOrigin, then its own, then
// the methods it is mapped to, and Spring's permissive defaults for the rest.
inline std::shared_ptr<const Rules> cross_origin(const std::optional<Spec> &type, const std::optional<Spec> &method,
                                                 const char *mapped) {
    Rules r;
    if (type) add_spec(r, *type);
    if (method) add_spec(r, *method);
    if ((!r.methods || r.methods->empty()) && mapped) add_to(r.methods, r.default_methods, mapped);
    apply_permit_defaults(r);
    return std::make_shared<const Rules>(std::move(r));
}

// The global mappings (WebMvcConfigurer.addCorsMappings), in the order they were added.
struct Mappings {
    std::vector<std::pair<String, Rules>> entries;

    const Rules *find(const String &path) const {
        for (const auto &e : entries) {
            if (detail::path_matches(e.first, path)) return &e.second;
        }
        return nullptr;
    }
};

} // namespace cors

// ---- The library classes -----------------------------------------------------------

namespace detail {
inline Nullable<util::List<String>> list_of(const std::optional<std::vector<String>> &v) {
    if (!v) return null;
    return http::detail::strings(*v);
}
inline std::optional<std::vector<String>> list_from(const Nullable<util::List<String>> &l) {
    if (l.is_null()) return std::nullopt;
    std::vector<String> out;
    for (const auto &s : l.unchecked().coil_items()) {
        if (!s.is_null()) out.push_back(s.unchecked());
    }
    return out;
}
} // namespace detail

// coil.web.CorsConfiguration (Spring's org.springframework.web.cors.CorsConfiguration).
class CorsConfiguration : public Object {
public:
    static constexpr const char *coil_qualified = "coil.web.CorsConfiguration";
    static constexpr const char *coil_simple = "CorsConfiguration";
    CorsConfiguration() = default;
    explicit CorsConfiguration(const Nullable<CorsConfiguration> &other)
        : r_(rt::need(other, "CorsConfiguration must not be null").r_) {}
    explicit CorsConfiguration(cors::Rules r) : r_(std::move(r)) {}

    void setAllowedOrigins(const Nullable<util::List<String>> &origins) {
        r_.origins = detail::list_from(origins);
        if (r_.origins) {
            std::vector<String> trimmed;
            for (const String &o : *r_.origins) trimmed.push_back(cors::trim_slash(o));
            r_.origins = trimmed;
        }
        r_.default_origins = false;
    }
    Nullable<util::List<String>> getAllowedOrigins() { return detail::list_of(r_.origins); }
    void addAllowedOrigin(const Nullable<String> &origin) {
        if (origin.is_null()) return;
        for (const String &o : cors::split_commas(origin.unchecked())) {
            cors::add_to(r_.origins, r_.default_origins, cors::trim_slash(o));
        }
    }
    Nullable<CorsConfiguration> setAllowedOriginPatterns(const Nullable<util::List<String>> &patterns) {
        r_.patterns = detail::list_from(patterns);
        return *this;
    }
    Nullable<util::List<String>> getAllowedOriginPatterns() { return detail::list_of(r_.patterns); }
    void addAllowedOriginPattern(const Nullable<String> &pattern) {
        if (pattern.is_null()) return;
        bool unused = false;
        for (const String &p : cors::split_commas(pattern.unchecked())) cors::add_to(r_.patterns, unused, cors::trim_slash(p));
    }
    void setAllowedMethods(const Nullable<util::List<String>> &methods) {
        r_.methods = detail::list_from(methods);
        r_.default_methods = false;
    }
    Nullable<util::List<String>> getAllowedMethods() { return detail::list_of(r_.methods); }
    void addAllowedMethod(const Nullable<String> &method) {
        if (!method.is_null() && !method.unchecked().empty()) cors::add_to(r_.methods, r_.default_methods, method.unchecked());
    }
    void addAllowedMethod(const Nullable<http::HttpMethod> &method) {
        if (!method.is_null()) cors::add_to(r_.methods, r_.default_methods, method.unchecked().text());
    }
    void setAllowedHeaders(const Nullable<util::List<String>> &headers) {
        r_.headers = detail::list_from(headers);
        r_.default_headers = false;
    }
    Nullable<util::List<String>> getAllowedHeaders() { return detail::list_of(r_.headers); }
    void addAllowedHeader(const Nullable<String> &header) {
        if (!header.is_null()) cors::add_to(r_.headers, r_.default_headers, header.unchecked());
    }
    void setExposedHeaders(const Nullable<util::List<String>> &headers) { r_.exposed = detail::list_from(headers); }
    Nullable<util::List<String>> getExposedHeaders() { return detail::list_of(r_.exposed); }
    void addExposedHeader(const Nullable<String> &header) {
        bool unused = false;
        if (!header.is_null()) cors::add_to(r_.exposed, unused, header.unchecked());
    }
    void setAllowCredentials(const Nullable<Boolean> &allow) {
        if (allow.is_null()) r_.credentials.reset();
        else r_.credentials = allow.unchecked();
    }
    Nullable<Boolean> getAllowCredentials() {
        return r_.credentials ? Nullable<Boolean>(*r_.credentials) : Nullable<Boolean>();
    }
    void setMaxAge(const Nullable<Int> &seconds) {
        if (seconds.is_null()) r_.max_age.reset();
        else r_.max_age = seconds.unchecked();
    }
    Nullable<Int> getMaxAge() { return r_.max_age ? Nullable<Int>(*r_.max_age) : Nullable<Int>(); }

    Nullable<CorsConfiguration> applyPermitDefaultValues() {
        cors::apply_permit_defaults(r_);
        return *this;
    }
    Nullable<CorsConfiguration> combine(const Nullable<CorsConfiguration> &other) {
        if (other.is_null()) return *this;
        return CorsConfiguration(cors::combine(r_, other.unchecked().r_));
    }
    Nullable<String> checkOrigin(const Nullable<String> &origin) {
        if (origin.is_null()) return null;
        std::optional<String> o = cors::check_origin(r_, origin.unchecked());
        return o ? Nullable<String>(*o) : Nullable<String>();
    }
    void validateAllowCredentials() { cors::validate_credentials(r_); }

    const cors::Rules &coil_rules() const { return r_; }

    String coil_str() const { return String("coil.web.CorsConfiguration@") + rt::hex(coil_hash()); }
    bool coil_eq(const CorsConfiguration &o) const { return identity() == o.identity(); }
    Int coil_hash() const { return static_cast<Int>(static_cast<std::uint32_t>(identity() * 0x9E3779B9u)); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<CorsConfiguration> &o) { return rt::same(*this, o); }

private:
    cors::Rules r_;
};

// coil.web.CorsConfigurationSource: the configuration for a request, or null.
class CorsConfigurationSource : public virtual Poly {
public:
    virtual Nullable<CorsConfiguration> getCorsConfiguration(Nullable<http::Request> request) = 0;
    CorsConfigurationSource *coil_clone() const override = 0;
};

} // namespace web

template <>
struct is_poly<web::CorsConfigurationSource> : std::true_type {};

namespace web {

template <class L>
class CorsConfigurationSource_coil_fn final : public rt::LambdaBase<CorsConfigurationSource> {
public:
    CorsConfigurationSource_coil_fn(const char *owner, L f) : rt::LambdaBase<CorsConfigurationSource>(owner), f_(std::move(f)) {}
    Nullable<CorsConfiguration> getCorsConfiguration(Nullable<http::Request> r) override { return f_(r); }
    CorsConfigurationSource_coil_fn *coil_clone() const override { return new CorsConfigurationSource_coil_fn(*this); }

private:
    L f_;
};
template <class L>
CorsConfigurationSource_coil_fn<L> CorsConfigurationSource_coil_lambda(const char *owner, L f) {
    return CorsConfigurationSource_coil_fn<L>(owner, std::move(f));
}

// coil.web.UrlBasedCorsConfigurationSource: configurations by path pattern;
// the first pattern that matches the request's path wins.
class UrlBasedCorsConfigurationSource : public CorsConfigurationSource, public Object {
public:
    static constexpr const char *coil_qualified = "coil.web.UrlBasedCorsConfigurationSource";
    static constexpr const char *coil_simple = "UrlBasedCorsConfigurationSource";
    UrlBasedCorsConfigurationSource() = default;

    void registerCorsConfiguration(const Nullable<String> &pattern, const Nullable<CorsConfiguration> &config) {
        String p = rt::need(pattern, "pattern must not be null");
        if (p.empty() || p[0] != '/') p = "/" + p;
        const CorsConfiguration &c = rt::need(config, "CorsConfiguration must not be null");
        for (auto &e : entries_) {
            if (e.first == p) {
                e.second = c;
                return;
            }
        }
        entries_.emplace_back(p, c);
    }
    void setCorsConfigurations(const Nullable<util::Map<String, CorsConfiguration>> &configs) {
        entries_.clear();
        if (configs.is_null()) return;
        for (const auto &e : configs.unchecked().coil_entries()) registerCorsConfiguration(e.coil_key(), e.coil_value());
    }
    Nullable<util::Map<String, CorsConfiguration>> getCorsConfigurations() {
        util::Map<String, CorsConfiguration> m;
        for (const auto &e : entries_) m.put(e.first, e.second);
        return m;
    }
    Nullable<CorsConfiguration> getCorsConfiguration(Nullable<http::Request> request) override {
        const String &path = rt::need(request, "request must not be null").coil_data()->path;
        for (const auto &e : entries_) {
            if (detail::path_matches(e.first, path)) return e.second;
        }
        return null;
    }

    UrlBasedCorsConfigurationSource *coil_clone() const override { return new UrlBasedCorsConfigurationSource(*this); }
    const Object &coil_obj() const override { return *this; }
    const char *coil_class_name() const override { return coil_qualified; }
    String coil_str() override { return String(coil_qualified) + "@" + rt::hex(coil_hash()); }
    Int coil_hash() override { return static_cast<Int>(static_cast<std::uint32_t>(identity() * 0x9E3779B9u)); }
    bool coil_equals(const ObjView &o) override {
        return o.object() == static_cast<const void *>(static_cast<const Object *>(this));
    }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<UrlBasedCorsConfigurationSource> &o) { return rt::same(*this, o); }

private:
    std::vector<std::pair<String, CorsConfiguration>> entries_;
};

// coil.web.CorsRegistration: one mapping of a CorsRegistry. It starts with
// Spring's permissive defaults; each method replaces one of them.
class CorsRegistration : public Object {
public:
    static constexpr bool coil_handle = true;
    static constexpr const char *coil_qualified = "coil.web.CorsRegistration";
    static constexpr const char *coil_simple = "CorsRegistration";
    CorsRegistration() = default;
    explicit CorsRegistration(std::shared_ptr<cors::Rules> r) : r_(std::move(r)) {}

    Nullable<CorsRegistration> allowedOrigins(const Nullable<util::List<String>> &origins) {
        CorsConfiguration c(*r_);
        c.setAllowedOrigins(origins);
        *r_ = c.coil_rules();
        return *this;
    }
    Nullable<CorsRegistration> allowedOriginPatterns(const Nullable<util::List<String>> &patterns) {
        r_->patterns = detail::list_from(patterns);
        if (r_->default_origins) {
            r_->origins.reset(); // Spring: patterns replace the default "*"
            r_->default_origins = false;
        }
        return *this;
    }
    Nullable<CorsRegistration> allowedMethods(const Nullable<util::List<String>> &methods) {
        r_->methods = detail::list_from(methods);
        r_->default_methods = false;
        return *this;
    }
    Nullable<CorsRegistration> allowedHeaders(const Nullable<util::List<String>> &headers) {
        r_->headers = detail::list_from(headers);
        r_->default_headers = false;
        return *this;
    }
    Nullable<CorsRegistration> exposedHeaders(const Nullable<util::List<String>> &headers) {
        r_->exposed = detail::list_from(headers);
        return *this;
    }
    Nullable<CorsRegistration> allowCredentials(const Nullable<Boolean> &allow) {
        r_->credentials = rt::need(allow, "allowCredentials must not be null");
        return *this;
    }
    Nullable<CorsRegistration> maxAge(const Nullable<Int> &seconds) {
        r_->max_age = rt::need(seconds, "maxAge must not be null");
        return *this;
    }
    Nullable<CorsRegistration> combine(const Nullable<CorsConfiguration> &other) {
        if (!other.is_null()) *r_ = cors::combine(*r_, other.unchecked().coil_rules());
        return *this;
    }

    String coil_str() const { return String("coil.web.CorsRegistration@") + rt::hex(coil_hash()); }
    bool coil_eq(const CorsRegistration &o) const { return r_ == o.r_; }
    Int coil_hash() const { return static_cast<Int>(reinterpret_cast<std::uintptr_t>(r_.get()) >> 4); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<CorsRegistration> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

private:
    std::shared_ptr<cors::Rules> r_;
};

// coil.web.CorsRegistry: what WebMvcConfigurer.addCorsMappings() adds mappings to.
class CorsRegistry : public Object {
public:
    static constexpr bool coil_handle = true;
    static constexpr const char *coil_qualified = "coil.web.CorsRegistry";
    static constexpr const char *coil_simple = "CorsRegistry";
    CorsRegistry() : s_(std::make_shared<std::vector<std::pair<String, std::shared_ptr<cors::Rules>>>>()) {}

    Nullable<CorsRegistration> addMapping(const Nullable<String> &pattern) {
        String p = rt::need(pattern, "pathPattern must not be null");
        if (p.empty() || p[0] != '/') p = "/" + p;
        auto r = std::make_shared<cors::Rules>();
        cors::apply_permit_defaults(*r);
        s_->emplace_back(p, r);
        return CorsRegistration(r);
    }

    // What the mappings are now.
    std::shared_ptr<const cors::Mappings> coil_mappings() const {
        auto m = std::make_shared<cors::Mappings>();
        for (const auto &e : *s_) m->entries.emplace_back(e.first, *e.second);
        return m;
    }

    String coil_str() const { return String("coil.web.CorsRegistry@") + rt::hex(coil_hash()); }
    bool coil_eq(const CorsRegistry &o) const { return s_ == o.s_; }
    Int coil_hash() const { return static_cast<Int>(reinterpret_cast<std::uintptr_t>(s_.get()) >> 4); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<CorsRegistry> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

private:
    std::shared_ptr<std::vector<std::pair<String, std::shared_ptr<cors::Rules>>>> s_;
};

} // namespace web
} // namespace coil

#include <coil/web/resources.hpp>
