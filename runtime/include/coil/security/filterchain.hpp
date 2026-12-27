// The security filter chain: what Spring Security's filters do to a request
// before the dispatcher sees it, and @PreAuthorize / @Secured for methods.
// Part of <coil/security/web.hpp>.
#pragma once

#include <coil/security/websecurity.hpp>

#include <algorithm>
#include <chrono>

namespace coil {
namespace security {

class AuthenticationConfiguration;

namespace detail {

using boot::detail::State;
using RequestPtr = std::shared_ptr<http::detail::RequestData>;

inline const Logger &chain_log() {
    static const Logger log("coil.security.web.FilterChainProxy");
    return log;
}

// ---- Beans by type ---------------------------------------------------------------------

template <class T>
std::vector<Nullable<T> *> beans_of(State &s) {
    std::vector<Nullable<T> *> out;
    for (auto &d : s.beans) {
        if (!d.instance) continue;
        bool match = d.type == std::type_index(typeid(T));
        if constexpr (std::is_base_of_v<Poly, T> && is_poly<T>::value) {
            const Poly *p = !match && d.poly ? d.poly(d.instance) : nullptr;
            match = match || (p && dynamic_cast<const T *>(p) != nullptr);
        }
        if (match) out.push_back(&boot::detail::find_bean<T>(s, &d.name));
    }
    return out;
}

// The one bean of type T, or the @Primary one of several; null if none.
template <class T>
Nullable<T> *bean_of(State &s) {
    std::vector<Nullable<T> *> all = beans_of<T>(s);
    if (all.size() == 1) return all[0];
    if (all.empty()) return nullptr;
    return &boot::detail::find_bean<T>(s, nullptr); // the @Primary one, or the failure Spring reports
}

// ---- Paths -------------------------------------------------------------------------------

using web::detail::path_matches; // Spring's path patterns (web/cors.hpp)

inline bool matches(const Matcher &m, const http::detail::RequestData &r) {
    if (!m.method.empty() && m.method != r.method) return false;
    return m.pattern.empty() || path_matches(m.pattern, r.path);
}

inline bool any_matches(const std::vector<Matcher> &ms, const http::detail::RequestData &r) {
    for (const auto &m : ms) {
        if (matches(m, r)) return true;
    }
    return false;
}

// ---- Sessions ------------------------------------------------------------------------------

struct Session {
    String id;
    std::mutex m;
    Nullable<Authentication> auth;
    String csrf;      // HttpSessionCsrfTokenRepository's token
    String saved_url; // the request that needed a login
    String last_error;
    std::vector<oauth2::detail::Pending> pending; // oauth2Login(): users away at a provider
    std::chrono::steady_clock::time_point last;
};
using SessionPtr = std::shared_ptr<Session>;

class Sessions {
public:
    std::chrono::milliseconds timeout{30 * 60 * 1000};

    SessionPtr find(const String &id) {
        std::lock_guard<std::mutex> lk(m_);
        auto it = all_.find(id);
        if (it == all_.end()) return nullptr;
        auto now = std::chrono::steady_clock::now();
        if (timeout.count() > 0 && now - it->second->last > timeout) {
            all_.erase(it);
            return nullptr;
        }
        it->second->last = now;
        return it->second;
    }
    SessionPtr create() {
        auto s = std::make_shared<Session>();
        s->last = std::chrono::steady_clock::now();
        std::lock_guard<std::mutex> lk(m_);
        sweep(s->last);
        do s->id = upper_hex(crypto::random_bytes(16));
        while (all_.count(s->id));
        all_[s->id] = s;
        return s;
    }
    // Session fixation protection: the same session under a new id.
    void change_id(const SessionPtr &s) {
        std::lock_guard<std::mutex> lk(m_);
        all_.erase(s->id);
        do s->id = upper_hex(crypto::random_bytes(16));
        while (all_.count(s->id));
        all_[s->id] = s;
    }
    void invalidate(const SessionPtr &s) {
        std::lock_guard<std::mutex> lk(m_);
        all_.erase(s->id);
    }

private:
    void sweep(std::chrono::steady_clock::time_point now) {
        if (timeout.count() <= 0 || ++creates_ % 64) return;
        for (auto it = all_.begin(); it != all_.end();) {
            if (now - it->second->last > timeout) it = all_.erase(it);
            else ++it;
        }
    }
    std::mutex m_;
    std::unordered_map<String, SessionPtr> all_;
    unsigned creates_ = 0;
};

inline std::vector<std::pair<String, String>> cookies(const http::detail::RequestData &r) {
    std::vector<std::pair<String, String>> out;
    for (const auto &h : r.headers) {
        if (!http::detail::iequals(h.first, "Cookie")) continue;
        std::size_t i = 0;
        const String &v = h.second;
        while (i < v.size()) {
            std::size_t semi = v.find(';', i);
            String part = boot::detail::trim(v.substr(i, semi == String::npos ? String::npos : semi - i));
            std::size_t eq = part.find('=');
            if (eq != String::npos) out.emplace_back(boot::detail::trim(part.substr(0, eq)), part.substr(eq + 1));
            if (semi == String::npos) break;
            i = semi + 1;
        }
    }
    return out;
}

inline String cookie(const http::detail::RequestData &r, const String &name) {
    for (const auto &c : cookies(r)) {
        if (c.first == name) return c.second;
    }
    return "";
}

inline String expired_cookie(const String &name, const String &path = "/") {
    return name + "=; Max-Age=0; Expires=Thu, 01 Jan 1970 00:00:10 GMT; Path=" + path;
}

// ---- CSRF tokens: Spring's XorCsrfTokenRequestAttributeHandler masks them ---------------------

inline String mask_token(const String &token) {
    crypto::Bytes random = crypto::random_bytes(token.size());
    crypto::Bytes x = random;
    for (std::size_t i = 0; i < token.size(); i++) x[i] = static_cast<char>(random[i] ^ token[i]);
    String b64 = crypto::base64(random + x);
    for (char &c : b64) c = c == '+' ? '-' : c == '/' ? '_' : c;
    return b64;
}

inline bool token_matches(const String &actual, const String &expected) {
    if (expected.empty() || actual.empty()) return false;
    if (same_text(actual, expected)) return true; // sent as the repository holds it
    String b64 = actual;
    for (char &c : b64) c = c == '-' ? '+' : c == '_' ? '/' : c;
    crypto::Bytes raw;
    try {
        raw = crypto::unbase64(b64);
    } catch (const std::exception &) {
        return false;
    }
    if (raw.size() != 2 * expected.size()) return false;
    String token(expected.size(), '\0');
    for (std::size_t i = 0; i < expected.size(); i++) token[i] = static_cast<char>(raw[i] ^ raw[i + expected.size()]);
    return same_text(token, expected);
}

inline String html_escape(const String &s) {
    String out;
    for (char c : s) {
        switch (c) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        case '\'': out += "&#39;"; break;
        default: out += c;
        }
    }
    return out;
}

// ---- Authentication for an application --------------------------------------------------------

// The application's AuthenticationManager when its chain has none of its
// own: from its AuthenticationProvider or UserDetailsService bean, else a
// generated user, as Spring Boot makes one.
struct Global {
    State *s = nullptr;
    std::mutex m;
    bool resolved = false;
    Nullable<AuthenticationManager> manager;
    Nullable<PasswordEncoder> encoder;
    Nullable<UserDetailsService> users; // rememberMe()'s

    void resolve();
};

inline std::shared_ptr<Global> global_of(State *s) {
    static std::mutex m;
    static std::map<State *, std::shared_ptr<Global>> all;
    std::lock_guard<std::mutex> lk(m);
    auto &g = all[s];
    if (!g) {
        g = std::make_shared<Global>();
        g->s = s;
    }
    return g;
}

// AuthenticationConfiguration.getAuthenticationManager(): resolved when first used.
class LazyAuthenticationManager : public LibObject<AuthenticationManager, LazyAuthenticationManager> {
public:
    static constexpr const char *coil_name = "coil.security.ProviderManager";
    LazyAuthenticationManager() = default;
    explicit LazyAuthenticationManager(std::shared_ptr<Global> g) : g_(std::move(g)) {}
    Nullable<Authentication> authenticate(Nullable<Authentication> a) override {
        g_->resolve();
        if (g_->manager.is_null()) {
            throw fail("ProviderNotFoundException", "No AuthenticationProvider found for " +
                                                        String(a.is_null() ? "null" : a.unchecked().coil_class_name()));
        }
        return g_->manager.get("manager").authenticate(a);
    }

private:
    std::shared_ptr<Global> g_;
};

inline Nullable<PasswordEncoder> encoder_of(State &s) {
    if (Nullable<PasswordEncoder> *e = bean_of<PasswordEncoder>(s)) return *e;
    return PasswordEncoderFactories::createDelegatingPasswordEncoder();
}

inline void Global::resolve() {
    std::lock_guard<std::mutex> lk(m);
    if (resolved) return;
    resolved = true;
    encoder = encoder_of(*s);
    if (Nullable<UserDetailsService> *u = bean_of<UserDetailsService>(*s)) users = *u;
    if (Nullable<AuthenticationProvider> *p = bean_of<AuthenticationProvider>(*s)) {
        util::List<AuthenticationProvider> l;
        l.add(*p);
        manager = ProviderManager(l);
        return;
    }
    if (Nullable<UserDetailsService> *u = bean_of<UserDetailsService>(*s)) {
        DaoAuthenticationProvider dao(encoder);
        dao.setUserDetailsService(*u);
        util::List<AuthenticationProvider> l;
        l.add(Nullable<AuthenticationProvider>(dao));
        manager = ProviderManager(l);
        return;
    }
    for (Nullable<AuthenticationManager> *am : beans_of<AuthenticationManager>(*s)) {
        if (!am->is_null() && !dynamic_cast<const LazyAuthenticationManager *>(&am->unchecked())) {
            manager = *am;
            return;
        }
    }
    // Spring Boot makes no user then.
    if (bean_of<jwt::JwtDecoder>(*s) || bean_of<oauth2::ClientRegistrationRepository>(*s)) return;
    for (const auto &p : s->info->props) {
        if (std::strncmp(p.key, "coil.security.oauth2.", 21) == 0) return;
    }
    // Spring Boot's UserDetailsServiceAutoConfiguration.
    String name = s->property_or("coil.security.user.name", "user");
    Nullable<String> configured = s->property("coil.security.user.password");
    String password = configured.is_null() ? random_uuid() : configured.unchecked();
    if (configured.is_null()) {
        static const Logger log("coil.security.UserDetailsServiceAutoConfiguration");
        log.warn("\n\nUsing generated security password: {}\n\nThis generated password is for development use only. "
                 "Your security configuration must be updated before running your application in production.\n",
                 password);
    }
    util::List<String> roles;
    String list = s->property_or("coil.security.user.roles", "");
    std::size_t i = 0;
    while (i < list.size()) {
        std::size_t c = list.find(',', i);
        String r = boot::detail::trim(list.substr(i, c == String::npos ? String::npos : c - i));
        if (!r.empty()) roles.add(r);
        if (c == String::npos) break;
        i = c + 1;
    }
    bool has_encoder = bean_of<PasswordEncoder>(*s) != nullptr;
    bool has_id = password.size() > 2 && password[0] == '{' && password.find('}') != String::npos;
    UserBuilder b;
    b.username(name);
    b.password(has_encoder || has_id ? password : "{noop}" + password);
    b.roles(roles);
    util::List<UserDetails> one;
    one.add(b.build());
    users = InMemoryUserDetailsManager(one);
    DaoAuthenticationProvider dao(encoder);
    dao.setUserDetailsService(users);
    util::List<AuthenticationProvider> l;
    l.add(Nullable<AuthenticationProvider>(dao));
    manager = ProviderManager(l);
}

// ---- The chain of one SecurityFilterChain --------------------------------------------------------

struct Chain {
    std::shared_ptr<const Config> c;
    bool cors = false; // http.cors(), or the application's one CorsConfigurationSource bean
    Nullable<web::CorsConfigurationSource> cors_source;
    Nullable<AuthenticationManager> manager;
    Nullable<jwt::JwtDecoder> decoder;
    jwt::JwtAuthenticationConverter converter;
    Nullable<oauth2::ClientRegistrationRepository> clients; // oauth2Login()
    Nullable<oauth2::detail::PlainUsers> users;
    Nullable<oauth2::detail::OidcUsers> oidc_users;
    Nullable<UserDetailsService> remembered; // rememberMe(): the users
    String remember_key;
};

class Engine;

// The request being handled: for handler parameters (CsrfToken).
struct Call;
inline Call *&current_call() {
    thread_local Call *c = nullptr;
    return c;
}
inline bool &in_chain() {
    thread_local bool b = false;
    return b;
}

inline bool pass_security_exceptions(const std::exception &e) {
    return in_chain() && (is_authentication_error(e) || is_access_denied(e));
}

class Engine {
public:
    explicit Engine(State *s) : s(s) {}
    State *s;
    std::vector<Chain> chains;
    std::vector<Nullable<http::Filter> *> servlet_filters; // Filter beans
    Sessions sessions;

    web::Response handle(const RequestPtr &req);
    // The Filter beans, then the dispatcher: what comes after the security chain.
    void app(const RequestPtr &req, web::Response &resp, std::size_t k = 0);
};

struct Call {
    Engine &e;
    Chain &ch;
    const Config &c;
    RequestPtr req;
    web::Response resp;
    SessionPtr session;
    bool session_cookie = false; // a new session (or id) to tell the client about
    std::vector<String> set_cookies;
    String csrf_cookie_token; // CookieCsrfTokenRepository: the token in force
    bool bearer = false;      // authenticated (or tried) with a bearer token
    web::cors::Headers cors_headers; // CorsFilter's: kept when a later filter answers instead
    struct Step {
        int key;
        std::function<void(std::size_t)> run;
    };
    std::vector<Step> steps;

    Call(Engine &e, Chain &ch, RequestPtr r) : e(e), ch(ch), c(*ch.c), req(std::move(r)) {}

    bool may_create_session() const { return c.session_policy == "IF_REQUIRED" || c.session_policy == "ALWAYS"; }
    bool uses_sessions() const { return c.session_policy != "STATELESS"; }

    SessionPtr need_session() {
        if (!session) {
            session = e.sessions.create();
            session_cookie = true;
        }
        return session;
    }

    Nullable<Authentication> auth() const { return SecurityContextHolder::authentication(); }

    String host_url() const {
        const String *host = req->header("Host");
        return host ? "http://" + *host : String();
    }

    void redirect(const String &location) {
        resp = web::Response();
        resp.status = 302;
        resp.headers.emplace_back("Location", location);
    }

    // An error status, with Spring Boot's error body if /error would let the
    // user see it: an anonymous user's error dispatch is refused too.
    void error(Int status) {
        resp = web::Response();
        if (is_authenticated(auth())) web::detail::error_response(resp, status, req->path);
        else resp.status = status;
    }

    // ---- The program's handlers ----
    using Error = std::exception_ptr;
    static Error error_of(const char *type, const String &message) { return std::make_exception_ptr(fail(type, message)); }
    http::Request request() const { return http::Request(req); }
    http::Response response() { return http::Response(&resp, req->path); }
    template <class H>
    static H &handler(const Nullable<H> &h) {
        return const_cast<H &>(h.unchecked());
    }
    // An error page of the program: its handler for `page`, answering with
    // `status` unless it sets another.
    void forward(const String &page, Int status) {
        auto r = std::make_shared<http::detail::RequestData>(*req);
        // The page is a GET of its own: it has no body, and reads none.
        r->unread.reset();
        r->multipart = false;
        r->uploads.clear();
        r->body_error = nullptr;
        r->body.clear();
        std::size_t q = page.find('?');
        r->method = "GET";
        r->path = page.substr(0, q);
        web::Response got = web::dispatch(e.s->routes, r, e.s->errors, e.s->cors.get(), &resp.headers);
        if (got.status == 200) got.status = status;
        resp = std::move(got);
    }

    // ---- CSRF ----
    String header_name() const {
        return c.csrf_repo.is_null() || !c.csrf_repo.unchecked().cookie()
                   ? String("X-CSRF-TOKEN")
                   : static_cast<const CookieCsrfTokenRepository &>(c.csrf_repo.unchecked()).header_;
    }
    String param_name() const {
        return c.csrf_repo.is_null() || !c.csrf_repo.unchecked().cookie()
                   ? String("_csrf")
                   : static_cast<const CookieCsrfTokenRepository &>(c.csrf_repo.unchecked()).param_;
    }
    const CookieCsrfTokenRepository *cookie_repo() const {
        return !c.csrf_repo.is_null() && c.csrf_repo.unchecked().cookie()
                   ? static_cast<const CookieCsrfTokenRepository *>(&c.csrf_repo.unchecked())
                   : nullptr;
    }
    // The token in force, made if there is none yet.
    String csrf_token() {
        if (const auto *r = cookie_repo()) {
            if (csrf_cookie_token.empty()) set_csrf_cookie(*r, random_uuid());
            return csrf_cookie_token;
        }
        SessionPtr s = need_session();
        std::lock_guard<std::mutex> lk(s->m);
        if (s->csrf.empty()) s->csrf = random_uuid();
        return s->csrf;
    }
    void set_csrf_cookie(const CookieCsrfTokenRepository &r, const String &token) {
        csrf_cookie_token = token;
        set_cookies.push_back(r.name_ + "=" + token + r.cookie_attributes());
    }
    void rotate_csrf() {
        if (!c.csrf) return;
        if (const auto *r = cookie_repo()) {
            set_csrf_cookie(*r, random_uuid());
        } else if (session) {
            std::lock_guard<std::mutex> lk(session->m);
            session->csrf = random_uuid();
        }
    }
    void clear_csrf() {
        if (const auto *r = cookie_repo()) {
            csrf_cookie_token.clear();
            set_cookies.push_back(expired_cookie(r->name_, r->path_));
        } else if (session) {
            std::lock_guard<std::mutex> lk(session->m);
            session->csrf.clear();
        }
    }

    // ---- The steps ----
    void proceed(std::size_t i) {
        if (i == steps.size()) {
            e.app(req, resp);
            return;
        }
        steps[i].run(i + 1);
    }

    // CorsFilter: answers preflight requests itself, before they need a login.
    void cors_step(std::size_t next) {
        if (!ch.cors) return proceed(next);
        std::optional<web::cors::Rules> config;
        if (!ch.cors_source.is_null()) {
            Nullable<web::CorsConfiguration> got =
                const_cast<web::CorsConfigurationSource &>(ch.cors_source.unchecked()).getCorsConfiguration(http::Request(req));
            if (!got.is_null()) config = got.unchecked().coil_rules();
        } else {
            config = web::cors_config(web::lookup(e.s->routes, *req), e.s->cors.get(), *req); // the dispatcher's
        }
        if (config) web::cors::validate_credentials(*config);
        if (!web::cors::process(config ? &*config : nullptr, *req, resp) || web::cors::is_preflight(*req)) return;
        cors_headers = resp.headers;
        proceed(next);
    }

    void csrf_step(std::size_t next) {
        if (!c.csrf) return proceed(next);
        String expected;
        if (const auto *r = cookie_repo()) {
            expected = cookie(*req, r->name_);
            if (expected.empty()) set_csrf_cookie(*r, random_uuid());
            else csrf_cookie_token = expected;
        } else if (session) {
            std::lock_guard<std::mutex> lk(session->m);
            expected = session->csrf;
        }
        const String &m = req->method;
        bool safe = m == "GET" || m == "HEAD" || m == "TRACE" || m == "OPTIONS";
        const String *authz = req->header("Authorization");
        bool bearer_request = c.jwt && authz && istarts(*authz, "Bearer ");
        if (safe || any_matches(c.csrf_ignoring, *req) || bearer_request) return proceed(next);
        String actual;
        if (const String *h = req->header(header_name())) actual = *h;
        else {
            // A multipart body isn't read for a token: it would let anyone
            // fill the disk. Its token is in the header or the URL.
            if (!req->multipart) req->try_load();
            std::vector<String> v = req->param_values(param_name());
            if (!v.empty()) actual = v[0];
        }
        if (expected.empty() || !token_matches(actual, expected)) {
            denied(false, expected.empty() || actual.empty()
                              ? error_of("MissingCsrfTokenException",
                                         "Could not verify the provided CSRF token because no token was found to compare.")
                              : error_of("InvalidCsrfTokenException",
                                         "Invalid CSRF Token '" + actual + "' was found on the request parameter '" +
                                             param_name() + "' or header '" + header_name() + "'."));
            return;
        }
        proceed(next);
    }

    void logout_step(std::size_t next) {
        if (!c.logout || req->path != c.logout_url || (c.csrf && req->method != "POST")) return proceed(next);
        Nullable<Authentication> who = auth();
        for (const auto &h : c.logout_handlers) handler(h).logout(request(), response(), who);
        if (c.csrf) clear_csrf();
        if (c.remember.on) forget();
        if (session && c.invalidate) {
            e.sessions.invalidate(session);
            session.reset();
            session_cookie = false;
        }
        if (c.clear_auth) SecurityContextHolder::set(null);
        for (const String &name : c.delete_cookies) set_cookies.push_back(expired_cookie(name));
        if (c.logout_success_handler.is_null()) redirect(c.logout_success);
        else handler(c.logout_success_handler).onLogoutSuccess(request(), response(), who);
    }

    // ---- rememberMe(): Spring's TokenBasedRememberMeServices ----
    // The cookie: base64(name:expiry:SHA256:signature), signed with the user's
    // stored password too, so that changing it makes the cookie invalid.
    String remember_signature(const String &name, const String &expiry, const String &password) const {
        return crypto::hex(crypto::sha256(name + ":" + expiry + ":" + password + ":" + ch.remember_key));
    }
    String remember_attributes() const {
        const auto &r = c.remember;
        return (r.domain.empty() ? String() : "; Domain=" + r.domain) + "; Path=/" + (r.secure ? "; Secure" : "") + "; HttpOnly";
    }
    static std::int64_t now_ms() {
        using namespace std::chrono;
        return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
    }
    void forget() {
        set_cookies.push_back(c.remember.cookie + "=; Max-Age=0; Expires=Thu, 01 Jan 1970 00:00:10 GMT" +
                              remember_attributes());
    }
    void remember(Nullable<Authentication> a) {
        if (!c.remember.on) return;
        if (!c.remember.always) {
            String asked = param(c.remember.param);
            for (char &k : asked) k = static_cast<char>(std::tolower(static_cast<unsigned char>(k)));
            if (asked != "true" && asked != "on" && asked != "yes" && asked != "1") return;
        }
        String name = rt::str(a.get("authentication").getName());
        Nullable<UserDetails> user;
        try {
            user = ch.remembered.get("userDetailsService").loadUserByUsername(name);
        } catch (const std::exception &ex) {
            if (!is_authentication_error(ex)) throw;
            return; // logged in in a way that this service doesn't know
        }
        Nullable<String> password = user.get("user").getPassword();
        if (password.is_null()) return;
        // A negative validity: until the browser closes, and two weeks at most.
        std::int64_t seconds = c.remember.seconds < 0 ? 14 * 24 * 60 * 60 : c.remember.seconds;
        String expiry = std::to_string(now_ms() + seconds * 1000);
        String token = oauth2::detail::encode(name) + ":" + expiry + ":SHA256:" + remember_signature(name, expiry, password.unchecked());
        String b64 = crypto::base64(token);
        while (!b64.empty() && b64.back() == '=') b64.pop_back();
        set_cookies.push_back(c.remember.cookie + "=" + b64 +
                              (c.remember.seconds < 0 ? String() : "; Max-Age=" + std::to_string(c.remember.seconds)) +
                              remember_attributes());
    }
    // The user that a cookie stands for, or null.
    Nullable<Authentication> remembered(const String &value) {
        String text;
        try {
            text = crypto::unbase64(value);
        } catch (const std::exception &) {
            return null;
        }
        std::vector<String> part(1);
        for (char k : text) {
            if (k == ':') part.emplace_back();
            else part.back() += k;
        }
        if (part.size() != 4 || part[2] != "SHA256") return null;
        if (part[1].empty() || part[1].size() > 18 || part[1].find_first_not_of("0123456789") != String::npos) return null;
        if (std::stoll(part[1]) < now_ms()) return null;
        String name = http::detail::url_decode(part[0], true);
        Nullable<UserDetails> user;
        try {
            user = ch.remembered.get("userDetailsService").loadUserByUsername(name);
        } catch (const std::exception &ex) {
            if (!is_authentication_error(ex)) throw;
            return null;
        }
        if (user.is_null()) return null;
        UserDetails &u = user.get("user");
        Nullable<String> password = u.getPassword();
        if (password.is_null() || !same_text(part[3], remember_signature(rt::str(u.getUsername()), part[1], password.unchecked()))) {
            return null;
        }
        for (Nullable<Boolean> ok : {u.isAccountNonLocked(), u.isEnabled(), u.isAccountNonExpired(), u.isCredentialsNonExpired()}) {
            if (ok.is_null() || !ok.unchecked()) return null;
        }
        RememberMeAuthenticationToken token(ch.remember_key, any(u), u.getAuthorities());
        token.setDetails(details());
        return token;
    }
    void remember_step(std::size_t next) {
        if (!c.remember.on || !auth().is_null()) return proceed(next);
        String value = cookie(*req, c.remember.cookie);
        if (value.empty()) return proceed(next);
        Nullable<Authentication> a = remembered(value);
        if (a.is_null()) {
            forget();
            return proceed(next);
        }
        SecurityContextHolder::set(a);
        if (may_create_session() || (session && uses_sessions())) {
            SessionPtr s = need_session();
            std::lock_guard<std::mutex> lk(s->m);
            s->auth = a;
        }
        proceed(next);
    }

    void form_step(std::size_t next) {
        if (!c.form && !c.oauth2_login.on) return proceed(next);
        if (c.form && req->method == "POST" && req->path == c.login_processing) return login();
        if (!c.custom_login_page && req->method == "GET" && req->path == "/login") return login_page();
        if (!c.custom_login_page && c.logout && req->method == "GET" && req->path == c.logout_url) return logout_page();
        proceed(next);
    }

    String param(const String &name) {
        // Those not logged in get here too (the login, an OAuth2 callback), so
        // no more is read for them than the fields of a form may have.
        if (req->unread && req->multipart && req->limits->max_form >= 0 &&
            web::detail::over(req->limits->max_request, req->limits->max_form)) {
            auto capped = std::make_shared<web::detail::UploadLimits>(*req->limits);
            capped->max_request = capped->max_form;
            req->limits = capped;
        }
        req->try_load();
        std::vector<String> v = req->param_values(name);
        return v.empty() ? String() : v[0];
    }

    Nullable<Any> details() {
        return any(WebAuthenticationDetails(req->remote, session ? Nullable<String>(session->id) : Nullable<String>()));
    }

    void login() {
        String user = boot::detail::trim(param(c.username_param)), pass = param(c.password_param);
        UsernamePasswordAuthenticationToken token(any(user), any(pass));
        token.setDetails(details());
        Nullable<Authentication> result;
        try {
            result = ch.manager.get("authenticationManager").authenticate(token);
        } catch (const std::exception &ex) {
            if (!is_authentication_error(ex)) throw;
            return login_failed(c.after_form, ex);
        }
        logged_in(c.after_form, result, true);
    }

    void login_failed(const AfterLogin &after, const std::exception &ex) {
        SecurityContextHolder::set(null);
        if (may_create_session() || session) {
            SessionPtr s = need_session();
            std::lock_guard<std::mutex> lk(s->m);
            s->last_error = message_of(ex);
        }
        if (c.remember.on) forget();
        if (after.failure_handler.is_null()) redirect(after.failure_url);
        else handler_calls().failed(handler(after.failure_handler), request(), response(), std::current_exception());
    }

    // local: one of the application's own users, whom rememberMe() can remember.
    void logged_in(const AfterLogin &after, Nullable<Authentication> result, bool local) {
        String target = after.success_url;
        if (uses_sessions()) {
            if (session) {
                e.sessions.change_id(session);
                session_cookie = true;
            } else if (may_create_session()) {
                need_session();
            }
        }
        if (session) {
            std::lock_guard<std::mutex> lk(session->m);
            session->auth = result;
            session->last_error.clear();
            if (!after.always_success && !session->saved_url.empty()) target = session->saved_url;
            if (after.success_handler.is_null()) session->saved_url.clear();
        }
        rotate_csrf();
        SecurityContextHolder::set(result);
        if (local) remember(result);
        if (after.success_handler.is_null()) redirect(target);
        else handler(after.success_handler).onAuthenticationSuccess(request(), response(), result);
    }

    // ---- oauth2Login() ----
    std::vector<oauth2::ClientRegistration> clients() const {
        return c.oauth2_login.on ? ch.clients.unchecked().listed() : std::vector<oauth2::ClientRegistration>();
    }
    Nullable<oauth2::ClientRegistration> client(const char *prefix) {
        const std::size_t n = std::strlen(prefix);
        if (!c.oauth2_login.on || req->method != "GET" || req->path.compare(0, n, prefix) != 0) return null;
        String id = req->path.substr(n);
        if (id.empty() || id.find('/') != String::npos) return null;
        return handler(ch.clients).findByRegistrationId(id);
    }
    // To the provider.
    void oauth2_redirect_step(std::size_t next) {
        Nullable<oauth2::ClientRegistration> r = client("/oauth2/authorization/");
        if (r.is_null()) return proceed(next);
        oauth2::detail::Pending p;
        String url;
        try {
            url = oauth2::detail::authorization_url(r.unchecked().data(), host_url(), p);
        } catch (const std::exception &ex) {
            if (!is_authentication_error(ex)) throw;
            return login_failed(c.oauth2_login.after, ex);
        }
        SessionPtr s = need_session();
        {
            std::lock_guard<std::mutex> lk(s->m);
            if (s->pending.size() >= 8) s->pending.erase(s->pending.begin()); // begun and left
            s->pending.push_back(p);
        }
        redirect(url);
    }
    // And back, with a code.
    void oauth2_code_step(std::size_t next) {
        Nullable<oauth2::ClientRegistration> r = client("/login/oauth2/code/");
        if (r.is_null()) return proceed(next);
        String state = param("state"), code = param("code"), failed = param("error");
        if (state.empty() || (code.empty() && failed.empty())) return proceed(next);
        try {
            oauth2::detail::Pending p;
            if (session) { // each state works once
                std::lock_guard<std::mutex> lk(session->m);
                auto &all = session->pending;
                for (std::size_t i = 0; i < all.size(); i++) {
                    if (!same_text(all[i].state, state) || all[i].registration != r.unchecked().data().id) continue;
                    p = all[i];
                    all.erase(all.begin() + static_cast<std::ptrdiff_t>(i));
                    break;
                }
            }
            if (p.state.empty()) throw oauth2::detail::error("authorization_request_not_found", "");
            if (!failed.empty()) throw oauth2::detail::error(failed, param("error_description"));
            oauth2::OAuth2AuthenticationToken token =
                oauth2::detail::log_in(r.unchecked(), p, code, ch.users, ch.oidc_users);
            token.setDetails(details());
            logged_in(c.oauth2_login.after, token, false);
        } catch (const std::exception &ex) {
            if (!is_authentication_error(ex)) throw;
            login_failed(c.oauth2_login.after, ex);
        }
    }

    String hidden_csrf() {
        if (!c.csrf) return "";
        return "<input name=\"" + param_name() + "\" type=\"hidden\" value=\"" + html_escape(mask_token(csrf_token())) +
               "\" />\n";
    }

    void html(const String &body) {
        resp = web::Response();
        resp.has_body = true;
        resp.body = body;
        resp.content_type = "text/html;charset=UTF-8";
    }

    static String page_head(const char *title) {
        return String("<!DOCTYPE html>\n<html lang=\"en\">\n  <head>\n    <meta charset=\"utf-8\">\n"
                      "    <meta name=\"viewport\" content=\"width=device-width, initial-scale=1, shrink-to-fit=no\">\n"
                      "    <title>") +
               title + "</title>\n  </head>\n  <body>\n    <div class=\"content\">\n";
    }

    void login_page() {
        String error;
        bool has_error = false, logged_out = false;
        for (const auto &p : req->params) {
            if (p.first == "error") has_error = true;
            if (p.first == "logout") logged_out = true;
        }
        if (has_error && session) {
            std::lock_guard<std::mutex> lk(session->m);
            error = session->last_error;
        }
        String b = page_head("Please sign in");
        if (c.form) {
            b += "      <form class=\"login-form\" method=\"post\" action=\"" + html_escape(c.login_processing) + "\">\n"
                 "        <h2>Please sign in</h2>\n";
        }
        auto alerts = [&] {
            if (has_error) {
                b += "        <div class=\"alert alert-danger\" role=\"alert\">" +
                     html_escape(error.empty() ? String("Bad credentials") : error) + "</div>\n";
            }
            if (logged_out) b += "        <div class=\"alert alert-success\" role=\"alert\">You have been signed out</div>\n";
        };
        if (c.form) alerts();
        if (c.form) {
            b += "        <p>\n          <label for=\"username\">Username</label>\n"
                 "          <input type=\"text\" id=\"username\" name=\"" + html_escape(c.username_param) +
                 "\" placeholder=\"Username\" required autofocus>\n        </p>\n"
                 "        <p>\n          <label for=\"password\">Password</label>\n"
                 "          <input type=\"password\" id=\"password\" name=\"" + html_escape(c.password_param) +
                 "\" placeholder=\"Password\" required>\n        </p>\n" +
                 (c.remember.on ? "        <p><input type='checkbox' name='" + html_escape(c.remember.param) +
                                      "'/> Remember me on this computer.</p>\n"
                                : String()) +
                 hidden_csrf() + "        <button type=\"submit\" class=\"primary\">Sign in</button>\n      </form>\n";
        }
        if (c.oauth2_login.on) {
            b += "      <h2>Login with OAuth 2.0</h2>\n";
            if (!c.form) alerts();
            b += "      <table class=\"table table-striped\">\n";
            for (const auto &r : clients()) {
                b += "        <tr><td><a href=\"/oauth2/authorization/" + oauth2::detail::encode(r.data().id) + "\">" +
                     html_escape(r.data().name) + "</a></td></tr>\n";
            }
            b += "      </table>\n";
        }
        b += "    </div>\n  </body>\n</html>";
        html(b);
    }

    void logout_page() {
        String b = page_head("Confirm Log Out?");
        b += "      <form class=\"logout-form\" method=\"post\" action=\"" + html_escape(c.logout_url) + "\">\n"
             "        <h2>Are you sure you want to log out?</h2>\n" +
             hidden_csrf() + "        <button class=\"primary\" type=\"submit\">Log Out</button>\n      </form>\n"
             "    </div>\n  </body>\n</html>";
        html(b);
    }

    void bearer_step(std::size_t next) {
        const String *authz = req->header("Authorization");
        if (!c.jwt || !authz || !istarts(*authz, "Bearer ")) return proceed(next);
        bearer = true;
        String token = boot::detail::trim(authz->substr(7));
        bool ok = !token.empty();
        for (char k : token) ok = ok && (std::isalnum(static_cast<unsigned char>(k)) || std::strchr("-._~+/=", k));
        if (!ok) return bearer_failed("Bearer token is malformed");
        Nullable<jwt::Jwt> decoded;
        try {
            decoded = ch.decoder.get("jwtDecoder").decode(token);
        } catch (const std::exception &ex) {
            if (type_of(ex) == "JwtException") throw; // the keys can't be had: not the caller's fault
            String m = message_of(ex);
            return bearer_failed(m.empty() ? String(ex.what()) : m);
        }
        SecurityContextHolder::set(Nullable<Authentication>(ch.converter.convert(decoded)));
        proceed(next);
    }

    void bearer_failed(const String &why) {
        SecurityContextHolder::set(null);
        if (!c.bearer_entry_point.is_null()) {
            handler_calls().commence(handler(c.bearer_entry_point), request(), response(),
                                     error_of("InvalidBearerTokenException", why));
            return;
        }
        resp = web::Response();
        resp.status = 401;
        resp.headers.emplace_back("WWW-Authenticate", "Bearer error=\"invalid_token\", error_description=\"" + why +
                                                          "\", error_uri=\"https://tools.ietf.org/html/rfc6750#section-3.1\"");
    }

    void basic_step(std::size_t next) {
        const String *authz = req->header("Authorization");
        if (!c.basic || !authz || !istarts(*authz, "Basic ")) return proceed(next);
        String decoded;
        try {
            decoded = crypto::unbase64(boot::detail::trim(authz->substr(6)));
        } catch (const std::exception &) {
            return basic_failed(error_of("BadCredentialsException", "Failed to decode basic authentication token"));
        }
        std::size_t colon = decoded.find(':');
        if (colon == String::npos) return basic_failed(error_of("BadCredentialsException", "Invalid basic authentication token"));
        String user = decoded.substr(0, colon), pass = decoded.substr(colon + 1);
        Nullable<Authentication> current = auth();
        if (is_authenticated(current) && rt::str(current.get("authentication").getName()) == user &&
            dynamic_cast<const UsernamePasswordAuthenticationToken *>(&current.unchecked())) {
            return proceed(next);
        }
        UsernamePasswordAuthenticationToken token(any(user), any(pass));
        token.setDetails(details());
        Nullable<Authentication> result;
        try {
            result = ch.manager.get("authenticationManager").authenticate(token);
        } catch (const std::exception &ex) {
            if (!is_authentication_error(ex)) throw;
            return basic_failed(std::current_exception());
        }
        SecurityContextHolder::set(result);
        remember(result);
        if (may_create_session() || (session && uses_sessions())) {
            SessionPtr s = need_session();
            std::lock_guard<std::mutex> lk(s->m);
            s->auth = result;
        }
        proceed(next);
    }

    void basic_failed(const Error &why) {
        SecurityContextHolder::set(null);
        if (c.remember.on) forget();
        basic_entry(why);
    }

    void basic_entry(const Error &why) {
        if (!c.basic_entry_point.is_null()) {
            handler_calls().commence(handler(c.basic_entry_point), request(), response(), why);
            return;
        }
        error(401);
        resp.headers.emplace_back("WWW-Authenticate", "Basic realm=\"" + c.realm + "\"");
    }

    void anonymous_step(std::size_t next) {
        if (c.anonymous && auth().is_null()) {
            SecurityContextHolder::set(Nullable<Authentication>(AnonymousAuthenticationToken(
                String("anonymous"), any(String("anonymousUser")), authorities({"ROLE_ANONYMOUS"}))));
        }
        proceed(next);
    }

    void translation_step(std::size_t next) {
        try {
            proceed(next);
        } catch (const std::exception &ex) {
            if (is_authentication_error(ex)) {
                SecurityContextHolder::set(null);
                commence(std::current_exception());
            } else if (is_access_denied(ex)) {
                Nullable<Authentication> a = auth();
                if (a.is_null() || is_anonymous(a) || is_remembered(a)) {
                    commence(error_of("InsufficientAuthenticationException",
                                      "Full authentication is required to access this resource"));
                } else {
                    denied(true, std::current_exception());
                }
            } else {
                throw;
            }
        }
    }

    bool granted(const Rule &r) {
        Nullable<Authentication> a = auth();
        switch (r.access) {
        case Access::Permit: return true;
        case Access::Deny: return false;
        case Access::Authenticated: return is_authenticated(a);
        case Access::FullyAuthenticated: return is_authenticated(a) && !is_remembered(a);
        case Access::RememberMe: return is_remembered(a);
        case Access::Anonymous: return is_anonymous(a);
        case Access::Authority: {
            if (a.is_null()) return false;
            Nullable<Boolean> ok = a.get("authentication").isAuthenticated();
            if (ok.is_null() || !ok.unchecked()) return false;
            for (const String &n : authority_names(a)) {
                if (std::find(r.authorities.begin(), r.authorities.end(), n) != r.authorities.end()) return true;
            }
            return false;
        }
        }
        return false;
    }

    void authorization_step(std::size_t next) {
        if (!c.authorize) return proceed(next);
        const Rule *rule = nullptr;
        for (const auto &r : c.first_rules) {
            if (!rule && any_matches(r.matchers, *req)) rule = &r;
        }
        for (const auto &r : c.rules) {
            if (!rule && (r.matchers.empty() || any_matches(r.matchers, *req))) rule = &r;
        }
        if (!rule || !granted(*rule)) throw fail("AuthorizationDeniedException", "Access Denied");
        proceed(next);
    }

    bool wants_html() const {
        const String *accept = req->header("Accept");
        const String *xhr = req->header("X-Requested-With");
        if (xhr && *xhr == "XMLHttpRequest") return false;
        return accept && accept->find("text/html") != String::npos;
    }

    // Spring's AuthenticationEntryPoints: what an anonymous user is told.
    void commence(const Error &why) {
        if (!c.entry_point.is_null()) {
            if (c.form || c.oauth2_login.on) save_request();
            handler_calls().commence(handler(c.entry_point), request(), response(), why);
            return;
        }
        if ((c.form || c.oauth2_login.on) && (wants_html() || (!c.basic && !c.jwt))) return login_entry();
        if (c.jwt && (bearer || !c.basic)) {
            if (!c.bearer_entry_point.is_null()) {
                handler_calls().commence(handler(c.bearer_entry_point), request(), response(), why);
                return;
            }
            resp = web::Response();
            resp.status = 401;
            resp.headers.emplace_back("WWW-Authenticate", "Bearer");
            return;
        }
        if (c.basic) return basic_entry(why);
        error(403);
    }

    // HttpSessionRequestCache: the page to return to after the login.
    void save_request() {
        bool save = req->method == "GET" && !(req->header("X-Requested-With") &&
                                               *req->header("X-Requested-With") == "XMLHttpRequest");
        if (save && may_create_session()) {
            SessionPtr s = need_session();
            std::lock_guard<std::mutex> lk(s->m);
            s->saved_url = host_url() + req->path + "?" + (req->has_query ? req->query + "&" : String()) + "continue";
        }
    }

    void login_entry() {
        save_request();
        std::vector<oauth2::ClientRegistration> only = clients();
        if (!c.form && !c.custom_login_page && only.size() == 1) {
            return redirect(host_url() + "/oauth2/authorization/" + oauth2::detail::encode(only[0].data().id));
        }
        redirect(host_url() + c.login_page);
    }

    // Spring's AccessDeniedHandlers.
    void denied(bool authenticated, const Error &why) {
        const Nullable<AccessDeniedHandler> &own =
            c.denied_handler.is_null() && bearer ? c.bearer_denied_handler : c.denied_handler;
        if (!own.is_null()) {
            handler_calls().denied(handler(own), request(), response(), why);
            return;
        }
        if (!c.access_denied_page.empty()) return forward(c.access_denied_page, 403);
        if (bearer && authenticated) {
            resp = web::Response();
            resp.status = 403;
            resp.headers.emplace_back("WWW-Authenticate",
                                      "Bearer error=\"insufficient_scope\", error_description=\"The request requires "
                                      "higher privileges than provided by the access token.\", "
                                      "error_uri=\"https://tools.ietf.org/html/rfc6750#section-3.1\"");
            return;
        }
        error(403);
    }

    // Security headers, cookies: on every response of the chain.
    void finish() {
        std::size_t at = 0;
        for (const auto &h : cors_headers) {
            if (std::find(resp.headers.begin(), resp.headers.end(), h) == resp.headers.end()) {
                resp.headers.insert(resp.headers.begin() + static_cast<std::ptrdiff_t>(at++), h);
            }
        }
        for (const String &sc : set_cookies) resp.headers.emplace_back("Set-Cookie", sc);
        if (session_cookie && session) resp.headers.emplace_back("Set-Cookie", "JSESSIONID=" + session->id + "; Path=/; HttpOnly");
        if (!c.headers) return;
        auto has = [&](const char *n) {
            for (const auto &h : resp.headers) {
                if (http::detail::iequals(h.first, n)) return true;
            }
            return false;
        };
        if (c.content_type_options && !has("X-Content-Type-Options")) resp.headers.emplace_back("X-Content-Type-Options", "nosniff");
        if (c.xss && !has("X-XSS-Protection")) resp.headers.emplace_back("X-XSS-Protection", "0");
        if (c.cache_control && !has("Cache-Control") && !has("Pragma") && !has("Expires")) {
            resp.headers.emplace_back("Cache-Control", "no-cache, no-store, max-age=0, must-revalidate");
            resp.headers.emplace_back("Pragma", "no-cache");
            resp.headers.emplace_back("Expires", "0");
        }
        if (!c.frame_options.empty() && !has("X-Frame-Options")) resp.headers.emplace_back("X-Frame-Options", c.frame_options);
    }

    web::Response run();
};

inline web::Response Call::run() {
    using Fn = void (Call::*)(std::size_t);
    static const Fn builtin[] = {nullptr,
                                 &Call::cors_step,
                                 &Call::csrf_step,
                                 &Call::logout_step,
                                 &Call::oauth2_redirect_step,
                                 &Call::oauth2_code_step,
                                 &Call::form_step,
                                 &Call::bearer_step,
                                 &Call::basic_step,
                                 &Call::remember_step,
                                 &Call::anonymous_step,
                                 &Call::translation_step,
                                 &Call::authorization_step};
    for (int i = 1; i < static_cast<int>(std::size(builtin)); i++) {
        Fn f = builtin[i];
        steps.push_back({i * 10, [this, f](std::size_t next) { (this->*f)(next); }});
    }
    for (const auto &spec : c.filters) {
        int key = spec.anchor * 10 + (spec.where < 0 ? -5 : spec.where == 0 ? 1 : 5);
        const Nullable<http::Filter> *filter = &spec.filter;
        steps.push_back({key, [this, filter](std::size_t next) {
                             auto rest = std::make_shared<http::FilterChain::Next>(
                                 [this, next](Nullable<http::Request>, Nullable<http::Response>) { proceed(next); });
                             const_cast<http::Filter &>(filter->unchecked())
                                 .doFilter(http::Request(req), http::Response(&resp, req->path), http::FilterChain(rest));
                         }});
    }
    std::stable_sort(steps.begin(), steps.end(), [](const Step &a, const Step &b) { return a.key < b.key; });

    // SecurityContextHolderFilter: the context of the session, if any.
    SecurityContextHolder::clearContext();
    if (uses_sessions()) {
        String id = cookie(*req, "JSESSIONID");
        if (!id.empty()) session = e.sessions.find(id);
        if (session) {
            std::lock_guard<std::mutex> lk(session->m);
            SecurityContextHolder::set(session->auth);
        }
        if (!session && c.session_policy == "ALWAYS") need_session();
    }
    current_session_id() = session ? Nullable<String>(session->id) : Nullable<String>();
    try {
        proceed(0);
    } catch (const std::exception &ex) {
        chain_log().error("Request processing failed: {} [{} {}]", String(ex.what()), req->method, req->path);
        resp = web::Response();
        web::detail::error_response(resp, 500, req->path);
    }
    finish();
    return std::move(resp);
}

inline void Engine::app(const RequestPtr &req, web::Response &resp, std::size_t k) {
    if (k == servlet_filters.size()) {
        web::Response r = web::dispatch(s->routes, req, s->errors, s->cors.get(), &resp.headers);
        r.headers.insert(r.headers.begin(), resp.headers.begin(), resp.headers.end());
        resp = std::move(r);
        return;
    }
    auto rest = std::make_shared<http::FilterChain::Next>(
        [this, req, &resp, k](Nullable<http::Request>, Nullable<http::Response>) { app(req, resp, k + 1); });
    servlet_filters[k]->get("filter").doFilter(http::Request(req), http::Response(&resp, req->path),
                                               http::FilterChain(rest));
}

// A StreamingResponseBody runs after the chain, with the security context that
// the handler had, as Spring Security's async support gives it.
inline void keep_context(web::Response &resp) {
    if (!resp.payload || !resp.payload->stream) return;
    Nullable<Authentication> auth = SecurityContextHolder::authentication();
    auto body = resp.payload->stream;
    resp.payload->stream = [auth, body](Nullable<io::OutputStream> out) {
        struct Clear {
            ~Clear() { SecurityContextHolder::clearContext(); }
        } clear;
        SecurityContextHolder::set(auth);
        body(std::move(out));
    };
}

inline web::Response Engine::handle(const RequestPtr &req) {
    Chain *chain = nullptr;
    for (auto &ch : chains) {
        if (ch.c->security_matchers.empty() || any_matches(ch.c->security_matchers, *req)) {
            chain = &ch;
            break;
        }
    }
    struct Scope {
        bool saved_in;
        Call *saved_call;
        Scope() : saved_in(in_chain()), saved_call(current_call()) {}
        ~Scope() {
            in_chain() = saved_in;
            current_call() = saved_call;
            current_session_id() = null;
            SecurityContextHolder::clearContext();
        }
    } scope;
    if (!chain) {
        web::Response resp;
        try {
            app(req, resp);
            keep_context(resp);
        } catch (const std::exception &ex) {
            chain_log().error("Request processing failed: {} [{} {}]", String(ex.what()), req->method, req->path);
            resp = web::Response();
            web::detail::error_response(resp, 500, req->path);
        }
        return resp;
    }
    Call call(*this, *chain, req);
    in_chain() = true;
    current_call() = &call;
    web::Response resp = call.run();
    keep_context(resp); // before the context is cleared
    return resp;
}

// Spring Boot's default chain: every request authenticated, form login and
// HTTP Basic.
// With providers in application.toml: oauth2Login() in place of both.
inline std::shared_ptr<const Config> default_config(bool providers) {
    auto c = std::make_shared<Config>();
    c->authorize = true;
    c->any_request = true;
    c->rules.push_back({{}, Access::Authenticated, {}, "authenticated"});
    c->form = c->basic = !providers;
    c->oauth2_login.on = providers;
    c->built = true;
    return c;
}

// Spring Boot's coil.security.oauth2.resourceserver.jwt.issuer-uri,
// jwk-set-uri and audiences.
inline Nullable<jwt::JwtDecoder> decoder_from_properties(State &s) {
    const String at = "coil.security.oauth2.resourceserver.jwt.";
    String issuer = s.property_or(at + "issuer-uri", ""), uri = s.property_or(at + "jwk-set-uri", "");
    String audiences = s.property_or(at + "audiences", "");
    if (issuer.empty() && uri.empty()) return null;
    using Validator = oauth2::OAuth2TokenValidator<jwt::Jwt>;
    util::List<Validator> checks;
    checks.add(issuer.empty() ? jwt::JwtValidators::createDefault() : jwt::JwtValidators::createDefaultWithIssuer(issuer));
    if (!audiences.empty()) {
        std::vector<String> wanted(1);
        for (char c : audiences) {
            if (c == ',') wanted.emplace_back();
            else if (c != ' ') wanted.back() += c;
        }
        checks.add(oauth2::OAuth2TokenValidator_coil_lambda<jwt::Jwt>("coil.security.jwt.JwtValidators", [wanted](Nullable<jwt::Jwt> t) {
            Nullable<oauth2::OAuth2TokenValidatorResult> r;
            for (const String &a : wanted) {
                r = jwt::JwtAudienceValidator(a).validate(t);
                if (r.unchecked().errors_.empty()) break;
            }
            return r;
        }));
    }
    Nullable<jwt::NimbusJwtDecoder> d =
        (uri.empty() ? jwt::NimbusJwtDecoder::withIssuerLocation(issuer) : jwt::NimbusJwtDecoder::withJwkSetUri(uri)).get("builder").build();
    d.get("decoder").setJwtValidator(oauth2::DelegatingOAuth2TokenValidator<jwt::Jwt>(checks));
    return d.unchecked();
}

// Sets up an application's filters once its beans exist: called by the
// generated coil_boot_context(). security: the application uses coil.security's
// web security (it has a SecurityFilterChain or UserDetailsService bean, or
// an @EnableWebSecurity class).
inline void install(boot::Context &ctx, bool security) {
    State *s = &ctx.state();
    // Spring Boot also secures an application whose settings name OAuth2 providers.
    for (const auto &p : s->info->props) security = security || std::strncmp(p.key, "coil.security.oauth2.", 21) == 0;
    ctx.after_refresh([s, security] {
        auto engine = std::make_shared<Engine>(s);
        engine->servlet_filters = beans_of<http::Filter>(*s);
        // WebMvcConfigurer beans: the global CORS mappings.
        std::vector<Nullable<web::WebMvcConfigurer> *> configurers = beans_of<web::WebMvcConfigurer>(*s);
        if (!configurers.empty()) {
            web::CorsRegistry registry;
            for (auto *c : configurers) c->get("webMvcConfigurer").addCorsMappings(registry);
            auto mappings = registry.coil_mappings();
            if (!mappings->entries.empty()) s->cors = mappings;
            web::ResourceHandlerRegistry resources;
            for (auto *c : configurers) c->get("webMvcConfigurer").addResourceHandlers(resources);
            if (!resources.coil_handlers()->mappings.empty()) s->errors.resources = resources.coil_handlers();
        }
        std::vector<Nullable<web::CorsConfigurationSource> *> cors_sources = beans_of<web::CorsConfigurationSource>(*s);
        if (security) {
            Nullable<String> timeout = s->property("server.servlet.session.timeout");
            if (!timeout.is_null()) engine->sessions.timeout = boot::detail::parse_interval(timeout.unchecked());
            std::shared_ptr<Global> g = global_of(s);
            g->resolve();
            std::vector<std::shared_ptr<const Config>> configs;
            for (auto &d : s->beans) {
                if (d.instance && d.type == std::type_index(typeid(SecurityFilterChain))) {
                    auto &n = *std::static_pointer_cast<Nullable<SecurityFilterChain>>(d.instance);
                    if (!n.is_null()) configs.push_back(n.unchecked().config());
                }
            }
            Nullable<oauth2::ClientRegistrationRepository> clients;
            if (Nullable<oauth2::ClientRegistrationRepository> *r = bean_of<oauth2::ClientRegistrationRepository>(*s)) clients = *r;
            else clients = oauth2::detail::from_properties(*s);
            if (configs.empty()) configs.push_back(default_config(!clients.is_null()));
            for (auto &cfg : configs) {
                Chain ch;
                ch.c = cfg;
                // HttpSecurity applies cors() itself when there is one CorsConfigurationSource bean.
                ch.cors = cfg->cors_set ? cfg->cors : cors_sources.size() == 1;
                ch.cors_source = !cfg->cors_source.is_null() ? cfg->cors_source
                                 : cors_sources.size() == 1 ? *cors_sources[0]
                                                            : Nullable<web::CorsConfigurationSource>();
                if (!cfg->manager.is_null()) {
                    ch.manager = cfg->manager;
                } else if (!cfg->provider.is_null()) {
                    util::List<AuthenticationProvider> l;
                    l.add(cfg->provider);
                    ch.manager = ProviderManager(l);
                } else if (!cfg->users.is_null()) {
                    DaoAuthenticationProvider dao(g->encoder);
                    dao.setUserDetailsService(cfg->users);
                    util::List<AuthenticationProvider> l;
                    l.add(Nullable<AuthenticationProvider>(dao));
                    ch.manager = ProviderManager(l);
                } else {
                    ch.manager = LazyAuthenticationManager(g);
                }
                if (cfg->jwt) {
                    if (!cfg->jwt_decoder.is_null()) {
                        ch.decoder = cfg->jwt_decoder;
                    } else if (Nullable<jwt::JwtDecoder> *d = bean_of<jwt::JwtDecoder>(*s)) {
                        ch.decoder = *d;
                    } else if (Nullable<jwt::JwtDecoder> from = decoder_from_properties(*s); !from.is_null()) {
                        ch.decoder = from;
                    } else {
                        throw fail("NoSuchBeanDefinitionException",
                                   "No qualifying bean of type 'coil.security.jwt.JwtDecoder' available: "
                                   "oauth2ResourceServer().jwt() needs a JwtDecoder bean, decoder(...), or "
                                   "coil.security.oauth2.resourceserver.jwt.issuer-uri");
                    }
                    if (!cfg->jwt_converter.is_null()) ch.converter = cfg->jwt_converter.unchecked();
                }
                if (cfg->oauth2_login.on) {
                    ch.clients = cfg->oauth2_login.clients.is_null() ? clients : cfg->oauth2_login.clients;
                    if (ch.clients.is_null()) {
                        throw fail("NoSuchBeanDefinitionException",
                                   "No qualifying bean of type 'coil.security.oauth2.ClientRegistrationRepository' available: "
                                   "oauth2Login() needs one, or coil.security.oauth2.client.registration.* properties");
                    }
                    ch.users = cfg->oauth2_login.users;
                    if (ch.users.is_null()) ch.users = oauth2::DefaultOAuth2UserService();
                    ch.oidc_users = cfg->oauth2_login.oidc_users;
                    if (ch.oidc_users.is_null()) ch.oidc_users = oauth2::OidcUserService();
                }
                if (cfg->remember.on) {
                    ch.remember_key = cfg->remember.key.empty() ? random_uuid() : cfg->remember.key;
                    ch.remembered = !cfg->remember.users.is_null() ? cfg->remember.users
                                    : !cfg->users.is_null()        ? cfg->users
                                                                   : g->users;
                    if (ch.remembered.is_null()) {
                        throw Panic("IllegalStateException: userDetailsService cannot be null. Invoke "
                                    "RememberMeConfigurer.userDetailsService(...) or have a UserDetailsService bean");
                    }
                }
                engine->chains.push_back(std::move(ch));
            }
        } else if (engine->servlet_filters.empty() && !s->cors) {
            // Static folders need no handler of their own: s->errors has them.
            return; // nothing to do around the dispatcher
        }
        web::pass_through() = &pass_security_exceptions;
        s->handler = [engine](const RequestPtr &req) { return engine->handle(req); };
    });
}

// ---- Handler parameters -------------------------------------------------------------------------

// An Authentication or Principal parameter: null for the anonymous user.
template <class T>
Nullable<T> authentication_param() {
    Nullable<Authentication> a = SecurityContextHolder::authentication();
    if (a.is_null() || is_anonymous(a)) return null;
    if constexpr (std::is_same_v<T, Authentication>) {
        return a;
    } else {
        auto *t = dynamic_cast<T *>(&a.get("authentication"));
        return t ? Nullable<T>(*t) : Nullable<T>();
    }
}

// An @AuthenticationPrincipal parameter: the principal, if it is a T.
template <class T>
Nullable<T> principal_param() {
    Nullable<Authentication> a = SecurityContextHolder::authentication();
    if (a.is_null()) return null;
    Nullable<Any> p = a.get("authentication").getPrincipal();
    if (p.is_null()) return null;
    if constexpr (std::is_same_v<T, Any>) {
        return p;
    } else {
        const T *t = p.unchecked().view().template as<T>();
        return t ? Nullable<T>(*t) : Nullable<T>();
    }
}

inline Nullable<CsrfToken> csrf_param() {
    Call *c = current_call();
    if (!c || !c->c.csrf) return null;
    return CsrfToken(c->header_name(), c->param_name(), mask_token(c->csrf_token()));
}

// ---- Method security ----------------------------------------------------------------------------

// The values that an expression names, each read only if it is needed:
// "returnObject == null or returnObject.owner == ..." is fine without one.
struct Arg {
    const char *first;
    std::function<Nullable<String>()> second;
};
using Args = std::initializer_list<Arg>;

template <class T>
Nullable<String> arg_text(const Nullable<T> &v) {
    return v.is_null() ? Nullable<String>() : Nullable<String>(rt::str(v));
}


// A small part of Spring's expression language: hasRole('A'), hasAnyRole,
// hasAuthority, hasAnyAuthority, isAuthenticated(), isAnonymous(),
// isFullyAuthenticated(), permitAll, denyAll, and/or/not (&& || !), ==
// and != between #parameters (and their properties), returnObject,
// authentication.name, principal.username and
// literals.
class Expression {
public:
    Expression(const char *text, Args args, Nullable<Authentication> auth)
        : text_(text), p_(text), args_(args), auth_(std::move(auth)) {}

    bool evaluate() {
        Value v = disjunction();
        ws();
        if (*p_) bad("unexpected '" + String(p_) + "'");
        return truth(v);
    }

private:
    struct Value {
        enum Kind { Bool, Text, Null } kind = Null;
        bool b = false;
        String s;
    };
    static Value boolean(bool b) {
        Value v;
        v.kind = Value::Bool;
        v.b = b;
        return v;
    }
    static Value text(String s) {
        Value v;
        v.kind = Value::Text;
        v.s = std::move(s);
        return v;
    }

    [[noreturn]] void bad(const String &why) {
        throw Panic("IllegalArgumentException: Failed to evaluate expression '" + String(text_) + "': " + why);
    }
    // While the right side of an "or" or "and" is read, but doesn't matter.
    struct Skip {
        Expression &e;
        bool on;
        Skip(Expression &e, bool on) : e(e), on(on) { e.skip_ += on; }
        ~Skip() { e.skip_ -= on; }
        Skip(const Skip &) = delete;
        Skip &operator=(const Skip &) = delete;
    };
    bool truth(const Value &v) {
        if (skip_) return false;
        if (v.kind == Value::Text && (v.s == "true" || v.s == "false")) return v.s == "true"; // a Boolean property
        if (v.kind != Value::Bool) bad("the result is not a Boolean");
        return v.b;
    }
    void ws() {
        while (*p_ == ' ' || *p_ == '\t') p_++;
    }
    bool word(const char *w) {
        ws();
        std::size_t n = std::strlen(w);
        if (std::strncmp(p_, w, n) != 0) return false;
        char after = p_[n];
        if (std::isalnum(static_cast<unsigned char>(w[n - 1])) &&
            (std::isalnum(static_cast<unsigned char>(after)) || after == '_')) {
            return false;
        }
        p_ += n;
        return true;
    }
    String ident() {
        ws();
        const char *s = p_;
        while (std::isalnum(static_cast<unsigned char>(*p_)) || *p_ == '_') p_++;
        if (s == p_) bad("a name is missing");
        return String(s, p_);
    }

    Value disjunction() {
        Value v = conjunction();
        while (word("or") || word("||")) {
            bool a = truth(v);
            Skip unneeded(*this, a);
            Value r = conjunction();
            v = boolean(a || truth(r));
        }
        return v;
    }
    Value conjunction() {
        Value v = negation();
        while (word("and") || word("&&")) {
            bool a = truth(v);
            Skip unneeded(*this, !a);
            Value r = negation();
            v = boolean(a && truth(r));
        }
        return v;
    }
    Value negation() {
        ws();
        if (*p_ == '!' && p_[1] != '=') {
            p_++;
            return boolean(!truth(negation()));
        }
        if (word("not")) return boolean(!truth(negation()));
        return comparison();
    }
    Value comparison() {
        Value a = primary();
        ws();
        bool eq = std::strncmp(p_, "==", 2) == 0, ne = std::strncmp(p_, "!=", 2) == 0;
        if (!eq && !ne) return a;
        p_ += 2;
        Value b = primary();
        bool same = a.kind == b.kind && (a.kind == Value::Null || (a.kind == Value::Bool ? a.b == b.b : a.s == b.s));
        if (a.kind != b.kind && a.kind != Value::Null && b.kind != Value::Null) {
            same = (a.kind == Value::Bool ? String(a.b ? "true" : "false") : a.s) ==
                   (b.kind == Value::Bool ? String(b.b ? "true" : "false") : b.s);
        }
        return boolean(eq ? same : !same);
    }

    std::vector<String> strings() {
        std::vector<String> out;
        ws();
        if (*p_ != '(') bad("'(' expected");
        p_++;
        ws();
        while (*p_ && *p_ != ')') {
            Value v = primary();
            if (v.kind != Value::Text) bad("a text argument expected");
            out.push_back(v.s);
            ws();
            if (*p_ == ',') p_++;
            ws();
        }
        if (*p_ != ')') bad("')' expected");
        p_++;
        return out;
    }

    bool has_any(const std::vector<String> &wanted, const char *prefix) {
        if (auth_.is_null()) return false;
        std::vector<String> have = authority_names(auth_);
        for (const String &w : wanted) {
            String n = (std::strncmp(w.c_str(), prefix, std::strlen(prefix)) == 0) ? w : String(prefix) + w;
            if (std::find(have.begin(), have.end(), n) != have.end()) return true;
        }
        return false;
    }

    // "order.owner" or "returnObject.get().owner": the compiler has found what
    // it is, and passes its value.
    Value argument() {
        const char *s = p_;
        ident();
        while (*p_ == '.') {
            p_++;
            ident();
            if (p_[0] == '(' && p_[1] == ')') p_ += 2;
        }
        String n(s, p_);
        for (const auto &a : args_) {
            if (n != a.first) continue;
            Nullable<String> v = skip_ ? Nullable<String>() : a.second();
            return v.is_null() ? Value() : text(v.unchecked());
        }
        bad("no value for '" + n + "'");
    }

    Value property(Nullable<Any> object, const String &name) {
        if (skip_ || object.is_null()) return Value();
        ObjView v = object.unchecked().view();
        if (name == "username") {
            if (const auto *u = v.as<UserDetails>()) return text(rt::str(const_cast<UserDetails *>(u)->getUsername()));
        }
        if (name == "name") {
            if (const auto *n = v.as<Principal>()) return text(rt::str(const_cast<Principal *>(n)->getName()));
        }
        bad("no property '" + name + "'");
    }

    Value primary() {
        ws();
        if (*p_ == '(') {
            p_++;
            Value v = disjunction();
            ws();
            if (*p_ != ')') bad("')' expected");
            p_++;
            return v;
        }
        if (*p_ == '\'' || *p_ == '"') {
            char q = *p_++;
            const char *s = p_;
            while (*p_ && *p_ != q) p_++;
            if (!*p_) bad("unterminated text");
            String t(s, p_);
            p_++;
            return text(t);
        }
        if (std::isdigit(static_cast<unsigned char>(*p_)) || (*p_ == '-' && std::isdigit(static_cast<unsigned char>(p_[1])))) {
            const char *s = p_++;
            while (std::isdigit(static_cast<unsigned char>(*p_)) || *p_ == '.') p_++;
            return text(String(s, p_));
        }
        if (*p_ == '#') {
            p_++;
            return argument();
        }
        if (std::strncmp(p_, "returnObject", 12) == 0 && !std::isalnum(static_cast<unsigned char>(p_[12])) && p_[12] != '_') {
            return argument();
        }
        if (word("true")) return boolean(true);
        if (word("false")) return boolean(false);
        if (word("null")) return Value();
        String f = ident();
        if (f == "authentication" || f == "principal") {
            ws();
            if (*p_ != '.') bad("'" + f + "' is only usable with a property");
            p_++;
            String prop = ident();
            if (auth_.is_null()) return Value();
            Authentication &a = auth_.get("authentication");
            if (f == "authentication" && prop == "name") return text(rt::str(a.getName()));
            if (f == "authentication" && prop == "principal") {
                ws();
                if (*p_ != '.') bad("'authentication.principal' is only usable with a property");
                p_++;
                return property(a.getPrincipal(), ident());
            }
            return property(f == "principal" ? a.getPrincipal() : any(a), prop);
        }
        std::vector<String> as = (f == "permitAll" || f == "denyAll") ? std::vector<String>() : strings();
        bool authenticated = is_authenticated(auth_);
        if (f == "hasRole" || f == "hasAnyRole") return boolean(has_any(as, "ROLE_"));
        if (f == "hasAuthority" || f == "hasAnyAuthority") return boolean(has_any(as, ""));
        if (f == "isAuthenticated") return boolean(authenticated);
        if (f == "isFullyAuthenticated") return boolean(authenticated && !is_remembered(auth_));
        if (f == "isAnonymous") return boolean(is_anonymous(auth_));
        if (f == "isRememberMe") return boolean(is_remembered(auth_));
        if (f == "permitAll") return boolean(true);
        if (f == "denyAll") return boolean(false);
        bad("unknown function '" + f + "'");
    }

    const char *text_;
    const char *p_;
    int skip_ = 0;
    Args args_;
    Nullable<Authentication> auth_;
};

inline Nullable<Authentication> method_authentication() {
    Nullable<Authentication> a = SecurityContextHolder::authentication();
    if (a.is_null()) {
        throw fail("AuthenticationCredentialsNotFoundException",
                   "An Authentication object was not found in the SecurityContext");
    }
    return a;
}

// @PreAuthorize("expression") on a method, and @PostAuthorize.
inline void authorize(const char *expression, Args args) {
    Nullable<Authentication> a = method_authentication();
    if (!Expression(expression, args, a).evaluate()) throw fail("AuthorizationDeniedException", "Access Denied");
}

// @Secured({"ROLE_A", ...}) and @RolesAllowed({"A", ...}).
inline void secured(std::initializer_list<const char *> authorities) {
    Nullable<Authentication> a = method_authentication();
    std::vector<String> have = authority_names(a);
    for (const char *w : authorities) {
        if (std::find(have.begin(), have.end(), String(w)) != have.end()) return;
    }
    throw fail("AuthorizationDeniedException", "Access Denied");
}

} // namespace detail

// AuthenticationConfiguration, for a @Bean method that exposes the
// application's AuthenticationManager.
class AuthenticationConfiguration : public Object {
public:
    static constexpr bool coil_handle = true;
    static constexpr const char *coil_qualified = "coil.security.AuthenticationConfiguration";
    AuthenticationConfiguration() = default;
    explicit AuthenticationConfiguration(const boot::detail::State &s) : s_(const_cast<boot::detail::State *>(&s)) {}

    Nullable<AuthenticationManager> getAuthenticationManager() {
        if (!s_) throw Panic("IllegalStateException: no application context");
        return detail::LazyAuthenticationManager(detail::global_of(s_));
    }

    String coil_str() const { return "AuthenticationConfiguration"; }
    bool coil_eq(const AuthenticationConfiguration &o) const { return s_ == o.s_; }
    Int coil_hash() const { return static_cast<Int>(reinterpret_cast<std::uintptr_t>(s_) >> 4); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<AuthenticationConfiguration> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

private:
    boot::detail::State *s_ = nullptr;
};

} // namespace security
} // namespace coil
