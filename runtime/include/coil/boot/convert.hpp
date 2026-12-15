// Conversions from property text (Spring's DefaultConversionService), shared
// by coil.boot (@Value) and coil.web (request parameters, path variables).
#pragma once

#include <coil/runtime.hpp>

namespace coil {
namespace boot {
namespace detail {

inline Panic fail(const char *type, const String &msg) { return Panic(String(type) + ": " + msg); }

inline String trim(const String &s) {
    std::size_t b = 0, e = s.size();
    while (b < e && static_cast<unsigned char>(s[b]) <= ' ') b++;
    while (e > b && static_cast<unsigned char>(s[e - 1]) <= ' ') e--;
    return s.substr(b, e - b);
}

inline String upper(String s) {
    for (char &c : s) {
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    }
    return s;
}

inline String lower(String s) {
    for (char &c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
}

// ---- Conversions (@Value) ---------------------------------------------------
// Spring's default conversions from String. Empty text is null for every type
// but String.

inline Nullable<Boolean> to_boolean(const String &text) {
    String t = lower(trim(text));
    if (t.empty()) return null;
    if (t == "true" || t == "on" || t == "yes" || t == "1") return true;
    if (t == "false" || t == "off" || t == "no" || t == "0") return false;
    throw fail("IllegalArgumentException", "Invalid boolean value '" + text + "'");
}

inline void convert(const String &s, Nullable<String> &out) { out = s; }

inline void convert(const String &s, Nullable<Int> &out) {
    String t = trim(s);
    if (t.empty()) out = null;
    else out = rt::parse_int(Nullable<String>(t));
}

inline void convert(const String &s, Nullable<Double> &out) {
    String t = trim(s);
    if (t.empty()) out = null;
    else out = rt::parse_floating<Double>(Nullable<String>(t));
}

inline void convert(const String &s, Nullable<Float> &out) {
    String t = trim(s);
    if (t.empty()) out = null;
    else out = rt::parse_floating<Float>(Nullable<String>(t));
}

inline void convert(const String &s, Nullable<Boolean> &out) { out = to_boolean(s); }

inline void convert(const String &s, Nullable<Char> &out) {
    std::u32string u = rt::utf32(s);
    if (u.empty()) {
        out = null;
        return;
    }
    if (u.size() != 1) {
        throw fail("IllegalArgumentException", "Can only convert a [String] with length of 1 to a [Char]; string value '" +
                                                   s + "' has length of " + rt::str(Int(u.size())));
    }
    out = Char(u[0]);
}

// An enum: the name of one of its constants, as Spring converts them.
template <class E, std::enable_if_t<E::coil_enum, int> = 0>
inline void convert(const String &s, Nullable<E> &out) {
    String t = trim(s);
    if (t.empty()) {
        out = null;
        return;
    }
    auto constants = E::values(); // kept: the loop reads into it
    for (const auto &k : constants.unchecked().coil_items()) {
        if (t == k.unchecked().coil_name) {
            out = k;
            return;
        }
    }
    throw fail("IllegalArgumentException", String("No enum constant ") + E::coil_qualified + "." + t);
}

// "a, b,c" -> elements, each trimmed.
template <class C, class E>
inline void convert_elements(const String &s, C &c) {
    if (trim(s).empty()) return;
    std::size_t i = 0;
    for (;;) {
        std::size_t comma = s.find(',', i);
        Nullable<E> e;
        convert(trim(s.substr(i, comma == String::npos ? String::npos : comma - i)), e);
        c.add(e);
        if (comma == String::npos) break;
        i = comma + 1;
    }
}

template <class E>
inline void convert(const String &s, Nullable<util::List<E>> &out) {
    util::List<E> l;
    convert_elements<util::List<E>, E>(s, l);
    out = l;
}

template <class E>
inline void convert(const String &s, Nullable<util::Set<E>> &out) {
    util::Set<E> l;
    convert_elements<util::Set<E>, E>(s, l);
    out = l;
}

} // namespace detail
} // namespace boot
} // namespace coil
