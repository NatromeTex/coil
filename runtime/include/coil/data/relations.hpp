// Entities and the entities they refer to: loading, saving and deleting them
// together.
//
// Objects are values, so nothing can be loaded later, when it is first used.
// Relations are loaded along with the entity instead, one query for all rows
// at a time, and only one level deep: the entities in them don't have their
// own relations. Their collections are null, which save() leaves alone, and
// each entity they refer to is a reference, an entity with only its id. save()
// writes only the id of a reference, and refuses to save one itself, so that
// its missing values never overwrite a row.
#pragma once

#include <coil/data/mapping.hpp>

#include <set>
#include <type_traits>
#include <typeinfo>
#include <unordered_map>

namespace coil {
namespace data {

enum Cascade : unsigned { CascadePersist = 1, CascadeMerge = 2, CascadeRemove = 4 }; // as in the compiler's sema.h

// The table of a @ManyToMany relation, as one of its sides sees it.
struct JoinTable {
    const char *name, *owner, *target; // columns: this side's id, and the other's
};

template <class Owner, class Target>
TableDef join_table_def(const char *field, const JoinTable &j, bool unique) {
    auto column = [unique](const char *name, const ColumnDef &id, const TableDef &(*table)()) {
        return ColumnDef{name, id.type, id.length, false, false, unique, false, name, table};
    };
    return {field,
            j.name,
            {column(j.owner, Mapping<Owner>::table().id(), &Mapping<Owner>::table),
             column(j.target, Mapping<Target>::table().id(), &Mapping<Target>::table)}};
}

// The tables to create: the entities' come first, as join tables refer to them.
template <class... Ts>
std::vector<TableDef> tables_of() {
    std::vector<TableDef> tables = stored_tables({Mapping<Ts>::table()...});
    (Mapping<Ts>::join_tables(tables), ...);
    return tables;
}

template <class V>
const V &need(const Nullable<V> &v, const char *what) {
    if (v.is_null()) throw fail("InvalidDataAccessApiUsageException", what);
    return v.unchecked();
}

inline std::string marks(std::size_t n, const std::string &mark = "?") {
    std::string s;
    for (std::size_t i = 0; i < n; i++) s += (i ? ", " : "") + mark;
    return s;
}

using Ids = std::vector<SqlValue>;

// Calls f with at most 1000 ids at a time: databases limit the parameters.
template <class F>
void in_batches(const Ids &ids, F &&f) {
    for (std::size_t i = 0; i < ids.size(); i += 1000) {
        auto at = ids.begin() + static_cast<std::ptrdiff_t>(i);
        f(Ids(at, ids.size() - i > 1000 ? at + 1000 : ids.end()));
    }
}

// An id that a query returned, as a parameter for column `id`.
inline SqlValue id_param(const ColumnDef &id, const SqlValue &v) {
    switch (id.type) {
    case ColumnType::UUID:
    case ColumnType::Date:
    case ColumnType::DateTime:
    case ColumnType::Instant: return SqlValue::of_untyped(v.as_text());
    default: return v;
    }
}

// The different ids in a column of the rows.
inline Ids distinct(const ColumnDef &id, const std::vector<Row> &rows, std::size_t column) {
    Ids ids;
    std::set<std::string> seen;
    for (const Row &r : rows) {
        if (!r[column].is_null() && seen.insert(r[column].as_text()).second) ids.push_back(id_param(id, r[column]));
    }
    return ids;
}

// The entities that a load came through, the one being loaded last.
using Path = std::vector<const TableDef *>;

template <class V>
struct ClearRelations {
    V &entity;

    template <class F, class... A>
    void to_one(F field, A &&...) {
        entity.*field = null;
    }
    template <class F, class... A>
    void one_to_many(F field, A &&...) {
        entity.*field = null;
    }
    template <class F, class... A>
    void many_to_many(F field, A &&...) {
        entity.*field = null;
    }
};

// An entity of which only the id is known.
template <class V>
Nullable<V> reference(const SqlValue &id) {
    Nullable<V> e = Mapping<V>::create();
    V &v = e.get("entity");
    Row nothing(Mapping<V>::table().columns.size()); // the other values are null
    Mapping<V>::read(v, nothing);
    Mapping<V>::set_id(v, id);
    if constexpr (Mapping<V>::relations) {
        ClearRelations<V> clear{v};
        Mapping<V>::visit(clear);
    }
    Mapping<V>::make_reference(v);
    return e;
}

template <class T>
class Table;

// ---- Loading: visitors of Mapping<T>::visit() ------------------------------------------

template <class T>
struct LoadRelations {
    Database &db;
    std::vector<Nullable<T>> &items;
    const std::vector<Row> &rows; // a value per column of T's table
    const Path &path;

    template <class V>
    void to_one(Nullable<V> T::*field, std::size_t column, const char *, unsigned) {
        if (deeper()) {
            std::unordered_map<std::string, Nullable<V>> known; // of a class that only the database tells
            if constexpr (Mapping<V>::hierarchy) {
                known = Table<V>(db).references(distinct(Mapping<V>::table().id(), rows, column));
            }
            for (std::size_t i = 0; i < items.size(); i++) {
                Nullable<V> &to = items[i].get("entity").*field;
                to = null;
                if (rows[i][column].is_null()) continue;
                if constexpr (Mapping<V>::hierarchy) to = known[rows[i][column].as_text()];
                else to = reference<V>(rows[i][column]);
            }
            return;
        }
        const ColumnDef &id = Mapping<V>::table().id();
        std::unordered_map<std::string, Nullable<V>> found = by_id<V>(distinct(id, rows, column));
        for (std::size_t i = 0; i < items.size(); i++) {
            Nullable<V> &to = items[i].get("entity").*field;
            to = null;
            if (rows[i][column].is_null()) continue;
            auto at = found.find(rows[i][column].as_text());
            if (at == found.end()) {
                throw fail("JpaObjectRetrievalFailureException", std::string("Unable to find ") +
                                                                     Mapping<V>::table().entity + " with id " +
                                                                     rows[i][column].as_text());
            }
            to = at->second;
        }
    }

    template <template <class> class C, class V, class B>
    void one_to_many(Nullable<C<V>> T::*field, B V::*, std::size_t column, unsigned, bool) {
        if (!wanted<V>(field)) return;
        Table<V> other(db);
        std::unordered_map<std::string, C<V>> found;
        in_batches(own_ids(), [&](const Ids &ids) {
            std::vector<Row> values;
            auto list = other.select(" where " + db.quote(Mapping<V>::table().columns[column].name) + " in (" +
                                         marks(ids.size()) + ") order by " + db.quote(Mapping<V>::table().id().name),
                                     ids, path, &values);
            for (std::size_t i = 0; i < list.size(); i++) found[values[i][column].as_text()].add(std::move(list[i]));
        });
        assign(field, found);
    }

    template <template <class> class C, class V>
    void many_to_many(Nullable<C<V>> T::*field, const JoinTable &j, bool, const char *, unsigned) {
        if (!wanted<V>(field)) return;
        std::vector<Row> pairs;
        in_batches(own_ids(), [&](const Ids &ids) {
            std::string owner = db.quote(j.owner), target = db.quote(j.target);
            Result r = db.run("select " + owner + ", " + target + " from " + db.quote(j.name) + " where " + owner +
                                  " in (" + marks(ids.size()) + ") order by " + target,
                              ids);
            pairs.insert(pairs.end(), r.rows.begin(), r.rows.end());
        });
        std::unordered_map<std::string, Nullable<V>> others = by_id<V>(distinct(Mapping<V>::table().id(), pairs, 1));
        std::unordered_map<std::string, C<V>> found;
        for (const Row &p : pairs) {
            auto at = others.find(p[1].as_text());
            if (at != others.end()) found[p[0].as_text()].add(at->second);
        }
        assign(field, found);
    }

private:
    template <class V>
    std::unordered_map<std::string, Nullable<V>> by_id(const Ids &all) {
        std::unordered_map<std::string, Nullable<V>> found;
        Table<V> other(db);
        in_batches(all, [&](const Ids &ids) {
            std::vector<Row> values;
            auto list = other.select(other.where_ids(ids), ids, path, &values);
            for (std::size_t i = 0; i < list.size(); i++) found[values[i][other.id_].as_text()] = std::move(list[i]);
        });
        return found;
    }

    // Are these entities in a relation of what the program asked for? Then
    // their own relations aren't loaded.
    bool deeper() const { return path.size() > 1; }

    // Is the collection to be loaded? If not, it becomes null.
    template <class V, class F>
    bool wanted(F field) {
        if (!deeper()) return true;
        for (Nullable<T> &e : items) e.get("entity").*field = null;
        return false;
    }

    Ids own_ids() const {
        std::size_t id = Table<T>(db).id_;
        return distinct(Mapping<T>::table().columns[id], rows, id);
    }

    template <template <class> class C, class V>
    void assign(Nullable<C<V>> T::*field, const std::unordered_map<std::string, C<V>> &found) {
        std::size_t id = Table<T>(db).id_;
        for (std::size_t i = 0; i < items.size(); i++) {
            auto at = found.find(rows[i][id].as_text());
            items[i].get("entity").*field = at == found.end() ? C<V>() : at->second;
        }
    }
};

// ---- Saving ----------------------------------------------------------------------------

// Before T's row: the entities whose ids it holds.
template <class T>
struct SaveReferences {
    Database &db;
    T &entity;
    unsigned cascade; // CascadePersist for a new entity, else CascadeMerge

    template <class V>
    void to_one(Nullable<V> T::*field, std::size_t, const char *name, unsigned cascades) {
        Nullable<V> &other = entity.*field;
        if (other.is_null() || Mapping<V>::is_reference(other.get("entity"))) return; // its id is enough
        bool is_new = id_of(other).is_null();
        if ((cascades & cascade) && (is_new || cascade == CascadeMerge)) {
            other = Table<V>(db).save(other);
        } else if (is_new) {
            throw unsaved(name);
        }
    }
    template <class... A>
    void one_to_many(A &&...) {}
    template <class... A>
    void many_to_many(A &&...) {}

    static Panic unsaved(const char *name) {
        return fail("InvalidDataAccessApiUsageException",
                    std::string("object references an unsaved transient instance - save the transient instance before "
                                "flushing : ") +
                        name);
    }
};

template <class T>
struct ClearCollections {
    T &entity;

    template <class... A>
    void to_one(A &&...) {}
    template <class F, class... A>
    void one_to_many(F field, A &&...) {
        entity.*field = null;
    }
    template <class F, class... A>
    void many_to_many(F field, A &&...) {
        entity.*field = null;
    }
};

// After T's row: what refers to it.
template <class T>
struct SaveCollections {
    Database &db;
    Nullable<T> &entity;
    SqlValue id;
    unsigned cascade;

    template <class... A>
    void to_one(A &&...) {}

    template <template <class> class C, class V, class B>
    void one_to_many(Nullable<C<V>> T::*field, B V::*back, std::size_t column, unsigned cascades,
                     bool orphans) {
        Nullable<C<V>> &items = entity.get("entity").*field;
        bool save = (cascades & cascade) != 0;
        if (items.is_null() || (!save && !orphans)) return;
        Table<V> other(db);
        if (orphans && cascade == CascadeMerge) { // rows that are no longer in the collection
            std::set<std::string> kept;
            for (const Nullable<V> &e : items.unchecked().coil_items()) {
                if (!id_of(e).is_null()) kept.insert(id_of(e).as_text());
            }
            Ids gone;
            for (const SqlValue &found : other.ids_where(column, {id})) {
                if (!kept.count(found.as_text())) gone.push_back(found);
            }
            other.remove_ids(gone);
        }
        if (!save) return;
        // Each refers to this entity, which may have got its id only now.
        Nullable<T> self = entity;
        ClearCollections<T> clear{self.get("entity")};
        Mapping<T>::visit(clear);
        C<V> saved;
        for (const Nullable<V> &e : items.unchecked().coil_items()) {
            Table<V>::need_entity(e);
            Nullable<V> one = e;
            one.get("entity").*back = self;
            saved.add(other.save(std::move(one)));
        }
        items = std::move(saved);
    }

    template <template <class> class C, class V>
    void many_to_many(Nullable<C<V>> T::*field, const JoinTable &j, bool owner, const char *name, unsigned cascades) {
        Nullable<C<V>> &items = entity.get("entity").*field;
        if (items.is_null()) return;
        if (cascades & cascade) {
            C<V> saved;
            for (const Nullable<V> &e : items.unchecked().coil_items()) {
                Table<V>::need_entity(e);
                bool store = cascade == CascadeMerge || id_of(e).is_null();
                saved.add(store ? Table<V>(db).save(e) : e);
            }
            items = std::move(saved);
        }
        if (!owner) return; // the other side's collection is what is stored
        Ids ids;
        std::multiset<std::string> now, stored;
        for (const Nullable<V> &e : items.unchecked().coil_items()) {
            Table<V>::need_entity(e);
            ids.push_back(id_of(e));
            if (ids.back().is_null()) throw SaveReferences<T>::unsaved(name);
            now.insert(ids.back().as_text());
        }
        std::string table = db.quote(j.name), own = db.quote(j.owner), target = db.quote(j.target);
        if (cascade == CascadeMerge) {
            for (const Row &r : db.run("select " + target + " from " + table + " where " + own + " = ?", {id}).rows) {
                stored.insert(r.at(0).as_text());
            }
            if (now == stored) return;
            if (!stored.empty()) db.run("delete from " + table + " where " + own + " = ?", {id});
        }
        in_batches(ids, [&](const Ids &some) {
            std::vector<SqlValue> params;
            for (const SqlValue &to : some) {
                params.push_back(id);
                params.push_back(to);
            }
            db.run("insert into " + table + " (" + own + ", " + target + ") values " + marks(some.size(), "(?, ?)"),
                   params);
        });
    }
};

// ---- Deleting --------------------------------------------------------------------------

template <class T>
struct RemoveRelations {
    Database &db;
    const Ids &ids;
    std::vector<std::function<void()>> after; // once T's rows are gone

    template <class V>
    void to_one(Nullable<V> T::*, std::size_t column, const char *, unsigned cascades) {
        if (!(cascades & CascadeRemove)) return;
        Table<T> own(db);
        Result r = db.run("select " + db.quote(Mapping<T>::table().columns[column].name) + " from " + own.name_ +
                              own.where_ids(ids),
                          ids);
        later<V>(distinct(Mapping<V>::table().id(), r.rows, 0));
    }

    template <class F, class V, class B>
    void one_to_many(F, B V::*, std::size_t column, unsigned cascades, bool orphans) {
        if (!(cascades & CascadeRemove) && !orphans) return;
        Table<V> other(db);
        other.remove_ids(other.ids_where(column, ids));
    }

    template <template <class> class C, class V>
    void many_to_many(Nullable<C<V>> T::*, const JoinTable &j, bool owner, const char *, unsigned cascades) {
        std::string where =
            " from " + db.quote(j.name) + " where " + db.quote(j.owner) + " in (" + marks(ids.size()) + ")";
        Ids others;
        if (cascades & CascadeRemove) {
            others = distinct(Mapping<V>::table().id(), db.run("select " + db.quote(j.target) + where, ids).rows, 0);
        }
        if (owner) {
            db.run("delete" + where, ids);
            later<V>(others);
        } else {
            Table<V>(db).remove_ids(others); // with their rows in the join table
        }
    }

private:
    template <class V>
    void later(const Ids &others) {
        if (others.empty()) return;
        Database *d = &db;
        after.push_back([d, others] { Table<V>(*d).remove_ids(others); });
    }
};

// ---- An entity's table -----------------------------------------------------------------

template <class T>
class Table {
public:
    explicit Table(Database &db) : db_(&db) {
        const TableDef &t = table();
        name_ = source_of(db.dialect(), t);
        for (std::size_t i = 0; i < t.columns.size(); i++) {
            columns_ += (i ? ", " : "") + db.quote(t.columns[i].name);
            if (t.columns[i].id) id_ = i;
        }
    }

    static const TableDef &table() { return Mapping<T>::table(); }
    const ColumnDef &id_column() const { return table().columns[id_]; }
    static const T &need_entity(const Nullable<T> &e) { return need(e, "Entity must not be null"); }

    // Saves the entity as what it is: maybe a subclass of T.
    Nullable<T> save(Nullable<T> entity) {
        if constexpr (Mapping<T>::hierarchy) {
            const T &e = need_entity(entity);
            bool known = false;
            each_class(typename Mapping<T>::classes(), [&](auto tag) {
                using C = typename decltype(tag)::type;
                if (known || typeid(e) != typeid(C)) return;
                known = true;
                if constexpr (std::is_same_v<C, T>) entity = save_exact(std::move(entity));
                else entity = Table<C>(*db_).save_exact(Nullable<C>(static_cast<const C &>(e)));
            });
            if (!known) {
                throw fail("InvalidDataAccessApiUsageException",
                           std::string("Unknown entity: ") + e.coil_class_name() + " (a subclass of '" + table().entity +
                               "' that is not an @Entity)");
            }
            return entity;
        } else {
            return save_exact(std::move(entity));
        }
    }

    // An entity without an id is new. One with an id replaces its row; if
    // there is none, it is inserted, unless the database chooses the ids.
    Nullable<T> save_exact(Nullable<T> entity) {
        if (Mapping<T>::is_reference(need_entity(entity))) {
            throw fail("InvalidDataAccessApiUsageException",
                       std::string("Entity '") + table().entity + "' with id " +
                           Mapping<T>::id(entity.get("entity")).as_text() +
                           " is a reference, which holds only its id: find it by its id to change it");
        }
        validation::check_entity(entity);
        if constexpr (!Mapping<T>::relations && !Mapping<T>::hierarchy) {
            save_row(entity);
        } else {
            Transaction tx(*db_);
            T &e = entity.get("entity");
            unsigned cascade = Mapping<T>::id(e).is_null() ? CascadePersist : CascadeMerge;
            SaveReferences<T> before{*db_, e, cascade};
            Mapping<T>::visit(before);
            save_row(entity);
            SaveCollections<T> after{*db_, entity, Mapping<T>::id(entity.get("entity")), cascade};
            Mapping<T>::visit(after);
            tx.commit();
        }
        return entity;
    }

    // Deletes these rows, and what their relations say goes with them.
    Int remove_ids(const Ids &all) {
        if constexpr (Mapping<T>::hierarchy) {
            Int count = 0;
            if (all.empty()) return count;
            Transaction tx(*db_);
            std::vector<Row> rows = kinds_of(all);
            each_class(typename Mapping<T>::classes(), [&](auto tag) {
                using C = typename decltype(tag)::type;
                count += Table<C>(*db_).remove_exact(of_kind(rows, Mapping<C>::table()));
            });
            tx.commit();
            return count;
        } else {
            return remove_exact(all);
        }
    }
    Int remove_exact(const Ids &all) {
        Int count = 0;
        if (all.empty()) return count;
        std::vector<Part> parts = parts_of(table());
        auto remove = [&](const Ids &ids) {
            for (std::size_t i = parts.size(); i-- > 0;) {
                Int n = db_->run("delete from " + db_->quote(parts[i].table->name) + where_ids(ids), ids).update_count;
                if (!i) count += n;
            }
        };
        if constexpr (!Mapping<T>::relations) {
            in_batches(all, remove);
        } else {
            Transaction tx(*db_);
            in_batches(all, [&](const Ids &ids) {
                RemoveRelations<T> relations{*db_, ids, {}};
                Mapping<T>::visit(relations);
                remove(ids);
                for (const auto &f : relations.after) f();
            });
            tx.commit();
        }
        return count;
    }
    Int remove_where(const std::string &where, const std::vector<SqlValue> &params) {
        if constexpr (!Mapping<T>::relations && !Mapping<T>::hierarchy) {
            return db_->run("delete from " + name_ + where, params).update_count;
        } else {
            Transaction tx(*db_);
            Result r = db_->run("select " + db_->quote(id_column().name) + " from " + name_ + where, params);
            Int count = remove_ids(distinct(id_column(), r.rows, 0));
            tx.commit();
            return count;
        }
    }

    // The ids of the rows with one of these values in a column.
    Ids ids_where(std::size_t column, const Ids &values) {
        Result r = db_->run("select " + db_->quote(id_column().name) + " from " + name_ + " where " +
                                db_->quote(table().columns[column].name) + " in (" + marks(values.size()) + ")",
                            values);
        return distinct(id_column(), r.rows, 0);
    }

    // The ids of these rows, and their classes.
    std::vector<Row> kinds_of(const Ids &all) {
        std::vector<Row> rows;
        in_batches(all, [&](const Ids &ids) {
            Result r = db_->run("select " + db_->quote(id_column().name) + ", " + db_->quote(table().discriminator) +
                                    " from " + name_ + where_ids(ids),
                                ids);
            rows.insert(rows.end(), r.rows.begin(), r.rows.end());
        });
        return rows;
    }
    static Ids of_kind(const std::vector<Row> &rows, const TableDef &t) {
        Ids ids;
        for (const Row &r : rows) {
            if (r[1].as_text() == t.kind) ids.push_back(id_param(t.id(), r[0]));
        }
        return ids;
    }
    std::unordered_map<std::string, Nullable<T>> references(const Ids &all) {
        std::unordered_map<std::string, Nullable<T>> found;
        std::vector<Row> rows = kinds_of(all);
        each_class(typename Mapping<T>::classes(), [&](auto tag) {
            using C = typename decltype(tag)::type;
            for (const SqlValue &id : of_kind(rows, Mapping<C>::table())) found[id.as_text()] = reference<C>(id);
        });
        return found;
    }

    std::string where_id() const { return " where " + db_->quote(id_column().name) + " = ?"; }
    std::string where_ids(const Ids &ids) const {
        return " where " + db_->quote(id_column().name) + " in (" + marks(ids.size()) + ")";
    }
    bool has_row(const std::string &where, const std::vector<SqlValue> &params) {
        return !db_->run("select 1 from " + name_ + where + " limit 1", params).rows.empty();
    }

    // `values` gets the rows as the columns of table().
    std::vector<Nullable<T>> select(const std::string &rest, const std::vector<SqlValue> &params,
                                    const Path &path = {}, std::vector<Row> *values = nullptr) {
        std::string sql = "select " + (Mapping<T>::hierarchy ? "*" : columns_) + " from " + name_ + rest;
        return rows_of(*db_, db_->run(sql, params), sql, path, values);
    }

    static std::vector<Nullable<T>> rows_of(Database &db, const Result &r, const std::string &sql,
                                            const Path &path = {}, std::vector<Row> *values = nullptr) {
        std::vector<Nullable<T>> out;
        std::vector<Row> rows;
        if constexpr (Mapping<T>::hierarchy) {
            if (r.find_column(table().discriminator) < 0) return by_ids(db, r, sql); // a @Query
            if (!r.rows.empty()) rows = values_of(r, table(), sql);
            out.resize(r.rows.size());
            std::size_t kind = static_cast<std::size_t>(r.find_column(table().discriminator)), done = 0;
            each_class(typename Mapping<T>::classes(), [&](auto tag) {
                using C = typename decltype(tag)::type;
                Result own;
                own.columns = r.columns;
                std::vector<std::size_t> at;
                for (std::size_t i = 0; i < r.rows.size(); i++) {
                    if (r.rows[i][kind].is_null() || r.rows[i][kind].as_text() != Mapping<C>::table().kind) continue;
                    own.rows.push_back(r.rows[i]);
                    at.push_back(i);
                }
                if (at.empty()) return;
                std::vector<Nullable<C>> made = Table<C>::make(db, values_of(own, Mapping<C>::table(), sql), sql, path);
                for (std::size_t i = 0; i < at.size(); i++) out[at[i]] = std::move(made[i]);
                done += at.size();
            });
            if (done < out.size()) {
                throw fail("InvalidDataAccessResourceUsageException",
                           std::string("A row for entity '") + table().entity + "' has a value in column '" +
                               table().discriminator + "' that is not that of one of its classes [" + sql + "]");
            }
        } else {
            rows = values_of(r, table(), sql);
            out = make(db, rows, sql, path);
        }
        if (values) *values = std::move(rows);
        return out;
    }

    // The values of t's columns in the rows.
    static std::vector<Row> values_of(const Result &r, const TableDef &t, const std::string &sql) {
        std::vector<std::size_t> at; // where the entity's columns are
        for (const ColumnDef &c : t.columns) {
            int i = r.find_column(c.name);
            if (i < 0) {
                throw fail("InvalidDataAccessResourceUsageException", std::string("The query returns no column '") +
                                                                          c.name + "' for entity '" + t.entity +
                                                                          "' [" + sql + "]");
            }
            at.push_back(static_cast<std::size_t>(i));
        }
        std::vector<Row> rows;
        for (const Row &row : r.rows) {
            Row one;
            for (std::size_t i : at) one.push_back(row[i]);
            rows.push_back(std::move(one));
        }
        return rows;
    }

    // Objects of class T itself, from values of its columns.
    static std::vector<Nullable<T>> make(Database &db, const std::vector<Row> &rows, const std::string &sql,
                                         const Path &path) {
        std::vector<Nullable<T>> out;
        try {
            for (const Row &row : rows) {
                Nullable<T> e = Mapping<T>::create();
                Mapping<T>::read(e.get("entity"), row);
                out.push_back(std::move(e));
            }
        } catch (const SQLException &e) { // a value that isn't of the field's type
            throw translate(e, sql);
        }
        if constexpr (Mapping<T>::relations) {
            if (!out.empty()) {
                Path here = path;
                here.push_back(&table());
                LoadRelations<T> load{db, out, rows, here};
                Mapping<T>::visit(load);
            }
        }
        return out;
    }

    // The entities of a query that tells their ids, but not their classes.
    static std::vector<Nullable<T>> by_ids(Database &db, const Result &r, const std::string &sql) {
        Table<T> own(db);
        int column = r.find_column(own.id_column().name);
        if (column < 0) {
            throw fail("InvalidDataAccessResourceUsageException", std::string("The query returns no column '") +
                                                                      own.id_column().name + "' for entity '" +
                                                                      table().entity + "' [" + sql + "]");
        }
        std::size_t at = static_cast<std::size_t>(column);
        std::unordered_map<std::string, Nullable<T>> found;
        in_batches(distinct(own.id_column(), r.rows, at), [&](const Ids &ids) {
            std::vector<Row> values;
            auto list = own.select(own.where_ids(ids), ids, {}, &values);
            for (std::size_t i = 0; i < list.size(); i++) found[values[i][own.id_].as_text()] = std::move(list[i]);
        });
        std::vector<Nullable<T>> out;
        for (const Row &row : r.rows) out.push_back(found[row[at].as_text()]);
        return out;
    }

    Database *db_;
    std::string name_, columns_;
    std::size_t id_ = 0;

private:
    void save_row(Nullable<T> &entity) {
        Row values;
        Mapping<T>::write(entity.unchecked(), values);
        const ColumnDef &id = id_column();
        if (values[id_].is_null()) {
            if (!id.generated) {
                throw fail("InvalidDataAccessApiUsageException",
                           std::string("Identifier of entity '") + table().entity +
                               "' must be manually assigned before calling 'save()'");
            }
            Mapping<T>::set_id(entity.get("entity"), insert(values));
            return;
        }
        if (update(values)) return;
        if (id.generated) {
            throw fail("ObjectOptimisticLockingFailureException",
                       "Row was updated or deleted by another transaction (or unsaved-value mapping was incorrect): [" +
                           std::string(table().entity) + "#" + values[id_].as_text() + "]");
        }
        insert(values);
    }

    // Returns the new row's id.
    SqlValue insert(Row values) {
        for (const Part &p : parts_of(table())) values[id_] = insert_part(p, values);
        return values[id_];
    }
    SqlValue insert_part(const Part &p, const Row &values) {
        std::string names;
        std::vector<SqlValue> params;
        bool generate = values[id_].is_null(), mysql = db_->dialect() == Dialect::Mysql;
        auto add = [&](const char *name, SqlValue v) {
            names += (names.empty() ? "" : ", ") + db_->quote(name);
            params.push_back(std::move(v));
        };
        if (table().strategy == Strategy::SingleTable) add(table().discriminator, SqlValue::of_text(table().kind));
        for (std::size_t i : p.columns) {
            if (!generate || i != id_) add(table().columns[i].name, values[i]);
        }
        std::string sql = "insert into " + db_->quote(p.table->name);
        if (params.empty() && !mysql) sql += " default values";
        else sql += " (" + names + ") values (" + marks(params.size()) + ")";
        if (!generate) {
            db_->run(sql, params);
            return values[id_];
        }
        if (mysql) return SqlValue::of_int(db_->run(sql, params).generated_key.value_or(0));
        return id_param(id_column(), db_->run(sql + " returning " + db_->quote(id_column().name), params).rows.at(0).at(0));
    }

    // Was there such a row?
    bool update(const Row &values) {
        if (Mapping<T>::hierarchy && !has_row(where_id(), {values[id_]})) return false; // or one of another class
        for (const Part &p : parts_of(table())) {
            std::string set;
            std::vector<SqlValue> params;
            for (std::size_t i : p.columns) {
                if (i == id_) continue;
                set += (set.empty() ? "" : ", ") + db_->quote(table().columns[i].name) + " = ?";
                params.push_back(values[i]);
            }
            if (set.empty()) {
                if (!Mapping<T>::hierarchy && !has_row(where_id(), {values[id_]})) return false;
                continue;
            }
            params.push_back(values[id_]);
            Int n = db_->run("update " + db_->quote(p.table->name) + " set " + set + where_id(), params).update_count;
            if (!n) return false;
        }
        return true;
    }
};

} // namespace data
} // namespace coil
