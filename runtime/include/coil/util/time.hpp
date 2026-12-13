// coil.util date and time: Date, DateTime, Instant, Duration (java.time's
// LocalDate, LocalDateTime, Instant, Duration). Included at the end of
// <coil/runtime.hpp>.
//
// Calendar arithmetic is proleptic Gregorian on plain integers (C++17 has no
// std::chrono calendar). Results, toString() forms, hash codes and exception
// messages follow the JDK.
#pragma once

#include <coil/runtime.hpp>

#include <chrono>
#include <ctime>
#include <vector>

namespace coil {
namespace util {
class Date;
class DateTime;
class Instant;
class Duration;
} // namespace util

namespace rt {
namespace tm {

constexpr Int nanos_per_second = 1000000000;
constexpr Int seconds_per_day = 86400;
constexpr Int nanos_per_day = nanos_per_second * seconds_per_day;
constexpr Int max_year = 999999999;
constexpr Int min_epoch_day = -365243219162LL, max_epoch_day = 365241780471LL;

[[noreturn]] inline void date_error(const String &msg) { throw Panic("DateTimeException: " + msg); }
[[noreturn]] inline void overflow() { throw Panic("ArithmeticException: long overflow"); }

inline Int add_exact(Int a, Int b) {
    Int r;
    if (__builtin_add_overflow(a, b, &r)) overflow();
    return r;
}
inline Int sub_exact(Int a, Int b) {
    Int r;
    if (__builtin_sub_overflow(a, b, &r)) overflow();
    return r;
}
inline Int mul_exact(Int a, Int b) {
    Int r;
    if (__builtin_mul_overflow(a, b, &r)) overflow();
    return r;
}
inline Int floor_div(Int a, Int b) {
    Int q = a / b;
    return (a % b != 0 && ((a < 0) != (b < 0))) ? q - 1 : q;
}
inline Int floor_mod(Int a, Int b) { return a - floor_div(a, b) * b; }

inline void check_field(const char *field, Int lo, Int hi, Int v, const char *range = nullptr) {
    if (v < lo || v > hi) {
        String r = range ? String(range) : str(lo) + " - " + str(hi);
        date_error(String("Invalid value for ") + field + " (valid values " + r + "): " + str(v));
    }
}

inline bool is_leap(Int y) { return (y & 3) == 0 && (y % 100 != 0 || y % 400 == 0); }
inline Int month_length(Int y, Int m) {
    static const int len[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return m == 2 && is_leap(y) ? 29 : len[m - 1];
}

// Days since 1970-01-01 (Howard Hinnant's days_from_civil).
inline Int epoch_day(Int y, Int m, Int d) {
    y -= m <= 2;
    Int era = floor_div(y, 400);
    Int yoe = y - era * 400;
    Int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    Int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}
inline void civil(Int z, Int &y, Int &m, Int &d) {
    z += 719468;
    Int era = floor_div(z, 146097);
    Int doe = z - era * 146097;
    Int yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    Int doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    Int mp = (5 * doy + 2) / 153;
    d = doy - (153 * mp + 2) / 5 + 1;
    m = mp < 10 ? mp + 3 : mp - 9;
    y = yoe + era * 400 + (m <= 2);
}

inline const char *month_upper(Int m) {
    static const char *const n[] = {"JANUARY", "FEBRUARY", "MARCH",     "APRIL",   "MAY",      "JUNE",
                                    "JULY",    "AUGUST",   "SEPTEMBER", "OCTOBER", "NOVEMBER", "DECEMBER"};
    return n[m - 1];
}
inline const char *month_title(Int m) {
    static const char *const n[] = {"January", "February", "March",     "April",   "May",      "June",
                                    "July",    "August",   "September", "October", "November", "December"};
    return n[m - 1];
}
inline const char *dow_upper(Int i) {
    static const char *const n[] = {"MONDAY", "TUESDAY", "WEDNESDAY", "THURSDAY", "FRIDAY", "SATURDAY", "SUNDAY"};
    return n[i];
}
inline const char *dow_title(Int i) {
    static const char *const n[] = {"Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday"};
    return n[i];
}

inline String pad(Int v, int width) {
    String s = str(v < 0 ? -v : v);
    if (s.size() < static_cast<std::size_t>(width)) s.insert(0, width - s.size(), '0');
    return v < 0 ? "-" + s : s;
}

// ISO year: 4 digits, a sign beyond 9999, "-0001" before year 1.
inline String iso_year(Int y) {
    Int a = y < 0 ? -y : y;
    if (a < 1000) return (y < 0 ? "-" : "") + pad(a, 4);
    return (y > 9999 ? "+" : "") + str(y);
}

// 14:03, 14:03:07, 14:03:07.120, 14:03:07.000120, ... (LocalTime.toString).
inline String iso_time(Int nod, bool always_seconds) {
    Int h = nod / (3600 * nanos_per_second), mi = nod / (60 * nanos_per_second) % 60;
    Int s = nod / nanos_per_second % 60, n = nod % nanos_per_second;
    String out = pad(h, 2) + ":" + pad(mi, 2);
    if (s > 0 || n > 0 || always_seconds) {
        out += ":" + pad(s, 2);
        if (n > 0) {
            if (n % 1000000 == 0) {
                out += "." + pad(n / 1000000, 3);
            } else if (n % 1000 == 0) {
                out += "." + pad(n / 1000, 6);
            } else {
                out += "." + pad(n, 9);
            }
        }
    }
    return out;
}

// ---- ISO parsing ------------------------------------------------------------

struct IsoParser {
    const String &text;
    std::size_t i = 0;

    [[noreturn]] void fail() const {
        throw Panic("DateTimeParseException: Text '" + text + "' could not be parsed at index " +
                    str(static_cast<Int>(i)));
    }
    bool at(char c) const { return i < text.size() && text[i] == c; }
    void expect(char c) {
        if (!at(c)) fail();
        i++;
    }
    bool digit() const { return i < text.size() && text[i] >= '0' && text[i] <= '9'; }
    // Errors point at the start of the field, as Java's do.
    Int fixed(int n) {
        std::size_t start = i;
        Int v = 0;
        for (int k = 0; k < n; k++) {
            if (!digit()) {
                i = start;
                fail();
            }
            v = v * 10 + (text[i++] - '0');
        }
        return v;
    }
    // 4 digits, or a sign and 4 to 9 digits.
    Int year() {
        std::size_t start = i;
        bool neg = false, sign = at('+') || at('-');
        if (sign) neg = text[i++] == '-';
        Int v = 0;
        int n = 0;
        while (digit() && n < 10) v = v * 10 + (text[i++] - '0'), n++;
        if (n < 4 || (!sign && n > 4) || n > 9) {
            i = start;
            fail();
        }
        return neg ? -v : v;
    }
    void date(Int &y, Int &m, Int &d) {
        y = year();
        expect('-');
        m = fixed(2);
        expect('-');
        d = fixed(2);
    }
    // HH:mm[:ss[.fraction]] as nano of day; seconds required if `need_seconds`.
    void time(Int &h, Int &mi, Int &s, Int &n, bool need_seconds) {
        h = fixed(2);
        expect(':');
        mi = fixed(2);
        s = n = 0;
        if (need_seconds || at(':')) {
            expect(':');
            s = fixed(2);
            if (at('.')) {
                i++;
                int k = 0;
                while (digit() && k < 9) n = n * 10 + (text[i++] - '0'), k++;
                if (k == 0) fail();
                while (k++ < 9) n *= 10;
            }
        }
    }
    void end() const {
        if (i != text.size()) {
            throw Panic("DateTimeParseException: Text '" + text + "' could not be parsed, unparsed text found at index " +
                        str(static_cast<Int>(i)));
        }
    }
    // A DateTimeException from the values: "Text '...' could not be parsed: <reason>".
    template <class F>
    auto build(F &&f) const {
        try {
            return f();
        } catch (const Panic &e) {
            String m = e.what();
            const String prefix = "DateTimeException: ";
            if (m.compare(0, prefix.size(), prefix) == 0) m = m.substr(prefix.size());
            throw Panic("DateTimeParseException: Text '" + text + "' could not be parsed: " + m);
        }
    }
};

inline void check_time(Int h, Int mi, Int s, Int n) {
    check_field("HourOfDay", 0, 23, h);
    check_field("MinuteOfHour", 0, 59, mi);
    check_field("SecondOfMinute", 0, 59, s);
    check_field("NanoOfSecond", 0, 999999999, n);
}

// ---- Patterns (DateTimeFormatter.ofPattern) -----------------------------------

struct Fields {
    Int year, month, day, doy, dow; // dow: 0 = Monday
    bool has_time;
    Int hour, minute, second, nano;
};

struct PatternToken {
    char letter; // 0 for literal text
    int count;
    String text;
};

inline std::vector<PatternToken> compile_pattern(const String &p) {
    std::vector<PatternToken> out;
    auto bad = [](const String &msg) { throw Panic("IllegalArgumentException: " + msg); };
    for (std::size_t i = 0; i < p.size();) {
        char c = p[i];
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) {
            int n = 0;
            while (i < p.size() && p[i] == c) i++, n++;
            static const char *const known = "yuMLdDEaHhkKmsS";
            if (!std::strchr(known, c)) bad(String("Unknown pattern letter: ") + c);
            int maxc = (c == 'y' || c == 'u' || c == 'S') ? 19 : (c == 'M' || c == 'L' || c == 'E') ? 5 : c == 'D' ? 3
                       : c == 'a' ? 1 : 2;
            if (c == 'S' && n > 9) maxc = 9;
            if (n > maxc) bad(String("Too many pattern letters: ") + c);
            out.push_back({c, n, ""});
        } else if (c == '\'') {
            i++;
            if (i < p.size() && p[i] == '\'') {
                out.push_back({0, 0, "'"});
                i++;
                continue;
            }
            String lit;
            for (;;) {
                if (i >= p.size()) bad("Pattern ends with an incomplete string literal: " + p);
                if (p[i] == '\'') {
                    if (i + 1 < p.size() && p[i + 1] == '\'') {
                        lit += '\'';
                        i += 2;
                        continue;
                    }
                    i++;
                    break;
                }
                lit += p[i++];
            }
            out.push_back({0, 0, lit});
        } else if (c == '{' || c == '}' || c == '#') {
            bad(String("Pattern includes reserved character: '") + c + "'");
        } else if (c == '[' || c == ']') {
            i++; // optional section: every field is present when formatting
        } else {
            out.push_back({0, 0, String(1, c)});
            i++;
        }
    }
    return out;
}

inline String format_fields(const String &pattern, const Fields &f) {
    std::vector<PatternToken> tokens = compile_pattern(pattern);
    String out;
    for (const auto &t : tokens) {
        if (!t.letter) {
            out += t.text;
            continue;
        }
        int n = t.count;
        auto time_field = [&](const char *name) {
            if (!f.has_time) throw Panic(String("UnsupportedTemporalTypeException: Unsupported field: ") + name);
        };
        switch (t.letter) {
        case 'y':
        case 'u': {
            Int y = t.letter == 'y' && f.year <= 0 ? 1 - f.year : f.year; // y: year of era
            if (n == 2) {
                out += pad(floor_mod(y, 100), 2);
            } else {
                if (n >= 4 && y > 9999 && str(y).size() > static_cast<std::size_t>(n)) out += "+";
                out += pad(y, n);
            }
            break;
        }
        case 'M':
        case 'L':
            out += n <= 2 ? pad(f.month, n) : n == 3 ? String(month_title(f.month)).substr(0, 3)
                   : n == 4 ? String(month_title(f.month)) : String(month_title(f.month)).substr(0, 1);
            break;
        case 'd': out += pad(f.day, n); break;
        case 'D': out += pad(f.doy, n); break;
        case 'E':
            out += n <= 3 ? String(dow_title(f.dow)).substr(0, 3) : n == 4 ? String(dow_title(f.dow))
                                                                         : String(dow_title(f.dow)).substr(0, 1);
            break;
        case 'a': time_field("AmPmOfDay"); out += f.hour < 12 ? "AM" : "PM"; break;
        case 'H': time_field("HourOfDay"); out += pad(f.hour, n); break;
        case 'k': time_field("ClockHourOfDay"); out += pad(f.hour == 0 ? 24 : f.hour, n); break;
        case 'K': time_field("HourOfAmPm"); out += pad(f.hour % 12, n); break;
        case 'h': time_field("ClockHourOfAmPm"); out += pad(f.hour % 12 == 0 ? 12 : f.hour % 12, n); break;
        case 'm': time_field("MinuteOfHour"); out += pad(f.minute, n); break;
        case 's': time_field("SecondOfMinute"); out += pad(f.second, n); break;
        case 'S': time_field("NanoOfSecond"); out += pad(f.nano, 9).substr(0, n); break;
        default: break;
        }
    }
    return out;
}

inline Int java_hash(Int v) { return static_cast<std::int32_t>(static_cast<std::uint32_t>(v ^ static_cast<Int>(static_cast<std::uint64_t>(v) >> 32))); }

} // namespace tm
} // namespace rt

namespace util {

// ---- Duration ---------------------------------------------------------------

class Duration : public Object {
public:
    static Nullable<Duration> ZERO; // not const: generated code calls non-const methods; immutable anyway

    Duration() = default;

    static Duration make(Int secs, Int nano_adjust) {
        Int s = rt::tm::add_exact(secs, rt::tm::floor_div(nano_adjust, rt::tm::nanos_per_second));
        Duration d;
        d.secs_ = s;
        d.nanos_ = rt::tm::floor_mod(nano_adjust, rt::tm::nanos_per_second);
        return d;
    }

    static Nullable<Duration> ofDays(const Nullable<Int> &n) {
        return make(rt::tm::mul_exact(rt::need(n, "ofDays() argument is null"), 86400), 0);
    }
    static Nullable<Duration> ofHours(const Nullable<Int> &n) {
        return make(rt::tm::mul_exact(rt::need(n, "ofHours() argument is null"), 3600), 0);
    }
    static Nullable<Duration> ofMinutes(const Nullable<Int> &n) {
        return make(rt::tm::mul_exact(rt::need(n, "ofMinutes() argument is null"), 60), 0);
    }
    static Nullable<Duration> ofSeconds(const Nullable<Int> &n) { return make(rt::need(n, "ofSeconds() argument is null"), 0); }
    static Nullable<Duration> ofSeconds(const Nullable<Int> &n, const Nullable<Int> &adj) {
        return make(rt::need(n, "ofSeconds() argument is null"), rt::need(adj, "ofSeconds() argument is null"));
    }
    static Nullable<Duration> ofMillis(const Nullable<Int> &n) {
        Int ms = rt::need(n, "ofMillis() argument is null");
        return make(rt::tm::floor_div(ms, 1000), rt::tm::floor_mod(ms, 1000) * 1000000);
    }
    static Nullable<Duration> ofNanos(const Nullable<Int> &n) { return make(0, rt::need(n, "ofNanos() argument is null")); }

    // PnDTnHnMn.nS, where each part may have a sign, and any may be left out.
    static Nullable<Duration> parse(const Nullable<String> &text) {
        const String &s = rt::need(text, "Duration.parse() text is null");
        auto bad = [] { return Panic("DateTimeParseException: Text cannot be parsed to a Duration"); };
        auto is = [&s](std::size_t at, char upper) { return at < s.size() && (s[at] == upper || s[at] == upper + 32); };
        std::size_t i = 0;
        bool minus = false;
        if (i < s.size() && (s[i] == '-' || s[i] == '+')) minus = s[i++] == '-';
        if (!is(i++, 'P')) throw bad();
        Int secs = 0, nanos = 0;
        bool time = false, any = false;
        static const char units[] = "DHMS";
        static const Int sizes[] = {86400, 3600, 60, 1};
        for (std::size_t next = 0; i < s.size();) {
            if (!time && is(i, 'T')) {
                time = true;
                any = false; // a part must follow
                next = 1;
                i++;
                continue;
            }
            bool negative = false;
            if (s[i] == '-' || s[i] == '+') negative = s[i++] == '-';
            Int n = 0, fraction = 0;
            std::size_t digits = 0;
            for (; i < s.size() && s[i] >= '0' && s[i] <= '9'; i++, digits++) {
                n = rt::tm::add_exact(rt::tm::mul_exact(n, 10), s[i] - '0');
            }
            bool point = digits && i < s.size() && (s[i] == '.' || s[i] == ',');
            if (point) {
                std::size_t places = 0;
                for (i++; i < s.size() && s[i] >= '0' && s[i] <= '9'; i++, places++) fraction = fraction * 10 + (s[i] - '0');
                if (places > 9) throw bad();
                for (; places < 9; places++) fraction *= 10;
            }
            std::size_t end = time ? 4 : 1;
            while (next < end && !is(i, units[next])) next++;
            if (!digits || next == end || (point && next != 3)) throw bad();
            secs = rt::tm::add_exact(secs, rt::tm::mul_exact(negative ? -n : n, sizes[next]));
            nanos = negative ? -fraction : fraction;
            any = true;
            next++;
            i++;
        }
        if (!any) throw bad();
        Duration d = make(secs, nanos);
        return minus ? d.negated() : Nullable<Duration>(d);
    }

    static Nullable<Duration> between(const Nullable<Instant> &a, const Nullable<Instant> &b);
    static Nullable<Duration> between(const Nullable<DateTime> &a, const Nullable<DateTime> &b);

    Nullable<Int> toDays() { return secs_ / 86400; }
    Nullable<Int> toHours() { return secs_ / 3600; }
    Nullable<Int> toMinutes() { return secs_ / 60; }
    Nullable<Int> toSeconds() { return secs_; }
    Nullable<Int> getSeconds() { return secs_; }
    Nullable<Int> getNano() { return nanos_; }

    Nullable<Int> toMillis() {
        Int s = secs_, n = nanos_;
        if (s < 0) s += 1, n -= rt::tm::nanos_per_second;
        return rt::tm::add_exact(rt::tm::mul_exact(s, 1000), n / 1000000);
    }
    Nullable<Int> toNanos() {
        Int s = secs_, n = nanos_;
        if (s < 0) s += 1, n -= rt::tm::nanos_per_second;
        return rt::tm::add_exact(rt::tm::mul_exact(s, rt::tm::nanos_per_second), n);
    }

    Nullable<Duration> plus(const Nullable<Duration> &o) {
        const Duration &d = rt::need(o, "plus() argument is null");
        return add(d.secs_, d.nanos_);
    }
    Nullable<Duration> minus(const Nullable<Duration> &o) {
        const Duration &d = rt::need(o, "minus() argument is null");
        if (d.secs_ == std::numeric_limits<Int>::min()) return add(std::numeric_limits<Int>::max(), -d.nanos_).add(1, 0);
        return add(-d.secs_, -d.nanos_);
    }

    // Exact: overflow throws ArithmeticException.
    Nullable<Duration> multipliedBy(const Nullable<Int> &k) {
        Int m = rt::need(k, "multipliedBy() argument is null");
        __extension__ typedef __int128 wide;
        wide total = (static_cast<wide>(secs_) * rt::tm::nanos_per_second + nanos_) * m;
        wide s = total / rt::tm::nanos_per_second, n = total % rt::tm::nanos_per_second;
        if (n < 0) n += rt::tm::nanos_per_second, s -= 1;
        if (s > std::numeric_limits<Int>::max() || s < std::numeric_limits<Int>::min()) {
            throw Panic("ArithmeticException: Exceeds capacity of Duration");
        }
        Duration d;
        d.secs_ = static_cast<Int>(s);
        d.nanos_ = static_cast<Int>(n);
        return d;
    }
    Nullable<Duration> negated() { return multipliedBy(Int(-1)); }
    Nullable<Duration> abs() { return secs_ < 0 ? negated() : Nullable<Duration>(*this); }
    Nullable<Boolean> isZero() { return secs_ == 0 && nanos_ == 0; }
    Nullable<Boolean> isNegative() { return secs_ < 0; }

    Int coil_cmp(const Duration &o) const { return secs_ != o.secs_ ? (secs_ < o.secs_ ? -1 : 1) : nanos_ - o.nanos_; }
    Nullable<Int> compareTo(const Nullable<Duration> &o) { return coil_cmp(rt::need(o, "compareTo() argument is null")); }

    // PT8H6M12.345S (Duration.toString)
    String coil_str() const {
        if (secs_ == 0 && nanos_ == 0) return "PT0S";
        Int eff = secs_;
        if (secs_ < 0 && nanos_ > 0) eff++;
        Int h = eff / 3600, mi = (eff % 3600) / 60, s = eff % 60;
        String out = "PT";
        if (h != 0) out += rt::str(h) + "H";
        if (mi != 0) out += rt::str(mi) + "M";
        if (s == 0 && nanos_ == 0 && out.size() > 2) return out;
        if (secs_ < 0 && nanos_ > 0 && s == 0) {
            out += "-0";
        } else {
            out += rt::str(s);
        }
        if (nanos_ > 0) {
            std::size_t pos = out.size();
            out += rt::str(secs_ < 0 ? 2 * rt::tm::nanos_per_second - nanos_ : nanos_ + rt::tm::nanos_per_second);
            while (out.back() == '0') out.pop_back();
            out[pos] = '.';
        }
        return out + "S";
    }
    bool coil_eq(const Duration &o) const { return secs_ == o.secs_ && nanos_ == o.nanos_; }
    Int coil_hash() const { return static_cast<std::int32_t>(static_cast<std::uint32_t>(rt::tm::java_hash(secs_) + 51 * nanos_)); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<Duration> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

    Int secs() const { return secs_; }
    Int nanos() const { return nanos_; }

private:
    Int secs_ = 0, nanos_ = 0;

    Duration add(Int s, Int n) const {
        if (s == 0 && n == 0) return *this;
        Int e = rt::tm::add_exact(secs_, s);
        e = rt::tm::add_exact(e, n / rt::tm::nanos_per_second);
        return make(e, nanos_ + n % rt::tm::nanos_per_second);
    }
};

inline Nullable<Duration> Duration::ZERO{Duration()};

// ---- Date -------------------------------------------------------------------

class Date : public Object {
public:
    Date() = default; // 1970-01-01 (storage default; never null-visible)

    static Date make(Int y, Int m, Int d) {
        rt::tm::check_field("Year", -rt::tm::max_year, rt::tm::max_year, y);
        rt::tm::check_field("MonthOfYear", 1, 12, m);
        rt::tm::check_field("DayOfMonth", 1, 31, d, "1 - 28/31");
        if (d > 28 && d > rt::tm::month_length(y, m)) {
            if (d == 29) rt::tm::date_error("Invalid date 'February 29' as '" + rt::str(y) + "' is not a leap year");
            rt::tm::date_error(String("Invalid date '") + rt::tm::month_upper(m) + " " + rt::str(d) + "'");
        }
        return raw(y, m, d);
    }
    static Date from_epoch_day(Int e) {
        rt::tm::check_field("EpochDay", rt::tm::min_epoch_day, rt::tm::max_epoch_day, e);
        Int y, m, d;
        rt::tm::civil(e, y, m, d);
        return raw(y, m, d);
    }

    static Nullable<Date> now() {
        std::time_t t = std::time(nullptr);
        std::tm tm{};
        rt::local_time(t, tm);
        return raw(tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
    }
    static Nullable<Date> of(const Nullable<Int> &y, const Nullable<Int> &m, const Nullable<Int> &d) {
        return make(rt::need(y, "Date.of() year is null"), rt::need(m, "Date.of() month is null"),
                    rt::need(d, "Date.of() day is null"));
    }
    static Nullable<Date> ofEpochDay(const Nullable<Int> &e) { return from_epoch_day(rt::need(e, "ofEpochDay() argument is null")); }

    // yyyy-MM-dd
    static Nullable<Date> parse(const Nullable<String> &text) {
        rt::tm::IsoParser p{rt::need(text, "Date.parse() text is null")};
        Int y, m, d;
        p.date(y, m, d);
        p.end();
        return p.build([&] { return make(y, m, d); });
    }

    Nullable<Int> getYear() { return y_; }
    Nullable<Int> getMonthValue() { return m_; }
    Nullable<Int> getDayOfMonth() { return d_; }
    Nullable<Int> getDayOfYear() { return day_of_year(); }
    Nullable<String> getDayOfWeek() { return String(rt::tm::dow_upper(dow())); }
    Nullable<Int> lengthOfMonth() { return rt::tm::month_length(y_, m_); }
    Nullable<Int> lengthOfYear() { return rt::tm::is_leap(y_) ? 366 : 365; }
    Nullable<Boolean> isLeapYear() { return rt::tm::is_leap(y_); }
    Nullable<Int> toEpochDay() { return epoch_day(); }

    Nullable<Date> plusDays(const Nullable<Int> &n) { return add_days(rt::need(n, "plusDays() argument is null")); }
    Nullable<Date> plusWeeks(const Nullable<Int> &n) { return add_weeks(rt::need(n, "plusWeeks() argument is null")); }
    Nullable<Date> plusMonths(const Nullable<Int> &n) { return add_months(rt::need(n, "plusMonths() argument is null")); }
    Nullable<Date> plusYears(const Nullable<Int> &n) { return add_years(rt::need(n, "plusYears() argument is null")); }
    Nullable<Date> minusDays(const Nullable<Int> &n) {
        Int v = rt::need(n, "minusDays() argument is null");
        return v == min ? add_days(max).add_days(1) : add_days(-v);
    }
    Nullable<Date> minusWeeks(const Nullable<Int> &n) {
        Int v = rt::need(n, "minusWeeks() argument is null");
        return v == min ? add_weeks(max).add_weeks(1) : add_weeks(-v);
    }
    Nullable<Date> minusMonths(const Nullable<Int> &n) {
        Int v = rt::need(n, "minusMonths() argument is null");
        return v == min ? add_months(max).add_months(1) : add_months(-v);
    }
    Nullable<Date> minusYears(const Nullable<Int> &n) {
        Int v = rt::need(n, "minusYears() argument is null");
        return v == min ? add_years(max).add_years(1) : add_years(-v);
    }

    Nullable<DateTime> atStartOfDay();
    Nullable<DateTime> atTime(const Nullable<Int> &h, const Nullable<Int> &m);
    Nullable<DateTime> atTime(const Nullable<Int> &h, const Nullable<Int> &m, const Nullable<Int> &s);

    Nullable<Boolean> isBefore(const Nullable<Date> &o) { return coil_cmp(rt::need(o, "isBefore() argument is null")) < 0; }
    Nullable<Boolean> isAfter(const Nullable<Date> &o) { return coil_cmp(rt::need(o, "isAfter() argument is null")) > 0; }
    Nullable<Int> compareTo(const Nullable<Date> &o) { return coil_cmp(rt::need(o, "compareTo() argument is null")); }

    Nullable<String> format(const Nullable<String> &pattern) {
        return rt::tm::format_fields(rt::need(pattern, "format() pattern is null"), fields());
    }

    // LocalDate.compareTo: the difference of the first differing field.
    Int coil_cmp(const Date &o) const { return y_ != o.y_ ? y_ - o.y_ : m_ != o.m_ ? m_ - o.m_ : d_ - o.d_; }
    String coil_str() const { return rt::tm::iso_year(y_) + "-" + rt::tm::pad(m_, 2) + "-" + rt::tm::pad(d_, 2); }
    bool coil_eq(const Date &o) const { return y_ == o.y_ && m_ == o.m_ && d_ == o.d_; }
    Int coil_hash() const {
        auto y = static_cast<std::uint32_t>(y_);
        return static_cast<std::int32_t>((y & 0xFFFFF800u) ^ ((y << 11) + (static_cast<std::uint32_t>(m_) << 6) +
                                                              static_cast<std::uint32_t>(d_)));
    }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<Date> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

    Int epoch_day() const { return rt::tm::epoch_day(y_, m_, d_); }
    Int dow() const { return rt::tm::floor_mod(epoch_day() + 3, 7); }
    Int day_of_year() const {
        Int n = d_;
        for (Int m = 1; m < m_; m++) n += rt::tm::month_length(y_, m);
        return n;
    }
    rt::tm::Fields fields() const { return {y_, m_, d_, day_of_year(), dow(), false, 0, 0, 0, 0}; }

    Date add_days(Int n) const { return n == 0 ? *this : from_epoch_day(rt::tm::add_exact(epoch_day(), n)); }
    Date add_weeks(Int n) const { return add_days(rt::tm::mul_exact(n, 7)); }
    Date add_months(Int n) const {
        if (n == 0) return *this;
        Int count = rt::tm::add_exact(y_ * 12 + (m_ - 1), n);
        Int y = rt::tm::floor_div(count, 12);
        rt::tm::check_field("Year", -rt::tm::max_year, rt::tm::max_year, y);
        return clamped(y, rt::tm::floor_mod(count, 12) + 1, d_);
    }
    Date add_years(Int n) const {
        if (n == 0) return *this;
        Int y = rt::tm::add_exact(y_, n);
        rt::tm::check_field("Year", -rt::tm::max_year, rt::tm::max_year, y);
        return clamped(y, m_, d_);
    }

private:
    static constexpr Int min = std::numeric_limits<Int>::min(), max = std::numeric_limits<Int>::max();
    Int y_ = 1970, m_ = 1, d_ = 1;

    static Date raw(Int y, Int m, Int d) {
        Date r;
        r.y_ = y, r.m_ = m, r.d_ = d;
        return r;
    }
    // The same day, or the last day of a shorter month (Jan 31 + 1 month = Feb 28).
    static Date clamped(Int y, Int m, Int d) {
        Int len = rt::tm::month_length(y, m);
        return raw(y, m, d < len ? d : len);
    }
};

// ---- DateTime -----------------------------------------------------------------

class DateTime : public Object {
public:
    DateTime() = default;
    DateTime(Date d, Int nano_of_day) : date_(std::move(d)), nod_(nano_of_day) {}

    static DateTime make(Int y, Int mo, Int d, Int h, Int mi, Int s, Int n) {
        Date date = Date::make(y, mo, d);
        rt::tm::check_time(h, mi, s, n);
        return DateTime(date, ((h * 60 + mi) * 60 + s) * rt::tm::nanos_per_second + n);
    }

    static Nullable<DateTime> now() {
        using namespace std::chrono;
        auto us = duration_cast<microseconds>(system_clock::now().time_since_epoch()).count();
        std::time_t secs = static_cast<std::time_t>(rt::tm::floor_div(us, 1000000));
        std::tm tm{};
        rt::local_time(secs, tm);
        return make(tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec > 59 ? 59 : tm.tm_sec,
                    rt::tm::floor_mod(us, 1000000) * 1000);
    }
    static Nullable<DateTime> of(const Nullable<Int> &y, const Nullable<Int> &mo, const Nullable<Int> &d,
                                 const Nullable<Int> &h, const Nullable<Int> &mi) {
        return of(y, mo, d, h, mi, Int(0), Int(0));
    }
    static Nullable<DateTime> of(const Nullable<Int> &y, const Nullable<Int> &mo, const Nullable<Int> &d,
                                 const Nullable<Int> &h, const Nullable<Int> &mi, const Nullable<Int> &s) {
        return of(y, mo, d, h, mi, s, Int(0));
    }
    static Nullable<DateTime> of(const Nullable<Int> &y, const Nullable<Int> &mo, const Nullable<Int> &d,
                                 const Nullable<Int> &h, const Nullable<Int> &mi, const Nullable<Int> &s,
                                 const Nullable<Int> &n) {
        const char *what = "DateTime.of() argument is null";
        return make(rt::need(y, what), rt::need(mo, what), rt::need(d, what), rt::need(h, what), rt::need(mi, what),
                    rt::need(s, what), rt::need(n, what));
    }

    // yyyy-MM-ddTHH:mm[:ss[.fraction]]
    static Nullable<DateTime> parse(const Nullable<String> &text) {
        rt::tm::IsoParser p{rt::need(text, "DateTime.parse() text is null")};
        Int y, mo, d, h, mi, s, n;
        p.date(y, mo, d);
        p.expect('T');
        p.time(h, mi, s, n, false);
        p.end();
        return p.build([&] { return make(y, mo, d, h, mi, s, n); });
    }

    Nullable<Int> getYear() { return date_.getYear(); }
    Nullable<Int> getMonthValue() { return date_.getMonthValue(); }
    Nullable<Int> getDayOfMonth() { return date_.getDayOfMonth(); }
    Nullable<Int> getDayOfYear() { return date_.getDayOfYear(); }
    Nullable<String> getDayOfWeek() { return date_.getDayOfWeek(); }
    Nullable<Int> getHour() { return nod_ / (3600 * rt::tm::nanos_per_second); }
    Nullable<Int> getMinute() { return nod_ / (60 * rt::tm::nanos_per_second) % 60; }
    Nullable<Int> getSecond() { return nod_ / rt::tm::nanos_per_second % 60; }
    Nullable<Int> getNano() { return nod_ % rt::tm::nanos_per_second; }

    Nullable<DateTime> plusYears(const Nullable<Int> &n) { return with(date_.add_years(arg(n))); }
    Nullable<DateTime> plusMonths(const Nullable<Int> &n) { return with(date_.add_months(arg(n))); }
    Nullable<DateTime> plusWeeks(const Nullable<Int> &n) { return with(date_.add_weeks(arg(n))); }
    Nullable<DateTime> plusDays(const Nullable<Int> &n) { return with(date_.add_days(arg(n))); }
    Nullable<DateTime> plusHours(const Nullable<Int> &n) { return add_time(arg(n), 0, 0, 0, 1); }
    Nullable<DateTime> plusMinutes(const Nullable<Int> &n) { return add_time(0, arg(n), 0, 0, 1); }
    Nullable<DateTime> plusSeconds(const Nullable<Int> &n) { return add_time(0, 0, arg(n), 0, 1); }
    Nullable<DateTime> plusNanos(const Nullable<Int> &n) { return add_time(0, 0, 0, arg(n), 1); }
    Nullable<DateTime> minusYears(const Nullable<Int> &n) {
        Int v = arg(n);
        return v == min ? with(date_.add_years(max).add_years(1)) : with(date_.add_years(-v));
    }
    Nullable<DateTime> minusMonths(const Nullable<Int> &n) {
        Int v = arg(n);
        return v == min ? with(date_.add_months(max).add_months(1)) : with(date_.add_months(-v));
    }
    Nullable<DateTime> minusWeeks(const Nullable<Int> &n) {
        Int v = arg(n);
        return v == min ? with(date_.add_weeks(max).add_weeks(1)) : with(date_.add_weeks(-v));
    }
    Nullable<DateTime> minusDays(const Nullable<Int> &n) {
        Int v = arg(n);
        return v == min ? with(date_.add_days(max).add_days(1)) : with(date_.add_days(-v));
    }
    Nullable<DateTime> minusHours(const Nullable<Int> &n) { return add_time(arg(n), 0, 0, 0, -1); }
    Nullable<DateTime> minusMinutes(const Nullable<Int> &n) { return add_time(0, arg(n), 0, 0, -1); }
    Nullable<DateTime> minusSeconds(const Nullable<Int> &n) { return add_time(0, 0, arg(n), 0, -1); }
    Nullable<DateTime> minusNanos(const Nullable<Int> &n) { return add_time(0, 0, 0, arg(n), -1); }

    Nullable<DateTime> plus(const Nullable<Duration> &o) {
        const Duration &d = rt::need(o, "plus() argument is null");
        return add_time(0, 0, d.secs(), 0, 1).add_time(0, 0, 0, d.nanos(), 1);
    }
    Nullable<DateTime> minus(const Nullable<Duration> &o) {
        const Duration &d = rt::need(o, "minus() argument is null");
        return add_time(0, 0, d.secs(), 0, -1).add_time(0, 0, 0, d.nanos(), -1);
    }

    Nullable<Date> toDate() { return date_; }

    Nullable<Boolean> isBefore(const Nullable<DateTime> &o) { return coil_cmp(rt::need(o, "isBefore() argument is null")) < 0; }
    Nullable<Boolean> isAfter(const Nullable<DateTime> &o) { return coil_cmp(rt::need(o, "isAfter() argument is null")) > 0; }
    Nullable<Int> compareTo(const Nullable<DateTime> &o) { return coil_cmp(rt::need(o, "compareTo() argument is null")); }

    Nullable<String> format(const Nullable<String> &pattern) {
        rt::tm::Fields f = date_.fields();
        f.has_time = true;
        f.hour = nod_ / (3600 * rt::tm::nanos_per_second);
        f.minute = nod_ / (60 * rt::tm::nanos_per_second) % 60;
        f.second = nod_ / rt::tm::nanos_per_second % 60;
        f.nano = nod_ % rt::tm::nanos_per_second;
        return rt::tm::format_fields(rt::need(pattern, "format() pattern is null"), f);
    }

    Int coil_cmp(const DateTime &o) const {
        Int c = date_.coil_cmp(o.date_);
        return c != 0 ? c : nod_ < o.nod_ ? -1 : nod_ > o.nod_ ? 1 : 0;
    }
    String coil_str() const { return date_.coil_str() + "T" + rt::tm::iso_time(nod_, false); }
    bool coil_eq(const DateTime &o) const { return date_.coil_eq(o.date_) && nod_ == o.nod_; }
    Int coil_hash() const { return date_.coil_hash() ^ rt::tm::java_hash(nod_); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<DateTime> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

    const Date &date() const { return date_; }
    Int nano_of_day() const { return nod_; }

private:
    static constexpr Int min = std::numeric_limits<Int>::min(), max = std::numeric_limits<Int>::max();
    Date date_;
    Int nod_ = 0;

    static Int arg(const Nullable<Int> &n) { return rt::need(n, "argument is null"); }
    DateTime with(Date d) const { return DateTime(std::move(d), nod_); }

    // LocalDateTime.plusWithOverflow
    DateTime add_time(Int hours, Int minutes, Int seconds, Int nanos, Int sign) const {
        using namespace rt::tm;
        if ((hours | minutes | seconds | nanos) == 0) return *this;
        Int days = nanos / nanos_per_day + seconds / seconds_per_day + minutes / 1440 + hours / 24;
        days *= sign;
        Int tot = nanos % nanos_per_day + (seconds % seconds_per_day) * nanos_per_second +
                  (minutes % 1440) * 60 * nanos_per_second + (hours % 24) * 3600 * nanos_per_second;
        tot = tot * sign + nod_;
        days += floor_div(tot, nanos_per_day);
        return DateTime(date_.add_days(days), floor_mod(tot, nanos_per_day));
    }
};

inline Nullable<DateTime> Date::atStartOfDay() { return DateTime(*this, 0); }
inline Nullable<DateTime> Date::atTime(const Nullable<Int> &h, const Nullable<Int> &m) { return atTime(h, m, Int(0)); }
inline Nullable<DateTime> Date::atTime(const Nullable<Int> &h, const Nullable<Int> &m, const Nullable<Int> &s) {
    Int hh = rt::need(h, "atTime() hour is null"), mm = rt::need(m, "atTime() minute is null"),
        ss = rt::need(s, "atTime() second is null");
    rt::tm::check_time(hh, mm, ss, 0);
    return DateTime(*this, ((hh * 60 + mm) * 60 + ss) * rt::tm::nanos_per_second);
}

// ---- Instant ------------------------------------------------------------------

class Instant : public Object {
public:
    static Nullable<Instant> EPOCH; // (see Duration::ZERO)

    Instant() = default;

    static Instant make(Int secs, Int nano_adjust) {
        Int s = rt::tm::add_exact(secs, rt::tm::floor_div(nano_adjust, rt::tm::nanos_per_second));
        if (s < -31557014167219200LL || s > 31556889864403199LL) {
            rt::tm::date_error("Instant exceeds minimum or maximum instant");
        }
        Instant i;
        i.secs_ = s;
        i.nanos_ = rt::tm::floor_mod(nano_adjust, rt::tm::nanos_per_second);
        return i;
    }

    static Nullable<Instant> now() {
        using namespace std::chrono;
        auto us = duration_cast<microseconds>(system_clock::now().time_since_epoch()).count();
        return make(rt::tm::floor_div(us, 1000000), rt::tm::floor_mod(us, 1000000) * 1000);
    }
    static Nullable<Instant> ofEpochMilli(const Nullable<Int> &ms) {
        Int v = rt::need(ms, "ofEpochMilli() argument is null");
        return make(rt::tm::floor_div(v, 1000), rt::tm::floor_mod(v, 1000) * 1000000);
    }
    static Nullable<Instant> ofEpochSecond(const Nullable<Int> &s) { return make(rt::need(s, "ofEpochSecond() argument is null"), 0); }
    static Nullable<Instant> ofEpochSecond(const Nullable<Int> &s, const Nullable<Int> &adj) {
        return make(rt::need(s, "ofEpochSecond() argument is null"), rt::need(adj, "ofEpochSecond() argument is null"));
    }

    // yyyy-MM-ddTHH:mm:ss[.fraction]Z (UTC)
    static Nullable<Instant> parse(const Nullable<String> &text) {
        rt::tm::IsoParser p{rt::need(text, "Instant.parse() text is null")};
        Int y, mo, d, h, mi, s, n;
        p.date(y, mo, d);
        p.expect('T');
        p.time(h, mi, s, n, true);
        p.expect('Z');
        p.end();
        return p.build([&] {
            DateTime dt = DateTime::make(y, mo, d, h, mi, s, n);
            return make(dt.date().epoch_day() * rt::tm::seconds_per_day + dt.nano_of_day() / rt::tm::nanos_per_second,
                        n);
        });
    }

    Nullable<Int> toEpochMilli() {
        if (secs_ < 0 && nanos_ > 0) {
            return rt::tm::add_exact(rt::tm::mul_exact(secs_ + 1, 1000), nanos_ / 1000000 - 1000);
        }
        return rt::tm::add_exact(rt::tm::mul_exact(secs_, 1000), nanos_ / 1000000);
    }
    Nullable<Int> getEpochSecond() { return secs_; }
    Nullable<Int> getNano() { return nanos_; }

    Nullable<Instant> plus(const Nullable<Duration> &o) {
        const Duration &d = rt::need(o, "plus() argument is null");
        return add(d.secs(), d.nanos());
    }
    Nullable<Instant> minus(const Nullable<Duration> &o) {
        const Duration &d = rt::need(o, "minus() argument is null");
        if (d.secs() == min) return add(max, -d.nanos()).add(1, 0);
        return add(-d.secs(), -d.nanos());
    }
    Nullable<Instant> plusSeconds(const Nullable<Int> &n) { return add(arg(n), 0); }
    Nullable<Instant> plusMillis(const Nullable<Int> &n) {
        Int v = arg(n);
        return add(v / 1000, (v % 1000) * 1000000);
    }
    Nullable<Instant> plusNanos(const Nullable<Int> &n) { return add(0, arg(n)); }
    Nullable<Instant> minusSeconds(const Nullable<Int> &n) {
        Int v = arg(n);
        return v == min ? add(max, 0).add(1, 0) : add(-v, 0);
    }
    Nullable<Instant> minusMillis(const Nullable<Int> &n) {
        Int v = arg(n);
        if (v == min) return add(max / 1000, (max % 1000) * 1000000).add(0, 1000000);
        return add(-v / 1000, (-v % 1000) * 1000000);
    }
    Nullable<Instant> minusNanos(const Nullable<Int> &n) {
        Int v = arg(n);
        return v == min ? add(0, max).add(0, 1) : add(0, -v);
    }

    Nullable<Boolean> isBefore(const Nullable<Instant> &o) { return coil_cmp(rt::need(o, "isBefore() argument is null")) < 0; }
    Nullable<Boolean> isAfter(const Nullable<Instant> &o) { return coil_cmp(rt::need(o, "isAfter() argument is null")) > 0; }
    Nullable<Int> compareTo(const Nullable<Instant> &o) { return coil_cmp(rt::need(o, "compareTo() argument is null")); }

    Int coil_cmp(const Instant &o) const { return secs_ != o.secs_ ? (secs_ < o.secs_ ? -1 : 1) : nanos_ - o.nanos_; }
    // 2026-12-05T14:03:07Z, fraction in groups of three digits.
    String coil_str() const {
        Date d = Date::from_epoch_day(rt::tm::floor_div(secs_, rt::tm::seconds_per_day));
        Int nod = rt::tm::floor_mod(secs_, rt::tm::seconds_per_day) * rt::tm::nanos_per_second + nanos_;
        return d.coil_str() + "T" + rt::tm::iso_time(nod, true) + "Z";
    }
    bool coil_eq(const Instant &o) const { return secs_ == o.secs_ && nanos_ == o.nanos_; }
    Int coil_hash() const { return static_cast<std::int32_t>(static_cast<std::uint32_t>(rt::tm::java_hash(secs_) + 51 * nanos_)); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<Instant> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

    Int secs() const { return secs_; }
    Int nanos() const { return nanos_; }

private:
    static constexpr Int min = std::numeric_limits<Int>::min(), max = std::numeric_limits<Int>::max();
    Int secs_ = 0, nanos_ = 0;

    static Int arg(const Nullable<Int> &n) { return rt::need(n, "argument is null"); }
    Instant add(Int s, Int n) const {
        if (s == 0 && n == 0) return *this;
        Int e = rt::tm::add_exact(secs_, s);
        e = rt::tm::add_exact(e, n / rt::tm::nanos_per_second);
        return make(e, nanos_ + n % rt::tm::nanos_per_second);
    }
};

inline Nullable<Instant> Instant::EPOCH{Instant()};

inline Nullable<Duration> Duration::between(const Nullable<Instant> &a, const Nullable<Instant> &b) {
    const Instant &x = rt::need(a, "between() start is null"), &y = rt::need(b, "between() end is null");
    return make(rt::tm::sub_exact(y.secs(), x.secs()), y.nanos() - x.nanos());
}

inline Nullable<Duration> Duration::between(const Nullable<DateTime> &a, const Nullable<DateTime> &b) {
    const DateTime &x = rt::need(a, "between() start is null"), &y = rt::need(b, "between() end is null");
    auto secs = [](const DateTime &t) {
        return t.date().epoch_day() * rt::tm::seconds_per_day + t.nano_of_day() / rt::tm::nanos_per_second;
    };
    return make(rt::tm::sub_exact(secs(y), secs(x)),
                y.nano_of_day() % rt::tm::nanos_per_second - x.nano_of_day() % rt::tm::nanos_per_second);
}

} // namespace util
} // namespace coil
