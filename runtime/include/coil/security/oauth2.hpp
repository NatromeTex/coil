// OAuth2 and OpenID Connect clients: JWK sets fetched from a URL, the
// registrations of the providers that users can log in with, and the users
// they give. The two filters of oauth2Login() are in filterchain.hpp. Part of
// <coil/security/web.hpp>.
#pragma once

#include <coil/net/http_client.hpp>
#include <coil/security/web.hpp>

#include <chrono>

namespace coil {
namespace security {

namespace jwt {

namespace detail {

inline Claims fetch_json(const String &url, const char *what) {
    net::HttpReply r = net::http("GET", url, {{"Accept", "application/json"}});
    if (r.status != 200) throw net::IoError(url + " answered with status " + std::to_string(r.status));
    return claims_of(parse_json(r.body, what));
}
inline String text_of(const Claims &c, const char *name) {
    Nullable<String> v = as_string(c, name);
    return v.is_null() ? String() : v.unchecked();
}
inline String without_slash(String s) {
    while (!s.empty() && s.back() == '/') s.pop_back();
    return s;
}

// A provider's OpenID configuration, fetched once.
inline Claims discover(const String &issuer) {
    static std::mutex m;
    static std::map<String, Claims> known;
    {
        std::lock_guard<std::mutex> lk(m);
        auto it = known.find(issuer);
        if (it != known.end()) return it->second;
    }
    Claims c = fetch_json(without_slash(issuer) + "/.well-known/openid-configuration", "The provider configuration");
    if (text_of(c, "issuer") != issuer) {
        throw net::IoError("The Issuer \"" + text_of(c, "issuer") + "\" provided in the configuration metadata did not match "
                           "the requested issuer \"" + issuer + "\"");
    }
    std::lock_guard<std::mutex> lk(m);
    return known[issuer] = c;
}

} // namespace detail

// The keys that a URL gives, or that an issuer's configuration points to.
// They are kept for five minutes; a key ID that isn't among them has them
// fetched again, but not all the time.
class RemoteJWKSet : public security::detail::LibObject<JWKSource, RemoteJWKSet> {
public:
    static constexpr const char *coil_name = "coil.security.jwt.RemoteJWKSet";
    RemoteJWKSet() : s_(std::make_shared<State>()) {}
    RemoteJWKSet(String uri, String issuer) : RemoteJWKSet() {
        s_->uri = std::move(uri);
        s_->issuer = std::move(issuer);
    }
    std::vector<detail::JwkData> keys(const String &kid) override {
        using namespace std::chrono;
        std::lock_guard<std::mutex> lk(s_->m);
        auto age = steady_clock::now() - s_->fetched;
        bool found = kid.empty();
        for (const auto &k : s_->keys) found = found || k.kid == kid;
        if (!s_->have || age > minutes(5) || (!found && age > seconds(10))) {
            try {
                if (s_->uri.empty()) s_->uri = detail::text_of(detail::discover(s_->issuer), "jwks_uri");
                net::HttpReply r = net::http("GET", s_->uri, {{"Accept", "application/json, application/jwk-set+json"}});
                if (r.status != 200) throw net::IoError(s_->uri + " answered with status " + std::to_string(r.status));
                s_->keys = ImmutableJWKSet(JWKSet::parse(r.body)).keys("");
            } catch (const std::exception &e) {
                throw Panic(String("JwtException: An error occurred while attempting to decode the Jwt: "
                                   "Couldn't retrieve remote JWK set: ") + e.what());
            }
            s_->have = true;
            s_->fetched = steady_clock::now();
        }
        return s_->keys;
    }

private:
    struct State {
        std::mutex m;
        String uri, issuer;
        bool have = false;
        std::vector<detail::JwkData> keys;
        std::chrono::steady_clock::time_point fetched;
    };
    std::shared_ptr<State> s_;
};

inline Nullable<JwkSourceJwtDecoderBuilder> NimbusJwtDecoder::withJwkSetUri(const Nullable<String> &uri) {
    return JwkSourceJwtDecoderBuilder(RemoteJWKSet(rt::need(uri, "jwkSetUri cannot be empty"), ""));
}
inline Nullable<JwkSourceJwtDecoderBuilder> NimbusJwtDecoder::withIssuerLocation(const Nullable<String> &issuer) {
    const String &i = rt::need(issuer, "issuer cannot be empty");
    return JwkSourceJwtDecoderBuilder(RemoteJWKSet("", i), JwtValidators::createDefaultWithIssuer(i));
}

class JwtDecoders {
public:
    static Nullable<JwtDecoder> fromIssuerLocation(const Nullable<String> &issuer) {
        return NimbusJwtDecoder::withIssuerLocation(issuer).get("builder").build();
    }
};

} // namespace jwt

namespace oauth2 {

using jwt::Claims;

namespace detail {

using jwt::detail::text_of;

inline Panic error(const String &code, const String &why) {
    return security::detail::fail("OAuth2AuthenticationException", "[" + code + "] " + why);
}
inline String encode(const String &s) { // for a URL or a form
    String out;
    for (char c : s) {
        if (std::isalnum(static_cast<unsigned char>(c)) || std::strchr("-_.~", c)) out += c;
        else out += "%" + security::detail::upper_hex(crypto::Bytes(1, c));
    }
    return out;
}
inline String form(const std::vector<std::pair<String, String>> &fields) {
    String out;
    for (const auto &f : fields) out += (out.empty() ? "" : "&") + encode(f.first) + "=" + encode(f.second);
    return out;
}

// A constant with a name, such as AuthorizationGrantType.AUTHORIZATION_CODE.
template <class Self>
class Named : public Object {
public:
    static constexpr bool coil_handle = true;
    Named() = default;
    explicit Named(const Nullable<String> &value) : value_(rt::need(value, "value cannot be empty")) {}
    Nullable<String> getValue() const { return value_; }
    const String &text() const { return value_; }
    String coil_str() const { return value_; }
    bool coil_eq(const Self &o) const { return value_ == o.value_; }
    Int coil_hash() const { return rt::jhash(value_); }
    COIL_JWT_VALUE(Self)

private:
    String value_;
};

struct Registration {
    String id, client_id, client_secret, name, method = "client_secret_basic";
    String redirect = "{baseUrl}/{action}/oauth2/code/{registrationId}";
    std::vector<String> scopes;
    String authorization_uri, token_uri, user_info_uri, user_name_attribute, jwk_set_uri, issuer;

    bool openid() const { return std::find(scopes.begin(), scopes.end(), "openid") != scopes.end(); }
    // With what the issuer's configuration says about the rest.
    Registration complete() const {
        Registration r = *this;
        if (issuer.empty() || (!authorization_uri.empty() && !token_uri.empty())) return r;
        Claims c;
        try {
            c = jwt::detail::discover(issuer);
        } catch (const std::exception &e) {
            throw error("invalid_client_registration", String("Unable to resolve the configuration of the issuer: ") + e.what());
        }
        auto take = [&c](String &to, const char *name) {
            if (to.empty()) to = text_of(c, name);
        };
        take(r.authorization_uri, "authorization_endpoint");
        take(r.token_uri, "token_endpoint");
        take(r.user_info_uri, "userinfo_endpoint");
        take(r.jwk_set_uri, "jwks_uri");
        return r;
    }
};

} // namespace detail

class ClientAuthenticationMethod : public detail::Named<ClientAuthenticationMethod> {
public:
    static constexpr const char *coil_qualified = "coil.security.oauth2.ClientAuthenticationMethod";
    using Named::Named;
    static const Nullable<ClientAuthenticationMethod> CLIENT_SECRET_BASIC, CLIENT_SECRET_POST, NONE;
};
inline const Nullable<ClientAuthenticationMethod> ClientAuthenticationMethod::CLIENT_SECRET_BASIC =
    ClientAuthenticationMethod(String("client_secret_basic"));
inline const Nullable<ClientAuthenticationMethod> ClientAuthenticationMethod::CLIENT_SECRET_POST =
    ClientAuthenticationMethod(String("client_secret_post"));
inline const Nullable<ClientAuthenticationMethod> ClientAuthenticationMethod::NONE = ClientAuthenticationMethod(String("none"));

class AuthorizationGrantType : public detail::Named<AuthorizationGrantType> {
public:
    static constexpr const char *coil_qualified = "coil.security.oauth2.AuthorizationGrantType";
    using Named::Named;
    static const Nullable<AuthorizationGrantType> AUTHORIZATION_CODE;
};
inline const Nullable<AuthorizationGrantType> AuthorizationGrantType::AUTHORIZATION_CODE =
    AuthorizationGrantType(String("authorization_code"));

class ClientRegistrationBuilder;

// A provider, and this application as it knows it.
class ClientRegistration : public Object {
public:
    static constexpr const char *coil_qualified = "coil.security.oauth2.ClientRegistration";
    ClientRegistration() = default;
    explicit ClientRegistration(detail::Registration d) : d_(std::move(d)) {}
    static Nullable<ClientRegistrationBuilder> withRegistrationId(const Nullable<String> &id);
    Nullable<String> getRegistrationId() const { return d_.id; }
    Nullable<String> getClientId() const { return d_.client_id; }
    Nullable<String> getClientName() const { return d_.name; }
    Nullable<String> getRedirectUri() const { return d_.redirect; }
    Nullable<util::Set<String>> getScopes() const {
        util::Set<String> s;
        for (const String &x : d_.scopes) s.add(x);
        return s;
    }
    const detail::Registration &data() const { return d_; }

    // Never the secret.
    String coil_str() const {
        return "ClientRegistration{registrationId='" + d_.id + "', clientId='" + d_.client_id + "', clientName='" + d_.name + "'}";
    }
    bool coil_eq(const ClientRegistration &o) const { return d_.id == o.d_.id && d_.client_id == o.d_.client_id; }
    Int coil_hash() const { return rt::jhash(d_.id); }
    COIL_JWT_VALUE(ClientRegistration)

private:
    detail::Registration d_;
};

class ClientRegistrationBuilder : public Object {
    using Me = Nullable<ClientRegistrationBuilder>;
    Me set(String &to, const Nullable<String> &v, const char *what) {
        to = rt::need(v, what);
        return *this;
    }

public:
    static constexpr const char *coil_qualified = "coil.security.oauth2.ClientRegistration.Builder";
    ClientRegistrationBuilder() = default;
    explicit ClientRegistrationBuilder(detail::Registration d) : d_(std::move(d)) {}
    Me registrationId(const Nullable<String> &v) { return set(d_.id, v, "registrationId"); }
    Me clientId(const Nullable<String> &v) { return set(d_.client_id, v, "clientId"); }
    Me clientSecret(const Nullable<String> &v) { return set(d_.client_secret, v, "clientSecret"); }
    Me clientName(const Nullable<String> &v) { return set(d_.name, v, "clientName"); }
    Me redirectUri(const Nullable<String> &v) { return set(d_.redirect, v, "redirectUri"); }
    Me authorizationUri(const Nullable<String> &v) { return set(d_.authorization_uri, v, "authorizationUri"); }
    Me tokenUri(const Nullable<String> &v) { return set(d_.token_uri, v, "tokenUri"); }
    Me userInfoUri(const Nullable<String> &v) { return set(d_.user_info_uri, v, "userInfoUri"); }
    Me userNameAttributeName(const Nullable<String> &v) { return set(d_.user_name_attribute, v, "userNameAttributeName"); }
    Me jwkSetUri(const Nullable<String> &v) { return set(d_.jwk_set_uri, v, "jwkSetUri"); }
    Me issuerUri(const Nullable<String> &v) { return set(d_.issuer, v, "issuerUri"); }
    Me clientAuthenticationMethod(const Nullable<ClientAuthenticationMethod> &m) {
        d_.method = rt::need(m, "clientAuthenticationMethod").text();
        return *this;
    }
    Me authorizationGrantType(const Nullable<AuthorizationGrantType> &t) {
        if (rt::need(t, "authorizationGrantType").text() != "authorization_code") {
            throw security::detail::invalid("only AuthorizationGrantType.AUTHORIZATION_CODE is supported");
        }
        return *this;
    }
    Me scope(const Nullable<util::List<String>> &scopes) {
        d_.scopes.clear();
        for (const auto &s : rt::need(scopes, "scope cannot be null").coil_items()) d_.scopes.push_back(rt::need(s, "scope"));
        return *this;
    }
    Nullable<ClientRegistration> build() {
        auto need = [](const String &v, const char *what) {
            if (v.empty()) throw security::detail::invalid(String(what) + " cannot be empty");
        };
        need(d_.id, "registrationId");
        need(d_.client_id, "clientId");
        need(d_.redirect, "redirectUri");
        if (d_.issuer.empty()) {
            need(d_.authorization_uri, "authorizationUri");
            need(d_.token_uri, "tokenUri");
        }
        if (d_.name.empty()) d_.name = d_.id;
        return ClientRegistration(d_);
    }
    COIL_JWT_IDENTITY(ClientRegistrationBuilder, "ClientRegistration.Builder")

private:
    detail::Registration d_;
};

inline Nullable<ClientRegistrationBuilder> ClientRegistration::withRegistrationId(const Nullable<String> &id) {
    detail::Registration d;
    d.id = rt::need(id, "registrationId cannot be empty");
    return ClientRegistrationBuilder(d);
}

class ClientRegistrations {
public:
    // The provider's addresses come from its OpenID configuration, which is
    // read at the first login.
    static Nullable<ClientRegistrationBuilder> fromIssuerLocation(const Nullable<String> &issuer) {
        detail::Registration d;
        d.issuer = rt::need(issuer, "issuer cannot be empty");
        std::size_t at = d.issuer.find("://");
        String host = at == String::npos ? d.issuer : d.issuer.substr(at + 3);
        d.id = host.substr(0, host.find_first_of(":/"));
        d.name = d.issuer;
        d.scopes = {"openid"};
        return ClientRegistrationBuilder(d);
    }
};

// Spring Boot's CommonOAuth2Provider.
class CommonOAuth2Provider : public detail::Named<CommonOAuth2Provider> {
public:
    static constexpr const char *coil_qualified = "coil.security.oauth2.CommonOAuth2Provider";
    using Named::Named;
    static const Nullable<CommonOAuth2Provider> GOOGLE, GITHUB;
    Nullable<ClientRegistrationBuilder> getBuilder(const Nullable<String> &id) const {
        detail::Registration d;
        fill(text(), d);
        d.id = rt::need(id, "registrationId cannot be empty");
        return ClientRegistrationBuilder(d);
    }
    static bool fill(const String &name, detail::Registration &d) {
        if (name == "google") {
            d.scopes = {"openid", "profile", "email"};
            d.authorization_uri = "https://accounts.google.com/o/oauth2/v2/auth";
            d.token_uri = "https://www.googleapis.com/oauth2/v4/token";
            d.jwk_set_uri = "https://www.googleapis.com/oauth2/v3/certs";
            d.issuer = "https://accounts.google.com";
            d.user_info_uri = "https://www.googleapis.com/oauth2/v3/userinfo";
            d.user_name_attribute = "sub";
            d.name = "Google";
        } else if (name == "github") {
            d.scopes = {"read:user"};
            d.authorization_uri = "https://github.com/login/oauth/authorize";
            d.token_uri = "https://github.com/login/oauth/access_token";
            d.user_info_uri = "https://api.github.com/user";
            d.user_name_attribute = "id";
            d.name = "GitHub";
        } else {
            return false;
        }
        return true;
    }
};
inline const Nullable<CommonOAuth2Provider> CommonOAuth2Provider::GOOGLE = CommonOAuth2Provider(String("google"));
inline const Nullable<CommonOAuth2Provider> CommonOAuth2Provider::GITHUB = CommonOAuth2Provider(String("github"));

class ClientRegistrationRepository : public virtual Poly {
public:
    virtual Nullable<ClientRegistration> findByRegistrationId(Nullable<String> id) = 0;
    ClientRegistrationRepository *coil_clone() const override = 0;
    // Those to list on the login page.
    virtual std::vector<ClientRegistration> listed() const { return {}; }
};

} // namespace oauth2
} // namespace security

template <>
struct is_poly<security::oauth2::ClientRegistrationRepository> : std::true_type {};

namespace security {
namespace oauth2 {

template <class L>
class ClientRegistrationRepository_coil_fn final : public rt::LambdaBase<ClientRegistrationRepository> {
public:
    ClientRegistrationRepository_coil_fn(const char *owner, L f) : rt::LambdaBase<ClientRegistrationRepository>(owner), f_(std::move(f)) {}
    Nullable<ClientRegistration> findByRegistrationId(Nullable<String> id) override { return f_(std::move(id)); }
    ClientRegistrationRepository_coil_fn *coil_clone() const override { return new ClientRegistrationRepository_coil_fn(*this); }

private:
    L f_;
};
template <class L>
ClientRegistrationRepository_coil_fn<L> ClientRegistrationRepository_coil_lambda(const char *owner, L f) {
    return ClientRegistrationRepository_coil_fn<L>(owner, std::move(f));
}

class InMemoryClientRegistrationRepository
    : public security::detail::LibObject<ClientRegistrationRepository, InMemoryClientRegistrationRepository> {
public:
    static constexpr const char *coil_name = "coil.security.oauth2.InMemoryClientRegistrationRepository";
    InMemoryClientRegistrationRepository() = default;
    explicit InMemoryClientRegistrationRepository(const Nullable<util::List<ClientRegistration>> &all) {
        for (const auto &r : rt::need(all, "registrations cannot be empty").coil_items()) {
            const ClientRegistration &c = rt::need(r, "registrations cannot contain null");
            for (const auto &k : all_) {
                if (k.data().id == c.data().id) throw Panic("IllegalStateException: Duplicate key " + c.data().id);
            }
            all_.push_back(c);
        }
        if (all_.empty()) throw security::detail::invalid("registrations cannot be empty");
    }
    Nullable<ClientRegistration> findByRegistrationId(Nullable<String> id) override {
        for (const auto &r : all_) {
            if (!id.is_null() && r.data().id == id.unchecked()) return r;
        }
        return null;
    }
    std::vector<ClientRegistration> listed() const override { return all_; }

private:
    std::vector<ClientRegistration> all_;
};

// ---- Users ----------------------------------------------------------------------------

class OAuth2User : public virtual Principal {
public:
    OAuth2User *coil_clone() const override = 0;
    virtual Nullable<Claims> getAttributes() = 0;
    virtual Nullable<Authorities> getAuthorities() = 0;
    Nullable<Any> getAttribute(const Nullable<String> &name) {
        Nullable<Claims> c = getAttributes();
        const Nullable<Any> *v = c.is_null() ? nullptr : jwt::detail::find(c.unchecked(), rt::need(name, "name is null").c_str());
        return v ? *v : Nullable<Any>();
    }
};

class OidcUser : public virtual OAuth2User {
public:
    OidcUser *coil_clone() const override = 0;
    virtual Nullable<jwt::Jwt> getIdToken() = 0;
    Nullable<Claims> getClaims() { return getAttributes(); }
    Nullable<String> getSubject() { return claim("sub"); }
    Nullable<String> getEmail() { return claim("email"); }
    Nullable<String> getFullName() { return claim("name"); }
    Nullable<String> getPreferredUsername() { return claim("preferred_username"); }
    Nullable<String> getPicture() { return claim("picture"); }

private:
    Nullable<String> claim(const char *name) {
        Nullable<Claims> c = getAttributes();
        return c.is_null() ? Nullable<String>() : jwt::detail::as_string(c.unchecked(), name);
    }
};

} // namespace oauth2
} // namespace security

template <>
struct is_poly<security::oauth2::OAuth2User> : std::true_type {};
template <>
struct is_poly<security::oauth2::OidcUser> : std::true_type {};

namespace security {
namespace oauth2 {

namespace detail {
template <class Iface, class Self>
class UserOf : public security::detail::LibObject<Iface, Self> {
public:
    UserOf() = default;
    UserOf(const Nullable<Authorities> &authorities, Claims attributes, const String &name_attribute)
        : authorities_(security::detail::names(security::detail::items(authorities))), attributes_(std::move(attributes)) {
        const Nullable<Any> *v = jwt::detail::find(attributes_, name_attribute.c_str());
        if (!v || v->is_null()) throw security::detail::invalid("Missing attribute '" + name_attribute + "' in attributes");
        name_ = rt::str(*v);
    }
    Nullable<String> getName() override { return name_; }
    Nullable<Claims> getAttributes() override { return attributes_; }
    Nullable<Authorities> getAuthorities() override { return security::detail::authorities(authorities_); }
    String coil_str() override {
        return "Name: [" + name_ + "], Granted Authorities: [" + security::detail::list_text(authorities_) +
               "], User Attributes: [" + attributes_.coil_str() + "]";
    }
    Nullable<String> toString() { return coil_str(); }

private:
    std::vector<String> authorities_;
    Claims attributes_;
    String name_;
};
} // namespace detail

class DefaultOAuth2User : public detail::UserOf<OAuth2User, DefaultOAuth2User> {
public:
    static constexpr const char *coil_name = "coil.security.oauth2.DefaultOAuth2User";
    DefaultOAuth2User() = default;
    DefaultOAuth2User(const Nullable<Authorities> &authorities, const Nullable<Claims> &attributes, const Nullable<String> &name)
        : UserOf(authorities, rt::need(attributes, "attributes cannot be empty"), rt::need(name, "nameAttributeKey cannot be empty")) {}
};

class DefaultOidcUser : public detail::UserOf<OidcUser, DefaultOidcUser> {
public:
    static constexpr const char *coil_name = "coil.security.oauth2.DefaultOidcUser";
    DefaultOidcUser() = default;
    DefaultOidcUser(const Nullable<Authorities> &authorities, const Nullable<jwt::Jwt> &token)
        : DefaultOidcUser(authorities, token, Claims(), "sub") {}
    DefaultOidcUser(const Nullable<Authorities> &authorities, const Nullable<jwt::Jwt> &token, const Claims &info, const String &name)
        : UserOf(authorities, merged(rt::need(token, "idToken cannot be null").claims(), info), name), token_(token.unchecked()) {}
    Nullable<jwt::Jwt> getIdToken() override { return token_; }

private:
    static Claims merged(Claims c, const Claims &info) {
        for (const auto &e : info.coil_entries()) c.put(e.coil_key(), e.coil_value());
        return c;
    }
    jwt::Jwt token_;
};

class OAuth2AccessToken : public Object {
public:
    static constexpr const char *coil_qualified = "coil.security.oauth2.OAuth2AccessToken";
    OAuth2AccessToken() = default;
    OAuth2AccessToken(String value, std::vector<String> scopes, Nullable<util::Instant> until)
        : value_(std::move(value)), scopes_(std::move(scopes)), until_(until) {}
    Nullable<String> getTokenValue() const { return value_; }
    Nullable<util::Instant> getExpiresAt() const { return until_; }
    Nullable<util::Set<String>> getScopes() const {
        util::Set<String> s;
        for (const String &x : scopes_) s.add(x);
        return s;
    }
    const std::vector<String> &scopes() const { return scopes_; }
    String coil_str() const { return "OAuth2AccessToken[PROTECTED]"; }
    bool coil_eq(const OAuth2AccessToken &o) const { return value_ == o.value_; }
    Int coil_hash() const { return rt::jhash(value_); }
    COIL_JWT_VALUE(OAuth2AccessToken)

private:
    String value_;
    std::vector<String> scopes_;
    Nullable<util::Instant> until_;
};

#define COIL_USER_REQUEST                                                                       \
    Nullable<ClientRegistration> getClientRegistration() const { return registration_; }        \
    Nullable<OAuth2AccessToken> getAccessToken() const { return token_; }
class OAuth2UserRequest : public Object {
public:
    static constexpr const char *coil_qualified = "coil.security.oauth2.OAuth2UserRequest";
    OAuth2UserRequest() = default;
    OAuth2UserRequest(ClientRegistration r, OAuth2AccessToken t) : registration_(std::move(r)), token_(std::move(t)) {}
    COIL_USER_REQUEST
    COIL_JWT_IDENTITY(OAuth2UserRequest, "OAuth2UserRequest")

private:
    ClientRegistration registration_;
    OAuth2AccessToken token_;
};
class OidcUserRequest : public Object {
public:
    static constexpr const char *coil_qualified = "coil.security.oauth2.OidcUserRequest";
    OidcUserRequest() = default;
    OidcUserRequest(ClientRegistration r, OAuth2AccessToken t, jwt::Jwt id)
        : registration_(std::move(r)), token_(std::move(t)), id_token_(std::move(id)) {}
    COIL_USER_REQUEST
    Nullable<jwt::Jwt> getIdToken() const { return id_token_; }
    COIL_JWT_IDENTITY(OidcUserRequest, "OidcUserRequest")

private:
    ClientRegistration registration_;
    OAuth2AccessToken token_;
    jwt::Jwt id_token_;
};
#undef COIL_USER_REQUEST

template <class R, class U>
class OAuth2UserService : public virtual Poly {
public:
    virtual Nullable<U> loadUser(Nullable<R> request) = 0;
    OAuth2UserService *coil_clone() const override = 0;
};

} // namespace oauth2
} // namespace security

template <class R, class U>
struct is_poly<security::oauth2::OAuth2UserService<R, U>> : std::true_type {};

namespace security {
namespace oauth2 {

template <class R, class U, class L>
class OAuth2UserService_coil_fn final : public rt::LambdaBase<OAuth2UserService<R, U>> {
public:
    OAuth2UserService_coil_fn(const char *owner, L f) : rt::LambdaBase<OAuth2UserService<R, U>>(owner), f_(std::move(f)) {}
    Nullable<U> loadUser(Nullable<R> r) override { return f_(std::move(r)); }
    OAuth2UserService_coil_fn *coil_clone() const override { return new OAuth2UserService_coil_fn(*this); }

private:
    L f_;
};
template <class R, class U, class L>
OAuth2UserService_coil_fn<R, U, L> OAuth2UserService_coil_lambda(const char *owner, L f) {
    return OAuth2UserService_coil_fn<R, U, L>(owner, std::move(f));
}

namespace detail {
inline Claims user_info(const Registration &r, const OAuth2AccessToken &t) {
    try {
        net::HttpReply got = net::http("GET", r.user_info_uri, {{"Accept", "application/json"},
                                                               {"User-Agent", "coil"}, // GitHub insists on one
                                                               {"Authorization", "Bearer " + rt::str(t.getTokenValue())}});
        if (got.status != 200) throw net::IoError("status " + std::to_string(got.status));
        return jwt::detail::claims_of(jwt::detail::parse_json(got.body, "The answer"));
    } catch (const std::exception &e) {
        throw error("invalid_user_info_response",
                    String("An error occurred while attempting to retrieve the UserInfo Resource: ") + e.what());
    }
}
inline Nullable<Authorities> authorities(const char *first, const OAuth2AccessToken &t) {
    std::vector<String> names{first};
    for (const String &s : t.scopes()) names.push_back("SCOPE_" + s);
    return security::detail::authorities(names);
}
} // namespace detail

// The user as the provider's user info endpoint describes them.
class DefaultOAuth2UserService
    : public security::detail::LibObject<OAuth2UserService<OAuth2UserRequest, OAuth2User>, DefaultOAuth2UserService> {
public:
    static constexpr const char *coil_name = "coil.security.oauth2.DefaultOAuth2UserService";
    Nullable<OAuth2User> loadUser(Nullable<OAuth2UserRequest> request) override {
        const OAuth2UserRequest &q = rt::need(request, "userRequest cannot be null");
        const detail::Registration r = q.getClientRegistration().unchecked().data();
        if (r.user_info_uri.empty()) throw detail::error("missing_user_info_uri", "Missing required UserInfo Uri in UserInfoEndpoint for Client Registration: " + r.id);
        if (r.user_name_attribute.empty()) throw detail::error("missing_user_name_attribute", "Missing required \"user name\" attribute name in UserInfoEndpoint for Client Registration: " + r.id);
        const OAuth2AccessToken t = q.getAccessToken().unchecked();
        return DefaultOAuth2User(detail::authorities("OAUTH2_USER", t), detail::user_info(r, t), r.user_name_attribute);
    }
};

// The user of an ID token, with what the user info endpoint adds.
class OidcUserService : public security::detail::LibObject<OAuth2UserService<OidcUserRequest, OidcUser>, OidcUserService> {
public:
    static constexpr const char *coil_name = "coil.security.oauth2.OidcUserService";
    Nullable<OidcUser> loadUser(Nullable<OidcUserRequest> request) override {
        const OidcUserRequest &q = rt::need(request, "userRequest cannot be null");
        const detail::Registration r = q.getClientRegistration().unchecked().data();
        const OAuth2AccessToken t = q.getAccessToken().unchecked();
        const jwt::Jwt id = q.getIdToken().unchecked();
        Claims info;
        if (!r.user_info_uri.empty()) {
            info = detail::user_info(r, t);
            if (detail::text_of(info, "sub") != detail::text_of(id.claims(), "sub")) {
                throw detail::error("invalid_user_info_response", "the user info is not about the ID token's subject");
            }
        }
        return DefaultOidcUser(detail::authorities("OIDC_USER", t), id, info,
                               r.user_name_attribute.empty() ? String("sub") : r.user_name_attribute);
    }
};

class OAuth2AuthenticationToken : public security::detail::AuthToken<OAuth2AuthenticationToken> {
public:
    static constexpr const char *coil_name = "coil.security.oauth2.OAuth2AuthenticationToken";
    static constexpr const char *coil_simple = "OAuth2AuthenticationToken";
    OAuth2AuthenticationToken() = default;
    OAuth2AuthenticationToken(const Nullable<Any> &principal, const Nullable<Authorities> &authorities, const Nullable<String> &registration)
        : AuthToken(authorities), principal_(principal),
          registration_(rt::need(registration, "authorizedClientRegistrationId cannot be empty")) {
        if (principal.is_null()) throw security::detail::invalid("principal cannot be null");
        authenticated_ = true;
    }
    Nullable<Any> getPrincipal() override { return principal_; }
    Nullable<Any> getCredentials() override { return String(""); }
    Nullable<String> getAuthorizedClientRegistrationId() const { return registration_; }

private:
    Nullable<Any> principal_;
    String registration_;
};

// ---- The login itself --------------------------------------------------------------------

namespace detail {

using PlainUsers = OAuth2UserService<OAuth2UserRequest, OAuth2User>;
using OidcUsers = OAuth2UserService<OidcUserRequest, OidcUser>;

// A login that the user is away at the provider for.
struct Pending {
    String state, registration, nonce, verifier, redirect;
};

inline String random_token() { return crypto::base64url(crypto::random_bytes(32)); }

// Where to send the user, and what to remember.
inline String authorization_url(const Registration &given, const String &base_url, Pending &p) {
    Registration r = given.complete();
    p = {random_token(), r.id, r.openid() ? random_token() : String(), random_token(), r.redirect};
    auto fill = [&p](const char *name, const String &value) {
        for (std::size_t at; (at = p.redirect.find(name)) != String::npos;) p.redirect.replace(at, std::strlen(name), value);
    };
    std::size_t sep = base_url.find("://");
    fill("{baseUrl}", base_url);
    fill("{baseScheme}", base_url.substr(0, sep));
    fill("{baseHost}", net::Url::parse(base_url).host);
    fill("{action}", "login");
    fill("{registrationId}", r.id);
    std::vector<std::pair<String, String>> q{{"response_type", "code"}, {"client_id", r.client_id}};
    String scope;
    for (const String &s : r.scopes) scope += (scope.empty() ? "" : " ") + s;
    if (!scope.empty()) q.emplace_back("scope", scope);
    q.emplace_back("state", p.state);
    q.emplace_back("redirect_uri", p.redirect);
    if (!p.nonce.empty()) q.emplace_back("nonce", p.nonce);
    q.emplace_back("code_challenge", crypto::base64url(crypto::sha256(p.verifier)));
    q.emplace_back("code_challenge_method", "S256");
    return r.authorization_uri + (r.authorization_uri.find('?') == String::npos ? "?" : "&") + form(q);
}

inline Claims fetch_tokens(const Registration &r, const Pending &p, const String &code) {
    std::vector<std::pair<String, String>> f{{"grant_type", "authorization_code"}, {"code", code}, {"redirect_uri", p.redirect}};
    std::vector<std::pair<String, String>> headers{{"Accept", "application/json"},
                                                   {"Content-Type", "application/x-www-form-urlencoded;charset=UTF-8"}};
    if (r.method == "client_secret_basic") {
        headers.emplace_back("Authorization", "Basic " + crypto::base64(encode(r.client_id) + ":" + encode(r.client_secret)));
    } else {
        f.emplace_back("client_id", r.client_id);
        if (r.method == "client_secret_post") f.emplace_back("client_secret", r.client_secret);
    }
    f.emplace_back("code_verifier", p.verifier);
    Claims c;
    try {
        net::HttpReply got = net::http("POST", r.token_uri, headers, form(f));
        try {
            c = jwt::detail::claims_of(jwt::detail::parse_json(got.body, "The answer"));
        } catch (const std::exception &) {
            if (got.status == 200) throw;
            throw net::IoError("status " + std::to_string(got.status));
        }
    } catch (const std::exception &e) {
        throw error("invalid_token_response",
                    String("An error occurred while attempting to retrieve the OAuth 2.0 Access Token Response: ") + e.what());
    }
    String failed = text_of(c, "error");
    if (!failed.empty()) throw error(failed, text_of(c, "error_description")); // GitHub sends these with 200
    if (text_of(c, "access_token").empty() || net::x509::lower(text_of(c, "token_type")) != "bearer") {
        throw error("invalid_token_response", "the provider sent no bearer token");
    }
    return c;
}

inline jwt::Jwt check_id_token(const Registration &r, const Pending &p, const String &token) {
    if (token.empty()) throw error("invalid_id_token", "Missing (required) ID Token in Token Response for Client Registration: " + r.id);
    if (r.jwk_set_uri.empty()) {
        throw error("missing_signature_verifier", "Failed to find a Signature Verifier for Client Registration: '" + r.id +
                                                     "'. Check to ensure you have configured the JwkSet URI.");
    }
    static std::mutex m;
    static std::map<String, Nullable<jwt::NimbusJwtDecoder>> decoders;
    Nullable<jwt::NimbusJwtDecoder> decoder;
    {
        std::lock_guard<std::mutex> lk(m);
        auto &d = decoders[r.jwk_set_uri];
        if (d.is_null()) d = jwt::NimbusJwtDecoder::withJwkSetUri(r.jwk_set_uri).get("builder").build();
        decoder = d;
    }
    jwt::Jwt id;
    try {
        id = decoder.get("jwtDecoder").decode(token).unchecked();
    } catch (const std::exception &e) {
        throw error("invalid_id_token", security::detail::message_of(e));
    }
    const Claims &c = id.claims();
    String wrong;
    Nullable<util::List<String>> aud = id.getAudience();
    std::size_t audiences = aud.is_null() ? 0 : aud.unchecked().coil_items().size();
    bool ours = false;
    if (!aud.is_null()) {
        for (const auto &a : aud.unchecked().coil_items()) ours = ours || (!a.is_null() && a.unchecked() == r.client_id);
    }
    String azp = text_of(c, "azp");
    if (!r.issuer.empty() && text_of(c, "iss") != r.issuer) wrong = "iss";
    else if (text_of(c, "sub").empty()) wrong = "sub";
    else if (!ours) wrong = "aud";
    else if ((audiences > 1 && azp.empty()) || (!azp.empty() && azp != r.client_id)) wrong = "azp";
    else if (id.getExpiresAt().is_null()) wrong = "exp";
    else if (id.getIssuedAt().is_null()) wrong = "iat";
    else if (text_of(c, "nonce") != p.nonce) wrong = "nonce";
    if (!wrong.empty()) throw error("invalid_id_token", "The ID Token contains invalid claims: " + wrong);
    return id;
}

// The user who has come back from the provider with a code.
inline OAuth2AuthenticationToken log_in(const ClientRegistration &registration, const Pending &p, const String &code,
                                        const Nullable<PlainUsers> &plain, const Nullable<OidcUsers> &oidc) {
    Registration r = registration.data().complete();
    Claims tokens = fetch_tokens(r, p, code);
    std::vector<String> scopes = r.scopes;
    String granted = text_of(tokens, "scope");
    if (!granted.empty()) {
        scopes.clear();
        String one;
        for (char ch : granted + " ") {
            if (ch != ' ' && ch != ',') one += ch; // GitHub's are separated by commas
            else if (!one.empty()) scopes.push_back(std::move(one)), one.clear();
        }
    }
    Nullable<util::Instant> until;
    const Nullable<Any> *lasts = jwt::detail::find(tokens, "expires_in");
    if (lasts && !lasts->is_null()) {
        until = util::Instant::now().get("now").plusSeconds(static_cast<Int>(std::strtoll(rt::str(*lasts).c_str(), nullptr, 10)));
    }
    OAuth2AccessToken access(text_of(tokens, "access_token"), scopes, until);
    ClientRegistration complete(r);
    if (r.openid()) {
        jwt::Jwt id = check_id_token(r, p, text_of(tokens, "id_token"));
        Nullable<OidcUser> u = const_cast<OidcUsers &>(oidc.unchecked()).loadUser(OidcUserRequest(complete, access, id));
        return OAuth2AuthenticationToken(security::detail::any(u.get("user")), u.get("user").getAuthorities(), r.id);
    }
    Nullable<OAuth2User> u = const_cast<PlainUsers &>(plain.unchecked()).loadUser(OAuth2UserRequest(complete, access));
    return OAuth2AuthenticationToken(security::detail::any(u.get("user")), u.get("user").getAuthorities(), r.id);
}

// The registrations of application.toml, as Spring Boot reads them:
// coil.security.oauth2.client.registration.<id>.client-id, ...
inline Nullable<ClientRegistrationRepository> from_properties(boot::detail::State &s) {
    const String root = "coil.security.oauth2.client.", prefix = root + "registration.";
    std::vector<String> ids;
    auto note = [&](const String &key) {
        if (key.compare(0, prefix.size(), prefix) != 0) return;
        String id = key.substr(prefix.size(), key.find('.', prefix.size()) - prefix.size());
        if (std::find(ids.begin(), ids.end(), id) == ids.end()) ids.push_back(id);
    };
    for (const auto &p : s.info->props) note(p.key);
    for (const auto &a : s.args) note(a.first);
    if (ids.empty()) return null;
    util::List<ClientRegistration> all;
    for (const String &id : ids) {
        Registration d;
        d.id = id;
        const String at = prefix + id + ".", provider = s.property_or(at + "provider", id), from = root + "provider." + provider + ".";
        bool known = CommonOAuth2Provider::fill(provider, d);
        auto take = [&s](String &to, const String &key) { to = s.property_or(key, to); };
        take(d.client_id, at + "client-id");
        take(d.client_secret, at + "client-secret");
        take(d.name, at + "client-name");
        take(d.method, at + "client-authentication-method");
        take(d.redirect, at + "redirect-uri");
        take(d.issuer, from + "issuer-uri");
        take(d.authorization_uri, from + "authorization-uri");
        take(d.token_uri, from + "token-uri");
        take(d.user_info_uri, from + "user-info-uri");
        take(d.user_name_attribute, from + "user-name-attribute");
        take(d.jwk_set_uri, from + "jwk-set-uri");
        String scopes = s.property_or(at + "scope", "");
        if (!scopes.empty()) {
            d.scopes.clear();
            String one;
            for (char ch : scopes + ",") {
                if (ch != ',') one += ch;
                else d.scopes.push_back(boot::detail::trim(one)), one.clear();
            }
        }
        if (!known && d.issuer.empty() && d.authorization_uri.empty()) {
            throw Panic("IllegalStateException: Provider ID must be specified for client registration '" + id + "'");
        }
        all.add(ClientRegistrationBuilder(d).build());
    }
    return InMemoryClientRegistrationRepository(all);
}

} // namespace detail

} // namespace oauth2
} // namespace security
} // namespace coil
