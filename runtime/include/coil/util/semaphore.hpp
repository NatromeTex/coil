// coil.util.concurrent: Semaphore and Permit. Included by <coil/runtime.hpp>.
//
// Both are handles: copies are the same semaphore or permit. A Semaphore locks
// itself, so a component that holds one does not lock for calls on it.
//
// Coil has no `finally`, so a permit can also be taken as a Permit, which
// try-with-resources gives back.
#pragma once

#include <coil/io/io.hpp>

#include <chrono>
#include <condition_variable>
#include <deque>

namespace coil {
namespace util {
namespace concurrent {

namespace detail {

struct SemaphoreState {
    Object object; // one identity for all the copies
    std::mutex m;
    std::condition_variable freed;
    Int permits = 0;
    bool fair = false;
    std::deque<std::uint64_t> queue; // who waits, first come first
    std::uint64_t tickets = 0;

    static void check(Int n) {
        if (n < 0) throw Panic("IllegalArgumentException: permits must not be negative");
    }
    // Takes `n` permits, waiting until `until` (null: for ever). A fair one
    // serves those that wait in the order they came.
    bool acquire(Int n, const std::chrono::steady_clock::time_point *until) {
        std::unique_lock<std::mutex> lk(m);
        if (permits >= n && (!fair || queue.empty())) {
            permits -= n;
            return true;
        }
        std::uint64_t mine = ++tickets;
        queue.push_back(mine);
        auto ready = [&] { return permits >= n && (!fair || queue.front() == mine); };
        bool got = true;
        if (until) got = freed.wait_until(lk, *until, ready);
        else freed.wait(lk, ready);
        queue.erase(std::find(queue.begin(), queue.end(), mine));
        if (got) permits -= n;
        freed.notify_all(); // the next in line, or what is left for another
        return got;
    }
    // Takes them if they are there now, even before those that wait.
    bool try_acquire(Int n) {
        std::lock_guard<std::mutex> lk(m);
        if (permits < n) return false;
        permits -= n;
        return true;
    }
    void release(Int n) {
        std::lock_guard<std::mutex> lk(m);
        Int sum;
        if (__builtin_add_overflow(permits, n, &sum)) throw Panic("Error: Maximum permit count exceeded");
        permits = sum;
        freed.notify_all();
    }
};

inline std::chrono::steady_clock::time_point deadline(const Nullable<util::Duration> &timeout) {
    util::Duration d = rt::need(timeout, "tryAcquire() duration is null");
    Int seconds = d.getSeconds().get("getSeconds()");
    Int ms = seconds < 0 ? 0 : seconds > 1000000000 ? Int(1000000000000) : d.toMillis().get("toMillis()");
    return std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
}

} // namespace detail

// What acquirePermit() gives: close() releases the permit, once.
class Permit : public io::Handle {
public:
    static constexpr bool coil_handle = true;
    static constexpr const char *coil_qualified = "coil.util.concurrent.Permit";
    Permit() = default;
    explicit Permit(std::shared_ptr<detail::SemaphoreState> s) : Handle(std::make_shared<State>(std::move(s))) {}

    void close() override {
        std::lock_guard<std::recursive_mutex> lk(state_->m);
        if (state_->closed) return;
        state_->closed = true;
        static_cast<State &>(*state_).semaphore->release(1);
    }

    Permit *coil_clone() const override { return new Permit(*this); }
    const char *coil_class_name() const override { return coil_qualified; }
    bool coil_eq(const Permit &o) const { return state_ == o.state_; }
    Nullable<Boolean> equals(const Nullable<Permit> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

private:
    struct State : io::HandleState {
        std::shared_ptr<detail::SemaphoreState> semaphore;
        explicit State(std::shared_ptr<detail::SemaphoreState> s) : semaphore(std::move(s)) {}
    };
};

// java.util.concurrent.Semaphore.
class Semaphore : public Object {
public:
    static constexpr bool coil_handle = true;
    static constexpr const char *coil_qualified = "coil.util.concurrent.Semaphore";
    Semaphore() = default;
    explicit Semaphore(const Nullable<Int> &permits) : Semaphore(permits, false) {}
    Semaphore(const Nullable<Int> &permits, const Nullable<Boolean> &fair)
        : s_(std::make_shared<detail::SemaphoreState>()) {
        s_->permits = rt::need(permits, "Semaphore() argument is null");
        s_->fair = rt::need(fair, "Semaphore() argument is null");
    }

    void acquire() { s_->acquire(1, nullptr); }
    void acquire(const Nullable<Int> &permits) { s_->acquire(count(permits), nullptr); }
    Nullable<Boolean> tryAcquire() { return s_->try_acquire(1); }
    Nullable<Boolean> tryAcquire(const Nullable<Int> &permits) { return s_->try_acquire(count(permits)); }
    Nullable<Boolean> tryAcquire(const Nullable<util::Duration> &timeout) {
        auto until = detail::deadline(timeout);
        return s_->acquire(1, &until);
    }
    void release() { s_->release(1); }
    void release(const Nullable<Int> &permits) { s_->release(count(permits)); }

    Nullable<Permit> acquirePermit() {
        s_->acquire(1, nullptr);
        return Permit(s_);
    }
    Nullable<Permit> tryAcquirePermit() {
        if (!s_->try_acquire(1)) return {};
        return Permit(s_);
    }
    Nullable<Permit> tryAcquirePermit(const Nullable<util::Duration> &timeout) {
        auto until = detail::deadline(timeout);
        if (!s_->acquire(1, &until)) return {};
        return Permit(s_);
    }

    Nullable<Int> availablePermits() const {
        std::lock_guard<std::mutex> lk(s_->m);
        return s_->permits;
    }
    Nullable<Int> getQueueLength() const {
        std::lock_guard<std::mutex> lk(s_->m);
        return static_cast<Int>(s_->queue.size());
    }
    Nullable<Boolean> hasQueuedThreads() const { return getQueueLength().get("getQueueLength()") > 0; }
    Nullable<Boolean> isFair() const { return s_->fair; }

    String coil_str() const {
        return String(coil_qualified) + "@" + rt::hex(coil_hash()) + "[Permits = " +
               rt::str(availablePermits().get("availablePermits()")) + "]";
    }
    bool coil_eq(const Semaphore &o) const { return s_ == o.s_; }
    Int coil_hash() const { return static_cast<Int>(static_cast<std::uint32_t>(s_->object.identity() * 0x9E3779B9u)); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<Semaphore> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

private:
    static Int count(const Nullable<Int> &permits) {
        Int n = rt::need(permits, "permits is null");
        detail::SemaphoreState::check(n);
        return n;
    }

    std::shared_ptr<detail::SemaphoreState> s_;
};

} // namespace concurrent
} // namespace util
} // namespace coil
