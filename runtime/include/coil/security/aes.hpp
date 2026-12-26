// AES (FIPS 197) in CBC with PKCS#5 padding and in GCM (SP 800-38D), for
// coil.security's Encryptors. The tables are computed, not typed in.
#pragma once

#include <coil/security/crypto.hpp>

#include <cstdint>
#include <string>

namespace coil {
namespace security {
namespace crypto {

namespace detail {

inline unsigned char gmul(unsigned char a, unsigned char b) {
    unsigned char p = 0;
    while (b) {
        if (b & 1) p ^= a;
        a = static_cast<unsigned char>((a << 1) ^ ((a & 0x80) ? 0x1b : 0));
        b >>= 1;
    }
    return p;
}

struct AesTables {
    unsigned char sbox[256], inv[256];
    AesTables() {
        for (int x = 0; x < 256; ++x) {
            // The multiplicative inverse, x^254, then the affine map.
            unsigned char y = 1, base = static_cast<unsigned char>(x);
            for (int e = 254; e; e >>= 1) {
                if (e & 1) y = gmul(y, base);
                base = gmul(base, base);
            }
            if (x == 0) y = 0;
            auto rot = [y](int n) { return static_cast<unsigned char>((y << n) | (y >> (8 - n))); };
            unsigned char s = static_cast<unsigned char>(y ^ rot(1) ^ rot(2) ^ rot(3) ^ rot(4) ^ 0x63);
            sbox[x] = s;
            inv[s] = static_cast<unsigned char>(x);
        }
    }
};

inline const AesTables &aes_tables() {
    static const AesTables t;
    return t;
}

} // namespace detail

// A 128-, 192- or 256-bit key, expanded.
class Aes {
public:
    explicit Aes(const Bytes &key) {
        const auto &t = detail::aes_tables();
        const std::size_t nk = key.size() / 4;
        rounds_ = static_cast<int>(nk) + 6;
        const std::size_t words = 4 * (static_cast<std::size_t>(rounds_) + 1);
        for (std::size_t i = 0; i < key.size(); ++i) rk_[i] = static_cast<unsigned char>(key[i]);
        unsigned char rcon = 1;
        for (std::size_t i = nk; i < words; ++i) {
            unsigned char w[4];
            for (int k = 0; k < 4; ++k) w[k] = rk_[4 * (i - 1) + k];
            if (i % nk == 0) {
                unsigned char first = w[0];
                w[0] = static_cast<unsigned char>(t.sbox[w[1]] ^ rcon);
                w[1] = t.sbox[w[2]];
                w[2] = t.sbox[w[3]];
                w[3] = t.sbox[first];
                rcon = detail::gmul(rcon, 2);
            } else if (nk > 6 && i % nk == 4) {
                for (auto &b : w) b = t.sbox[b];
            }
            for (int k = 0; k < 4; ++k) rk_[4 * i + k] = static_cast<unsigned char>(rk_[4 * (i - nk) + k] ^ w[k]);
        }
    }

    void encrypt(unsigned char (&s)[16]) const {
        const auto &t = detail::aes_tables();
        add_key(s, 0);
        for (int round = 1; round <= rounds_; ++round) {
            for (auto &b : s) b = t.sbox[b];
            shift_rows(s);
            if (round != rounds_) mix_columns(s);
            add_key(s, round);
        }
    }

    void decrypt(unsigned char (&s)[16]) const {
        const auto &t = detail::aes_tables();
        add_key(s, rounds_);
        for (int round = rounds_ - 1; round >= 0; --round) {
            inv_shift_rows(s);
            for (auto &b : s) b = t.inv[b];
            add_key(s, round);
            if (round != 0) inv_mix_columns(s);
        }
    }

private:
    void add_key(unsigned char (&s)[16], int round) const {
        for (int i = 0; i < 16; ++i) s[i] ^= rk_[16 * round + i];
    }
    // Byte r + 4c is row r of column c.
    static void shift_rows(unsigned char (&s)[16]) {
        unsigned char o[16];
        for (int i = 0; i < 16; ++i) o[i] = s[i];
        for (int r = 1; r < 4; ++r) {
            for (int c = 0; c < 4; ++c) s[r + 4 * c] = o[r + 4 * ((c + r) % 4)];
        }
    }
    static void inv_shift_rows(unsigned char (&s)[16]) {
        unsigned char o[16];
        for (int i = 0; i < 16; ++i) o[i] = s[i];
        for (int r = 1; r < 4; ++r) {
            for (int c = 0; c < 4; ++c) s[r + 4 * ((c + r) % 4)] = o[r + 4 * c];
        }
    }
    static void mix_columns(unsigned char (&s)[16]) {
        using detail::gmul;
        for (int c = 0; c < 4; ++c) {
            unsigned char *a = s + 4 * c, a0 = a[0], a1 = a[1], a2 = a[2], a3 = a[3];
            a[0] = static_cast<unsigned char>(gmul(a0, 2) ^ gmul(a1, 3) ^ a2 ^ a3);
            a[1] = static_cast<unsigned char>(a0 ^ gmul(a1, 2) ^ gmul(a2, 3) ^ a3);
            a[2] = static_cast<unsigned char>(a0 ^ a1 ^ gmul(a2, 2) ^ gmul(a3, 3));
            a[3] = static_cast<unsigned char>(gmul(a0, 3) ^ a1 ^ a2 ^ gmul(a3, 2));
        }
    }
    static void inv_mix_columns(unsigned char (&s)[16]) {
        using detail::gmul;
        for (int c = 0; c < 4; ++c) {
            unsigned char *a = s + 4 * c, a0 = a[0], a1 = a[1], a2 = a[2], a3 = a[3];
            a[0] = static_cast<unsigned char>(gmul(a0, 14) ^ gmul(a1, 11) ^ gmul(a2, 13) ^ gmul(a3, 9));
            a[1] = static_cast<unsigned char>(gmul(a0, 9) ^ gmul(a1, 14) ^ gmul(a2, 11) ^ gmul(a3, 13));
            a[2] = static_cast<unsigned char>(gmul(a0, 13) ^ gmul(a1, 9) ^ gmul(a2, 14) ^ gmul(a3, 11));
            a[3] = static_cast<unsigned char>(gmul(a0, 11) ^ gmul(a1, 13) ^ gmul(a2, 9) ^ gmul(a3, 14));
        }
    }

    unsigned char rk_[240] = {0};
    int rounds_ = 0;
};

// ---- CBC -------------------------------------------------------------------------

inline Bytes aes_cbc_encrypt(const Bytes &key, const Bytes &iv, const Bytes &plain) {
    Aes aes(key);
    Bytes m = plain;
    const std::size_t pad = 16 - m.size() % 16;
    m.append(pad, static_cast<char>(pad));
    unsigned char chain[16];
    for (int i = 0; i < 16; ++i) chain[i] = static_cast<unsigned char>(iv[i]);
    Bytes out;
    for (std::size_t off = 0; off < m.size(); off += 16) {
        for (int i = 0; i < 16; ++i) chain[i] ^= static_cast<unsigned char>(m[off + i]);
        aes.encrypt(chain);
        out.append(reinterpret_cast<const char *>(chain), 16);
    }
    return out;
}

// False for a wrong key or damaged text: the padding doesn't check out.
inline bool aes_cbc_decrypt(const Bytes &key, const Bytes &iv, const Bytes &cipher, Bytes &plain) {
    plain.clear();
    if (cipher.empty() || cipher.size() % 16) return false;
    Aes aes(key);
    unsigned char prev[16], block[16];
    for (int i = 0; i < 16; ++i) prev[i] = static_cast<unsigned char>(iv[i]);
    for (std::size_t off = 0; off < cipher.size(); off += 16) {
        for (int i = 0; i < 16; ++i) block[i] = static_cast<unsigned char>(cipher[off + i]);
        aes.decrypt(block);
        for (int i = 0; i < 16; ++i) {
            plain += static_cast<char>(block[i] ^ prev[i]);
            prev[i] = static_cast<unsigned char>(cipher[off + i]);
        }
    }
    const unsigned char pad = static_cast<unsigned char>(plain.back());
    if (pad < 1 || pad > 16) return false;
    for (std::size_t i = plain.size() - pad; i < plain.size(); ++i) {
        if (static_cast<unsigned char>(plain[i]) != pad) return false;
    }
    plain.resize(plain.size() - pad);
    return true;
}

// ---- GCM -------------------------------------------------------------------------

namespace detail {

struct Block128 {
    std::uint64_t hi = 0, lo = 0;
};

inline Block128 load128(const unsigned char *p) {
    Block128 b;
    for (int i = 0; i < 8; ++i) b.hi = (b.hi << 8) | p[i];
    for (int i = 8; i < 16; ++i) b.lo = (b.lo << 8) | p[i];
    return b;
}
inline void store128(Block128 b, unsigned char *p) {
    for (int i = 7; i >= 0; --i, b.hi >>= 8) p[i] = static_cast<unsigned char>(b.hi);
    for (int i = 15; i >= 8; --i, b.lo >>= 8) p[i] = static_cast<unsigned char>(b.lo);
}

// Multiplication in GF(2^128), GCM's bit order.
inline Block128 gf_mul(Block128 x, Block128 y) {
    Block128 z, v = y;
    for (int i = 0; i < 128; ++i) {
        std::uint64_t bit = i < 64 ? (x.hi >> (63 - i)) & 1 : (x.lo >> (127 - i)) & 1;
        if (bit) z.hi ^= v.hi, z.lo ^= v.lo;
        bool carry = v.lo & 1;
        v.lo = (v.lo >> 1) | (v.hi << 63);
        v.hi >>= 1;
        if (carry) v.hi ^= 0xe100000000000000ULL;
    }
    return z;
}

// GHASH of `data`, zero-padded to whole blocks, continuing from `y`.
inline Block128 ghash(Block128 h, Block128 y, const Bytes &data) {
    for (std::size_t off = 0; off < data.size(); off += 16) {
        unsigned char b[16] = {0};
        for (std::size_t i = 0; i < 16 && off + i < data.size(); ++i) b[i] = static_cast<unsigned char>(data[off + i]);
        Block128 x = load128(b);
        y.hi ^= x.hi, y.lo ^= x.lo;
        y = gf_mul(y, h);
    }
    return y;
}

inline Block128 lengths(std::uint64_t a_octets, std::uint64_t c_octets) { return {a_octets * 8, c_octets * 8}; }

inline void inc32(unsigned char (&ctr)[16]) {
    for (int i = 15; i >= 12; --i) {
        if (++ctr[i]) break;
    }
}

} // namespace detail

// With no associated data, as Spring's encryptors use none.
class AesGcm {
public:
    AesGcm(const Bytes &key, const Bytes &iv) : aes_(key) {
        unsigned char zero[16] = {0};
        aes_.encrypt(zero);
        h_ = detail::load128(zero);
        if (iv.size() == 12) {
            for (int i = 0; i < 12; ++i) j0_[i] = static_cast<unsigned char>(iv[i]);
            j0_[15] = 1;
        } else {
            detail::Block128 y = detail::ghash(h_, {}, iv);
            detail::Block128 len = detail::lengths(0, iv.size());
            y.hi ^= len.hi, y.lo ^= len.lo;
            detail::store128(detail::gf_mul(y, h_), j0_);
        }
    }

    // Ciphertext and then the 16-octet tag.
    // aad: authenticated with it, but not part of it (a TLS record's header).
    Bytes encrypt(const Bytes &plain, const Bytes &aad = {}) const {
        Bytes c = ctr(plain);
        return c + tag(c, aad);
    }

    // False if the tag doesn't match: a wrong key or damaged text.
    bool decrypt(const Bytes &sealed, Bytes &plain, const Bytes &aad = {}) const {
        plain.clear();
        if (sealed.size() < 16) return false;
        Bytes c = sealed.substr(0, sealed.size() - 16), expected = tag(c, aad);
        unsigned char diff = 0;
        for (int i = 0; i < 16; ++i) diff = static_cast<unsigned char>(diff | (expected[i] ^ sealed[c.size() + i]));
        if (diff) return false;
        plain = ctr(c);
        return true;
    }

private:
    Bytes ctr(const Bytes &in) const {
        unsigned char counter[16];
        for (int i = 0; i < 16; ++i) counter[i] = j0_[i];
        Bytes out = in;
        for (std::size_t off = 0; off < in.size(); off += 16) {
            detail::inc32(counter);
            unsigned char ks[16];
            for (int i = 0; i < 16; ++i) ks[i] = counter[i];
            aes_.encrypt(ks);
            for (std::size_t i = 0; i < 16 && off + i < in.size(); ++i) out[off + i] = static_cast<char>(out[off + i] ^ ks[i]);
        }
        return out;
    }
    Bytes tag(const Bytes &cipher, const Bytes &aad) const {
        detail::Block128 s = detail::ghash(h_, detail::ghash(h_, {}, aad), cipher), len = detail::lengths(aad.size(), cipher.size());
        s.hi ^= len.hi, s.lo ^= len.lo;
        s = detail::gf_mul(s, h_);
        unsigned char ek[16];
        for (int i = 0; i < 16; ++i) ek[i] = j0_[i];
        aes_.encrypt(ek);
        unsigned char t[16];
        detail::store128(s, t);
        for (int i = 0; i < 16; ++i) t[i] ^= ek[i];
        return Bytes(reinterpret_cast<const char *>(t), 16);
    }

    Aes aes_;
    detail::Block128 h_;
    unsigned char j0_[16] = {0};
};

} // namespace crypto
} // namespace security
} // namespace coil
