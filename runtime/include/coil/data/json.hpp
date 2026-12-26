// @JdbcTypeCode(SqlTypes.JSON): fields whose column holds them as JSON.
#pragma once

#include <coil/data/mapping.hpp>
#include <coil/web/web.hpp>

namespace coil {
namespace data {

template <class T>
SqlValue json_to_sql(const Nullable<T> &v) {
    if (v.is_null()) return SqlValue();
    web::JsonWriter w;
    web::write(w, v);
    return SqlValue::of_untyped(w.out);
}

template <class T>
void json_from_sql(const SqlValue &v, Nullable<T> &out) {
    out = null;
    if (v.is_null()) return;
    try {
        web::read(web::JsonParser(String(v.as_text())).parse(), out);
    } catch (const web::JsonError &e) {
        throw SQLException(std::string("Could not deserialize the JSON of a column: ") + e.message(), "22032");
    }
}

} // namespace data
} // namespace coil
