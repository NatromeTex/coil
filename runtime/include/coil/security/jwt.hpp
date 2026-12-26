// coil.security.jwt: Spring Security's JwtEncoder and JwtDecoder for JWTs
// signed with HMAC (HS256, HS384, HS512) and a secret, or with RSA, ECDSA or
// ML-DSA and a key pair. Included by
// <coil/runtime.hpp> after the web layer, whose JSON it uses.
//
// Claims and headers are kept as a Map<String, Object> in the order they were
// set. exp, iat and nbf are Instants in Coil and seconds in the token.
#pragma once

#include <coil/runtime.hpp>
#include <coil/security/keys.hpp>
#include <coil/security/security.hpp>
#include <coil/web/web.hpp>

#include <cstring>

namespace coil {
namespace security {
namespace jwt {

using Claims = util::Map<String, Any>;

namespace detail {

inline Panic encoding(const String &m) {
    return Panic("JwtEncodingException: An error occurred while attempting to encode the Jwt: " + m);
}
inline Panic bad(const String &m) {
    return Panic("BadJwtException: An error occurred while attempting to decode the Jwt: " + m);
}
inline Panic invalid(const String &m) { return Panic("IllegalArgumentException: " + m); }

inline const Nullable<Any> *find(const Claims &c, const char *name) {
    for (const auto &e : c.coil_entries()) {
        if (!e.coil_key().is_null() && e.coil_key().unchecked() == name) return &e.coil_value();
    }
    return nullptr;
}

inline Nullable<String> as_string(const Claims &c, const char *name) {
    const Nullable<Any> *v = find(c, name);
    if (!v || v->is_null()) return null;
    if (const String *s = v->unchecked().view().as<String>()) return *s;
    return v->unchecked().coil_str();
}

inline Nullable<util::Instant> as_instant(const Claims &c, const char *name) {
    const Nullable<Any> *v = find(c, name);
    if (!v || v->is_null()) return null;
    ObjView held = v->unchecked().view();
    if (const util::Instant *i = held.as<util::Instant>()) return *i;
    if (const Int *n = held.as<Int>()) return util::Instant::make(*n, 0);
    if (const Double *d = held.as<Double>()) return util::Instant::make(static_cast<Int>(*d), 0);
    throw invalid(String("Unable to convert claim '") + name + "' of type '" + held.ops->name(held.p) + "' to Instant.");
}

inline Nullable<util::List<String>> as_strings(const Claims &c, const char *name) {
    const Nullable<Any> *v = find(c, name);
    if (!v || v->is_null()) return null;
    ObjView held = v->unchecked().view();
    if (const util::List<String> *l = held.as<util::List<String>>()) return *l;
    util::List<String> out;
    if (const util::List<Any> *l = held.as<util::List<Any>>()) {
        for (const auto &e : l->coil_items()) out.add(e.is_null() ? Nullable<String>() : Nullable<String>(rt::str(e)));
    } else {
        out.add(v->unchecked().coil_str()); // a single audience
    }
    return out;
}

inline Nullable<Any> get(const Claims &c, const Nullable<String> &name) {
    const Nullable<Any> *v = find(c, rt::need(name, "claim cannot be null").c_str());
    return v ? *v : Nullable<Any>();
}

inline void set(Claims &c, const String &name, const Nullable<Any> &value) {
    if (name.empty()) throw invalid("name cannot be empty");
    if (value.is_null()) throw invalid("value cannot be null");
    c.put(name, value);
}

} // namespace detail

// ---- Algorithms -----------------------------------------------------------------

class MacAlgorithm : public Object {
public:
    static constexpr bool coil_handle = true; // copies are the same constant
    static constexpr const char *coil_qualified = "coil.security.jwt.MacAlgorithm";
    static Nullable<MacAlgorithm> HS256, HS384, HS512;

    MacAlgorithm() = default;
    explicit MacAlgorithm(const char *name) : name_(name) {}

    // HS256, HS384, HS512, or null.
    static Nullable<MacAlgorithm> from(const String &name) {
        for (const char *n : {"HS256", "HS384", "HS512"}) {
            if (name == n) return MacAlgorithm(n);
        }
        return null;
    }

    Nullable<String> getName() { return String(name_); }

    String coil_str() const { return name_; }
    bool coil_eq(const MacAlgorithm &o) const { return std::strcmp(name_, o.name_) == 0; }
    Int coil_hash() const { return rt::jhash(String(name_)); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<MacAlgorithm> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

    const char *name() const { return name_; }
    std::size_t bits() const { return name_[2] == '2' ? 256 : name_[2] == '3' ? 384 : 512; }
    crypto::Bytes sign(const crypto::Bytes &key, const crypto::Bytes &data) const {
        switch (bits()) {
        case 256: return crypto::hmac(crypto::sha256, 64, key, data);
        case 384: return crypto::hmac(crypto::sha384, 128, key, data);
        default: return crypto::hmac(crypto::sha512, 128, key, data);
        }
    }

private:
    const char *name_ = "HS256";
};
inline Nullable<MacAlgorithm> MacAlgorithm::HS256{MacAlgorithm("HS256")};
inline Nullable<MacAlgorithm> MacAlgorithm::HS384{MacAlgorithm("HS384")};
inline Nullable<MacAlgorithm> MacAlgorithm::HS512{MacAlgorithm("HS512")};

namespace detail {
struct JwsScheme {
    const char *name;
    security::detail::Scheme scheme;
    int curve; // ECDSA: the only curve for it
};
using security::detail::Form;
using security::detail::KeyKind;
inline constexpr JwsScheme jws_schemes[] = {
    {"RS256", {KeyKind::Rsa, 256, Form::Pkcs1}, 0}, {"RS384", {KeyKind::Rsa, 384, Form::Pkcs1}, 0},
    {"RS512", {KeyKind::Rsa, 512, Form::Pkcs1}, 0}, {"PS256", {KeyKind::Rsa, 256, Form::Pss}, 0},
    {"PS384", {KeyKind::Rsa, 384, Form::Pss}, 0},   {"PS512", {KeyKind::Rsa, 512, Form::Pss}, 0},
    {"ES256", {KeyKind::Ec, 256, Form::Fixed}, 256}, {"ES384", {KeyKind::Ec, 384, Form::Fixed}, 384},
    {"ES512", {KeyKind::Ec, 512, Form::Fixed}, 521}, {"ML-DSA-44", {KeyKind::MlDsa, 0, Form::Fixed}, 44},
    {"ML-DSA-65", {KeyKind::MlDsa, 0, Form::Fixed}, 65}, {"ML-DSA-87", {KeyKind::MlDsa, 0, Form::Fixed}, 87},
};
inline bool fits(const JwsScheme &s, const security::detail::KeyAlgorithm &key) {
    return s.scheme.kind == key.kind && s.curve == key.set;
}
} // namespace detail

// Algorithms with a key pair, by their names in JOSE.
class SignatureAlgorithm : public Object {
public:
    static constexpr bool coil_handle = true; // copies are the same constant
    static constexpr const char *coil_qualified = "coil.security.jwt.SignatureAlgorithm";
    static Nullable<SignatureAlgorithm> RS256, RS384, RS512, PS256, PS384, PS512, ES256, ES384, ES512, ML_DSA_44,
        ML_DSA_65, ML_DSA_87;

    SignatureAlgorithm() = default;
    explicit SignatureAlgorithm(const detail::JwsScheme &s) : s_(&s) {}

    static Nullable<SignatureAlgorithm> from(const Nullable<String> &name) {
        for (const detail::JwsScheme &s : detail::jws_schemes) {
            if (!name.is_null() && name.unchecked() == s.name) return SignatureAlgorithm(s);
        }
        return null;
    }
    Nullable<String> getName() { return String(s_->name); }

    const char *name() const { return s_->name; }
    const detail::JwsScheme &scheme() const { return *s_; }
    String coil_str() const { return s_->name; }
    bool coil_eq(const SignatureAlgorithm &o) const { return s_ == o.s_; }
    Int coil_hash() const { return rt::jhash(String(s_->name)); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<SignatureAlgorithm> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

private:
    const detail::JwsScheme *s_ = &detail::jws_schemes[0];
};
inline Nullable<SignatureAlgorithm> SignatureAlgorithm::RS256{SignatureAlgorithm(detail::jws_schemes[0])};
inline Nullable<SignatureAlgorithm> SignatureAlgorithm::RS384{SignatureAlgorithm(detail::jws_schemes[1])};
inline Nullable<SignatureAlgorithm> SignatureAlgorithm::RS512{SignatureAlgorithm(detail::jws_schemes[2])};
inline Nullable<SignatureAlgorithm> SignatureAlgorithm::PS256{SignatureAlgorithm(detail::jws_schemes[3])};
inline Nullable<SignatureAlgorithm> SignatureAlgorithm::PS384{SignatureAlgorithm(detail::jws_schemes[4])};
inline Nullable<SignatureAlgorithm> SignatureAlgorithm::PS512{SignatureAlgorithm(detail::jws_schemes[5])};
inline Nullable<SignatureAlgorithm> SignatureAlgorithm::ES256{SignatureAlgorithm(detail::jws_schemes[6])};
inline Nullable<SignatureAlgorithm> SignatureAlgorithm::ES384{SignatureAlgorithm(detail::jws_schemes[7])};
inline Nullable<SignatureAlgorithm> SignatureAlgorithm::ES512{SignatureAlgorithm(detail::jws_schemes[8])};
inline Nullable<SignatureAlgorithm> SignatureAlgorithm::ML_DSA_44{SignatureAlgorithm(detail::jws_schemes[9])};
inline Nullable<SignatureAlgorithm> SignatureAlgorithm::ML_DSA_65{SignatureAlgorithm(detail::jws_schemes[10])};
inline Nullable<SignatureAlgorithm> SignatureAlgorithm::ML_DSA_87{SignatureAlgorithm(detail::jws_schemes[11])};

// ---- Headers --------------------------------------------------------------------

class JwsHeaderBuilder;

class JwsHeader : public Object {
public:
    static constexpr const char *coil_qualified = "coil.security.jwt.JwsHeader";
    JwsHeader() = default;
    explicit JwsHeader(Claims h) : headers_(std::move(h)) {}

    static Nullable<JwsHeaderBuilder> with(const Nullable<MacAlgorithm> &algorithm);
    static Nullable<JwsHeaderBuilder> with(const Nullable<SignatureAlgorithm> &algorithm);
    static Nullable<JwsHeaderBuilder> from(const Nullable<JwsHeader> &headers);

    Nullable<MacAlgorithm> getAlgorithm() const {
        Nullable<String> n = detail::as_string(headers_, "alg");
        return n.is_null() ? Nullable<MacAlgorithm>() : MacAlgorithm::from(n.unchecked());
    }
    Nullable<String> getKeyId() const { return detail::as_string(headers_, "kid"); }
    Nullable<String> getType() const { return detail::as_string(headers_, "typ"); }
    Nullable<String> getContentType() const { return detail::as_string(headers_, "cty"); }
    Nullable<Claims> getHeaders() const { return headers_; }
    Nullable<Any> getHeader(const Nullable<String> &name) const { return detail::get(headers_, name); }

    const Claims &headers() const { return headers_; }
    String coil_str() const { return headers_.coil_str(); }
    bool coil_eq(const JwsHeader &o) const { return headers_.coil_eq(o.headers_); }
    Int coil_hash() const { return headers_.coil_hash(); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<JwsHeader> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

private:
    Claims headers_;
};

// Its methods change it and return it, as Spring's builders do.
class JwsHeaderBuilder : public Object {
public:
    static constexpr const char *coil_qualified = "coil.security.jwt.JwsHeader.Builder";
    JwsHeaderBuilder() = default;
    explicit JwsHeaderBuilder(Claims h) : headers_(std::move(h)) {}

    Nullable<JwsHeaderBuilder> algorithm(const Nullable<MacAlgorithm> &a) {
        return put("alg", String(rt::need(a, "jwsAlgorithm cannot be null").name()));
    }
    Nullable<JwsHeaderBuilder> algorithm(const Nullable<SignatureAlgorithm> &a) {
        return put("alg", String(rt::need(a, "jwsAlgorithm cannot be null").name()));
    }
    Nullable<JwsHeaderBuilder> keyId(const Nullable<String> &v) { return put("kid", v); }
    Nullable<JwsHeaderBuilder> type(const Nullable<String> &v) { return put("typ", v); }
    Nullable<JwsHeaderBuilder> contentType(const Nullable<String> &v) { return put("cty", v); }
    Nullable<JwsHeaderBuilder> header(const Nullable<String> &name, const Nullable<Any> &value) {
        detail::set(headers_, rt::need(name, "name cannot be empty"), value);
        return *this;
    }
    Nullable<JwsHeader> build() {
        if (headers_.coil_entries().empty()) throw detail::invalid("headers cannot be empty");
        return JwsHeader(headers_);
    }

    String coil_str() const { return "JwsHeader.Builder" + headers_.coil_str(); }
    bool coil_eq(const JwsHeaderBuilder &o) const { return headers_.coil_eq(o.headers_); }
    Int coil_hash() const { return headers_.coil_hash(); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<JwsHeaderBuilder> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

private:
    Nullable<JwsHeaderBuilder> put(const char *name, const Nullable<String> &v) {
        detail::set(headers_, name, v.is_null() ? Nullable<Any>() : Nullable<Any>(Any(v.unchecked())));
        return *this;
    }
    Claims headers_;
};

inline Nullable<JwsHeaderBuilder> JwsHeader::with(const Nullable<MacAlgorithm> &algorithm) {
    return JwsHeaderBuilder().algorithm(algorithm);
}
inline Nullable<JwsHeaderBuilder> JwsHeader::with(const Nullable<SignatureAlgorithm> &algorithm) {
    return JwsHeaderBuilder().algorithm(algorithm);
}
inline Nullable<JwsHeaderBuilder> JwsHeader::from(const Nullable<JwsHeader> &h) {
    return JwsHeaderBuilder(rt::need(h, "headers cannot be null").headers());
}

// ---- Claims ---------------------------------------------------------------------

class JwtClaimsSetBuilder;

// What a token says (Spring's ClaimAccessor): JwtClaimsSet and Jwt.
template <class Self>
class ClaimAccessor : public Object {
public:
    Nullable<Claims> getClaims() const { return claims_; }
    Nullable<String> getIssuer() const { return detail::as_string(claims_, "iss"); }
    Nullable<String> getSubject() const { return detail::as_string(claims_, "sub"); }
    Nullable<util::List<String>> getAudience() const { return detail::as_strings(claims_, "aud"); }
    Nullable<util::Instant> getExpiresAt() const { return detail::as_instant(claims_, "exp"); }
    Nullable<util::Instant> getNotBefore() const { return detail::as_instant(claims_, "nbf"); }
    Nullable<util::Instant> getIssuedAt() const { return detail::as_instant(claims_, "iat"); }
    Nullable<String> getId() const { return detail::as_string(claims_, "jti"); }
    Nullable<Any> getClaim(const Nullable<String> &name) const { return detail::get(claims_, name); }
    Nullable<Boolean> hasClaim(const Nullable<String> &name) const { return !getClaim(name).is_null(); }
    Nullable<String> getClaimAsString(const Nullable<String> &name) const {
        Nullable<Any> v = getClaim(name);
        if (v.is_null()) return null;
        if (const String *s = v.unchecked().view().as<String>()) return *s;
        return v.unchecked().coil_str();
    }
    Nullable<Boolean> getClaimAsBoolean(const Nullable<String> &name) const {
        Nullable<Any> v = getClaim(name);
        if (v.is_null()) return null;
        ObjView held = v.unchecked().view();
        if (const Boolean *b = held.as<Boolean>()) return *b;
        if (const String *s = held.as<String>()) {
            if (*s == "true" || *s == "false") return *s == "true";
        }
        throw detail::invalid("Unable to convert claim '" + name.unchecked() + "' of type '" + held.ops->name(held.p) +
                              "' to Boolean.");
    }
    Nullable<util::Instant> getClaimAsInstant(const Nullable<String> &name) const {
        return detail::as_instant(claims_, rt::need(name, "claim cannot be null").c_str());
    }
    Nullable<util::List<String>> getClaimAsStringList(const Nullable<String> &name) const {
        return detail::as_strings(claims_, rt::need(name, "claim cannot be null").c_str());
    }
    Nullable<Claims> getClaimAsMap(const Nullable<String> &name) const {
        Nullable<Any> v = getClaim(name);
        if (v.is_null()) return null;
        ObjView held = v.unchecked().view();
        if (const Claims *m = held.as<Claims>()) return *m;
        throw detail::invalid("Unable to convert claim '" + name.unchecked() + "' of type '" + held.ops->name(held.p) +
                              "' to Map.");
    }

    const Claims &claims() const { return claims_; }

protected:
    Claims claims_;
};

class JwtClaimsSet : public ClaimAccessor<JwtClaimsSet> {
public:
    static constexpr const char *coil_qualified = "coil.security.jwt.JwtClaimsSet";
    JwtClaimsSet() = default;
    explicit JwtClaimsSet(Claims c) { claims_ = std::move(c); }

    static Nullable<JwtClaimsSetBuilder> builder();
    static Nullable<JwtClaimsSetBuilder> from(const Nullable<JwtClaimsSet> &claims);

    String coil_str() const { return claims_.coil_str(); }
    bool coil_eq(const JwtClaimsSet &o) const { return claims_.coil_eq(o.claims_); }
    Int coil_hash() const { return claims_.coil_hash(); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<JwtClaimsSet> &o) { return !o.is_null() && coil_eq(o.unchecked()); }
};

// Named methods for the registered claims; claim() and claims() for others.
class JwtClaimsSetBuilder : public Object {
public:
    static constexpr const char *coil_qualified = "coil.security.jwt.JwtClaimsSet.Builder";
    JwtClaimsSetBuilder() = default;
    explicit JwtClaimsSetBuilder(Claims c) : claims_(std::move(c)) {}

    Nullable<JwtClaimsSetBuilder> issuer(const Nullable<String> &v) { return put("iss", v); }
    Nullable<JwtClaimsSetBuilder> subject(const Nullable<String> &v) { return put("sub", v); }
    Nullable<JwtClaimsSetBuilder> audience(const Nullable<util::List<String>> &v) { return put("aud", v); }
    Nullable<JwtClaimsSetBuilder> expiresAt(const Nullable<util::Instant> &v) { return put("exp", v); }
    Nullable<JwtClaimsSetBuilder> notBefore(const Nullable<util::Instant> &v) { return put("nbf", v); }
    Nullable<JwtClaimsSetBuilder> issuedAt(const Nullable<util::Instant> &v) { return put("iat", v); }
    Nullable<JwtClaimsSetBuilder> id(const Nullable<String> &v) { return put("jti", v); }
    Nullable<JwtClaimsSetBuilder> claim(const Nullable<String> &name, const Nullable<Any> &value) {
        detail::set(claims_, rt::need(name, "name cannot be empty"), value);
        return *this;
    }
    // Each entry becomes a claim, named by its key's toString().
    Nullable<JwtClaimsSetBuilder> claims(const Nullable<util::Map<Any, Any>> &more) {
        for (const auto &e : rt::need(more, "claims cannot be null").coil_entries()) {
            if (e.coil_key().is_null()) throw detail::invalid("name cannot be empty");
            detail::set(claims_, e.coil_key().unchecked().coil_str(), e.coil_value());
        }
        return *this;
    }
    Nullable<JwtClaimsSet> build() {
        if (claims_.coil_entries().empty()) throw detail::invalid("claims cannot be empty");
        return JwtClaimsSet(claims_);
    }

    String coil_str() const { return "JwtClaimsSet.Builder" + claims_.coil_str(); }
    bool coil_eq(const JwtClaimsSetBuilder &o) const { return claims_.coil_eq(o.claims_); }
    Int coil_hash() const { return claims_.coil_hash(); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<JwtClaimsSetBuilder> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

private:
    template <class V>
    Nullable<JwtClaimsSetBuilder> put(const char *name, const Nullable<V> &v) {
        detail::set(claims_, name, v.is_null() ? Nullable<Any>() : Nullable<Any>(Any(v.unchecked())));
        return *this;
    }
    Claims claims_;
};

inline Nullable<JwtClaimsSetBuilder> JwtClaimsSet::builder() { return JwtClaimsSetBuilder(); }
inline Nullable<JwtClaimsSetBuilder> JwtClaimsSet::from(const Nullable<JwtClaimsSet> &c) {
    return JwtClaimsSetBuilder(rt::need(c, "claims cannot be null").claims());
}

class JwtEncoderParameters : public Object {
public:
    static constexpr const char *coil_qualified = "coil.security.jwt.JwtEncoderParameters";
    JwtEncoderParameters() = default;

    static Nullable<JwtEncoderParameters> from(const Nullable<JwtClaimsSet> &claims) {
        JwtEncoderParameters p;
        p.claims_ = rt::need(claims, "claims cannot be null");
        return p;
    }
    static Nullable<JwtEncoderParameters> from(const Nullable<JwsHeader> &header, const Nullable<JwtClaimsSet> &claims) {
        JwtEncoderParameters p;
        p.header_ = rt::need(header, "jwsHeader cannot be null");
        p.claims_ = rt::need(claims, "claims cannot be null");
        return p;
    }

    Nullable<JwsHeader> getJwsHeader() const { return header_; }
    Nullable<JwtClaimsSet> getClaims() const { return claims_; }

    String coil_str() const { return "JwtEncoderParameters" + rt::str(header_) + claims_.coil_str(); }
    bool coil_eq(const JwtEncoderParameters &o) const {
        return claims_.coil_eq(o.claims_) && rt::jeq(header_, o.header_);
    }
    Int coil_hash() const { return claims_.coil_hash(); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<JwtEncoderParameters> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

private:
    Nullable<JwsHeader> header_;
    JwtClaimsSet claims_;
};

// ---- Tokens ---------------------------------------------------------------------

class Jwt : public ClaimAccessor<Jwt> {
public:
    static constexpr const char *coil_qualified = "coil.security.jwt.Jwt";
    Jwt() = default;
    Jwt(String token, Claims headers, Claims claims) : token_(std::move(token)), headers_(std::move(headers)) {
        claims_ = std::move(claims);
    }

    Nullable<String> getTokenValue() const { return token_; }
    Nullable<Claims> getHeaders() const { return headers_; }

    String coil_str() const { return "Jwt" + claims_.coil_str(); }
    bool coil_eq(const Jwt &o) const { return token_ == o.token_; }
    Int coil_hash() const { return rt::jhash(token_); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<Jwt> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

private:
    String token_;
    Claims headers_;
};

class JwtEncoder : public virtual Poly {
public:
    virtual Nullable<Jwt> encode(Nullable<JwtEncoderParameters> parameters) = 0;
    JwtEncoder *coil_clone() const override = 0;
};

class JwtDecoder : public virtual Poly {
public:
    virtual Nullable<Jwt> decode(Nullable<String> token) = 0;
    JwtDecoder *coil_clone() const override = 0;
};

} // namespace jwt
} // namespace security

template <>
struct is_poly<security::jwt::JwtEncoder> : std::true_type {};
template <>
struct is_poly<security::jwt::JwtDecoder> : std::true_type {};

namespace security {
namespace jwt {

template <class L>
class JwtEncoder_coil_fn final : public rt::LambdaBase<JwtEncoder> {
public:
    JwtEncoder_coil_fn(const char *owner, L f) : rt::LambdaBase<JwtEncoder>(owner), f_(std::move(f)) {}
    Nullable<Jwt> encode(Nullable<JwtEncoderParameters> p) override { return f_(p); }
    JwtEncoder_coil_fn *coil_clone() const override { return new JwtEncoder_coil_fn(*this); }

private:
    L f_;
};
template <class L>
JwtEncoder_coil_fn<L> JwtEncoder_coil_lambda(const char *owner, L f) {
    return JwtEncoder_coil_fn<L>(owner, std::move(f));
}
template <class L>
class JwtDecoder_coil_fn final : public rt::LambdaBase<JwtDecoder> {
public:
    JwtDecoder_coil_fn(const char *owner, L f) : rt::LambdaBase<JwtDecoder>(owner), f_(std::move(f)) {}
    Nullable<Jwt> decode(Nullable<String> t) override { return f_(t); }
    JwtDecoder_coil_fn *coil_clone() const override { return new JwtDecoder_coil_fn(*this); }

private:
    L f_;
};
template <class L>
JwtDecoder_coil_fn<L> JwtDecoder_coil_lambda(const char *owner, L f) {
    return JwtDecoder_coil_fn<L>(owner, std::move(f));
}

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

// A JSON object of a token, as an ordered map.
inline Claims parse_object(const String &part, const char *what) {
    crypto::Bytes text;
    if (!unbase64url(part, text)) throw bad(String("Invalid JWT serialization: ") + what + " is not Base64URL");
    web::JsonValue v;
    try {
        v = web::JsonParser(text).parse();
    } catch (const Panic &) {
        throw bad(String(what) + " is not a valid JSON object");
    }
    if (v.kind != web::JsonValue::OBJECT) throw bad(String(what) + " is not a valid JSON object");
    Claims c;
    for (const auto &m : v.members) {
        Nullable<Any> value;
        web::read_any(m.second, value);
        c.put(m.first, value);
    }
    return c;
}

// The registered claims as Spring's MappedJwtClaimSetConverter makes them:
// aud a List<String>, exp, iat and nbf Instants, iss and sub Strings.
inline Claims convert(Claims c) {
    auto present = [&c](const char *name) {
        const Nullable<Any> *v = find(c, name);
        return v && !v->is_null();
    };
    if (present("aud")) c.put(String("aud"), Nullable<Any>(Any(as_strings(c, "aud").unchecked())));
    for (const char *name : {"exp", "iat", "nbf"}) {
        if (!present(name)) continue;
        try {
            c.put(String(name), Nullable<Any>(Any(as_instant(c, name).unchecked())));
        } catch (const Panic &) {
            throw bad(String("Unable to convert claim '") + name + "' to Instant");
        }
    }
    for (const char *name : {"iss", "sub"}) {
        if (present(name)) c.put(String(name), Nullable<Any>(Any(as_string(c, name).unchecked())));
    }
    return c;
}

inline void check_key(const String &secret, const MacAlgorithm &alg, Panic (*fail)(const String &)) {
    if (secret.size() * 8 < alg.bits()) {
        throw fail("The secret length must be at least " + rt::str(static_cast<Int>(alg.bits())) + " bits");
    }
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

} // namespace detail

class SecretKeyJwtEncoderBuilder;
class KeyPairJwtEncoderBuilder;

// Signs tokens with HMAC and a secret, its UTF-8 octets, or with a private key.
class NimbusJwtEncoder : public security::detail::LibObject<JwtEncoder, NimbusJwtEncoder> {
public:
    static constexpr const char *coil_name = "coil.security.jwt.NimbusJwtEncoder";
    NimbusJwtEncoder() = default;
    NimbusJwtEncoder(String secret, MacAlgorithm alg) : secret_(std::move(secret)), alg_(alg) {}

    NimbusJwtEncoder(PrivateKey key, SignatureAlgorithm alg) : key_(std::move(key)), key_alg_(alg) {}

    static Nullable<SecretKeyJwtEncoderBuilder> withSecretKey(const Nullable<String> &secret);
    static Nullable<KeyPairJwtEncoderBuilder> withKeyPair(const Nullable<PublicKey> &pub, const Nullable<PrivateKey> &priv);

    // With no header in the parameters, the header has only the algorithm.
    Nullable<Jwt> encode(Nullable<JwtEncoderParameters> parameters) override {
        JwtEncoderParameters &p = parameters.get("parameters");
        Claims headers;
        if (!p.getJwsHeader().is_null()) headers = p.getJwsHeader().unchecked().headers();
        if (!detail::find(headers, "alg")) {
            Claims h;
            h.put(String("alg"), Nullable<Any>(Any(algorithm())));
            for (const auto &e : headers.coil_entries()) h.put(e.coil_key(), e.coil_value());
            headers = std::move(h);
        }
        Nullable<String> name = detail::as_string(headers, "alg");
        Nullable<MacAlgorithm> alg = MacAlgorithm::from(name.unchecked());
        if (!key_.is_null()) {
            if (name.unchecked() != algorithm()) throw detail::encoding("Failed to select a JWK signing key");
        } else {
            if (alg.is_null()) throw detail::encoding("Unsupported JWS algorithm " + name.unchecked());
            detail::check_key(secret_, alg.unchecked(), detail::encoding);
        }
        Claims claims = p.getClaims().unchecked().claims();
        String input = crypto::base64url(detail::json(headers)) + "." + crypto::base64url(detail::json(claims));
        crypto::Bytes signature = key_.is_null() ? alg.unchecked().sign(secret_, input)
                                                 : signed_with_key(input);
        return Jwt(input + "." + crypto::base64url(signature), headers, claims);
    }

private:
    String algorithm() const { return key_.is_null() ? alg_.name() : key_alg_.name(); }
    crypto::Bytes signed_with_key(const String &input) const {
        try {
            return security::detail::sign(key_.unchecked().data(), key_alg_.scheme().scheme, input);
        } catch (const std::runtime_error &e) {
            throw detail::encoding(e.what());
        }
    }

    Nullable<PrivateKey> key_;
    SignatureAlgorithm key_alg_;
    String secret_;
    MacAlgorithm alg_;
};

class SecretKeyJwtEncoderBuilder : public Object {
public:
    static constexpr const char *coil_qualified = "coil.security.jwt.NimbusJwtEncoder.SecretKeyJwtEncoderBuilder";
    SecretKeyJwtEncoderBuilder() = default;
    explicit SecretKeyJwtEncoderBuilder(String secret) : secret_(std::move(secret)) {}

    Nullable<SecretKeyJwtEncoderBuilder> algorithm(const Nullable<MacAlgorithm> &a) {
        alg_ = rt::need(a, "macAlgorithm cannot be null");
        return *this;
    }
    Nullable<NimbusJwtEncoder> build() {
        detail::check_key(secret_, alg_, detail::invalid);
        return NimbusJwtEncoder(secret_, alg_);
    }

    String coil_str() const { return "SecretKeyJwtEncoderBuilder"; }
    bool coil_eq(const SecretKeyJwtEncoderBuilder &o) const { return identity() == o.identity(); }
    Int coil_hash() const { return static_cast<Int>(identity()); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<SecretKeyJwtEncoderBuilder> &o) { return rt::same(*this, o); }

private:
    String secret_;
    MacAlgorithm alg_;
};

inline Nullable<SecretKeyJwtEncoderBuilder> NimbusJwtEncoder::withSecretKey(const Nullable<String> &secret) {
    return SecretKeyJwtEncoderBuilder(rt::need(secret, "secretKey cannot be null"));
}

// The two keys must be a pair.
class KeyPairJwtEncoderBuilder : public Object {
public:
    static constexpr const char *coil_qualified = "coil.security.jwt.NimbusJwtEncoder.KeyPairJwtEncoderBuilder";
    KeyPairJwtEncoderBuilder() = default;
    KeyPairJwtEncoderBuilder(PublicKey pub, PrivateKey priv) : pub_(std::move(pub)), priv_(std::move(priv)) {}

    Nullable<KeyPairJwtEncoderBuilder> algorithm(const Nullable<SignatureAlgorithm> &a) {
        alg_ = rt::need(a, "signatureAlgorithm cannot be null");
        return *this;
    }
    Nullable<NimbusJwtEncoder> build() {
        SignatureAlgorithm alg = detail::algorithm_for(*priv_.data().algorithm, alg_);
        if (!security::detail::matches(pub_.data(), priv_.data())) {
            throw detail::invalid("The public key and the private key are not a pair");
        }
        return NimbusJwtEncoder(priv_, alg);
    }

    String coil_str() const { return "KeyPairJwtEncoderBuilder"; }
    bool coil_eq(const KeyPairJwtEncoderBuilder &o) const { return identity() == o.identity(); }
    Int coil_hash() const { return static_cast<Int>(identity()); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<KeyPairJwtEncoderBuilder> &o) { return rt::same(*this, o); }

private:
    PublicKey pub_;
    PrivateKey priv_;
    Nullable<SignatureAlgorithm> alg_;
};

inline Nullable<KeyPairJwtEncoderBuilder> NimbusJwtEncoder::withKeyPair(const Nullable<PublicKey> &pub,
                                                                       const Nullable<PrivateKey> &priv) {
    return KeyPairJwtEncoderBuilder(rt::need(pub, "publicKey cannot be null"), rt::need(priv, "privateKey cannot be null"));
}

class SecretKeyJwtDecoderBuilder;
class PublicKeyJwtDecoderBuilder;

// Checks the signature, then exp and nbf with 60 seconds of clock skew, as
// Spring's default validator does.
class NimbusJwtDecoder : public security::detail::LibObject<JwtDecoder, NimbusJwtDecoder> {
public:
    static constexpr const char *coil_name = "coil.security.jwt.NimbusJwtDecoder";
    NimbusJwtDecoder() = default;
    NimbusJwtDecoder(String secret, MacAlgorithm alg) : secret_(std::move(secret)), alg_(alg) {}

    NimbusJwtDecoder(PublicKey key, SignatureAlgorithm alg) : key_(std::move(key)), key_alg_(alg) {}

    static Nullable<SecretKeyJwtDecoderBuilder> withSecretKey(const Nullable<String> &secret);
    static Nullable<PublicKeyJwtDecoderBuilder> withPublicKey(const Nullable<PublicKey> &key);

    Nullable<Jwt> decode(Nullable<String> token) override {
        const String &t = rt::need(token, "token cannot be null");
        std::size_t a = t.find('.'), b = a == String::npos ? a : t.find('.', a + 1);
        if (b == String::npos) throw detail::bad("Invalid JWT serialization: Missing dot delimiter(s)");
        if (t.find('.', b + 1) != String::npos) throw detail::bad("Invalid JWT serialization: Too many dots");
        Claims headers = detail::parse_object(t.substr(0, a), "Header");
        Nullable<String> name = detail::as_string(headers, "alg");
        if (name.is_null()) throw detail::bad("Invalid JWS header: Missing \"alg\" in header JSON object");
        if (name.unchecked() == "none") throw detail::bad("Unsupported algorithm of none");
        // The token doesn't choose: only the decoder's algorithm will do.
        if (name.unchecked() != (key_.is_null() ? alg_.name() : key_alg_.name())) {
            throw detail::bad("Signed JWT rejected: Another algorithm expected, or no matching key(s) found");
        }
        crypto::Bytes signature;
        if (!detail::unbase64url(t.substr(b + 1), signature) || !signed_by_key(t.substr(0, b), signature)) {
            throw detail::bad("Signed JWT rejected: Invalid signature");
        }
        Claims claims = detail::convert(detail::parse_object(t.substr(a + 1, b - a - 1), "Payload"));
        Jwt jwt(t, headers, claims);
        validate(jwt);
        return jwt;
    }

private:
    bool signed_by_key(const String &input, const crypto::Bytes &signature) const {
        if (!key_.is_null()) {
            return security::detail::verify(key_.unchecked().data(), key_alg_.scheme().scheme, input, signature);
        }
        return security::detail::same_text(alg_.sign(secret_, input), signature);
    }
    static void validate(const Jwt &jwt) {
        Int now = util::Instant::now().unchecked().secs(), skew = 60;
        Nullable<util::Instant> exp = jwt.getExpiresAt(), nbf = jwt.getNotBefore();
        if (!exp.is_null() && now - skew > exp.unchecked().secs()) {
            throw Panic("JwtValidationException: An error occurred while attempting to decode the Jwt: Jwt expired at " +
                        exp.unchecked().coil_str());
        }
        if (!nbf.is_null() && now + skew < nbf.unchecked().secs()) {
            throw Panic("JwtValidationException: An error occurred while attempting to decode the Jwt: Jwt used before " +
                        nbf.unchecked().coil_str());
        }
    }

    Nullable<PublicKey> key_;
    SignatureAlgorithm key_alg_;
    String secret_;
    MacAlgorithm alg_;
};

class SecretKeyJwtDecoderBuilder : public Object {
public:
    static constexpr const char *coil_qualified = "coil.security.jwt.NimbusJwtDecoder.SecretKeyJwtDecoderBuilder";
    SecretKeyJwtDecoderBuilder() = default;
    explicit SecretKeyJwtDecoderBuilder(String secret) : secret_(std::move(secret)) {}

    Nullable<SecretKeyJwtDecoderBuilder> macAlgorithm(const Nullable<MacAlgorithm> &a) {
        alg_ = rt::need(a, "macAlgorithm cannot be null");
        return *this;
    }
    Nullable<NimbusJwtDecoder> build() {
        detail::check_key(secret_, alg_, detail::invalid);
        return NimbusJwtDecoder(secret_, alg_);
    }

    String coil_str() const { return "SecretKeyJwtDecoderBuilder"; }
    bool coil_eq(const SecretKeyJwtDecoderBuilder &o) const { return identity() == o.identity(); }
    Int coil_hash() const { return static_cast<Int>(identity()); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<SecretKeyJwtDecoderBuilder> &o) { return rt::same(*this, o); }

private:
    String secret_;
    MacAlgorithm alg_;
};

inline Nullable<SecretKeyJwtDecoderBuilder> NimbusJwtDecoder::withSecretKey(const Nullable<String> &secret) {
    return SecretKeyJwtDecoderBuilder(rt::need(secret, "secretKey cannot be null"));
}

class PublicKeyJwtDecoderBuilder : public Object {
public:
    static constexpr const char *coil_qualified = "coil.security.jwt.NimbusJwtDecoder.PublicKeyJwtDecoderBuilder";
    PublicKeyJwtDecoderBuilder() = default;
    explicit PublicKeyJwtDecoderBuilder(PublicKey key) : key_(std::move(key)) {}

    Nullable<PublicKeyJwtDecoderBuilder> signatureAlgorithm(const Nullable<SignatureAlgorithm> &a) {
        alg_ = rt::need(a, "signatureAlgorithm cannot be null");
        return *this;
    }
    Nullable<NimbusJwtDecoder> build() {
        return NimbusJwtDecoder(key_, detail::algorithm_for(*key_.data().algorithm, alg_));
    }

    String coil_str() const { return "PublicKeyJwtDecoderBuilder"; }
    bool coil_eq(const PublicKeyJwtDecoderBuilder &o) const { return identity() == o.identity(); }
    Int coil_hash() const { return static_cast<Int>(identity()); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<PublicKeyJwtDecoderBuilder> &o) { return rt::same(*this, o); }

private:
    PublicKey key_;
    Nullable<SignatureAlgorithm> alg_;
};

inline Nullable<PublicKeyJwtDecoderBuilder> NimbusJwtDecoder::withPublicKey(const Nullable<PublicKey> &key) {
    return PublicKeyJwtDecoderBuilder(rt::need(key, "key cannot be null"));
}

} // namespace jwt
} // namespace security
} // namespace coil
