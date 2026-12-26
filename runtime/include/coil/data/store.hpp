// What implements repositories: rows as entities, the queries derived from
// method names, @Query, and the methods of CrudRepository and JpaRepository.
// The compiler generates a Mapping<T> per entity, and per repository a class
// that derives JpaRepositoryImpl or CrudRepositoryImpl.
#pragma once

#include <coil/data/relations.hpp>
#include <coil/data/repository.hpp>

namespace coil {
namespace data {

// ---- Queries --------------------------------------------------------------------

// One argument of a query method: a value, or the values of a collection.
struct Arg {
    std::vector<SqlValue> values;
};

template <class T, class = void>
struct is_collection : std::false_type {};
template <class T>
struct is_collection<T, std::void_t<decltype(std::declval<const T &>().coil_items())>> : std::true_type {};

// An entity stands for its id.
template <class T>
SqlValue arg_value(const Nullable<T> &v) {
    if constexpr (Mapping<T>::entity) {
        SqlValue id = id_of(v);
        if (id.is_null() && !v.is_null()) {
            throw fail("InvalidDataAccessApiUsageException", std::string("An entity '") + Mapping<T>::table().entity +
                                                                 "' given to a query must be saved first");
        }
        return id;
    } else {
        return to_sql(v);
    }
}

template <class T>
Arg arg(const Nullable<T> &v) {
    Arg a;
    if constexpr (is_collection<T>::value) {
        if (v.is_null()) {
            throw fail("InvalidDataAccessApiUsageException", "A collection given to a query must not be null");
        }
        for (const auto &e : v.unchecked().coil_items()) a.values.push_back(arg_value(e));
    } else {
        a.values.push_back(arg_value(v));
    }
    return a;
}

// The compiler has the same names, in query.c.
enum class Op {
    Is,
    IsNot,
    IsNull,
    IsNotNull,
    Between,
    LessThan,
    LessThanEqual,
    GreaterThan,
    GreaterThanEqual,
    Like,
    NotLike,
    StartingWith,
    EndingWith,
    Containing,
    NotContaining,
    In,
    NotIn,
    True,
    False
};

struct Condition {
    const char *property; // "name", or "customer.name" through a relation
    Op op;
    bool ignore_case;
    bool starts_or; // the conditions from here on are another alternative
};
struct Ordering {
    const char *property;
    bool descending;
};

// A query derived from a method's name.
struct Derived {
    std::vector<Condition> where;
    std::vector<Ordering> order;
    std::int64_t limit; // findFirst3By...; -1: none
};

// @Query: the text around its parameters, pieces[0] args[slots[0]] pieces[1] ...
struct Native {
    std::vector<const char *> pieces;
    std::vector<std::size_t> slots;
};

// The Sort or Pageable a query method was given, if any.
struct Paging {
    Paging() = default;
    explicit Paging(const Nullable<Sort> &s) : sort(need(s, "Sort must not be null")) {}
    explicit Paging(const Nullable<Pageable> &p) : page(need(p, "Pageable must not be null")), sort(page.sort()) {}
    explicit Paging(const Nullable<PageRequest> &p) : Paging(Nullable<Pageable>(p)) {}

    Pageable page;
    Sort sort;
};

// The operations of a repository for entity T with ids of type ID.
template <class T, class ID>
class Store : Table<T> {
public:
    explicit Store(std::shared_ptr<Database> db) : Table<T>(*db), keep_(std::move(db)) {}

    // ---- CrudRepository

    Nullable<T> save(Nullable<T> entity) { return Table<T>::save(std::move(entity)); }
    Nullable<util::List<T>> save_all(const Nullable<util::Iterable<T>> &entities) {
        const auto &items = need(entities, "Entities must not be null").coil_items();
        util::List<T> saved;
        Transaction tx(*db_);
        for (const auto &e : items) saved.add(save(e));
        tx.commit();
        return saved;
    }

    Nullable<util::Optional<T>> find_by_id(const Nullable<ID> &id) {
        need(id, "The given id must not be null");
        return util::Optional<T>::ofNullable(single(select(where_id(), {to_sql(id)})));
    }
    Nullable<Boolean> exists_by_id(const Nullable<ID> &id) {
        need(id, "The given id must not be null");
        return this->has_row(where_id(), {to_sql(id)});
    }
    Nullable<util::List<T>> find_all(const Paging &p = {}) { return select(order_by({}, p), {}); }
    Nullable<Page<T>> find_page(const Paging &p) { return page("", {}, {}, -1, p); }
    Nullable<util::List<T>> find_all_by_id(const Nullable<util::Iterable<ID>> &ids) {
        std::vector<SqlValue> values = ids_of(ids);
        if (values.empty()) return util::List<T>();
        return select(where_ids(values), values);
    }
    Nullable<Int> count() { return count_rows("", {}); }

    void delete_by_id(const Nullable<ID> &id) {
        need(id, "The given id must not be null");
        this->remove_ids({to_sql(id)});
    }
    void delete_entity(const Nullable<T> &entity) {
        SqlValue id = Mapping<T>::id(this->need_entity(entity));
        if (!id.is_null()) this->remove_ids({id});
    }
    void delete_all_by_id(const Nullable<util::Iterable<ID>> &ids) { this->remove_ids(ids_of(ids)); }
    void delete_all(const Nullable<util::Iterable<T>> &entities) {
        std::vector<SqlValue> ids;
        for (const auto &e : need(entities, "Entities must not be null").coil_items()) {
            SqlValue id = Mapping<T>::id(this->need_entity(e));
            if (!id.is_null()) ids.push_back(id);
        }
        this->remove_ids(ids);
    }
    void delete_all() { this->remove_where("", {}); }

    // ---- Derived queries

    Nullable<T> find_one(const Derived &q, const std::vector<Arg> &args, const Paging &p = {}) {
        return single(find_list(q, args, p).unchecked());
    }
    Nullable<util::Optional<T>> find_optional(const Derived &q, const std::vector<Arg> &args, const Paging &p = {}) {
        return util::Optional<T>::ofNullable(find_one(q, args, p));
    }
    Nullable<util::List<T>> find_list(const Derived &q, const std::vector<Arg> &args, const Paging &p = {}) {
        std::vector<SqlValue> params;
        std::string where = where_of(q, args, params);
        return select(where + order_by(q.order, p) + limit(q.limit, p), params);
    }
    Nullable<Page<T>> find_page(const Derived &q, const std::vector<Arg> &args, const Paging &p) {
        std::vector<SqlValue> params;
        std::string where = where_of(q, args, params);
        return page(where, params, q.order, q.limit, p);
    }
    Nullable<Int> count(const Derived &q, const std::vector<Arg> &args) {
        std::vector<SqlValue> params;
        std::string where = where_of(q, args, params);
        return count_rows(where, params);
    }
    Nullable<Boolean> exists(const Derived &q, const std::vector<Arg> &args) {
        std::vector<SqlValue> params;
        std::string where = where_of(q, args, params);
        return this->has_row(where, params);
    }
    Nullable<Int> remove(const Derived &q, const std::vector<Arg> &args) {
        std::vector<SqlValue> params;
        std::string where = where_of(q, args, params);
        return this->remove_where(where, params);
    }

    // ---- @Query. U: an entity, or the type of the first column.

    template <class U>
    Nullable<util::List<U>> native_list(const Native &q, const std::vector<Arg> &args) {
        std::string sql;
        Result r = native(q, args, sql);
        if (!r.is_query()) throw fail("InvalidDataAccessApiUsageException", "The query returns no rows [" + sql + "]");
        return rows_of<U>(r, sql);
    }
    template <class U>
    Nullable<U> native_one(const Native &q, const std::vector<Arg> &args) {
        return single(native_list<U>(q, args).unchecked());
    }
    template <class U>
    Nullable<util::Optional<U>> native_optional(const Native &q, const std::vector<Arg> &args) {
        return util::Optional<U>::ofNullable(native_one<U>(q, args));
    }
    Nullable<Int> native_modify(const Native &q, const std::vector<Arg> &args) {
        std::string sql;
        Int n = native(q, args, sql).update_count;
        return n < 0 ? Int(0) : n;
    }

private:
    using Table<T>::db_;
    using Table<T>::name_;
    using Table<T>::table;
    using Table<T>::where_id;
    using Table<T>::where_ids;

    template <class U>
    static util::List<U> list_of(std::vector<Nullable<U>> &&items) {
        util::List<U> out;
        for (Nullable<U> &e : items) out.add(std::move(e));
        return out;
    }

    std::vector<SqlValue> ids_of(const Nullable<util::Iterable<ID>> &ids) const {
        std::vector<SqlValue> values;
        for (const auto &id : need(ids, "Ids must not be null").coil_items()) {
            need(id, "The given id must not be null");
            values.push_back(to_sql(id));
        }
        return values;
    }

    util::List<T> select(const std::string &rest, const std::vector<SqlValue> &params) {
        return list_of<T>(Table<T>::select(rest, params));
    }
    Int count_rows(const std::string &where, const std::vector<SqlValue> &params) {
        return db_->run("select count(*) from " + name_ + where, params).rows.at(0).at(0).as_int();
    }
    template <class U>
    static Nullable<U> single(const util::List<U> &found) {
        if (found.coil_count() > 1) {
            throw fail("IncorrectResultSizeDataAccessException", "Query did not return a unique result: " +
                                                                     std::to_string(found.coil_count()) +
                                                                     " results were returned");
        }
        return found.coil_count() ? found.coil_at(0) : Nullable<U>();
    }

    Page<T> page(const std::string &where, const std::vector<SqlValue> &params, const std::vector<Ordering> &order,
                 std::int64_t max, const Paging &p) {
        util::List<T> content = select(where + order_by(order, p) + limit(max, p), params);
        Int found = static_cast<Int>(content.coil_count()), size = p.page.size();
        Int total = p.page.offset() + found;
        // Without counting, if this is the last page (PageableExecutionUtils).
        if (size && (found == size || (found == 0 && p.page.page() > 0))) {
            total = count_rows(where, params);
            if (max >= 0 && total > max) total = max;
        }
        return Page<T>(std::move(content), p.page, total);
    }

    static std::string limit(std::int64_t max, const Paging &p) {
        std::int64_t n = max, skip = 0, size = p.page.size();
        if (size) {
            skip = p.page.offset();
            std::int64_t left = max < 0 ? size : max > skip ? max - skip : 0;
            n = left < size ? left : size;
        }
        if (n < 0) return "";
        return " limit " + std::to_string(n) + (skip ? " offset " + std::to_string(skip) : "");
    }

    std::string order_by(const std::vector<Ordering> &fixed, const Paging &p) const {
        std::string s;
        auto add = [&](const std::string &property, bool descending) {
            s += (s.empty() ? " order by " : ", ") + column_of(property) + (descending ? " desc" : " asc");
        };
        for (const Ordering &o : fixed) add(o.property, o.descending);
        for (const Sort::Order &o : p.sort.orders()) add(o.property, o.descending);
        return s;
    }

    // A property in SQL: its column, or for "customer.name" a subquery that
    // gets it, which works in every kind of statement.
    std::string column_of(const std::string &path) const { return column_of(table(), path, path, false); }
    std::string column_of(const TableDef &t, const std::string &path, const std::string &whole, bool qualify) const {
        for (const ColumnDef &c : t.columns) { // "address.city" can be a column too, in an embedded object
            if (path == c.property) return (qualify ? db_->quote(t.name) + "." : "") + db_->quote(c.name);
        }
        std::size_t dot = path.find('.');
        std::string first = path.substr(0, dot), from = db_->quote(t.name) + ".";
        for (const ColumnDef &c : t.columns) {
            if (first != c.property || !c.refers || dot == std::string::npos) continue;
            std::string column = (qualify ? from : "") + db_->quote(c.name);
            const TableDef &to = c.refers();
            std::string rest = path.substr(dot + 1), other = db_->quote(to.name);
            if (rest == to.id().property) return column; // the relation's own column
            return "(select " + column_of(to, rest, whole, true) + " from " + source_of(db_->dialect(), to) + " where " + other + "." +
                   db_->quote(to.id().name) + " = " + from + db_->quote(c.name) + ")";
        }
        throw fail("PropertyReferenceException",
                   "No property '" + whole + "' found for type '" + table().entity + "'");
    }

    // " where ...", with its values added to params.
    std::string where_of(const Derived &q, const std::vector<Arg> &args, std::vector<SqlValue> &params) const {
        std::string s;
        std::size_t next = 0;
        for (const Condition &c : q.where) {
            s += s.empty() ? " where " : c.starts_or ? " or " : " and ";
            std::string plain = column_of(c.property);
            std::string col = c.ignore_case ? "lower(" + plain + ")" : plain, mark = c.ignore_case ? "lower(?)" : "?";
            auto value = [&]() -> const SqlValue & {
                const SqlValue &v = args.at(next++).values.at(0);
                if (v.is_null()) {
                    throw fail("InvalidDataAccessApiUsageException",
                               std::string("The value to compare '") + c.property + "' with must not be null");
                }
                return v;
            };
            auto compare = [&](const char *op) {
                params.push_back(value());
                s += col + op + mark;
            };
            auto like = [&](const char *op, const char *before, const char *after) {
                // '!' rather than '\', which MySQL's strings treat specially.
                std::string text = before;
                for (char ch : value().as_text()) {
                    if (ch == '%' || ch == '_' || ch == '!') text += '!';
                    text += ch;
                }
                params.push_back(SqlValue::of_text(text + after));
                s += col + op + mark + " escape '!'";
            };
            switch (c.op) {
            case Op::Is:
            case Op::IsNot: {
                const SqlValue &v = args.at(next++).values.at(0);
                bool is = c.op == Op::Is;
                if (v.is_null()) { // "= null" would match nothing
                    s += plain + (is ? " is null" : " is not null");
                } else {
                    params.push_back(v);
                    s += col + (is ? " = " : " <> ") + mark;
                }
                break;
            }
            case Op::IsNull: s += plain + " is null"; break;
            case Op::IsNotNull: s += plain + " is not null"; break;
            case Op::Between:
                params.push_back(value());
                params.push_back(value());
                s += "(" + plain + " between ? and ?)";
                break;
            case Op::LessThan: compare(" < "); break;
            case Op::LessThanEqual: compare(" <= "); break;
            case Op::GreaterThan: compare(" > "); break;
            case Op::GreaterThanEqual: compare(" >= "); break;
            case Op::Like: compare(" like "); break;
            case Op::NotLike: compare(" not like "); break;
            case Op::StartingWith: like(" like ", "", "%"); break;
            case Op::EndingWith: like(" like ", "%", ""); break;
            case Op::Containing: like(" like ", "%", "%"); break;
            case Op::NotContaining: like(" not like ", "%", "%"); break;
            case Op::In:
            case Op::NotIn: {
                const std::vector<SqlValue> &values = args.at(next++).values;
                bool in = c.op == Op::In;
                if (values.empty()) {
                    s += in ? "1 = 0" : "1 = 1";
                    break;
                }
                s += col + (in ? " in (" : " not in (") + marks(values.size(), mark) + ")";
                params.insert(params.end(), values.begin(), values.end());
                break;
            }
            case Op::True:
            case Op::False:
                params.push_back(SqlValue::of_bool(c.op == Op::True));
                s += plain + " = ?";
                break;
            }
        }
        return s;
    }

    Result native(const Native &q, const std::vector<Arg> &args, std::string &sql) {
        std::vector<SqlValue> params;
        sql = q.pieces.at(0);
        for (std::size_t i = 0; i < q.slots.size(); i++) {
            const std::vector<SqlValue> &values = args.at(q.slots[i]).values;
            sql += values.empty() ? "null" : marks(values.size()); // "in (null)" matches nothing
            params.insert(params.end(), values.begin(), values.end());
            sql += q.pieces[i + 1];
        }
        return db_->run(sql, params);
    }

    template <class U>
    util::List<U> rows_of(const Result &r, const std::string &sql) {
        if constexpr (Mapping<U>::entity) {
            return list_of<U>(Table<U>::rows_of(*db_, r, sql));
        } else {
            util::List<U> out;
            try {
                for (const Row &row : r.rows) {
                    Nullable<U> v;
                    from_sql(row.at(0), v);
                    out.add(v);
                }
            } catch (const SQLException &e) { // a value that isn't of type U
                throw translate(e, sql);
            }
            return out;
        }
    }

    std::shared_ptr<Database> keep_;
};

// ---- Repository classes ------------------------------------------------------------

template <class Iface, class T, class ID>
class CrudRepositoryImpl : public Iface, public Object {
public:
    explicit CrudRepositoryImpl(std::shared_ptr<Database> db) : coil_store(std::move(db)) {}

    using Iface::findAll; // JpaRepository's, which JpaRepositoryImpl overrides
    Nullable<T> save(Nullable<T> e) override { return coil_store.save(std::move(e)); }
    Nullable<util::List<T>> saveAll(Nullable<util::Iterable<T>> es) override { return coil_store.save_all(es); }
    Nullable<util::Optional<T>> findById(Nullable<ID> id) override { return coil_store.find_by_id(id); }
    Nullable<Boolean> existsById(Nullable<ID> id) override { return coil_store.exists_by_id(id); }
    Nullable<util::List<T>> findAll() override { return coil_store.find_all(); }
    Nullable<util::List<T>> findAllById(Nullable<util::Iterable<ID>> ids) override {
        return coil_store.find_all_by_id(ids);
    }
    Nullable<Int> count() override { return coil_store.count(); }
    void deleteById(Nullable<ID> id) override { coil_store.delete_by_id(id); }
    void delete_(Nullable<T> e) override { coil_store.delete_entity(e); }
    void deleteAllById(Nullable<util::Iterable<ID>> ids) override { coil_store.delete_all_by_id(ids); }
    void deleteAll(Nullable<util::Iterable<T>> es) override { coil_store.delete_all(es); }
    void deleteAll() override { coil_store.delete_all(); }

    const Object &coil_obj() const override { return *this; }
    const char *coil_class_name() const override { return Iface::coil_qualified; }
    String coil_str() override { return String(Iface::coil_qualified) + "@" + rt::hex(coil_hash()); }
    Int coil_hash() override { return static_cast<Int>(this->identity()); }
    bool coil_equals(const ObjView &o) override {
        return o.object() == static_cast<const void *>(static_cast<const Object *>(this));
    }

protected:
    Store<T, ID> coil_store;
};

template <class Iface, class T, class ID>
class JpaRepositoryImpl : public CrudRepositoryImpl<Iface, T, ID> {
public:
    using CrudRepositoryImpl<Iface, T, ID>::CrudRepositoryImpl;
    using CrudRepositoryImpl<Iface, T, ID>::findAll;
    Nullable<util::List<T>> findAll(Nullable<Sort> sort) override { return this->coil_store.find_all(Paging(sort)); }
    Nullable<Page<T>> findAll(Nullable<Pageable> page) override { return this->coil_store.find_page(Paging(page)); }
};

} // namespace data
} // namespace coil
