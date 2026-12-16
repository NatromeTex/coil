// SHA-3 (FIPS 202), PBKDF2 with any HMAC (RFC 8018), scrypt (RFC 7914), and
// BLAKE2b (RFC 7693) for Argon2 (RFC 9106): the hashes and key derivations of
// coil.security's DigestUtils, password encoders and Encryptors.
#pragma once

#include <coil/security/crypto.hpp>

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace coil {
namespace security {
namespace crypto {

namespace detail {
inline std::uint64_t rotl64(std::uint64_t x, int n) { return (x << n) | (x >> (64 - n)); }
inline std::uint32_t le32(const unsigned char *p) {
    return std::uint32_t(p[0]) | (std::uint32_t(p[1]) << 8) | (std::uint32_t(p[2]) << 16) | (std::uint32_t(p[3]) << 24);
}
inline std::uint64_t le64(const unsigned char *p) { return std::uint64_t(le32(p)) | (std::uint64_t(le32(p + 4)) << 32); }
inline void put_le32(Bytes &out, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) out += static_cast<char>((v >> (8 * i)) & 0xff);
}
inline void put_le64(Bytes &out, std::uint64_t v) {
    for (int i = 0; i < 8; ++i) out += static_cast<char>((v >> (8 * i)) & 0xff);
}
inline const unsigned char *octets(const Bytes &b) { return reinterpret_cast<const unsigned char *>(b.data()); }
} // namespace detail

// ---- SHA-3 ------------------------------------------------------------------------

namespace detail {

inline void keccak_f(std::uint64_t (&st)[25]) {
    static const std::uint64_t rc[24] = {
        0x0000000000000001ULL, 0x0000000000008082ULL, 0x800000000000808aULL, 0x8000000080008000ULL,
        0x000000000000808bULL, 0x0000000080000001ULL, 0x8000000080008081ULL, 0x8000000000008009ULL,
        0x000000000000008aULL, 0x0000000000000088ULL, 0x0000000080008009ULL, 0x000000008000000aULL,
        0x000000008000808bULL, 0x800000000000008bULL, 0x8000000000008089ULL, 0x8000000000008003ULL,
        0x8000000000008002ULL, 0x8000000000000080ULL, 0x000000000000800aULL, 0x800000008000000aULL,
        0x8000000080008081ULL, 0x8000000000008080ULL, 0x0000000080000001ULL, 0x8000000080008008ULL};
    static const int rotc[24] = {1, 3, 6, 10, 15, 21, 28, 36, 45, 55, 2, 14, 27, 41, 56, 8, 25, 43, 62, 18, 39, 61, 20, 44};
    static const int piln[24] = {10, 7, 11, 17, 18, 3, 5, 16, 8, 21, 24, 4, 15, 23, 19, 13, 12, 2, 20, 14, 22, 9, 6, 1};
    std::uint64_t bc[5];
    for (int round = 0; round < 24; ++round) {
        for (int i = 0; i < 5; ++i) bc[i] = st[i] ^ st[i + 5] ^ st[i + 10] ^ st[i + 15] ^ st[i + 20];
        for (int i = 0; i < 5; ++i) {
            std::uint64_t t = bc[(i + 4) % 5] ^ rotl64(bc[(i + 1) % 5], 1);
            for (int j = 0; j < 25; j += 5) st[j + i] ^= t;
        }
        std::uint64_t t = st[1];
        for (int i = 0; i < 24; ++i) {
            int j = piln[i];
            bc[0] = st[j];
            st[j] = rotl64(t, rotc[i]);
            t = bc[0];
        }
        for (int j = 0; j < 25; j += 5) {
            for (int i = 0; i < 5; ++i) bc[i] = st[j + i];
            for (int i = 0; i < 5; ++i) st[j + i] ^= (~bc[(i + 1) % 5]) & bc[(i + 2) % 5];
        }
        st[0] ^= rc[round];
    }
}

// SHA3-n: a sponge with a rate of 200 - 2n/8 octets and the domain bits 01.
inline Bytes sha3(const Bytes &msg, std::size_t digest) {
    std::uint64_t st[25] = {0};
    const std::size_t rate = 200 - 2 * digest;
    Bytes m = msg;
    m += static_cast<char>(0x06);
    while (m.size() % rate) m += '\0';
    m.back() = static_cast<char>(static_cast<unsigned char>(m.back()) | 0x80);
    for (std::size_t off = 0; off < m.size(); off += rate) {
        for (std::size_t i = 0; i < rate / 8; ++i) st[i] ^= le64(octets(m) + off + 8 * i);
        keccak_f(st);
    }
    Bytes out;
    for (std::size_t i = 0; out.size() < digest; ++i) put_le64(out, st[i]);
    out.resize(digest);
    return out;
}

} // namespace detail

inline Bytes sha3_224(const Bytes &msg) { return detail::sha3(msg, 28); }
inline Bytes sha3_256(const Bytes &msg) { return detail::sha3(msg, 32); }
inline Bytes sha3_384(const Bytes &msg) { return detail::sha3(msg, 48); }
inline Bytes sha3_512(const Bytes &msg) { return detail::sha3(msg, 64); }

// ---- PBKDF2 ------------------------------------------------------------------------

// PBKDF2 with HMAC over `hash` (of `block` octets), giving `length` octets.
inline Bytes pbkdf2(Hash hash, std::size_t block, const Bytes &password, const Bytes &salt, std::uint32_t iterations,
                    std::size_t length) {
    // HMAC's padded keys are the same in every round: prepare them once.
    Bytes k = password.size() > block ? hash(password) : password;
    k.resize(block, '\0');
    Bytes ipad(block, '\0'), opad(block, '\0');
    for (std::size_t i = 0; i < block; ++i) {
        ipad[i] = static_cast<char>(k[i] ^ 0x36);
        opad[i] = static_cast<char>(k[i] ^ 0x5c);
    }
    auto mac = [&](const Bytes &msg) { return hash(opad + hash(ipad + msg)); };
    Bytes out;
    for (std::uint32_t n = 1; out.size() < length; ++n) {
        Bytes index;
        detail::put_be32(index, n);
        Bytes u = mac(salt + index), t = u;
        for (std::uint32_t i = 1; i < iterations; ++i) {
            u = mac(u);
            for (std::size_t j = 0; j < t.size(); ++j) t[j] = static_cast<char>(t[j] ^ u[j]);
        }
        out += t;
    }
    out.resize(length);
    return out;
}

// ---- scrypt ----------------------------------------------------------------------

namespace detail {

inline void salsa20_8(std::uint32_t (&b)[16]) {
    std::uint32_t x[16];
    for (int i = 0; i < 16; ++i) x[i] = b[i];
    auto r = [](std::uint32_t a, int n) { return (a << n) | (a >> (32 - n)); };
    for (int i = 0; i < 8; i += 2) {
        x[4] ^= r(x[0] + x[12], 7), x[8] ^= r(x[4] + x[0], 9);
        x[12] ^= r(x[8] + x[4], 13), x[0] ^= r(x[12] + x[8], 18);
        x[9] ^= r(x[5] + x[1], 7), x[13] ^= r(x[9] + x[5], 9);
        x[1] ^= r(x[13] + x[9], 13), x[5] ^= r(x[1] + x[13], 18);
        x[14] ^= r(x[10] + x[6], 7), x[2] ^= r(x[14] + x[10], 9);
        x[6] ^= r(x[2] + x[14], 13), x[10] ^= r(x[6] + x[2], 18);
        x[3] ^= r(x[15] + x[11], 7), x[7] ^= r(x[3] + x[15], 9);
        x[11] ^= r(x[7] + x[3], 13), x[15] ^= r(x[11] + x[7], 18);
        x[1] ^= r(x[0] + x[3], 7), x[2] ^= r(x[1] + x[0], 9);
        x[3] ^= r(x[2] + x[1], 13), x[0] ^= r(x[3] + x[2], 18);
        x[6] ^= r(x[5] + x[4], 7), x[7] ^= r(x[6] + x[5], 9);
        x[4] ^= r(x[7] + x[6], 13), x[5] ^= r(x[4] + x[7], 18);
        x[11] ^= r(x[10] + x[9], 7), x[8] ^= r(x[11] + x[10], 9);
        x[9] ^= r(x[8] + x[11], 13), x[10] ^= r(x[9] + x[8], 18);
        x[12] ^= r(x[15] + x[14], 7), x[13] ^= r(x[12] + x[15], 9);
        x[14] ^= r(x[13] + x[12], 13), x[15] ^= r(x[14] + x[13], 18);
    }
    for (int i = 0; i < 16; ++i) b[i] += x[i];
}

// scryptBlockMix: `b` and `out` are 2r blocks of 16 words.
inline void block_mix(const std::uint32_t *b, std::uint32_t *out, std::size_t r) {
    std::uint32_t x[16];
    for (int i = 0; i < 16; ++i) x[i] = b[(2 * r - 1) * 16 + i];
    for (std::size_t i = 0; i < 2 * r; ++i) {
        for (int k = 0; k < 16; ++k) x[k] ^= b[i * 16 + k];
        salsa20_8(x);
        std::uint32_t *y = out + ((i % 2) * r + i / 2) * 16; // even blocks first, then odd
        for (int k = 0; k < 16; ++k) y[k] = x[k];
    }
}

// scryptROMix on 128r octets of b.
inline void ro_mix(unsigned char *b, std::size_t r, std::uint64_t n) {
    const std::size_t words = 32 * r;
    std::vector<std::uint32_t> x(words), y(words), v(words * n);
    for (std::size_t k = 0; k < words; ++k) x[k] = le32(b + 4 * k);
    for (std::uint64_t i = 0; i < n; ++i) {
        std::copy(x.begin(), x.end(), v.begin() + static_cast<std::ptrdiff_t>(i * words));
        block_mix(x.data(), y.data(), r);
        x.swap(y);
    }
    for (std::uint64_t i = 0; i < n; ++i) {
        std::uint64_t j = x[(2 * r - 1) * 16] & (n - 1); // Integerify, for n a power of 2
        for (std::size_t k = 0; k < words; ++k) x[k] ^= v[j * words + k];
        block_mix(x.data(), y.data(), r);
        x.swap(y);
    }
    for (std::size_t k = 0; k < words; ++k) {
        for (int s = 0; s < 4; ++s) b[4 * k + s] = static_cast<unsigned char>(x[k] >> (8 * s));
    }
}

} // namespace detail

// n: the CPU and memory cost, a power of 2; r: the block size; p: parallelization.
inline Bytes scrypt(const Bytes &password, const Bytes &salt, std::uint64_t n, std::size_t r, std::size_t p,
                    std::size_t length) {
    Bytes b = pbkdf2(sha256, 64, password, salt, 1, p * 128 * r);
    for (std::size_t i = 0; i < p; ++i) {
        detail::ro_mix(reinterpret_cast<unsigned char *>(&b[i * 128 * r]), r, n);
    }
    return pbkdf2(sha256, 64, password, b, 1, length);
}

// ---- BLAKE2b ---------------------------------------------------------------------

namespace detail {

constexpr std::uint64_t blake2b_iv[8] = {0x6a09e667f3bcc908ULL, 0xbb67ae8584caa73bULL, 0x3c6ef372fe94f82bULL,
                                          0xa54ff53a5f1d36f1ULL, 0x510e527fade682d1ULL, 0x9b05688c2b3e6c1fULL,
                                          0x1f83d9abfb41bd6bULL, 0x5be0cd19137e2179ULL};

inline void blake2b_compress(std::uint64_t (&h)[8], const unsigned char *block, std::uint64_t count, bool last) {
    static const unsigned char sigma[10][16] = {
        {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15}, {14, 10, 4, 8, 9, 15, 13, 6, 1, 12, 0, 2, 11, 7, 5, 3},
        {11, 8, 12, 0, 5, 2, 15, 13, 10, 14, 3, 6, 7, 1, 9, 4}, {7, 9, 3, 1, 13, 12, 11, 14, 2, 6, 5, 10, 4, 0, 15, 8},
        {9, 0, 5, 7, 2, 4, 10, 15, 14, 1, 11, 12, 6, 8, 3, 13}, {2, 12, 6, 10, 0, 11, 8, 3, 4, 13, 7, 5, 15, 14, 1, 9},
        {12, 5, 1, 15, 14, 13, 4, 10, 0, 7, 6, 3, 9, 2, 8, 11}, {13, 11, 7, 14, 12, 1, 3, 9, 5, 0, 15, 4, 8, 6, 2, 10},
        {6, 15, 14, 9, 11, 3, 0, 8, 12, 2, 13, 7, 1, 4, 10, 5}, {10, 2, 8, 4, 7, 6, 1, 5, 15, 11, 9, 14, 3, 12, 13, 0}};
    std::uint64_t m[16], v[16];
    for (int i = 0; i < 16; ++i) m[i] = le64(block + 8 * i);
    for (int i = 0; i < 8; ++i) v[i] = h[i], v[i + 8] = blake2b_iv[i];
    v[12] ^= count; // messages here are shorter than 2^64 octets
    if (last) v[14] = ~v[14];
    auto g = [&v](int a, int b, int c, int d, std::uint64_t x, std::uint64_t y) {
        v[a] = v[a] + v[b] + x;
        v[d] = rotr64(v[d] ^ v[a], 32);
        v[c] = v[c] + v[d];
        v[b] = rotr64(v[b] ^ v[c], 24);
        v[a] = v[a] + v[b] + y;
        v[d] = rotr64(v[d] ^ v[a], 16);
        v[c] = v[c] + v[d];
        v[b] = rotr64(v[b] ^ v[c], 63);
    };
    for (int round = 0; round < 12; ++round) {
        const unsigned char *s = sigma[round % 10];
        g(0, 4, 8, 12, m[s[0]], m[s[1]]);
        g(1, 5, 9, 13, m[s[2]], m[s[3]]);
        g(2, 6, 10, 14, m[s[4]], m[s[5]]);
        g(3, 7, 11, 15, m[s[6]], m[s[7]]);
        g(0, 5, 10, 15, m[s[8]], m[s[9]]);
        g(1, 6, 11, 12, m[s[10]], m[s[11]]);
        g(2, 7, 8, 13, m[s[12]], m[s[13]]);
        g(3, 4, 9, 14, m[s[14]], m[s[15]]);
    }
    for (int i = 0; i < 8; ++i) h[i] ^= v[i] ^ v[i + 8];
}

} // namespace detail

// Unkeyed BLAKE2b with an output of 1 to 64 octets.
inline Bytes blake2b(const Bytes &msg, std::size_t length) {
    std::uint64_t h[8];
    for (int i = 0; i < 8; ++i) h[i] = detail::blake2b_iv[i];
    h[0] ^= 0x01010000ULL ^ length;
    std::size_t off = 0;
    while (msg.size() - off > 128) { // the last block, even a full one, is compressed as the last
        off += 128;
        detail::blake2b_compress(h, detail::octets(msg) + off - 128, off, false);
    }
    unsigned char last[128] = {0};
    for (std::size_t i = off; i < msg.size(); ++i) last[i - off] = static_cast<unsigned char>(msg[i]);
    detail::blake2b_compress(h, last, msg.size(), true);
    Bytes out;
    for (int i = 0; i < 8; ++i) detail::put_le64(out, h[i]);
    out.resize(length);
    return out;
}

// ---- Argon2 -------------------------------------------------------------------------

enum class Argon2Type { d = 0, i = 1, id = 2 };

namespace detail {

// H': BLAKE2b extended to any length.
inline Bytes argon2_hash(const Bytes &x, std::uint32_t length) {
    Bytes in;
    put_le32(in, length);
    in += x;
    if (length <= 64) return blake2b(in, length);
    Bytes out, v = blake2b(in, 64);
    std::uint32_t r = (length + 31) / 32 - 2;
    for (std::uint32_t i = 1; i < r; ++i) {
        out += v.substr(0, 32);
        v = blake2b(v, 64);
    }
    out += v.substr(0, 32);
    out += blake2b(v, length - 32 * r);
    return out;
}

struct Argon2Block {
    std::uint64_t v[128];
};

inline void argon2_round(std::uint64_t *v, int a0, int a1, int a2, int a3, int a4, int a5, int a6, int a7, int a8,
                         int a9, int a10, int a11, int a12, int a13, int a14, int a15) {
    auto gb = [v](int a, int b, int c, int d) {
        auto mul = [](std::uint64_t x, std::uint64_t y) { return 2 * (x & 0xffffffffULL) * (y & 0xffffffffULL); };
        v[a] = v[a] + v[b] + mul(v[a], v[b]);
        v[d] = rotr64(v[d] ^ v[a], 32);
        v[c] = v[c] + v[d] + mul(v[c], v[d]);
        v[b] = rotr64(v[b] ^ v[c], 24);
        v[a] = v[a] + v[b] + mul(v[a], v[b]);
        v[d] = rotr64(v[d] ^ v[a], 16);
        v[c] = v[c] + v[d] + mul(v[c], v[d]);
        v[b] = rotr64(v[b] ^ v[c], 63);
    };
    gb(a0, a4, a8, a12);
    gb(a1, a5, a9, a13);
    gb(a2, a6, a10, a14);
    gb(a3, a7, a11, a15);
    gb(a0, a5, a10, a15);
    gb(a1, a6, a11, a12);
    gb(a2, a7, a8, a13);
    gb(a3, a4, a9, a14);
}

// next = G(prev, ref), or next ^= G(prev, ref) with `with_xor`.
inline void argon2_fill(const Argon2Block &prev, const Argon2Block &ref, Argon2Block &next, bool with_xor) {
    Argon2Block r, t;
    for (int i = 0; i < 128; ++i) r.v[i] = prev.v[i] ^ ref.v[i];
    t = r;
    if (with_xor) {
        for (int i = 0; i < 128; ++i) t.v[i] ^= next.v[i];
    }
    std::uint64_t *v = r.v;
    for (int i = 0; i < 8; ++i) {
        int b = 16 * i;
        argon2_round(v, b, b + 1, b + 2, b + 3, b + 4, b + 5, b + 6, b + 7, b + 8, b + 9, b + 10, b + 11, b + 12,
                     b + 13, b + 14, b + 15);
    }
    for (int i = 0; i < 8; ++i) {
        int b = 2 * i;
        argon2_round(v, b, b + 1, b + 16, b + 17, b + 32, b + 33, b + 48, b + 49, b + 64, b + 65, b + 80, b + 81,
                     b + 96, b + 97, b + 112, b + 113);
    }
    for (int i = 0; i < 128; ++i) next.v[i] = t.v[i] ^ r.v[i];
}

} // namespace detail

// Argon2 with no secret and no associated data. memory is in KiB (blocks);
// version is 0x10 or 0x13.
inline Bytes argon2(Argon2Type type, std::uint32_t version, const Bytes &password, const Bytes &salt,
                    std::uint32_t memory, std::uint32_t iterations, std::uint32_t lanes, std::uint32_t length) {
    using detail::Argon2Block;
    Bytes h0in;
    detail::put_le32(h0in, lanes);
    detail::put_le32(h0in, length);
    detail::put_le32(h0in, memory);
    detail::put_le32(h0in, iterations);
    detail::put_le32(h0in, version);
    detail::put_le32(h0in, static_cast<std::uint32_t>(type));
    detail::put_le32(h0in, static_cast<std::uint32_t>(password.size()));
    h0in += password;
    detail::put_le32(h0in, static_cast<std::uint32_t>(salt.size()));
    h0in += salt;
    detail::put_le32(h0in, 0); // secret
    detail::put_le32(h0in, 0); // associated data
    Bytes h0 = blake2b(h0in, 64);

    std::uint32_t blocks = memory < 8 * lanes ? 8 * lanes : memory;
    const std::uint32_t segment = blocks / (lanes * 4), lane_length = segment * 4;
    blocks = lane_length * lanes;
    std::vector<Argon2Block> mem(blocks);
    auto load = [](Argon2Block &b, const Bytes &bytes) {
        for (int i = 0; i < 128; ++i) b.v[i] = detail::le64(detail::octets(bytes) + 8 * i);
    };
    for (std::uint32_t l = 0; l < lanes; ++l) {
        for (std::uint32_t k = 0; k < 2; ++k) {
            Bytes in = h0;
            detail::put_le32(in, k);
            detail::put_le32(in, l);
            load(mem[l * lane_length + k], detail::argon2_hash(in, 1024));
        }
    }

    Argon2Block zero{}, input{}, address{};
    for (std::uint32_t pass = 0; pass < iterations; ++pass) {
        for (std::uint32_t slice = 0; slice < 4; ++slice) {
            for (std::uint32_t lane = 0; lane < lanes; ++lane) {
                bool independent = type == Argon2Type::i || (type == Argon2Type::id && pass == 0 && slice < 2);
                auto next_addresses = [&] {
                    input.v[6]++;
                    detail::argon2_fill(zero, input, address, false);
                    detail::argon2_fill(zero, address, address, false);
                };
                if (independent) {
                    input = Argon2Block{};
                    input.v[0] = pass, input.v[1] = lane, input.v[2] = slice;
                    input.v[3] = blocks, input.v[4] = iterations, input.v[5] = static_cast<std::uint64_t>(type);
                }
                std::uint32_t start = 0;
                if (pass == 0 && slice == 0) {
                    start = 2;
                    if (independent) next_addresses();
                }
                std::uint32_t cur = lane * lane_length + slice * segment + start;
                std::uint32_t prev = cur % lane_length == 0 ? cur + lane_length - 1 : cur - 1;
                for (std::uint32_t i = start; i < segment; ++i, ++cur, ++prev) {
                    if (cur % lane_length == 1) prev = cur - 1;
                    std::uint64_t rnd;
                    if (independent) {
                        if (i % 128 == 0) next_addresses();
                        rnd = address.v[i % 128];
                    } else {
                        rnd = mem[prev].v[0];
                    }
                    std::uint32_t ref_lane = static_cast<std::uint32_t>((rnd >> 32) % lanes);
                    if (pass == 0 && slice == 0) ref_lane = lane;
                    bool same = ref_lane == lane;
                    std::uint64_t area;
                    if (pass == 0) {
                        if (slice == 0) area = i - 1;
                        else area = std::uint64_t(slice) * segment + (same ? i - 1 : (i == 0 ? std::uint64_t(-1) : 0));
                    } else {
                        area = lane_length - segment + (same ? std::uint64_t(i) - 1 : (i == 0 ? std::uint64_t(-1) : 0));
                    }
                    area &= 0xffffffffULL; // the reference computes this in 32 bits
                    std::uint64_t rel = rnd & 0xffffffffULL;
                    rel = (rel * rel) >> 32;
                    rel = area - 1 - ((area * rel) >> 32);
                    std::uint64_t first = pass == 0 || slice == 3 ? 0 : std::uint64_t(slice + 1) * segment;
                    std::uint32_t ref = static_cast<std::uint32_t>((first + rel) % lane_length);
                    bool with_xor = version != 0x10 && pass != 0;
                    detail::argon2_fill(mem[prev], mem[ref_lane * lane_length + ref], mem[cur], with_xor);
                }
            }
        }
    }

    Argon2Block last = mem[lane_length - 1];
    for (std::uint32_t l = 1; l < lanes; ++l) {
        for (int i = 0; i < 128; ++i) last.v[i] ^= mem[l * lane_length + lane_length - 1].v[i];
    }
    Bytes c;
    for (int i = 0; i < 128; ++i) detail::put_le64(c, last.v[i]);
    return detail::argon2_hash(c, length);
}

} // namespace crypto
} // namespace security
} // namespace coil
