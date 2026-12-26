#pragma once

// RSA (PKCS#1 v1.5 and PSS signatures) and ECDSA on P-256, P-384 and P-521.
// What works on private keys has no branches or table lookups that depend on
// them. Making an RSA key does: it tries random numbers until two are prime.

#include <coil/security/crypto.hpp>
#include <coil/security/pqc.hpp>

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace coil {
namespace security {
namespace crypto {

// ---- Big numbers -----------------------------------------------------------

using Limbs = std::vector<std::uint32_t>; // the lowest first

namespace big {

inline Limbs from_bytes(const Bytes &b, std::size_t limbs) { // big-endian; higher octets are dropped
    Limbs r(limbs, 0);
    for (std::size_t i = 0; i < b.size() && i < 4 * limbs; ++i) {
        r[i / 4] |= std::uint32_t(static_cast<unsigned char>(b[b.size() - 1 - i])) << (8 * (i % 4));
    }
    return r;
}
inline Bytes to_bytes(const Limbs &a, std::size_t size) {
    Bytes out(size, '\0');
    for (std::size_t i = 0; i < size && i < 4 * a.size(); ++i) {
        out[size - 1 - i] = static_cast<char>((a[i / 4] >> (8 * (i % 4))) & 0xff);
    }
    return out;
}
inline Bytes trimmed(const Bytes &b) { // without leading zeros
    std::size_t i = 0;
    while (i < b.size() && b[i] == '\0') ++i;
    return b.substr(i);
}
inline std::size_t bits(const Bytes &number) { // of a trimmed number
    if (number.empty()) return 0;
    std::size_t n = 8 * number.size();
    for (int top = static_cast<unsigned char>(number[0]); !(top & 0x80); top <<= 1) --n;
    return n;
}
// a - b, and the borrow.
inline std::uint32_t subtract(Limbs &a, const Limbs &b) {
    std::uint64_t borrow = 0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        std::uint64_t d = std::uint64_t(a[i]) - b[i] - borrow;
        a[i] = static_cast<std::uint32_t>(d);
        borrow = d >> 63;
    }
    return static_cast<std::uint32_t>(borrow);
}
inline std::uint32_t add(Limbs &a, const Limbs &b, std::uint32_t mask = 0xffffffff) { // b only if mask is set
    std::uint64_t carry = 0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        carry += std::uint64_t(a[i]) + (b[i] & mask);
        a[i] = static_cast<std::uint32_t>(carry);
        carry >>= 32;
    }
    return static_cast<std::uint32_t>(carry);
}
inline Limbs multiply(const Limbs &a, const Limbs &b) {
    Limbs r(a.size() + b.size(), 0);
    for (std::size_t i = 0; i < a.size(); ++i) {
        std::uint64_t carry = 0;
        for (std::size_t j = 0; j < b.size(); ++j) {
            carry += std::uint64_t(a[i]) * b[j] + r[i + j];
            r[i + j] = static_cast<std::uint32_t>(carry);
            carry >>= 32;
        }
        r[i + b.size()] = static_cast<std::uint32_t>(carry);
    }
    return r;
}
inline std::uint32_t modulo(const Limbs &a, std::uint32_t m) {
    std::uint64_t r = 0;
    for (std::size_t i = a.size(); i-- > 0;) r = ((r << 32) | a[i]) % m;
    return static_cast<std::uint32_t>(r);
}
inline bool is_zero(const Limbs &a) {
    std::uint32_t any = 0;
    for (std::uint32_t v : a) any |= v;
    return any == 0;
}
inline bool equal(const Limbs &a, const Limbs &b) {
    std::uint32_t any = 0;
    for (std::size_t i = 0; i < a.size(); ++i) any |= a[i] ^ b[i];
    return any == 0;
}

// Arithmetic modulo an odd number, on values in Montgomery form (times 2^32n).
class Modulus {
public:
    explicit Modulus(Limbs n) : n_(std::move(n)), one_(n_.size(), 0) {
        std::uint32_t inverse = 1;
        for (int i = 0; i < 5; ++i) inverse *= 2 - n_[0] * inverse;
        n0_ = 0u - inverse;
        one_[0] = 1;
        for (std::size_t i = 0; i < 32 * n_.size(); ++i) one_ = add(one_, one_);
        square_ = one_;
        for (std::size_t i = 0; i < 32 * n_.size(); ++i) square_ = add(square_, square_);
    }

    std::size_t size() const { return n_.size(); }
    const Limbs &value() const { return n_; }
    const Limbs &one() const { return one_; }

    Limbs add(Limbs a, const Limbs &b) const {
        std::uint32_t carry = big::add(a, b);
        std::uint32_t borrow = big::subtract(a, n_);
        big::add(a, n_, 0u - (borrow & (carry ^ 1)));
        return a;
    }
    Limbs sub(Limbs a, const Limbs &b) const {
        std::uint32_t borrow = big::subtract(a, b);
        big::add(a, n_, 0u - borrow);
        return a;
    }
    Limbs mul(const Limbs &a, const Limbs &b) const {
        const std::size_t n = n_.size();
        Limbs t(n + 1, 0);
        std::uint32_t top = 0;
        for (std::size_t i = 0; i < n; ++i) {
            std::uint64_t c = 0;
            for (std::size_t j = 0; j < n; ++j) {
                c += std::uint64_t(a[i]) * b[j] + t[j];
                t[j] = static_cast<std::uint32_t>(c);
                c >>= 32;
            }
            c += t[n];
            t[n] = static_cast<std::uint32_t>(c);
            top = static_cast<std::uint32_t>(c >> 32);
            const std::uint32_t m = t[0] * n0_;
            c = (std::uint64_t(m) * n_[0] + t[0]) >> 32;
            for (std::size_t j = 1; j < n; ++j) {
                c += std::uint64_t(m) * n_[j] + t[j];
                t[j - 1] = static_cast<std::uint32_t>(c);
                c >>= 32;
            }
            c += t[n];
            t[n - 1] = static_cast<std::uint32_t>(c);
            t[n] = top + static_cast<std::uint32_t>(c >> 32);
        }
        std::uint32_t carry = t[n];
        t.resize(n);
        std::uint32_t borrow = big::subtract(t, n_);
        big::add(t, n_, 0u - (borrow & (carry ^ 1)));
        return t;
    }
    Limbs enter(const Limbs &a) const { return mul(a, square_); } // a may be any value of size()
    Limbs leave(const Limbs &a) const {
        Limbs one(n_.size(), 0);
        one[0] = 1;
        return mul(a, one);
    }
    // A number of any size, modulo n. Not in Montgomery form.
    Limbs reduce(const Bytes &b) const {
        Limbs r(n_.size(), 0), bit(n_.size(), 0);
        for (char c : b) {
            for (int i = 7; i >= 0; --i) {
                r = add(r, r);
                bit[0] = (static_cast<unsigned char>(c) >> i) & 1;
                r = add(r, bit);
            }
        }
        return r;
    }
    // The time depends only on the size of the exponent.
    Limbs pow(const Limbs &base, const Limbs &exponent) const {
        std::vector<Limbs> table{one_, base};
        while (table.size() < 16) table.push_back(mul(table.back(), base));
        Limbs r = one_, chosen(n_.size());
        for (std::size_t i = 8 * exponent.size(); i-- > 0;) {
            for (int k = 0; k < 4; ++k) r = mul(r, r);
            pick(table, (exponent[i / 8] >> (4 * (i % 8))) & 15, chosen);
            r = mul(r, chosen);
        }
        return r;
    }
    // For a prime modulus: a^(n-2).
    Limbs inverse(const Limbs &a) const {
        Limbs e = n_, two(n_.size(), 0);
        two[0] = 2;
        big::subtract(e, two);
        return pow(a, e);
    }

    static void pick(const std::vector<Limbs> &table, std::uint32_t index, Limbs &out) {
        std::fill(out.begin(), out.end(), 0);
        for (std::uint32_t i = 0; i < table.size(); ++i) {
            std::uint32_t d = i ^ index, mask = ((d | (0u - d)) >> 31) - 1; // all ones if equal
            for (std::size_t j = 0; j < out.size(); ++j) out[j] |= table[i][j] & mask;
        }
    }

private:
    Limbs n_, one_, square_;
    std::uint32_t n0_;
};

} // namespace big

// ---- Hashes for signatures ----------------------------------------------------

inline Bytes sha2(int bits, const Bytes &msg) { return bits == 256 ? sha256(msg) : bits == 384 ? sha384(msg) : sha512(msg); }

// ---- RSA ----------------------------------------------------------------------

struct RsaKey { // big-endian, without leading zeros
    Bytes n, e;
    Bytes d, p, q, dp, dq, qinv; // empty in a public key
};

class Rsa {
public:
    static constexpr std::size_t min_bits = 2048, max_bits = 8192;

    static bool valid_public(const RsaKey &k) {
        std::size_t size = big::bits(k.n);
        return size >= min_bits && size <= max_bits && (k.n.back() & 1) && !k.e.empty() && k.e.size() <= 8 &&
               (k.e.back() & 1) && big::bits(k.e) > 1;
    }
    static bool valid_private(const RsaKey &k) {
        if (!valid_public(k) || k.p.empty() || big::bits(k.p) != big::bits(k.q) || !(k.p.back() & 1) || !(k.q.back() & 1)) {
            return false;
        }
        if (k.d.size() > k.n.size() || k.dp.size() > k.p.size() || k.dq.size() > k.p.size() || k.qinv.size() > k.p.size()) {
            return false;
        }
        std::size_t half = limbs(k.p);
        Limbs product = big::multiply(big::from_bytes(k.p, half), big::from_bytes(k.q, half));
        if (big::trimmed(big::to_bytes(product, 8 * half)) != k.n) return false;
        Bytes two(k.n.size(), '\0');
        two.back() = 2;
        return private_op(k, public_op(k, two)) == two;
    }

    static RsaKey generate(std::size_t bits) { // a multiple of 64
        const std::size_t half = bits / 64;
        Limbs p = prime(half), q = prime(half);
        for (;;) { // not too close to each other
            Limbs diff = p;
            std::uint32_t less = big::subtract(diff, q);
            if (diff[half - 1] != (less ? 0xffffffff : 0)) break;
            q = prime(half);
        }
        Limbs p1 = p, q1 = q;
        p1[0] -= 1, q1[0] -= 1; // both are odd
        RsaKey k;
        const std::size_t size = bits / 8;
        k.n = big::to_bytes(big::multiply(p, q), size);
        k.e = Bytes("\x01\x00\x01", 3);
        k.d = big::trimmed(big::to_bytes(inverse_of_e(big::multiply(p1, q1)), size));
        k.p = big::to_bytes(p, size / 2);
        k.q = big::to_bytes(q, size / 2);
        k.dp = big::trimmed(big::to_bytes(inverse_of_e(p1), size / 2));
        k.dq = big::trimmed(big::to_bytes(inverse_of_e(q1), size / 2));
        big::Modulus mp(p);
        k.qinv = big::trimmed(big::to_bytes(mp.leave(mp.inverse(mp.enter(q))), size / 2));
        return k;
    }

    static Bytes sign_pkcs1(const RsaKey &k, int hash, const Bytes &msg) {
        return checked(k, pkcs1(k.n.size(), hash, msg));
    }
    static bool verify_pkcs1(const RsaKey &k, int hash, const Bytes &msg, const Bytes &sig) {
        return in_range(k, sig) && public_op(k, sig) == pkcs1(k.n.size(), hash, msg);
    }

    // PSS with MGF1, the same hash for both, and a salt as long as the hash.
    static Bytes sign_pss(const RsaKey &k, int hash, const Bytes &msg) {
        const std::size_t h = static_cast<std::size_t>(hash) / 8, em_bits = big::bits(k.n) - 1, em = (em_bits + 7) / 8;
        Bytes salt = random_bytes(h), digest = sha2(hash, Bytes(8, '\0') + sha2(hash, msg) + salt);
        Bytes db = Bytes(em - 2 * h - 2, '\0') + '\x01' + salt;
        db = xor_bytes(db, mgf1(hash, digest, db.size()));
        db[0] = static_cast<char>(static_cast<unsigned char>(db[0]) & (0xff >> (8 * em - em_bits)));
        return checked(k, Bytes(k.n.size() - em, '\0') + db + digest + '\xbc');
    }
    static bool verify_pss(const RsaKey &k, int hash, const Bytes &msg, const Bytes &sig) {
        const std::size_t h = static_cast<std::size_t>(hash) / 8, em_bits = big::bits(k.n) - 1, em = (em_bits + 7) / 8;
        if (!in_range(k, sig)) return false;
        Bytes m = public_op(k, sig);
        if (m.size() > em) {
            if (m[0] != '\0') return false;
            m = m.substr(1);
        }
        if (m.back() != '\xbc') return false;
        Bytes db = m.substr(0, em - h - 1), digest = m.substr(em - h - 1, h);
        const int unused = static_cast<int>(8 * em - em_bits);
        if (static_cast<unsigned char>(db[0]) & (0xff ^ (0xff >> unused))) return false;
        db = xor_bytes(db, mgf1(hash, digest, db.size()));
        db[0] = static_cast<char>(static_cast<unsigned char>(db[0]) & (0xff >> unused));
        const std::size_t zeros = em - 2 * h - 2;
        if (db.substr(0, zeros) != Bytes(zeros, '\0') || db[zeros] != '\x01') return false;
        return sha2(hash, Bytes(8, '\0') + sha2(hash, msg) + db.substr(zeros + 1)) == digest;
    }

private:
    static std::size_t limbs(const Bytes &b) { return (b.size() + 3) / 4; }
    static bool in_range(const RsaKey &k, const Bytes &sig) { return sig.size() == k.n.size() && sig < k.n; }

    static Bytes public_op(const RsaKey &k, const Bytes &m) {
        big::Modulus n(big::from_bytes(k.n, limbs(k.n)));
        Limbs base = n.enter(big::from_bytes(m, n.size())), r = n.one();
        for (char c : k.e) {
            for (int i = 7; i >= 0; --i) {
                r = n.mul(r, r);
                if ((static_cast<unsigned char>(c) >> i) & 1) r = n.mul(r, base);
            }
        }
        return big::to_bytes(n.leave(r), k.n.size());
    }
    static Bytes private_op(const RsaKey &k, const Bytes &m) { // with the Chinese remainder theorem
        const std::size_t half = limbs(k.p);
        big::Modulus p(big::from_bytes(k.p, half)), q(big::from_bytes(k.q, half));
        Limbs a = p.leave(p.pow(p.enter(p.reduce(m)), big::from_bytes(k.dp, half)));
        Limbs b = q.leave(q.pow(q.enter(q.reduce(m)), big::from_bytes(k.dq, half)));
        Limbs b_mod_p = p.sub(b, Limbs(half, 0)); // b < 2p, as p and q have the same size
        std::uint32_t borrow = big::subtract(b_mod_p, p.value());
        big::add(b_mod_p, p.value(), 0u - borrow);
        Limbs h = p.mul(p.enter(p.sub(a, b_mod_p)), big::from_bytes(k.qinv, half));
        Limbs r = big::multiply(h, q.value());
        b.resize(2 * half, 0);
        big::add(r, b);
        return big::to_bytes(r, k.n.size());
    }
    // A wrong result would give the key away, so it never leaves.
    static Bytes checked(const RsaKey &k, const Bytes &m) {
        Bytes s = private_op(k, m);
        if (public_op(k, s) != m) throw std::runtime_error("RSA signature failed its check");
        return s;
    }

    static Bytes pkcs1(std::size_t size, int hash, const Bytes &msg) {
        Bytes info("\x30\x00\x30\x0d\x06\x09\x60\x86\x48\x01\x65\x03\x04\x02\x00\x05\x00\x04\x00", 19);
        info[1] = static_cast<char>(17 + hash / 8);
        info[14] = static_cast<char>(hash == 256 ? 1 : hash == 384 ? 2 : 3);
        info[18] = static_cast<char>(hash / 8);
        info += sha2(hash, msg);
        return Bytes("\x00\x01", 2) + Bytes(size - info.size() - 3, '\xff') + '\0' + info;
    }
    static Bytes mgf1(int hash, const Bytes &seed, std::size_t size) {
        Bytes out;
        for (std::uint32_t i = 0; out.size() < size; ++i) {
            Bytes in = seed;
            detail::put_be32(in, i);
            out += sha2(hash, in);
        }
        return out.substr(0, size);
    }

    static constexpr std::uint32_t e = 65537;
    // (1 + k * m) / e, with the k that makes it whole: e^-1 mod m.
    static Limbs inverse_of_e(const Limbs &m) {
        std::uint64_t inverse = 1, base = big::modulo(m, e);
        for (std::uint32_t x = e - 2; x; x >>= 1) {
            if (x & 1) inverse = inverse * base % e;
            base = base * base % e;
        }
        const std::uint64_t k = e - inverse;
        Limbs r(m.size() + 1, 0);
        std::uint64_t carry = 1;
        for (std::size_t i = 0; i < m.size(); ++i) {
            carry += k * m[i];
            r[i] = static_cast<std::uint32_t>(carry);
            carry >>= 32;
        }
        r[m.size()] = static_cast<std::uint32_t>(carry);
        std::uint64_t rest = 0;
        for (std::size_t i = r.size(); i-- > 0;) {
            rest = (rest << 32) | r[i];
            r[i] = static_cast<std::uint32_t>(rest / e);
            rest %= e;
        }
        return r;
    }
    static Limbs prime(std::size_t limbs) {
        static const std::vector<std::uint32_t> small = [] {
            std::vector<std::uint32_t> v;
            for (std::uint32_t i = 3; i < 4000; i += 2) {
                bool is = true;
                for (std::uint32_t s : v) is = is && i % s != 0;
                if (is) v.push_back(i);
            }
            return v;
        }();
        for (;;) {
            Limbs c = big::from_bytes(random_bytes(4 * limbs), limbs);
            c[0] |= 1;
            c[limbs - 1] |= 0xc0000000; // so that the product has all its bits
            bool maybe = big::modulo(c, e) != 1;
            for (std::size_t i = 0; i < small.size() && maybe; ++i) maybe = big::modulo(c, small[i]) != 0;
            if (maybe && is_prime(c)) return c;
        }
    }
    static bool is_prime(const Limbs &c) { // Miller-Rabin, with random bases
        big::Modulus m(c);
        Limbs minus_one = m.sub(Limbs(c.size(), 0), m.one()), d = c;
        d[0] -= 1;
        int twos = 0;
        while (!(d[0] & 1)) {
            for (std::size_t i = 0; i < d.size(); ++i) d[i] = (d[i] >> 1) | (i + 1 < d.size() ? d[i + 1] << 31 : 0);
            ++twos;
        }
        for (int round = 0; round < 10; ++round) {
            Limbs x = m.pow(m.enter(m.reduce(random_bytes(4 * c.size()))), d);
            if (big::is_zero(x) || big::equal(x, m.one()) || big::equal(x, minus_one)) continue;
            bool composite = true;
            for (int i = 1; i < twos && composite; ++i) {
                x = m.mul(x, x);
                composite = !big::equal(x, minus_one);
            }
            if (composite) return false;
        }
        return true;
    }
};

// ---- Elliptic curves ----------------------------------------------------------

class Curve {
public:
    static const Curve &of(int bits) { // 256, 384 or 521
        static const Curve p256(256, "ffffffff00000001000000000000000000000000ffffffffffffffffffffffff",
                                "ffffffff00000000ffffffffffffffffbce6faada7179e84f3b9cac2fc632551",
                                "5ac635d8aa3a93e7b3ebbd55769886bc651d06b0cc53b0f63bce3c3e27d2604b",
                                "6b17d1f2e12c4247f8bce6e563a440f277037d812deb33a0f4a13945d898c296",
                                "4fe342e2fe1a7f9b8ee7eb4a7c0f9e162bce33576b315ececbb6406837bf51f5");
        static const Curve p384(384,
                                "fffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffeffffffff0000000000000000ffffffff",
                                "ffffffffffffffffffffffffffffffffffffffffffffffffc7634d81f4372ddf581a0db248b0a77aecec196accc52973",
                                "b3312fa7e23ee7e4988e056be3f82d19181d9c6efe8141120314088f5013875ac656398d8a2ed19d2a85c8edd3ec2aef",
                                "aa87ca22be8b05378eb1c71ef320ad746e1d3b628ba79b9859f741e082542a385502f25dbf55296c3a545e3872760ab7",
                                "3617de4a96262c6f5d9e98bf9292dc29f8f41dbd289a147ce9da3113b5f0b8c00a60b1ce1d7e819d7a431d7c90ea0e5f");
        static const Curve p521(521,
                                "01ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff"
                                "ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff",
                                "01fffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffa"
                                "51868783bf2f966b7fcc0148f709a5d03bb5c9b8899c47aebb6fb71e91386409",
                                "0051953eb9618e1c9a1f929a21a0b68540eea2da725b99b315f3b8b489918ef109e1"
                                "56193951ec7e937b1652c0bd3bb1bf073573df883d2c34f1ef451fd46b503f00",
                                "00c6858e06b70404e9cd9e3ecb662395b4429c648139053fb521f828af606b4d3dba"
                                "a14b5e77efe75928fe1dc127a2ffa8de3348b3c1856a429bf97e7e31c2e5bd66",
                                "011839296a789a3bc0045c8a5fb42c7d1bd998f54449579b446817afbd17273e662c"
                                "97ee72995ef42640c550b9013fad0761353c7086a272c24088be94769fd16650");
        return bits == 256 ? p256 : bits == 384 ? p384 : p521;
    }

    std::size_t size() const { return size_; } // of a coordinate or scalar, in octets

    struct Pair {
        Bytes private_key, public_key; // a scalar; 04 x y
    };
    Pair generate() const {
        for (;;) {
            Bytes d = random_bytes(size_);
            if (bits_ == 521) d[0] = static_cast<char>(d[0] & 1);
            if (valid_scalar(d)) return {d, public_of(d)};
        }
    }
    bool valid_scalar(const Bytes &d) const { // 0 < d < n
        if (d.size() != size_) return false;
        Limbs v = big::from_bytes(d, n_.size());
        bool zero = big::is_zero(v);
        return big::subtract(v, n_.value()) && !zero;
    }
    Bytes public_of(const Bytes &d) const { return encoded(times(base_, big::from_bytes(d, n_.size()))); }
    // Uncompressed, with coordinates below p, and on the curve. (Its cofactor is 1.)
    bool valid_public(const Bytes &q) const {
        Point p;
        return decoded(q, p);
    }

    // ECDH: the x coordinate of d times the other side's point, or "" if that
    // isn't a point of this curve.
    Bytes shared_secret(const Bytes &d, const Bytes &q) const {
        Point p;
        if (!decoded(q, p)) return {};
        return encoded(times(p, big::from_bytes(d, n_.size()))).substr(1, size_);
    }

    // r and s, each of size() octets. The nonce is RFC 6979's: made from the
    // key and the message, so it doesn't depend on a random generator.
    Bytes sign(const Bytes &d, int hash, const Bytes &msg) const {
        const Bytes h = sha2(hash, msg);
        Limbs z = digest(h), key = n_.enter(big::from_bytes(d, n_.size()));
        const std::size_t block = hash == 256 ? 64 : 128;
        Hash fn = hash == 256 ? sha256 : hash == 384 ? sha384 : sha512;
        Bytes v(h.size(), '\x01'), k(h.size(), '\0'), seed = d + big::to_bytes(z, size_);
        k = hmac(fn, block, k, v + '\0' + seed);
        v = hmac(fn, block, k, v);
        k = hmac(fn, block, k, v + '\x01' + seed);
        v = hmac(fn, block, k, v);
        for (;;) {
            Bytes t;
            while (t.size() < size_) {
                v = hmac(fn, block, k, v);
                t += v;
            }
            Bytes nonce = leftmost(t);
            if (valid_scalar(nonce)) {
                Limbs e = big::from_bytes(nonce, n_.size());
                Bytes x = encoded(times(base_, e)).substr(1, size_);
                Limbs r = n_.reduce(x);
                Limbs s = n_.mul(n_.inverse(n_.enter(e)), n_.add(n_.enter(z), n_.mul(n_.enter(r), key)));
                s = n_.leave(s);
                if (!big::is_zero(r) && !big::is_zero(s)) return big::to_bytes(r, size_) + big::to_bytes(s, size_);
            }
            k = hmac(fn, block, k, v + '\0');
            v = hmac(fn, block, k, v);
        }
    }
    bool verify(const Bytes &q, int hash, const Bytes &msg, const Bytes &sig) const {
        Point key;
        if (sig.size() != 2 * size_ || !decoded(q, key)) return false;
        Bytes r = sig.substr(0, size_), s = sig.substr(size_);
        if (!valid_scalar(r) || !valid_scalar(s)) return false;
        Limbs w = n_.inverse(n_.enter(big::from_bytes(s, n_.size())));
        Limbs a = n_.leave(n_.mul(n_.enter(digest(sha2(hash, msg))), w));
        Limbs b = n_.leave(n_.mul(n_.enter(big::from_bytes(r, n_.size())), w));
        Point sum = plus(times(base_, a), times(key, b));
        if (big::is_zero(sum.z)) return false;
        return big::to_bytes(n_.reduce(encoded(sum).substr(1, size_)), size_) == r;
    }

private:
    struct Point { // homogeneous coordinates, in Montgomery form; z = 0 is infinity
        Limbs x, y, z;
    };

    Curve(int bits, const char *p, const char *n, const char *b, const char *x, const char *y)
        : bits_(bits), size_((static_cast<std::size_t>(bits) + 7) / 8), p_(limbs(p)), n_(limbs(n)), b_(p_.enter(limbs(b))),
          base_{p_.enter(limbs(x)), p_.enter(limbs(y)), p_.one()} {}
    Limbs limbs(const char *hex_digits) const {
        Bytes b;
        unhex(hex_digits, b);
        return big::from_bytes(b, (size_ + 3) / 4);
    }

    // The first bits of a hash or of random octets: as many as n has.
    Bytes leftmost(const Bytes &t) const {
        Bytes b = t.substr(0, size_);
        if (bits_ != 521 || b.size() < size_) return b;
        for (std::size_t i = b.size(); i-- > 0;) { // 7 bits to the right
            unsigned v = static_cast<unsigned char>(b[i]) >> 7;
            if (i) v |= static_cast<unsigned>(static_cast<unsigned char>(b[i - 1])) << 1;
            b[i] = static_cast<char>(v & 0xff);
        }
        return b;
    }
    Limbs digest(const Bytes &hash) const { return n_.reduce(leftmost(hash)); }

    bool decoded(const Bytes &q, Point &out) const {
        if (q.size() != 1 + 2 * size_ || q[0] != '\x04') return false;
        Limbs x = big::from_bytes(q.substr(1, size_), p_.size()), y = big::from_bytes(q.substr(1 + size_), p_.size());
        Limbs a = x, b = y;
        if (!big::subtract(a, p_.value()) || !big::subtract(b, p_.value())) return false;
        out = {p_.enter(x), p_.enter(y), p_.one()};
        // y^2 = x^3 - 3x + b
        Limbs right = p_.mul(p_.mul(out.x, out.x), out.x);
        for (int i = 0; i < 3; ++i) right = p_.sub(right, out.x);
        return big::equal(p_.mul(out.y, out.y), p_.add(right, b_));
    }
    Bytes encoded(const Point &p) const {
        Limbs w = p_.inverse(p.z);
        return '\x04' + big::to_bytes(p_.leave(p_.mul(p.x, w)), size_) + big::to_bytes(p_.leave(p_.mul(p.y, w)), size_);
    }

    // Complete for all points, also equal ones and infinity: algorithm 4 of
    // Renes, Costello and Batina, "Complete addition formulas for prime order
    // elliptic curves" (2015).
    Point plus(const Point &a, const Point &b) const {
        const big::Modulus &f = p_;
        Limbs t0 = f.mul(a.x, b.x), t1 = f.mul(a.y, b.y), t2 = f.mul(a.z, b.z);
        Limbs t3 = f.sub(f.mul(f.add(a.x, a.y), f.add(b.x, b.y)), f.add(t0, t1));
        Limbs t4 = f.sub(f.mul(f.add(a.y, a.z), f.add(b.y, b.z)), f.add(t1, t2));
        Limbs y = f.sub(f.mul(f.add(a.x, a.z), f.add(b.x, b.z)), f.add(t0, t2));
        Limbs x = f.sub(y, f.mul(b_, t2));
        x = f.add(x, f.add(x, x));
        Limbs z = f.sub(t1, x);
        x = f.add(t1, x);
        y = f.mul(b_, y);
        t2 = f.add(t2, f.add(t2, t2));
        y = f.sub(f.sub(y, t2), t0);
        y = f.add(y, f.add(y, y));
        t0 = f.sub(f.add(t0, f.add(t0, t0)), t2);
        t1 = f.mul(t4, y);
        t2 = f.mul(t0, y);
        y = f.add(f.mul(x, z), t2);
        x = f.sub(f.mul(t3, x), t1);
        z = f.add(f.mul(t4, z), f.mul(t3, t0));
        return {std::move(x), std::move(y), std::move(z)};
    }
    // The time doesn't depend on the scalar.
    Point times(const Point &p, const Limbs &scalar) const {
        const Limbs zero(p_.size(), 0);
        std::vector<Limbs> xs{zero}, ys{p_.one()}, zs{zero};
        Point m{zero, p_.one(), zero};
        for (int i = 1; i < 16; ++i) {
            m = plus(m, p);
            xs.push_back(m.x), ys.push_back(m.y), zs.push_back(m.z);
        }
        Point r{zero, p_.one(), zero};
        for (std::size_t i = 8 * scalar.size(); i-- > 0;) {
            for (int k = 0; k < 4; ++k) r = plus(r, r);
            std::uint32_t digit = (scalar[i / 8] >> (4 * (i % 8))) & 15;
            big::Modulus::pick(xs, digit, m.x);
            big::Modulus::pick(ys, digit, m.y);
            big::Modulus::pick(zs, digit, m.z);
            r = plus(r, m);
        }
        return r;
    }

    int bits_;
    std::size_t size_;
    big::Modulus p_, n_;
    Limbs b_;
    Point base_;
};

} // namespace crypto
} // namespace security
} // namespace coil
