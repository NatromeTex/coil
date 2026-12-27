// coil.util.concurrent.CompletableFuture: the result of an @Async method
// (<coil/boot/tasks.hpp>), or a value that is there already. Included by
// programs that name it.
#pragma once

#include <coil/runtime.hpp>

#include <chrono>
#include <condition_variable>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>

namespace coil {
namespace util {
namespace concurrent {

struct FutureState {
    std::mutex m;
    std::condition_variable cv;
    bool done = false;
    std::shared_ptr<const void> value; // a Nullable<T>; null: null
    std::exception_ptr error;
    rt::Strand *runner = nullptr;         // the thread computing it
    std::shared_ptr<FutureState> forward; // the future that the task returned
    std::function<void()> help;           // starts a task that still waits for a thread
    std::vector<std::function<void(FutureState &)>> callbacks;

    void complete(std::shared_ptr<const void> v, std::exception_ptr e) {
        std::vector<std::function<void(FutureState &)>> run;
        {
            std::lock_guard<std::mutex> lk(m);
            value = std::move(v);
            error = std::move(e);
            done = true;
            forward.reset();
            help = nullptr;
            run.swap(callbacks);
        }
        cv.notify_all();
        for (auto &f : run) f(*this);
    }
    void then(std::function<void(FutureState &)> f) {
        {
            std::lock_guard<std::mutex> lk(m);
            if (!done) {
                callbacks.push_back(std::move(f));
                return;
            }
        }
        f(*this);
    }
};

namespace detail {

// The completed state, or null after the deadline. While waiting, the thread
// that runs the task may use the monitors that this one holds.
inline std::shared_ptr<FutureState> await(std::shared_ptr<FutureState> s,
                                          const std::chrono::steady_clock::time_point *deadline) {
    rt::Lending lending;
    rt::Strand *lent = nullptr;
    for (;;) {
        std::unique_lock<std::mutex> lk(s->m);
        if (s->done) return s;
        if (s->forward) {
            std::shared_ptr<FutureState> next = s->forward;
            lk.unlock();
            s = std::move(next);
        } else if (s->help && lending.holds_any()) {
            // All the pool's threads may be waiting for what this one holds.
            std::function<void()> help;
            help.swap(s->help);
            lk.unlock();
            help();
        } else if (s->runner && s->runner != lent) {
            lent = s->runner;
            lk.unlock();
            lending.to(lent);
        } else if (!deadline) {
            s->cv.wait(lk);
        } else if (s->cv.wait_until(lk, *deadline) == std::cv_status::timeout && !s->done) {
            return nullptr;
        }
    }
}

// ExecutionException and CompletionException, whose cause the generated code
// sets from details().
struct Wrapped : Panic {
    Wrapped(const String &message, std::shared_ptr<const Any> cause) : Panic(message), cause_(std::move(cause)) {}
    const void *details() const override { return cause_.get(); }

private:
    std::shared_ptr<const Any> cause_;
};

[[noreturn]] inline void wrap(const char *type, const std::exception_ptr &error) {
    std::shared_ptr<const Any> cause;
    try {
        std::rethrow_exception(error);
    } catch (...) {
        rt::Caught caught;
        cause = std::make_shared<const Any>(caught.get<Any>().unchecked());
    }
    const String text = rt::Thrown(*cause).what();
    throw Wrapped(String(type) + ": " + text, cause);
}

} // namespace detail

// Copies are the same future.
template <class T>
class CompletableFuture : public Object {
public:
    static constexpr bool coil_handle = true;
    static constexpr const char *coil_qualified = "coil.util.concurrent.CompletableFuture";

    CompletableFuture() = default;
    explicit CompletableFuture(std::shared_ptr<FutureState> s) : s_(std::move(s)) {}

    static Nullable<CompletableFuture> completedFuture(const Nullable<T> &value) {
        auto s = std::make_shared<FutureState>();
        s->complete(std::make_shared<const Nullable<T>>(value), nullptr);
        return CompletableFuture(std::move(s));
    }

    Nullable<T> get() { return value(*detail::await(s_, nullptr), "ExecutionException"); }
    Nullable<T> get(const Nullable<util::Duration> &timeout) {
        const util::Duration d = rt::need(timeout, "timeout is null");
        const Int most = 1000000000; // 31 years
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(std::max(-most, std::min(d.secs(), most))) +
                              std::chrono::nanoseconds(d.nanos());
        const auto done = detail::await(s_, &deadline);
        if (!done) throw Panic("TimeoutException");
        return value(*done, "ExecutionException");
    }
    Nullable<T> join() { return value(*detail::await(s_, nullptr), "CompletionException"); }
    Nullable<Boolean> isDone() {
        std::lock_guard<std::mutex> lk(s_->m);
        return s_->done;
    }
    Nullable<Boolean> isCompletedExceptionally() {
        std::lock_guard<std::mutex> lk(s_->m);
        return s_->done && s_->error != nullptr;
    }
    // Runs on the thread that completes the future; at once if it is done.
    void thenAccept(const Nullable<util::function::Consumer<T>> &action) {
        rt::need(action, "action is null");
        s_->then([action](FutureState &s) {
            if (s.error) return;
            static const Logger log("coil.util.concurrent.CompletableFuture");
            try {
                Nullable<util::function::Consumer<T>> consumer = action;
                consumer.get("action").accept(s.value ? *static_cast<const Nullable<T> *>(s.value.get()) : Nullable<T>());
            } catch (const Panic &e) {
                log.error("Unexpected error occurred in thenAccept: {}", e.trace());
            } catch (const std::exception &e) {
                log.error("Unexpected error occurred in thenAccept: {}", String(e.what()));
            }
        });
    }

    // For a task that returned this future: `outer` completes with it.
    void coil_forward(const std::shared_ptr<FutureState> &outer) const {
        {
            std::lock_guard<std::mutex> lk(outer->m);
            outer->forward = s_;
        }
        outer->cv.notify_all();
        s_->then([outer](FutureState &s) { outer->complete(s.value, s.error); });
    }

    String coil_str() const { return "CompletableFuture"; }
    bool coil_eq(const CompletableFuture &o) const { return s_ == o.s_; }
    Int coil_hash() const { return static_cast<Int>(reinterpret_cast<std::uintptr_t>(s_.get()) >> 4); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<CompletableFuture> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

private:
    static Nullable<T> value(const FutureState &s, const char *wrapper) {
        if (s.error) detail::wrap(wrapper, s.error);
        return s.value ? *static_cast<const Nullable<T> *>(s.value.get()) : Nullable<T>();
    }
    std::shared_ptr<FutureState> s_;
};

} // namespace concurrent
} // namespace util
} // namespace coil
