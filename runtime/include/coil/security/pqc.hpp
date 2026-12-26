#pragma once

// Post-quantum cryptography: ML-KEM (FIPS 203) and ML-DSA (FIPS 204), on SHAKE
// (FIPS 202). Arithmetic on secrets has no branches, table lookups or
// divisions that depend on them. (ML-DSA's rejection loop does, by design.)

#include <coil/security/crypto.hpp>
#include <coil/security/kdf.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace coil {
namespace security {
namespace crypto {

// A sponge over Keccak-f[1600]: absorb, then squeeze as much as needed.
class Keccak {
public:
    Keccak(std::size_t rate, unsigned char suffix) : rate_(rate), suffix_(suffix) {}
    static Keccak shake128() { return {168, 0x1f}; }
    static Keccak shake256() { return {136, 0x1f}; }

    Keccak &absorb(const unsigned char *p, std::size_t n) {
        while (n--) add(*p++);
        return *this;
    }
    Keccak &absorb(const Bytes &b) { return absorb(reinterpret_cast<const unsigned char *>(b.data()), b.size()); }
    Keccak &absorb_byte(unsigned v) {
        add(static_cast<unsigned char>(v));
        return *this;
    }

    unsigned char next() {
        if (!squeezing_) {
            lane(pos_, suffix_);
            lane(rate_ - 1, 0x80);
            permute();
            pos_ = 0;
            squeezing_ = true;
        } else if (pos_ == rate_) {
            permute();
            pos_ = 0;
        }
        unsigned char v = static_cast<unsigned char>(s_[pos_ / 8] >> (8 * (pos_ % 8)));
        pos_++;
        return v;
    }
    Bytes squeeze(std::size_t n) {
        Bytes out;
        out.reserve(n);
        while (n--) out.push_back(static_cast<Bytes::value_type>(next()));
        return out;
    }

private:
    void lane(std::size_t at, unsigned char v) { s_[at / 8] ^= static_cast<std::uint64_t>(v) << (8 * (at % 8)); }
    void add(unsigned char v) {
        lane(pos_++, v);
        if (pos_ == rate_) {
            permute();
            pos_ = 0;
        }
    }
    void permute() { detail::keccak_f(s_); }

    std::uint64_t s_[25] = {};
    std::size_t rate_, pos_ = 0;
    unsigned char suffix_;
    bool squeezing_ = false;
};

namespace pqc {

using Poly = std::array<std::int32_t, 256>;
using PolyVec = std::vector<Poly>;

inline const unsigned char *raw(const Bytes &b) { return reinterpret_cast<const unsigned char *>(b.data()); }
inline Bytes part(const Bytes &b, std::size_t at, std::size_t n) {
    return Bytes(b.begin() + static_cast<std::ptrdiff_t>(at), b.begin() + static_cast<std::ptrdiff_t>(at + n));
}
inline Bytes cat(std::initializer_list<const Bytes *> parts) {
    Bytes out;
    for (const Bytes *p : parts) out.insert(out.end(), p->begin(), p->end());
    return out;
}
inline Bytes shake256(std::initializer_list<const Bytes *> parts, std::size_t n) {
    Keccak k = Keccak::shake256();
    for (const Bytes *p : parts) k.absorb(*p);
    return k.squeeze(n);
}
// 0 if equal; takes the same time wherever they differ. The sizes are public.
inline unsigned differ(const Bytes &a, const Bytes &b) {
    if (a.size() != b.size()) return 1;
    unsigned d = 0;
    for (std::size_t i = 0; i < a.size(); i++) d |= static_cast<unsigned>(raw(a)[i] ^ raw(b)[i]);
    return d;
}

// Values of `bits` bits each, the lowest bit first.
inline void pack(Bytes &out, const Poly &p, int bits) {
    std::uint64_t acc = 0;
    int have = 0;
    for (std::int32_t v : p) {
        acc |= static_cast<std::uint64_t>(static_cast<std::uint32_t>(v)) << have;
        for (have += bits; have >= 8; have -= 8, acc >>= 8) out.push_back(static_cast<Bytes::value_type>(acc & 0xff));
    }
}
inline Poly unpack(const unsigned char *in, int bits) {
    Poly p;
    std::uint64_t acc = 0;
    int have = 0;
    for (std::int32_t &v : p) {
        for (; have < bits; have += 8) acc |= static_cast<std::uint64_t>(*in++) << have;
        v = static_cast<std::int32_t>(acc & ((std::uint64_t(1) << bits) - 1));
        acc >>= bits;
        have -= bits;
    }
    return p;
}
inline unsigned bit_reverse(unsigned v, int bits) {
    unsigned r = 0;
    for (int i = 0; i < bits; i++) r |= ((v >> i) & 1) << (bits - 1 - i);
    return r;
}

struct KeyPair {
    Bytes public_key, private_key;
};

} // namespace pqc

// ---- ML-KEM ----------------------------------------------------------------

class MlKem {
public:
    // 512, 768 or 1024
    explicit MlKem(int set) : k_(set / 256), eta1_(set == 512 ? 3 : 2), du_(set == 1024 ? 11 : 10), dv_(set == 1024 ? 5 : 4) {}

    std::size_t public_key_size() const { return 384 * k_ + 32; }
    std::size_t private_key_size() const { return 768 * k_ + 96; }
    std::size_t ciphertext_size() const { return 32 * (static_cast<std::size_t>(du_) * k_ + static_cast<std::size_t>(dv_)); }

    pqc::KeyPair generate() const { return generate(random_bytes(32), random_bytes(32)); }
    pqc::KeyPair generate(const Bytes &d, const Bytes &z) const {
        Bytes seed = sha3_512(Keccak(72, 0x06).absorb(d).absorb_byte(static_cast<unsigned>(k_)));
        Bytes rho = pqc::part(seed, 0, 32), sigma = pqc::part(seed, 32, 32);
        PolyVec a = matrix(rho), s, e;
        for (std::size_t i = 0; i < k_; i++) s.push_back(noise(sigma, i, eta1_));
        for (std::size_t i = 0; i < k_; i++) e.push_back(noise(sigma, k_ + i, eta1_));
        for (Poly &p : s) ntt(p);
        for (Poly &p : e) ntt(p);
        pqc::KeyPair out;
        for (std::size_t i = 0; i < k_; i++) {
            Poly t = e[i];
            for (std::size_t j = 0; j < k_; j++) add_product(t, a[i * k_ + j], s[j]);
            pqc::pack(out.public_key, t, 12);
            pqc::pack(out.private_key, s[i], 12);
        }
        out.public_key.insert(out.public_key.end(), rho.begin(), rho.end());
        Bytes h = hash(out.public_key);
        out.private_key = pqc::cat({&out.private_key, &out.public_key, &h, &z});
        return out;
    }

    // FIPS 203, 7.2: the size, and that each coefficient is below q.
    bool valid_public_key(const Bytes &ek) const {
        if (ek.size() != public_key_size()) return false;
        for (std::size_t i = 0; i < k_; i++) {
            for (std::int32_t v : pqc::unpack(pqc::raw(ek) + 384 * i, 12)) {
                if (v >= q) return false;
            }
        }
        return true;
    }
    // FIPS 203, 7.3: the size, and the hash of the public key in it.
    bool valid_private_key(const Bytes &dk) const {
        return dk.size() == private_key_size() &&
               !pqc::differ(hash(pqc::part(dk, 384 * k_, public_key_size())), pqc::part(dk, 768 * k_ + 32, 32));
    }

    struct Encapsulated {
        Bytes secret, ciphertext;
    };
    // The key must be valid.
    Encapsulated encapsulate(const Bytes &ek) const { return encapsulate(ek, random_bytes(32)); }
    Encapsulated encapsulate(const Bytes &ek, const Bytes &m) const {
        Bytes kr = sha3_512(Keccak(72, 0x06).absorb(m).absorb(hash(ek)));
        return {pqc::part(kr, 0, 32), encrypt(ek, m, pqc::part(kr, 32, 32))};
    }
    // The key must be valid and the ciphertext of ciphertext_size(). A forged
    // one gives a secret that nobody else has.
    Bytes decapsulate(const Bytes &dk, const Bytes &c) const {
        Bytes ek = pqc::part(dk, 384 * k_, public_key_size()), h = pqc::part(dk, 768 * k_ + 32, 32),
              z = pqc::part(dk, 768 * k_ + 64, 32);
        Bytes m = decrypt(dk, c);
        Bytes kr = sha3_512(Keccak(72, 0x06).absorb(m).absorb(h));
        Bytes rejected = pqc::shake256({&z, &c}, 32);
        unsigned d = pqc::differ(c, encrypt(ek, m, pqc::part(kr, 32, 32)));
        unsigned mask = 0u - ((d | (0u - d)) >> 31); // all ones if they differ
        Bytes out;
        for (std::size_t i = 0; i < 32; i++) {
            unsigned good = pqc::raw(kr)[i], bad = pqc::raw(rejected)[i];
            out.push_back(static_cast<Bytes::value_type>((good & ~mask) | (bad & mask)));
        }
        return out;
    }

private:
    using Poly = pqc::Poly;
    using PolyVec = pqc::PolyVec;
    static constexpr std::int32_t q = 3329;

    static Bytes sha3_512(Keccak &k) { return k.squeeze(64); }
    static Bytes hash(const Bytes &b) { return Keccak(136, 0x06).absorb(b).squeeze(32); } // SHA3-256

    static std::uint32_t quotient(std::uint32_t x) { // x / q
        std::uint32_t t = static_cast<std::uint32_t>((static_cast<std::uint64_t>(x) * 1290167) >> 32);
        return t + ((static_cast<std::uint32_t>(q - 1) - (x - t * static_cast<std::uint32_t>(q))) >> 31);
    }
    static std::int32_t reduce(std::uint32_t x) {
        return static_cast<std::int32_t>(x - quotient(x) * static_cast<std::uint32_t>(q));
    }
    static std::int32_t mul(std::int32_t a, std::int32_t b) { return reduce(static_cast<std::uint32_t>(a * b)); }
    static std::int32_t add(std::int32_t a, std::int32_t b) { return reduce(static_cast<std::uint32_t>(a + b)); }
    static std::int32_t sub(std::int32_t a, std::int32_t b) { return reduce(static_cast<std::uint32_t>(a + q - b)); }

    struct Zetas {
        std::int32_t z[128], gamma[128];
        Zetas() {
            for (unsigned i = 0; i < 128; i++) {
                z[i] = power(pqc::bit_reverse(i, 7));
                gamma[i] = power(2 * pqc::bit_reverse(i, 7) + 1);
            }
        }
        static std::int32_t power(unsigned e) {
            std::int32_t r = 1;
            while (e--) r = mul(r, 17);
            return r;
        }
    };
    static const Zetas &zetas() {
        static const Zetas z;
        return z;
    }

    static void ntt(Poly &f) {
        const Zetas &t = zetas();
        std::size_t i = 1;
        for (std::size_t len = 128; len >= 2; len /= 2) {
            for (std::size_t start = 0; start < 256; start += 2 * len) {
                std::int32_t zeta = t.z[i++];
                for (std::size_t j = start; j < start + len; j++) {
                    std::int32_t v = mul(zeta, f[j + len]);
                    f[j + len] = sub(f[j], v);
                    f[j] = add(f[j], v);
                }
            }
        }
    }
    static void inverse_ntt(Poly &f) {
        const Zetas &t = zetas();
        std::size_t i = 127;
        for (std::size_t len = 2; len <= 128; len *= 2) {
            for (std::size_t start = 0; start < 256; start += 2 * len) {
                std::int32_t zeta = t.z[i--];
                for (std::size_t j = start; j < start + len; j++) {
                    std::int32_t v = f[j];
                    f[j] = add(v, f[j + len]);
                    f[j + len] = mul(zeta, sub(f[j + len], v));
                }
            }
        }
        for (std::int32_t &v : f) v = mul(v, 3303);
    }
    static void add_product(Poly &r, const Poly &a, const Poly &b) {
        const Zetas &t = zetas();
        for (std::size_t i = 0; i < 128; i++) {
            std::int32_t a0 = a[2 * i], a1 = a[2 * i + 1], b0 = b[2 * i], b1 = b[2 * i + 1];
            r[2 * i] = add(r[2 * i], add(mul(a0, b0), mul(mul(a1, b1), t.gamma[i])));
            r[2 * i + 1] = add(r[2 * i + 1], add(mul(a0, b1), mul(a1, b0)));
        }
    }

    PolyVec matrix(const Bytes &rho) const {
        PolyVec a;
        for (std::size_t i = 0; i < k_; i++) {
            for (std::size_t j = 0; j < k_; j++) {
                Keccak x = Keccak::shake128();
                x.absorb(rho).absorb_byte(static_cast<unsigned>(j)).absorb_byte(static_cast<unsigned>(i));
                Poly p;
                for (std::size_t n = 0; n < 256;) {
                    std::int32_t b0 = x.next(), b1 = x.next(), b2 = x.next();
                    std::int32_t d1 = b0 + 256 * (b1 & 15), d2 = (b1 >> 4) + 16 * b2;
                    if (d1 < q) p[n++] = d1;
                    if (d2 < q && n < 256) p[n++] = d2;
                }
                a.push_back(p);
            }
        }
        return a;
    }
    // The centered binomial distribution of PRF(seed, n).
    static Poly noise(const Bytes &seed, std::size_t n, int eta) {
        Keccak x = Keccak::shake256();
        x.absorb(seed).absorb_byte(static_cast<unsigned>(n));
        Poly p;
        unsigned acc = 0;
        int have = 0;
        auto bits = [&] {
            std::int32_t sum = 0;
            for (int i = 0; i < eta; i++) {
                if (!have) {
                    acc = x.next();
                    have = 8;
                }
                sum += static_cast<std::int32_t>(acc & 1);
                acc >>= 1;
                have--;
            }
            return sum;
        };
        for (std::int32_t &v : p) {
            std::int32_t a = bits();
            v = sub(a, bits());
        }
        return p;
    }
    static void compress(Bytes &out, Poly p, int d) {
        for (std::int32_t &v : p) {
            v = static_cast<std::int32_t>(quotient((static_cast<std::uint32_t>(v) << d) + 1664) & ((1u << d) - 1));
        }
        pqc::pack(out, p, d);
    }
    static Poly decompress(const unsigned char *in, int d) {
        Poly p = pqc::unpack(in, d);
        for (std::int32_t &v : p) v = (v * q + (1 << (d - 1))) >> d;
        return p;
    }

    Bytes encrypt(const Bytes &ek, const Bytes &m, const Bytes &r) const {
        PolyVec a = matrix(pqc::part(ek, 384 * k_, 32)), y;
        for (std::size_t i = 0; i < k_; i++) {
            y.push_back(noise(r, i, eta1_));
            ntt(y.back());
        }
        Bytes c;
        for (std::size_t i = 0; i < k_; i++) {
            Poly u{}, e = noise(r, k_ + i, 2);
            for (std::size_t j = 0; j < k_; j++) add_product(u, a[j * k_ + i], y[j]);
            inverse_ntt(u);
            for (std::size_t n = 0; n < 256; n++) u[n] = add(u[n], e[n]);
            compress(c, u, du_);
        }
        Poly v{}, e = noise(r, 2 * k_, 2), message = decompress(pqc::raw(m), 1);
        for (std::size_t j = 0; j < k_; j++) add_product(v, pqc::unpack(pqc::raw(ek) + 384 * j, 12), y[j]);
        inverse_ntt(v);
        for (std::size_t n = 0; n < 256; n++) v[n] = add(add(v[n], e[n]), message[n]);
        compress(c, v, dv_);
        return c;
    }
    Bytes decrypt(const Bytes &dk, const Bytes &c) const {
        std::size_t du = 32 * static_cast<std::size_t>(du_);
        Poly v = decompress(pqc::raw(c) + du * k_, dv_), w{};
        for (std::size_t i = 0; i < k_; i++) {
            Poly u = decompress(pqc::raw(c) + du * i, du_), s = pqc::unpack(pqc::raw(dk) + 384 * i, 12);
            for (std::int32_t &x : s) x = reduce(static_cast<std::uint32_t>(x));
            ntt(u);
            add_product(w, s, u);
        }
        inverse_ntt(w);
        for (std::size_t n = 0; n < 256; n++) w[n] = sub(v[n], w[n]);
        Bytes m;
        compress(m, w, 1);
        return m;
    }

    std::size_t k_;
    int eta1_, du_, dv_;
};

// ---- ML-DSA ----------------------------------------------------------------

class MlDsa {
public:
    // 44, 65 or 87
    explicit MlDsa(int set)
        : k_(set == 44 ? 4 : set == 65 ? 6 : 8), l_(set == 44 ? 4 : set == 65 ? 5 : 7), eta_(set == 65 ? 4 : 2),
          tau_(set == 44 ? 39 : set == 65 ? 49 : 60), omega_(set == 44 ? 80 : set == 65 ? 55 : 75),
          gamma1_bits_(set == 44 ? 17 : 19), gamma2_(set == 44 ? (q - 1) / 88 : (q - 1) / 32),
          challenge_(set == 44 ? 32 : set == 65 ? 48 : 64) {}

    std::size_t public_key_size() const { return 32 + 320 * k_; }
    std::size_t private_key_size() const { return 128 + eta_size() * (k_ + l_) + 416 * k_; }
    std::size_t signature_size() const { return challenge_ + z_size() * l_ + omega_ + k_; }

    pqc::KeyPair generate() const { return generate(random_bytes(32)); }
    pqc::KeyPair generate(const Bytes &xi) const {
        Bytes seed = Keccak::shake256()
                         .absorb(xi)
                         .absorb_byte(static_cast<unsigned>(k_))
                         .absorb_byte(static_cast<unsigned>(l_))
                         .squeeze(128);
        Bytes rho = pqc::part(seed, 0, 32), rho2 = pqc::part(seed, 32, 64), key = pqc::part(seed, 96, 32);
        PolyVec a = matrix(rho), s1, s2, s1_ntt;
        for (std::size_t i = 0; i < l_; i++) s1.push_back(small(rho2, i));
        for (std::size_t i = 0; i < k_; i++) s2.push_back(small(rho2, l_ + i));
        s1_ntt = s1;
        for (Poly &p : s1_ntt) {
            for (std::int32_t &x : p) x = positive(x);
            ntt(p);
        }
        pqc::KeyPair out;
        out.public_key = rho;
        Bytes low;
        for (std::size_t i = 0; i < k_; i++) {
            Poly t{}, t0;
            for (std::size_t j = 0; j < l_; j++) add_product(t, a[i * l_ + j], s1_ntt[j]);
            inverse_ntt(t);
            for (std::size_t n = 0; n < 256; n++) {
                std::int32_t v = add(t[n], positive(s2[i][n]));
                std::int32_t high = (v + 4095) >> 13;
                t0[n] = 4096 - (v - (high << 13));
                t[n] = high;
            }
            pqc::pack(out.public_key, t, 10);
            pqc::pack(low, t0, 13);
        }
        Bytes tr = pqc::shake256({&out.public_key}, 64);
        out.private_key = pqc::cat({&rho, &key, &tr});
        for (const PolyVec *v : {&s1, &s2}) {
            for (Poly p : *v) {
                for (std::int32_t &x : p) x = eta_ - x;
                pqc::pack(out.private_key, p, eta_bits());
            }
        }
        out.private_key.insert(out.private_key.end(), low.begin(), low.end());
        return out;
    }

    // The size, and that the coefficients of s1 and s2 are in range.
    bool valid_private_key(const Bytes &sk) const {
        if (sk.size() != private_key_size()) return false;
        std::int32_t bad = 0;
        for (std::size_t i = 0; i < l_ + k_; i++) {
            for (std::int32_t v : pqc::unpack(pqc::raw(sk) + 128 + eta_size() * i, eta_bits())) bad |= 2 * eta_ - v;
        }
        return bad >= 0;
    }
    // Whether a private key belongs to a public key: it has the public key's hash.
    static bool matches(const Bytes &pk, const Bytes &sk) {
        return sk.size() >= 128 && !pqc::differ(pqc::part(sk, 64, 64), pqc::shake256({&pk}, 64));
    }

    // The key must be valid, the context of at most 255 bytes.
    Bytes sign(const Bytes &sk, const Bytes &msg, const Bytes &context = {}) const {
        return sign_internal(sk, framed(msg, context), random_bytes(32));
    }
    bool verify(const Bytes &pk, const Bytes &msg, const Bytes &sig, const Bytes &context = {}) const {
        return context.size() <= 255 && verify_internal(pk, framed(msg, context), sig);
    }

    Bytes sign_internal(const Bytes &sk, const Bytes &msg, const Bytes &random) const {
        const unsigned char *in = pqc::raw(sk) + 128;
        PolyVec a = matrix(pqc::part(sk, 0, 32)), s1, s2, t0;
        for (std::size_t i = 0; i < l_ + k_; i++, in += eta_size()) {
            Poly p = pqc::unpack(in, eta_bits());
            for (std::int32_t &x : p) x = positive(eta_ - x);
            ntt(p);
            (i < l_ ? s1 : s2).push_back(p);
        }
        for (std::size_t i = 0; i < k_; i++, in += 416) {
            Poly p = pqc::unpack(in, 13);
            for (std::int32_t &x : p) x = positive(4096 - x);
            ntt(p);
            t0.push_back(p);
        }
        Bytes key = pqc::part(sk, 32, 32), tr = pqc::part(sk, 64, 64);
        Bytes mu = pqc::shake256({&tr, &msg}, 64);
        Bytes seed = pqc::shake256({&key, &random, &mu}, 64);
        const std::int32_t gamma1 = 1 << gamma1_bits_, beta = tau_ * eta_;
        for (unsigned kappa = 0;; kappa += static_cast<unsigned>(l_)) {
            PolyVec y, y_ntt, w;
            for (std::size_t i = 0; i < l_; i++) {
                y.push_back(mask(seed, kappa + static_cast<unsigned>(i)));
                y_ntt.push_back(y.back());
                for (std::int32_t &x : y_ntt.back()) x = positive(x);
                ntt(y_ntt.back());
            }
            Bytes high;
            for (std::size_t i = 0; i < k_; i++) {
                Poly p{}, h;
                for (std::size_t j = 0; j < l_; j++) add_product(p, a[i * l_ + j], y_ntt[j]);
                inverse_ntt(p);
                for (std::size_t n = 0; n < 256; n++) h[n] = decompose(p[n]).high;
                pqc::pack(high, h, high_bits());
                w.push_back(p);
            }
            Bytes sig = pqc::shake256({&mu, &high}, challenge_);
            Poly c = challenge(sig);
            ntt(c);
            std::int32_t bad = 0; // its sign bit: a value is out of bounds
            for (std::size_t i = 0; i < l_; i++) {
                Poly z = times(c, s1[i]);
                for (std::size_t n = 0; n < 256; n++) {
                    std::int32_t v = y[i][n] + centered(z[n]);
                    bad |= gamma1 - beta - 1 - magnitude(v);
                    z[n] = gamma1 - v;
                }
                pqc::pack(sig, z, gamma1_bits_ + 1);
            }
            Bytes hints(omega_ + k_, 0);
            std::size_t ones = 0;
            for (std::size_t i = 0; i < k_ && bad >= 0; i++) {
                Poly cs2 = times(c, s2[i]), ct0 = times(c, t0[i]);
                std::array<bool, 256> hint;
                for (std::size_t n = 0; n < 256; n++) {
                    std::int32_t v = add(w[i][n], q - cs2[n]);
                    Parts d = decompose(v);
                    bad |= gamma2_ - beta - 1 - magnitude(d.low);
                    bad |= gamma2_ - 1 - magnitude(centered(ct0[n]));
                    hint[n] = decompose(add(v, ct0[n])).high != d.high;
                }
                if (bad < 0) break;
                for (std::size_t n = 0; n < 256; n++) {
                    if (!hint[n]) continue;
                    if (ones < omega_) hints[ones] = static_cast<Bytes::value_type>(n);
                    ones++;
                }
                hints[omega_ + i] = static_cast<Bytes::value_type>(ones);
                if (ones > omega_) bad = -1;
            }
            if (bad < 0) continue;
            sig.insert(sig.end(), hints.begin(), hints.end());
            return sig;
        }
    }

    bool verify_internal(const Bytes &pk, const Bytes &msg, const Bytes &sig) const {
        if (pk.size() != public_key_size() || sig.size() != signature_size()) return false;
        const std::int32_t gamma1 = 1 << gamma1_bits_, beta = tau_ * eta_;
        PolyVec a = matrix(pqc::part(pk, 0, 32)), z;
        for (std::size_t i = 0; i < l_; i++) {
            Poly p = pqc::unpack(pqc::raw(sig) + challenge_ + z_size() * i, gamma1_bits_ + 1);
            for (std::int32_t &x : p) {
                x = gamma1 - x;
                if (magnitude(x) >= gamma1 - beta) return false;
                x = positive(x);
            }
            ntt(p);
            z.push_back(p);
        }
        // Each polynomial's hints ascend, and unused places are 0: a signature has one form.
        const unsigned char *hints = pqc::raw(sig) + challenge_ + z_size() * l_;
        std::vector<std::array<bool, 256>> hint(k_);
        std::size_t at = 0;
        for (std::size_t i = 0; i < k_; i++) {
            hint[i].fill(false);
            std::size_t end = hints[omega_ + i], first = at;
            if (end < at || end > omega_) return false;
            for (; at < end; at++) {
                if (at > first && hints[at - 1] >= hints[at]) return false;
                hint[i][hints[at]] = true;
            }
        }
        for (; at < omega_; at++) {
            if (hints[at]) return false;
        }
        Bytes sent = pqc::part(sig, 0, challenge_), tr = pqc::shake256({&pk}, 64), mu = pqc::shake256({&tr, &msg}, 64);
        Poly c = challenge(sent);
        ntt(c);
        Bytes high;
        const std::int32_t m = (q - 1) / (2 * gamma2_);
        for (std::size_t i = 0; i < k_; i++) {
            Poly t = pqc::unpack(pqc::raw(pk) + 32 + 320 * i, 10), w{};
            for (std::int32_t &x : t) x <<= 13;
            ntt(t);
            t = pointwise(c, t);
            for (std::size_t j = 0; j < l_; j++) add_product(w, a[i * l_ + j], z[j]);
            for (std::size_t n = 0; n < 256; n++) w[n] = add(w[n], q - t[n]);
            inverse_ntt(w);
            for (std::size_t n = 0; n < 256; n++) {
                Parts d = decompose(w[n]);
                if (hint[i][n]) d.high = (d.high + (d.low > 0 ? 1 : m - 1)) % m;
                w[n] = d.high;
            }
            pqc::pack(high, w, high_bits());
        }
        return !pqc::differ(sent, pqc::shake256({&mu, &high}, challenge_));
    }

private:
    using Poly = pqc::Poly;
    using PolyVec = pqc::PolyVec;
    static constexpr std::int32_t q = 8380417;

    std::size_t eta_size() const { return 32 * static_cast<std::size_t>(eta_bits()); }
    std::size_t z_size() const { return 32 * static_cast<std::size_t>(gamma1_bits_ + 1); }
    int eta_bits() const { return eta_ == 2 ? 3 : 4; }
    int high_bits() const { return gamma2_ == (q - 1) / 88 ? 6 : 4; }

    static Bytes framed(const Bytes &msg, const Bytes &context) {
        Bytes head(2, 0);
        head[1] = static_cast<Bytes::value_type>(context.size());
        return pqc::cat({&head, &context, &msg});
    }

    // v - q if v >= q
    static std::int32_t once(std::int32_t v) {
        v -= q;
        return v + (q & (v >> 31));
    }
    static std::int32_t positive(std::int32_t v) { return v + (q & (v >> 31)); }
    static std::int32_t centered(std::int32_t v) { return v - (q & (((q - 1) / 2 - v) >> 31)); }
    static std::int32_t magnitude(std::int32_t v) { return (v ^ (v >> 31)) - (v >> 31); }
    static std::int32_t add(std::int32_t a, std::int32_t b) { return once(a + b); } // up to q each
    static std::int32_t mul(std::int32_t a, std::int32_t b) {
        std::uint64_t x = static_cast<std::uint64_t>(a) * static_cast<std::uint64_t>(b);
        std::uint64_t t = ((x >> 22) * 8396807) >> 24;
        return once(once(static_cast<std::int32_t>(x - t * static_cast<std::uint64_t>(q))));
    }

    static const std::array<std::int32_t, 256> &zetas() {
        static const std::array<std::int32_t, 256> z = [] {
            std::array<std::int32_t, 256> powers, r;
            powers[0] = 1;
            for (std::size_t i = 1; i < 256; i++) powers[i] = mul(powers[i - 1], 1753);
            for (unsigned i = 0; i < 256; i++) r[i] = powers[pqc::bit_reverse(i, 8)];
            return r;
        }();
        return z;
    }
    static void ntt(Poly &f) {
        const std::array<std::int32_t, 256> &z = zetas();
        std::size_t i = 0;
        for (std::size_t len = 128; len >= 1; len /= 2) {
            for (std::size_t start = 0; start < 256; start += 2 * len) {
                std::int32_t zeta = z[++i];
                for (std::size_t j = start; j < start + len; j++) {
                    std::int32_t v = mul(zeta, f[j + len]);
                    f[j + len] = add(f[j], q - v);
                    f[j] = add(f[j], v);
                }
            }
        }
    }
    static void inverse_ntt(Poly &f) {
        const std::array<std::int32_t, 256> &z = zetas();
        std::size_t i = 256;
        for (std::size_t len = 1; len < 256; len *= 2) {
            for (std::size_t start = 0; start < 256; start += 2 * len) {
                std::int32_t zeta = q - z[--i];
                for (std::size_t j = start; j < start + len; j++) {
                    std::int32_t v = f[j];
                    f[j] = add(v, f[j + len]);
                    f[j + len] = mul(zeta, add(v, q - f[j + len]));
                }
            }
        }
        for (std::int32_t &v : f) v = mul(v, 8347681);
    }
    static void add_product(Poly &r, const Poly &a, const Poly &b) {
        for (std::size_t n = 0; n < 256; n++) r[n] = add(r[n], mul(a[n], b[n]));
    }
    static Poly pointwise(const Poly &a, const Poly &b) {
        Poly r;
        for (std::size_t n = 0; n < 256; n++) r[n] = mul(a[n], b[n]);
        return r;
    }
    static Poly times(const Poly &a, const Poly &b) {
        Poly r = pointwise(a, b);
        inverse_ntt(r);
        return r;
    }

    // v = high * 2 * gamma2 + low, with the wrap-around at q - 1.
    struct Parts {
        std::int32_t high, low;
    };
    Parts decompose(std::int32_t v) const {
        std::int32_t h = (v + 127) >> 7;
        if (gamma2_ == (q - 1) / 32) {
            h = ((h * 1025 + (1 << 21)) >> 22) & 15;
        } else {
            h = (h * 11275 + (1 << 23)) >> 24;
            h ^= ((43 - h) >> 31) & h;
        }
        return {h, centered_low(v - h * 2 * gamma2_)};
    }
    static std::int32_t centered_low(std::int32_t v) { return v - (((q - 1) / 2 - v) >> 31 & q); }

    PolyVec matrix(const Bytes &rho) const {
        PolyVec a;
        for (std::size_t i = 0; i < k_; i++) {
            for (std::size_t j = 0; j < l_; j++) {
                Keccak x = Keccak::shake128();
                x.absorb(rho).absorb_byte(static_cast<unsigned>(j)).absorb_byte(static_cast<unsigned>(i));
                Poly p;
                for (std::size_t n = 0; n < 256;) {
                    std::int32_t b0 = x.next(), b1 = x.next(), b2 = x.next();
                    std::int32_t v = b0 | b1 << 8 | (b2 & 127) << 16;
                    if (v < q) p[n++] = v;
                }
                a.push_back(p);
            }
        }
        return a;
    }
    // A secret polynomial, with coefficients from -eta to eta.
    Poly small(const Bytes &seed, std::size_t index) const {
        Keccak x = Keccak::shake256();
        x.absorb(seed).absorb_byte(static_cast<unsigned>(index)).absorb_byte(0);
        Poly p;
        for (std::size_t n = 0; n < 256;) {
            std::int32_t b = x.next();
            for (std::int32_t v : {b & 15, b >> 4}) {
                if (n == 256 || v >= (eta_ == 2 ? 15 : 9)) continue;
                p[n++] = eta_ == 2 ? 2 - (v - ((v * 205) >> 10) * 5) : 4 - v;
            }
        }
        return p;
    }
    Poly mask(const Bytes &seed, unsigned index) const {
        Bytes b = Keccak::shake256().absorb(seed).absorb_byte(index & 255).absorb_byte(index >> 8).squeeze(z_size());
        Poly p = pqc::unpack(pqc::raw(b), gamma1_bits_ + 1);
        for (std::int32_t &v : p) v = (1 << gamma1_bits_) - v;
        return p;
    }
    Poly challenge(const Bytes &seed) const {
        Keccak x = Keccak::shake256();
        x.absorb(seed);
        std::uint64_t signs = 0;
        for (int i = 0; i < 8; i++) signs |= static_cast<std::uint64_t>(x.next()) << (8 * i);
        Poly c{};
        for (std::size_t i = 256 - static_cast<std::size_t>(tau_); i < 256; i++) {
            std::size_t j;
            do j = x.next();
            while (j > i);
            c[i] = c[j];
            c[j] = signs & 1 ? q - 1 : 1;
            signs >>= 1;
        }
        return c;
    }

    std::size_t k_, l_;
    std::int32_t eta_, tau_;
    std::size_t omega_;
    int gamma1_bits_;
    std::int32_t gamma2_;
    std::size_t challenge_;
};

} // namespace crypto
} // namespace security
} // namespace coil
