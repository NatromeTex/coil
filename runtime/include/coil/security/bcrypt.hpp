// bcrypt (Provos and Mazieres, 1999): the $2a$, $2b$ and $2y$ hashes that
// Spring Security, jBCrypt, htpasswd and PHP write.
#pragma once

#include <coil/security/blowfish.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace coil {
namespace security {
namespace crypto {

namespace detail {

class Blowfish {
public:
    Blowfish() {
        for (std::size_t i = 0; i < p_.size(); ++i) p_[i] = blowfish_p[i];
        for (std::size_t i = 0; i < s_.size(); ++i) s_[i] = blowfish_s[i];
    }

    // EksBlowfish's ExpandKey; `salt` is 16 octets, or empty for zeros.
    void expand(const std::string &salt, const std::string &key) {
        std::size_t k = 0, n = 0;
        for (std::uint32_t &p : p_) p ^= word(key, k);
        std::uint32_t l = 0, r = 0;
        auto next = [&](std::uint32_t &a, std::uint32_t &b) {
            if (!salt.empty()) {
                l ^= word(salt, n);
                r ^= word(salt, n);
            }
            encrypt(l, r);
            a = l;
            b = r;
        };
        for (std::size_t i = 0; i < p_.size(); i += 2) next(p_[i], p_[i + 1]);
        for (std::size_t i = 0; i < s_.size(); i += 2) next(s_[i], s_[i + 1]);
    }

    void encrypt(std::uint32_t &l, std::uint32_t &r) const {
        for (std::size_t i = 0; i < 16; i += 2) {
            l ^= p_[i];
            r ^= f(l);
            r ^= p_[i + 1];
            l ^= f(r);
        }
        l ^= p_[16];
        r ^= p_[17];
        std::uint32_t t = l;
        l = r;
        r = t;
    }

private:
    std::uint32_t f(std::uint32_t x) const {
        return ((s_[x >> 24] + s_[256 + ((x >> 16) & 0xff)]) ^ s_[512 + ((x >> 8) & 0xff)]) + s_[768 + (x & 0xff)];
    }
    // The next four octets of `data`, which repeats.
    static std::uint32_t word(const std::string &data, std::size_t &at) {
        std::uint32_t w = 0;
        for (int i = 0; i < 4; ++i) {
            w = (w << 8) | static_cast<unsigned char>(data[at]);
            if (++at == data.size()) at = 0;
        }
        return w;
    }

    std::array<std::uint32_t, 18> p_;
    std::array<std::uint32_t, 1024> s_;
};

inline constexpr char bcrypt_digits[] = "./ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";

// bcrypt's own base64, without padding.
inline std::string bcrypt_encode(const std::string &b) {
    std::string out;
    std::uint32_t acc = 0;
    int bits = 0;
    for (char c : b) {
        acc = (acc << 8) | static_cast<unsigned char>(c);
        bits += 8;
        while (bits >= 6) {
            bits -= 6;
            out += bcrypt_digits[(acc >> bits) & 63];
        }
    }
    if (bits) out += bcrypt_digits[(acc << (6 - bits)) & 63];
    return out;
}
inline std::string bcrypt_decode(const std::string &s) {
    std::string out;
    std::uint32_t acc = 0;
    int bits = 0;
    for (char c : s) {
        std::uint32_t v = 0;
        while (bcrypt_digits[v] != c) ++v; // is_bcrypt() checked the digits
        acc = (acc << 6) | v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out += static_cast<char>((acc >> bits) & 0xff);
        }
    }
    return out;
}

} // namespace detail

inline constexpr std::size_t bcrypt_max_password = 72;

// "$2a$10$" and 53 digits: 22 of salt and 31 of hash.
inline bool is_bcrypt(const std::string &h) {
    if (h.size() != 60 || h[0] != '$' || h[1] != '2' || (h[2] != 'a' && h[2] != 'b' && h[2] != 'y') || h[3] != '$' ||
        h[4] < '0' || h[4] > '3' || h[5] < '0' || h[5] > '9' || h[6] != '$') {
        return false;
    }
    int cost = (h[4] - '0') * 10 + (h[5] - '0');
    if (cost < 4 || cost > 31) return false;
    return h.find_first_not_of(detail::bcrypt_digits, 7) == std::string::npos;
}

inline int bcrypt_cost(const std::string &h) { return (h[4] - '0') * 10 + (h[5] - '0'); }

// `salt` is 16 octets. Octets of the password after the 72nd don't count.
inline std::string bcrypt(const std::string &password, char version, int cost, const std::string &salt) {
    std::string key = password + '\0';
    if (key.size() > bcrypt_max_password) key.resize(bcrypt_max_password);
    detail::Blowfish fish;
    fish.expand(salt, key);
    for (std::uint64_t i = 0, n = std::uint64_t(1) << cost; i < n; ++i) {
        fish.expand("", key);
        fish.expand("", salt);
    }
    // "OrpheanBeholderScryDoubt"
    std::uint32_t text[6] = {0x4f727068, 0x65616e42, 0x65686f6c, 0x64657253, 0x63727944, 0x6f756274};
    for (int i = 0; i < 6; i += 2) {
        for (int k = 0; k < 64; ++k) fish.encrypt(text[i], text[i + 1]);
    }
    std::string hash;
    for (std::uint32_t w : text) {
        for (int shift = 24; shift >= 0; shift -= 8) hash += static_cast<char>((w >> shift) & 0xff);
    }
    hash.pop_back(); // 23 of the 24 octets
    std::string out = "$2";
    out += version;
    out += '$';
    out += static_cast<char>('0' + cost / 10);
    out += static_cast<char>('0' + cost % 10);
    return out + '$' + detail::bcrypt_encode(salt) + detail::bcrypt_encode(hash);
}

// The hash of `password` made as `hash` was: equal to it for the same password.
inline std::string bcrypt_again(const std::string &password, const std::string &hash) {
    return bcrypt(password, hash[2], bcrypt_cost(hash), detail::bcrypt_decode(hash.substr(7, 22)));
}

} // namespace crypto
} // namespace security
} // namespace coil
