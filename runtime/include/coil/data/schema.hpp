// coil.data's schema tool (Hibernate's hbm2ddl): creates the tables of an
// application's entities, or checks them. Tables and columns that no entity
// has are left alone.
#pragma once

#include <coil/data/driver.hpp>

#include <functional>

namespace coil {
namespace data {

// The Coil type of an entity's field.
enum class ColumnType { String, Int, Double, Float, Boolean, Char, Date, DateTime, Instant, UUID, Json };

// What differs between the databases.
enum class Dialect { Sqlite, Postgres, Mysql };

inline Dialect dialect_of(const Connection &db) {
    std::string p = db.product_name();
    return p == "PostgreSQL" ? Dialect::Postgres : p == "MySQL" ? Dialect::Mysql : Dialect::Sqlite;
}

// Names are always quoted, so an entity may be called Order or User.
inline std::string quote_name(Dialect dialect, const std::string &name) {
    char q = dialect == Dialect::Mysql ? '`' : '"';
    std::string out(1, q);
    for (char c : name) {
        if (c == q) out += q;
        out += c;
    }
    return out + q;
}

struct TableDef;
using TableOf = const TableDef &(*)();

struct ColumnDef {
    const char *name;
    ColumnType type;
    std::int64_t length; // of a String
    bool nullable, unique;
    bool id, generated; // generated: the database numbers the rows
    const char *property = ""; // the entity's field, "address.city" in an embedded object
    TableOf refers = nullptr;  // a relation: the table whose ids it holds
    const char *table = "";    // the one that has it, if the entity is in several
};

// InheritanceType, for entities that extend others or are extended.
enum class Strategy { None, SingleTable, Joined, TablePerClass };

struct TableDef {
    const char *entity; // "shop.Order"
    const char *name;
    std::vector<ColumnDef> columns;
    Strategy strategy = Strategy::None;
    const char *discriminator = "", *kind = ""; // the column that tells a row's class, and its value for this one
    bool is_abstract = false;
    TableOf parent = nullptr;    // of the entity it extends
    std::vector<TableOf> family = {}; // it and the entities that extend it, superclasses first

    const ColumnDef &id() const {
        for (const ColumnDef &c : columns) {
            if (c.id) return c;
        }
        return columns.front();
    }
};

// Hibernate's types for each database, for the most part.
inline std::string column_type(Dialect dialect, const ColumnDef &c, bool generated) {
    bool pg = dialect == Dialect::Postgres, my = dialect == Dialect::Mysql;
    switch (c.type) {
    case ColumnType::String:
        if (pg && c.length > 10485760) return "text";
        // A MySQL row holds 65,535 bytes, and a character takes up to 4.
        if (my && c.length > 4194303) return "longtext";
        if (my && c.length > 16383) return "mediumtext";
        return "varchar(" + std::to_string(c.length) + ")";
    case ColumnType::Int: return generated && dialect == Dialect::Sqlite ? "integer" : "bigint";
    case ColumnType::Double: return pg ? "double precision" : "double";
    case ColumnType::Float: return pg ? "real" : "float";
    case ColumnType::Boolean: return "boolean";
    case ColumnType::Char: return "char(1)";
    case ColumnType::Date: return "date";
    case ColumnType::DateTime: return pg ? "timestamp(6)" : my ? "datetime(6)" : "timestamp";
    case ColumnType::Instant: return pg ? "timestamp(6) with time zone" : my ? "datetime(6)" : "timestamp";
    case ColumnType::UUID: return pg ? "uuid" : "char(36)";
    case ColumnType::Json: return pg ? "jsonb" : my ? "json" : "text";
    }
    return "";
}

class Schema {
public:
    using Listener = std::function<void(const std::string &)>;

    // `changed` is told what was created, and `sql` each statement before it runs.
    Schema(Connection &db, Listener changed, Listener sql)
        : db_(db), changed_(std::move(changed)), sql_(std::move(sql)), kind_(dialect_of(db)) {}

    // Creates the tables that don't exist, and adds columns that tables lack.
    void update(const std::vector<TableDef> &tables) {
        for (const TableDef &t : tables) {
            std::vector<std::string> have = columns_of(t);
            if (have.empty()) {
                run(create_table(t));
                changed_(std::string("Created table '") + t.name + "' for entity '" + t.entity + "'");
                continue;
            }
            for (const ColumnDef &c : t.columns) {
                if (contains(have, c.name)) continue;
                if (c.id) {
                    throw SQLException(std::string("Table '") + t.name + "' exists, but has no column '" + c.name +
                                           "' for the @Id of entity '" + t.entity + "'",
                                       "42703");
                }
                bool inline_key = has_foreign_key(c) && kind_ != Dialect::Mysql; // which ignores it
                run("alter table " + quote(t.name) + " add column " + quote(c.name) + " " + type_of(c) +
                    (c.nullable ? "" : " not null") + (inline_key ? references(c) : ""));
                if (has_foreign_key(c) && !inline_key) {
                    run("alter table " + quote(t.name) + " add foreign key (" + quote(c.name) + ")" + references(c));
                }
                if (c.unique) { // SQLite can't add a column that is unique
                    run("create unique index " + quote(std::string("uk_") + t.name + "_" + c.name) + " on " +
                        quote(t.name) + " (" + quote(c.name) + ")");
                }
                changed_(std::string("Added column '") + c.name + "' to table '" + t.name + "'");
            }
        }
    }

    // Throws unless every table and column exists. Types aren't compared.
    void validate(const std::vector<TableDef> &tables) {
        for (const TableDef &t : tables) {
            std::vector<std::string> have = columns_of(t);
            if (have.empty()) {
                throw SQLException(std::string("Schema validation: missing table [") + t.name + "]", "42P01");
            }
            for (const ColumnDef &c : t.columns) {
                if (contains(have, c.name)) continue;
                throw SQLException(std::string("Schema validation: missing column [") + c.name + "] in table [" +
                                       t.name + "]",
                                   "42703");
            }
        }
    }

private:
    std::string quote(const std::string &name) const { return quote_name(kind_, name); }

    std::string create_table(const TableDef &t) const {
        std::string sql = "create table if not exists " + quote(t.name) + " (", key, foreign;
        for (const ColumnDef &c : t.columns) {
            sql += quote(c.name) + " " + type_of(c);
            if (c.generated) {
                // In SQLite an "integer" primary key numbers itself.
                sql += kind_ == Dialect::Postgres ? " generated by default as identity"
                       : kind_ == Dialect::Mysql  ? " not null auto_increment"
                                               : "";
            } else if (!c.nullable) {
                sql += " not null";
            }
            if (c.unique && !c.id) sql += " unique";
            sql += ", ";
            if (c.id) key += (key.empty() ? "" : ", ") + quote(c.name);
            if (has_foreign_key(c)) foreign += "foreign key (" + quote(c.name) + ")" + references(c) + ", ";
        }
        if (!key.empty()) sql += "primary key (" + key + "), "; // a List's join table has none
        sql += foreign;
        sql.resize(sql.size() - 2);
        return sql + ")" + (kind_ == Dialect::Mysql ? " engine=InnoDB" : "");
    }

    std::string type_of(const ColumnDef &c) const { return column_type(kind_, c, c.generated); }

    // Ids of entities that are in a table per class can't be checked.
    static bool has_foreign_key(const ColumnDef &c) {
        if (!c.refers) return false;
        const TableDef &t = c.refers();
        return t.strategy != Strategy::TablePerClass || (t.family.size() == 1 && !t.is_abstract);
    }
    std::string references(const ColumnDef &c) const {
        const TableDef &t = c.refers();
        return " references " + quote(t.name) + " (" + quote(t.id().name) + ")";
    }

    // The columns of the entity's table; none if there is no such table.
    std::vector<std::string> columns_of(const TableDef &t) {
        std::string sql =
            kind_ == Dialect::Sqlite
                ? "select name from pragma_table_info(?)"
                : std::string("select column_name from information_schema.columns where table_schema = ") +
                      (kind_ == Dialect::Postgres ? "current_schema()" : "database()") + " and table_name = ?";
        std::vector<std::string> names;
        for (const Row &r : db_.execute(sql, {SqlValue::of_text(t.name)}).rows) names.push_back(r.at(0).as_text());
        return names;
    }

    // PostgreSQL's quoted names are case-sensitive; the others' columns never are.
    bool contains(const std::vector<std::string> &names, const std::string &name) const {
        for (const std::string &n : names) {
            if (kind_ == Dialect::Postgres ? n == name : Result::equals_ignore_case(n, name)) return true;
        }
        return false;
    }

    void run(const std::string &sql) {
        sql_(sql);
        try {
            db_.execute(sql);
        } catch (const SQLException &e) {
            throw SQLException("Error executing DDL \"" + sql + "\": " + e.getMessage(), e.getSQLState(),
                               e.getErrorCode());
        }
    }

    Connection &db_;
    Listener changed_, sql_;
    Dialect kind_;
};

} // namespace data
} // namespace coil
