// coil.security's web security: Spring Security's authentication objects,
// users, the HttpSecurity configuration that a @Bean method turns into a
// SecurityFilterChain, and the filter chain that runs before the dispatcher.
// Included at the end of <coil/runtime.hpp>.
//
// The configurers that the lambdas of HttpSecurity's methods receive are
// handles: Coil objects are values, but `csrf -> csrf.disable()` has to
// change the HttpSecurity it came from.
#pragma once

#include <coil/runtime.hpp>
#include <coil/boot/boot.hpp>
#include <coil/security/jwt.hpp>
#include <coil/security/security.hpp>
#include <coil/web/web.hpp>

#include <cstring>
#include <map>
#include <mutex>
#include <unordered_map>

namespace coil {
namespace security {

namespace detail {

inline Panic fail(const char *type, const String &message) { return Panic(String(type) + ": " + message); }

// The exception classes of Spring Security, by their superclass. Exceptions
// the runtime throws travel as "Name: message" Panics.
inline const char *parent_of(const String &name) {
    static const char *const table[][2] = {
        {"AuthenticationException", "RuntimeException"},
        {"BadCredentialsException", "AuthenticationException"},
        {"UsernameNotFoundException", "AuthenticationException"},
        {"InsufficientAuthenticationException", "AuthenticationException"},
        {"AuthenticationCredentialsNotFoundException", "AuthenticationException"},
        {"AuthenticationServiceException", "AuthenticationException"},
        {"InternalAuthenticationServiceException", "AuthenticationServiceException"},
        {"ProviderNotFoundException", "AuthenticationException"},
        {"AccountStatusException", "AuthenticationException"},
        {"DisabledException", "AccountStatusException"},
        {"LockedException", "AccountStatusException"},
        {"AccountExpiredException", "AccountStatusException"},
        {"CredentialsExpiredException", "AccountStatusException"},
        {"OAuth2AuthenticationException", "AuthenticationException"},
        {"InvalidBearerTokenException", "OAuth2AuthenticationException"},
        {"AccessDeniedException", "RuntimeException"},
        {"AuthorizationDeniedException", "AccessDeniedException"},
        {"CsrfException", "AccessDeniedException"},
        {"InvalidCsrfTokenException", "CsrfException"},
        {"MissingCsrfTokenException", "CsrfException"},
    };
    for (const auto &row : table) {
        if (name == row[0]) return row[1];
    }
    return nullptr;
}

inline bool name_is(String name, const char *cls) {
    while (!name.empty()) {
        if (name == cls) return true;
        const char *p = parent_of(name);
        name = p ? p : "";
    }
    return false;
}

// Set by programs that use exceptions: is this thrown object of class `cls`
// (a coil.lang class), or of a subclass of it?
using InstanceOf = bool (*)(const Any &, const char *cls);
inline InstanceOf &instance_of() {
    static InstanceOf f = nullptr;
    return f;
}
inline bool set_instance_of(InstanceOf f) {
    instance_of() = f;
    return true;
}

// The class name an exception prints as: "BadCredentialsException: Bad credentials".
inline String type_of(const std::exception &e) {
    String text = e.what();
    return text.substr(0, text.find(": "));
}
inline String message_of(const std::exception &e) {
    String text = e.what();
    std::size_t colon = text.find(": ");
    return colon == String::npos ? String() : text.substr(colon + 2);
}

inline bool is_a(const std::exception &e, const char *cls) {
    if (const auto *t = dynamic_cast<const rt::Thrown *>(&e)) {
        if (instance_of() && instance_of()(*t->value(), cls)) return true;
    }
    return name_is(type_of(e), cls);
}

inline bool is_authentication_error(const std::exception &e) { return is_a(e, "AuthenticationException"); }
inline bool is_access_denied(const std::exception &e) { return is_a(e, "AccessDeniedException"); }

template <class T>
T &need_ref(Nullable<T> &n, const char *what) {
    return n.get(what);
}

inline String upper_hex(const crypto::Bytes &b) {
    String h = crypto::hex(b);
    for (char &c : h) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return h;
}

inline String random_uuid() {
    crypto::Bytes b = crypto::random_bytes(16);
    b[6] = static_cast<char>((b[6] & 0x0F) | 0x40);
    b[8] = static_cast<char>((b[8] & 0x3F) | 0x80);
    String h = crypto::hex(b);
    return h.substr(0, 8) + "-" + h.substr(8, 4) + "-" + h.substr(12, 4) + "-" + h.substr(16, 4) + "-" + h.substr(20);
}

inline bool istarts(const String &s, const char *prefix) {
    std::size_t n = std::strlen(prefix);
    if (s.size() < n) return false;
    for (std::size_t i = 0; i < n; i++) {
        if (std::tolower(static_cast<unsigned char>(s[i])) != std::tolower(static_cast<unsigned char>(prefix[i]))) {
            return false;
        }
    }
    return true;
}

} // namespace detail

// ---- Principals and authorities ------------------------------------------------

// java.security.Principal.
class Principal : public virtual Poly {
public:
    virtual Nullable<String> getName() = 0;
    Principal *coil_clone() const override = 0;
};

class GrantedAuthority : public virtual Poly {
public:
    virtual Nullable<String> getAuthority() = 0;
    GrantedAuthority *coil_clone() const override = 0;
};

} // namespace security

template <>
struct is_poly<security::Principal> : std::true_type {};
template <>
struct is_poly<security::GrantedAuthority> : std::true_type {};

namespace security {

template <class L>
class GrantedAuthority_coil_fn final : public rt::LambdaBase<GrantedAuthority> {
public:
    GrantedAuthority_coil_fn(const char *owner, L f) : rt::LambdaBase<GrantedAuthority>(owner), f_(std::move(f)) {}
    Nullable<String> getAuthority() override { return f_(); }
    GrantedAuthority_coil_fn *coil_clone() const override { return new GrantedAuthority_coil_fn(*this); }

private:
    L f_;
};
template <class L>
GrantedAuthority_coil_fn<L> GrantedAuthority_coil_lambda(const char *owner, L f) {
    return GrantedAuthority_coil_fn<L>(owner, std::move(f));
}

class SimpleGrantedAuthority : public detail::LibObject<GrantedAuthority, SimpleGrantedAuthority> {
public:
    static constexpr const char *coil_name = "coil.security.SimpleGrantedAuthority";
    SimpleGrantedAuthority() = default;
    explicit SimpleGrantedAuthority(const Nullable<String> &role) {
        if (role.is_null() || role.unchecked().empty()) {
            throw detail::invalid("A granted authority textual representation is required");
        }
        role_ = role.unchecked();
    }

    Nullable<String> getAuthority() override { return role_; }
    String coil_str() override { return role_; }
    Int coil_hash() override { return rt::jhash(role_); }
    bool coil_equals(const ObjView &o) override {
        const auto *a = o.as<SimpleGrantedAuthority>();
        return a && a->role_ == role_;
    }
    Nullable<String> toString() { return role_; }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<SimpleGrantedAuthority> &o) {
        return !o.is_null() && o.unchecked().role_ == role_;
    }

private:
    String role_;
};

using Authorities = util::Collection<GrantedAuthority>;

namespace detail {

inline std::vector<Nullable<GrantedAuthority>> items(const Nullable<Authorities> &c) {
    return c.is_null() ? std::vector<Nullable<GrantedAuthority>>() : c.unchecked().coil_items();
}

inline std::vector<String> names(const std::vector<Nullable<GrantedAuthority>> &as) {
    std::vector<String> out;
    for (auto a : as) {
        if (a.is_null()) continue;
        Nullable<String> n = a.get("authority").getAuthority();
        if (!n.is_null()) out.push_back(n.unchecked());
    }
    return out;
}

inline Nullable<Authorities> authorities(const std::vector<String> &names) {
    std::vector<Nullable<GrantedAuthority>> v;
    for (const String &n : names) v.emplace_back(SimpleGrantedAuthority(n));
    return Authorities::coil_from(std::move(v));
}

// [ROLE_A, ROLE_B], as Java prints a collection.
inline String list_text(const std::vector<String> &v) {
    String s = "[";
    for (std::size_t i = 0; i < v.size(); i++) s += (i ? ", " : "") + v[i];
    return s + "]";
}

} // namespace detail

// ---- Users -----------------------------------------------------------------------

class UserDetails : public virtual Poly {
public:
    virtual Nullable<Authorities> getAuthorities() = 0;
    virtual Nullable<String> getPassword() = 0;
    virtual Nullable<String> getUsername() = 0;
    virtual Nullable<Boolean> isAccountNonExpired() { return true; }
    virtual Nullable<Boolean> isAccountNonLocked() { return true; }
    virtual Nullable<Boolean> isCredentialsNonExpired() { return true; }
    virtual Nullable<Boolean> isEnabled() { return true; }
    UserDetails *coil_clone() const override = 0;
};

// The Authentication interface: who made the request, and what they may do.
class Authentication : public virtual Principal {
public:
    virtual Nullable<Authorities> getAuthorities() = 0;
    virtual Nullable<Any> getCredentials() = 0;
    virtual Nullable<Any> getDetails() = 0;
    virtual Nullable<Any> getPrincipal() = 0;
    virtual Nullable<Boolean> isAuthenticated() = 0;
    virtual void setAuthenticated(Nullable<Boolean> authenticated) = 0;
    Authentication *coil_clone() const override = 0;
};

} // namespace security

template <>
struct is_poly<security::UserDetails> : std::true_type {};
template <>
struct is_poly<security::Authentication> : std::true_type {};

namespace security {

class UserDetailsService : public virtual Poly {
public:
    virtual Nullable<UserDetails> loadUserByUsername(Nullable<String> username) = 0;
    UserDetailsService *coil_clone() const override = 0;
};

class AuthenticationManager : public virtual Poly {
public:
    virtual Nullable<Authentication> authenticate(Nullable<Authentication> authentication) = 0;
    AuthenticationManager *coil_clone() const override = 0;
};

class AuthenticationProvider : public virtual Poly {
public:
    virtual Nullable<Authentication> authenticate(Nullable<Authentication> authentication) = 0;
    AuthenticationProvider *coil_clone() const override = 0;
};

// Marks the two CSRF token repositories.
class CsrfTokenRepository : public virtual Poly {
public:
    CsrfTokenRepository *coil_clone() const override = 0;
    virtual bool cookie() const = 0;
    virtual String cookie_attributes() const { return ""; }
};

} // namespace security

template <>
struct is_poly<security::UserDetailsService> : std::true_type {};
template <>
struct is_poly<security::AuthenticationManager> : std::true_type {};
template <>
struct is_poly<security::AuthenticationProvider> : std::true_type {};
template <>
struct is_poly<security::CsrfTokenRepository> : std::true_type {};

namespace security {

template <class L>
class UserDetailsService_coil_fn final : public rt::LambdaBase<UserDetailsService> {
public:
    UserDetailsService_coil_fn(const char *owner, L f) : rt::LambdaBase<UserDetailsService>(owner), f_(std::move(f)) {}
    Nullable<UserDetails> loadUserByUsername(Nullable<String> u) override { return f_(u); }
    UserDetailsService_coil_fn *coil_clone() const override { return new UserDetailsService_coil_fn(*this); }

private:
    L f_;
};
template <class L>
UserDetailsService_coil_fn<L> UserDetailsService_coil_lambda(const char *owner, L f) {
    return UserDetailsService_coil_fn<L>(owner, std::move(f));
}

template <class L>
class AuthenticationManager_coil_fn final : public rt::LambdaBase<AuthenticationManager> {
public:
    AuthenticationManager_coil_fn(const char *owner, L f) : rt::LambdaBase<AuthenticationManager>(owner), f_(std::move(f)) {}
    Nullable<Authentication> authenticate(Nullable<Authentication> a) override { return f_(a); }
    AuthenticationManager_coil_fn *coil_clone() const override { return new AuthenticationManager_coil_fn(*this); }

private:
    L f_;
};
template <class L>
AuthenticationManager_coil_fn<L> AuthenticationManager_coil_lambda(const char *owner, L f) {
    return AuthenticationManager_coil_fn<L>(owner, std::move(f));
}

template <class L>
class AuthenticationProvider_coil_fn final : public rt::LambdaBase<AuthenticationProvider> {
public:
    AuthenticationProvider_coil_fn(const char *owner, L f) : rt::LambdaBase<AuthenticationProvider>(owner), f_(std::move(f)) {}
    Nullable<Authentication> authenticate(Nullable<Authentication> a) override { return f_(a); }
    AuthenticationProvider_coil_fn *coil_clone() const override { return new AuthenticationProvider_coil_fn(*this); }

private:
    L f_;
};
template <class L>
AuthenticationProvider_coil_fn<L> AuthenticationProvider_coil_lambda(const char *owner, L f) {
    return AuthenticationProvider_coil_fn<L>(owner, std::move(f));
}

namespace detail {

// What a principal is called: a UserDetails' username, a Principal's name,
// else its text.
inline String principal_name(const Nullable<Any> &p) {
    if (p.is_null()) return "";
    ObjView v = p.unchecked().view();
    if (const auto *u = v.as<UserDetails>()) return rt::str(const_cast<UserDetails *>(u)->getUsername());
    if (const auto *n = v.as<Principal>()) return rt::str(const_cast<Principal *>(n)->getName());
    if (const String *s = v.as<String>()) return *s;
    return v.ops->str(v.p);
}

template <class T>
Nullable<Any> any(const T &v) {
    return rt::any_of(rt::view(v));
}

// Spring's AbstractAuthenticationToken.
template <class Self>
class AuthToken : public LibObject<Authentication, Self> {
public:
    Nullable<Authorities> getAuthorities() override { return Authorities::coil_from(authorities_); }
    Nullable<Any> getDetails() override { return details_; }
    void setDetails(const Nullable<Any> &details) { details_ = details; }
    Nullable<Boolean> isAuthenticated() override { return authenticated_; }
    void setAuthenticated(Nullable<Boolean> b) override { authenticated_ = rt::need(b, "authenticated is null"); }
    Nullable<String> getName() override { return principal_name(this->getPrincipal()); }
    void eraseCredentials() {}

    String coil_str() override {
        return String(Self::coil_simple) + " [Principal=" + rt::str(this->getPrincipal()) +
               ", Credentials=[PROTECTED], Authenticated=" + (authenticated_ ? "true" : "false") +
               ", Details=" + rt::str(details_) + ", Granted Authorities=" + list_text(names(authorities_)) + "]";
    }
    Nullable<String> toString() { return coil_str(); }

protected:
    AuthToken() = default;
    explicit AuthToken(const Nullable<Authorities> &a) : authorities_(items(a)) {
        for (const auto &x : authorities_) {
            if (x.is_null()) throw invalid("Authorities collection cannot contain any null elements");
        }
    }
    std::vector<Nullable<GrantedAuthority>> authorities_;
    Nullable<Any> details_;
    bool authenticated_ = false;
};

} // namespace detail

class UsernamePasswordAuthenticationToken : public detail::AuthToken<UsernamePasswordAuthenticationToken> {
public:
    static constexpr const char *coil_name = "coil.security.UsernamePasswordAuthenticationToken";
    static constexpr const char *coil_simple = "UsernamePasswordAuthenticationToken";
    UsernamePasswordAuthenticationToken() = default;
    UsernamePasswordAuthenticationToken(const Nullable<Any> &principal, const Nullable<Any> &credentials)
        : principal_(principal), credentials_(credentials) {}
    UsernamePasswordAuthenticationToken(const Nullable<Any> &principal, const Nullable<Any> &credentials,
                                        const Nullable<Authorities> &authorities)
        : AuthToken(authorities), principal_(principal), credentials_(credentials) {
        authenticated_ = true;
    }

    static Nullable<UsernamePasswordAuthenticationToken> unauthenticated(const Nullable<Any> &principal,
                                                                       const Nullable<Any> &credentials) {
        return UsernamePasswordAuthenticationToken(principal, credentials);
    }
    static Nullable<UsernamePasswordAuthenticationToken> authenticated(const Nullable<Any> &principal,
                                                                     const Nullable<Any> &credentials,
                                                                     const Nullable<Authorities> &authorities) {
        return UsernamePasswordAuthenticationToken(principal, credentials, authorities);
    }

    Nullable<Any> getPrincipal() override { return principal_; }
    Nullable<Any> getCredentials() override { return credentials_; }
    void setAuthenticated(Nullable<Boolean> b) override {
        if (rt::need(b, "authenticated is null")) {
            throw detail::invalid("Cannot set this token to trusted - use constructor which takes a GrantedAuthority list instead");
        }
        authenticated_ = false;
    }
    void eraseCredentials() { credentials_ = null; }

private:
    Nullable<Any> principal_, credentials_;
};

class AnonymousAuthenticationToken : public detail::AuthToken<AnonymousAuthenticationToken> {
public:
    static constexpr const char *coil_name = "coil.security.AnonymousAuthenticationToken";
    static constexpr const char *coil_simple = "AnonymousAuthenticationToken";
    AnonymousAuthenticationToken() = default;
    AnonymousAuthenticationToken(const Nullable<String> &key, const Nullable<Any> &principal,
                                 const Nullable<Authorities> &authorities)
        : AuthToken(authorities), principal_(principal) {
        if (key.is_null() || key.unchecked().empty() || principal.is_null() || detail::principal_name(principal).empty() ||
            authorities_.empty()) {
            throw detail::invalid("Cannot pass null or empty values to constructor");
        }
        key_hash_ = rt::jhash(key.unchecked());
        authenticated_ = true;
    }

    Nullable<Any> getPrincipal() override { return principal_; }
    Nullable<Any> getCredentials() override { return String(""); }
    Nullable<Int> getKeyHash() { return key_hash_; }

private:
    Nullable<Any> principal_;
    Int key_hash_ = 0;
};

// Logged in by a remember-me cookie, in an earlier session.
class RememberMeAuthenticationToken : public detail::AuthToken<RememberMeAuthenticationToken> {
public:
    static constexpr const char *coil_name = "coil.security.RememberMeAuthenticationToken";
    static constexpr const char *coil_simple = "RememberMeAuthenticationToken";
    RememberMeAuthenticationToken() = default;
    RememberMeAuthenticationToken(const Nullable<String> &key, const Nullable<Any> &principal,
                                  const Nullable<Authorities> &authorities)
        : AuthToken(authorities), principal_(principal) {
        if (key.is_null() || key.unchecked().empty() || principal.is_null()) {
            throw detail::invalid("Cannot pass null or empty values to constructor");
        }
        key_hash_ = rt::jhash(key.unchecked());
        authenticated_ = true;
    }

    Nullable<Any> getPrincipal() override { return principal_; }
    Nullable<Any> getCredentials() override { return String(""); }
    Nullable<Int> getKeyHash() { return key_hash_; }

private:
    Nullable<Any> principal_;
    Int key_hash_ = 0;
};

namespace detail {

inline bool is_remembered(const Nullable<Authentication> &a) {
    return !a.is_null() && dynamic_cast<const RememberMeAuthenticationToken *>(&a.unchecked()) != nullptr;
}

inline bool is_anonymous(const Nullable<Authentication> &a) {
    return !a.is_null() && dynamic_cast<const AnonymousAuthenticationToken *>(&a.unchecked()) != nullptr;
}

// Authenticated, and not as the anonymous user.
inline bool is_authenticated(Nullable<Authentication> a) {
    if (a.is_null() || is_anonymous(a)) return false;
    Nullable<Boolean> b = a.get("authentication").isAuthenticated();
    return !b.is_null() && b.unchecked();
}

inline std::vector<String> authority_names(Nullable<Authentication> a) {
    if (a.is_null()) return {};
    return names(items(a.get("authentication").getAuthorities()));
}

} // namespace detail

class UserBuilder;

// Spring's User: a UserDetails with a username, a password and authorities.
class User : public detail::LibObject<UserDetails, User> {
public:
    static constexpr const char *coil_name = "coil.security.User";
    User() = default;
    User(const Nullable<String> &username, const Nullable<String> &password, const Nullable<Authorities> &authorities)
        : User(username, password, true, true, true, true, authorities) {}
    User(const Nullable<String> &username, const Nullable<String> &password, const Nullable<Boolean> &enabled,
         const Nullable<Boolean> &accountNonExpired, const Nullable<Boolean> &credentialsNonExpired,
         const Nullable<Boolean> &accountNonLocked, const Nullable<Authorities> &authorities)
        : password_(password) {
        if (username.is_null() || username.unchecked().empty() || password.is_null()) {
            throw detail::invalid("Cannot pass null or empty values to constructor");
        }
        username_ = username.unchecked();
        enabled_ = rt::need(enabled, "enabled is null");
        non_expired_ = rt::need(accountNonExpired, "accountNonExpired is null");
        credentials_ok_ = rt::need(credentialsNonExpired, "credentialsNonExpired is null");
        non_locked_ = rt::need(accountNonLocked, "accountNonLocked is null");
        std::vector<String> names = detail::names(detail::items(rt::need(authorities, "Cannot pass a null GrantedAuthority collection")));
        std::sort(names.begin(), names.end());
        names.erase(std::unique(names.begin(), names.end()), names.end());
        authorities_ = names;
    }

    static Nullable<UserBuilder> withUsername(const Nullable<String> &username);
    static Nullable<UserBuilder> builder();
    static Nullable<UserBuilder> withDefaultPasswordEncoder();
    static Nullable<UserBuilder> withUserDetails(const Nullable<UserDetails> &user);

    Nullable<Authorities> getAuthorities() override { return detail::authorities(authorities_); }
    Nullable<String> getPassword() override { return password_; }
    Nullable<String> getUsername() override { return username_; }
    Nullable<Boolean> isAccountNonExpired() override { return non_expired_; }
    Nullable<Boolean> isAccountNonLocked() override { return non_locked_; }
    Nullable<Boolean> isCredentialsNonExpired() override { return credentials_ok_; }
    Nullable<Boolean> isEnabled() override { return enabled_; }
    void eraseCredentials() { password_ = null; }

    String coil_str() override {
        return String("coil.security.User [Username=") + username_ + ", Password=[PROTECTED], Enabled=" +
               (enabled_ ? "true" : "false") + ", AccountNonExpired=" + (non_expired_ ? "true" : "false") +
               ", CredentialsNonExpired=" + (credentials_ok_ ? "true" : "false") +
               ", AccountNonLocked=" + (non_locked_ ? "true" : "false") +
               ", Granted Authorities=" + detail::list_text(authorities_) + "]";
    }
    // Users are equal when their usernames are, as in Spring.
    Int coil_hash() override { return rt::jhash(username_); }
    bool coil_equals(const ObjView &o) override {
        const auto *u = o.as<User>();
        return u && u->username_ == username_;
    }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<User> &o) { return !o.is_null() && o.unchecked().username_ == username_; }

private:
    String username_;
    Nullable<String> password_;
    std::vector<String> authorities_;
    bool enabled_ = true, non_expired_ = true, credentials_ok_ = true, non_locked_ = true;
};

// User.UserBuilder. Its methods change it and return it, so it works both
// chained and one statement at a time.
class UserBuilder : public Object {
public:
    static constexpr const char *coil_qualified = "coil.security.User.UserBuilder";
    UserBuilder() = default;

    Nullable<UserBuilder> username(const Nullable<String> &u) {
        username_ = rt::need(u, "username cannot be null");
        return *this;
    }
    Nullable<UserBuilder> password(const Nullable<String> &p) {
        password_ = rt::need(p, "password cannot be null");
        return *this;
    }
    Nullable<UserBuilder> passwordEncoder(const Nullable<util::function::Function<String, String>> &encoder) {
        encoder_ = rt::need(encoder, "encoder cannot be null");
        return *this;
    }
    Nullable<UserBuilder> roles(const Nullable<util::List<String>> &roles) {
        authorities_.clear();
        for (const auto &r : rt::need(roles, "roles cannot be null").coil_items()) {
            const String &role = rt::need(r, "role cannot be null");
            if (role.compare(0, 5, "ROLE_") == 0) {
                throw detail::invalid(role + " cannot start with ROLE_ (it is automatically added)");
            }
            authorities_.push_back("ROLE_" + role);
        }
        return *this;
    }
    Nullable<UserBuilder> authorities(const Nullable<util::List<String>> &authorities) {
        authorities_.clear();
        for (const auto &a : rt::need(authorities, "authorities cannot be null").coil_items()) {
            authorities_.push_back(rt::need(a, "authority cannot be null"));
        }
        return *this;
    }
    Nullable<UserBuilder> authorities(const Nullable<Authorities> &authorities) {
        authorities_ = detail::names(detail::items(rt::need(authorities, "authorities cannot be null")));
        return *this;
    }
    Nullable<UserBuilder> accountExpired(const Nullable<Boolean> &b) { return flag(expired_, b); }
    Nullable<UserBuilder> accountLocked(const Nullable<Boolean> &b) { return flag(locked_, b); }
    Nullable<UserBuilder> credentialsExpired(const Nullable<Boolean> &b) { return flag(credentials_expired_, b); }
    Nullable<UserBuilder> disabled(const Nullable<Boolean> &b) { return flag(disabled_, b); }

    Nullable<UserDetails> build() {
        Nullable<String> pw = password_;
        if (!encoder_.is_null() && !pw.is_null()) pw = encoder_.get("encoder").apply(pw);
        return User(username_, pw, !disabled_, !expired_, !credentials_expired_, !locked_,
                    detail::authorities(authorities_));
    }

    String coil_str() const { return "UserBuilder"; }
    bool coil_eq(const UserBuilder &o) const { return identity() == o.identity(); }
    Int coil_hash() const { return static_cast<Int>(identity()); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<UserBuilder> &o) { return rt::same(*this, o); }

private:
    Nullable<UserBuilder> flag(bool &f, const Nullable<Boolean> &b) {
        f = rt::need(b, "flag is null");
        return *this;
    }
    Nullable<String> username_, password_;
    std::vector<String> authorities_;
    Nullable<util::function::Function<String, String>> encoder_;
    bool expired_ = false, locked_ = false, credentials_expired_ = false, disabled_ = false;
};

inline Nullable<UserBuilder> User::withUsername(const Nullable<String> &username) {
    UserBuilder b;
    b.username(username);
    return b;
}
inline Nullable<UserBuilder> User::builder() { return UserBuilder(); }
inline Nullable<UserBuilder> User::withDefaultPasswordEncoder() {
    UserBuilder b;
    b.passwordEncoder(util::function::Function_coil_lambda<String, String>(
        "coil.security.User", [](Nullable<String> raw) -> Nullable<String> {
            BCryptPasswordEncoder e;
            return "{bcrypt}" + rt::need(e.encode(raw), "encoded");
        }));
    return b;
}
inline Nullable<UserBuilder> User::withUserDetails(const Nullable<UserDetails> &user) {
    UserDetails &u = const_cast<UserDetails &>(rt::need(user, "userDetails cannot be null"));
    UserBuilder b;
    b.username(u.getUsername());
    b.password(u.getPassword());
    b.authorities(u.getAuthorities());
    b.accountExpired(!rt::need(u.isAccountNonExpired(), "isAccountNonExpired()"));
    b.accountLocked(!rt::need(u.isAccountNonLocked(), "isAccountNonLocked()"));
    b.credentialsExpired(!rt::need(u.isCredentialsNonExpired(), "isCredentialsNonExpired()"));
    b.disabled(!rt::need(u.isEnabled(), "isEnabled()"));
    return b;
}

// Users kept in memory; every copy is the same store.
class InMemoryUserDetailsManager : public detail::LibObject<UserDetailsService, InMemoryUserDetailsManager> {
public:
    static constexpr const char *coil_name = "coil.security.InMemoryUserDetailsManager";
    InMemoryUserDetailsManager() : s_(std::make_shared<Store>()) {}
    explicit InMemoryUserDetailsManager(const Nullable<util::List<UserDetails>> &users) : InMemoryUserDetailsManager() {
        for (const auto &u : rt::need(users, "users cannot be null").coil_items()) createUser(u);
    }

    Nullable<UserDetails> loadUserByUsername(Nullable<String> username) override {
        const String &n = rt::need(username, "username is null");
        std::lock_guard<std::mutex> lk(s_->m);
        auto it = s_->users.find(lower(n));
        if (it == s_->users.end()) throw detail::fail("UsernameNotFoundException", n);
        return it->second;
    }
    void createUser(const Nullable<UserDetails> &user) {
        UserDetails &u = const_cast<UserDetails &>(rt::need(user, "user cannot be null"));
        String key = lower(rt::need(u.getUsername(), "username"));
        std::lock_guard<std::mutex> lk(s_->m);
        if (s_->users.count(key)) throw detail::invalid("user should not exist");
        s_->users.emplace(key, copy(u));
    }
    void updateUser(const Nullable<UserDetails> &user) {
        UserDetails &u = const_cast<UserDetails &>(rt::need(user, "user cannot be null"));
        String key = lower(rt::need(u.getUsername(), "username"));
        std::lock_guard<std::mutex> lk(s_->m);
        auto it = s_->users.find(key);
        if (it == s_->users.end()) throw detail::invalid("user should exist");
        it->second = copy(u);
    }
    void deleteUser(const Nullable<String> &username) {
        std::lock_guard<std::mutex> lk(s_->m);
        s_->users.erase(lower(rt::need(username, "username is null")));
    }
    Nullable<Boolean> userExists(const Nullable<String> &username) {
        std::lock_guard<std::mutex> lk(s_->m);
        return s_->users.count(lower(rt::need(username, "username is null"))) != 0;
    }
    void changePassword(const Nullable<String> &, const Nullable<String> &newPassword) {
        Nullable<Authentication> &a = current();
        if (a.is_null()) {
            throw Panic("AccessDeniedException: Can't change password as no Authentication object found in context for current user.");
        }
        String key = lower(rt::str(a.get("authentication").getName()));
        std::lock_guard<std::mutex> lk(s_->m);
        auto it = s_->users.find(key);
        if (it == s_->users.end()) throw Panic("IllegalStateException: Current user doesn't exist in database.");
        UserDetails &u = it->second.get("user");
        it->second = User(u.getUsername(), newPassword, u.isEnabled(), u.isAccountNonExpired(), u.isCredentialsNonExpired(),
                          u.isAccountNonLocked(), u.getAuthorities());
    }

private:
    struct Store {
        std::mutex m;
        std::map<String, Nullable<UserDetails>> users;
    };
    static String lower(String s) {
        for (char &c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    }
    static Nullable<UserDetails> copy(UserDetails &u) {
        return User(u.getUsername(), u.getPassword(), u.isEnabled(), u.isAccountNonExpired(), u.isCredentialsNonExpired(),
                    u.isAccountNonLocked(), u.getAuthorities());
    }
    static Nullable<Authentication> &current();
    std::shared_ptr<Store> s_;
};

// ---- The security context --------------------------------------------------------

namespace detail {
struct ContextState {
    std::mutex m;
    Nullable<Authentication> auth;
};
} // namespace detail

// A handle: getContext().setAuthentication(a) changes the thread's context.
class SecurityContext : public Object {
public:
    static constexpr bool coil_handle = true;
    static constexpr const char *coil_qualified = "coil.security.SecurityContext";
    SecurityContext() = default;
    explicit SecurityContext(std::shared_ptr<detail::ContextState> s) : s_(std::move(s)) {}

    Nullable<Authentication> getAuthentication() {
        if (!s_) return null;
        std::lock_guard<std::mutex> lk(s_->m);
        return s_->auth;
    }
    void setAuthentication(const Nullable<Authentication> &a) {
        if (!s_) s_ = std::make_shared<detail::ContextState>();
        std::lock_guard<std::mutex> lk(s_->m);
        s_->auth = a;
    }

    String coil_str() const {
        if (!s_ || s_->auth.is_null()) return "SecurityContextImpl [Null authentication]";
        Nullable<Authentication> a = s_->auth;
        return "SecurityContextImpl [Authentication=" + rt::str(a) + "]";
    }
    bool coil_eq(const SecurityContext &o) const { return s_ == o.s_; }
    Int coil_hash() const { return static_cast<Int>(reinterpret_cast<std::uintptr_t>(s_.get()) >> 4); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<SecurityContext> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

    const std::shared_ptr<detail::ContextState> &state() const { return s_; }

private:
    std::shared_ptr<detail::ContextState> s_;
};

// Each thread has its own context: a request's is set up by the filter chain.
class SecurityContextHolder {
public:
    static Nullable<SecurityContext> getContext() { return SecurityContext(slot()); }
    static void setContext(const Nullable<SecurityContext> &ctx) {
        const SecurityContext &c = rt::need(ctx, "Only non-null SecurityContext instances are permitted");
        slot() = c.state() ? c.state() : std::make_shared<detail::ContextState>();
    }
    static void clearContext() { slot() = std::make_shared<detail::ContextState>(); }
    static Nullable<SecurityContext> createEmptyContext() {
        return SecurityContext(std::make_shared<detail::ContextState>());
    }

    // The thread's context state.
    static std::shared_ptr<detail::ContextState> &slot() {
        thread_local std::shared_ptr<detail::ContextState> s = std::make_shared<detail::ContextState>();
        return s;
    }
    static Nullable<Authentication> authentication() {
        auto &s = slot();
        std::lock_guard<std::mutex> lk(s->m);
        return s->auth;
    }
    static void set(const Nullable<Authentication> &a) {
        auto &s = slot();
        std::lock_guard<std::mutex> lk(s->m);
        s->auth = a;
    }
};

inline Nullable<Authentication> &InMemoryUserDetailsManager::current() {
    thread_local Nullable<Authentication> a;
    a = SecurityContextHolder::authentication();
    return a;
}

// ---- Authenticating ---------------------------------------------------------------

namespace detail {

// Spring's DaoAuthenticationProvider, the checks and messages included.
inline Nullable<Authentication> authenticate_user(UserDetailsService &users, PasswordEncoder &encoder,
                                                  Nullable<Authentication> request) {
    Authentication &req = request.get("authentication");
    String username = rt::str(req.getName());
    if (username == "null") username = "NONE_PROVIDED";
    Nullable<UserDetails> loaded;
    try {
        loaded = users.loadUserByUsername(username);
    } catch (const std::exception &e) {
        if (is_a(e, "UsernameNotFoundException")) throw fail("BadCredentialsException", "Bad credentials");
        if (is_a(e, "AuthenticationException")) throw;
        throw fail("InternalAuthenticationServiceException", message_of(e).empty() ? String(e.what()) : message_of(e));
    }
    if (loaded.is_null()) {
        throw fail("InternalAuthenticationServiceException",
                   "UserDetailsService returned null, which is an interface contract violation");
    }
    UserDetails &user = loaded.get("user");
    auto yes = [](Nullable<Boolean> b) { return !b.is_null() && b.unchecked(); };
    if (!yes(user.isAccountNonLocked())) throw fail("LockedException", "User account is locked");
    if (!yes(user.isEnabled())) throw fail("DisabledException", "User is disabled");
    if (!yes(user.isAccountNonExpired())) throw fail("AccountExpiredException", "User account has expired");
    Nullable<Any> credentials = req.getCredentials();
    if (credentials.is_null()) throw fail("BadCredentialsException", "Bad credentials");
    String presented = rt::str(credentials);
    Nullable<String> stored = user.getPassword();
    Nullable<Boolean> ok = encoder.matches(presented, stored);
    if (ok.is_null() || !ok.unchecked()) throw fail("BadCredentialsException", "Bad credentials");
    if (!yes(user.isCredentialsNonExpired())) throw fail("CredentialsExpiredException", "User credentials have expired");
    UsernamePasswordAuthenticationToken result(any(user), null, user.getAuthorities());
    result.setDetails(req.getDetails());
    return result;
}

} // namespace detail

class DaoAuthenticationProvider : public detail::LibObject<AuthenticationProvider, DaoAuthenticationProvider> {
public:
    static constexpr const char *coil_name = "coil.security.DaoAuthenticationProvider";
    DaoAuthenticationProvider() : s_(std::make_shared<State>()) {}
    explicit DaoAuthenticationProvider(const Nullable<PasswordEncoder> &encoder) : DaoAuthenticationProvider() {
        setPasswordEncoder(encoder);
    }

    void setUserDetailsService(const Nullable<UserDetailsService> &users) {
        s_->users = rt::need(users, "userDetailsService cannot be null");
    }
    void setPasswordEncoder(const Nullable<PasswordEncoder> &encoder) {
        s_->encoder = rt::need(encoder, "passwordEncoder cannot be null");
    }

    Nullable<Authentication> authenticate(Nullable<Authentication> a) override {
        if (s_->users.is_null()) throw Panic("IllegalArgumentException: A UserDetailsService must be set");
        if (s_->encoder.is_null()) s_->encoder = PasswordEncoderFactories::createDelegatingPasswordEncoder();
        return detail::authenticate_user(s_->users.get("users"), s_->encoder.get("encoder"), a);
    }

private:
    struct State {
        Nullable<UserDetailsService> users;
        Nullable<PasswordEncoder> encoder;
    };
    std::shared_ptr<State> s_;
};

// Asks each provider in turn; erases the credentials of the result.
class ProviderManager : public detail::LibObject<AuthenticationManager, ProviderManager> {
public:
    static constexpr const char *coil_name = "coil.security.ProviderManager";
    ProviderManager() = default;
    explicit ProviderManager(const Nullable<util::List<AuthenticationProvider>> &providers)
        : providers_(rt::need(providers, "providers list cannot be null").coil_items()) {
        for (const auto &p : providers_) {
            if (p.is_null()) throw detail::invalid("providers list cannot contain null values");
        }
    }

    Nullable<Authentication> authenticate(Nullable<Authentication> a) override {
        std::exception_ptr last;
        for (auto p : providers_) {
            try {
                Nullable<Authentication> r = p.get("provider").authenticate(a);
                if (r.is_null()) continue;
                if (auto *t = dynamic_cast<UsernamePasswordAuthenticationToken *>(&r.get("result"))) t->eraseCredentials();
                return r;
            } catch (const std::exception &e) {
                if (!detail::is_authentication_error(e) || detail::is_a(e, "AccountStatusException") ||
                    detail::is_a(e, "InternalAuthenticationServiceException")) {
                    throw;
                }
                last = std::current_exception();
            }
        }
        if (last) std::rethrow_exception(last);
        throw detail::fail("ProviderNotFoundException",
                           "No AuthenticationProvider found for " +
                               String(a.is_null() ? "null" : a.unchecked().coil_class_name()));
    }

private:
    std::vector<Nullable<AuthenticationProvider>> providers_;
};

// Who made the request: a WebAuthenticationDetails.
class WebAuthenticationDetails : public Object {
public:
    static constexpr const char *coil_qualified = "coil.security.WebAuthenticationDetails";
    WebAuthenticationDetails() = default;
    WebAuthenticationDetails(String remote, Nullable<String> session) : remote_(std::move(remote)), session_(std::move(session)) {}
    Nullable<String> getRemoteAddress() { return remote_; }
    Nullable<String> getSessionId() { return session_; }

    String coil_str() const {
        return "WebAuthenticationDetails [RemoteIpAddress=" + remote_ + ", SessionId=" + rt::str(session_) + "]";
    }
    bool coil_eq(const WebAuthenticationDetails &o) const { return remote_ == o.remote_ && rt::str(session_) == rt::str(o.session_); }
    Int coil_hash() const { return rt::jhash(coil_str()); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<WebAuthenticationDetails> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

private:
    String remote_;
    Nullable<String> session_;
};

namespace detail {
// The session of the request being handled, if it has one: set by the chain.
inline Nullable<String> &current_session_id() {
    thread_local Nullable<String> id;
    return id;
}
} // namespace detail

class WebAuthenticationDetailsSource : public Object {
public:
    static constexpr const char *coil_qualified = "coil.security.WebAuthenticationDetailsSource";
    Nullable<WebAuthenticationDetails> buildDetails(const Nullable<http::Request> &request) {
        http::Request r = rt::need(request, "request is null");
        return WebAuthenticationDetails(rt::str(r.getRemoteAddr()), detail::current_session_id());
    }
    String coil_str() const { return "WebAuthenticationDetailsSource"; }
    bool coil_eq(const WebAuthenticationDetailsSource &) const { return true; }
    Int coil_hash() const { return 1; }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<WebAuthenticationDetailsSource> &o) { return !o.is_null(); }
};

} // namespace security
} // namespace coil

#include <coil/security/websecurity.hpp>
