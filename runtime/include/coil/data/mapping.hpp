// Between Coil's values and the database's: the Mapping<T> that the compiler
// generates for each entity, and the conversions it uses.
#pragma once

#include <coil/data/hierarchy.hpp>
#include <coil/data/session.hpp>
#include <coil/runtime.hpp>

#include <cstdio>

namespace coil {
namespace data {

// Generated for each entity:
//   static constexpr bool entity = true;
//   static const TableDef &table();
//   using classes = Classes<...>;                T and the entities that extend it, without abstract ones
//   static constexpr bool hierarchy;             does it extend or is it extended by an entity?
//   static Nullable<T> create();                 by its no-argument constructor; not if T is abstract
//   static void write(const T &e, Row &out);     a value per column of table()
//   static void read(T &e, const Row &values);
//   static void set_id(T &e, const SqlValue &id);
//   static SqlValue id(const T &e);
//   static bool is_reference(const T &e);       only the id was loaded (relations.hpp)
//   static void make_reference(T &e);
//   static constexpr bool relations;             does it refer to other entities?
//   static void visit(V &v);                     calls v.to_one(), one_to_many() or many_to_many() for each
//   static void join_tables(std::vector<TableDef> &out);
template <class... Ts>
struct Classes {};

template <class T>
struct Mapping {
    static constexpr bool entity = false;
};

// ---- Values ---------------------------------------------------------------------

namespace detail {

// " 10:11:12.123456" after the date: all digits, so that SQLite, which
// compares the text, orders them right.
inline std::string timestamp_text(const util::Date &d, Int nano_of_day) {
    Int s = nano_of_day / rt::tm::nanos_per_second;
    char buf[64];
    std::snprintf(buf, sizeof buf, " %02d:%02d:%02d.%06d", static_cast<int>(s / 3600), static_cast<int>(s / 60 % 60),
                  static_cast<int>(s % 60), static_cast<int>(nano_of_day % rt::tm::nanos_per_second / 1000));
    return d.coil_str() + buf;
}

// Reads "date[ time[offset]]"; offset is in seconds.
inline util::DateTime parse_timestamp(const std::string &text, Int &offset) {
    offset = 0;
    std::size_t sep = text.find_first_of(" T", 1);
    if (sep == std::string::npos) return util::DateTime::parse(String(text + "T00:00")).unchecked();
    std::string time = text.substr(sep + 1);
    std::size_t zone = time.find_first_of("+-Z");
    if (zone != std::string::npos) {
        int h = 0, m = 0, s = 0;
        if (time[zone] != 'Z') std::sscanf(time.c_str() + zone + 1, "%d:%d:%d", &h, &m, &s);
        offset = (h * 60 + m) * 60 + s;
        if (time[zone] == '-') offset = -offset;
        time.erase(zone);
    }
    return util::DateTime::parse(String(text.substr(0, sep) + "T" + time)).unchecked();
}

} // namespace detail

inline SqlValue to_sql(Int v) { return SqlValue::of_int(v); }
inline SqlValue to_sql(Double v) { return SqlValue::of_double(v); }
inline SqlValue to_sql(Float v) { return SqlValue::of_double(static_cast<double>(v)); }
inline SqlValue to_sql(Boolean v) { return SqlValue::of_bool(v); }
inline SqlValue to_sql(Char v) { return SqlValue::of_text(rt::str(v)); }
inline SqlValue to_sql(const String &v) { return SqlValue::of_text(v); }
inline SqlValue to_sql(const util::Date &v) { return SqlValue::of_untyped(v.coil_str()); }
inline SqlValue to_sql(const util::DateTime &v) {
    return SqlValue::of_untyped(detail::timestamp_text(v.date(), v.nano_of_day()));
}
inline SqlValue to_sql(const util::UUID &v) { return SqlValue::of_untyped(v.coil_str()); }
// Instants are stored in UTC, which is also the time zone of PostgreSQL sessions.
inline SqlValue to_sql(util::Instant v) {
    Int secs = v.getEpochSecond().unchecked();
    Int day = rt::tm::floor_div(secs, rt::tm::seconds_per_day);
    Int nano_of_day = (secs - day * rt::tm::seconds_per_day) * rt::tm::nanos_per_second + v.getNano().unchecked();
    return SqlValue::of_untyped(detail::timestamp_text(util::Date::from_epoch_day(day), nano_of_day));
}
template <class T>
SqlValue to_sql(const Nullable<T> &v) {
    return v.is_null() ? SqlValue() : to_sql(v.unchecked());
}

inline void from_sql(const SqlValue &v, Int &out) { out = v.as_int(); }
inline void from_sql(const SqlValue &v, Double &out) { out = v.as_double(); }
inline void from_sql(const SqlValue &v, Float &out) { out = static_cast<Float>(v.as_double()); }
inline void from_sql(const SqlValue &v, Boolean &out) { out = v.as_bool(); }
inline void from_sql(const SqlValue &v, String &out) { out = v.as_text(); }
inline void from_sql(const SqlValue &v, Char &out) {
    std::u32string chars = rt::utf32(v.as_text());
    // MySQL drops the trailing spaces of a char(1).
    out = static_cast<Char>(chars.empty() ? U' ' : chars[0]);
}
inline void from_sql(const SqlValue &v, util::Date &out) {
    std::string text = v.as_text();
    out = util::Date::parse(String(text.substr(0, text.find_first_of(" T", 1)))).unchecked();
}
inline void from_sql(const SqlValue &v, util::DateTime &out) {
    Int offset;
    out = detail::parse_timestamp(v.as_text(), offset);
}
inline void from_sql(const SqlValue &v, util::Instant &out) {
    Int offset;
    util::DateTime t = detail::parse_timestamp(v.as_text(), offset);
    out = util::Instant::make(t.date().epoch_day() * rt::tm::seconds_per_day - offset, t.nano_of_day());
}
inline void from_sql(const SqlValue &v, util::UUID &out) {
    out = util::UUID::fromString(String(v.as_text())).unchecked();
}
template <class T>
void from_sql(const SqlValue &v, Nullable<T> &out) {
    if (v.is_null()) {
        out = null;
        return;
    }
    T x{};
    from_sql(v, x);
    out = std::move(x);
}

// A column inside an @Embedded object: null if there is none.
template <class T, class F>
SqlValue inside(const Nullable<T> &object, F &&value) {
    return object.is_null() ? SqlValue() : value(object.unchecked());
}
// An @Embedded object whose columns, those from..to, are all null is null.
template <class T>
bool embed(const Row &values, std::size_t from, std::size_t to, Nullable<T> &object, Nullable<T> (*create)()) {
    object = null;
    for (std::size_t i = from; i < to; i++) {
        if (values[i].is_null()) continue;
        object = create();
        return true;
    }
    return false;
}

// The id of the entity that a relation holds, for its column.
template <class T>
SqlValue id_of(const Nullable<T> &e) {
    return e.is_null() ? SqlValue() : Mapping<T>::id(e.unchecked());
}

// A field that C inherits, as a member of C.
template <class C, class Super, class M>
M C::*member_of(M Super::*field) {
    return field;
}

// Calls f(ClassTag<C>()) for each class that an entity of T can be.
template <class C>
struct ClassTag {
    using type = C;
};
template <class F, class... Cs>
void each_class(Classes<Cs...>, F &&f) {
    (f(ClassTag<Cs>()), ...);
}

} // namespace data
} // namespace coil
