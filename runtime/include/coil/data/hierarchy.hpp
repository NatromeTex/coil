// Entities that extend others: which tables hold them (InheritanceType), and
// the SQL that reads them. Queries see a hierarchy as one table with the
// columns of all its classes, and one that tells the class of each row: a
// select in place of the table's name, unless there really is such a table.
#pragma once

#include <coil/data/schema.hpp>

#include <algorithm>

namespace coil {
namespace data {

// A string literal. MySQL's have escapes.
inline std::string sql_literal(Dialect dialect, const std::string &text) {
    std::string out = "'";
    for (char c : text) {
        if (c == '\'' || (c == '\\' && dialect == Dialect::Mysql)) out += c;
        out += c;
    }
    return out + "'";
}

inline const ColumnDef *find_column(const TableDef &t, const std::string &name) {
    for (const ColumnDef &c : t.columns) {
        if (name == c.name) return &c;
    }
    return nullptr;
}

// t's columns, then those that only its subclasses have.
inline std::vector<ColumnDef> family_columns(const TableDef &t) {
    std::vector<ColumnDef> all = t.columns;
    for (TableOf sub : t.family) {
        for (const ColumnDef &c : sub().columns) {
            auto same = std::find_if(all.begin(), all.end(), [&](const ColumnDef &o) { return !std::string(o.name).compare(c.name); });
            if (same == all.end()) {
                all.push_back(c);
            } else {
                same->length = std::max(same->length, c.length);
            }
        }
    }
    return all;
}

// What goes after "from" to read entities of t.
inline std::string source_of(Dialect dialect, const TableDef &t) {
    auto quote = [&](const std::string &name) { return quote_name(dialect, name); };
    std::string name = quote(t.name);
    if (t.strategy == Strategy::None || (t.strategy == Strategy::SingleTable && !t.parent)) return name;
    std::string kind = quote(t.discriminator), sql, sep;
    if (t.strategy == Strategy::SingleTable) {
        for (TableOf sub : t.family) {
            sql += sep + sql_literal(dialect, sub().kind);
            sep = ", ";
        }
        return "(select * from " + name + " where " + kind + " in (" + sql + ")) as " + name;
    }
    std::vector<ColumnDef> columns = family_columns(t);
    if (t.strategy == Strategy::TablePerClass) {
        for (TableOf sub : t.family) {
            const TableDef &s = sub();
            if (s.is_abstract) continue;
            sql += sep + "select ";
            for (const ColumnDef &c : columns) {
                // PostgreSQL needs the type: a union's columns have to agree.
                sql += find_column(s, c.name)         ? quote(c.name)
                       : dialect == Dialect::Postgres ? "cast(null as " + column_type(dialect, c, false) + ")"
                                                      : "null";
                sql += " as " + quote(c.name) + ", ";
            }
            sql += sql_literal(dialect, s.kind) + " as " + kind + " from " + quote(s.name);
            sep = " union all ";
        }
        return "(" + sql + ") as " + name;
    }
    // Joined: the class's table and its superclasses', and a subclass's where there is a row.
    std::string id = quote(t.id().name), from = name, kinds;
    for (TableOf up = t.parent; up; up = up().parent) {
        std::string other = quote(up().name);
        from += " join " + other + " on " + other + "." + id + " = " + name + "." + id;
    }
    for (TableOf sub : t.family) {
        if (&sub() == &t) continue;
        std::string other = quote(sub().name);
        from += " left join " + other + " on " + other + "." + id + " = " + name + "." + id;
        // Subclasses come after what they extend, so the last that has a row is the class.
        kinds = " when " + other + "." + id + " is not null then " + sql_literal(dialect, sub().kind) + kinds;
    }
    sql = "select ";
    for (const ColumnDef &c : columns) {
        std::vector<std::string> in;
        if (c.id) {
            in.push_back(name);
        } else if (const ColumnDef *own = find_column(t, c.name)) {
            in.push_back(quote(own->table));
        } else {
            for (TableOf sub : t.family) {
                const ColumnDef *has = find_column(sub(), c.name);
                if (has && std::string(has->table) == sub().name) in.push_back(quote(has->table));
            }
        }
        std::string value;
        for (const std::string &table : in) value += (value.empty() ? "" : ", ") + table + "." + quote(c.name);
        sql += (in.size() > 1 ? "coalesce(" + value + ")" : value) + " as " + quote(c.name) + ", ";
    }
    std::string own = sql_literal(dialect, t.kind);
    return "(" + sql + (kinds.empty() ? own : "case" + kinds + " else " + own + " end") + " as " + kind + " from " + from +
           ") as " + name;
}

// One of the tables that an entity's values are stored in.
struct Part {
    const TableDef *table;
    std::vector<std::size_t> columns; // of the entity
};

// In the order to insert into: a subclass's row refers to its superclass's.
inline std::vector<Part> parts_of(const TableDef &t) {
    std::vector<Part> parts;
    if (t.strategy != Strategy::Joined) {
        Part all{&t, {}};
        for (std::size_t i = 0; i < t.columns.size(); i++) all.columns.push_back(i);
        return {all};
    }
    for (const TableDef *up = &t; up; up = up->parent ? &up->parent() : nullptr) {
        Part p{up, {}};
        for (std::size_t i = 0; i < t.columns.size(); i++) {
            if (t.columns[i].id || std::string(t.columns[i].table) == up->name) p.columns.push_back(i);
        }
        parts.insert(parts.begin(), p);
    }
    return parts;
}

// The tables that the database has for these entities.
inline std::vector<TableDef> stored_tables(const std::vector<TableDef> &entities) {
    std::vector<TableDef> out;
    for (const TableDef &t : entities) {
        TableDef s = t;
        if (t.strategy == Strategy::SingleTable) {
            if (t.parent) continue; // in its root's
            s.columns = family_columns(t);
            for (std::size_t i = t.columns.size(); i < s.columns.size(); i++) s.columns[i].nullable = true;
            s.columns.insert(s.columns.begin(), ColumnDef{t.discriminator, ColumnType::String, 31, false, false, false, false});
        } else if (t.strategy == Strategy::TablePerClass && t.is_abstract) {
            continue;
        } else if (t.strategy == Strategy::Joined && t.parent) {
            s.columns.clear();
            Part own = parts_of(t).back();
            for (std::size_t i : own.columns) s.columns.push_back(t.columns[i]);
            for (ColumnDef &c : s.columns) {
                if (!c.id) continue;
                c.generated = false;
                c.refers = t.parent;
            }
        }
        out.push_back(std::move(s));
    }
    return out;
}

} // namespace data
} // namespace coil
