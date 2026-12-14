// BurnBabyBurn: the connection pool of an application's database, after
// HikariCP, which Spring Boot uses.
//
// A thread first reserves one of maximum_size places, then takes a connection
// if it needs one. Connections are opened when no idle one is left.
#pragma once

#include <coil/data/driver.hpp>
#include <coil/data/schema.hpp>
#include <coil/runtime.hpp>

#include <chrono>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace coil {
namespace data {

// "Type: message", which a catch turns into an object of that class.
inline Panic fail(const char *type, const std::string &message) { return Panic(std::string(type) + ": " + message); }

struct PoolSettings {
    std::string name = "BurnBabyBurn";
    std::size_t maximum_size = 10; // SQLite: always 1
    std::chrono::milliseconds connection_timeout{30000};
    std::chrono::milliseconds max_lifetime{1800000}; // 0: no limit
};

// A connection that a thread has from the pool.
struct Lease {
    std::unique_ptr<Connection> connection;
    std::chrono::steady_clock::time_point opened{}, used{};
};

class BurnBabyBurn {
public:
    using Open = std::function<std::unique_ptr<Connection>()>;

    // Opens the first connection, whose SQLExceptions are the caller's.
    BurnBabyBurn(Open open, PoolSettings settings) : open_(std::move(open)), settings_(std::move(settings)) {
        Lease first = connect();
        dialect_ = dialect_of(*first.connection);
        // Every connection to ":memory:" would be another database, and SQLite
        // lets one connection write at a time anyway.
        if (dialect_ == Dialect::Sqlite || settings_.maximum_size < 1) settings_.maximum_size = 1;
        idle_.push_back(std::move(first));
    }
    BurnBabyBurn(const BurnBabyBurn &) = delete;
    BurnBabyBurn &operator=(const BurnBabyBurn &) = delete;

    Dialect dialect() const { return dialect_; }
    const std::string &name() const { return settings_.name; }

    void reserve() {
        std::unique_lock<std::mutex> lk(m_);
        waiting_++;
        bool free = cv_.wait_for(lk, settings_.connection_timeout,
                                 [this] { return closed_ || reserved_ < settings_.maximum_size; });
        waiting_--;
        if (closed_) throw fail("IllegalStateException", "The application's database connection has been closed");
        if (!free) {
            throw unavailable(settings_.name + " - Connection is not available, request timed out after " +
                              std::to_string(settings_.connection_timeout.count()) + "ms (active=" +
                              std::to_string(reserved_) + ", waiting=" + std::to_string(waiting_) + ")");
        }
        reserved_++;
    }
    void unreserve() noexcept {
        {
            std::lock_guard<std::mutex> lk(m_);
            reserved_--;
        }
        cv_.notify_one();
    }

    // For a thread with a place: the connection that was used last, or a new one.
    Lease take() {
        for (;;) {
            Lease l;
            {
                std::lock_guard<std::mutex> lk(m_);
                if (idle_.empty()) break;
                l = std::move(idle_.back());
                idle_.pop_back();
            }
            if (!expired(l) && usable(l)) return l;
        }
        try {
            return connect();
        } catch (const SQLException &e) {
            throw unavailable(e.getMessage());
        }
    }
    void give(Lease l) noexcept {
        if (!l.connection || l.connection->is_closed()) return;
        try {
            std::lock_guard<std::mutex> lk(m_);
            if (!closed_ && !expired(l)) idle_.push_back(std::move(l));
        } catch (...) { // no memory: the connection is closed instead
        }
    }

    // Servers close connections that aren't used for long, and may restart.
    bool usable(Lease &l) const {
        if (!l.connection) return false;
        if (dialect_ == Dialect::Sqlite) return true;
        if (l.connection->is_closed()) return false;
        if (Clock::now() - l.used < std::chrono::milliseconds(500)) return true; // as HikariCP
        if (!l.connection->is_valid()) return false;
        l.used = Clock::now();
        return true;
    }

    // Connections in use are closed when they come back.
    void close() {
        std::vector<Lease> idle;
        {
            std::lock_guard<std::mutex> lk(m_);
            closed_ = true;
            idle.swap(idle_);
        }
        cv_.notify_all();
        for (Lease &l : idle) l.connection->close();
    }

private:
    using Clock = std::chrono::steady_clock;

    static Panic unavailable(const std::string &why) {
        return fail("DataAccessResourceFailureException", "Unable to acquire JDBC Connection [" + why + "]");
    }
    Lease connect() const {
        Lease l;
        l.connection = open_();
        l.opened = l.used = Clock::now();
        return l;
    }
    bool expired(const Lease &l) const {
        return dialect_ != Dialect::Sqlite && settings_.max_lifetime.count() > 0 &&
               Clock::now() - l.opened >= settings_.max_lifetime;
    }

    Open open_;
    PoolSettings settings_;
    Dialect dialect_ = Dialect::Sqlite;
    std::mutex m_;
    std::condition_variable cv_;
    std::vector<Lease> idle_; // the one used last is at the end
    std::size_t reserved_ = 0, waiting_ = 0;
    bool closed_ = false;
};

} // namespace data
} // namespace coil
