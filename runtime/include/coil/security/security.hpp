// coil.security: hashes (commons-codec's DigestUtils and HmacUtils), password
// encoders (Spring Security's), Base64, Hex and SecureRandom.
// Included at the end of <coil/runtime.hpp>.
//
// Strings are hashed and encoded as their UTF-8 octets.
#pragma once

#include <coil/runtime.hpp>
#include <coil/security/bcrypt.hpp>
#include <coil/security/crypto.hpp>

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

// ---- Passwords --------------------------------------------------------------------

// What encoders have in common. They hold settings only, so any number of
// threads can use one: sema.c relies on that.
template <class Self>
class Encoder : public Object {
public:
    bool coil_eq(const Self &o) const { return identity() == o.identity(); }
    Int coil_hash() const { return static_cast<Int>(identity()); }
    String coil_str() const { return String(Self::coil_name) + "@" + rt::hex(coil_hash()); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<Self> &o) { return rt::same(static_cast<Self &>(*this), o); }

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

    Nullable<String> encode(const Nullable<String> &password) {
        const String &p = raw(password);
        if (p.size() > crypto::bcrypt_max_password) throw detail::invalid("password cannot be more than 72 bytes");
        return crypto::bcrypt(p, 'a', static_cast<int>(strength_), crypto::random_bytes(16));
    }
    Nullable<Boolean> matches(const Nullable<String> &password, const Nullable<String> &encoded) {
        const String &p = raw(password);
        if (!looks_right(encoded)) return false;
        return detail::same_text(crypto::bcrypt_again(p, encoded.unchecked()), encoded.unchecked());
    }
    // Was it made with a lower strength than this encoder's?
    Nullable<Boolean> upgradeEncoding(const Nullable<String> &encoded) {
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

// PBKDF2 with HMAC-SHA-256. The defaults and the format, the hex digits of the
// salt and then the hash, are Spring Security 5.8's.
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

    Nullable<String> encode(const Nullable<String> &password) {
        return encoded(raw(password), crypto::random_bytes(static_cast<std::size_t>(salt_length_)));
    }
    Nullable<Boolean> matches(const Nullable<String> &password, const Nullable<String> &stored) {
        const String &p = raw(password);
        crypto::Bytes b;
        std::size_t salt = static_cast<std::size_t>(salt_length_);
        if (stored.is_null() || !crypto::unhex(stored.unchecked(), b) || b.size() != salt + 32) return false;
        return detail::same_text(encoded(p, b.substr(0, salt)), crypto::hex(b));
    }

private:
    String encoded(const String &password, const crypto::Bytes &salt) const {
        return crypto::hex(salt +
                           crypto::pbkdf2_sha256(password, salt + secret_, static_cast<std::uint32_t>(iterations_)));
    }

    String secret_;
    Int salt_length_ = 16, iterations_ = 310000;
};

} // namespace security
} // namespace coil
