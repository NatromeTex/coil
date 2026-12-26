// Spring's JdbcTemplate: SQL of the program's own, with its rows as objects.
// It uses the application's connection pool and joins its transactions.
#pragma once

#include <coil/data/store.hpp>
#include <coil/runtime.hpp>

namespace coil {
namespace data {

namespace detail {

// A parameter of any type that a column can have; an entity stands for its id.
template <class A>
SqlValue sql_arg(const A &a) {
    if constexpr (std::is_convertible_v<const A &, const char *>) {
        return SqlValue::of_text(a);
    } else {
        ObjView v = rt::view(a);
        if (v.is_null()) return SqlValue();
        if (const auto *x = v.as<String>()) return to_sql(*x);
        if (const auto *x = v.as<Int>()) return to_sql(*x);
        if (const auto *x = v.as<Double>()) return to_sql(*x);
        if (const auto *x = v.as<Float>()) return to_sql(*x);
        if (const auto *x = v.as<Boolean>()) return to_sql(*x);
        if (const auto *x = v.as<Char>()) return to_sql(*x);
        if (const auto *x = v.as<util::Date>()) return to_sql(*x);
        if (const auto *x = v.as<util::DateTime>()) return to_sql(*x);
        if (const auto *x = v.as<util::Instant>()) return to_sql(*x);
        if (const auto *x = v.as<util::UUID>()) return to_sql(*x);
        throw fail("InvalidDataAccessApiUsageException",
                   String("A value of type '") + v.ops->name(v.p) + "' cannot be a parameter of a query");
    }
}

// A column as an Object: by the database's type, as ResultSet.getObject does.
inline Nullable<Any> object_of(const Column &c, const SqlValue &v) {
    std::string type;
    for (char ch : c.type_name) type += static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    auto as = [&v](auto x) {
        from_sql(v, x);
        return Nullable<Any>(rt::any_of(rt::view(x)));
    };
    switch (v.kind()) {
    case SqlValue::Kind::Null: return null;
    case SqlValue::Kind::Int: return as(Int());
    case SqlValue::Kind::Double: return as(Double());
    case SqlValue::Kind::Bool: return as(Boolean());
    default: break;
    }
    if (type == "date") return as(util::Date());
    if (type == "timestamptz") return as(util::Instant());
    if (type == "timestamp" || type == "datetime") return as(util::DateTime());
    if (type == "uuid") return as(util::UUID());
    if (type == "numeric" || type == "decimal") return as(Double());
    return as(String());
}

} // namespace detail

// The row that a RowMapper is given. Columns are numbered from 1. A column
// that is NULL is null, so there is no wasNull().
class ResultSet : public Object {
public:
    static constexpr bool coil_handle = true;
    static constexpr const char *coil_qualified = "coil.data.ResultSet";
    ResultSet() = default;
    ResultSet(std::shared_ptr<const Result> r, std::size_t row) : r_(std::move(r)), row_(row) {}

#define COIL_RESULT_GETTER(T, NAME)                                                   \
    Nullable<T> NAME(const Nullable<String> &column) const { return get<T>(column); } \
    Nullable<T> NAME(const Nullable<Int> &column) const { return get<T>(column); }
    COIL_RESULT_GETTER(String, getString)
    COIL_RESULT_GETTER(Int, getInt)
    COIL_RESULT_GETTER(Double, getDouble)
    COIL_RESULT_GETTER(Float, getFloat)
    COIL_RESULT_GETTER(Boolean, getBoolean)
    COIL_RESULT_GETTER(util::Date, getDate)
    COIL_RESULT_GETTER(util::DateTime, getDateTime)
    COIL_RESULT_GETTER(util::Instant, getInstant)
    COIL_RESULT_GETTER(util::UUID, getUUID)
#undef COIL_RESULT_GETTER
    template <class C>
    Nullable<Any> getObject(const Nullable<C> &column) const {
        std::size_t i = index(column);
        return detail::object_of(r_->columns[i], r_->rows[row_][i]);
    }
    Nullable<Int> findColumn(const Nullable<String> &name) const { return static_cast<Int>(index(name)) + 1; }
    Nullable<Int> getColumnCount() const { return static_cast<Int>(r_ ? r_->columns.size() : 0); }
    Nullable<String> getColumnLabel(const Nullable<Int> &column) const { return String(r_->columns[index(column)].name); }
    Nullable<Int> getRow() const { return static_cast<Int>(row_) + 1; }

    String coil_str() const { return "ResultSet[row=" + std::to_string(row_ + 1) + "]"; }
    bool coil_eq(const ResultSet &o) const { return r_ == o.r_ && row_ == o.row_; }
    Int coil_hash() const { return static_cast<Int>(row_); }
    Nullable<String> toString() const { return coil_str(); }
    Nullable<Int> hashCode() const { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<ResultSet> &o) const { return !o.is_null() && coil_eq(o.unchecked()); }

private:
    template <class T, class C>
    Nullable<T> get(const Nullable<C> &column) const {
        Nullable<T> out;
        from_sql(r_->rows[row_][index(column)], out);
        return out;
    }
    std::size_t index(const Nullable<String> &name) const {
        int i = r_ ? r_->find_column(rt::need(name, "column label is null")) : -1;
        if (i < 0) throw no_column("'" + name.unchecked() + "'");
        return static_cast<std::size_t>(i);
    }
    std::size_t index(const Nullable<Int> &number) const {
        Int i = rt::need(number, "column index is null");
        if (!r_ || i < 1 || static_cast<std::size_t>(i) > r_->columns.size()) throw no_column(std::to_string(i));
        return static_cast<std::size_t>(i) - 1;
    }
    static SQLException no_column(const std::string &which) {
        return SQLException("The column " + which + " was not found in this ResultSet", "42703");
    }
    std::shared_ptr<const Result> r_;
    std::size_t row_ = 0;
};

template <class T>
class RowMapper : public virtual Poly {
public:
    virtual Nullable<T> mapRow(Nullable<ResultSet> row, Nullable<Int> number) = 0;
    RowMapper *coil_clone() const override = 0;
};

} // namespace data

template <class T>
struct is_poly<data::RowMapper<T>> : std::true_type {};

namespace data {

template <class T, class L>
class RowMapper_coil_fn final : public rt::LambdaBase<RowMapper<T>> {
public:
    RowMapper_coil_fn(const char *owner, L f) : rt::LambdaBase<RowMapper<T>>(owner), f_(std::move(f)) {}
    Nullable<T> mapRow(Nullable<ResultSet> r, Nullable<Int> n) override { return f_(std::move(r), std::move(n)); }
    RowMapper_coil_fn *coil_clone() const override { return new RowMapper_coil_fn(*this); }

private:
    L f_;
};
template <class T, class L>
RowMapper_coil_fn<T, L> RowMapper_coil_lambda(const char *owner, L f) {
    return RowMapper_coil_fn<T, L>(owner, std::move(f));
}

class JdbcTemplate : public Object {
public:
    static constexpr bool coil_handle = true;
    static constexpr const char *coil_qualified = "coil.data.JdbcTemplate";
    JdbcTemplate() = default;
    explicit JdbcTemplate(std::shared_ptr<Database> db) : db_(std::move(db)) {}

    void execute(const Nullable<String> &sql) { run(sql, {}); }
    template <class... A>
    Nullable<Int> update(const Nullable<String> &sql, const A &...args) {
        Int n = run(sql, {detail::sql_arg(args)...}).update_count;
        return n < 0 ? Int(0) : n;
    }
    // One statement with each list of parameters, in one transaction.
    template <class T>
    Nullable<util::List<Int>> batchUpdate(const Nullable<String> &sql, const Nullable<util::List<util::List<T>>> &batch) {
        util::List<Int> counts;
        Transaction tx(database());
        for (const auto &args : rt::need(batch, "batchArgs is null").coil_items()) {
            std::vector<SqlValue> params;
            for (const auto &a : args.get("args").coil_items()) params.push_back(detail::sql_arg(a));
            Int n = run(sql, params).update_count;
            counts.add(n < 0 ? Int(0) : n);
        }
        tx.commit();
        return counts;
    }

    template <class T, class... A>
    Nullable<util::List<T>> query(const Nullable<String> &sql, const Nullable<RowMapper<T>> &mapper, const A &...args) {
        auto r = std::make_shared<const Result>(run_query(sql, {detail::sql_arg(args)...}));
        Nullable<RowMapper<T>> m = mapper;
        RowMapper<T> &map = m.get("rowMapper");
        util::List<T> out;
        converting(sql, [&] {
            for (std::size_t i = 0; i < r->rows.size(); i++) out.add(map.mapRow(ResultSet(r, i), static_cast<Int>(i)));
        });
        return out;
    }
    template <class T, class... A>
    Nullable<T> queryForObject(const Nullable<String> &sql, const Nullable<RowMapper<T>> &mapper, const A &...args) {
        return single(query(sql, mapper, args...).unchecked());
    }
    // The only column of the only row.
    template <class T, class... A>
    Nullable<T> queryForObject(const Nullable<String> &sql, const Nullable<lang::Class<T>> &type, const A &...args) {
        return single(queryForList(sql, type, args...).unchecked());
    }
    template <class T, class... A>
    Nullable<util::List<T>> queryForList(const Nullable<String> &sql, const Nullable<lang::Class<T>> &, const A &...args) {
        Result r = run_query(sql, {detail::sql_arg(args)...});
        if (r.columns.size() != 1) {
            throw fail("InvalidDataAccessApiUsageException",
                       "Incorrect column count: expected 1, actual " + std::to_string(r.columns.size()));
        }
        util::List<T> out;
        converting(sql, [&] {
            for (const Row &row : r.rows) {
                Nullable<T> v;
                if constexpr (std::is_same_v<T, Any>) v = detail::object_of(r.columns[0], row[0]);
                else from_sql(row[0], v);
                out.add(v);
            }
        });
        return out;
    }
    template <class... A>
    Nullable<util::List<util::Map<String, Any>>> queryForList(const Nullable<String> &sql, const A &...args) {
        Result r = run_query(sql, {detail::sql_arg(args)...});
        util::List<util::Map<String, Any>> out;
        converting(sql, [&] {
            for (const Row &row : r.rows) {
                util::Map<String, Any> m;
                for (std::size_t i = 0; i < row.size(); i++) m.put(String(r.columns[i].name), detail::object_of(r.columns[i], row[i]));
                out.add(m);
            }
        });
        return out;
    }
    template <class... A>
    Nullable<util::Map<String, Any>> queryForMap(const Nullable<String> &sql, const A &...args) {
        return single(queryForList(sql, args...).unchecked());
    }

    String coil_str() const { return "coil.data.JdbcTemplate"; }
    bool coil_eq(const JdbcTemplate &o) const { return db_ == o.db_; }
    Int coil_hash() const { return static_cast<Int>(std::hash<const void *>()(db_.get()) & 0x7fffffff); }
    Nullable<String> toString() const { return coil_str(); }
    Nullable<Int> hashCode() const { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<JdbcTemplate> &o) const { return !o.is_null() && coil_eq(o.unchecked()); }

private:
    Database &database() const {
        if (!db_) throw Panic("IllegalStateException: This JdbcTemplate has no database: let the container inject it");
        return *db_;
    }
    Result run(const Nullable<String> &sql, const std::vector<SqlValue> &params) const {
        return database().run(rt::need(sql, "SQL must not be null"), params);
    }
    Result run_query(const Nullable<String> &sql, const std::vector<SqlValue> &params) const {
        Result r = run(sql, params);
        if (!r.is_query()) {
            throw fail("InvalidDataAccessApiUsageException", "The query returns no rows [" + sql.unchecked() + "]");
        }
        return r;
    }
    template <class F>
    static void converting(const Nullable<String> &sql, F &&f) {
        try {
            f();
        } catch (const SQLException &e) { // a value of another type, or no such column
            throw translate(e, sql.unchecked());
        }
    }
    template <class T>
    static Nullable<T> single(const util::List<T> &found) {
        if (found.coil_count() == 1) return found.coil_at(0);
        throw fail(found.coil_count() ? "IncorrectResultSizeDataAccessException" : "EmptyResultDataAccessException",
                   "Incorrect result size: expected 1, actual " + std::to_string(found.coil_count()));
    }

    std::shared_ptr<Database> db_;
};

} // namespace data
} // namespace coil
