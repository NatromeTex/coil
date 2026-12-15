// Methods of the builtin types: String, Int, Double, Float, Boolean, Char.
// Included at the end of <coil/runtime.hpp>.
//
// Coil calls them like Java ("s".length(), Int.parseInt(s)); the generated
// C++ passes the receiver as the first argument: StringOps::length(s).
// Strings are UTF-8; indices and lengths count Unicode code points (a Char),
// which is what Java's UTF-16 indices are for all BMP text.
#pragma once

#include <coil/runtime.hpp>

#include <cerrno>
#include <cfloat>
#include <cstring>
#include <string>
#include <vector>

namespace coil {
namespace rt {

[[noreturn]] inline void npe(const char *what) { throw Panic(String("NullPointerException: ") + what); }

// The value of a library-method argument; NullPointerException if null.
template <class T>
const T &need(const Nullable<T> &n, const char *what) {
    if (n.is_null()) npe(what);
    return n.unchecked();
}

// ---- UTF-8 <-> code points ------------------------------------------------

inline std::u32string utf32(const String &s) {
    std::u32string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size();) {
        auto c = static_cast<unsigned char>(s[i]);
        std::uint32_t cp;
        std::size_t len;
        if (c < 0x80) {
            cp = c, len = 1;
        } else if ((c & 0xE0) == 0xC0) {
            cp = c & 0x1F, len = 2;
        } else if ((c & 0xF0) == 0xE0) {
            cp = c & 0x0F, len = 3;
        } else {
            cp = c & 0x07, len = 4;
        }
        for (std::size_t k = 1; k < len && i + k < s.size(); k++) {
            cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
        }
        i += len;
        out += static_cast<char32_t>(cp);
    }
    return out;
}

inline String utf8(const std::u32string &u) {
    String s;
    s.reserve(u.size());
    for (char32_t c : u) s += str(static_cast<Char>(c));
    return s;
}

inline bool is_ascii(const String &s) {
    for (unsigned char c : s) {
        if (c >= 0x80) return false;
    }
    return true;
}

// ---- Character classes and simple case mapping ------------------------------
// ASCII, Latin-1, Latin Extended-A, Greek and Cyrillic case pairs. Other
// scripts have no case here (full Unicode tables can come later).

inline Char to_upper(Char c) {
    auto u = static_cast<std::uint32_t>(c);
    if (u >= 'a' && u <= 'z') return c - 32;
    if (u < 0xB5) return c;
    if (u == 0xB5) return 0x39C;
    if (u >= 0xE0 && u <= 0xFE && u != 0xF7) return c - 32;
    if (u == 0xFF) return 0x178;
    if (u == 0x131) return 'I';
    if (u == 0x17F) return 'S';
    if ((u >= 0x100 && u <= 0x137 && u != 0x130) || (u >= 0x14A && u <= 0x177)) return (u & 1) ? c - 1 : c;
    if ((u >= 0x139 && u <= 0x148) || (u >= 0x179 && u <= 0x17E)) return (u & 1) ? c : c - 1;
    if (u == 0x3C2) return 0x3A3; // final sigma
    if ((u >= 0x3B1 && u <= 0x3C1) || (u >= 0x3C3 && u <= 0x3CB)) return c - 32;
    if (u == 0x3AC) return 0x386;
    if (u >= 0x3AD && u <= 0x3AF) return c - 37;
    if (u == 0x3CC) return 0x38C;
    if (u >= 0x3CD && u <= 0x3CE) return c - 63;
    if (u >= 0x430 && u <= 0x44F) return c - 32;
    if (u >= 0x450 && u <= 0x45F) return c - 80;
    return c;
}

inline Char to_lower(Char c) {
    auto u = static_cast<std::uint32_t>(c);
    if (u >= 'A' && u <= 'Z') return c + 32;
    if (u < 0xC0) return c;
    if (u <= 0xDE && u != 0xD7) return c + 32;
    if (u == 0x178) return 0xFF;
    if (u == 0x130) return 'i';
    if ((u >= 0x100 && u <= 0x137 && u != 0x131) || (u >= 0x14A && u <= 0x177)) return (u & 1) ? c : c + 1;
    if ((u >= 0x139 && u <= 0x148) || (u >= 0x179 && u <= 0x17E)) return (u & 1) ? c + 1 : c;
    if ((u >= 0x391 && u <= 0x3A1) || (u >= 0x3A3 && u <= 0x3AB)) return c + 32;
    if (u == 0x386) return 0x3AC;
    if (u >= 0x388 && u <= 0x38A) return c + 37;
    if (u == 0x38C) return 0x3CC;
    if (u >= 0x38E && u <= 0x38F) return c + 63;
    if (u >= 0x410 && u <= 0x42F) return c + 32;
    if (u >= 0x400 && u <= 0x40F) return c + 80;
    return c;
}

// Character.isWhitespace: Unicode space separators except the no-break
// ones, plus \t \n \v \f \r and U+001C..U+001F.
inline bool is_whitespace(Char c) {
    auto u = static_cast<std::uint32_t>(c);
    if (u == ' ' || (u >= 0x09 && u <= 0x0D) || (u >= 0x1C && u <= 0x1F)) return true;
    if (u < 0x1680) return false;
    return u == 0x1680 || (u >= 0x2000 && u <= 0x2006) || (u >= 0x2008 && u <= 0x200A) || u == 0x2028 ||
           u == 0x2029 || u == 0x205F || u == 0x3000;
}

inline bool is_digit(Char c) {
    auto u = static_cast<std::uint32_t>(c);
    return (u >= '0' && u <= '9') || (u >= 0x660 && u <= 0x669) || (u >= 0x6F0 && u <= 0x6F9) ||
           (u >= 0x966 && u <= 0x96F) || (u >= 0xFF10 && u <= 0xFF19);
}

inline bool is_letter(Char c) {
    auto u = static_cast<std::uint32_t>(c);
    if (u < 0x80) return (u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z');
    if (u < 0x100) return u == 0xAA || u == 0xB5 || u == 0xBA || (u >= 0xC0 && u != 0xD7 && u != 0xF7);
    return (u <= 0x24F) || (u >= 0x370 && u <= 0x3FF && u != 0x375 && u != 0x37E && u != 0x384 && u != 0x385 &&
                            u != 0x387) ||
           (u >= 0x400 && u <= 0x481) || (u >= 0x48A && u <= 0x52F) || (u >= 0x5D0 && u <= 0x5EA) ||
           (u >= 0x620 && u <= 0x64A) || (u >= 0x3041 && u <= 0x3096) || (u >= 0x30A1 && u <= 0x30FA) ||
           (u >= 0x4E00 && u <= 0x9FFF) || (u >= 0xAC00 && u <= 0xD7A3);
}

inline bool is_upper(Char c) { return to_lower(c) != c; }
inline bool is_lower(Char c) {
    return to_upper(c) != c || c == 0xDF || c == 0x138 || c == 0x149;
}

// ---- String.format ----------------------------------------------------------
// java.util.Formatter's common subset: %[index$][flags][width][.precision]conv
// with conversions s S d x X f e E c b B n %, flags - 0 + space , #.

struct FmtArg {
    enum Kind { NUL, INT, DBL, BOOL, CHR, STR, OBJ } kind = NUL;
    Int i = 0;
    Double d = 0;
    Char c = 0;
    String s; // the printed form (all kinds)
    const char *type = "null";
};

inline FmtArg fmt_arg(NullT) { return FmtArg(); }
inline FmtArg fmt_arg(Int v) {
    FmtArg a;
    a.kind = FmtArg::INT, a.i = v, a.s = str(v), a.type = "Int";
    return a;
}
inline FmtArg fmt_arg(Double v) {
    FmtArg a;
    a.kind = FmtArg::DBL, a.d = v, a.s = str(v), a.type = "Double";
    return a;
}
inline FmtArg fmt_arg(Float v) {
    FmtArg a;
    a.kind = FmtArg::DBL, a.d = v, a.s = str(v), a.type = "Float";
    return a;
}
inline FmtArg fmt_arg(Boolean v) {
    FmtArg a;
    a.kind = FmtArg::BOOL, a.i = v, a.s = str(v), a.type = "Boolean";
    return a;
}
inline FmtArg fmt_arg(Char v) {
    FmtArg a;
    a.kind = FmtArg::CHR, a.c = v, a.s = str(v), a.type = "Char";
    return a;
}
inline FmtArg fmt_arg(const String &v) {
    FmtArg a;
    a.kind = FmtArg::STR, a.s = v, a.type = "String";
    return a;
}
template <class T, std::enable_if_t<std::is_base_of_v<Object, T> || std::is_base_of_v<Poly, T> ||
                                        std::is_same_v<T, Any>, int> = 0>
inline FmtArg fmt_arg(const T &v) {
    FmtArg a;
    a.kind = FmtArg::OBJ, a.s = str(v), a.type = "Object";
    return a;
}
template <class T>
inline FmtArg fmt_arg(const Nullable<T> &n) {
    return n.is_null() ? FmtArg() : fmt_arg(n.unchecked());
}

// The shortest round-trip decimal digits of |v| and the position of the
// decimal point: 123.45 -> ("12345", 3); 0.01 -> ("1", -1).
inline void shortest_digits(Double v, String &digits, int &point) {
    char buf[64];
    auto r = std::to_chars(buf, buf + sizeof buf, v < 0 ? -v : v, std::chars_format::scientific);
    String s(buf, r.ptr);
    std::size_t e = s.find('e');
    digits.clear();
    for (std::size_t i = 0; i < e; i++) {
        if (s[i] != '.') digits += s[i];
    }
    point = std::atoi(s.c_str() + e + 1) + 1;
    while (digits.size() > 1 && digits.back() == '0') digits.pop_back();
}

// Keeps `keep` digits, rounding half-up (Java's Formatter rounds the shortest
// decimal form, so 0.125 -> "0.13" and 1.005 -> "1.01").
inline void round_digits(String &digits, int &point, int keep) {
    if (keep < 0) {
        digits = "0";
        point = 1;
        return;
    }
    if (static_cast<std::size_t>(keep) >= digits.size()) return;
    bool up = digits[keep] >= '5';
    digits.resize(keep);
    if (!up) {
        if (digits.empty()) digits = "0", point = 1;
        return;
    }
    int i = keep - 1;
    while (i >= 0 && digits[i] == '9') digits[i--] = '0';
    if (i >= 0) {
        digits[i]++;
    } else {
        digits.insert(digits.begin(), '1');
        point++;
    }
}

inline String group_thousands(const String &intpart) {
    String out;
    int n = static_cast<int>(intpart.size());
    for (int i = 0; i < n; i++) {
        if (i && (n - i) % 3 == 0) out += ',';
        out += intpart[i];
    }
    return out;
}

inline String fixed_text(Double v, int prec, bool group) {
    String digits;
    int point;
    if (v == 0) {
        digits = "0", point = 1;
    } else {
        shortest_digits(v, digits, point);
        round_digits(digits, point, point + prec);
    }
    String ip, fp;
    if (point <= 0) {
        ip = "0";
        fp = String(static_cast<std::size_t>(-point), '0') + digits;
    } else if (static_cast<std::size_t>(point) >= digits.size()) {
        ip = digits + String(point - digits.size(), '0');
    } else {
        ip = digits.substr(0, point);
        fp = digits.substr(point);
    }
    if (fp.size() < static_cast<std::size_t>(prec)) fp += String(prec - fp.size(), '0');
    fp.resize(prec);
    // An all-zero integer part with leading zeros ("00") collapses to "0".
    std::size_t nz = ip.find_first_not_of('0');
    ip = nz == String::npos ? "0" : ip.substr(nz);
    if (group) ip = group_thousands(ip);
    return prec ? ip + "." + fp : ip;
}

inline String sci_text(Double v, int prec) {
    String digits;
    int point;
    if (v == 0) {
        digits = "0", point = 1;
    } else {
        shortest_digits(v, digits, point);
        round_digits(digits, point, 1 + prec);
    }
    int exp = digits == "0" ? 0 : point - 1;
    String m(1, digits[0]);
    String rest = digits.substr(1);
    if (rest.size() < static_cast<std::size_t>(prec)) rest += String(prec - rest.size(), '0');
    rest.resize(prec);
    if (prec) m += "." + rest;
    char eb[16];
    std::snprintf(eb, sizeof eb, "e%c%02d", exp < 0 ? '-' : '+', exp < 0 ? -exp : exp);
    return m + eb;
}

inline String upper_ascii(String s) {
    for (auto &ch : s) {
        if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 32);
    }
    return s;
}

inline String format_java(const String &f, const std::vector<FmtArg> &args) {
    String out;
    std::size_t next = 0;
    for (std::size_t i = 0; i < f.size(); i++) {
        if (f[i] != '%') {
            out += f[i];
            continue;
        }
        std::size_t start = i++;
        auto spec = [&]() { return f.substr(start, i + 1 - start); };
        // index$
        int index = -1;
        std::size_t j = i;
        while (j < f.size() && f[j] >= '0' && f[j] <= '9') j++;
        if (j < f.size() && j > i && f[j] == '$') {
            index = std::atoi(f.c_str() + i) - 1;
            i = j + 1;
        }
        bool left = false, zero = false, plus = false, space = false, comma = false, alt = false;
        for (; i < f.size(); i++) {
            char c = f[i];
            if (c == '-') left = true;
            else if (c == '0') zero = true;
            else if (c == '+') plus = true;
            else if (c == ' ') space = true;
            else if (c == ',') comma = true;
            else if (c == '#') alt = true;
            else break;
        }
        int width = -1, prec = -1;
        if (i < f.size() && f[i] >= '1' && f[i] <= '9') {
            width = 0;
            while (i < f.size() && f[i] >= '0' && f[i] <= '9') width = width * 10 + (f[i++] - '0');
        }
        if (i < f.size() && f[i] == '.') {
            prec = 0;
            i++;
            while (i < f.size() && f[i] >= '0' && f[i] <= '9') prec = prec * 10 + (f[i++] - '0');
        }
        if (i >= f.size()) throw Panic("UnknownFormatConversionException: Conversion = '%'");
        char conv = f[i];
        if (conv == 'n') {
            out += '\n';
            continue;
        }
        if (conv == '%') {
            String p = "%";
            if (width > 1) p = left ? p + String(width - 1, ' ') : String(width - 1, ' ') + p;
            out += p;
            continue;
        }
        if (!std::strchr("sSdxXfeEcbB", conv)) {
            throw Panic(String("UnknownFormatConversionException: Conversion = '") + conv + "'");
        }
        if ((left || zero) && width < 0) throw Panic("MissingFormatWidthException: " + spec());
        std::size_t k = index >= 0 ? static_cast<std::size_t>(index) : next++;
        if (k >= args.size()) throw Panic("MissingFormatArgumentException: Format specifier '" + spec() + "'");
        const FmtArg &a = args[k];
        char lc = static_cast<char>(conv | 0x20);
        bool upper = conv != lc;
        auto mismatch = [&]() { throw Panic(String("IllegalFormatConversionException: ") + conv + " != " + a.type); };

        String body;
        bool numeric = false, negative = false;
        if (lc == 'b') {
            body = a.kind == FmtArg::NUL ? "false" : a.kind == FmtArg::BOOL ? str(a.i != 0) : "true";
        } else if (a.kind == FmtArg::NUL) {
            body = "null";
        } else if (lc == 's') {
            body = a.s;
        } else if (lc == 'c') {
            if (a.kind != FmtArg::CHR) mismatch();
            body = a.s;
        } else if (lc == 'd') {
            if (a.kind != FmtArg::INT) mismatch();
            numeric = true;
            negative = a.i < 0;
            String mag = str(a.i);
            if (negative) mag.erase(0, 1);
            body = comma ? group_thousands(mag) : mag;
        } else if (lc == 'x') {
            if (a.kind != FmtArg::INT) mismatch();
            body = hex(a.i); // two's complement: no sign
            numeric = true;
        } else { // f, e
            if (a.kind != FmtArg::DBL) mismatch();
            Double v = a.d;
            int p = prec < 0 ? 6 : prec;
            if (v != v) {
                body = "NaN";
            } else {
                numeric = true;
                negative = std::signbit(v);
                if (v == std::numeric_limits<Double>::infinity() || v == -std::numeric_limits<Double>::infinity()) {
                    body = "Infinity";
                } else {
                    body = lc == 'f' ? fixed_text(v, p, comma) : sci_text(v, p);
                }
            }
        }
        if (prec >= 0 && (lc == 's' || lc == 'b')) {
            std::u32string u = utf32(body);
            if (u.size() > static_cast<std::size_t>(prec)) body = utf8(u.substr(0, prec));
        }
        if (upper) body = upper_ascii(body);
        String sign = numeric ? (negative ? "-" : plus ? "+" : space ? " " : "") : "";
        if (lc == 'x') sign = alt ? (upper ? "0X" : "0x") : ""; // zeros go after the prefix: %#06x is 0x002a
        std::size_t len = utf32(sign + body).size();
        if (width > 0 && len < static_cast<std::size_t>(width)) {
            std::size_t pad = width - len;
            if (left) {
                body = sign + body + String(pad, ' ');
            } else if (zero && numeric) {
                body = sign + String(pad, '0') + body;
            } else {
                body = String(pad, ' ') + sign + body;
            }
        } else {
            body = sign + body;
        }
        out += body;
    }
    return out;
}

// ---- Number parsing -----------------------------------------------------------

[[noreturn]] inline void bad_number(const String &s) {
    throw Panic("NumberFormatException: For input string: \"" + s + "\"");
}

inline Int parse_int(const Nullable<String> &n) {
    if (n.is_null()) throw Panic("NumberFormatException: Cannot parse null string: null");
    const String &s = n.unchecked();
    std::size_t i = 0;
    bool neg = false;
    if (!s.empty() && (s[0] == '-' || s[0] == '+')) neg = s[0] == '-', i = 1;
    if (i >= s.size()) bad_number(s);
    std::uint64_t limit = neg ? 9223372036854775808ULL : 9223372036854775807ULL;
    std::uint64_t v = 0;
    for (; i < s.size(); i++) {
        if (s[i] < '0' || s[i] > '9') bad_number(s);
        auto d = static_cast<std::uint64_t>(s[i] - '0');
        if (v > (limit - d) / 10) bad_number(s);
        v = v * 10 + d;
    }
    return neg ? static_cast<Int>(0 - v) : static_cast<Int>(v);
}

// Double.parseDouble: surrounding whitespace (<= ' ') ignored; optional sign;
// "NaN", "Infinity", or decimal digits with an optional exponent and an
// optional f/F/d/D suffix.
template <class F>
inline F parse_floating(const Nullable<String> &n) {
    if (n.is_null()) npe("cannot parse a null string as a number");
    const String &orig = n.unchecked();
    std::size_t b = 0, e = orig.size();
    while (b < e && static_cast<unsigned char>(orig[b]) <= ' ') b++;
    while (e > b && static_cast<unsigned char>(orig[e - 1]) <= ' ') e--;
    if (b == e) throw Panic("NumberFormatException: empty String");
    String s = orig.substr(b, e - b);
    std::size_t i = 0;
    bool neg = false;
    if (s[0] == '-' || s[0] == '+') neg = s[0] == '-', i = 1;
    String rest = s.substr(i);
    if (rest == "NaN") return std::numeric_limits<F>::quiet_NaN();
    if (rest == "Infinity") return neg ? -std::numeric_limits<F>::infinity() : std::numeric_limits<F>::infinity();
    if (!rest.empty() && std::strchr("fFdD", rest.back())) rest.pop_back();
    std::size_t k = 0, digits = 0;
    while (k < rest.size() && rest[k] >= '0' && rest[k] <= '9') k++, digits++;
    if (k < rest.size() && rest[k] == '.') {
        k++;
        while (k < rest.size() && rest[k] >= '0' && rest[k] <= '9') k++, digits++;
    }
    if (digits == 0) bad_number(orig);
    if (k < rest.size() && (rest[k] == 'e' || rest[k] == 'E')) {
        k++;
        if (k < rest.size() && (rest[k] == '+' || rest[k] == '-')) k++;
        std::size_t ed = 0;
        while (k < rest.size() && rest[k] >= '0' && rest[k] <= '9') k++, ed++;
        if (ed == 0) bad_number(orig);
    }
    if (k != rest.size()) bad_number(orig);
    String text = (neg ? "-" : "") + rest;
    if constexpr (std::is_same_v<F, Float>) {
        return std::strtof(text.c_str(), nullptr);
    } else {
        return std::strtod(text.c_str(), nullptr);
    }
}

} // namespace rt

namespace lang {

using NString = Nullable<String>;
using NInt = Nullable<Int>;
using NChar = Nullable<Char>;
using NBool = Nullable<Boolean>;

class StringOps {
public:
    static NInt length(const String &s) {
        Int n = 0;
        for (unsigned char c : s) n += (c & 0xC0) != 0x80;
        return n;
    }

    static NChar charAt(const String &s, const NInt &index) {
        Int i = rt::need(index, "charAt() index is null");
        std::u32string u = rt::utf32(s);
        if (i < 0 || static_cast<std::size_t>(i) >= u.size()) {
            throw Panic("StringIndexOutOfBoundsException: Index " + rt::str(i) + " out of bounds for length " +
                        rt::str(static_cast<Int>(u.size())));
        }
        return static_cast<Char>(u[static_cast<std::size_t>(i)]);
    }

    static NString substring(const String &s, const NInt &begin) {
        Int len = length(s).unchecked();
        return substring(s, begin, NInt(len));
    }

    static NString substring(const String &s, const NInt &begin, const NInt &end) {
        Int b = rt::need(begin, "substring() beginIndex is null"), e = rt::need(end, "substring() endIndex is null");
        if (rt::is_ascii(s)) {
            auto n = static_cast<Int>(s.size());
            if (b < 0 || e > n || b > e) range_error(b, e, n);
            return s.substr(static_cast<std::size_t>(b), static_cast<std::size_t>(e - b));
        }
        std::u32string u = rt::utf32(s);
        auto n = static_cast<Int>(u.size());
        if (b < 0 || e > n || b > e) range_error(b, e, n);
        return rt::utf8(u.substr(static_cast<std::size_t>(b), static_cast<std::size_t>(e - b)));
    }

    static NInt indexOf(const String &s, const NString &t) { return indexOf(s, t, NInt(Int(0))); }
    static NInt indexOf(const String &s, const NChar &c) { return indexOf(s, c, NInt(Int(0))); }

    static NInt indexOf(const String &s, const NString &t, const NInt &from) {
        std::u32string u = rt::utf32(s), v = rt::utf32(rt::need(t, "indexOf() argument is null"));
        Int f = rt::need(from, "indexOf() fromIndex is null");
        if (f < 0) f = 0;
        if (static_cast<std::size_t>(f) > u.size()) return v.empty() ? static_cast<Int>(u.size()) : Int(-1);
        auto p = u.find(v, static_cast<std::size_t>(f));
        return p == std::u32string::npos ? Int(-1) : static_cast<Int>(p);
    }

    static NInt indexOf(const String &s, const NChar &c, const NInt &from) {
        return indexOf(s, NString(rt::str(rt::need(c, "indexOf() argument is null"))), from);
    }

    static NInt lastIndexOf(const String &s, const NString &t) {
        std::u32string u = rt::utf32(s), v = rt::utf32(rt::need(t, "lastIndexOf() argument is null"));
        auto p = u.rfind(v);
        return p == std::u32string::npos ? Int(-1) : static_cast<Int>(p);
    }
    static NInt lastIndexOf(const String &s, const NChar &c) {
        return lastIndexOf(s, NString(rt::str(rt::need(c, "lastIndexOf() argument is null"))));
    }

    static NBool contains(const String &s, const NString &t) {
        return s.find(rt::need(t, "contains() argument is null")) != String::npos;
    }
    static NBool startsWith(const String &s, const NString &t) {
        const String &p = rt::need(t, "startsWith() argument is null");
        return s.compare(0, p.size(), p) == 0 && s.size() >= p.size();
    }
    static NBool endsWith(const String &s, const NString &t) {
        const String &p = rt::need(t, "endsWith() argument is null");
        return s.size() >= p.size() && s.compare(s.size() - p.size(), p.size(), p) == 0;
    }

    static NString toUpperCase(const String &s) {
        std::u32string out;
        for (char32_t c : rt::utf32(s)) {
            if (c == 0xDF) {
                out += U"SS"; // ß
            } else {
                out += static_cast<char32_t>(rt::to_upper(c));
            }
        }
        return rt::utf8(out);
    }
    static NString toLowerCase(const String &s) {
        std::u32string u = rt::utf32(s);
        for (auto &c : u) c = static_cast<char32_t>(rt::to_lower(c));
        return rt::utf8(u);
    }

    // trim(): code points <= ' '; strip(): Character.isWhitespace.
    static NString trim(const String &s) {
        std::size_t b = 0, e = s.size();
        while (b < e && static_cast<unsigned char>(s[b]) <= ' ') b++;
        while (e > b && static_cast<unsigned char>(s[e - 1]) <= ' ') e--;
        return s.substr(b, e - b);
    }
    static NString strip(const String &s) {
        std::u32string u = rt::utf32(s);
        std::size_t b = 0, e = u.size();
        while (b < e && rt::is_whitespace(u[b])) b++;
        while (e > b && rt::is_whitespace(u[e - 1])) e--;
        return rt::utf8(u.substr(b, e - b));
    }

    static NBool isEmpty(const String &s) { return s.empty(); }
    static NBool isBlank(const String &s) {
        for (char32_t c : rt::utf32(s)) {
            if (!rt::is_whitespace(c)) return false;
        }
        return true;
    }

    static NString repeat(const String &s, const NInt &count) {
        Int n = rt::need(count, "repeat() count is null");
        if (n < 0) throw Panic("IllegalArgumentException: count is negative: " + rt::str(n));
        String out;
        out.reserve(s.size() * static_cast<std::size_t>(n));
        for (Int i = 0; i < n; i++) out += s;
        return out;
    }

    // Every occurrence, left to right. An empty target matches between
    // characters: "ab".replace("", "-") is "-a-b-".
    static NString replace(const String &s, const NString &target, const NString &replacement) {
        const String &t = rt::need(target, "replace() target is null");
        const String &r = rt::need(replacement, "replace() replacement is null");
        String out;
        if (t.empty()) {
            out += r;
            for (char32_t c : rt::utf32(s)) out += rt::str(static_cast<Char>(c)) + r;
            return out;
        }
        std::size_t pos = 0;
        for (std::size_t hit; (hit = s.find(t, pos)) != String::npos; pos = hit + t.size()) {
            out.append(s, pos, hit - pos);
            out += r;
        }
        out.append(s, pos, String::npos);
        return out;
    }
    static NString replace(const String &s, const NChar &from, const NChar &to) {
        Char a = rt::need(from, "replace() oldChar is null"), b = rt::need(to, "replace() newChar is null");
        std::u32string u = rt::utf32(s);
        for (auto &c : u) {
            if (c == a) c = b;
        }
        return rt::utf8(u);
    }

    // Java's split with a literal separator: trailing empty strings are
    // removed; "" splits into characters; an empty string gives [""].
    static Nullable<util::List<String>> split(const String &s, const NString &separator) {
        const String &sep = rt::need(separator, "split() separator is null");
        std::vector<String> parts;
        if (s.empty()) {
            parts.push_back("");
        } else if (sep.empty()) {
            for (char32_t c : rt::utf32(s)) parts.push_back(rt::str(static_cast<Char>(c)));
        } else {
            std::size_t pos = 0;
            for (std::size_t hit; (hit = s.find(sep, pos)) != String::npos; pos = hit + sep.size()) {
                parts.push_back(s.substr(pos, hit - pos));
            }
            parts.push_back(s.substr(pos));
            while (!parts.empty() && parts.back().empty()) parts.pop_back();
        }
        util::List<String> l;
        for (auto &p : parts) l.add(String(std::move(p)));
        return l;
    }

    static NBool equals(const String &s, const NString &o) { return !o.is_null() && s == o.unchecked(); }

    static NBool equalsIgnoreCase(const String &s, const NString &o) {
        if (o.is_null()) return false;
        std::u32string a = rt::utf32(s), b = rt::utf32(o.unchecked());
        if (a.size() != b.size()) return false;
        for (std::size_t i = 0; i < a.size(); i++) {
            if (a[i] == b[i]) continue;
            Char ua = rt::to_upper(a[i]), ub = rt::to_upper(b[i]);
            if (ua != ub && rt::to_lower(ua) != rt::to_lower(ub)) return false;
        }
        return true;
    }

    // Difference of the first differing characters, else of the lengths.
    static NInt compareTo(const String &s, const NString &o) {
        std::u32string a = rt::utf32(s), b = rt::utf32(rt::need(o, "compareTo() argument is null"));
        std::size_t n = a.size() < b.size() ? a.size() : b.size();
        for (std::size_t i = 0; i < n; i++) {
            if (a[i] != b[i]) return static_cast<Int>(a[i]) - static_cast<Int>(b[i]);
        }
        return static_cast<Int>(a.size()) - static_cast<Int>(b.size());
    }

    static NInt hashCode(const String &s) { return Int(rt::jhash(s)); }
    static NString toString(const String &s) { return s; }

    // String.join(", ", a, b) / String.join(", ", list): null elements print "null".
    template <class C>
    static NString join(const NString &delimiter, const C &elements) {
        const String &d = rt::need(delimiter, "join() delimiter is null");
        const auto &items = rt::value(elements);
        if (rt::is_null(elements)) rt::npe("join() elements are null");
        String out;
        bool first = true;
        for (const auto &e : items.coil_items()) {
            if (!first) out += d;
            out += rt::str(e);
            first = false;
        }
        return out;
    }

    template <class T>
    static NString valueOf(const T &v) {
        return rt::str(v);
    }

    template <class... A>
    static NString format(const NString &fmt, const A &...args) {
        return rt::format_java(rt::need(fmt, "format() format string is null"), {rt::fmt_arg(args)...});
    }

private:
    [[noreturn]] static void range_error(Int b, Int e, Int n) {
        throw Panic("StringIndexOutOfBoundsException: begin " + rt::str(b) + ", end " + rt::str(e) + ", length " +
                    rt::str(n));
    }
};

// compareTo / equals / hashCode / toString of a builtin value type.
template <class T>
class ValueOps {
public:
    static NInt compareTo(const T &a, const Nullable<T> &b) {
        return Int(rt::jcmp(a, rt::need(b, "compareTo() argument is null")));
    }
    static NInt compare(const Nullable<T> &a, const Nullable<T> &b) {
        return Int(rt::jcmp(rt::need(a, "compare() argument is null"), rt::need(b, "compare() argument is null")));
    }
    static NBool equals(const T &a, const Nullable<T> &b) { return !b.is_null() && rt::jeq(a, b.unchecked()); }
    static NInt hashCode(const T &a) { return Int(rt::jhash(a)); }
    static NString toString(const T &a) { return rt::str(a); }
};

class IntOps : public ValueOps<Int> {
public:
    static NInt parseInt(const NString &s) { return rt::parse_int(s); }
    static inline const NInt MAX_VALUE = std::numeric_limits<Int>::max();
    static inline const NInt MIN_VALUE = std::numeric_limits<Int>::min();
};

template <class F>
class FloatingOps : public ValueOps<F> {
public:
    static NBool isNaN(const F &v) { return v != v; }
    static NBool isInfinite(const F &v) { return v == std::numeric_limits<F>::infinity() || v == -std::numeric_limits<F>::infinity(); }
    static inline const Nullable<F> MAX_VALUE = std::numeric_limits<F>::max();
    static inline const Nullable<F> MIN_VALUE = std::numeric_limits<F>::denorm_min();
    static inline const Nullable<F> POSITIVE_INFINITY = std::numeric_limits<F>::infinity();
    static inline const Nullable<F> NEGATIVE_INFINITY = -std::numeric_limits<F>::infinity();
    static inline const Nullable<F> NaN = std::numeric_limits<F>::quiet_NaN();
};

class DoubleOps : public FloatingOps<Double> {
public:
    static Nullable<Double> parseDouble(const NString &s) { return rt::parse_floating<Double>(s); }
};

class FloatOps : public FloatingOps<Float> {
public:
    static Nullable<Float> parseFloat(const NString &s) { return rt::parse_floating<Float>(s); }
};

class BooleanOps : public ValueOps<Boolean> {
public:
    // true for "true" in any case; false for anything else, including null.
    static NBool parseBoolean(const NString &s) {
        if (s.is_null() || s.unchecked().size() != 4) return false;
        String l = s.unchecked();
        for (auto &c : l) c = static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c);
        return l == "true";
    }
};

class CharOps : public ValueOps<Char> {
public:
    static NBool isDigit(const NChar &c) { return rt::is_digit(rt::need(c, "isDigit() argument is null")); }
    static NBool isLetter(const NChar &c) { return rt::is_letter(rt::need(c, "isLetter() argument is null")); }
    static NBool isLetterOrDigit(const NChar &c) {
        Char v = rt::need(c, "isLetterOrDigit() argument is null");
        return rt::is_letter(v) || rt::is_digit(v);
    }
    static NBool isWhitespace(const NChar &c) {
        return rt::is_whitespace(rt::need(c, "isWhitespace() argument is null"));
    }
    static NBool isUpperCase(const NChar &c) { return rt::is_upper(rt::need(c, "isUpperCase() argument is null")); }
    static NBool isLowerCase(const NChar &c) { return rt::is_lower(rt::need(c, "isLowerCase() argument is null")); }
    static NChar toUpperCase(const NChar &c) { return rt::to_upper(rt::need(c, "toUpperCase() argument is null")); }
    static NChar toLowerCase(const NChar &c) { return rt::to_lower(rt::need(c, "toLowerCase() argument is null")); }
};

} // namespace lang
} // namespace coil
