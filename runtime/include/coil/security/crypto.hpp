// Hashes and encodings, so Coil links no crypto library: MD5, SHA-1, SHA-2,
// HMAC, PBKDF2, base64 and hex for coil.security and the database drivers'
// authentication, and for the latter RSA-OAEP encryption with a PEM public key
// (MySQL's caching_sha2_password without TLS).
#pragma once

#include <array>
#include <cstdint>
#include <cstring>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace coil {
namespace security {
namespace crypto {

using Bytes = std::string; // raw octets
using Hash = Bytes (*)(const Bytes &);

namespace detail {
inline std::uint32_t rotl(std::uint32_t x, int n) { return (x << n) | (x >> (32 - n)); }
inline std::uint32_t rotr(std::uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

// Merkle-Damgard padding: 0x80, zeros, then the bit length (big- or little-endian).
inline Bytes pad(const Bytes &msg, bool big_endian) {
    Bytes m = msg;
    std::uint64_t bits = static_cast<std::uint64_t>(msg.size()) * 8;
    m += static_cast<char>(0x80);
    while (m.size() % 64 != 56) m += '\0';
    for (int i = 0; i < 8; ++i)
        m += static_cast<char>(big_endian ? (bits >> (56 - 8 * i)) & 0xff : (bits >> (8 * i)) & 0xff);
    return m;
}
inline std::uint32_t be32(const unsigned char *p) {
    return (std::uint32_t(p[0]) << 24) | (std::uint32_t(p[1]) << 16) | (std::uint32_t(p[2]) << 8) | p[3];
}
inline void put_be32(Bytes &out, std::uint32_t v) {
    for (int i = 3; i >= 0; --i) out += static_cast<char>((v >> (8 * i)) & 0xff);
}
} // namespace detail

inline Bytes md5(const Bytes &msg) {
    static const std::uint32_t K[64] = {
        0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
        0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
        0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
        0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
        0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
        0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
        0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
        0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391};
    static const int R[64] = {7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
                              5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20,
                              4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
                              6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21};
    std::uint32_t h[4] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476};
    Bytes m = detail::pad(msg, false);
    for (std::size_t off = 0; off < m.size(); off += 64) {
        const unsigned char *p = reinterpret_cast<const unsigned char *>(m.data() + off);
        std::uint32_t w[16];
        for (int i = 0; i < 16; ++i)
            w[i] = std::uint32_t(p[4 * i]) | (std::uint32_t(p[4 * i + 1]) << 8) | (std::uint32_t(p[4 * i + 2]) << 16) |
                   (std::uint32_t(p[4 * i + 3]) << 24);
        std::uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
        for (int i = 0; i < 64; ++i) {
            std::uint32_t f;
            int g;
            if (i < 16) f = (b & c) | (~b & d), g = i;
            else if (i < 32) f = (d & b) | (~d & c), g = (5 * i + 1) % 16;
            else if (i < 48) f = b ^ c ^ d, g = (3 * i + 5) % 16;
            else f = c ^ (b | ~d), g = (7 * i) % 16;
            std::uint32_t t = d;
            d = c;
            c = b;
            b = b + detail::rotl(a + f + K[i] + w[g], R[i]);
            a = t;
        }
        h[0] += a, h[1] += b, h[2] += c, h[3] += d;
    }
    Bytes out;
    for (std::uint32_t v : h)
        for (int i = 0; i < 4; ++i) out += static_cast<char>((v >> (8 * i)) & 0xff);
    return out;
}

inline Bytes sha1(const Bytes &msg) {
    std::uint32_t h[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
    Bytes m = detail::pad(msg, true);
    for (std::size_t off = 0; off < m.size(); off += 64) {
        const unsigned char *p = reinterpret_cast<const unsigned char *>(m.data() + off);
        std::uint32_t w[80];
        for (int i = 0; i < 16; ++i) w[i] = detail::be32(p + 4 * i);
        for (int i = 16; i < 80; ++i) w[i] = detail::rotl(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        std::uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 80; ++i) {
            std::uint32_t f, k;
            if (i < 20) f = (b & c) | (~b & d), k = 0x5A827999;
            else if (i < 40) f = b ^ c ^ d, k = 0x6ED9EBA1;
            else if (i < 60) f = (b & c) | (b & d) | (c & d), k = 0x8F1BBCDC;
            else f = b ^ c ^ d, k = 0xCA62C1D6;
            std::uint32_t t = detail::rotl(a, 5) + f + e + k + w[i];
            e = d;
            d = c;
            c = detail::rotl(b, 30);
            b = a;
            a = t;
        }
        h[0] += a, h[1] += b, h[2] += c, h[3] += d, h[4] += e;
    }
    Bytes out;
    for (std::uint32_t v : h) detail::put_be32(out, v);
    return out;
}

namespace detail {

// SHA-256's compression function, for the 64 octets at p.
inline void sha256_block(std::uint32_t (&h)[8], const unsigned char *p) {
    static const std::uint32_t K[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
        0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
        0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
        0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
    std::uint32_t w[64];
    for (int i = 0; i < 16; ++i) w[i] = be32(p + 4 * i);
    for (int i = 16; i < 64; ++i) {
        std::uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
        std::uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    std::uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
    for (int i = 0; i < 64; ++i) {
        std::uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
        std::uint32_t ch = (e & f) ^ (~e & g);
        std::uint32_t t1 = hh + S1 + ch + K[i] + w[i];
        std::uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
        std::uint32_t mj = (a & b) ^ (a & c) ^ (b & c);
        std::uint32_t t2 = S0 + mj;
        hh = g, g = f, f = e, e = d + t1, d = c, c = b, b = a, a = t1 + t2;
    }
    h[0] += a, h[1] += b, h[2] += c, h[3] += d, h[4] += e, h[5] += f, h[6] += g, h[7] += hh;
}

struct Sha256State {
    std::uint32_t h[8];
};
inline constexpr Sha256State sha256_start{{0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                           0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19}};

inline Bytes sha256_from(Sha256State s, const Bytes &msg) {
    Bytes m = pad(msg, true);
    for (std::size_t off = 0; off < m.size(); off += 64) {
        sha256_block(s.h, reinterpret_cast<const unsigned char *>(m.data() + off));
    }
    Bytes out;
    for (std::uint32_t v : s.h) put_be32(out, v);
    return out;
}

inline std::uint64_t rotr64(std::uint64_t x, int n) { return (x >> n) | (x << (64 - n)); }

// SHA-512, and SHA-384 with another start and fewer octets of the result.
inline Bytes sha512_from(const std::uint64_t (&start)[8], const Bytes &msg) {
    static const std::uint64_t K[80] = {
        0x428a2f98d728ae22, 0x7137449123ef65cd, 0xb5c0fbcfec4d3b2f, 0xe9b5dba58189dbbc, 0x3956c25bf348b538,
        0x59f111f1b605d019, 0x923f82a4af194f9b, 0xab1c5ed5da6d8118, 0xd807aa98a3030242, 0x12835b0145706fbe,
        0x243185be4ee4b28c, 0x550c7dc3d5ffb4e2, 0x72be5d74f27b896f, 0x80deb1fe3b1696b1, 0x9bdc06a725c71235,
        0xc19bf174cf692694, 0xe49b69c19ef14ad2, 0xefbe4786384f25e3, 0x0fc19dc68b8cd5b5, 0x240ca1cc77ac9c65,
        0x2de92c6f592b0275, 0x4a7484aa6ea6e483, 0x5cb0a9dcbd41fbd4, 0x76f988da831153b5, 0x983e5152ee66dfab,
        0xa831c66d2db43210, 0xb00327c898fb213f, 0xbf597fc7beef0ee4, 0xc6e00bf33da88fc2, 0xd5a79147930aa725,
        0x06ca6351e003826f, 0x142929670a0e6e70, 0x27b70a8546d22ffc, 0x2e1b21385c26c926, 0x4d2c6dfc5ac42aed,
        0x53380d139d95b3df, 0x650a73548baf63de, 0x766a0abb3c77b2a8, 0x81c2c92e47edaee6, 0x92722c851482353b,
        0xa2bfe8a14cf10364, 0xa81a664bbc423001, 0xc24b8b70d0f89791, 0xc76c51a30654be30, 0xd192e819d6ef5218,
        0xd69906245565a910, 0xf40e35855771202a, 0x106aa07032bbd1b8, 0x19a4c116b8d2d0c8, 0x1e376c085141ab53,
        0x2748774cdf8eeb99, 0x34b0bcb5e19b48a8, 0x391c0cb3c5c95a63, 0x4ed8aa4ae3418acb, 0x5b9cca4f7763e373,
        0x682e6ff3d6b2b8a3, 0x748f82ee5defb2fc, 0x78a5636f43172f60, 0x84c87814a1f0ab72, 0x8cc702081a6439ec,
        0x90befffa23631e28, 0xa4506cebde82bde9, 0xbef9a3f7b2c67915, 0xc67178f2e372532b, 0xca273eceea26619c,
        0xd186b8c721c0c207, 0xeada7dd6cde0eb1e, 0xf57d4f7fee6ed178, 0x06f067aa72176fba, 0x0a637dc5a2c898a6,
        0x113f9804bef90dae, 0x1b710b35131c471b, 0x28db77f523047d84, 0x32caab7b40c72493, 0x3c9ebe0a15c9bebc,
        0x431d67c49c100d4c, 0x4cc5d4becb3e42b6, 0x597f299cfc657e2a, 0x5fcb6fab3ad6faec, 0x6c44198c4a475817};
    std::uint64_t h[8];
    for (int i = 0; i < 8; ++i) h[i] = start[i];
    Bytes m = msg;
    m += static_cast<char>(0x80);
    while (m.size() % 128 != 120) m += '\0'; // the length has 128 bits, of which the upper 64 are 0
    std::uint64_t bits = static_cast<std::uint64_t>(msg.size()) * 8;
    put_be32(m, static_cast<std::uint32_t>(bits >> 32));
    put_be32(m, static_cast<std::uint32_t>(bits));
    for (std::size_t off = 0; off < m.size(); off += 128) {
        const unsigned char *p = reinterpret_cast<const unsigned char *>(m.data() + off);
        std::uint64_t w[80];
        for (int i = 0; i < 16; ++i) w[i] = (std::uint64_t(be32(p + 8 * i)) << 32) | be32(p + 8 * i + 4);
        for (int i = 16; i < 80; ++i) {
            std::uint64_t s0 = rotr64(w[i - 15], 1) ^ rotr64(w[i - 15], 8) ^ (w[i - 15] >> 7);
            std::uint64_t s1 = rotr64(w[i - 2], 19) ^ rotr64(w[i - 2], 61) ^ (w[i - 2] >> 6);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        std::uint64_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 80; ++i) {
            std::uint64_t S1 = rotr64(e, 14) ^ rotr64(e, 18) ^ rotr64(e, 41);
            std::uint64_t t1 = hh + S1 + ((e & f) ^ (~e & g)) + K[i] + w[i];
            std::uint64_t S0 = rotr64(a, 28) ^ rotr64(a, 34) ^ rotr64(a, 39);
            std::uint64_t t2 = S0 + ((a & b) ^ (a & c) ^ (b & c));
            hh = g, g = f, f = e, e = d + t1, d = c, c = b, b = a, a = t1 + t2;
        }
        h[0] += a, h[1] += b, h[2] += c, h[3] += d, h[4] += e, h[5] += f, h[6] += g, h[7] += hh;
    }
    Bytes out;
    for (std::uint64_t v : h) {
        put_be32(out, static_cast<std::uint32_t>(v >> 32));
        put_be32(out, static_cast<std::uint32_t>(v));
    }
    return out;
}

} // namespace detail

inline Bytes sha256(const Bytes &msg) { return detail::sha256_from(detail::sha256_start, msg); }
inline Bytes sha224(const Bytes &msg) {
    return detail::sha256_from({{0xc1059ed8, 0x367cd507, 0x3070dd17, 0xf70e5939,
                                 0xffc00b31, 0x68581511, 0x64f98fa7, 0xbefa4fa4}}, msg).substr(0, 28);
}
inline Bytes sha512(const Bytes &msg) {
    static const std::uint64_t start[8] = {0x6a09e667f3bcc908, 0xbb67ae8584caa73b, 0x3c6ef372fe94f82b,
                                           0xa54ff53a5f1d36f1, 0x510e527fade682d1, 0x9b05688c2b3e6c1f,
                                           0x1f83d9abfb41bd6b, 0x5be0cd19137e2179};
    return detail::sha512_from(start, msg);
}
inline Bytes sha384(const Bytes &msg) {
    static const std::uint64_t start[8] = {0xcbbb9d5dc1059ed8, 0x629a292a367cd507, 0x9159015a3070dd17,
                                           0x152fecd8f70e5939, 0x67332667ffc00b31, 0x8eb44a8768581511,
                                           0xdb0c2e0d64f98fa7, 0x47b5481dbefa4fa4};
    return detail::sha512_from(start, msg).substr(0, 48);
}

// `block`: the hash's block size, 128 octets for SHA-384 and SHA-512 and 64 for the others.
inline Bytes hmac(Hash hash, std::size_t block, const Bytes &key, const Bytes &msg) {
    Bytes k = key.size() > block ? hash(key) : key;
    k.resize(block, '\0');
    Bytes ipad(block, '\0'), opad(block, '\0');
    for (std::size_t i = 0; i < block; ++i) {
        ipad[i] = static_cast<char>(k[i] ^ 0x36);
        opad[i] = static_cast<char>(k[i] ^ 0x5c);
    }
    return hash(opad + hash(ipad + msg));
}
inline Bytes hmac_sha256(const Bytes &key, const Bytes &msg) { return hmac(sha256, 64, key, msg); }

// PBKDF2-HMAC-SHA256 with one output block: SCRAM's Hi(password, salt, i).
inline Bytes pbkdf2_sha256(const Bytes &password, const Bytes &salt, std::uint32_t iterations) {
    // After the first, each round hashes 32 octets twice. The blocks with the
    // key are the same every time, so their state is kept.
    Bytes k = password.size() > 64 ? sha256(password) : password;
    k.resize(64, '\0');
    detail::Sha256State inner = detail::sha256_start, outer = detail::sha256_start;
    unsigned char b[64];
    for (int i = 0; i < 64; ++i) b[i] = static_cast<unsigned char>(k[i] ^ 0x36);
    detail::sha256_block(inner.h, b);
    for (int i = 0; i < 64; ++i) b[i] = static_cast<unsigned char>(k[i] ^ 0x5c);
    detail::sha256_block(outer.h, b);

    Bytes u = hmac_sha256(password, salt + Bytes("\0\0\0\1", 4));
    unsigned char block[64] = {0}; // 32 octets, and the padding of a message of 96
    for (int i = 0; i < 32; ++i) block[i] = static_cast<unsigned char>(u[i]);
    block[32] = 0x80;
    block[62] = 0x03; // 768 bits
    auto half = [&block](const detail::Sha256State &from) {
        detail::Sha256State s = from;
        detail::sha256_block(s.h, block);
        for (int i = 0; i < 32; ++i) block[i] = static_cast<unsigned char>(s.h[i / 4] >> (24 - 8 * (i % 4)));
    };
    for (std::uint32_t i = 1; i < iterations; ++i) {
        half(inner);
        half(outer);
        for (int j = 0; j < 32; ++j) u[j] = static_cast<char>(u[j] ^ block[j]);
    }
    return u;
}

inline Bytes xor_bytes(const Bytes &a, const Bytes &b) {
    Bytes out(a.size(), '\0');
    for (std::size_t i = 0; i < a.size(); ++i) out[i] = static_cast<char>(a[i] ^ b[i % b.size()]);
    return out;
}

inline std::string hex(const Bytes &b) {
    static const char *d = "0123456789abcdef";
    std::string s;
    for (unsigned char c : b) {
        s += d[c >> 4];
        s += d[c & 15];
    }
    return s;
}

inline std::string base64(const Bytes &b) {
    static const char *t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string s;
    std::size_t i = 0;
    for (; i + 2 < b.size(); i += 3) {
        std::uint32_t v = (std::uint32_t(static_cast<unsigned char>(b[i])) << 16) |
                          (std::uint32_t(static_cast<unsigned char>(b[i + 1])) << 8) |
                          static_cast<unsigned char>(b[i + 2]);
        s += t[v >> 18], s += t[(v >> 12) & 63], s += t[(v >> 6) & 63], s += t[v & 63];
    }
    if (i + 1 == b.size()) {
        std::uint32_t v = std::uint32_t(static_cast<unsigned char>(b[i])) << 16;
        s += t[v >> 18], s += t[(v >> 12) & 63], s += "==";
    } else if (i + 2 == b.size()) {
        std::uint32_t v = (std::uint32_t(static_cast<unsigned char>(b[i])) << 16) |
                          (std::uint32_t(static_cast<unsigned char>(b[i + 1])) << 8);
        s += t[v >> 18], s += t[(v >> 12) & 63], s += t[(v >> 6) & 63], s += '=';
    }
    return s;
}

// RFC 4648's URL-safe alphabet, without padding.
inline std::string base64url(const Bytes &b) {
    std::string s = base64(b);
    while (!s.empty() && s.back() == '=') s.pop_back();
    for (char &c : s) c = c == '+' ? '-' : c == '/' ? '_' : c;
    return s;
}

// False if `s` is not pairs of hex digits.
inline bool unhex(const std::string &s, Bytes &out) {
    out.clear();
    if (s.size() % 2) return false;
    int acc = 0;
    for (std::size_t i = 0; i < s.size(); ++i) {
        char c = s[i];
        int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (v < 0) return false;
        acc = i % 2 ? acc * 16 + v : v;
        if (i % 2) out += static_cast<char>(acc);
    }
    return true;
}

// Decodes base64, skipping whitespace (PEM line breaks). Throws on bad input.
inline Bytes unbase64(const std::string &s) {
    Bytes out;
    std::uint32_t acc = 0;
    int bits = 0;
    for (char c : s) {
        int v;
        if (c >= 'A' && c <= 'Z') v = c - 'A';
        else if (c >= 'a' && c <= 'z') v = c - 'a' + 26;
        else if (c >= '0' && c <= '9') v = c - '0' + 52;
        else if (c == '+') v = 62;
        else if (c == '/') v = 63;
        else if (c == '=' || c == '\n' || c == '\r' || c == ' ' || c == '\t') continue;
        else throw std::runtime_error("invalid base64");
        acc = (acc << 6) | static_cast<std::uint32_t>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out += static_cast<char>((acc >> bits) & 0xff);
        }
    }
    return out;
}

inline Bytes random_bytes(std::size_t n) {
    static thread_local std::random_device rd;
    Bytes out(n, '\0');
    for (std::size_t i = 0; i < n; ++i) out[i] = static_cast<char>(rd() & 0xff);
    return out;
}

// ---- RSA ------------------------------------------------------------------

namespace detail {

// An unsigned big integer, little-endian 32-bit limbs: just what RSA public
// key encryption needs (compare, subtract, multiply, reduce bit by bit).
struct BigUint {
    std::vector<std::uint32_t> l;

    static BigUint from_bytes(const Bytes &be) {
        BigUint r;
        for (std::size_t i = 0; i < be.size(); ++i) {
            std::size_t bit = (be.size() - 1 - i) * 8;
            if (r.l.size() <= bit / 32) r.l.resize(bit / 32 + 1, 0);
            r.l[bit / 32] |= std::uint32_t(static_cast<unsigned char>(be[i])) << (bit % 32);
        }
        r.trim();
        return r;
    }
    Bytes to_bytes(std::size_t len) const {
        Bytes out(len, '\0');
        for (std::size_t i = 0; i < len; ++i) {
            std::size_t bit = (len - 1 - i) * 8;
            std::size_t limb = bit / 32;
            out[i] = static_cast<char>(limb < l.size() ? (l[limb] >> (bit % 32)) & 0xff : 0);
        }
        return out;
    }
    void trim() {
        while (!l.empty() && l.back() == 0) l.pop_back();
    }
    std::size_t bit_length() const {
        if (l.empty()) return 0;
        std::size_t n = (l.size() - 1) * 32;
        for (std::uint32_t v = l.back(); v; v >>= 1) ++n;
        return n;
    }
    bool bit(std::size_t i) const { return i / 32 < l.size() && ((l[i / 32] >> (i % 32)) & 1); }

    static int cmp(const BigUint &a, const BigUint &b) {
        if (a.l.size() != b.l.size()) return a.l.size() < b.l.size() ? -1 : 1;
        for (std::size_t i = a.l.size(); i-- > 0;)
            if (a.l[i] != b.l[i]) return a.l[i] < b.l[i] ? -1 : 1;
        return 0;
    }
    void sub(const BigUint &b) { // *this >= b
        std::int64_t borrow = 0;
        for (std::size_t i = 0; i < l.size(); ++i) {
            std::int64_t v = std::int64_t(l[i]) - (i < b.l.size() ? b.l[i] : 0) - borrow;
            borrow = v < 0;
            l[i] = static_cast<std::uint32_t>(v + (borrow << 32));
        }
        trim();
    }
    void shl1_add(bool bit) {
        std::uint32_t carry = bit;
        for (auto &v : l) {
            std::uint32_t nc = v >> 31;
            v = (v << 1) | carry;
            carry = nc;
        }
        if (carry) l.push_back(carry);
    }
    static BigUint mul(const BigUint &a, const BigUint &b) {
        BigUint r;
        r.l.assign(a.l.size() + b.l.size(), 0);
        for (std::size_t i = 0; i < a.l.size(); ++i) {
            std::uint64_t carry = 0;
            for (std::size_t j = 0; j < b.l.size(); ++j) {
                std::uint64_t cur = std::uint64_t(a.l[i]) * b.l[j] + r.l[i + j] + carry;
                r.l[i + j] = static_cast<std::uint32_t>(cur);
                carry = cur >> 32;
            }
            r.l[i + b.l.size()] += static_cast<std::uint32_t>(carry);
        }
        r.trim();
        return r;
    }
    static BigUint mod(const BigUint &a, const BigUint &m) {
        BigUint r;
        for (std::size_t i = a.bit_length(); i-- > 0;) {
            r.shl1_add(a.bit(i));
            if (cmp(r, m) >= 0) r.sub(m);
        }
        return r;
    }
    static BigUint powmod(const BigUint &base, const BigUint &e, const BigUint &m) {
        BigUint result;
        result.l = {1};
        BigUint b = mod(base, m);
        for (std::size_t i = e.bit_length(); i-- > 0;) {
            result = mod(mul(result, result), m);
            if (e.bit(i)) result = mod(mul(result, b), m);
        }
        return result;
    }
};

// Minimal DER reader for SubjectPublicKeyInfo / RSAPublicKey.
struct Der {
    const Bytes &b;
    std::size_t p = 0;
    unsigned char tag() { return static_cast<unsigned char>(b.at(p)); }
    std::size_t len() {
        std::size_t n = static_cast<unsigned char>(b.at(p++));
        if (n < 0x80) return n;
        int k = n & 0x7f;
        if (k > 4) throw std::runtime_error("bad DER length");
        n = 0;
        while (k--) n = (n << 8) | static_cast<unsigned char>(b.at(p++));
        return n;
    }
    // Enters a constructed element (SEQUENCE, BIT STRING content) and returns its length.
    std::size_t enter(unsigned char expect) {
        if (tag() != expect) throw std::runtime_error("unexpected DER tag");
        ++p;
        return len();
    }
    Bytes take(unsigned char expect) {
        std::size_t n = enter(expect);
        if (p + n > b.size()) throw std::runtime_error("truncated DER");
        Bytes v = b.substr(p, n);
        p += n;
        return v;
    }
};

} // namespace detail

struct RsaPublicKey {
    Bytes n, e; // big-endian, leading zero stripped
    std::size_t size() const { return n.size(); }
};

// Reads "-----BEGIN PUBLIC KEY-----" (SubjectPublicKeyInfo) or
// "-----BEGIN RSA PUBLIC KEY-----" (PKCS#1).
inline RsaPublicKey parse_pem_public_key(const std::string &pem) {
    std::size_t b = pem.find("-----BEGIN ");
    std::size_t bl = pem.find('\n', b);
    std::size_t e = pem.find("-----END ");
    if (b == std::string::npos || bl == std::string::npos || e == std::string::npos || e < bl)
        throw std::runtime_error("not a PEM public key");
    bool pkcs1 = pem.compare(b, 26, "-----BEGIN RSA PUBLIC KEY-") == 0;
    Bytes der = unbase64(pem.substr(bl + 1, e - bl - 1));
    detail::Der d{der};
    if (!pkcs1) {
        d.enter(0x30);    // SubjectPublicKeyInfo
        d.take(0x30);     // AlgorithmIdentifier (rsaEncryption)
        d.enter(0x03);    // BIT STRING
        ++d.p;            // unused-bits byte
    }
    d.enter(0x30); // RSAPublicKey
    RsaPublicKey k;
    k.n = d.take(0x02);
    k.e = d.take(0x02);
    while (k.n.size() > 1 && k.n[0] == '\0') k.n.erase(0, 1);
    while (k.e.size() > 1 && k.e[0] == '\0') k.e.erase(0, 1);
    return k;
}

// RSAES-OAEP with SHA-1 and MGF1-SHA-1 (OpenSSL's RSA_PKCS1_OAEP_PADDING,
// what MySQL's caching_sha2_password and sha256_password expect).
inline Bytes rsa_oaep_sha1_encrypt(const RsaPublicKey &key, const Bytes &msg) {
    const std::size_t k = key.size(), hlen = 20;
    if (msg.size() + 2 * hlen + 2 > k) throw std::runtime_error("message too long for the RSA key");
    auto mgf1 = [](const Bytes &seed, std::size_t len) {
        Bytes out;
        for (std::uint32_t c = 0; out.size() < len; ++c) {
            Bytes cnt;
            detail::put_be32(cnt, c);
            out += sha1(seed + cnt);
        }
        return out.substr(0, len);
    };
    Bytes db = sha1("") + Bytes(k - msg.size() - 2 * hlen - 2, '\0') + '\x01' + msg;
    Bytes seed = random_bytes(hlen);
    Bytes masked_db = xor_bytes(db, mgf1(seed, db.size()));
    Bytes masked_seed = xor_bytes(seed, mgf1(masked_db, hlen));
    Bytes em = Bytes(1, '\0') + masked_seed + masked_db;
    auto m = detail::BigUint::from_bytes(em);
    auto c = detail::BigUint::powmod(m, detail::BigUint::from_bytes(key.e), detail::BigUint::from_bytes(key.n));
    return c.to_bytes(k);
}

} // namespace crypto
} // namespace security

namespace data {
namespace crypto = ::coil::security::crypto;
}
} // namespace coil
