// coil.security's key pairs, signatures and key encapsulation, with the
// classes of java.security and javax.crypto. The algorithms are RSA, ECDSA,
// ML-DSA and ML-KEM. Coil has no byte type, so keys, signatures and encapsulations are
// Strings in Base64, and what is signed is a String's UTF-8 octets.
//
// Keys have the encodings of Java and OpenSSL: SubjectPublicKeyInfo and
// PKCS#8. An ML-DSA or ML-KEM private key is written with both its seed and its
// expanded form, and read with either.
#pragma once

#include <coil/runtime.hpp>
#include <coil/security/pqc.hpp>
#include <coil/security/pubkey.hpp>
#include <coil/security/security.hpp>

#include <cstring>

namespace coil {
namespace security {

namespace detail {

enum class KeyKind { MlDsa, MlKem, Rsa, Ec };
struct KeyAlgorithm {
    const char *name, *family;
    int set; // the number in the name
    KeyKind kind;
    const char *oid;
    std::size_t oid_size;
    bool named; // getInstance() takes the name, not only the family
};
inline constexpr KeyAlgorithm key_algorithms[] = {
    {"ML-DSA-44", "ML-DSA", 44, KeyKind::MlDsa, "\x60\x86\x48\x01\x65\x03\x04\x03\x11", 9, true},
    {"ML-DSA-65", "ML-DSA", 65, KeyKind::MlDsa, "\x60\x86\x48\x01\x65\x03\x04\x03\x12", 9, true},
    {"ML-DSA-87", "ML-DSA", 87, KeyKind::MlDsa, "\x60\x86\x48\x01\x65\x03\x04\x03\x13", 9, true},
    {"ML-KEM-512", "ML-KEM", 512, KeyKind::MlKem, "\x60\x86\x48\x01\x65\x03\x04\x04\x01", 9, true},
    {"ML-KEM-768", "ML-KEM", 768, KeyKind::MlKem, "\x60\x86\x48\x01\x65\x03\x04\x04\x02", 9, true},
    {"ML-KEM-1024", "ML-KEM", 1024, KeyKind::MlKem, "\x60\x86\x48\x01\x65\x03\x04\x04\x03", 9, true},
    {"RSA", "RSA", 0, KeyKind::Rsa, "\x2a\x86\x48\x86\xf7\x0d\x01\x01\x01", 9, false},
    {"secp256r1", "EC", 256, KeyKind::Ec, "\x2a\x86\x48\xce\x3d\x03\x01\x07", 8, false},
    {"secp384r1", "EC", 384, KeyKind::Ec, "\x2b\x81\x04\x00\x22", 5, false},
    {"secp521r1", "EC", 521, KeyKind::Ec, "\x2b\x81\x04\x00\x23", 5, false},
};

inline Panic no_algorithm(const String &name, const char *what) {
    return Panic("NoSuchAlgorithmException: " + name + " " + what + " not available");
}
inline bool same_name(const String &a, const char *b) {
    if (a.size() != std::strlen(b)) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        char c = a[i];
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
        if (c != b[i]) return false;
    }
    return true;
}

// What a getInstance() was asked for: a family, such as "ML-DSA", or one of
// its parameter sets.
struct AlgorithmName {
    const char *name = "", *family = "";
    const KeyAlgorithm *only = nullptr; // null: any of the family
    KeyKind kind = KeyKind::MlDsa;

    static bool find(const String &name, AlgorithmName &out) {
        for (const KeyAlgorithm &a : key_algorithms) {
            bool exact = a.named && same_name(name, a.name);
            if (!exact && !same_name(name, a.family)) continue;
            out = {exact ? a.name : a.family, a.family, exact ? &a : nullptr, a.kind};
            return true;
        }
        return false;
    }
    bool fits(const KeyAlgorithm &a) const { return only ? only == &a : std::strcmp(family, a.family) == 0; }
    // Java's defaults: ML-DSA-65, ML-KEM-768 and secp384r1.
    const KeyAlgorithm &chosen() const {
        if (only) return *only;
        return key_algorithms[kind == KeyKind::MlDsa ? 1 : kind == KeyKind::MlKem ? 4 : kind == KeyKind::Rsa ? 6 : 8];
    }
};

// ---- Encodings ------------------------------------------------------------

inline crypto::Bytes der(unsigned char tag, const crypto::Bytes &content) {
    crypto::Bytes out(1, static_cast<char>(tag));
    std::size_t n = content.size();
    if (n < 128) {
        out += static_cast<char>(n);
    } else {
        crypto::Bytes len;
        for (; n; n >>= 8) len.insert(len.begin(), static_cast<char>(n & 0xff));
        out += static_cast<char>(0x80 | len.size());
        out += len;
    }
    return out + content;
}
inline crypto::Bytes der_algorithm(const KeyAlgorithm &a) {
    crypto::Bytes id = der(0x06, crypto::Bytes(a.oid, a.oid_size));
    if (a.kind == KeyKind::Rsa) id += crypto::Bytes("\x05\x00", 2);
    if (a.kind == KeyKind::Ec) id = der(0x06, crypto::Bytes("\x2a\x86\x48\xce\x3d\x02\x01", 7)) + id;
    return der(0x30, id);
}
inline crypto::Bytes der_integer(const crypto::Bytes &number) {
    crypto::Bytes n = crypto::big::trimmed(number);
    if (n.empty() || (n[0] & 0x80)) n.insert(n.begin(), '\0');
    return der(0x02, n);
}
// A positive number in its shortest form, without leading zeros.
inline crypto::Bytes read_integer(crypto::detail::Der &d) {
    crypto::Bytes n = d.take(0x02), short_form = crypto::big::trimmed(n);
    if (short_form.empty() || der_integer(short_form).substr(der(0x02, n).size() - n.size()) != n) {
        throw std::runtime_error("bad number");
    }
    return short_form;
}
// Enters the SEQUENCE that all of the text has to be.
inline void enter_all(crypto::detail::Der &d) {
    std::size_t n = d.enter(0x30);
    if (n != d.b.size() - d.p) throw std::runtime_error("bad DER");
}

// Base64 in exactly the form that crypto::base64 writes.
inline bool from_base64(const String &s, crypto::Bytes &out) {
    try {
        out = crypto::unbase64(s);
    } catch (const std::runtime_error &) {
        return false;
    }
    return crypto::base64(out) == s;
}
// A key as Base64 or as a PEM file has it.
inline crypto::Bytes key_text(const String &s) {
    String body = s;
    std::size_t begin = s.find("-----BEGIN ");
    if (begin != String::npos) {
        std::size_t from = s.find("-----", begin + 11), to = s.find("-----END ", begin);
        if (from == String::npos || to == String::npos || from + 5 > to) throw invalid("Invalid PEM encoding");
        body = s.substr(from + 5, to - from - 5);
    }
    try {
        return crypto::unbase64(body);
    } catch (const std::runtime_error &) {
        throw invalid("The key is not valid Base64");
    }
}

struct PublicKeyData {
    const KeyAlgorithm *algorithm = &key_algorithms[1];
    crypto::Bytes key; // RSA: an RSAPublicKey; EC: the point, uncompressed

    crypto::Bytes encoded() const {
        return der(0x30, der_algorithm(*algorithm) + der(0x03, crypto::Bytes(1, '\0') + key));
    }
};
struct PrivateKeyData {
    const KeyAlgorithm *algorithm = &key_algorithms[1];
    crypto::Bytes seed; // ML-DSA and ML-KEM: empty if it isn't known
    crypto::Bytes key;  // RSA: an RSAPrivateKey; EC: the scalar

    crypto::Bytes encoded() const {
        crypto::Bytes inner = key;
        if (algorithm->kind == KeyKind::Ec) {
            crypto::Bytes point = crypto::Curve::of(algorithm->set).public_of(key);
            inner = der(0x30, crypto::Bytes("\x02\x01\x01", 3) + der(0x04, key) +
                                  der(0xa1, der(0x03, crypto::Bytes(1, '\0') + point)));
        } else if (algorithm->kind != KeyKind::Rsa) {
            inner = der(0x04, key);
            if (!seed.empty()) inner = der(0x30, der(0x04, seed) + inner);
        }
        return der(0x30, crypto::Bytes("\x02\x01\x00", 3) + der_algorithm(*algorithm) + der(0x04, inner));
    }
};
struct KeyPairData {
    PublicKeyData pub;
    PrivateKeyData priv;
};

inline crypto::Bytes rsa_public(const crypto::RsaKey &k) { return der(0x30, der_integer(k.n) + der_integer(k.e)); }
inline crypto::RsaKey read_rsa_public(const crypto::Bytes &in) {
    crypto::detail::Der d{in};
    enter_all(d);
    crypto::RsaKey k;
    k.n = read_integer(d);
    k.e = read_integer(d);
    if (d.p != in.size()) throw std::runtime_error("bad DER");
    return k;
}
inline crypto::RsaKey read_rsa_private(const crypto::Bytes &in) {
    crypto::detail::Der d{in};
    enter_all(d);
    if (d.take(0x02) != crypto::Bytes(1, '\0')) throw std::runtime_error("bad version");
    crypto::RsaKey k;
    for (crypto::Bytes *part : {&k.n, &k.e, &k.d, &k.p, &k.q, &k.dp, &k.dq, &k.qinv}) *part = read_integer(d);
    if (d.p != in.size()) throw std::runtime_error("bad DER");
    return k;
}

inline crypto::pqc::KeyPair expand(const KeyAlgorithm &a, const crypto::Bytes &seed) {
    if (a.kind == KeyKind::MlKem) return crypto::MlKem(a.set).generate(seed.substr(0, 32), seed.substr(32));
    return crypto::MlDsa(a.set).generate(seed);
}
inline std::size_t seed_size(const KeyAlgorithm &a) { return a.kind == KeyKind::MlKem ? 64 : 32; }

inline KeyPairData generate(const KeyAlgorithm &a, std::size_t rsa_bits) {
    if (a.kind == KeyKind::Rsa) {
        crypto::RsaKey k = crypto::Rsa::generate(rsa_bits);
        crypto::Bytes all = crypto::Bytes("\x02\x01\x00", 3);
        for (const crypto::Bytes *part : {&k.n, &k.e, &k.d, &k.p, &k.q, &k.dp, &k.dq, &k.qinv}) all += der_integer(*part);
        return {{&a, rsa_public(k)}, {&a, "", der(0x30, all)}};
    }
    if (a.kind == KeyKind::Ec) {
        crypto::Curve::Pair k = crypto::Curve::of(a.set).generate();
        return {{&a, std::move(k.public_key)}, {&a, "", std::move(k.private_key)}};
    }
    crypto::Bytes seed = crypto::random_bytes(seed_size(a));
    crypto::pqc::KeyPair k = expand(a, seed);
    return {{&a, std::move(k.public_key)}, {&a, std::move(seed), std::move(k.private_key)}};
}

// Whether the two are a pair.
inline bool matches(const PublicKeyData &pub, const PrivateKeyData &priv) {
    if (pub.algorithm != priv.algorithm) return false;
    switch (pub.algorithm->kind) {
    case KeyKind::MlDsa: return crypto::MlDsa::matches(pub.key, priv.key);
    case KeyKind::Rsa: return rsa_public(read_rsa_private(priv.key)) == pub.key;
    case KeyKind::Ec: return crypto::Curve::of(pub.algorithm->set).public_of(priv.key) == pub.key;
    case KeyKind::MlKem: break;
    }
    return false;
}

inline Panic bad_key(const String &why) { return Panic("InvalidKeySpecException: " + why); }

inline void check_rsa_size(const crypto::RsaKey &k) {
    std::size_t bits = crypto::big::bits(k.n);
    if (bits >= crypto::Rsa::min_bits && bits <= crypto::Rsa::max_bits) return;
    throw bad_key("RSA keys must have 2048 to 8192 bits, not " + rt::str(static_cast<Int>(bits)));
}

inline const KeyAlgorithm &read_algorithm(crypto::detail::Der &d) {
    crypto::Bytes id = d.take(0x30);
    for (const KeyAlgorithm &a : key_algorithms) {
        crypto::Bytes want = der_algorithm(a);
        if (want.substr(2) == id) return a;
    }
    throw std::runtime_error("unsupported algorithm");
}

inline PublicKeyData read_public_key(const crypto::Bytes &in, const AlgorithmName &want) {
    PublicKeyData k;
    try {
        crypto::detail::Der outer{in};
        crypto::Bytes body = outer.take(0x30);
        if (outer.p != in.size()) throw std::runtime_error("data after the key");
        crypto::detail::Der d{body};
        k.algorithm = &read_algorithm(d);
        crypto::Bytes bits = d.take(0x03);
        if (d.p != body.size() || bits.empty() || bits[0] != '\0') throw std::runtime_error("bad DER");
        k.key = bits.substr(1);
    } catch (const std::exception &e) {
        throw bad_key(String("Unable to decode the public key: ") + e.what());
    }
    if (!want.fits(*k.algorithm)) throw bad_key(String("Expected a key for ") + want.name + ", not " + k.algorithm->name);
    const int set = k.algorithm->set;
    bool ok = false;
    switch (k.algorithm->kind) {
    case KeyKind::MlKem: ok = crypto::MlKem(set).valid_public_key(k.key); break;
    case KeyKind::MlDsa: ok = k.key.size() == crypto::MlDsa(set).public_key_size(); break;
    case KeyKind::Ec: ok = crypto::Curve::of(set).valid_public(k.key); break;
    case KeyKind::Rsa:
        try {
            crypto::RsaKey rsa = read_rsa_public(k.key);
            check_rsa_size(rsa);
            ok = crypto::Rsa::valid_public(rsa);
        } catch (const Panic &) {
            throw;
        } catch (const std::exception &) { // ok is false
        }
        break;
    }
    if (!ok) throw bad_key(String("Invalid ") + k.algorithm->name + " public key");
    return k;
}

// An ECPrivateKey (RFC 5915), whose curve and public key are optional.
inline void read_ec_private(crypto::detail::Der &d, PrivateKeyData &k) {
    const crypto::Curve &curve = crypto::Curve::of(k.algorithm->set);
    enter_all(d);
    if (d.take(0x02) != crypto::Bytes(1, '\x01')) throw std::runtime_error("bad version");
    k.key = d.take(0x04);
    if (k.key.size() < curve.size()) k.key.insert(0, curve.size() - k.key.size(), '\0');
    if (!curve.valid_scalar(k.key)) throw std::runtime_error("the key is out of range");
    if (d.p < d.b.size() && d.tag() == 0xa0) {
        if (d.take(0xa0) != der(0x06, crypto::Bytes(k.algorithm->oid, k.algorithm->oid_size))) {
            throw std::runtime_error("two different curves");
        }
    }
    if (d.p < d.b.size() && d.tag() == 0xa1) {
        if (d.take(0xa1) != der(0x03, crypto::Bytes(1, '\0') + curve.public_of(k.key))) {
            throw std::runtime_error("the public key in it is another one's");
        }
    }
}

inline PrivateKeyData read_private_key(const crypto::Bytes &in, const AlgorithmName &want) {
    PrivateKeyData k;
    try {
        crypto::detail::Der outer{in};
        crypto::Bytes body = outer.take(0x30);
        if (outer.p != in.size()) throw std::runtime_error("data after the key");
        crypto::detail::Der d{body};
        crypto::Bytes version = d.take(0x02);
        if (version.size() != 1 || version[0] < 0 || version[0] > 1) throw std::runtime_error("bad version");
        k.algorithm = &read_algorithm(d);
        crypto::Bytes inner = d.take(0x04); // attributes and the public key may follow
        crypto::detail::Der i{inner};
        if (k.algorithm->kind == KeyKind::Rsa) {
            crypto::RsaKey rsa = read_rsa_private(inner);
            check_rsa_size(rsa);
            if (!crypto::Rsa::valid_private(rsa)) throw std::runtime_error("the numbers do not belong together");
            k.key = inner;
            i.p = inner.size();
        } else if (k.algorithm->kind == KeyKind::Ec) {
            read_ec_private(i, k);
        } else if (i.tag() == 0x80) {
            k.seed = i.take(0x80);
        } else if (i.tag() == 0x04) {
            k.key = i.take(0x04);
        } else {
            enter_all(i);
            k.seed = i.take(0x04);
            k.key = i.take(0x04);
        }
        if (i.p != inner.size()) throw std::runtime_error("bad DER");
    } catch (const Panic &) {
        throw;
    } catch (const std::exception &e) {
        throw bad_key(String("Unable to decode the private key: ") + e.what());
    }
    const KeyAlgorithm &a = *k.algorithm;
    if (!want.fits(a)) throw bad_key(String("Expected a key for ") + want.name + ", not " + a.name);
    if (a.kind == KeyKind::Rsa || a.kind == KeyKind::Ec) return k;
    Panic wrong = bad_key(String("Invalid ") + a.name + " private key");
    if (!k.seed.empty()) {
        if (k.seed.size() != seed_size(a)) throw wrong;
        crypto::Bytes expanded = expand(a, k.seed).private_key;
        if (!k.key.empty() && crypto::pqc::differ(expanded, k.key)) throw wrong;
        k.key = expanded;
    }
    if (!(a.kind == KeyKind::MlKem ? crypto::MlKem(a.set).valid_private_key(k.key) : crypto::MlDsa(a.set).valid_private_key(k.key))) throw wrong;
    return k;
}

// ---- Signature schemes ------------------------------------------------------

enum class Form { Der, Fixed, Pkcs1, Pss }; // of ECDSA's two numbers; RSA's padding
struct Scheme {
    KeyKind kind = KeyKind::MlDsa;
    int hash = 0;
    Form form = Form::Der;
};
struct NamedScheme {
    const char *upper, *name; // Java's
    Scheme scheme;
};
inline constexpr NamedScheme schemes[] = {
    {"SHA256WITHRSA", "SHA256withRSA", {KeyKind::Rsa, 256, Form::Pkcs1}},
    {"SHA384WITHRSA", "SHA384withRSA", {KeyKind::Rsa, 384, Form::Pkcs1}},
    {"SHA512WITHRSA", "SHA512withRSA", {KeyKind::Rsa, 512, Form::Pkcs1}},
    {"SHA256WITHECDSA", "SHA256withECDSA", {KeyKind::Ec, 256, Form::Der}},
    {"SHA384WITHECDSA", "SHA384withECDSA", {KeyKind::Ec, 384, Form::Der}},
    {"SHA512WITHECDSA", "SHA512withECDSA", {KeyKind::Ec, 512, Form::Der}},
    {"SHA256WITHECDSAINP1363FORMAT", "SHA256withECDSAinP1363Format", {KeyKind::Ec, 256, Form::Fixed}},
    {"SHA384WITHECDSAINP1363FORMAT", "SHA384withECDSAinP1363Format", {KeyKind::Ec, 384, Form::Fixed}},
    {"SHA512WITHECDSAINP1363FORMAT", "SHA512withECDSAinP1363Format", {KeyKind::Ec, 512, Form::Fixed}},
};

inline crypto::Bytes ecdsa_der(const crypto::Bytes &fixed) {
    std::size_t n = fixed.size() / 2;
    return der(0x30, der_integer(fixed.substr(0, n)) + der_integer(fixed.substr(n)));
}
inline bool ecdsa_fixed(const crypto::Bytes &in, std::size_t size, crypto::Bytes &out) {
    try {
        crypto::detail::Der d{in};
        enter_all(d);
        crypto::Bytes r = read_integer(d), s = read_integer(d);
        if (r.size() > size || s.size() > size) return false;
        out = crypto::Bytes(size - r.size(), '\0') + r + crypto::Bytes(size - s.size(), '\0') + s;
        return ecdsa_der(out) == in; // no other encoding of the same numbers
    } catch (const std::exception &) {
        return false;
    }
}

// The key must be of the scheme's kind.
inline crypto::Bytes sign(const PrivateKeyData &k, const Scheme &s, const crypto::Bytes &text) {
    if (k.algorithm->kind == KeyKind::Rsa) {
        crypto::RsaKey rsa = read_rsa_private(k.key);
        return s.form == Form::Pss ? crypto::Rsa::sign_pss(rsa, s.hash, text) : crypto::Rsa::sign_pkcs1(rsa, s.hash, text);
    }
    if (k.algorithm->kind == KeyKind::Ec) {
        crypto::Bytes fixed = crypto::Curve::of(k.algorithm->set).sign(k.key, s.hash, text);
        return s.form == Form::Der ? ecdsa_der(fixed) : fixed;
    }
    return crypto::MlDsa(k.algorithm->set).sign(k.key, text);
}
inline bool verify(const PublicKeyData &k, const Scheme &s, const crypto::Bytes &text, const crypto::Bytes &signature) {
    if (k.algorithm->kind == KeyKind::Rsa) {
        crypto::RsaKey rsa = read_rsa_public(k.key);
        return s.form == Form::Pss ? crypto::Rsa::verify_pss(rsa, s.hash, text, signature)
                                   : crypto::Rsa::verify_pkcs1(rsa, s.hash, text, signature);
    }
    if (k.algorithm->kind == KeyKind::Ec) {
        const crypto::Curve &curve = crypto::Curve::of(k.algorithm->set);
        crypto::Bytes fixed = signature;
        if (s.form == Form::Der && !ecdsa_fixed(signature, curve.size(), fixed)) return false;
        return curve.verify(k.key, s.hash, text, fixed);
    }
    return crypto::MlDsa(k.algorithm->set).verify(k.key, text, signature);
}

} // namespace detail

// toString(), hashCode() and equals() of the values below.
#define COIL_KEY_VALUE(Self)                                                                                   \
    Nullable<String> toString() { return coil_str(); }                                                         \
    Nullable<Int> hashCode() { return coil_hash(); }                                                           \
    Nullable<Boolean> equals(const Nullable<Self> &o) { return !o.is_null() && coil_eq(o.unchecked()); }
#define COIL_KEY_IDENTITY(Self, text)                                                                          \
    String coil_str() const { return text; }                                                                   \
    bool coil_eq(const Self &o) const { return identity() == o.identity(); }                                   \
    Int coil_hash() const { return static_cast<Int>(identity()); }                                             \
    COIL_KEY_VALUE(Self)

// ---- Keys -----------------------------------------------------------------

class NamedParameterSpec : public Object {
public:
    static constexpr bool coil_handle = true; // copies are the same constant
    static constexpr const char *coil_qualified = "coil.security.NamedParameterSpec";
    static Nullable<NamedParameterSpec> ML_DSA_44, ML_DSA_65, ML_DSA_87, ML_KEM_512, ML_KEM_768, ML_KEM_1024;
    NamedParameterSpec() = default;
    explicit NamedParameterSpec(const detail::KeyAlgorithm &a) : a_(&a) {}

    Nullable<String> getName() { return String(a_->name); }

    const detail::KeyAlgorithm &algorithm() const { return *a_; }
    String coil_str() const { return a_->name; }
    bool coil_eq(const NamedParameterSpec &o) const { return a_ == o.a_; }
    Int coil_hash() const { return rt::jhash(String(a_->name)); }
    COIL_KEY_VALUE(NamedParameterSpec)

private:
    const detail::KeyAlgorithm *a_ = &detail::key_algorithms[1];
};
inline Nullable<NamedParameterSpec> NamedParameterSpec::ML_DSA_44{NamedParameterSpec(detail::key_algorithms[0])};
inline Nullable<NamedParameterSpec> NamedParameterSpec::ML_DSA_65{NamedParameterSpec(detail::key_algorithms[1])};
inline Nullable<NamedParameterSpec> NamedParameterSpec::ML_DSA_87{NamedParameterSpec(detail::key_algorithms[2])};
inline Nullable<NamedParameterSpec> NamedParameterSpec::ML_KEM_512{NamedParameterSpec(detail::key_algorithms[3])};
inline Nullable<NamedParameterSpec> NamedParameterSpec::ML_KEM_768{NamedParameterSpec(detail::key_algorithms[4])};
inline Nullable<NamedParameterSpec> NamedParameterSpec::ML_KEM_1024{NamedParameterSpec(detail::key_algorithms[5])};

// A curve by its name: secp256r1, secp384r1 or secp521r1.
class ECGenParameterSpec : public Object {
public:
    static constexpr const char *coil_qualified = "coil.security.ECGenParameterSpec";
    ECGenParameterSpec() = default;
    explicit ECGenParameterSpec(const Nullable<String> &name) : name_(rt::need(name, "name is null")) {}
    Nullable<String> getName() const { return name_; }

    const String &name() const { return name_; }
    String coil_str() const { return name_; }
    bool coil_eq(const ECGenParameterSpec &o) const { return name_ == o.name_; }
    Int coil_hash() const { return rt::jhash(name_); }
    COIL_KEY_VALUE(ECGenParameterSpec)

private:
    String name_;
};

// An RSA key has none.
inline Nullable<NamedParameterSpec> params_of(const detail::KeyAlgorithm &a) {
    if (a.kind == detail::KeyKind::Rsa) return null;
    return NamedParameterSpec(a);
}

class PublicKey : public Object {
public:
    static constexpr const char *coil_qualified = "coil.security.PublicKey";
    PublicKey() = default;
    explicit PublicKey(detail::PublicKeyData d) : d_(std::move(d)) {}

    Nullable<String> getAlgorithm() const { return String(d_.algorithm->family); }
    Nullable<NamedParameterSpec> getParams() const { return params_of(*d_.algorithm); }
    Nullable<String> getFormat() const { return String("X.509"); }
    Nullable<String> getEncoded() const { return crypto::base64(d_.encoded()); }

    const detail::PublicKeyData &data() const { return d_; }
    String coil_str() const { return String(d_.algorithm->name) + " public key"; }
    bool coil_eq(const PublicKey &o) const { return d_.algorithm == o.d_.algorithm && d_.key == o.d_.key; }
    Int coil_hash() const { return rt::jhash(crypto::hex(d_.key)); }
    COIL_KEY_VALUE(PublicKey)

private:
    detail::PublicKeyData d_;
};

// Its toString() doesn't tell the key, so it can't end up in a log.
class PrivateKey : public Object {
public:
    static constexpr const char *coil_qualified = "coil.security.PrivateKey";
    PrivateKey() = default;
    explicit PrivateKey(detail::PrivateKeyData d) : d_(std::move(d)) {}

    Nullable<String> getAlgorithm() const { return String(d_.algorithm->family); }
    Nullable<NamedParameterSpec> getParams() const { return params_of(*d_.algorithm); }
    Nullable<String> getFormat() const { return String("PKCS#8"); }
    Nullable<String> getEncoded() const { return crypto::base64(d_.encoded()); }

    const detail::PrivateKeyData &data() const { return d_; }
    String coil_str() const { return String(d_.algorithm->name) + " private key"; }
    bool coil_eq(const PrivateKey &o) const {
        return d_.algorithm == o.d_.algorithm && !crypto::pqc::differ(d_.key, o.d_.key);
    }
    Int coil_hash() const { return rt::jhash(crypto::hex(crypto::sha256(d_.key))); }
    COIL_KEY_VALUE(PrivateKey)

private:
    detail::PrivateKeyData d_;
};

// The secret that a KEM agrees on.
class SecretKey : public Object {
public:
    static constexpr const char *coil_qualified = "coil.security.SecretKey";
    SecretKey() = default;
    explicit SecretKey(crypto::Bytes key) : key_(std::move(key)) {}

    Nullable<String> getAlgorithm() const { return String("Generic"); }
    Nullable<String> getFormat() const { return String("RAW"); }
    Nullable<String> getEncoded() const { return crypto::base64(key_); }

    String coil_str() const { return "secret key"; }
    bool coil_eq(const SecretKey &o) const { return !crypto::pqc::differ(key_, o.key_); }
    Int coil_hash() const { return rt::jhash(crypto::hex(crypto::sha256(key_))); }
    COIL_KEY_VALUE(SecretKey)

private:
    crypto::Bytes key_;
};

class KeyPair : public Object {
public:
    static constexpr const char *coil_qualified = "coil.security.KeyPair";
    KeyPair() = default;
    KeyPair(Nullable<PublicKey> pub, Nullable<PrivateKey> priv) : pub_(std::move(pub)), priv_(std::move(priv)) {}

    Nullable<PublicKey> getPublic() const { return pub_; }
    Nullable<PrivateKey> getPrivate() const { return priv_; }

    String coil_str() const { return "KeyPair[" + rt::str(pub_) + ", " + rt::str(priv_) + "]"; }
    bool coil_eq(const KeyPair &o) const { return rt::jeq(pub_, o.pub_) && rt::jeq(priv_, o.priv_); }
    Int coil_hash() const { return pub_.is_null() ? 0 : pub_.unchecked().coil_hash(); }
    COIL_KEY_VALUE(KeyPair)

private:
    Nullable<PublicKey> pub_;
    Nullable<PrivateKey> priv_;
};

class KeyPairGenerator : public Object {
public:
    static constexpr const char *coil_qualified = "coil.security.KeyPairGenerator";
    KeyPairGenerator() = default;

    static Nullable<KeyPairGenerator> getInstance(const Nullable<String> &algorithm) {
        const String &name = rt::need(algorithm, "null algorithm name");
        KeyPairGenerator g;
        if (!detail::AlgorithmName::find(name, g.name_)) throw detail::no_algorithm(name, "KeyPairGenerator");
        g.chosen_ = &g.name_.chosen();
        return g;
    }
    Nullable<String> getAlgorithm() const { return String(name_.name); }
    void initialize(const Nullable<NamedParameterSpec> &params) {
        const detail::KeyAlgorithm &a = rt::need(params, "params is null").algorithm();
        if (!name_.fits(a)) {
            throw Panic(String("InvalidAlgorithmParameterException: ") + a.name + " is not a parameter set of " + name_.name);
        }
        chosen_ = &a;
    }
    void initialize(const Nullable<ECGenParameterSpec> &params) {
        const String &name = rt::need(params, "params is null").name();
        for (const detail::KeyAlgorithm &a : detail::key_algorithms) {
            if (a.kind != detail::KeyKind::Ec || name != a.name || !name_.fits(a)) continue;
            chosen_ = &a;
            return;
        }
        throw Panic("InvalidAlgorithmParameterException: " + name + " is not a curve of " + name_.name);
    }
    // The bits of an RSA key, or 256, 384 or 521 for a curve.
    void initialize(const Nullable<Int> &size) {
        Int n = rt::need(size, "keysize is null");
        if (name_.kind == detail::KeyKind::Rsa) {
            if (n >= 2048 && n <= 8192 && n % 64 == 0) {
                bits_ = static_cast<std::size_t>(n);
                return;
            }
            throw Panic("InvalidParameterException: RSA keys must have 2048 to 8192 bits, a multiple of 64");
        }
        for (const detail::KeyAlgorithm &a : detail::key_algorithms) {
            if (a.kind != detail::KeyKind::Ec || n != a.set || !name_.fits(a)) continue;
            chosen_ = &a;
            return;
        }
        throw Panic(String("InvalidParameterException: ") + name_.name + " has no key size " + rt::str(n));
    }
    Nullable<KeyPair> generateKeyPair() const {
        detail::KeyPairData k = detail::generate(*chosen_, bits_);
        return KeyPair(PublicKey(std::move(k.pub)), PrivateKey(std::move(k.priv)));
    }

    COIL_KEY_IDENTITY(KeyPairGenerator, String("KeyPairGenerator[") + name_.name + "]")

private:
    detail::AlgorithmName name_;
    const detail::KeyAlgorithm *chosen_ = &detail::key_algorithms[1];
    std::size_t bits_ = 3072; // Java's default for RSA
};

// Encoded keys: Base64, or the text of a PEM file.
class X509EncodedKeySpec : public Object {
public:
    static constexpr const char *coil_qualified = "coil.security.X509EncodedKeySpec";
    X509EncodedKeySpec() = default;
    explicit X509EncodedKeySpec(const Nullable<String> &key)
        : der_(detail::key_text(rt::need(key, "encodedKey must not be null"))) {}
    Nullable<String> getEncoded() const { return crypto::base64(der_); }
    Nullable<String> getFormat() const { return String("X.509"); }
    const crypto::Bytes &der() const { return der_; }
    COIL_KEY_IDENTITY(X509EncodedKeySpec, "X509EncodedKeySpec")

private:
    crypto::Bytes der_;
};
class PKCS8EncodedKeySpec : public Object {
public:
    static constexpr const char *coil_qualified = "coil.security.PKCS8EncodedKeySpec";
    PKCS8EncodedKeySpec() = default;
    explicit PKCS8EncodedKeySpec(const Nullable<String> &key)
        : der_(detail::key_text(rt::need(key, "encodedKey must not be null"))) {}
    Nullable<String> getEncoded() const { return crypto::base64(der_); }
    Nullable<String> getFormat() const { return String("PKCS#8"); }
    const crypto::Bytes &der() const { return der_; }
    COIL_KEY_IDENTITY(PKCS8EncodedKeySpec, "PKCS8EncodedKeySpec")

private:
    crypto::Bytes der_;
};

class KeyFactory : public Object {
public:
    static constexpr const char *coil_qualified = "coil.security.KeyFactory";
    KeyFactory() = default;

    static Nullable<KeyFactory> getInstance(const Nullable<String> &algorithm) {
        const String &name = rt::need(algorithm, "null algorithm name");
        KeyFactory f;
        if (!detail::AlgorithmName::find(name, f.name_)) throw detail::no_algorithm(name, "KeyFactory");
        return f;
    }
    Nullable<String> getAlgorithm() const { return String(name_.name); }
    Nullable<PublicKey> generatePublic(const Nullable<X509EncodedKeySpec> &spec) const {
        return PublicKey(detail::read_public_key(rt::need(spec, "keySpec is null").der(), name_));
    }
    Nullable<PrivateKey> generatePrivate(const Nullable<PKCS8EncodedKeySpec> &spec) const {
        return PrivateKey(detail::read_private_key(rt::need(spec, "keySpec is null").der(), name_));
    }

    COIL_KEY_IDENTITY(KeyFactory, String("KeyFactory[") + name_.name + "]")

private:
    detail::AlgorithmName name_;
};

// ---- Signatures -----------------------------------------------------------

class Signature : public Object {
public:
    static constexpr const char *coil_qualified = "coil.security.Signature";
    Signature() = default;

    static Nullable<Signature> getInstance(const Nullable<String> &algorithm) {
        const String &name = rt::need(algorithm, "null algorithm name");
        Signature s;
        for (const detail::NamedScheme &n : detail::schemes) {
            if (!detail::same_name(name, n.upper)) continue;
            detail::AlgorithmName::find(n.scheme.kind == detail::KeyKind::Rsa ? "RSA" : "EC", s.name_);
            s.name_.name = n.name;
            s.scheme_ = n.scheme;
            return s;
        }
        if (!detail::AlgorithmName::find(name, s.name_) || s.name_.kind != detail::KeyKind::MlDsa) {
            throw detail::no_algorithm(name, "Signature");
        }
        return s;
    }
    Nullable<String> getAlgorithm() const { return String(name_.name); }

    void initSign(const Nullable<PrivateKey> &key) {
        const PrivateKey &k = needed(key);
        check(*k.data().algorithm);
        private_ = k;
        public_ = null;
        data_.clear();
    }
    void initVerify(const Nullable<PublicKey> &key) {
        const PublicKey &k = needed(key);
        check(*k.data().algorithm);
        public_ = k;
        private_ = null;
        data_.clear();
    }
    void update(const Nullable<String> &text) {
        const String &t = rt::need(text, "data is null");
        if (private_.is_null() && public_.is_null()) {
            throw Panic("SignatureException: object not initialized for signature or verification");
        }
        data_ += t;
    }
    // Both start over, for the next text with the same key.
    Nullable<String> sign() {
        if (private_.is_null()) throw Panic("SignatureException: object not initialized for signing");
        crypto::Bytes text;
        std::swap(text, data_);
        try {
            return crypto::base64(detail::sign(private_.unchecked().data(), scheme_, text));
        } catch (const std::runtime_error &e) {
            throw Panic(String("SignatureException: ") + e.what());
        }
    }
    // False for whatever isn't this key's signature, Base64 or not.
    Nullable<Boolean> verify(const Nullable<String> &signature) {
        const String &s = rt::need(signature, "signature is null");
        if (public_.is_null()) throw Panic("SignatureException: object not initialized for verification");
        crypto::Bytes text, sig;
        std::swap(text, data_);
        return detail::from_base64(s, sig) && detail::verify(public_.unchecked().data(), scheme_, text, sig);
    }

    COIL_KEY_IDENTITY(Signature, String("Signature object: ") + name_.name)

private:
    template <class K>
    static const K &needed(const Nullable<K> &key) {
        if (key.is_null()) throw Panic("InvalidKeyException: Key must not be null");
        return key.unchecked();
    }
    void check(const detail::KeyAlgorithm &a) const {
        if (!name_.fits(a)) throw Panic(String("InvalidKeyException: ") + a.name + " key cannot be used with " + name_.name);
    }

    detail::AlgorithmName name_;
    detail::Scheme scheme_;
    Nullable<PrivateKey> private_;
    Nullable<PublicKey> public_;
    crypto::Bytes data_;
};

// ---- Key encapsulation ----------------------------------------------------

class KEMEncapsulated : public Object {
public:
    static constexpr const char *coil_qualified = "coil.security.KEM.Encapsulated";
    KEMEncapsulated() = default;
    explicit KEMEncapsulated(crypto::MlKem::Encapsulated e) : e_(std::move(e)) {}
    Nullable<SecretKey> key() const { return SecretKey(e_.secret); }
    Nullable<String> encapsulation() const { return crypto::base64(e_.ciphertext); }
    COIL_KEY_IDENTITY(KEMEncapsulated, "KEM.Encapsulated")

private:
    crypto::MlKem::Encapsulated e_;
};

class KEMEncapsulator : public Object {
public:
    static constexpr const char *coil_qualified = "coil.security.KEM.Encapsulator";
    KEMEncapsulator() = default;
    explicit KEMEncapsulator(PublicKey k) : key_(std::move(k)) {}
    Nullable<KEMEncapsulated> encapsulate() const {
        return KEMEncapsulated(crypto::MlKem(key_.data().algorithm->set).encapsulate(key_.data().key));
    }
    COIL_KEY_IDENTITY(KEMEncapsulator, "KEM.Encapsulator")

private:
    PublicKey key_;
};

class KEMDecapsulator : public Object {
public:
    static constexpr const char *coil_qualified = "coil.security.KEM.Decapsulator";
    KEMDecapsulator() = default;
    explicit KEMDecapsulator(PrivateKey k) : key_(std::move(k)) {}
    Nullable<SecretKey> decapsulate(const Nullable<String> &encapsulation) const {
        const String &s = rt::need(encapsulation, "encapsulation is null");
        crypto::MlKem kem(key_.data().algorithm->set);
        crypto::Bytes c;
        if (!detail::from_base64(s, c) || c.size() != kem.ciphertext_size()) {
            throw Panic("DecapsulateException: Invalid key encapsulation message");
        }
        return SecretKey(kem.decapsulate(key_.data().key, c));
    }
    COIL_KEY_IDENTITY(KEMDecapsulator, "KEM.Decapsulator")

private:
    PrivateKey key_;
};

class KEM : public Object {
public:
    static constexpr const char *coil_qualified = "coil.security.KEM";
    KEM() = default;

    static Nullable<KEM> getInstance(const Nullable<String> &algorithm) {
        const String &name = rt::need(algorithm, "null algorithm name");
        KEM k;
        if (!detail::AlgorithmName::find(name, k.name_) || k.name_.kind != detail::KeyKind::MlKem) throw detail::no_algorithm(name, "KEM");
        return k;
    }
    Nullable<String> getAlgorithm() const { return String(name_.name); }
    Nullable<KEMEncapsulator> newEncapsulator(const Nullable<PublicKey> &key) const {
        return KEMEncapsulator(checked(key));
    }
    Nullable<KEMDecapsulator> newDecapsulator(const Nullable<PrivateKey> &key) const {
        return KEMDecapsulator(checked(key));
    }
    COIL_KEY_IDENTITY(KEM, String("KEM[") + name_.name + "]")

private:
    template <class K>
    const K &checked(const Nullable<K> &key) const {
        if (key.is_null()) throw Panic("InvalidKeyException: Key must not be null");
        const detail::KeyAlgorithm &a = *key.unchecked().data().algorithm;
        if (!name_.fits(a)) throw Panic(String("InvalidKeyException: ") + a.name + " key cannot be used with " + name_.name);
        return key.unchecked();
    }
    detail::AlgorithmName name_;
};

} // namespace security
} // namespace coil
