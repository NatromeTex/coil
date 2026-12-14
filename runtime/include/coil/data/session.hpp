// An application's database: its connection pool, transactions, and errors as
// Spring's exceptions (org.springframework.dao).
//
// A thread that works with the database has a session, with the connection it
// uses until it is done. So a transaction is its thread's own.
#pragma once

#include <coil/data/pool.hpp>
#include <coil/data/schema.hpp>
#include <coil/lang/monitor.hpp>

#include <functional>
#include <map>

namespace coil {
namespace data {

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

class Database : public rt::Resource {
public:
    using Listener = std::function<void(const std::string &)>;

    // `open` connects. `sql` is told each statement before it runs.
    Database(BurnBabyBurn::Open open, Listener sql, PoolSettings settings = {})
        : pool_(std::move(open), std::move(settings)), sql_(std::move(sql)) {}

    Dialect dialect() const { return pool_.dialect(); }
    std::string quote(const std::string &name) const { return quote_name(dialect(), name); }
    BurnBabyBurn &pool() { return pool_; }

    // When the application closes. Copies of its components may live on.
    void close() { pool_.close(); }

    // A reserved place in the pool keeps the thread's connection, if it needs
    // one, until the last of its reservations ends.
    void reserve() override {
        Session &s = sessions()[this];
        if (s.reservations == 0) {
            try {
                pool_.reserve();
            } catch (...) {
                sessions().erase(this);
                throw;
            }
        }
        s.reservations++;
    }
    void unreserve() noexcept override {
        auto it = sessions().find(this);
        if (--it->second.reservations > 0) return;
        pool_.give(std::move(it->second.lease));
        sessions().erase(it);
        pool_.unreserve();
    }

    Result run(const std::string &sql, const std::vector<SqlValue> &params = {}) {
        Reservation r(*this);
        Session &s = session();
        if (!s.active) connect(s);
        sql_(sql);
        try {
            Result result = s.lease.connection->execute(sql, params);
            s.lease.used = std::chrono::steady_clock::now();
            return result;
        } catch (const SQLException &e) {
            s.rollback_only = s.active; // as Spring's repositories do, also when the caller goes on
            bool lost = e.getSQLState().compare(0, 2, "08") == 0 || e.getSQLState().compare(0, 4, "57P0") == 0;
            if (lost && dialect() != Dialect::Sqlite) s.lease.connection->close();
            throw translate(e, sql);
        }
    }

    // Calls f with a connection, whose SQLExceptions are the caller's.
    template <class F>
    void with_connection(F &&f) {
        Reservation r(*this);
        connect(session());
        f(*session().lease.connection);
    }

private:
    friend class Transaction;

    struct Session {
        int reservations = 0;
        Lease lease;
        bool active = false, rollback_only = false;
    };
    class Reservation {
    public:
        explicit Reservation(Database &db) : db_(db) { db_.reserve(); }
        ~Reservation() { db_.unreserve(); }
        Reservation(const Reservation &) = delete;
        Reservation &operator=(const Reservation &) = delete;

    private:
        Database &db_;
    };

    // The calling thread's sessions: a program can have several databases.
    static std::map<const Database *, Session> &sessions() {
        static thread_local std::map<const Database *, Session> all;
        return all;
    }
    Session &session() const { return sessions()[this]; }

    void connect(Session &s) {
        if (pool_.usable(s.lease)) return;
        s.lease = Lease();
        s.lease = pool_.take();
    }

    void begin(Session &s) {
        connect(s);
        command([&] { s.lease.connection->begin(); });
        s.active = true;
        s.rollback_only = false;
    }
    void commit(Session &s) {
        if (s.rollback_only) {
            rollback(s);
            throw fail("UnexpectedRollbackException",
                       "Transaction silently rolled back because it has been marked as rollback-only");
        }
        try {
            command([&] { s.lease.connection->commit(); });
        } catch (...) {
            rollback(s);
            throw;
        }
        s.active = false;
    }
    void rollback(Session &s) noexcept {
        s.active = false;
        Connection &c = *s.lease.connection;
        try {
            // The database may have ended it already, as SQLite does when the disk is full.
            if (!c.is_closed() && c.in_transaction()) c.rollback();
        } catch (...) {
            try {
                if (dialect() != Dialect::Sqlite) c.close(); // the next statement connects again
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

    BurnBabyBurn pool_;
    Listener sql_;
};

// Joins the thread's open transaction or starts one (Propagation.REQUIRED).
// Without commit() it is rolled back.
class Transaction {
public:
    explicit Transaction(Database &db) : db_(db), reservation_(db), outermost_(!db.session().active) {
        if (outermost_) db_.begin(db_.session());
    }
    Transaction(const Transaction &) = delete;
    Transaction &operator=(const Transaction &) = delete;
    ~Transaction() {
        if (done_) return;
        if (outermost_) db_.rollback(db_.session());
        else db_.session().rollback_only = true;
    }
    void commit() {
        done_ = true;
        if (outermost_) db_.commit(db_.session());
    }

private:
    Database &db_;
    Database::Reservation reservation_;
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
