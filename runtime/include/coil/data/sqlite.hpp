// coil.data's SQLite driver (sqlite-jdbc's behaviour), on the vendored
// amalgamation in runtime/vendor/sqlite3. Programs that include it link
// sqlite3.o; the coil driver compiles and caches that object.
//
// URLs: jdbc:sqlite:path/to/app.db, jdbc:sqlite::memory: (a private database
// per connection, gone when it closes), jdbc:sqlite:file:name?mode=memory&cache=shared.
#pragma once

#include <coil/data/driver.hpp>

#include "sqlite3.h"

namespace coil {
namespace data {

namespace detail {

// The symbolic name sqlite-jdbc puts in brackets: [SQLITE_CONSTRAINT_UNIQUE].
inline const char *sqlite_code_name(int code) {
    switch (code) {
    case SQLITE_ERROR: return "SQLITE_ERROR";
    case SQLITE_INTERNAL: return "SQLITE_INTERNAL";
    case SQLITE_PERM: return "SQLITE_PERM";
    case SQLITE_ABORT: return "SQLITE_ABORT";
    case SQLITE_BUSY: return "SQLITE_BUSY";
    case SQLITE_LOCKED: return "SQLITE_LOCKED";
    case SQLITE_NOMEM: return "SQLITE_NOMEM";
    case SQLITE_READONLY: return "SQLITE_READONLY";
    case SQLITE_INTERRUPT: return "SQLITE_INTERRUPT";
    case SQLITE_IOERR: return "SQLITE_IOERR";
    case SQLITE_CORRUPT: return "SQLITE_CORRUPT";
    case SQLITE_FULL: return "SQLITE_FULL";
    case SQLITE_CANTOPEN: return "SQLITE_CANTOPEN";
    case SQLITE_SCHEMA: return "SQLITE_SCHEMA";
    case SQLITE_TOOBIG: return "SQLITE_TOOBIG";
    case SQLITE_CONSTRAINT: return "SQLITE_CONSTRAINT";
    case SQLITE_CONSTRAINT_CHECK: return "SQLITE_CONSTRAINT_CHECK";
    case SQLITE_CONSTRAINT_FOREIGNKEY: return "SQLITE_CONSTRAINT_FOREIGNKEY";
    case SQLITE_CONSTRAINT_NOTNULL: return "SQLITE_CONSTRAINT_NOTNULL";
    case SQLITE_CONSTRAINT_PRIMARYKEY: return "SQLITE_CONSTRAINT_PRIMARYKEY";
    case SQLITE_CONSTRAINT_UNIQUE: return "SQLITE_CONSTRAINT_UNIQUE";
    case SQLITE_MISMATCH: return "SQLITE_MISMATCH";
    case SQLITE_MISUSE: return "SQLITE_MISUSE";
    case SQLITE_RANGE: return "SQLITE_RANGE";
    case SQLITE_NOTADB: return "SQLITE_NOTADB";
    default: break;
    }
    switch (code & 0xff) {
    case SQLITE_IOERR: return "SQLITE_IOERR";
    case SQLITE_CONSTRAINT: return "SQLITE_CONSTRAINT";
    case SQLITE_BUSY: return "SQLITE_BUSY";
    case SQLITE_READONLY: return "SQLITE_READONLY";
    case SQLITE_CANTOPEN: return "SQLITE_CANTOPEN";
    default: return "SQLITE_ERROR";
    }
}

// SQLite has no SQLStates; constraint failures get the standard class 23 ones
// so that callers (Spring's exception translation, later) can tell them apart.
inline const char *sqlite_state(int code) {
    switch (code) {
    case SQLITE_CONSTRAINT_UNIQUE:
    case SQLITE_CONSTRAINT_PRIMARYKEY: return "23505";
    case SQLITE_CONSTRAINT_NOTNULL: return "23502";
    case SQLITE_CONSTRAINT_FOREIGNKEY: return "23503";
    case SQLITE_CONSTRAINT_CHECK: return "23514";
    default: break;
    }
    switch (code & 0xff) {
    case SQLITE_CONSTRAINT: return "23000";
    case SQLITE_CANTOPEN:
    case SQLITE_NOTADB: return "08001";
    case SQLITE_BUSY:
    case SQLITE_LOCKED: return "40001";
    default: return "HY000";
    }
}

} // namespace detail

class SqliteConnection : public Connection {
public:
    explicit SqliteConnection(const DataSourceUrl &url) {
        int flags = SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_URI | SQLITE_OPEN_NOMUTEX;
        int rc = sqlite3_open_v2(url.database.c_str(), &db_, flags, nullptr);
        if (rc != SQLITE_OK) {
            std::string msg = db_ ? sqlite3_errmsg(db_) : sqlite3_errstr(rc);
            sqlite3_close(db_);
            db_ = nullptr;
            throw SQLException(std::string("[") + detail::sqlite_code_name(rc) + "] " + msg + " (" + url.database + ")",
                               detail::sqlite_state(rc), rc);
        }
        sqlite3_extended_result_codes(db_, 1);
        sqlite3_busy_timeout(db_, 3000); // sqlite-jdbc's default busy_timeout
    }
    ~SqliteConnection() override { close(); }

    Result execute(const std::string &sql, const std::vector<SqlValue> &params = {}) override {
        check_open();
        Result result;
        const char *p = sql.c_str(), *end = p + sql.size();
        std::size_t param_base = 0;
        std::size_t total_params = 0;
        bool any = false;
        while (p < end) {
            sqlite3_stmt *st = nullptr;
            const char *tail = nullptr;
            int rc = sqlite3_prepare_v2(db_, p, static_cast<int>(end - p), &st, &tail);
            if (rc != SQLITE_OK) fail(rc);
            p = tail;
            if (!st) continue; // whitespace or a comment
            any = true;
            Stmt guard{st};
            int n = sqlite3_bind_parameter_count(st);
            total_params += static_cast<std::size_t>(n);
            if (total_params > params.size()) {
                std::size_t c = count_all(sql);
                check_param_count(c > params.size() ? c : total_params, params.size());
            }
            for (int i = 0; i < n; ++i) bind(st, i + 1, params[param_base + static_cast<std::size_t>(i)]);
            param_base += static_cast<std::size_t>(n);
            result = step_all(st);
        }
        if (total_params != params.size()) check_param_count(total_params, params.size());
        if (!any) result.update_count = 0;
        return result;
    }

    void begin() override { execute("BEGIN"); }
    bool in_transaction() const override { return db_ && !sqlite3_get_autocommit(db_); }
    bool is_valid() override { return db_ != nullptr; }
    void close() override {
        if (db_) sqlite3_close_v2(db_);
        db_ = nullptr;
    }
    bool is_closed() const override { return db_ == nullptr; }
    std::string product_name() const override { return "SQLite"; }
    std::string product_version() const override { return sqlite3_libversion(); }

private:
    struct Stmt {
        sqlite3_stmt *st;
        ~Stmt() { sqlite3_finalize(st); }
    };

    void check_open() const {
        if (!db_) throw SQLException("The connection is closed", "08003");
    }

    [[noreturn]] void fail(int rc) {
        int ext = sqlite3_extended_errcode(db_);
        if ((ext & 0xff) != (rc & 0xff)) ext = rc;
        throw SQLException(std::string("[") + detail::sqlite_code_name(ext) + "] " + sqlite3_errmsg(db_),
                           detail::sqlite_state(ext), ext);
    }

    std::size_t count_all(const std::string &sql) const {
        return find_placeholders(sql, false, false).size();
    }

    void bind(sqlite3_stmt *st, int i, const SqlValue &v) {
        int rc = SQLITE_OK;
        switch (v.kind()) {
        case SqlValue::Kind::Null: rc = sqlite3_bind_null(st, i); break;
        case SqlValue::Kind::Int: rc = sqlite3_bind_int64(st, i, v.as_int()); break;
        case SqlValue::Kind::Bool: rc = sqlite3_bind_int(st, i, v.as_bool() ? 1 : 0); break;
        case SqlValue::Kind::Double: rc = sqlite3_bind_double(st, i, v.as_double()); break;
        case SqlValue::Kind::Text:
            rc = sqlite3_bind_text64(st, i, v.raw().data(), v.raw().size(), SQLITE_TRANSIENT, SQLITE_UTF8);
            break;
        case SqlValue::Kind::Bytes:
            rc = sqlite3_bind_blob64(st, i, v.raw().data(), v.raw().size(), SQLITE_TRANSIENT);
            break;
        }
        if (rc != SQLITE_OK) fail(rc);
    }

    Result step_all(sqlite3_stmt *st) {
        Result r;
        int ncol = sqlite3_column_count(st);
        sqlite3_int64 rowid_before = sqlite3_last_insert_rowid(db_);
        sqlite3_int64 changes_before = sqlite3_total_changes64(db_);
        for (int i = 0; i < ncol; ++i) {
            const char *decl = sqlite3_column_decltype(st, i);
            r.columns.push_back({sqlite3_column_name(st, i), decl ? decl : ""});
        }
        for (;;) {
            int rc = sqlite3_step(st);
            if (rc == SQLITE_DONE) break;
            if (rc != SQLITE_ROW) fail(rc);
            Row row;
            row.reserve(static_cast<std::size_t>(ncol));
            for (int i = 0; i < ncol; ++i) row.push_back(column(st, i));
            r.rows.push_back(std::move(row));
        }
        // An expression column has no declared type: name it by the first value's storage class.
        for (int i = 0; i < ncol; ++i) {
            Column &c = r.columns[static_cast<std::size_t>(i)];
            if (!c.type_name.empty()) continue;
            c.type_name = "NULL";
            for (const Row &row : r.rows) {
                switch (row[static_cast<std::size_t>(i)].kind()) {
                case SqlValue::Kind::Int: c.type_name = "INTEGER"; break;
                case SqlValue::Kind::Double: c.type_name = "REAL"; break;
                case SqlValue::Kind::Text: c.type_name = "TEXT"; break;
                case SqlValue::Kind::Bytes: c.type_name = "BLOB"; break;
                default: continue;
                }
                break;
            }
        }
        if (ncol == 0) {
            r.update_count = sqlite3_stmt_readonly(st) ? 0 : sqlite3_total_changes64(db_) - changes_before;
            if (r.update_count > 0 && sqlite3_last_insert_rowid(db_) != rowid_before)
                r.generated_key = sqlite3_last_insert_rowid(db_);
        }
        return r;
    }

    static SqlValue column(sqlite3_stmt *st, int i) {
        switch (sqlite3_column_type(st, i)) {
        case SQLITE_INTEGER: return SqlValue::of_int(sqlite3_column_int64(st, i));
        case SQLITE_FLOAT: return SqlValue::of_double(sqlite3_column_double(st, i));
        case SQLITE_TEXT: {
            const unsigned char *t = sqlite3_column_text(st, i);
            return SqlValue::of_text(std::string(reinterpret_cast<const char *>(t),
                                                 static_cast<std::size_t>(sqlite3_column_bytes(st, i))));
        }
        case SQLITE_BLOB: {
            const void *b = sqlite3_column_blob(st, i);
            int n = sqlite3_column_bytes(st, i);
            return SqlValue::of_bytes(n ? std::string(static_cast<const char *>(b), static_cast<std::size_t>(n))
                                        : std::string());
        }
        default: return SqlValue();
        }
    }

    sqlite3 *db_ = nullptr;
};

} // namespace data
} // namespace coil
