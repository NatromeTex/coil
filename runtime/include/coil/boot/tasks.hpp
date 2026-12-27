// @Async: the threads that run it (Spring Boot's applicationTaskExecutor), and
// coil.boot.TaskScheduler with CronTrigger, over the timers of
// <coil/boot/scheduling.hpp>. Included by programs that use them.
#pragma once

#include <coil/util/concurrent.hpp>

#include <deque>
#include <limits>

#ifndef _WIN32
#include <signal.h>
#endif

namespace coil {
namespace boot {
namespace detail {

[[noreturn]] inline void rejected(const String &why) { throw Panic("TaskRejectedException: " + why); }

// Threads made on demand, up to `max`; the queue is unlimited unless
// `capacity` says otherwise.
class TaskExecutor : public std::enable_shared_from_this<TaskExecutor> {
public:
    TaskExecutor(std::size_t max, std::size_t capacity) : max_(max), capacity_(capacity) {}

    // `state` is the future of the task, or null.
    void submit(const std::shared_ptr<util::concurrent::FutureState> &state, std::function<void()> run) {
        auto job = std::make_shared<Job>(Job{state, std::move(run)});
        std::lock_guard<std::mutex> lk(m_);
        if (closed_) rejected("the executor does not accept tasks: the application is closing");
        const std::size_t free = idle_ + (max_ - threads_.size()); // threads that could take it now
        if (capacity_ != unlimited && queue_.size() >= free + capacity_) rejected("the task queue is full");
        if (state) {
            std::weak_ptr<TaskExecutor> self = shared_from_this();
            std::weak_ptr<Job> j = job;
            state->help = [self, j] {
                auto executor = self.lock();
                auto task = j.lock();
                if (executor && task) executor->start_now(task);
            };
        }
        queue_.push_back(std::move(job));
        if (idle_ < queue_.size() && threads_.size() < max_) {
            auto self = shared_from_this();
            threads_.emplace_back([self] { self->work(); });
        }
        work_.notify_one();
    }

    // New tasks are refused; those that run or wait finish, up to the limit.
    void shutdown(std::chrono::milliseconds limit) {
        std::vector<std::thread> threads;
        bool drained;
        {
            std::unique_lock<std::mutex> lk(m_);
            if (stopped_) return;
            closed_ = true;
            const std::size_t mine = current() == this ? 1 : 0; // a task may close the application
            drained = drained_.wait_for(lk, limit, [&] { return queue_.empty() && active_ == mine; });
            stopped_ = true;
            queue_.clear();
            threads.swap(threads_);
        }
        work_.notify_all();
        if (!drained) {
            static const Logger log("coil.scheduling.concurrent.ThreadPoolTaskExecutor");
            log.warn("Timed out while waiting for executor 'applicationTaskExecutor' to terminate");
        }
        for (std::thread &t : threads) {
            if (!drained || t.get_id() == std::this_thread::get_id()) t.detach();
            else t.join();
        }
    }

    static constexpr std::size_t unlimited = std::numeric_limits<std::size_t>::max();

private:
    struct Job {
        std::shared_ptr<util::concurrent::FutureState> state;
        std::function<void()> run;
    };

    static const TaskExecutor *&current() {
        thread_local const TaskExecutor *e = nullptr;
        return e;
    }

    void work() {
        current() = this;
        std::unique_lock<std::mutex> lk(m_);
        for (;;) {
            idle_++;
            work_.wait(lk, [this] { return stopped_ || !queue_.empty(); });
            idle_--;
            if (queue_.empty()) return;
            std::shared_ptr<Job> job = std::move(queue_.front());
            queue_.pop_front();
            active_++;
            lk.unlock();
            execute(*job);
            job.reset();
            lk.lock();
            active_--;
            drained_.notify_all();
        }
    }

    // A thread of its own for a task whose future someone waits for while
    // holding a lock.
    void start_now(const std::shared_ptr<Job> &job) {
        std::lock_guard<std::mutex> lk(m_);
        auto found = std::find(queue_.begin(), queue_.end(), job);
        if (found == queue_.end()) return;
        queue_.erase(found);
        active_++;
        auto self = shared_from_this();
        std::thread([self, job] {
            current() = self.get();
            execute(*job);
            std::lock_guard<std::mutex> done(self->m_);
            self->active_--;
            self->drained_.notify_all();
        }).detach();
    }

    static void execute(Job &job) {
        if (job.state) {
            {
                std::lock_guard<std::mutex> lk(job.state->m);
                job.state->runner = &rt::strand();
                job.state->help = nullptr;
            }
            job.state->cv.notify_all();
        }
        job.run();
        job.run = nullptr; // what it holds goes before the thread is called done
        if (job.state) {
            std::lock_guard<std::mutex> lk(job.state->m);
            job.state->runner = nullptr;
        }
    }

    std::mutex m_;
    std::condition_variable work_, drained_;
    std::deque<std::shared_ptr<Job>> queue_;
    std::vector<std::thread> threads_;
    const std::size_t max_, capacity_;
    std::size_t idle_ = 0, active_ = 0;
    bool closed_ = false, stopped_ = false;
};

// The application's executor, made when a component with @Async methods is.
inline std::shared_ptr<TaskExecutor> executor_of(const State &s) {
    if (!s.executor) {
        const auto max = static_cast<std::size_t>(positive(s, "coil.task.execution.pool.max-size", 8));
        std::size_t capacity = TaskExecutor::unlimited;
        const String key = "coil.task.execution.pool.queue-capacity";
        Nullable<String> text = s.property(key);
        if (!text.is_null()) {
            Nullable<Int> n;
            convert(text.unchecked(), n);
            if (n.is_null() || n.unchecked() < 0) throw fail("IllegalArgumentException", "Invalid value for '" + key + "'");
            capacity = static_cast<std::size_t>(n.unchecked());
        }
        const auto limit = parse_interval(s.property_or("coil.task.execution.shutdown.await-termination-period", "30s"));
        auto executor = std::make_shared<TaskExecutor>(max, capacity);
        s.executor = executor;
        s.stop_executor = [executor, limit] { executor->shutdown(limit); };
    }
    return std::static_pointer_cast<TaskExecutor>(s.executor);
}

} // namespace detail

// An @Async method: f is its body. Without an executor (an object that the
// container didn't make) it runs at once, as in Spring.
template <class F>
auto async(const std::shared_ptr<detail::TaskExecutor> &executor, const char *name, F f) -> decltype(f()) {
    using R = decltype(f());
    if (!executor) return f();
    auto task = std::make_shared<F>(std::move(f));
    if constexpr (std::is_void_v<R>) {
        executor->submit(nullptr, [task, name] {
            static const Logger log("coil.aop.interceptor.SimpleAsyncUncaughtExceptionHandler");
            String why;
            try {
                (*task)();
                return;
            } catch (const Panic &e) {
                why = e.trace();
            } catch (const std::exception &e) {
                why = e.what();
            }
            log.error("Unexpected exception occurred invoking async method: {}: {}", String(name), why);
        });
    } else {
        using Future = std::decay_t<decltype(std::declval<R &>().unchecked())>;
        auto state = std::make_shared<util::concurrent::FutureState>();
        executor->submit(state, [task, state] {
            try {
                R result = (*task)();
                if (result.is_null()) state->complete(nullptr, nullptr);
                else result.unchecked().coil_forward(state);
            } catch (...) {
                state->complete(nullptr, std::current_exception());
            }
        });
        return R(Future(state));
    }
}

// Spring's CronTrigger.
class CronTrigger : public Object {
public:
    static constexpr const char *coil_qualified = "coil.boot.CronTrigger";

    CronTrigger() = default;
    explicit CronTrigger(const Nullable<String> &expression) : text_(rt::need(expression, "expression is null")) {
        char why[256];
        if (!coil_cron_parse(text_.c_str(), &cron_, why, sizeof why)) throw Panic(String("IllegalArgumentException: ") + why);
    }
    const coil_cron &cron() const { return cron_; }

    String coil_str() const { return text_; }
    bool coil_eq(const CronTrigger &o) const { return text_ == o.text_; }
    Int coil_hash() const { return rt::jhash(text_); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<CronTrigger> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

private:
    String text_;
    coil_cron cron_{};
};

// Spring's TaskScheduler, on the threads of @Scheduled; copies are the same.
class TaskScheduler : public Object {
public:
    static constexpr bool coil_handle = true;
    static constexpr const char *coil_qualified = "coil.boot.TaskScheduler";
    using Future = util::concurrent::ScheduledFuture;
    using Runnable = Nullable<lang::Runnable>;

    TaskScheduler() = default;
    explicit TaskScheduler(std::shared_ptr<detail::Scheduler> s) : s_(std::move(s)) {}

    Nullable<Future> schedule(const Runnable &task, const Nullable<util::Instant> &at) {
        auto t = timer(ScheduleText::Once, task);
        t->at = wall(at);
        return add(t);
    }
    Nullable<Future> schedule(const Runnable &task, const Nullable<CronTrigger> &trigger) {
        auto t = timer(ScheduleText::Cron, task);
        t->cron = rt::need(trigger, "trigger is null").cron();
        return add(t);
    }
    Nullable<Future> scheduleAtFixedRate(const Runnable &task, const Nullable<util::Duration> &period) {
        return periodic(ScheduleText::FixedRate, task, period, Nullable<util::Instant>());
    }
    Nullable<Future> scheduleAtFixedRate(const Runnable &task, const Nullable<util::Instant> &start,
                                         const Nullable<util::Duration> &period) {
        rt::need(start, "startTime is null");
        return periodic(ScheduleText::FixedRate, task, period, start);
    }
    Nullable<Future> scheduleWithFixedDelay(const Runnable &task, const Nullable<util::Duration> &delay) {
        return periodic(ScheduleText::FixedDelay, task, delay, Nullable<util::Instant>());
    }
    Nullable<Future> scheduleWithFixedDelay(const Runnable &task, const Nullable<util::Instant> &start,
                                            const Nullable<util::Duration> &delay) {
        rt::need(start, "startTime is null");
        return periodic(ScheduleText::FixedDelay, task, delay, start);
    }

    String coil_str() const { return "TaskScheduler"; }
    bool coil_eq(const TaskScheduler &o) const { return s_ == o.s_; }
    Int coil_hash() const { return static_cast<Int>(reinterpret_cast<std::uintptr_t>(s_.get()) >> 4); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<TaskScheduler> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

private:
    static detail::Scheduler::Timer timer(ScheduleText::Kind kind, const Runnable &task) {
        rt::need(task, "task is null");
        Runnable own = task;
        return std::make_shared<detail::Scheduler::Task>(detail::Scheduler::Task{
            kind, String(), [own]() mutable { own.get("task").run(); }});
    }
    static detail::Scheduler::Wall::time_point wall(const Nullable<util::Instant> &at) {
        const util::Instant i = rt::need(at, "startTime is null");
        const Int most = 7000000000; // the clock's own range is not much more
        return detail::Scheduler::Wall::time_point(std::chrono::duration_cast<detail::Scheduler::Wall::duration>(
            std::chrono::seconds(std::max(-most, std::min(i.secs(), most))) + std::chrono::nanoseconds(i.nanos())));
    }
    Nullable<Future> periodic(ScheduleText::Kind kind, const Runnable &task, const Nullable<util::Duration> &period,
                              const Nullable<util::Instant> &start) {
        auto t = timer(kind, task);
        const util::Duration d = rt::need(period, "duration is null");
        const Int ms = util::Duration(d).toMillis().unchecked();
        if (ms < 1 || ms > 1000000000000) throw Panic("IllegalArgumentException: period must be from 1ms to 31 years");
        t->every = std::chrono::milliseconds(ms);
        if (!start.is_null()) {
            const auto wait = wall(start) - detail::Scheduler::Wall::now();
            t->initial = std::max(std::chrono::duration_cast<std::chrono::milliseconds>(wait), std::chrono::milliseconds(0));
        }
        return add(t);
    }
    Nullable<Future> add(const detail::Scheduler::Timer &t) {
        if (!s_->schedule(t)) detail::rejected("the scheduler does not accept tasks: the application is closing");
        return Future(s_, t);
    }
    std::shared_ptr<detail::Scheduler> s_;
};

namespace detail {
inline TaskScheduler task_scheduler(const State &s) { return TaskScheduler(s.scheduler); }
} // namespace detail

} // namespace boot
} // namespace coil
