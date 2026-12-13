// An application's database: its connection, transactions, and errors as
// Spring's exceptions (org.springframework.dao). An application handles one
// request at a time, so it has one connection, and a transaction is the
// application's own.
#pragma once

#include <coil/data/data.hpp>
#include <coil/data/schema.hpp>

#include <chrono>
#include <functional>

namespace coil {
namespace data {

// "Type: message", which a catch turns into an object of that class.
inline Panic fail(const char *type, const std::string &message) { return Panic(std::string(type) + ": " + message); }

// SQLExceptionSubclassTranslator / SQLStateSQLExceptionTranslator
inline Panic translate(const SQLException &e, const std::string &sql) {
    const std::string &state = e.getSQLState();
    std::string group = state.substr(0, 2);
    const char *type = "DataAccessException";
    if (group == "23" || group == "22") type = "DataIntegrityViolationException";
    else if (group == "08" || state == "57P01") type = "DataAccessResourceFailureException";
    else if (group == "40" || state == "55P03" || e.getErrorCode() == 1205) type = "CannotAcquireLockException";
    else if (group == "42" || group == "07") type = "InvalidDataAccessResourceUsageException";
    return fail(type, "could not execute statement [" + e.getMessage() + "]" + (sql.empty() ? "" : " [" + sql + "]"));
}

class Database {
public:
    using Open = std::function<std::unique_ptr<Connection>()>;
    using Listener = std::function<void(const std::string &)>;

    // `open` connects, also again after the server closed the connection.
    // `sql` is told each statement before it runs.
    Database(Open open, Listener sql) : open_(std::move(open)), sql_(std::move(sql)) {
        connection_ = open_();
        dialect_ = dialect_of(*connection_);
        used_ = Clock::now();
    }

    Connection &connection() { return *connection_; }
    Dialect dialect() const { return dialect_; }
    std::string quote(const std::string &name) const { return quote_name(dialect_, name); }

    // When the application closes. Copies of its components may live on.
    void close() {
        if (connection_) connection_->close();
        closed_ = true;
    }

    Result run(const std::string &sql, const std::vector<SqlValue> &params = {}) {
        if (!active_) connect();
        sql_(sql);
        try {
            Result r = connection_->execute(sql, params);
            used_ = Clock::now();
            return r;
        } catch (const SQLException &e) {
            rollback_only_ = active_; // as Spring's repositories do, also when the caller goes on
            bool lost = e.getSQLState().compare(0, 2, "08") == 0 || e.getSQLState().compare(0, 4, "57P0") == 0;
            if (lost && dialect_ != Dialect::Sqlite) connection_->close();
            throw translate(e, sql);
        }
    }

private:
    friend class Transaction;
    using Clock = std::chrono::steady_clock;

    // Servers close connections that aren't used for long, and may restart.
    void connect() {
        if (closed_) throw fail("IllegalStateException", "The application's database connection has been closed");
        if (dialect_ == Dialect::Sqlite) return;
        if (!connection_->is_closed() && Clock::now() - used_ < std::chrono::milliseconds(500)) return; // as HikariCP
        if (!connection_->is_valid()) {
            try {
                connection_ = open_();
            } catch (const SQLException &e) {
                throw fail("DataAccessResourceFailureException", "Unable to acquire JDBC Connection [" + e.getMessage() + "]");
            }
        }
        used_ = Clock::now();
    }

    void begin() {
        connect();
        command([this] { connection_->begin(); });
        active_ = true;
        rollback_only_ = false;
    }
    void commit() {
        if (rollback_only_) {
            rollback();
            throw fail("UnexpectedRollbackException",
                       "Transaction silently rolled back because it has been marked as rollback-only");
        }
        try {
            command([this] { connection_->commit(); });
        } catch (...) {
            rollback();
            throw;
        }
        active_ = false;
    }
    void rollback() noexcept {
        active_ = false;
        try {
            // The database may have ended it already, as SQLite does when the disk is full.
            if (!connection_->is_closed() && connection_->in_transaction()) connection_->rollback();
        } catch (...) {
            try {
                if (dialect_ != Dialect::Sqlite) connection_->close(); // the next statement connects again
            } catch (...) {
            }
        }
    }
    template <class F>
    void command(F &&f) {
        try {
            f();
        } catch (const SQLException &e) {
            throw translate(e, "");
        }
    }

    Open open_;
    Listener sql_;
    std::unique_ptr<Connection> connection_;
    Dialect dialect_ = Dialect::Sqlite;
    Clock::time_point used_;
    bool active_ = false, rollback_only_ = false, closed_ = false;
};

// Joins the open transaction or starts one (Propagation.REQUIRED). Without
// commit() it is rolled back.
class Transaction {
public:
    explicit Transaction(Database &db) : db_(db), outermost_(!db.active_) {
        if (outermost_) db_.begin();
    }
    Transaction(const Transaction &) = delete;
    Transaction &operator=(const Transaction &) = delete;
    ~Transaction() {
        if (done_) return;
        if (outermost_) db_.rollback();
        else db_.rollback_only_ = true;
    }
    void commit() {
        done_ = true;
        if (outermost_) db_.commit();
    }

private:
    Database &db_;
    bool outermost_, done_ = false;
};

// A @Transactional method. `keeps` tells the checked exceptions, which don't
// roll back (NULL: the method throws none). An object that the program made
// itself has no database, and its methods just run, as in Spring.
template <class F>
auto transactional(const std::shared_ptr<Database> &db, bool (*keeps)(const ObjView &), F &&body) -> decltype(body()) {
    if (!db) return body();
    Transaction tx(*db);
    std::exception_ptr checked;
    try {
        if constexpr (std::is_void_v<decltype(body())>) {
            body();
            tx.commit();
            return;
        } else {
            auto result = body();
            tx.commit();
            return result;
        }
    } catch (const rt::Thrown &t) {
        if (!keeps || !keeps(t.value()->view())) throw;
        checked = std::current_exception();
    }
    tx.commit();
    std::rethrow_exception(checked);
}

} // namespace data
} // namespace coil
