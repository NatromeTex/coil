// coil.util helper classes: Math, Objects, Random, UUID.
// Included at the end of <coil/runtime.hpp>.
#pragma once

#include <coil/runtime.hpp>

#include <random>

namespace coil {
namespace util {

// ---- Math -------------------------------------------------------------------
// java.lang.Math semantics, including NaN and -0.0 handling.

class Math {
public:
    static inline const Nullable<Double> PI = 3.141592653589793;
    static inline const Nullable<Double> E = 2.718281828459045;

    static Nullable<Int> abs(const Nullable<Int> &a) { // abs(MIN_VALUE) is MIN_VALUE, as in Java
        Int v = rt::need(a, "Math.abs() argument is null");
        return v < 0 ? rt::ineg(v) : v;
    }
    static Nullable<Float> abs(const Nullable<Float> &a) { return std::fabs(rt::need(a, "Math.abs() argument is null")); }
    static Nullable<Double> abs(const Nullable<Double> &a) { return std::fabs(rt::need(a, "Math.abs() argument is null")); }

    static Nullable<Int> min(const Nullable<Int> &a, const Nullable<Int> &b) {
        Int x = rt::need(a, "Math.min() argument is null"), y = rt::need(b, "Math.min() argument is null");
        return x <= y ? x : y;
    }
    static Nullable<Float> min(const Nullable<Float> &a, const Nullable<Float> &b) {
        return fmin(rt::need(a, "Math.min() argument is null"), rt::need(b, "Math.min() argument is null"));
    }
    static Nullable<Double> min(const Nullable<Double> &a, const Nullable<Double> &b) {
        return fmin(rt::need(a, "Math.min() argument is null"), rt::need(b, "Math.min() argument is null"));
    }
    static Nullable<Int> max(const Nullable<Int> &a, const Nullable<Int> &b) {
        Int x = rt::need(a, "Math.max() argument is null"), y = rt::need(b, "Math.max() argument is null");
        return x >= y ? x : y;
    }
    static Nullable<Float> max(const Nullable<Float> &a, const Nullable<Float> &b) {
        return fmax(rt::need(a, "Math.max() argument is null"), rt::need(b, "Math.max() argument is null"));
    }
    static Nullable<Double> max(const Nullable<Double> &a, const Nullable<Double> &b) {
        return fmax(rt::need(a, "Math.max() argument is null"), rt::need(b, "Math.max() argument is null"));
    }

    static Nullable<Double> pow(const Nullable<Double> &a, const Nullable<Double> &b) {
        Double x = rt::need(a, "Math.pow() argument is null"), y = rt::need(b, "Math.pow() argument is null");
        // Java: pow(x, NaN) is NaN even for x == 1; pow(±1, ±Infinity) is NaN.
        if (y != y) return std::numeric_limits<Double>::quiet_NaN();
        if (std::fabs(x) == 1 && std::isinf(y)) return std::numeric_limits<Double>::quiet_NaN();
        return std::pow(x, y);
    }
    static Nullable<Double> sqrt(const Nullable<Double> &a) { return std::sqrt(rt::need(a, "Math.sqrt() argument is null")); }
    static Nullable<Double> floor(const Nullable<Double> &a) { return std::floor(rt::need(a, "Math.floor() argument is null")); }
    static Nullable<Double> ceil(const Nullable<Double> &a) { return std::ceil(rt::need(a, "Math.ceil() argument is null")); }

    // Nearest Int, ties toward positive infinity; NaN is 0; clamped to Int's range.
    static Nullable<Int> round(const Nullable<Double> &a) {
        Double v = rt::need(a, "Math.round() argument is null");
        if (v != v) return Int(0);
        Double r = std::floor(v);
        if (v - r >= 0.5) r += 1;
        if (r >= 9223372036854775807.0) return std::numeric_limits<Int>::max();
        if (r <= -9223372036854775808.0) return std::numeric_limits<Int>::min();
        return static_cast<Int>(r);
    }

private:
    template <class F>
    static F fmin(F x, F y) {
        if (x != x) return x;
        if (y != y) return y;
        if (x == 0 && y == 0) return std::signbit(x) ? x : y; // min(-0.0, 0.0) is -0.0
        return x <= y ? x : y;
    }
    template <class F>
    static F fmax(F x, F y) {
        if (x != x) return x;
        if (y != y) return y;
        if (x == 0 && y == 0) return std::signbit(x) ? y : x;
        return x >= y ? x : y;
    }
};

// ---- Objects ----------------------------------------------------------------

namespace detail {
template <class T> struct ValueType { using type = T; };
template <class T> struct ValueType<Nullable<T>> { using type = T; };
} // namespace detail

class Objects {
public:
    // Both null, or equal by equals(). Values of different types are never
    // equal (Objects.equals(1, 1.0) is false, as in Java).
    template <class A, class B>
    static Nullable<Boolean> equals(const A &a, const B &b) {
        if (rt::is_null(a) || rt::is_null(b)) return rt::is_null(a) && rt::is_null(b);
        using VA = std::decay_t<decltype(rt::value(a))>;
        using VB = std::decay_t<decltype(rt::value(b))>;
        if constexpr (std::is_same_v<VA, VB>) {
            return rt::jeq(rt::value(a), rt::value(b));
        } else {
            return false;
        }
    }

    // Arrays.hashCode of the arguments.
    template <class... A>
    static Nullable<Int> hash(const A &...args) {
        std::uint32_t h = 1;
        ((h = 31 * h + static_cast<std::uint32_t>(hash_of(args))), ...);
        return Int(static_cast<std::int32_t>(h));
    }

    template <class T>
    static Nullable<Int> hashCode(const T &v) {
        return Int(hash_of(v));
    }

    template <class T>
    static Nullable<typename detail::ValueType<T>::type> requireNonNull(const T &v) {
        if (rt::is_null(v)) throw Panic("NullPointerException");
        return rt::value(v);
    }
    template <class T>
    static Nullable<typename detail::ValueType<T>::type> requireNonNull(const T &v, const Nullable<String> &message) {
        if (rt::is_null(v)) throw Panic("NullPointerException: " + rt::str(message));
        return rt::value(v);
    }

    template <class T>
    static Nullable<Boolean> isNull(const T &v) {
        return rt::is_null(v);
    }
    template <class T>
    static Nullable<Boolean> nonNull(const T &v) {
        return !rt::is_null(v);
    }

    template <class T>
    static Nullable<String> toString(const T &v) {
        return rt::str(v);
    }
    template <class T>
    static Nullable<String> toString(const T &v, const Nullable<String> &fallback) {
        return rt::is_null(v) ? fallback : Nullable<String>(rt::str(v));
    }

private:
    static std::int32_t hash_of(NullT) { return 0; }
    template <class T>
    static std::int32_t hash_of(const T &v) {
        return rt::jhash(v);
    }
};

// ---- Random -----------------------------------------------------------------
// java.util.Random's generator (48-bit LCG): a seeded Random gives the same
// numbers as Java's. Copying a Random copies its state.

class Random : public Object {
public:
    Random() { set(std::random_device{}() ^ (static_cast<std::uint64_t>(std::random_device{}()) << 32)); }
    explicit Random(const Nullable<Int> &seed) { set(static_cast<std::uint64_t>(rt::need(seed, "Random seed is null"))); }

    void setSeed(const Nullable<Int> &seed) { set(static_cast<std::uint64_t>(rt::need(seed, "setSeed() argument is null"))); }

    Nullable<Int> nextInt() { return Int(next(32)); }

    Nullable<Int> nextInt(const Nullable<Int> &bound) {
        Int b = rt::need(bound, "nextInt() bound is null");
        if (b <= 0) throw Panic("IllegalArgumentException: bound must be positive");
        if (b > 2147483647) throw Panic("IllegalArgumentException: bound must be at most 2147483647");
        auto n = static_cast<std::int32_t>(b);
        std::int32_t r = next(31);
        std::int32_t m = n - 1;
        if ((n & m) == 0) return Int(static_cast<std::int32_t>((static_cast<std::int64_t>(n) * r) >> 31));
        for (std::int32_t u = r; wrap32(static_cast<std::int64_t>(u) - (r = u % n) + m) < 0; u = next(31)) {
        }
        return Int(r);
    }

    // A value in [origin, bound) (Java 17's RandomGenerator.nextInt(int, int)).
    Nullable<Int> nextInt(const Nullable<Int> &origin, const Nullable<Int> &bound) {
        Int o = rt::need(origin, "nextInt() origin is null"), b = rt::need(bound, "nextInt() bound is null");
        if (o >= b) throw Panic("IllegalArgumentException: bound must be greater than origin");
        if (o < -2147483648LL || b > 2147483647) {
            throw Panic("IllegalArgumentException: origin and bound must be within Int 32-bit range");
        }
        auto lo = static_cast<std::int32_t>(o), hi = static_cast<std::int32_t>(b);
        std::int32_t r = next(32);
        std::int32_t n = wrap32(static_cast<std::int64_t>(hi) - lo), m = wrap32(static_cast<std::int64_t>(n) - 1);
        if ((n & m) == 0) return Int(wrap32(static_cast<std::int64_t>(r & m) + lo));
        if (n > 0) {
            for (std::int32_t u = static_cast<std::int32_t>(static_cast<std::uint32_t>(r) >> 1);
                 wrap32(static_cast<std::int64_t>(u) + m - (r = u % n)) < 0;
                 u = static_cast<std::int32_t>(static_cast<std::uint32_t>(next(32)) >> 1)) {
            }
            return Int(wrap32(static_cast<std::int64_t>(r) + lo));
        }
        while (r < lo || r >= hi) r = next(32);
        return Int(r);
    }

    Nullable<Double> nextDouble() {
        auto hi = static_cast<std::int64_t>(next(26)), lo = static_cast<std::int64_t>(next(27));
        return static_cast<Double>((hi << 27) + lo) * 0x1.0p-53;
    }

    Nullable<Boolean> nextBoolean() { return next(1) != 0; }

    String coil_str() const { return "coil.util.Random@" + rt::hex(static_cast<Int>(identity())); }
    bool coil_eq(const Random &o) const { return identity() == o.identity(); }
    Int coil_hash() const { return static_cast<Int>(identity()); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<Random> &o) { return rt::same(*this, o); }

private:
    static constexpr std::uint64_t mult = 0x5DEECE66DULL, mask = (1ULL << 48) - 1;
    std::uint64_t seed_ = 0;

    void set(std::uint64_t s) { seed_ = (s ^ mult) & mask; }
    std::int32_t next(int bits) {
        seed_ = (seed_ * mult + 0xB) & mask;
        return static_cast<std::int32_t>(static_cast<std::uint32_t>(seed_ >> (48 - bits)));
    }
    static std::int32_t wrap32(std::int64_t v) {
        return static_cast<std::int32_t>(static_cast<std::uint32_t>(static_cast<std::uint64_t>(v)));
    }
};

// ---- UUID -------------------------------------------------------------------

class UUID : public Object {
public:
    UUID() = default;
    UUID(std::uint64_t msb, std::uint64_t lsb) : msb_(msb), lsb_(lsb) {}

    // A version 4 (random) UUID.
    static Nullable<UUID> randomUUID() {
        static thread_local std::mt19937_64 gen([] {
            std::random_device rd;
            std::seed_seq seq{rd(), rd(), rd(), rd(), rd(), rd(), rd(), rd()};
            return std::mt19937_64(seq);
        }());
        std::uint64_t msb = gen(), lsb = gen();
        msb = (msb & ~0xF000ULL) | 0x4000ULL;
        lsb = (lsb & 0x3FFFFFFFFFFFFFFFULL) | 0x8000000000000000ULL;
        return UUID(msb, lsb);
    }

    // "123e4567-e89b-12d3-a456-426614174000": five groups of hex digits,
    // at most 8-4-4-4-12 long.
    static Nullable<UUID> fromString(const Nullable<String> &text) {
        const String &s = rt::need(text, "UUID.fromString() argument is null");
        static const std::size_t max_len[5] = {8, 4, 4, 4, 12};
        std::uint64_t part[5] = {0};
        std::size_t k = 0, digits = 0;
        for (std::size_t i = 0; i <= s.size(); i++) {
            char c = i < s.size() ? s[i] : '-';
            if (c == '-') {
                if (digits == 0 || k >= 5) invalid(s);
                k++, digits = 0;
                continue;
            }
            int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
            if (d < 0 || k >= 5 || ++digits > max_len[k]) invalid(s);
            part[k] = (part[k] << 4) | static_cast<std::uint64_t>(d);
        }
        if (k != 5) invalid(s);
        return UUID(part[0] << 32 | part[1] << 16 | part[2], part[3] << 48 | part[4]);
    }

    String coil_str() const {
        char buf[40];
        std::snprintf(buf, sizeof buf, "%08llx-%04llx-%04llx-%04llx-%012llx",
                      static_cast<unsigned long long>(msb_ >> 32), static_cast<unsigned long long>((msb_ >> 16) & 0xFFFF),
                      static_cast<unsigned long long>(msb_ & 0xFFFF), static_cast<unsigned long long>(lsb_ >> 48),
                      static_cast<unsigned long long>(lsb_ & 0xFFFFFFFFFFFFULL));
        return buf;
    }
    bool coil_eq(const UUID &o) const { return msb_ == o.msb_ && lsb_ == o.lsb_; }
    Int coil_hash() const {
        std::uint64_t h = msb_ ^ lsb_;
        return static_cast<std::int32_t>(static_cast<std::uint32_t>(h >> 32) ^ static_cast<std::uint32_t>(h));
    }

    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<UUID> &o) { return !o.is_null() && coil_eq(o.unchecked()); }
    // Unsigned order of the 128-bit value (Java 20+).
    Nullable<Int> compareTo(const Nullable<UUID> &o) {
        const UUID &u = rt::need(o, "compareTo() argument is null");
        if (msb_ != u.msb_) return Int(msb_ < u.msb_ ? -1 : 1);
        if (lsb_ != u.lsb_) return Int(lsb_ < u.lsb_ ? -1 : 1);
        return Int(0);
    }

private:
    std::uint64_t msb_ = 0, lsb_ = 0;

    [[noreturn]] static void invalid(const String &s) {
        throw Panic("IllegalArgumentException: Invalid UUID string: " + s);
    }
};

} // namespace util
} // namespace coil
