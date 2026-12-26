// What a JwtDecoder checks after the signature (Spring's JwtValidators), and
// sets of keys (Nimbus's JWKSet) for JwtEncoder and JwtDecoder. Part of
// <coil/security/jwt.hpp>, which includes it between the Jwt class and the
// encoder and decoder.
#pragma once

#include <coil/security/jwt.hpp>

#include <functional>

// toString(), hashCode() and equals() for a class with coil_str(), coil_eq()
// and coil_hash(), and for one whose objects are equal only to themselves.
#define COIL_JWT_VALUE(Self)                                                                    \
    Nullable<String> toString() { return coil_str(); }                                          \
    Nullable<Int> hashCode() { return coil_hash(); }                                            \
    Nullable<Boolean> equals(const Nullable<Self> &o) { return !o.is_null() && coil_eq(o.unchecked()); }
#define COIL_JWT_IDENTITY(Self, text)                                                           \
    String coil_str() const { return text; }                                                    \
    bool coil_eq(const Self &o) const { return identity() == o.identity(); }                    \
    Int coil_hash() const { return static_cast<Int>(identity()); }                              \
    Nullable<String> toString() { return coil_str(); }                                          \
    Nullable<Int> hashCode() { return coil_hash(); }                                            \
    Nullable<Boolean> equals(const Nullable<Self> &o) { return rt::same(*this, o); }

namespace coil {
namespace security {
namespace oauth2 {

class OAuth2Error : public Object {
public:
    static constexpr const char *coil_qualified = "coil.security.oauth2.OAuth2Error";
    OAuth2Error() = default;
    explicit OAuth2Error(const Nullable<String> &code) : OAuth2Error(code, null, null) {}
    OAuth2Error(const Nullable<String> &code, const Nullable<String> &description, const Nullable<String> &uri)
        : code_(rt::need(code, "errorCode cannot be empty")), description_(description), uri_(uri) {
        if (code_.empty()) throw security::detail::invalid("errorCode cannot be empty");
    }
    Nullable<String> getErrorCode() const { return code_; }
    Nullable<String> getDescription() const { return description_; }
    Nullable<String> getUri() const { return uri_; }

    String coil_str() const { return "[" + code_ + "] " + (description_.is_null() ? String() : description_.unchecked()); }
    bool coil_eq(const OAuth2Error &o) const { return coil_str() == o.coil_str() && rt::str(uri_) == rt::str(o.uri_); }
    Int coil_hash() const { return rt::jhash(coil_str()); }
    COIL_JWT_VALUE(OAuth2Error)

private:
    String code_ = "invalid_request";
    Nullable<String> description_, uri_;
};

class OAuth2TokenValidatorResult : public Object {
public:
    static constexpr const char *coil_qualified = "coil.security.oauth2.OAuth2TokenValidatorResult";
    OAuth2TokenValidatorResult() = default;
    static Nullable<OAuth2TokenValidatorResult> success() { return OAuth2TokenValidatorResult(); }
    static Nullable<OAuth2TokenValidatorResult> failure(const Nullable<util::List<OAuth2Error>> &errors) {
        OAuth2TokenValidatorResult r;
        for (const auto &e : rt::need(errors, "errors cannot be null").coil_items()) {
            r.errors_.push_back(rt::need(e, "errors cannot contain null"));
        }
        return r;
    }
    Nullable<Boolean> hasErrors() const { return !errors_.empty(); }
    Nullable<util::List<OAuth2Error>> getErrors() const {
        util::List<OAuth2Error> l;
        for (const auto &e : errors_) l.add(e);
        return l;
    }

    std::vector<OAuth2Error> errors_;
    String coil_str() const {
        String s = "OAuth2TokenValidatorResult[";
        for (std::size_t i = 0; i < errors_.size(); i++) s += (i ? ", " : "") + errors_[i].coil_str();
        return s + "]";
    }
    bool coil_eq(const OAuth2TokenValidatorResult &o) const { return coil_str() == o.coil_str(); }
    Int coil_hash() const { return rt::jhash(coil_str()); }
    COIL_JWT_VALUE(OAuth2TokenValidatorResult)
};

template <class T>
class OAuth2TokenValidator : public virtual Poly {
public:
    virtual Nullable<OAuth2TokenValidatorResult> validate(Nullable<T> token) = 0;
    OAuth2TokenValidator *coil_clone() const override = 0;
};

} // namespace oauth2
} // namespace security

template <class T>
struct is_poly<security::oauth2::OAuth2TokenValidator<T>> : std::true_type {};

namespace security {
namespace oauth2 {

template <class T, class L>
class OAuth2TokenValidator_coil_fn final : public rt::LambdaBase<OAuth2TokenValidator<T>> {
public:
    OAuth2TokenValidator_coil_fn(const char *owner, L f) : rt::LambdaBase<OAuth2TokenValidator<T>>(owner), f_(std::move(f)) {}
    Nullable<OAuth2TokenValidatorResult> validate(Nullable<T> t) override { return f_(std::move(t)); }
    OAuth2TokenValidator_coil_fn *coil_clone() const override { return new OAuth2TokenValidator_coil_fn(*this); }

private:
    L f_;
};
template <class T, class L>
OAuth2TokenValidator_coil_fn<T, L> OAuth2TokenValidator_coil_lambda(const char *owner, L f) {
    return OAuth2TokenValidator_coil_fn<T, L>(owner, std::move(f));
}

// Asks all of them, and collects the errors.
template <class T>
class DelegatingOAuth2TokenValidator
    : public security::detail::LibObject<OAuth2TokenValidator<T>, DelegatingOAuth2TokenValidator<T>> {
public:
    static constexpr const char *coil_name = "coil.security.oauth2.DelegatingOAuth2TokenValidator";
    DelegatingOAuth2TokenValidator() = default;
    explicit DelegatingOAuth2TokenValidator(const Nullable<util::List<OAuth2TokenValidator<T>>> &all)
        : all_(rt::need(all, "tokenValidators cannot be null").coil_items()) {}
    Nullable<OAuth2TokenValidatorResult> validate(Nullable<T> token) override {
        OAuth2TokenValidatorResult r;
        for (auto &v : all_) {
            Nullable<OAuth2TokenValidatorResult> one = v.get("tokenValidator").validate(token);
            for (const auto &e : one.get("result").errors_) r.errors_.push_back(e);
        }
        return r;
    }

private:
    std::vector<Nullable<OAuth2TokenValidator<T>>> all_;
};

} // namespace oauth2

namespace jwt {

namespace detail {
inline oauth2::OAuth2TokenValidatorResult invalid_token(const String &why) {
    oauth2::OAuth2TokenValidatorResult r;
    r.errors_.emplace_back(String("invalid_token"), why, String("https://tools.ietf.org/html/rfc6750#section-3.1"));
    return r;
}
template <class Self>
using Validator = security::detail::LibObject<oauth2::OAuth2TokenValidator<Jwt>, Self>;
using Result = Nullable<oauth2::OAuth2TokenValidatorResult>;
} // namespace detail

// exp and nbf, with 60 seconds of clock skew unless told otherwise.
class JwtTimestampValidator : public detail::Validator<JwtTimestampValidator> {
public:
    static constexpr const char *coil_name = "coil.security.jwt.JwtTimestampValidator";
    JwtTimestampValidator() = default;
    explicit JwtTimestampValidator(const Nullable<util::Duration> &skew)
        : skew_(util::Duration(rt::need(skew, "clockSkew cannot be null")).getSeconds().unchecked()) {}
    detail::Result validate(Nullable<Jwt> jwt) override {
        const Jwt &j = rt::need(jwt, "jwt cannot be null");
        Int now = util::Instant::now().unchecked().secs();
        Nullable<util::Instant> exp = j.getExpiresAt(), nbf = j.getNotBefore();
        if (!exp.is_null() && now - skew_ > exp.unchecked().secs()) {
            return detail::invalid_token("Jwt expired at " + exp.unchecked().coil_str());
        }
        if (!nbf.is_null() && now + skew_ < nbf.unchecked().secs()) {
            return detail::invalid_token("Jwt used before " + nbf.unchecked().coil_str());
        }
        return oauth2::OAuth2TokenValidatorResult();
    }

private:
    Int skew_ = 60;
};

class JwtIssuerValidator : public detail::Validator<JwtIssuerValidator> {
public:
    static constexpr const char *coil_name = "coil.security.jwt.JwtIssuerValidator";
    JwtIssuerValidator() = default;
    explicit JwtIssuerValidator(const Nullable<String> &issuer) : issuer_(rt::need(issuer, "issuer cannot be null")) {}
    detail::Result validate(Nullable<Jwt> jwt) override {
        Nullable<String> iss = rt::need(jwt, "token cannot be null").getIssuer();
        if (iss.is_null() || iss.unchecked() != issuer_) return detail::invalid_token("The iss claim is not valid");
        return oauth2::OAuth2TokenValidatorResult();
    }

private:
    String issuer_;
};

class JwtAudienceValidator : public detail::Validator<JwtAudienceValidator> {
public:
    static constexpr const char *coil_name = "coil.security.jwt.JwtAudienceValidator";
    JwtAudienceValidator() = default;
    explicit JwtAudienceValidator(const Nullable<String> &audience)
        : audience_(rt::need(audience, "audience cannot be null")) {}
    detail::Result validate(Nullable<Jwt> jwt) override {
        Nullable<util::List<String>> aud = rt::need(jwt, "token cannot be null").getAudience();
        if (!aud.is_null()) {
            for (const auto &a : aud.unchecked().coil_items()) {
                if (!a.is_null() && a.unchecked() == audience_) return oauth2::OAuth2TokenValidatorResult();
            }
        }
        return detail::invalid_token("The aud claim is not valid");
    }

private:
    String audience_;
};

// A claim, as a T, against a condition of the program's. A claim that is
// missing is null; one of another type is not valid.
template <class T>
class JwtClaimValidator : public detail::Validator<JwtClaimValidator<T>> {
public:
    static constexpr const char *coil_name = "coil.security.jwt.JwtClaimValidator";
    JwtClaimValidator() = default;
    JwtClaimValidator(const Nullable<String> &claim, const Nullable<util::function::Predicate<T>> &test)
        : claim_(rt::need(claim, "claim can not be null")), test_(rt::need(test, "test can not be null")) {}
    detail::Result validate(Nullable<Jwt> jwt) override {
        const Nullable<Any> *held = detail::find(rt::need(jwt, "token cannot be null").claims(), claim_.c_str());
        Nullable<T> value;
        bool fits = true;
        if (held && !held->is_null()) {
            if constexpr (std::is_same_v<T, Any>) {
                value = *held;
            } else {
                const T *t = held->unchecked().view().template as<T>();
                fits = t != nullptr;
                if (t) value = *t;
            }
        }
        Nullable<Boolean> ok = fits ? test_.get("test").test(value) : Nullable<Boolean>(false);
        if (ok.is_null() || !ok.unchecked()) return detail::invalid_token("The " + claim_ + " claim is not valid");
        return oauth2::OAuth2TokenValidatorResult();
    }

private:
    String claim_;
    Nullable<util::function::Predicate<T>> test_;
};

class JwtValidators {
public:
    using V = oauth2::OAuth2TokenValidator<Jwt>;
    static Nullable<V> createDefault() { return all({JwtTimestampValidator()}); }
    static Nullable<V> createDefaultWithIssuer(const Nullable<String> &issuer) {
        return all({JwtTimestampValidator(), JwtIssuerValidator(issuer)});
    }
    static Nullable<V> createDefaultWithValidators(const Nullable<util::List<V>> &more) {
        std::vector<Nullable<V>> v{JwtTimestampValidator()};
        for (const auto &m : rt::need(more, "validators cannot be null").coil_items()) {
            if (!m.is_null() && dynamic_cast<const JwtTimestampValidator *>(&m.unchecked())) v[0] = m;
            else v.push_back(m);
        }
        return all(std::move(v));
    }

private:
    static Nullable<V> all(std::vector<Nullable<V>> v) {
        util::List<V> l;
        for (auto &x : v) l.add(x);
        return oauth2::DelegatingOAuth2TokenValidator<Jwt>(l);
    }
};

namespace detail {

// JSON for a header or the claims: Instants as seconds since 1970.
inline String json(const Claims &c) {
    web::JsonWriter w;
    w.begin_object();
    for (const auto &e : c.coil_entries()) {
        w.key(e.coil_key().unchecked());
        if (!e.coil_value().is_null()) {
            if (const util::Instant *i = e.coil_value().unchecked().view().as<util::Instant>()) {
                w.raw(rt::str(i->secs()));
                continue;
            }
        }
        web::write(w, e.coil_value());
    }
    w.end_object();
    return w.out;
}

inline bool unbase64url(const String &s, crypto::Bytes &out) {
    String t = s;
    for (char &c : t) {
        bool digit = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
        if (c == '-') c = '+';
        else if (c == '_') c = '/';
        else if (!digit) return false;
    }
    if (t.size() % 4 == 1) return false;
    out = crypto::unbase64(t);
    return true;
}

inline Claims claims_of(const web::JsonValue &v) {
    Claims c;
    for (const auto &m : v.members) {
        Nullable<Any> value;
        web::read_any(m.second, value);
        c.put(m.first, value);
    }
    return c;
}

// The algorithm to use with a key: `alg`, or RS256 for RSA. Other keys have
// just one.
inline SignatureAlgorithm algorithm_for(const security::detail::KeyAlgorithm &key, const Nullable<SignatureAlgorithm> &alg) {
    if (key.kind == KeyKind::MlKem) throw invalid(String(key.name) + " keys cannot sign");
    if (!alg.is_null()) {
        if (fits(alg.unchecked().scheme(), key)) return alg.unchecked();
        throw invalid(String("A key for ") + key.name + " cannot be used with " + alg.unchecked().name());
    }
    const JwsScheme *found = jws_schemes;
    while (!fits(*found, key)) ++found;
    return SignatureAlgorithm(*found);
}

// ---- JSON Web Keys (RFC 7517, 7518; ML-DSA as kty AKP) -----------------------

struct JwkData {
    PublicKey pub;
    Nullable<PrivateKey> priv;
    String kid, alg, use; // "" if it has none

    // Its own alg, or the usual one for its kind.
    String algorithm() const {
        return alg.empty() ? String(algorithm_for(*pub.data().algorithm, null).name()) : alg;
    }
};

inline const char *key_type(const JwkData &k) {
    KeyKind kind = k.pub.data().algorithm->kind;
    return kind == KeyKind::Rsa ? "RSA" : kind == KeyKind::Ec ? "EC" : "AKP";
}
inline const char *curve_name(int bits) { return bits == 256 ? "P-256" : bits == 384 ? "P-384" : "P-521"; }

inline Claims jwk_json(const JwkData &k, bool with_private) {
    Claims c;
    auto put = [&c](const char *name, const String &v) { c.put(String(name), Nullable<Any>(Any(v))); };
    auto number = [&put](const char *name, const crypto::Bytes &v) { put(name, crypto::base64url(v)); };
    const security::detail::PublicKeyData &pub = k.pub.data();
    const security::detail::PrivateKeyData *priv = with_private && !k.priv.is_null() ? &k.priv.unchecked().data() : nullptr;
    put("kty", key_type(k));
    if (!k.use.empty()) put("use", k.use);
    if (!k.kid.empty()) put("kid", k.kid);
    if (pub.algorithm->kind == KeyKind::MlDsa) put("alg", pub.algorithm->name);
    else if (!k.alg.empty()) put("alg", k.alg);
    if (pub.algorithm->kind == KeyKind::Rsa) {
        crypto::RsaKey rsa = priv ? security::detail::read_rsa_private(priv->key) : security::detail::read_rsa_public(pub.key);
        number("n", rsa.n);
        number("e", rsa.e);
        if (priv) {
            number("d", rsa.d);
            number("p", rsa.p);
            number("q", rsa.q);
            number("dp", rsa.dp);
            number("dq", rsa.dq);
            number("qi", rsa.qinv);
        }
    } else if (pub.algorithm->kind == KeyKind::Ec) {
        std::size_t n = (pub.key.size() - 1) / 2;
        put("crv", curve_name(pub.algorithm->set));
        number("x", pub.key.substr(1, n));
        number("y", pub.key.substr(1 + n));
        if (priv) number("d", priv->key);
    } else {
        number("pub", pub.key);
        if (priv && !priv->seed.empty()) number("priv", priv->seed);
    }
    return c;
}

// The key in a JSON object, checked as KeyFactory checks one. Throws
// std::runtime_error or InvalidKeySpecException.
inline JwkData read_jwk(const Claims &c) {
    auto text = [&c](const char *name) {
        const Nullable<Any> *v = find(c, name);
        const String *s = v && !v->is_null() ? v->unchecked().view().as<String>() : nullptr;
        return s ? *s : String();
    };
    auto number = [&text](const char *name) {
        crypto::Bytes b;
        String s = text(name);
        if (s.empty() || !unbase64url(s, b)) throw std::runtime_error(String("invalid or missing \"") + name + "\"");
        return b;
    };
    auto has = [&c](const char *name) { return find(c, name) != nullptr; };
    using namespace security::detail;
    const String kty = text("kty");
    PublicKeyData pub;
    PrivateKeyData priv;
    bool secret = false;
    const char *family = "";
    if (kty == "RSA") {
        family = "RSA";
        crypto::RsaKey k;
        k.n = crypto::big::trimmed(number("n"));
        k.e = crypto::big::trimmed(number("e"));
        pub.algorithm = priv.algorithm = &key_algorithms[6];
        pub.key = rsa_public(k);
        if (has("d") && has("p")) {
            secret = true;
            k.d = number("d"), k.p = number("p"), k.q = number("q");
            k.dp = number("dp"), k.dq = number("dq"), k.qinv = number("qi");
            crypto::Bytes all = crypto::Bytes("\x02\x01\x00", 3);
            for (const crypto::Bytes *part : {&k.n, &k.e, &k.d, &k.p, &k.q, &k.dp, &k.dq, &k.qinv}) {
                all += der_integer(crypto::big::trimmed(*part));
            }
            priv.key = der(0x30, all);
        }
    } else if (kty == "EC") {
        family = "EC";
        const String crv = text("crv");
        const KeyAlgorithm *found = nullptr;
        for (const KeyAlgorithm &a : key_algorithms) {
            if (a.kind == KeyKind::Ec && crv == curve_name(a.set)) found = &a;
        }
        if (!found) throw std::runtime_error("unsupported curve \"" + crv + "\"");
        pub.algorithm = priv.algorithm = found;
        pub.key = '\x04' + number("x") + number("y");
        if (has("d")) {
            secret = true;
            priv.key = number("d");
            if (!crypto::Curve::of(found->set).valid_scalar(priv.key)) throw std::runtime_error("invalid \"d\"");
        }
    } else if (kty == "AKP") {
        family = "ML-DSA";
        const KeyAlgorithm *found = nullptr;
        for (const KeyAlgorithm &a : key_algorithms) {
            if (a.kind == KeyKind::MlDsa && text("alg") == a.name) found = &a;
        }
        if (!found) throw std::runtime_error("unsupported algorithm \"" + text("alg") + "\"");
        pub.algorithm = priv.algorithm = found;
        pub.key = number("pub");
        if (has("priv")) {
            secret = true;
            priv.seed = number("priv");
            if (priv.seed.size() != seed_size(*found)) throw std::runtime_error("invalid \"priv\"");
            priv.key = expand(*found, priv.seed).private_key;
        }
    } else {
        throw std::runtime_error("unsupported key type \"" + kty + "\"");
    }
    AlgorithmName any;
    AlgorithmName::find(family, any);
    JwkData k;
    k.pub = PublicKey(read_public_key(pub.encoded(), any));
    if (secret) {
        k.priv = PrivateKey(read_private_key(priv.encoded(), any));
        if (!matches(k.pub.data(), k.priv.unchecked().data())) throw std::runtime_error("the two keys are not a pair");
    }
    k.kid = text("kid"), k.alg = text("alg"), k.use = text("use");
    return k;
}

inline Panic parse_error(const String &why) { return Panic("ParseException: " + why); }

inline web::JsonValue parse_json(const String &text, const char *what) {
    try {
        web::JsonValue v = web::JsonParser(text).parse();
        if (v.kind == web::JsonValue::OBJECT) return v;
    } catch (const Panic &) { // below
    }
    throw parse_error(String(what) + " is not a JSON object");
}

} // namespace detail

class JWK;

} // namespace jwt
} // namespace security

template <>
struct is_poly<security::jwt::JWK> : std::true_type {};

namespace security {
namespace jwt {

// A key in a JWKSet: an RSAKey, ECKey or AKPKey.
class JWK : public virtual Poly {
public:
    JWK *coil_clone() const override = 0;
    virtual const detail::JwkData &data() const = 0;
    virtual Nullable<JWK> public_only() const = 0;

    static Nullable<JWK> make(detail::JwkData d);
    static Nullable<JWK> parse(const Nullable<String> &json) {
        web::JsonValue v = detail::parse_json(rt::need(json, "json is null"), "The JWK");
        try {
            return make(detail::read_jwk(detail::claims_of(v)));
        } catch (const std::exception &e) {
            String why = e.what();
            std::size_t colon = why.find("Exception: ");
            throw detail::parse_error(colon == String::npos ? why : why.substr(colon + 11));
        }
    }

    Nullable<String> getKeyID() const { return text(data().kid); }
    Nullable<String> getKeyUse() const { return text(data().use); }
    Nullable<SignatureAlgorithm> getAlgorithm() const { return SignatureAlgorithm::from(text(data().alg)); }
    Nullable<String> getKeyType() const { return String(detail::key_type(data())); }
    Nullable<Boolean> isPrivate() const { return !data().priv.is_null(); }
    Nullable<PublicKey> toPublicKey() const { return data().pub; }
    Nullable<PrivateKey> toPrivateKey() const { return data().priv; }
    Nullable<JWK> toPublicJWK() const { return public_only(); }
    Nullable<Claims> toJSONObject() const { return detail::jwk_json(data(), true); }
    Nullable<String> toJSONString() const { return detail::json(detail::jwk_json(data(), true)); }

private:
    static Nullable<String> text(const String &s) { return s.empty() ? Nullable<String>() : Nullable<String>(s); }
};

namespace detail {

template <class Self>
class JwkOf : public security::detail::LibObject<JWK, Self> {
public:
    JwkOf() = default;
    explicit JwkOf(JwkData d) : d_(std::move(d)) {}
    const JwkData &data() const override { return d_; }
    Nullable<JWK> public_only() const override {
        JwkData d = d_;
        d.priv = null;
        return Self(std::move(d));
    }
    // Never the private key: this is what gets logged.
    String coil_str() override { return json(jwk_json(d_, false)); }
    Int coil_hash() override { return rt::jhash(coil_str()); }
    bool coil_equals(const ObjView &o) override {
        const auto *k = o.as<Self>();
        return k && json(jwk_json(k->d_, true)) == json(jwk_json(d_, true));
    }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<Self> &o) { return !o.is_null() && coil_equals(ObjView(rt::view(o))); }

private:
    JwkData d_;
};

template <class Key, KeyKind Kind>
class JwkBuilder : public Object {
public:
    static constexpr const char *coil_qualified = "coil.security.jwt.JWK.Builder";
    JwkBuilder() = default;
    explicit JwkBuilder(const Nullable<PublicKey> &key) {
        d_.pub = rt::need(key, "The public key must not be null");
        if (d_.pub.data().algorithm->kind != Kind) {
            throw invalid(String("Not a key for this kind of JWK: ") + d_.pub.data().algorithm->name);
        }
    }
    Nullable<JwkBuilder> privateKey(const Nullable<PrivateKey> &key) {
        d_.priv = rt::need(key, "The private key must not be null");
        return *this;
    }
    Nullable<JwkBuilder> keyID(const Nullable<String> &id) {
        d_.kid = rt::need(id, "The key ID must not be null");
        return *this;
    }
    Nullable<JwkBuilder> algorithm(const Nullable<SignatureAlgorithm> &alg) {
        d_.alg = algorithm_for(*d_.pub.data().algorithm, rt::need(alg, "The algorithm must not be null")).name();
        return *this;
    }
    Nullable<JwkBuilder> keyUse(const Nullable<String> &use) {
        d_.use = rt::need(use, "The key use must not be null");
        return *this;
    }
    Nullable<Key> build() {
        if (!d_.priv.is_null() && !security::detail::matches(d_.pub.data(), d_.priv.unchecked().data())) {
            throw invalid("The public key and the private key are not a pair");
        }
        return Key(d_);
    }
    COIL_JWT_IDENTITY(JwkBuilder, "JWK.Builder")

private:
    JwkData d_;
};

} // namespace detail

class RSAKey : public detail::JwkOf<RSAKey> {
public:
    static constexpr const char *coil_name = "coil.security.jwt.RSAKey";
    using JwkOf::JwkOf;
};
class ECKey : public detail::JwkOf<ECKey> {
public:
    static constexpr const char *coil_name = "coil.security.jwt.ECKey";
    using JwkOf::JwkOf;
};
class AKPKey : public detail::JwkOf<AKPKey> { // ML-DSA
public:
    static constexpr const char *coil_name = "coil.security.jwt.AKPKey";
    using JwkOf::JwkOf;
};
using RSAKeyBuilder = detail::JwkBuilder<RSAKey, detail::KeyKind::Rsa>;
using ECKeyBuilder = detail::JwkBuilder<ECKey, detail::KeyKind::Ec>;
using AKPKeyBuilder = detail::JwkBuilder<AKPKey, detail::KeyKind::MlDsa>;

inline Nullable<JWK> JWK::make(detail::JwkData d) {
    detail::KeyKind kind = d.pub.data().algorithm->kind;
    if (kind == detail::KeyKind::Rsa) return RSAKey(std::move(d));
    if (kind == detail::KeyKind::Ec) return ECKey(std::move(d));
    return AKPKey(std::move(d));
}

class JWKSet : public Object {
public:
    static constexpr const char *coil_qualified = "coil.security.jwt.JWKSet";
    JWKSet() = default;
    explicit JWKSet(const Nullable<util::List<JWK>> &keys) : keys_(rt::need(keys, "The JWK list must not be null").coil_items()) {
        for (const auto &k : keys_) rt::need(k, "The JWK must not be null");
    }

    // {"keys": [...]}. Keys of a kind or algorithm that isn't known are left out.
    static Nullable<JWKSet> parse(const Nullable<String> &json) {
        web::JsonValue v = detail::parse_json(rt::need(json, "json is null"), "The JWK set");
        const web::JsonValue *list = nullptr;
        for (const auto &m : v.members) {
            if (m.first == "keys" && m.second.kind == web::JsonValue::ARRAY) list = &m.second;
        }
        if (!list) throw detail::parse_error("Missing required \"keys\" member");
        JWKSet s;
        for (const web::JsonValue &k : list->items) {
            try {
                if (k.kind == web::JsonValue::OBJECT) s.keys_.push_back(JWK::make(detail::read_jwk(detail::claims_of(k))));
            } catch (const std::exception &) { // not one of ours
            }
        }
        return s;
    }
    Nullable<util::List<JWK>> getKeys() const {
        util::List<JWK> l;
        for (const auto &k : keys_) l.add(k);
        return l;
    }
    Nullable<JWK> getKeyByKeyId(const Nullable<String> &id) const {
        for (const auto &k : keys_) {
            if (!id.is_null() && k.unchecked().data().kid == id.unchecked()) return k;
        }
        return null;
    }
    Nullable<JWKSet> toPublicJWKSet() const {
        JWKSet s;
        for (const auto &k : keys_) s.keys_.push_back(k.unchecked().public_only());
        return s;
    }
    // The public keys only, as Nimbus does.
    Nullable<Claims> toJSONObject() const { return object(false); }
    Nullable<Claims> toJSONObject(const Nullable<Boolean> &publicKeysOnly) const {
        return object(!rt::need(publicKeysOnly, "publicKeysOnly is null"));
    }

    const std::vector<Nullable<JWK>> &keys() const { return keys_; }
    String coil_str() const { return detail::json(object(false)); }
    bool coil_eq(const JWKSet &o) const { return detail::json(object(true)) == detail::json(o.object(true)); }
    Int coil_hash() const { return rt::jhash(coil_str()); }
    COIL_JWT_VALUE(JWKSet)

private:
    Claims object(bool with_private) const {
        util::List<Any> l;
        for (const auto &k : keys_) l.add(Nullable<Any>(Any(detail::jwk_json(k.unchecked().data(), with_private))));
        Claims c;
        c.put(String("keys"), Nullable<Any>(Any(l)));
        return c;
    }
    std::vector<Nullable<JWK>> keys_;
};

// Where an encoder or a decoder gets its keys.
class JWKSource : public virtual Poly {
public:
    JWKSource *coil_clone() const override = 0;
    // `kid`: the key ID that is wanted, or "". A source may fetch its keys again for it.
    virtual std::vector<detail::JwkData> keys(const String &kid) = 0;
};

} // namespace jwt
} // namespace security

template <>
struct is_poly<security::jwt::JWKSource> : std::true_type {};

namespace security {
namespace jwt {

class ImmutableJWKSet : public security::detail::LibObject<JWKSource, ImmutableJWKSet> {
public:
    static constexpr const char *coil_name = "coil.security.jwt.ImmutableJWKSet";
    ImmutableJWKSet() = default;
    explicit ImmutableJWKSet(const Nullable<JWKSet> &set) : set_(rt::need(set, "The JWK set must not be null")) {}
    Nullable<JWKSet> getJWKSet() const { return set_; }
    std::vector<detail::JwkData> keys(const String &) override {
        std::vector<detail::JwkData> out;
        for (const auto &k : set_.keys()) out.push_back(k.unchecked().data());
        return out;
    }

private:
    JWKSet set_;
};

} // namespace jwt
} // namespace security
} // namespace coil
