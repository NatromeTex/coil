// HttpSecurity, its configurers, SecurityFilterChain, and the filter chain
// that applies them to requests. Part of <coil/security/web.hpp>.
#pragma once

#include <coil/security/handlers.hpp>
#include <coil/security/oauth2.hpp>
#include <coil/security/web.hpp>

namespace coil {
namespace security {

// ---- Customizer ------------------------------------------------------------------

template <class T>
class Customizer : public virtual Poly {
public:
    virtual void customize(Nullable<T> t) = 0;
    Customizer *coil_clone() const override = 0;
    static Nullable<Customizer<T>> withDefaults();
};

} // namespace security

template <class T>
struct is_poly<security::Customizer<T>> : std::true_type {};

namespace security {

template <class T, class L>
class Customizer_coil_fn final : public rt::LambdaBase<Customizer<T>> {
public:
    Customizer_coil_fn(const char *owner, L f) : rt::LambdaBase<Customizer<T>>(owner), f_(std::move(f)) {}
    void customize(Nullable<T> t) override { f_(std::move(t)); }
    Customizer_coil_fn *coil_clone() const override { return new Customizer_coil_fn(*this); }

private:
    L f_;
};
template <class T, class L>
Customizer_coil_fn<T, L> Customizer_coil_lambda(const char *owner, L f) {
    return Customizer_coil_fn<T, L>(owner, std::move(f));
}

template <class T>
Nullable<Customizer<T>> Customizer<T>::withDefaults() {
    return Customizer_coil_lambda<T>("coil.security.Customizer", [](Nullable<T>) {});
}

// ---- Constants ---------------------------------------------------------------------

class SessionCreationPolicy : public Object {
public:
    static constexpr bool coil_handle = true;
    static constexpr const char *coil_qualified = "coil.security.SessionCreationPolicy";
    static const Nullable<SessionCreationPolicy> ALWAYS, NEVER, IF_REQUIRED, STATELESS;

    SessionCreationPolicy() = default;
    explicit SessionCreationPolicy(const char *name) : name_(name) {}

    Nullable<String> name() { return String(name_); }
    String coil_str() const { return name_; }
    bool coil_eq(const SessionCreationPolicy &o) const { return std::strcmp(name_, o.name_) == 0; }
    Int coil_hash() const { return rt::jhash(String(name_)); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<SessionCreationPolicy> &o) { return !o.is_null() && coil_eq(o.unchecked()); }
    const char *text() const { return name_; }

private:
    const char *name_ = "IF_REQUIRED";
};

inline const Nullable<SessionCreationPolicy> SessionCreationPolicy::ALWAYS = SessionCreationPolicy("ALWAYS");
inline const Nullable<SessionCreationPolicy> SessionCreationPolicy::NEVER = SessionCreationPolicy("NEVER");
inline const Nullable<SessionCreationPolicy> SessionCreationPolicy::IF_REQUIRED = SessionCreationPolicy("IF_REQUIRED");
inline const Nullable<SessionCreationPolicy> SessionCreationPolicy::STATELESS = SessionCreationPolicy("STATELESS");

// The filters of the chain, for addFilterBefore(filter, X.class).
#define COIL_SECURITY_FILTER_CLASS(NAME)                                                         \
    class NAME : public Object {                                                                \
    public:                                                                                     \
        static constexpr const char *coil_qualified = "coil.security." #NAME;                  \
        static constexpr const char *coil_simple = #NAME;                                       \
        String coil_str() const { return coil_qualified; }                                      \
        bool coil_eq(const NAME &) const { return true; }                                       \
        Int coil_hash() const { return rt::jhash(String(coil_qualified)); }                     \
        Nullable<String> toString() { return coil_str(); }                                      \
        Nullable<Int> hashCode() { return coil_hash(); }                                        \
        Nullable<Boolean> equals(const Nullable<NAME> &o) { return !o.is_null(); }              \
    };
COIL_SECURITY_FILTER_CLASS(SecurityContextHolderFilter)
COIL_SECURITY_FILTER_CLASS(CorsFilter)
COIL_SECURITY_FILTER_CLASS(CsrfFilter)
COIL_SECURITY_FILTER_CLASS(LogoutFilter)
COIL_SECURITY_FILTER_CLASS(OAuth2AuthorizationRequestRedirectFilter)
COIL_SECURITY_FILTER_CLASS(OAuth2LoginAuthenticationFilter)
COIL_SECURITY_FILTER_CLASS(UsernamePasswordAuthenticationFilter)
COIL_SECURITY_FILTER_CLASS(BearerTokenAuthenticationFilter)
COIL_SECURITY_FILTER_CLASS(BasicAuthenticationFilter)
COIL_SECURITY_FILTER_CLASS(RememberMeAuthenticationFilter)
COIL_SECURITY_FILTER_CLASS(AnonymousAuthenticationFilter)
COIL_SECURITY_FILTER_CLASS(ExceptionTranslationFilter)
COIL_SECURITY_FILTER_CLASS(AuthorizationFilter)
#undef COIL_SECURITY_FILTER_CLASS

namespace detail {
// The built-in filters in Spring's order; custom ones go around them.
inline int filter_position(const String &simple) {
    static const char *const order[] = {
        "SecurityContextHolderFilter", "CorsFilter", "CsrfFilter", "LogoutFilter",
        "OAuth2AuthorizationRequestRedirectFilter", "OAuth2LoginAuthenticationFilter",
        "UsernamePasswordAuthenticationFilter", "BearerTokenAuthenticationFilter", "BasicAuthenticationFilter",
        "RememberMeAuthenticationFilter",
        "AnonymousAuthenticationFilter", "ExceptionTranslationFilter", "AuthorizationFilter",
    };
    for (int i = 0; i < static_cast<int>(std::size(order)); i++) {
        if (simple == order[i]) return i;
    }
    return -1;
}
} // namespace detail

// ---- CSRF tokens ---------------------------------------------------------------------

class CsrfToken : public Object {
public:
    static constexpr const char *coil_qualified = "coil.security.CsrfToken";
    CsrfToken() = default;
    CsrfToken(String header, String param, String token)
        : header_(std::move(header)), param_(std::move(param)), token_(std::move(token)) {}
    Nullable<String> getHeaderName() { return header_; }
    Nullable<String> getParameterName() { return param_; }
    Nullable<String> getToken() { return token_; }

    String coil_str() const { return "DefaultCsrfToken [headerName=" + header_ + ", parameterName=" + param_ + "]"; }
    bool coil_eq(const CsrfToken &o) const { return token_ == o.token_; }
    Int coil_hash() const { return rt::jhash(token_); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<CsrfToken> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

private:
    String header_, param_, token_;
};

class HttpSessionCsrfTokenRepository : public detail::LibObject<CsrfTokenRepository, HttpSessionCsrfTokenRepository> {
public:
    static constexpr const char *coil_name = "coil.security.HttpSessionCsrfTokenRepository";
    bool cookie() const override { return false; }
};

class CookieCsrfTokenRepository : public detail::LibObject<CsrfTokenRepository, CookieCsrfTokenRepository> {
public:
    static constexpr const char *coil_name = "coil.security.CookieCsrfTokenRepository";
    CookieCsrfTokenRepository() = default;
    static Nullable<CookieCsrfTokenRepository> withHttpOnlyFalse() {
        CookieCsrfTokenRepository r;
        r.http_only_ = false;
        return r;
    }
    void setCookieName(const Nullable<String> &n) { name_ = rt::need(n, "cookieName cannot be null"); }
    void setHeaderName(const Nullable<String> &n) { header_ = rt::need(n, "headerName cannot be null"); }
    void setParameterName(const Nullable<String> &n) { param_ = rt::need(n, "parameterName cannot be null"); }
    void setCookiePath(const Nullable<String> &p) { path_ = rt::need(p, "path cannot be null"); }
    bool cookie() const override { return true; }
    String cookie_attributes() const override { return "; Path=" + path_ + (http_only_ ? "; HttpOnly" : ""); }

    String name_ = "XSRF-TOKEN", header_ = "X-XSRF-TOKEN", param_ = "_csrf", path_ = "/";
    bool http_only_ = true;
};

namespace jwt {

// Spring's JwtGrantedAuthoritiesConverter: authorities from the "scope" or
// "scp" claim, each with "SCOPE_" before it.
class JwtGrantedAuthoritiesConverter : public Object {
public:
    static constexpr const char *coil_qualified = "coil.security.jwt.JwtGrantedAuthoritiesConverter";
    JwtGrantedAuthoritiesConverter() = default;
    void setAuthoritiesClaimName(const Nullable<String> &n) {
        claim_ = rt::need(n, "authoritiesClaimName cannot be empty");
        custom_ = true;
    }
    void setAuthorityPrefix(const Nullable<String> &p) { prefix_ = rt::need(p, "authorityPrefix cannot be null"); }
    void setAuthoritiesClaimDelimiter(const Nullable<String> &d) { delim_ = rt::need(d, "authoritiesClaimDelimiter cannot be empty"); }
    Nullable<Authorities> convert(const Nullable<Jwt> &jwt) {
        return security::detail::authorities(names(rt::need(jwt, "jwt is null").getClaims().unchecked()));
    }

    std::vector<String> names(const Claims &claims) const {
        const Nullable<Any> *v = nullptr;
        if (custom_) {
            v = detail::find(claims, claim_.c_str());
        } else {
            v = detail::find(claims, "scope");
            if (!v) v = detail::find(claims, "scp");
        }
        std::vector<String> out;
        if (!v || v->is_null()) return out;
        ObjView held = v->unchecked().view();
        auto add = [&](const String &s) {
            if (!s.empty()) out.push_back(prefix_ + s);
        };
        if (const String *s = held.as<String>()) {
            std::size_t i = 0;
            while (i <= s->size()) {
                std::size_t e = s->find(delim_, i);
                add(s->substr(i, e == String::npos ? String::npos : e - i));
                if (e == String::npos) break;
                i = e + delim_.size();
            }
        } else if (const auto *l = held.as<util::List<Any>>()) {
            for (const auto &e : l->coil_items()) {
                if (!e.is_null()) add(rt::str(e));
            }
        } else if (const auto *l2 = held.as<util::List<String>>()) {
            for (const auto &e : l2->coil_items()) {
                if (!e.is_null()) add(e.unchecked());
            }
        }
        return out;
    }

    String coil_str() const { return "JwtGrantedAuthoritiesConverter"; }
    bool coil_eq(const JwtGrantedAuthoritiesConverter &o) const { return identity() == o.identity(); }
    Int coil_hash() const { return static_cast<Int>(identity()); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<JwtGrantedAuthoritiesConverter> &o) { return rt::same(*this, o); }

private:
    String claim_ = "scope", prefix_ = "SCOPE_", delim_ = " ";
    bool custom_ = false;
};

class JwtAuthenticationToken : public security::detail::AuthToken<JwtAuthenticationToken> {
public:
    static constexpr const char *coil_name = "coil.security.jwt.JwtAuthenticationToken";
    static constexpr const char *coil_simple = "JwtAuthenticationToken";
    JwtAuthenticationToken() = default;
    explicit JwtAuthenticationToken(const Nullable<Jwt> &jwt) : jwt_(rt::need(jwt, "token cannot be null")) {
        name_ = rt::str(jwt_.getSubject());
    }
    JwtAuthenticationToken(const Nullable<Jwt> &jwt, const Nullable<Authorities> &authorities)
        : AuthToken(authorities), jwt_(rt::need(jwt, "token cannot be null")) {
        name_ = rt::str(jwt_.getSubject());
        authenticated_ = true;
    }
    JwtAuthenticationToken(const Nullable<Jwt> &jwt, const Nullable<Authorities> &authorities, const Nullable<String> &name)
        : JwtAuthenticationToken(jwt, authorities) {
        name_ = rt::str(name);
    }

    Nullable<Any> getPrincipal() override { return security::detail::any(jwt_); }
    Nullable<Any> getCredentials() override { return security::detail::any(jwt_); }
    Nullable<String> getName() override { return name_; }
    Nullable<Jwt> getToken() { return jwt_; }
    Nullable<Claims> getTokenAttributes() { return jwt_.getClaims(); }

private:
    Jwt jwt_;
    String name_;
};

// Spring's JwtAuthenticationConverter: a JwtAuthenticationToken for a Jwt.
class JwtAuthenticationConverter : public Object {
public:
    static constexpr const char *coil_qualified = "coil.security.jwt.JwtAuthenticationConverter";
    JwtAuthenticationConverter() = default;
    void setJwtGrantedAuthoritiesConverter(const Nullable<JwtGrantedAuthoritiesConverter> &c) {
        authorities_ = rt::need(c, "jwtGrantedAuthoritiesConverter cannot be null");
    }
    void setPrincipalClaimName(const Nullable<String> &n) { principal_ = rt::need(n, "principalClaimName cannot be null"); }
    Nullable<JwtAuthenticationToken> convert(const Nullable<Jwt> &jwt) {
        Jwt j = rt::need(jwt, "jwt is null");
        Nullable<String> name = detail::as_string(j.getClaims().unchecked(), principal_.c_str());
        return JwtAuthenticationToken(j, authorities_.convert(j), name);
    }

    String coil_str() const { return "JwtAuthenticationConverter"; }
    bool coil_eq(const JwtAuthenticationConverter &o) const { return identity() == o.identity(); }
    Int coil_hash() const { return static_cast<Int>(identity()); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<JwtAuthenticationConverter> &o) { return rt::same(*this, o); }

private:
    JwtGrantedAuthoritiesConverter authorities_;
    String principal_ = "sub";
};

} // namespace jwt

// ---- HttpSecurity's settings -----------------------------------------------------------

namespace detail {

struct Matcher {
    String method; // "" for any
    String pattern; // "" for any path (a method-only matcher)
};

enum class Access { Permit, Deny, Authenticated, FullyAuthenticated, RememberMe, Anonymous, Authority };

struct Rule {
    std::vector<Matcher> matchers; // empty: anyRequest()
    Access access = Access::Deny;
    std::vector<String> authorities; // Authority: any of these
    String text;                     // for messages: "hasRole('ADMIN')"
};

struct FilterSpec {
    Nullable<http::Filter> filter;
    int anchor; // filter_position
    int where;  // -1 before, 0 at, 1 after
};

// Where a way to log in goes on to.
struct AfterLogin {
    String success_url = "/", failure_url = "/login?error";
    bool custom_failure = false, always_success = false;
    Nullable<AuthenticationSuccessHandler> success_handler;
    Nullable<AuthenticationFailureHandler> failure_handler;
};

struct Config {
    bool built = false;
    std::vector<Matcher> security_matchers;
    // authorizeHttpRequests
    bool authorize = false;
    std::vector<Rule> rules;
    std::vector<Rule> first_rules; // formLogin/logout permitAll(): before the others
    bool any_request = false;
    // httpBasic
    bool basic = false;
    String realm = "Realm";
    // formLogin
    bool form = false;
    bool custom_login_page = false;
    String login_page = "/login", login_processing = "/login";
    AfterLogin after_form;
    String username_param = "username", password_param = "password";
    // logout
    bool logout = true;
    String logout_url = "/logout", logout_success = "/login?logout";
    bool invalidate = true, clear_auth = true;
    std::vector<String> delete_cookies;
    // cors: with a CorsConfigurationSource, or the dispatcher's configuration
    bool cors = false, cors_set = false;
    Nullable<web::CorsConfigurationSource> cors_source;
    // csrf
    bool csrf = true;
    std::vector<Matcher> csrf_ignoring;
    Nullable<CsrfTokenRepository> csrf_repo;
    // headers
    bool headers = true;
    String frame_options = "DENY"; // "" for none
    bool cache_control = true, content_type_options = true, xss = true;
    // sessionManagement
    String session_policy = "IF_REQUIRED";
    // oauth2ResourceServer().jwt()
    bool jwt = false;
    Nullable<jwt::JwtDecoder> jwt_decoder;
    Nullable<jwt::JwtAuthenticationConverter> jwt_converter;
    // oauth2Login
    struct OAuth2Login {
        bool on = false;
        AfterLogin after;
        Nullable<oauth2::ClientRegistrationRepository> clients;
        Nullable<oauth2::detail::PlainUsers> users;
        Nullable<oauth2::detail::OidcUsers> oidc_users;
    } oauth2_login;
    // anonymous
    bool anonymous = true;
    // exceptionHandling
    String access_denied_page;
    Nullable<AuthenticationEntryPoint> entry_point;
    Nullable<AccessDeniedHandler> denied_handler;
    // the entry points and handlers of one way to log in
    Nullable<AuthenticationEntryPoint> basic_entry_point, bearer_entry_point;
    Nullable<AccessDeniedHandler> bearer_denied_handler;
    std::vector<Nullable<LogoutHandler>> logout_handlers;
    Nullable<LogoutSuccessHandler> logout_success_handler;
    // rememberMe
    struct RememberMe {
        bool on = false, always = false, secure = false;
        String key, param = "remember-me", cookie = "remember-me", domain;
        Int seconds = 14 * 24 * 60 * 60;
        Nullable<UserDetailsService> users;
    } remember;
    // authentication
    Nullable<UserDetailsService> users;
    Nullable<AuthenticationProvider> provider;
    Nullable<AuthenticationManager> manager;
    std::vector<FilterSpec> filters;
};

using ConfigPtr = std::shared_ptr<Config>;

inline void not_built(const ConfigPtr &c) {
    if (c->built) throw Panic("IllegalStateException: This object has already been built");
}

inline std::vector<Matcher> matchers(const String &method, const Nullable<util::List<String>> &patterns) {
    std::vector<Matcher> out;
    for (const auto &p : rt::need(patterns, "patterns cannot be null").coil_items()) {
        String pat = rt::need(p, "pattern cannot be null");
        if (pat.empty() || pat[0] != '/') pat = "/" + pat;
        out.push_back({method, pat});
    }
    return out;
}

} // namespace detail

class HttpSecurity;

class AuthorizationManagerRequestMatcherRegistry;

// What requestMatchers(...) and anyRequest() return: the access to give.
class AuthorizedUrl : public Object {
public:
    static constexpr const char *coil_qualified = "coil.security.AuthorizeHttpRequestsConfigurer.AuthorizedUrl";
    AuthorizedUrl() = default;
    AuthorizedUrl(detail::ConfigPtr c, std::vector<detail::Matcher> m) : c_(std::move(c)), m_(std::move(m)) {}

    Nullable<AuthorizationManagerRequestMatcherRegistry> permitAll();
    Nullable<AuthorizationManagerRequestMatcherRegistry> denyAll();
    Nullable<AuthorizationManagerRequestMatcherRegistry> authenticated();
    Nullable<AuthorizationManagerRequestMatcherRegistry> fullyAuthenticated();
    Nullable<AuthorizationManagerRequestMatcherRegistry> rememberMe();
    Nullable<AuthorizationManagerRequestMatcherRegistry> anonymous();
    Nullable<AuthorizationManagerRequestMatcherRegistry> hasRole(const Nullable<String> &role);
    Nullable<AuthorizationManagerRequestMatcherRegistry> hasAnyRole(const Nullable<util::List<String>> &roles);
    Nullable<AuthorizationManagerRequestMatcherRegistry> hasAuthority(const Nullable<String> &a);
    Nullable<AuthorizationManagerRequestMatcherRegistry> hasAnyAuthority(const Nullable<util::List<String>> &as);

    String coil_str() const { return "AuthorizedUrl"; }
    bool coil_eq(const AuthorizedUrl &o) const { return identity() == o.identity(); }
    Int coil_hash() const { return static_cast<Int>(identity()); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<AuthorizedUrl> &o) { return rt::same(*this, o); }

private:
    static String role_name(const Nullable<String> &role) {
        const String &r = rt::need(role, "role cannot be null");
        if (r.compare(0, 5, "ROLE_") == 0) {
            throw detail::invalid("role should not start with 'ROLE_' since it is automatically inserted. Got '" + r + "'");
        }
        return "ROLE_" + r;
    }
    Nullable<AuthorizationManagerRequestMatcherRegistry> add(detail::Access a, std::vector<String> auths, const char *what);
    detail::ConfigPtr c_;
    std::vector<detail::Matcher> m_;
};

class AuthorizationManagerRequestMatcherRegistry : public Object {
public:
    static constexpr bool coil_handle = true;
    static constexpr const char *coil_qualified =
        "coil.security.AuthorizeHttpRequestsConfigurer.AuthorizationManagerRequestMatcherRegistry";
    AuthorizationManagerRequestMatcherRegistry() = default;
    explicit AuthorizationManagerRequestMatcherRegistry(detail::ConfigPtr c) : c_(std::move(c)) {}

    Nullable<AuthorizedUrl> requestMatchers(const Nullable<util::List<String>> &patterns) {
        return url(detail::matchers("", patterns));
    }
    Nullable<AuthorizedUrl> requestMatchers(const Nullable<http::HttpMethod> &method,
                                            const Nullable<util::List<String>> &patterns) {
        String m = method.is_null() ? String() : method.unchecked().text();
        std::vector<detail::Matcher> v = detail::matchers(m, patterns);
        if (v.empty()) v.push_back({m, ""});
        return url(v);
    }
    Nullable<AuthorizedUrl> requestMatchers(const Nullable<http::HttpMethod> &method) {
        return url({{method.is_null() ? String() : method.unchecked().text(), ""}});
    }
    Nullable<AuthorizedUrl> anyRequest() {
        if (c_->any_request) throw Panic("IllegalStateException: Can't configure anyRequest after itself");
        return AuthorizedUrl(c_, {});
    }

    String coil_str() const { return "AuthorizationManagerRequestMatcherRegistry"; }
    bool coil_eq(const AuthorizationManagerRequestMatcherRegistry &o) const { return c_ == o.c_; }
    Int coil_hash() const { return static_cast<Int>(reinterpret_cast<std::uintptr_t>(c_.get()) >> 4); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<AuthorizationManagerRequestMatcherRegistry> &o) {
        return !o.is_null() && coil_eq(o.unchecked());
    }

private:
    Nullable<AuthorizedUrl> url(std::vector<detail::Matcher> m) {
        if (c_->any_request) throw Panic("IllegalStateException: Can't configure requestMatchers after anyRequest");
        return AuthorizedUrl(c_, std::move(m));
    }
    detail::ConfigPtr c_;
};

inline Nullable<AuthorizationManagerRequestMatcherRegistry> AuthorizedUrl::permitAll() {
    return add(detail::Access::Permit, {}, "permitAll");
}
inline Nullable<AuthorizationManagerRequestMatcherRegistry> AuthorizedUrl::denyAll() {
    return add(detail::Access::Deny, {}, "denyAll");
}
inline Nullable<AuthorizationManagerRequestMatcherRegistry> AuthorizedUrl::authenticated() {
    return add(detail::Access::Authenticated, {}, "authenticated");
}
inline Nullable<AuthorizationManagerRequestMatcherRegistry> AuthorizedUrl::fullyAuthenticated() {
    return add(detail::Access::FullyAuthenticated, {}, "fullyAuthenticated");
}
inline Nullable<AuthorizationManagerRequestMatcherRegistry> AuthorizedUrl::rememberMe() {
    return add(detail::Access::RememberMe, {}, "rememberMe");
}
inline Nullable<AuthorizationManagerRequestMatcherRegistry> AuthorizedUrl::anonymous() {
    return add(detail::Access::Anonymous, {}, "anonymous");
}
inline Nullable<AuthorizationManagerRequestMatcherRegistry> AuthorizedUrl::hasRole(const Nullable<String> &role) {
    return add(detail::Access::Authority, {role_name(role)}, "hasRole");
}
inline Nullable<AuthorizationManagerRequestMatcherRegistry> AuthorizedUrl::hasAnyRole(const Nullable<util::List<String>> &roles) {
    std::vector<String> v;
    for (const auto &r : rt::need(roles, "roles cannot be null").coil_items()) v.push_back(role_name(r));
    return add(detail::Access::Authority, v, "hasAnyRole");
}
inline Nullable<AuthorizationManagerRequestMatcherRegistry> AuthorizedUrl::hasAuthority(const Nullable<String> &a) {
    return add(detail::Access::Authority, {rt::need(a, "authority cannot be null")}, "hasAuthority");
}
inline Nullable<AuthorizationManagerRequestMatcherRegistry> AuthorizedUrl::hasAnyAuthority(const Nullable<util::List<String>> &as) {
    std::vector<String> v;
    for (const auto &a : rt::need(as, "authorities cannot be null").coil_items()) v.push_back(rt::need(a, "authority"));
    return add(detail::Access::Authority, v, "hasAnyAuthority");
}

inline Nullable<AuthorizationManagerRequestMatcherRegistry> AuthorizedUrl::add(detail::Access a, std::vector<String> auths,
                                                                              const char *what) {
    detail::not_built(c_);
    if (m_.empty()) {
        if (c_->any_request) throw Panic("IllegalStateException: Can't configure anyRequest after itself");
        c_->any_request = true;
    }
    String text = what;
    if (a == detail::Access::Authority) {
        text += "(";
        for (std::size_t i = 0; i < auths.size(); i++) text += (i ? ", '" : "'") + auths[i] + "'";
        text += ")";
    }
    c_->rules.push_back({m_, a, std::move(auths), text});
    return AuthorizationManagerRequestMatcherRegistry(c_);
}

// The configurers: handles on their HttpSecurity's settings.
namespace detail {
template <class Self>
class Configurer : public Object {
public:
    static constexpr bool coil_handle = true;
    Configurer() = default;
    explicit Configurer(ConfigPtr c) : c_(std::move(c)) {}
    Nullable<HttpSecurity> disable();

    String coil_str() const { return Self::coil_simple; }
    bool coil_eq(const Self &o) const { return c_ == o.c_; }
    Int coil_hash() const { return static_cast<Int>(reinterpret_cast<std::uintptr_t>(c_.get()) >> 4); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<Self> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

protected:
    Nullable<Self> self() { return static_cast<Self &>(*this); }
    ConfigPtr c_;
};
} // namespace detail

#define COIL_CONFIGURER(NAME)                                                                   \
    static constexpr const char *coil_qualified = "coil.security." #NAME;                      \
    static constexpr const char *coil_simple = #NAME;                                           \
    NAME() = default;                                                                           \
    explicit NAME(detail::ConfigPtr c) : Configurer(std::move(c)) {}

// AbstractHttpConfigurer: what every configurer can do, for
// `.csrf(AbstractHttpConfigurer::disable)`.
class AbstractHttpConfigurer : public detail::Configurer<AbstractHttpConfigurer> {
public:
    COIL_CONFIGURER(AbstractHttpConfigurer)
    void off() {}
};

class CsrfConfigurer : public detail::Configurer<CsrfConfigurer> {
public:
    COIL_CONFIGURER(CsrfConfigurer)
    Nullable<CsrfConfigurer> ignoringRequestMatchers(const Nullable<util::List<String>> &patterns) {
        for (auto &m : detail::matchers("", patterns)) c_->csrf_ignoring.push_back(m);
        return self();
    }
    Nullable<CsrfConfigurer> csrfTokenRepository(const Nullable<CsrfTokenRepository> &repo) {
        c_->csrf_repo = rt::need(repo, "csrfTokenRepository cannot be null");
        return self();
    }
    void off() { c_->csrf = false; }
};

class CorsConfigurer : public detail::Configurer<CorsConfigurer> {
public:
    COIL_CONFIGURER(CorsConfigurer)
    Nullable<CorsConfigurer> configurationSource(const Nullable<web::CorsConfigurationSource> &source) {
        c_->cors_source = rt::need(source, "corsConfigurationSource cannot be null");
        return self();
    }
    void off() { c_->cors = false; }
};

class HttpBasicConfigurer : public detail::Configurer<HttpBasicConfigurer> {
public:
    COIL_CONFIGURER(HttpBasicConfigurer)
    Nullable<HttpBasicConfigurer> realmName(const Nullable<String> &realm) {
        c_->realm = rt::need(realm, "realmName cannot be null");
        return self();
    }
    Nullable<HttpBasicConfigurer> authenticationEntryPoint(const Nullable<AuthenticationEntryPoint> &e) {
        c_->basic_entry_point = rt::need(e, "authenticationEntryPoint cannot be null");
        return self();
    }
    void off() { c_->basic = false; }
};

namespace detail {
inline void login_page_changed(Config &c) {
    for (AfterLogin *a : {&c.after_form, &c.oauth2_login.after}) {
        if (!a->custom_failure) a->failure_url = c.login_page + "?error";
    }
    if (c.logout_success == "/login?logout") c.logout_success = c.login_page + "?logout";
}
} // namespace detail

class FormLoginConfigurer : public detail::Configurer<FormLoginConfigurer> {
public:
    COIL_CONFIGURER(FormLoginConfigurer)
    Nullable<FormLoginConfigurer> loginPage(const Nullable<String> &page) {
        c_->login_page = rt::need(page, "loginPage cannot be null");
        c_->custom_login_page = true;
        detail::login_page_changed(*c_);
        return self();
    }
    Nullable<FormLoginConfigurer> loginProcessingUrl(const Nullable<String> &url) {
        c_->login_processing = rt::need(url, "loginProcessingUrl cannot be null");
        return self();
    }
    Nullable<FormLoginConfigurer> defaultSuccessUrl(const Nullable<String> &url) { return defaultSuccessUrl(url, false); }
    Nullable<FormLoginConfigurer> defaultSuccessUrl(const Nullable<String> &url, const Nullable<Boolean> &always) {
        c_->after_form.success_url = rt::need(url, "defaultSuccessUrl cannot be null");
        c_->after_form.always_success = rt::need(always, "alwaysUse is null");
        return self();
    }
    Nullable<FormLoginConfigurer> failureUrl(const Nullable<String> &url) {
        c_->after_form.failure_url = rt::need(url, "failureUrl cannot be null");
        c_->after_form.custom_failure = true;
        return self();
    }
    Nullable<FormLoginConfigurer> successHandler(const Nullable<AuthenticationSuccessHandler> &h) {
        c_->after_form.success_handler = rt::need(h, "successHandler cannot be null");
        return self();
    }
    Nullable<FormLoginConfigurer> failureHandler(const Nullable<AuthenticationFailureHandler> &h) {
        c_->after_form.failure_handler = rt::need(h, "failureHandler cannot be null");
        return self();
    }
    Nullable<FormLoginConfigurer> usernameParameter(const Nullable<String> &p) {
        c_->username_param = rt::need(p, "usernameParameter cannot be null");
        return self();
    }
    Nullable<FormLoginConfigurer> passwordParameter(const Nullable<String> &p) {
        c_->password_param = rt::need(p, "passwordParameter cannot be null");
        return self();
    }
    Nullable<FormLoginConfigurer> permitAll() { return permitAll(true); }
    Nullable<FormLoginConfigurer> permitAll(const Nullable<Boolean> &b) {
        if (rt::need(b, "permitAll is null")) {
            detail::Rule r;
            r.access = detail::Access::Permit;
            r.text = "permitAll";
            for (const String &u : {c_->login_page, c_->login_processing, c_->after_form.failure_url}) {
                r.matchers.push_back({"", u.substr(0, u.find('?'))});
            }
            c_->first_rules.push_back(r);
        }
        return self();
    }
    void off() { c_->form = false; }
};

class LogoutConfigurer : public detail::Configurer<LogoutConfigurer> {
public:
    COIL_CONFIGURER(LogoutConfigurer)
    Nullable<LogoutConfigurer> logoutUrl(const Nullable<String> &url) {
        c_->logout_url = rt::need(url, "logoutUrl cannot be null");
        return self();
    }
    Nullable<LogoutConfigurer> logoutSuccessUrl(const Nullable<String> &url) {
        c_->logout_success = rt::need(url, "logoutSuccessUrl cannot be null");
        return self();
    }
    Nullable<LogoutConfigurer> logoutSuccessHandler(const Nullable<LogoutSuccessHandler> &h) {
        c_->logout_success_handler = rt::need(h, "logoutSuccessHandler cannot be null");
        return self();
    }
    Nullable<LogoutConfigurer> addLogoutHandler(const Nullable<LogoutHandler> &h) {
        c_->logout_handlers.push_back(rt::need(h, "logoutHandler cannot be null"));
        return self();
    }
    Nullable<LogoutConfigurer> invalidateHttpSession(const Nullable<Boolean> &b) {
        c_->invalidate = rt::need(b, "invalidateHttpSession is null");
        return self();
    }
    Nullable<LogoutConfigurer> clearAuthentication(const Nullable<Boolean> &b) {
        c_->clear_auth = rt::need(b, "clearAuthentication is null");
        return self();
    }
    Nullable<LogoutConfigurer> deleteCookies(const Nullable<util::List<String>> &names) {
        for (const auto &n : rt::need(names, "cookieNamesToClear cannot be null").coil_items()) {
            c_->delete_cookies.push_back(rt::need(n, "cookie name"));
        }
        return self();
    }
    Nullable<LogoutConfigurer> permitAll() { return permitAll(true); }
    Nullable<LogoutConfigurer> permitAll(const Nullable<Boolean> &b) {
        if (rt::need(b, "permitAll is null")) {
            detail::Rule r;
            r.access = detail::Access::Permit;
            r.text = "permitAll";
            r.matchers.push_back({"", c_->logout_url});
            r.matchers.push_back({"", c_->logout_success.substr(0, c_->logout_success.find('?'))});
            c_->first_rules.push_back(r);
        }
        return self();
    }
    void off() { c_->logout = false; }
};

class FrameOptionsConfig;
class CacheControlConfig;

class HeadersConfigurer : public detail::Configurer<HeadersConfigurer> {
public:
    COIL_CONFIGURER(HeadersConfigurer)
    Nullable<HeadersConfigurer> frameOptions(const Nullable<Customizer<FrameOptionsConfig>> &c);
    Nullable<HeadersConfigurer> cacheControl(const Nullable<Customizer<CacheControlConfig>> &c);
    void off() { c_->headers = false; }
};

class FrameOptionsConfig : public detail::Configurer<FrameOptionsConfig> {
public:
    COIL_CONFIGURER(FrameOptionsConfig)
    Nullable<HeadersConfigurer> sameOrigin() { return set("SAMEORIGIN"); }
    Nullable<HeadersConfigurer> deny() { return set("DENY"); }
    Nullable<HeadersConfigurer> disable() { return set(""); }

private:
    Nullable<HeadersConfigurer> set(const char *v) {
        c_->frame_options = v;
        return HeadersConfigurer(c_);
    }
};

class CacheControlConfig : public detail::Configurer<CacheControlConfig> {
public:
    COIL_CONFIGURER(CacheControlConfig)
    Nullable<HeadersConfigurer> disable() {
        c_->cache_control = false;
        return HeadersConfigurer(c_);
    }
};

inline Nullable<HeadersConfigurer> HeadersConfigurer::frameOptions(const Nullable<Customizer<FrameOptionsConfig>> &c) {
    const_cast<Customizer<FrameOptionsConfig> &>(rt::need(c, "frameOptionsCustomizer is null")).customize(FrameOptionsConfig(c_));
    return self();
}
inline Nullable<HeadersConfigurer> HeadersConfigurer::cacheControl(const Nullable<Customizer<CacheControlConfig>> &c) {
    const_cast<Customizer<CacheControlConfig> &>(rt::need(c, "cacheControlCustomizer is null")).customize(CacheControlConfig(c_));
    return self();
}

class SessionManagementConfigurer : public detail::Configurer<SessionManagementConfigurer> {
public:
    COIL_CONFIGURER(SessionManagementConfigurer)
    Nullable<SessionManagementConfigurer> sessionCreationPolicy(const Nullable<SessionCreationPolicy> &p) {
        c_->session_policy = rt::need(p, "sessionCreationPolicy cannot be null").text();
        return self();
    }
    void off() { c_->session_policy = "IF_REQUIRED"; }
};

class ExceptionHandlingConfigurer : public detail::Configurer<ExceptionHandlingConfigurer> {
public:
    COIL_CONFIGURER(ExceptionHandlingConfigurer)
    Nullable<ExceptionHandlingConfigurer> accessDeniedPage(const Nullable<String> &page) {
        c_->access_denied_page = rt::need(page, "accessDeniedUrl cannot be null");
        return self();
    }
    Nullable<ExceptionHandlingConfigurer> accessDeniedHandler(const Nullable<AccessDeniedHandler> &h) {
        c_->denied_handler = rt::need(h, "accessDeniedHandler cannot be null");
        return self();
    }
    Nullable<ExceptionHandlingConfigurer> authenticationEntryPoint(const Nullable<AuthenticationEntryPoint> &e) {
        c_->entry_point = rt::need(e, "authenticationEntryPoint cannot be null");
        return self();
    }
    void off() {
        c_->access_denied_page.clear();
        c_->denied_handler = null;
        c_->entry_point = null;
    }
};

class RememberMeConfigurer : public detail::Configurer<RememberMeConfigurer> {
public:
    COIL_CONFIGURER(RememberMeConfigurer)
    Nullable<RememberMeConfigurer> key(const Nullable<String> &k) {
        c_->remember.key = rt::need(k, "key cannot be null");
        return self();
    }
    Nullable<RememberMeConfigurer> tokenValiditySeconds(const Nullable<Int> &n) {
        c_->remember.seconds = rt::need(n, "tokenValiditySeconds cannot be null");
        return self();
    }
    Nullable<RememberMeConfigurer> rememberMeParameter(const Nullable<String> &p) {
        c_->remember.param = rt::need(p, "rememberMeParameter cannot be null");
        return self();
    }
    Nullable<RememberMeConfigurer> rememberMeCookieName(const Nullable<String> &n) {
        c_->remember.cookie = rt::need(n, "rememberMeCookieName cannot be null");
        return self();
    }
    Nullable<RememberMeConfigurer> rememberMeCookieDomain(const Nullable<String> &d) {
        c_->remember.domain = rt::need(d, "rememberMeCookieDomain cannot be null");
        return self();
    }
    Nullable<RememberMeConfigurer> useSecureCookie(const Nullable<Boolean> &b) {
        c_->remember.secure = rt::need(b, "useSecureCookie is null");
        return self();
    }
    Nullable<RememberMeConfigurer> alwaysRemember(const Nullable<Boolean> &b) {
        c_->remember.always = rt::need(b, "alwaysRemember is null");
        return self();
    }
    Nullable<RememberMeConfigurer> userDetailsService(const Nullable<UserDetailsService> &u) {
        c_->remember.users = rt::need(u, "userDetailsService cannot be null");
        return self();
    }
    void off() { c_->remember.on = false; }
};

class AnonymousConfigurer : public detail::Configurer<AnonymousConfigurer> {
public:
    COIL_CONFIGURER(AnonymousConfigurer)
    void off() { c_->anonymous = false; }
};


class JwtConfigurer : public detail::Configurer<JwtConfigurer> {
public:
    static constexpr const char *coil_qualified = "coil.security.OAuth2ResourceServerConfigurer.JwtConfigurer";
    static constexpr const char *coil_simple = "JwtConfigurer";
    JwtConfigurer() = default;
    explicit JwtConfigurer(detail::ConfigPtr c) : Configurer(std::move(c)) {}
    Nullable<JwtConfigurer> decoder(const Nullable<jwt::JwtDecoder> &d) {
        c_->jwt_decoder = rt::need(d, "decoder cannot be null");
        return self();
    }
    Nullable<JwtConfigurer> jwtAuthenticationConverter(const Nullable<jwt::JwtAuthenticationConverter> &conv) {
        c_->jwt_converter = rt::need(conv, "converter cannot be null");
        return self();
    }
    void off() { c_->jwt = false; }
};

class OAuth2ResourceServerConfigurer : public detail::Configurer<OAuth2ResourceServerConfigurer> {
public:
    COIL_CONFIGURER(OAuth2ResourceServerConfigurer)
    Nullable<OAuth2ResourceServerConfigurer> jwt(const Nullable<Customizer<JwtConfigurer>> &c) {
        c_->jwt = true;
        const_cast<Customizer<JwtConfigurer> &>(rt::need(c, "jwtCustomizer is null")).customize(JwtConfigurer(c_));
        return self();
    }
    Nullable<OAuth2ResourceServerConfigurer> authenticationEntryPoint(const Nullable<AuthenticationEntryPoint> &e) {
        c_->bearer_entry_point = rt::need(e, "entryPoint cannot be null");
        return self();
    }
    Nullable<OAuth2ResourceServerConfigurer> accessDeniedHandler(const Nullable<AccessDeniedHandler> &h) {
        c_->bearer_denied_handler = rt::need(h, "accessDeniedHandler cannot be null");
        return self();
    }
    void off() { c_->jwt = false; }
};

class UserInfoEndpointConfig : public detail::Configurer<UserInfoEndpointConfig> {
public:
    static constexpr const char *coil_qualified = "coil.security.OAuth2LoginConfigurer.UserInfoEndpointConfig";
    static constexpr const char *coil_simple = "UserInfoEndpointConfig";
    UserInfoEndpointConfig() = default;
    explicit UserInfoEndpointConfig(detail::ConfigPtr c) : Configurer(std::move(c)) {}
    Nullable<UserInfoEndpointConfig> userService(const Nullable<oauth2::detail::PlainUsers> &u) {
        c_->oauth2_login.users = rt::need(u, "userService cannot be null");
        return self();
    }
    Nullable<UserInfoEndpointConfig> oidcUserService(const Nullable<oauth2::detail::OidcUsers> &u) {
        c_->oauth2_login.oidc_users = rt::need(u, "oidcUserService cannot be null");
        return self();
    }
    void off() {}
};

class OAuth2LoginConfigurer : public detail::Configurer<OAuth2LoginConfigurer> {
public:
    COIL_CONFIGURER(OAuth2LoginConfigurer)
    Nullable<OAuth2LoginConfigurer> clientRegistrationRepository(const Nullable<oauth2::ClientRegistrationRepository> &r) {
        c_->oauth2_login.clients = rt::need(r, "clientRegistrationRepository cannot be null");
        return self();
    }
    Nullable<OAuth2LoginConfigurer> userInfoEndpoint(const Nullable<Customizer<UserInfoEndpointConfig>> &c) {
        const_cast<Customizer<UserInfoEndpointConfig> &>(rt::need(c, "customizer is null")).customize(UserInfoEndpointConfig(c_));
        return self();
    }
    Nullable<OAuth2LoginConfigurer> loginPage(const Nullable<String> &page) {
        c_->login_page = rt::need(page, "loginPage cannot be null");
        c_->custom_login_page = true;
        detail::login_page_changed(*c_);
        return self();
    }
    Nullable<OAuth2LoginConfigurer> defaultSuccessUrl(const Nullable<String> &url) { return defaultSuccessUrl(url, false); }
    Nullable<OAuth2LoginConfigurer> defaultSuccessUrl(const Nullable<String> &url, const Nullable<Boolean> &always) {
        after().success_url = rt::need(url, "defaultSuccessUrl cannot be null");
        after().always_success = rt::need(always, "alwaysUse is null");
        return self();
    }
    Nullable<OAuth2LoginConfigurer> failureUrl(const Nullable<String> &url) {
        after().failure_url = rt::need(url, "failureUrl cannot be null");
        after().custom_failure = true;
        return self();
    }
    Nullable<OAuth2LoginConfigurer> successHandler(const Nullable<AuthenticationSuccessHandler> &h) {
        after().success_handler = rt::need(h, "successHandler cannot be null");
        return self();
    }
    Nullable<OAuth2LoginConfigurer> failureHandler(const Nullable<AuthenticationFailureHandler> &h) {
        after().failure_handler = rt::need(h, "failureHandler cannot be null");
        return self();
    }
    Nullable<OAuth2LoginConfigurer> permitAll() {
        detail::Rule r;
        r.access = detail::Access::Permit;
        r.text = "permitAll";
        for (const String &u : {c_->login_page, after().failure_url}) r.matchers.push_back({"", u.substr(0, u.find('?'))});
        c_->first_rules.push_back(r);
        return self();
    }
    void off() { c_->oauth2_login.on = false; }

private:
    detail::AfterLogin &after() { return c_->oauth2_login.after; }
};

#undef COIL_CONFIGURER

// What a @Bean method returns: the settings it was built from.
class SecurityFilterChain : public Object {
public:
    static constexpr const char *coil_qualified = "coil.security.SecurityFilterChain";
    SecurityFilterChain() = default;
    explicit SecurityFilterChain(std::shared_ptr<const detail::Config> c) : c_(std::move(c)) {}

    String coil_str() const { return "DefaultSecurityFilterChain"; }
    bool coil_eq(const SecurityFilterChain &o) const { return c_ == o.c_; }
    Int coil_hash() const { return static_cast<Int>(reinterpret_cast<std::uintptr_t>(c_.get()) >> 4); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<SecurityFilterChain> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

    const std::shared_ptr<const detail::Config> &config() const { return c_; }

private:
    std::shared_ptr<const detail::Config> c_;
};

// HttpSecurity: each @Bean method that asks for one gets a new one.
class HttpSecurity : public Object {
public:
    static constexpr bool coil_handle = true;
    static constexpr const char *coil_qualified = "coil.security.HttpSecurity";
    HttpSecurity() : c_(std::make_shared<detail::Config>()) {}
    explicit HttpSecurity(detail::ConfigPtr c) : c_(std::move(c)) {}

    Nullable<HttpSecurity> authorizeHttpRequests(const Nullable<Customizer<AuthorizationManagerRequestMatcherRegistry>> &c) {
        detail::not_built(c_);
        c_->authorize = true;
        run(c, AuthorizationManagerRequestMatcherRegistry(c_));
        return *this;
    }
    Nullable<HttpSecurity> httpBasic(const Nullable<Customizer<HttpBasicConfigurer>> &c) {
        c_->basic = true;
        return run(c, HttpBasicConfigurer(c_));
    }
    Nullable<HttpSecurity> formLogin(const Nullable<Customizer<FormLoginConfigurer>> &c) {
        c_->form = true;
        return run(c, FormLoginConfigurer(c_));
    }
    Nullable<HttpSecurity> logout(const Nullable<Customizer<LogoutConfigurer>> &c) { return run(c, LogoutConfigurer(c_)); }
    Nullable<HttpSecurity> cors(const Nullable<Customizer<CorsConfigurer>> &c) {
        detail::not_built(c_);
        c_->cors = c_->cors_set = true;
        return run(c, CorsConfigurer(c_));
    }
    Nullable<HttpSecurity> csrf(const Nullable<Customizer<CsrfConfigurer>> &c) { return run(c, CsrfConfigurer(c_)); }
    Nullable<HttpSecurity> headers(const Nullable<Customizer<HeadersConfigurer>> &c) { return run(c, HeadersConfigurer(c_)); }
    Nullable<HttpSecurity> sessionManagement(const Nullable<Customizer<SessionManagementConfigurer>> &c) {
        return run(c, SessionManagementConfigurer(c_));
    }
    Nullable<HttpSecurity> exceptionHandling(const Nullable<Customizer<ExceptionHandlingConfigurer>> &c) {
        return run(c, ExceptionHandlingConfigurer(c_));
    }
    Nullable<HttpSecurity> oauth2Login(const Nullable<Customizer<OAuth2LoginConfigurer>> &c) {
        detail::not_built(c_);
        c_->oauth2_login.on = true;
        return run(c, OAuth2LoginConfigurer(c_));
    }
    Nullable<HttpSecurity> rememberMe(const Nullable<Customizer<RememberMeConfigurer>> &c) {
        detail::not_built(c_);
        c_->remember.on = true;
        return run(c, RememberMeConfigurer(c_));
    }
    Nullable<HttpSecurity> anonymous(const Nullable<Customizer<AnonymousConfigurer>> &c) {
        return run(c, AnonymousConfigurer(c_));
    }
    Nullable<HttpSecurity> oauth2ResourceServer(const Nullable<Customizer<OAuth2ResourceServerConfigurer>> &c) {
        return run(c, OAuth2ResourceServerConfigurer(c_));
    }
    Nullable<HttpSecurity> securityMatcher(const Nullable<util::List<String>> &patterns) {
        detail::not_built(c_);
        for (auto &m : detail::matchers("", patterns)) c_->security_matchers.push_back(m);
        return *this;
    }
    Nullable<HttpSecurity> userDetailsService(const Nullable<UserDetailsService> &users) {
        c_->users = rt::need(users, "userDetailsService cannot be null");
        return *this;
    }
    Nullable<HttpSecurity> authenticationProvider(const Nullable<AuthenticationProvider> &p) {
        c_->provider = rt::need(p, "authenticationProvider cannot be null");
        return *this;
    }
    Nullable<HttpSecurity> authenticationManager(const Nullable<AuthenticationManager> &m) {
        c_->manager = rt::need(m, "authenticationManager cannot be null");
        return *this;
    }
    template <class C>
    Nullable<HttpSecurity> addFilterBefore(const Nullable<http::Filter> &f, const Nullable<lang::Class<C>> &) {
        return add_filter<C>(f, -1);
    }
    template <class C>
    Nullable<HttpSecurity> addFilterAfter(const Nullable<http::Filter> &f, const Nullable<lang::Class<C>> &) {
        return add_filter<C>(f, 1);
    }
    template <class C>
    Nullable<HttpSecurity> addFilterAt(const Nullable<http::Filter> &f, const Nullable<lang::Class<C>> &) {
        return add_filter<C>(f, 0);
    }
    Nullable<SecurityFilterChain> build() {
        detail::not_built(c_);
        c_->built = true;
        return SecurityFilterChain(std::make_shared<detail::Config>(*c_));
    }

    String coil_str() const { return "HttpSecurity"; }
    bool coil_eq(const HttpSecurity &o) const { return c_ == o.c_; }
    Int coil_hash() const { return static_cast<Int>(reinterpret_cast<std::uintptr_t>(c_.get()) >> 4); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<HttpSecurity> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

private:
    template <class T>
    Nullable<HttpSecurity> run(const Nullable<Customizer<T>> &c, T configurer) {
        detail::not_built(c_);
        const_cast<Customizer<T> &>(rt::need(c, "customizer cannot be null")).customize(configurer);
        return *this;
    }
    template <class C>
    Nullable<HttpSecurity> add_filter(const Nullable<http::Filter> &f, int where) {
        detail::not_built(c_);
        int anchor = detail::filter_position(C::coil_simple);
        if (anchor < 0) {
            throw detail::invalid(String("The Filter class ") + C::coil_qualified +
                                  " does not have a registered order and cannot be added without a specified order.");
        }
        c_->filters.push_back({rt::need(f, "filter cannot be null"), anchor, where});
        return *this;
    }
    detail::ConfigPtr c_;
};

namespace detail {
template <class Self>
Nullable<HttpSecurity> Configurer<Self>::disable() {
    not_built(c_);
    static_cast<Self &>(*this).off();
    return HttpSecurity(c_);
}
} // namespace detail

} // namespace security
} // namespace coil

#include <coil/security/filterchain.hpp>
