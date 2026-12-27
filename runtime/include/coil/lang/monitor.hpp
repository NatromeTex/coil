// Monitors: what `synchronized` methods lock, and the methods of components
// that change their own fields. Requests, @Scheduled and @Async methods run on
// several threads and share the components.
//
// Components can't depend on each other in a circle, so threads take their
// monitors in the same order and never wait for each other. A connection of
// the database pool is one more thing to wait for: a component that can reach
// the database reserves one first (Resource).
//
// A thread that waits for a CompletableFuture lends its monitors to the thread
// that runs the task: the task may need one of them, and the lender can't use
// them until it stops waiting.
// Included by <coil/runtime.hpp>.
#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

namespace coil {
namespace rt {

// Something a thread reserves before it locks a monitor.
class Resource {
public:
    virtual ~Resource() = default;
    virtual void reserve() = 0;
    virtual void unreserve() noexcept = 0;
};

class Monitor;

// What monitors know of a thread. Never destroyed, as another thread may still
// look at it: a thread that ends leaves it to the next one.
struct Strand {
    std::atomic<Strand *> lent_to{nullptr}; // while this thread waits for that one
    std::atomic<Strand *> lender{nullptr};  // who waits for this one
    std::vector<Monitor *> held;            // changed only by its thread
};

inline Strand &strand() {
    struct Spares {
        std::mutex m;
        std::vector<Strand *> items;
    };
    static Spares &spares = *new Spares;
    struct Own {
        Strand *s = nullptr;
        Own() {
            std::lock_guard<std::mutex> lk(spares.m);
            if (spares.items.empty()) return;
            s = spares.items.back();
            spares.items.pop_back();
        }
        ~Own() {
            if (!s) return;
            std::lock_guard<std::mutex> lk(spares.m);
            spares.items.push_back(s);
        }
    };
    thread_local Own own;
    if (!own.s) own.s = new Strand;
    return *own.s;
}

// A member of an object: each copy of the object has its own. Reentrant.
class Monitor {
public:
    Monitor() = default;
    Monitor(const Monitor &o) : resource(o.resource) {}
    Monitor &operator=(const Monitor &o) {
        resource = o.resource;
        return *this;
    }

    std::shared_ptr<Resource> resource; // set when the component is created

private:
    friend class Locked;
    friend class Lending;

    static bool lent(const Strand *from, const Strand *to) {
        // Bounded: tasks that wait for each other form a circle.
        for (int i = 0; from && i < 64; i++) {
            from = from->lent_to.load();
            if (from == to) return true;
        }
        return false;
    }
    void lock() {
        Strand &me = strand();
        std::unique_lock<std::mutex> lk(m_);
        if (owner_ == &me) {
            count_++;
            return;
        }
        while (owner_ && !lent(owner_, &me)) {
            // Looks again by itself, as `lender` is only the last of several
            // threads that wait for one task: the others' monitors aren't told.
            waiting_++;
            cv_.wait_for(lk, std::chrono::milliseconds(50));
            waiting_--;
        }
        if (owner_) borrowed_.emplace_back(owner_, count_);
        owner_ = &me;
        count_ = 1;
        me.held.push_back(this);
    }
    void unlock() {
        Strand &me = strand();
        std::lock_guard<std::mutex> lk(m_);
        if (--count_) return;
        for (std::size_t i = me.held.size(); i-- > 0;) {
            if (me.held[i] != this) continue;
            me.held.erase(me.held.begin() + static_cast<std::ptrdiff_t>(i));
            break;
        }
        if (borrowed_.empty()) {
            owner_ = nullptr;
            if (waiting_) cv_.notify_one();
        } else {
            owner_ = borrowed_.back().first;
            count_ = borrowed_.back().second;
            borrowed_.pop_back();
            cv_.notify_all();
        }
    }

    std::mutex m_;
    std::condition_variable cv_;
    Strand *owner_ = nullptr;
    unsigned count_ = 0, waiting_ = 0;
    std::vector<std::pair<Strand *, unsigned>> borrowed_; // owners that lent it
};

// Lends the calling thread's monitors, until it is destroyed: by then they are
// this thread's again.
class Lending {
public:
    Lending() : me_(strand()) {}
    Lending(const Lending &) = delete;
    Lending &operator=(const Lending &) = delete;
    ~Lending() {
        if (!to_) return;
        // After a timeout the task may still hold one of them and need another
        // to finish, so they stay lent until all of them are back.
        Strand *const other = to_;
        for (stop(); Monitor *m = taken(); stop()) {
            to(other);
            std::unique_lock<std::mutex> lk(m->m_);
            while (m->owner_ != &me_) {
                m->waiting_++;
                m->cv_.wait(lk);
                m->waiting_--;
            }
        }
    }
    bool holds_any() const { return !me_.held.empty(); }
    void to(Strand *other) {
        if (!other || other == to_ || other == &me_) return;
        if (me_.held.empty() && !me_.lender.load()) return; // nothing to lend, or to pass on
        stop();
        to_ = other;
        other->lender.store(&me_);
        me_.lent_to.store(other);
        // Those who wait for them look again.
        Strand *s = &me_;
        for (int i = 0; s && i < 64; i++, s = s->lender.load()) {
            for (Monitor *m : s->held) {
                std::lock_guard<std::mutex> lk(m->m_);
                m->cv_.notify_all();
            }
        }
    }

private:
    void stop() {
        if (!to_) return;
        me_.lent_to.store(nullptr);
        Strand *mine = &me_;
        to_->lender.compare_exchange_strong(mine, nullptr);
        to_ = nullptr;
    }
    // One of this thread's monitors that another still has.
    Monitor *taken() const {
        for (Monitor *m : me_.held) {
            std::lock_guard<std::mutex> lk(m->m_);
            if (m->owner_ != &me_) return m;
        }
        return nullptr;
    }
    Strand &me_;
    Strand *to_ = nullptr;
};

class Locked {
public:
    explicit Locked(Monitor &m) : m_(m), resource_(m.resource.get()) {
        if (resource_) resource_->reserve();
        m_.lock();
    }
    ~Locked() {
        m_.unlock();
        if (resource_) resource_->unreserve();
    }
    Locked(const Locked &) = delete;
    Locked &operator=(const Locked &) = delete;

private:
    Monitor &m_;
    Resource *resource_;
};

} // namespace rt
} // namespace coil
