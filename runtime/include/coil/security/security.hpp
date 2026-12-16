// coil.security: hashes (commons-codec's DigestUtils and HmacUtils), password
// encoders and text encryptors (Spring Security's), Base64, Hex and
// SecureRandom. JWTs are in <coil/security/jwt.hpp>.
// Included at the end of <coil/runtime.hpp>.
//
// Strings are hashed and encoded as their UTF-8 octets.
#pragma once

#include <coil/runtime.hpp>
#include <coil/security/aes.hpp>
#include <coil/security/bcrypt.hpp>
#include <coil/security/crypto.hpp>
#include <coil/security/kdf.hpp>

#include <cctype>
#include <cstdio>
#include <vector>

namespace coil {
namespace security {

namespace detail {

inline Panic invalid(const String &message) { return Panic("IllegalArgumentException: " + message); }

// Takes the same time wherever the texts differ.
inline bool same_text(const String &a, const String &b) {
    if (a.size() != b.size()) return false;
    unsigned char diff = 0;
    for (std::size_t i = 0; i < a.size(); ++i) diff = static_cast<unsigned char>(diff | (a[i] ^ b[i]));
    return diff == 0;
}

// What decoding gives becomes a String, so it has to be UTF-8.
inline String utf8_text(String s, const char *what) {
    auto at = [&](std::size_t k) { return k < s.size() ? static_cast<unsigned char>(s[k]) : 0; };
    for (std::size_t i = 0, n = 0; i < s.size(); i += n) {
        int c = at(i), d = at(i + 1);
        n = c < 0x80 ? 1 : c < 0xC2 ? 0 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : c < 0xF5 ? 4 : 0;
        bool ok = n > 0;
        for (std::size_t k = 1; k < n; ++k) ok = ok && (at(i + k) & 0xC0) == 0x80;
        if ((c == 0xE0 && d < 0xA0) || (c == 0xED && d > 0x9F) || (c == 0xF0 && d < 0x90) || (c == 0xF4 && d > 0x8F)) {
            ok = false; // overlong, a surrogate, or past U+10FFFF
        }
        if (!ok) throw invalid(String(what) + " does not decode to text");
    }
    return s;
}

} // namespace detail

// ---- Hashes -------------------------------------------------------------------

class DigestUtils {
public:
    static Nullable<String> md5Hex(const Nullable<String> &s) { return hex(crypto::md5, s); }
    static Nullable<String> sha1Hex(const Nullable<String> &s) { return hex(crypto::sha1, s); }
    static Nullable<String> sha224Hex(const Nullable<String> &s) { return hex(crypto::sha224, s); }
    static Nullable<String> sha256Hex(const Nullable<String> &s) { return hex(crypto::sha256, s); }
    static Nullable<String> sha384Hex(const Nullable<String> &s) { return hex(crypto::sha384, s); }
    static Nullable<String> sha512Hex(const Nullable<String> &s) { return hex(crypto::sha512, s); }
    static Nullable<String> sha3_224Hex(const Nullable<String> &s) { return hex(crypto::sha3_224, s); }
    static Nullable<String> sha3_256Hex(const Nullable<String> &s) { return hex(crypto::sha3_256, s); }
    static Nullable<String> sha3_384Hex(const Nullable<String> &s) { return hex(crypto::sha3_384, s); }
    static Nullable<String> sha3_512Hex(const Nullable<String> &s) { return hex(crypto::sha3_512, s); }
    // MessageDigest.isEqual: compares hashes or tokens without telling, by the
    // time it takes, how much of them is right.
    static Nullable<Boolean> isEqual(const Nullable<String> &a, const Nullable<String> &b) {
        if (a.is_null() || b.is_null()) return a.is_null() && b.is_null();
        return detail::same_text(a.unchecked(), b.unchecked());
    }

private:
    static String hex(crypto::Hash hash, const Nullable<String> &s) {
        return crypto::hex(hash(rt::need(s, "the text to hash is null")));
    }
};

// Keyed hashes, such as the signatures of webhooks: the key comes first.
class HmacUtils {
    using S = const Nullable<String> &;

public:
    static Nullable<String> hmacMd5Hex(S k, S s) { return crypto::hex(mac(crypto::md5, 64, k, s)); }
    static Nullable<String> hmacSha1Hex(S k, S s) { return crypto::hex(mac(crypto::sha1, 64, k, s)); }
    static Nullable<String> hmacSha256Hex(S k, S s) { return crypto::hex(mac(crypto::sha256, 64, k, s)); }
    static Nullable<String> hmacSha384Hex(S k, S s) { return crypto::hex(mac(crypto::sha384, 128, k, s)); }
    static Nullable<String> hmacSha512Hex(S k, S s) { return crypto::hex(mac(crypto::sha512, 128, k, s)); }
    static Nullable<String> hmacSha256Base64(S k, S s) { return crypto::base64(mac(crypto::sha256, 64, k, s)); }
    static Nullable<String> hmacSha512Base64(S k, S s) { return crypto::base64(mac(crypto::sha512, 128, k, s)); }

private:
    static crypto::Bytes mac(crypto::Hash hash, std::size_t block, S key, S s) {
        const String &k = rt::need(key, "the key is null");
        if (k.empty()) throw detail::invalid("Empty key"); // as javax.crypto's SecretKeySpec
        return crypto::hmac(hash, block, k, rt::need(s, "the text to hash is null"));
    }
};

// ---- Encodings ----------------------------------------------------------------

class Base64 {
public:
    static Nullable<String> encode(const Nullable<String> &s) {
        return crypto::base64(rt::need(s, "Base64.encode() argument is null"));
    }
    static Nullable<String> decode(const Nullable<String> &s) {
        return decoded(rt::need(s, "Base64.decode() argument is null"), false);
    }
    // With "-" and "_", and no "=".
    static Nullable<String> encodeUrlSafe(const Nullable<String> &s) {
        return crypto::base64url(rt::need(s, "Base64.encodeUrlSafe() argument is null"));
    }
    static Nullable<String> decodeUrlSafe(const Nullable<String> &s) {
        return decoded(rt::need(s, "Base64.decodeUrlSafe() argument is null"), true);
    }

private:
    // Strict, as java.util.Base64's decoders: no other characters, and padding
    // only where it belongs.
    static String decoded(String s, bool url) {
        std::size_t full = s.size();
        while (!s.empty() && s.back() == '=' && full - s.size() < 2) s.pop_back();
        if ((full != s.size() && full % 4 != 0) || s.size() % 4 == 1) {
            throw detail::invalid("Input is not valid Base64: wrong length");
        }
        for (char &c : s) {
            bool digit = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
            if (digit || (!url && (c == '+' || c == '/'))) continue;
            if (!url || (c != '-' && c != '_')) throw detail::invalid("Input is not valid Base64: illegal character");
            c = c == '-' ? '+' : '/';
        }
        return detail::utf8_text(crypto::unbase64(s), "Base64 input");
    }
};

class Hex {
public:
    static Nullable<String> encode(const Nullable<String> &s) {
        return crypto::hex(rt::need(s, "Hex.encode() argument is null"));
    }
    static Nullable<String> decode(const Nullable<String> &s) {
        crypto::Bytes b;
        if (!crypto::unhex(rt::need(s, "Hex.decode() argument is null"), b)) {
            throw detail::invalid("Input is not valid hex");
        }
        return detail::utf8_text(std::move(b), "Hex input");
    }
};

// ---- Random ---------------------------------------------------------------------
// From the operating system, for what must not be guessed.

class SecureRandom {
public:
    // Any Int; with a bound, from 0 up to but not including it.
    static Nullable<Int> nextInt() { return static_cast<Int>(bits()); }
    static Nullable<Int> nextInt(const Nullable<Int> &bound) {
        Int b = rt::need(bound, "nextInt() bound is null");
        if (b <= 0) throw detail::invalid("bound must be positive");
        std::uint64_t n = static_cast<std::uint64_t>(b), v;
        std::uint64_t least = (0 - n) % n; // the first 2^64 mod n values would favour some results
        do v = bits();
        while (v < least);
        return static_cast<Int>(v % n);
    }
    // Text made from n random octets: 2n hex digits, or URL-safe Base64.
    static Nullable<String> nextHex(const Nullable<Int> &octets) { return crypto::hex(some(octets)); }
    static Nullable<String> nextToken(const Nullable<Int> &octets) { return crypto::base64url(some(octets)); }

private:
    static std::uint64_t bits() {
        std::uint64_t v = 0;
        for (char c : crypto::random_bytes(8)) v = (v << 8) | static_cast<unsigned char>(c);
        return v;
    }
    static crypto::Bytes some(const Nullable<Int> &octets) {
        Int n = rt::need(octets, "the number of octets is null");
        if (n < 1 || n > 1024 * 1024) throw detail::invalid("the number of octets must be from 1 to 1048576");
        return crypto::random_bytes(static_cast<std::size_t>(n));
    }
};

// ---- Library objects --------------------------------------------------------------

namespace detail {

// A library class that implements a library interface: an object with an
// identity, equal only to itself, as Java's are without equals().
template <class Iface, class Self>
class LibObject : public Iface, public Object {
public:
    Iface *coil_clone() const override { return new Self(static_cast<const Self &>(*this)); }
    const Object &coil_obj() const override { return *this; }
    const char *coil_class_name() const override { return Self::coil_name; }
    String coil_str() override { return String(Self::coil_name) + "@" + rt::hex(coil_hash()); }
    Int coil_hash() override { return static_cast<Int>(static_cast<std::uint32_t>(identity() * 0x9E3779B9u)); }
    bool coil_equals(const ObjView &o) override {
        return o.object() == static_cast<const void *>(static_cast<const Object *>(this));
    }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<Self> &o) { return rt::same(static_cast<Self &>(*this), o); }
};

// String.split("\\$"): trailing empty parts are dropped, as in Java.
inline std::vector<String> split(const String &s, char sep) {
    std::vector<String> parts;
    std::size_t start = 0;
    for (std::size_t i = 0; i <= s.size(); ++i) {
        if (i == s.size() || s[i] == sep) {
            parts.push_back(s.substr(start, i - start));
            start = i + 1;
        }
    }
    while (!parts.empty() && parts.back().empty()) parts.pop_back();
    return parts;
}

// Base64 as java.util.Base64's decoder: false for other characters.
inline bool unbase64(const String &s, crypto::Bytes &out) {
    for (char c : s) {
        bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '+' || c == '/' ||
                  c == '=';
        if (!ok) return false;
    }
    if (s.size() % 4 == 1) return false;
    out = crypto::unbase64(s);
    return true;
}

inline String base64_unpadded(const crypto::Bytes &b) {
    String s = crypto::base64(b);
    while (!s.empty() && s.back() == '=') s.pop_back();
    return s;
}

inline bool parse_int(const String &s, int base, std::uint64_t max, std::uint64_t &out) {
    if (s.empty() || s.size() > 20) return false;
    std::uint64_t v = 0;
    for (char c : s) {
        int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : 99;
        if (d >= base) return false;
        v = v * static_cast<std::uint64_t>(base) + static_cast<std::uint64_t>(d);
        if (v > max) return false;
    }
    out = v;
    return true;
}

} // namespace detail

// ---- Passwords --------------------------------------------------------------------

// Spring Security's PasswordEncoder. A project class can implement it too.
class PasswordEncoder : public virtual Poly {
public:
    virtual Nullable<String> encode(Nullable<String> rawPassword) = 0;
    virtual Nullable<Boolean> matches(Nullable<String> rawPassword, Nullable<String> encodedPassword) = 0;
    // Should the password be encoded again, for more security?
    virtual Nullable<Boolean> upgradeEncoding(Nullable<String>) { return false; }
    PasswordEncoder *coil_clone() const override = 0;
};

} // namespace security

template <>
struct is_poly<security::PasswordEncoder> : std::true_type {};

namespace security {

// What the encoders have in common. They hold settings only, so any number
// of threads can use one: sema.c relies on that.
template <class Self>
class Encoder : public detail::LibObject<PasswordEncoder, Self> {
protected:
    static const String &raw(const Nullable<String> &password) {
        if (password.is_null()) throw detail::invalid("rawPassword cannot be null");
        return password.unchecked();
    }
};

class BCryptPasswordEncoder : public Encoder<BCryptPasswordEncoder> {
public:
    static constexpr const char *coil_name = "coil.security.BCryptPasswordEncoder";
    BCryptPasswordEncoder() = default;
    explicit BCryptPasswordEncoder(const Nullable<Int> &strength) : strength_(rt::need(strength, "strength is null")) {
        if (strength_ < 4 || strength_ > 31) throw detail::invalid("Bad strength");
    }

    Nullable<String> encode(Nullable<String> password) override {
        const String &p = raw(password);
        if (p.size() > crypto::bcrypt_max_password) throw detail::invalid("password cannot be more than 72 bytes");
        return crypto::bcrypt(p, 'a', static_cast<int>(strength_), crypto::random_bytes(16));
    }
    Nullable<Boolean> matches(Nullable<String> password, Nullable<String> encoded) override {
        const String &p = raw(password);
        if (!looks_right(encoded)) return false;
        return detail::same_text(crypto::bcrypt_again(p, encoded.unchecked()), encoded.unchecked());
    }
    // Was it made with a lower strength than this encoder's?
    Nullable<Boolean> upgradeEncoding(Nullable<String> encoded) override {
        if (!looks_right(encoded)) return false;
        return crypto::bcrypt_cost(encoded.unchecked()) < strength_;
    }

private:
    static bool looks_right(const Nullable<String> &encoded) {
        static const Logger log(coil_name);
        if (encoded.is_null() || encoded.unchecked().empty()) {
            log.warn("Empty encoded password");
            return false;
        }
        if (crypto::is_bcrypt(encoded.unchecked())) return true;
        log.warn("Encoded password does not look like BCrypt");
        return false;
    }

    Int strength_ = 10;
};

// PBKDF2: the hex digits of the salt and then of the hash, as Spring
// Security's. The default is Spring Security 5.8's, with HMAC-SHA-256.
class Pbkdf2PasswordEncoder : public Encoder<Pbkdf2PasswordEncoder> {
public:
    static constexpr const char *coil_name = "coil.security.Pbkdf2PasswordEncoder";
    Pbkdf2PasswordEncoder() = default;
    explicit Pbkdf2PasswordEncoder(const Nullable<String> &secret) : secret_(rt::need(secret, "secret is null")) {}
    Pbkdf2PasswordEncoder(const Nullable<String> &secret, const Nullable<Int> &salt_length,
                          const Nullable<Int> &iterations)
        : secret_(rt::need(secret, "secret is null")), salt_length_(rt::need(salt_length, "saltLength is null")),
          iterations_(rt::need(iterations, "iterations is null")) {
        if (salt_length_ < 8 || salt_length_ > 1024) throw detail::invalid("saltLength must be from 8 to 1024");
        if (iterations_ < 1 || iterations_ > 2147483647) {
            throw detail::invalid("iterations must be from 1 to 2147483647");
        }
    }

    // HMAC-SHA-1, 8 octets of salt and 185000 iterations: "{pbkdf2}" in
    // createDelegatingPasswordEncoder().
    static Nullable<Pbkdf2PasswordEncoder> defaultsForSpringSecurity_v5_5() {
        Pbkdf2PasswordEncoder e;
        e.salt_length_ = 8;
        e.iterations_ = 185000;
        e.sha1_ = true;
        return e;
    }
    static Nullable<Pbkdf2PasswordEncoder> defaultsForSpringSecurity_v5_8() { return Pbkdf2PasswordEncoder(); }

    Nullable<String> encode(Nullable<String> password) override {
        return encoded(raw(password), crypto::random_bytes(static_cast<std::size_t>(salt_length_)));
    }
    Nullable<Boolean> matches(Nullable<String> password, Nullable<String> stored) override {
        const String &p = raw(password);
        crypto::Bytes b;
        std::size_t salt = static_cast<std::size_t>(salt_length_);
        if (stored.is_null() || !crypto::unhex(stored.unchecked(), b) || b.size() != salt + 32) return false;
        return detail::same_text(encoded(p, b.substr(0, salt)), crypto::hex(b));
    }

private:
    String encoded(const String &password, const crypto::Bytes &salt) const {
        auto iterations = static_cast<std::uint32_t>(iterations_);
        crypto::Bytes hash = sha1_ ? crypto::pbkdf2(crypto::sha1, 64, password, salt + secret_, iterations, 32)
                                   : crypto::pbkdf2_sha256(password, salt + secret_, iterations);
        return crypto::hex(salt + hash);
    }

    String secret_;
    Int salt_length_ = 16, iterations_ = 310000;
    bool sha1_ = false;
};

// scrypt: "$" + the parameters in hex + "$" + the salt + "$" + the hash, in
// Base64, as Spring Security's.
class SCryptPasswordEncoder : public Encoder<SCryptPasswordEncoder> {
public:
    static constexpr const char *coil_name = "coil.security.SCryptPasswordEncoder";
    SCryptPasswordEncoder() = default; // Spring Security 5.8's
    SCryptPasswordEncoder(const Nullable<Int> &cpu_cost, const Nullable<Int> &memory_cost,
                          const Nullable<Int> &parallelization, const Nullable<Int> &key_length,
                          const Nullable<Int> &salt_length) {
        set(rt::need(cpu_cost, "cpuCost is null"), rt::need(memory_cost, "memoryCost is null"),
            rt::need(parallelization, "parallelization is null"), rt::need(key_length, "keyLength is null"),
            rt::need(salt_length, "saltLength is null"));
    }

    // "{scrypt}" in createDelegatingPasswordEncoder().
    static Nullable<SCryptPasswordEncoder> defaultsForSpringSecurity_v4_1() {
        SCryptPasswordEncoder e;
        e.set(16384, 8, 1, 32, 64);
        return e;
    }
    static Nullable<SCryptPasswordEncoder> defaultsForSpringSecurity_v5_8() { return SCryptPasswordEncoder(); }

    Nullable<String> encode(Nullable<String> password) override {
        crypto::Bytes salt = crypto::random_bytes(static_cast<std::size_t>(salt_length_));
        crypto::Bytes hash = crypto::scrypt(raw(password), salt, static_cast<std::uint64_t>(cpu_cost_),
                                            static_cast<std::size_t>(memory_cost_),
                                            static_cast<std::size_t>(parallelization_),
                                            static_cast<std::size_t>(key_length_));
        int log2 = 0;
        while ((Int(1) << log2) < cpu_cost_) ++log2;
        Int params = (Int(log2) << 16) | (memory_cost_ << 8) | parallelization_;
        char hex[24];
        std::snprintf(hex, sizeof hex, "%llx", static_cast<unsigned long long>(params));
        return "$" + String(hex) + "$" + crypto::base64(salt) + "$" + crypto::base64(hash);
    }

    Nullable<Boolean> matches(Nullable<String> password, Nullable<String> encoded) override {
        static const Logger log(coil_name);
        const String &p = raw(password);
        if (encoded.is_null() || encoded.unchecked().size() < static_cast<std::size_t>(key_length_)) {
            log.warn("Empty encoded password");
            return false;
        }
        Stored s;
        if (!decode(encoded.unchecked(), s) || s.hash.empty()) return false;
        if ((std::uint64_t(128) * s.memory_cost << s.log2) > (std::uint64_t(1) << 31)) return false; // over 2 GiB
        crypto::Bytes again = crypto::scrypt(p, s.salt, std::uint64_t(1) << s.log2, s.memory_cost, s.parallelization,
                                             s.hash.size());
        return detail::same_text(again, s.hash);
    }

    // Was it made with lower costs than this encoder's?
    Nullable<Boolean> upgradeEncoding(Nullable<String> encoded) override {
        if (encoded.is_null() || encoded.unchecked().empty()) return false;
        Stored s;
        if (!decode(encoded.unchecked(), s)) {
            throw detail::invalid("Encoded password does not look like SCrypt: " + encoded.unchecked());
        }
        return (Int(1) << s.log2) < cpu_cost_ || Int(s.memory_cost) < memory_cost_ ||
               Int(s.parallelization) < parallelization_;
    }

private:
    struct Stored {
        unsigned log2 = 0;
        std::size_t memory_cost = 0, parallelization = 0;
        crypto::Bytes salt, hash;
    };

    static bool decode(const String &encoded, Stored &s) {
        std::vector<String> parts = detail::split(encoded, '$');
        std::uint64_t params;
        if (parts.size() != 4 || !parts[0].empty() || !detail::parse_int(parts[1], 16, 0xffffffffULL, params)) {
            return false;
        }
        s.log2 = static_cast<unsigned>(params >> 16 & 0xffff);
        s.memory_cost = params >> 8 & 0xff;
        s.parallelization = params & 0xff;
        if (s.log2 < 1 || s.log2 > 30 || s.memory_cost < 1 || s.parallelization < 1) return false;
        return detail::unbase64(parts[2], s.salt) && detail::unbase64(parts[3], s.hash);
    }

    void set(Int cpu, Int memory, Int parallel, Int key, Int salt) {
        if (cpu <= 1) throw detail::invalid("Cpu cost parameter must be > 1.");
        if (cpu > (Int(1) << 30) || (cpu & (cpu - 1)) != 0) {
            throw detail::invalid("Cpu cost parameter must be a power of 2, up to 1073741824");
        }
        if (memory < 1 || memory > 255) throw detail::invalid("Memory cost must be from 1 to 255");
        if (parallel < 1 || parallel > 255) throw detail::invalid("Parallelisation parameter p must be from 1 to 255");
        if (key < 1 || key > 1024) throw detail::invalid("Key length must be from 1 to 1024");
        if (salt < 1 || salt > 1024) throw detail::invalid("Salt length must be from 1 to 1024");
        cpu_cost_ = cpu, memory_cost_ = memory, parallelization_ = parallel, key_length_ = key, salt_length_ = salt;
    }

    Int cpu_cost_ = 65536, memory_cost_ = 8, parallelization_ = 1, key_length_ = 32, salt_length_ = 16;
};

// Argon2id, in the PHC format that Spring Security, libsodium and PHP write:
// $argon2id$v=19$m=16384,t=2,p=1$<salt>$<hash>. It checks argon2i and argon2d
// hashes too.
class Argon2PasswordEncoder : public Encoder<Argon2PasswordEncoder> {
public:
    static constexpr const char *coil_name = "coil.security.Argon2PasswordEncoder";
    Argon2PasswordEncoder() = default; // Spring Security 5.8's
    Argon2PasswordEncoder(const Nullable<Int> &salt_length, const Nullable<Int> &hash_length,
                          const Nullable<Int> &parallelism, const Nullable<Int> &memory,
                          const Nullable<Int> &iterations) {
        set(rt::need(salt_length, "saltLength is null"), rt::need(hash_length, "hashLength is null"),
            rt::need(parallelism, "parallelism is null"), rt::need(memory, "memory is null"),
            rt::need(iterations, "iterations is null"));
    }

    // "{argon2}" in createDelegatingPasswordEncoder().
    static Nullable<Argon2PasswordEncoder> defaultsForSpringSecurity_v5_2() {
        Argon2PasswordEncoder e;
        e.set(16, 32, 1, 1 << 12, 3);
        return e;
    }
    static Nullable<Argon2PasswordEncoder> defaultsForSpringSecurity_v5_8() { return Argon2PasswordEncoder(); }

    Nullable<String> encode(Nullable<String> password) override {
        crypto::Bytes salt = crypto::random_bytes(static_cast<std::size_t>(salt_length_));
        crypto::Bytes hash = crypto::argon2(crypto::Argon2Type::id, 0x13, raw(password), salt,
                                            static_cast<std::uint32_t>(memory_), static_cast<std::uint32_t>(iterations_),
                                            static_cast<std::uint32_t>(parallelism_),
                                            static_cast<std::uint32_t>(hash_length_));
        return "$argon2id$v=19$m=" + rt::str(memory_) + ",t=" + rt::str(iterations_) + ",p=" + rt::str(parallelism_) +
               "$" + detail::base64_unpadded(salt) + "$" + detail::base64_unpadded(hash);
    }

    Nullable<Boolean> matches(Nullable<String> password, Nullable<String> encoded) override {
        static const Logger log(coil_name);
        const String &p = raw(password);
        if (encoded.is_null()) {
            log.warn("password hash is null");
            return false;
        }
        Stored s;
        if (!decode(encoded.unchecked(), s)) {
            log.warn("Malformed password hash");
            return false;
        }
        crypto::Bytes again = crypto::argon2(s.type, s.version, p, s.salt, s.memory, s.iterations, s.parallelism,
                                             static_cast<std::uint32_t>(s.hash.size()));
        return detail::same_text(again, s.hash);
    }

    // Was it made with less memory or fewer iterations than this encoder's?
    Nullable<Boolean> upgradeEncoding(Nullable<String> encoded) override {
        static const Logger log(coil_name);
        if (encoded.is_null() || encoded.unchecked().empty()) {
            log.warn("password hash is null");
            return false;
        }
        Stored s;
        if (!decode(encoded.unchecked(), s)) throw detail::invalid("Invalid encoded Argon2-hash");
        return Int(s.memory) < memory_ || Int(s.iterations) < iterations_;
    }

private:
    struct Stored {
        crypto::Argon2Type type = crypto::Argon2Type::id;
        std::uint32_t version = 0x10, memory = 0, iterations = 0, parallelism = 0;
        crypto::Bytes salt, hash;
    };

    static bool decode(const String &encoded, Stored &s) {
        std::vector<String> parts = detail::split(encoded, '$');
        std::size_t at = 1;
        if (parts.size() < 5 || !parts[0].empty()) return false;
        const String &type = parts[at++];
        if (type == "argon2d") s.type = crypto::Argon2Type::d;
        else if (type == "argon2i") s.type = crypto::Argon2Type::i;
        else if (type == "argon2id") s.type = crypto::Argon2Type::id;
        else return false;
        std::uint64_t v;
        if (parts[at].rfind("v=", 0) == 0) {
            if (!detail::parse_int(parts[at++].substr(2), 10, 0xff, v) || (v != 0x10 && v != 0x13)) return false;
            s.version = static_cast<std::uint32_t>(v);
        }
        if (parts.size() != at + 3) return false;
        std::vector<String> costs = detail::split(parts[at++], ',');
        std::uint64_t m, t, p;
        if (costs.size() != 3 || costs[0].rfind("m=", 0) != 0 || costs[1].rfind("t=", 0) != 0 ||
            costs[2].rfind("p=", 0) != 0 || !detail::parse_int(costs[0].substr(2), 10, 1 << 22, m) ||
            !detail::parse_int(costs[1].substr(2), 10, 1 << 16, t) ||
            !detail::parse_int(costs[2].substr(2), 10, 255, p)) {
            return false; // memory is limited to 4 GiB
        }
        if (t < 1 || p < 1 || m < 8 * p) return false;
        s.memory = static_cast<std::uint32_t>(m);
        s.iterations = static_cast<std::uint32_t>(t);
        s.parallelism = static_cast<std::uint32_t>(p);
        if (!detail::unbase64(parts[at++], s.salt) || !detail::unbase64(parts[at], s.hash)) return false;
        return s.hash.size() >= 4 && s.salt.size() >= 1;
    }

    void set(Int salt, Int hash, Int parallelism, Int memory, Int iterations) {
        if (salt < 8 || salt > 1024) throw detail::invalid("saltLength must be from 8 to 1024");
        if (hash < 4 || hash > 1024) throw detail::invalid("hashLength must be from 4 to 1024");
        if (parallelism < 1 || parallelism > 255) throw detail::invalid("parallelism must be from 1 to 255");
        if (memory < 8 * parallelism || memory > (1 << 22)) {
            throw detail::invalid("memory must be from 8 times parallelism to 4194304 (KiB)");
        }
        if (iterations < 1 || iterations > (1 << 16)) throw detail::invalid("iterations must be from 1 to 65536");
        salt_length_ = salt, hash_length_ = hash, parallelism_ = parallelism, memory_ = memory, iterations_ = iterations;
    }

    Int salt_length_ = 16, hash_length_ = 32, parallelism_ = 1, memory_ = 1 << 14, iterations_ = 2;
};

// Keeps passwords as they are. Only for tests and "{noop}" passwords.
class NoOpPasswordEncoder : public Encoder<NoOpPasswordEncoder> {
public:
    static constexpr const char *coil_name = "coil.security.NoOpPasswordEncoder";
    static Nullable<NoOpPasswordEncoder> getInstance() { return NoOpPasswordEncoder(); }

    Nullable<String> encode(Nullable<String> password) override { return raw(password); }
    Nullable<Boolean> matches(Nullable<String> password, Nullable<String> encoded) override {
        return !encoded.is_null() && raw(password) == encoded.unchecked();
    }
};

// "{id}encoded": the id names the encoder that made it. New passwords use
// the encoder of idForEncode.
class DelegatingPasswordEncoder : public Encoder<DelegatingPasswordEncoder> {
public:
    static constexpr const char *coil_name = "coil.security.DelegatingPasswordEncoder";
    DelegatingPasswordEncoder() = default;
    DelegatingPasswordEncoder(const Nullable<String> &id_for_encode,
                              const Nullable<util::Map<String, PasswordEncoder>> &encoders) {
        if (id_for_encode.is_null()) throw detail::invalid("idForEncode cannot be null");
        if (encoders.is_null()) throw detail::invalid("idToPasswordEncoder cannot be null");
        for (const auto &e : encoders.unchecked().coil_entries()) {
            const Nullable<String> &id = e.coil_key();
            if (id.is_null()) continue;
            if (id.unchecked().find_first_of("{}") != String::npos) {
                throw detail::invalid("id " + id.unchecked() + " cannot contain { or }");
            }
        }
        util::Map<String, PasswordEncoder> map = encoders.unchecked();
        if (!map.containsKey(id_for_encode).unchecked()) {
            throw detail::invalid("idForEncode " + id_for_encode.unchecked() + "is not found in idToPasswordEncoder " +
                                  map.coil_str());
        }
        id_ = id_for_encode.unchecked();
        encoders_ = std::move(map);
    }

    Nullable<String> encode(Nullable<String> password) override {
        Nullable<PasswordEncoder> d = delegate(id_);
        return "{" + id_ + "}" + d.get("encoder").encode(password).get("encoded password");
    }

    Nullable<Boolean> matches(Nullable<String> password, Nullable<String> stored) override {
        if (password.is_null() && stored.is_null()) return true;
        Nullable<String> id = extract_id(stored);
        Nullable<PasswordEncoder> d = id.is_null() ? Nullable<PasswordEncoder>() : delegate(id.unchecked());
        if (d.is_null()) {
            if (!fallback_.is_null()) return fallback_.get("fallback").matches(password, stored);
            if (!id.is_null() && !blank(id.unchecked())) {
                throw detail::invalid("There is no password encoder mapped for the id '" + id.unchecked() +
                                      "'. Check your configuration to ensure it matches one of the registered "
                                      "encoders.");
            }
            if (!stored.is_null() && !blank(stored.unchecked())) {
                throw detail::invalid("Given that there is no default password encoder configured, each password "
                                      "must have a password encoding prefix. Please either prefix this password with "
                                      "'{noop}' or set a default password encoder in `DelegatingPasswordEncoder`.");
            }
            throw detail::invalid("There is no password encoder mapped for the id 'null'");
        }
        return d.get("encoder").matches(password, stripped(stored.unchecked()));
    }

    // True for a password of another encoder than idForEncode's.
    Nullable<Boolean> upgradeEncoding(Nullable<String> stored) override {
        Nullable<String> id = extract_id(stored);
        if (id.is_null() || !same_ignoring_case(id.unchecked(), id_)) return true;
        Nullable<PasswordEncoder> d = delegate(id_);
        return d.get("encoder").upgradeEncoding(stripped(stored.unchecked()));
    }

    // For passwords without an id, or with one that no encoder has.
    void setDefaultPasswordEncoderForMatches(const Nullable<PasswordEncoder> &encoder) {
        if (encoder.is_null()) throw detail::invalid("defaultPasswordEncoderForMatches cannot be null");
        fallback_ = encoder;
    }

private:
    static Nullable<String> extract_id(const Nullable<String> &stored) {
        if (stored.is_null()) return null;
        const String &s = stored.unchecked();
        if (s.empty() || s[0] != '{') return null;
        std::size_t end = s.find('}');
        if (end == String::npos) return null;
        return s.substr(1, end - 1);
    }
    static String stripped(const String &stored) { return stored.substr(stored.find('}') + 1); }
    static bool blank(const String &s) { return s.find_first_not_of(" \t\n\r\f\v") == String::npos; }
    static bool same_ignoring_case(const String &a, const String &b) {
        if (a.size() != b.size()) return false;
        for (std::size_t i = 0; i < a.size(); ++i) {
            if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) {
                return false;
            }
        }
        return true;
    }
    Nullable<PasswordEncoder> delegate(const String &id) const {
        for (const auto &e : encoders_.coil_entries()) {
            if (!e.coil_key().is_null() && e.coil_key().unchecked() == id) return e.coil_value();
        }
        return null;
    }

    String id_;
    util::Map<String, PasswordEncoder> encoders_;
    Nullable<PasswordEncoder> fallback_;
};

class PasswordEncoderFactories {
public:
    // Spring Security's: bcrypt for new passwords, and the other encoders for
    // passwords stored with their id. Coil has no ldap, MD4, MD5, SHA-1 and
    // SHA-256 ones, which are insecure.
    static Nullable<PasswordEncoder> createDelegatingPasswordEncoder() {
        util::Map<String, PasswordEncoder> m;
        m.put(String("bcrypt"), Nullable<PasswordEncoder>(BCryptPasswordEncoder()));
        m.put(String("noop"), Nullable<PasswordEncoder>(NoOpPasswordEncoder()));
        m.put(String("pbkdf2"), Nullable<PasswordEncoder>(Pbkdf2PasswordEncoder::defaultsForSpringSecurity_v5_5()));
        m.put(String("pbkdf2@SpringSecurity_v5_8"), Nullable<PasswordEncoder>(Pbkdf2PasswordEncoder()));
        m.put(String("scrypt"), Nullable<PasswordEncoder>(SCryptPasswordEncoder::defaultsForSpringSecurity_v4_1()));
        m.put(String("scrypt@SpringSecurity_v5_8"), Nullable<PasswordEncoder>(SCryptPasswordEncoder()));
        m.put(String("argon2"), Nullable<PasswordEncoder>(Argon2PasswordEncoder::defaultsForSpringSecurity_v5_2()));
        m.put(String("argon2@SpringSecurity_v5_8"), Nullable<PasswordEncoder>(Argon2PasswordEncoder()));
        return DelegatingPasswordEncoder(String("bcrypt"), m);
    }
};

// ---- Encryption ---------------------------------------------------------------------

// Spring Security's TextEncryptor. A project class can implement it too.
class TextEncryptor : public virtual Poly {
public:
    virtual Nullable<String> encrypt(Nullable<String> text) = 0;
    virtual Nullable<String> decrypt(Nullable<String> encryptedText) = 0;
    TextEncryptor *coil_clone() const override = 0;
};

class StringKeyGenerator : public virtual Poly {
public:
    virtual Nullable<String> generateKey() = 0;
    StringKeyGenerator *coil_clone() const override = 0;
};

} // namespace security

template <>
struct is_poly<security::TextEncryptor> : std::true_type {};
template <>
struct is_poly<security::StringKeyGenerator> : std::true_type {};

namespace security {

template <class L>
class StringKeyGenerator_coil_fn final : public rt::LambdaBase<StringKeyGenerator> {
public:
    StringKeyGenerator_coil_fn(const char *owner, L f) : rt::LambdaBase<StringKeyGenerator>(owner), f_(std::move(f)) {}
    Nullable<String> generateKey() override { return f_(); }
    StringKeyGenerator_coil_fn *coil_clone() const override { return new StringKeyGenerator_coil_fn(*this); }

private:
    L f_;
};
template <class L>
StringKeyGenerator_coil_fn<L> StringKeyGenerator_coil_lambda(const char *owner, L f) {
    return StringKeyGenerator_coil_fn<L>(owner, std::move(f));
}

namespace detail {

inline Panic bad_cipher() { return Panic("IllegalStateException: Unable to invoke Cipher due to bad padding exception"); }

// AES-256 with a key made from the password and the salt by PBKDF2 with
// HMAC-SHA-1 and 1024 iterations, and a random 16-octet IV before the
// ciphertext, all in hex: what Spring's Encryptors.text and delux write.
class AesTextEncryptor : public LibObject<TextEncryptor, AesTextEncryptor> {
public:
    static constexpr const char *coil_name = "coil.security.AesTextEncryptor";
    AesTextEncryptor() = default;
    AesTextEncryptor(const String &password, const String &salt, bool gcm) : gcm_(gcm) {
        crypto::Bytes s;
        if (!crypto::unhex(salt, s)) throw invalid("the salt must be hex digits, in pairs");
        key_ = crypto::pbkdf2(crypto::sha1, 64, password, s, 1024, 32);
    }

    Nullable<String> encrypt(Nullable<String> text) override {
        const String &t = rt::need(text, "the text to encrypt is null");
        crypto::Bytes iv = crypto::random_bytes(16);
        crypto::Bytes c = gcm_ ? crypto::AesGcm(key_, iv).encrypt(t) : crypto::aes_cbc_encrypt(key_, iv, t);
        return crypto::hex(iv + c);
    }

    Nullable<String> decrypt(Nullable<String> text) override {
        crypto::Bytes b, plain;
        if (!crypto::unhex(rt::need(text, "the text to decrypt is null"), b)) {
            throw invalid("the encrypted text must be hex digits, in pairs");
        }
        if (b.size() < 16) throw bad_cipher();
        crypto::Bytes iv = b.substr(0, 16), c = b.substr(16);
        bool ok = gcm_ ? crypto::AesGcm(key_, iv).decrypt(c, plain) : crypto::aes_cbc_decrypt(key_, iv, c, plain);
        if (!ok) throw bad_cipher();
        return utf8_text(std::move(plain), "The decrypted text");
    }

private:
    crypto::Bytes key_;
    bool gcm_ = true;
};

class NoOpTextEncryptor : public LibObject<TextEncryptor, NoOpTextEncryptor> {
public:
    static constexpr const char *coil_name = "coil.security.NoOpTextEncryptor";
    Nullable<String> encrypt(Nullable<String> text) override { return text; }
    Nullable<String> decrypt(Nullable<String> text) override { return text; }
};

class HexKeyGenerator : public LibObject<StringKeyGenerator, HexKeyGenerator> {
public:
    static constexpr const char *coil_name = "coil.security.HexEncodingStringKeyGenerator";
    Nullable<String> generateKey() override { return crypto::hex(crypto::random_bytes(8)); }
};

} // namespace detail

class Encryptors {
public:
    // AES-256-GCM, which also notices changed text: prefer it.
    static Nullable<TextEncryptor> delux(const Nullable<String> &password, const Nullable<String> &salt) {
        return make(password, salt, true);
    }
    // AES-256-CBC.
    static Nullable<TextEncryptor> text(const Nullable<String> &password, const Nullable<String> &salt) {
        return make(password, salt, false);
    }
    static Nullable<TextEncryptor> noOpText() { return detail::NoOpTextEncryptor(); }

private:
    static Nullable<TextEncryptor> make(const Nullable<String> &password, const Nullable<String> &salt, bool gcm) {
        return detail::AesTextEncryptor(rt::need(password, "password is null"), rt::need(salt, "salt is null"), gcm);
    }
};

class KeyGenerators {
public:
    // 8 random octets as 16 hex digits: a salt for Encryptors.
    static Nullable<StringKeyGenerator> string() { return detail::HexKeyGenerator(); }
};

} // namespace security
} // namespace coil
