// @Scheduled and coil.boot.TaskScheduler: run methods and Runnables at
// intervals, at a time, or at the times of a cron expression, on threads of
// their own: one, unless coil.task.scheduling.pool.size says more (Spring's
// ThreadPoolTaskScheduler). Also coil.util.concurrent.ScheduledFuture.
#pragma once

#include <coil/boot/convert.hpp>
#include <coil/boot/cron.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

namespace coil {
namespace boot {

// What an annotation says: texts, as they may have ${placeholders}.
struct ScheduleText {
    enum Kind { FixedRate, FixedDelay, Cron, Once } kind; // Once: only TaskScheduler's
    const char *text;
    const char *initial; // nullptr: none
};

namespace detail {

// "1500" (milliseconds), "30s", "5m" or "PT30S".
inline std::chrono::milliseconds parse_interval(const String &text) {
    using std::chrono::milliseconds;
    String t = trim(text);
    std::size_t digits = std::min(t.find_first_not_of("0123456789"), t.size());
    if (digits > 0 && digits <= 12) {
        Int n = std::stoll(t.substr(0, digits));
        String unit = lower(t.substr(digits));
        const std::pair<const char *, Int> units[] = {{"", 1},      {"ms", 1},      {"s", 1000},
                                                      {"m", 60000}, {"h", 3600000}, {"d", 86400000}};
        for (const auto &u : units) {
            if (unit == u.first && n <= 1000000000000 / u.second) return milliseconds(n * u.second); // 31 years
        }
    }
    if (!t.empty() && (t[0] == 'P' || t[0] == 'p')) {
        Int ms = util::Duration::parse(Nullable<String>(t)).get("duration").toMillis().unchecked();
        if (ms >= 0 && ms <= 1000000000000) return milliseconds(ms);
    }
    throw fail("IllegalArgumentException",
               "Invalid interval \"" + text + "\": write milliseconds, or 30s, 5m, 2h or PT30S");
}

// The first time after `now` that the expression matches, in local time; false
// if there is none.
inline bool cron_next(const coil_cron &c, std::time_t now, std::time_t &out) {
    std::tm tm{};
    rt::local_time(now + 1, tm);
    Int first = rt::tm::epoch_day(tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
    int from = tm.tm_hour * 3600 + tm.tm_min * 60 + std::min(tm.tm_sec, 59);
    // 29 February on a given weekday can take 40 years.
    for (Int day = first; day < first + 366 * 41; day++, from = 0) {
        Int y, m, d;
        rt::tm::civil(day, y, m, d);
        int weekday = static_cast<int>(((day + 4) % 7 + 7) % 7); // 1970-01-01 was a Thursday
        if (!coil_cron_day(&c, static_cast<int>(m), static_cast<int>(d), static_cast<int>(rt::tm::month_length(y, m)),
                           weekday)) {
            continue;
        }
        for (int s = from; s < 86400; s++) {
            if (!(c.hour >> (s / 3600) & 1)) {
                s = (s / 3600 + 1) * 3600 - 1;
                continue;
            }
            if (!(c.minute >> (s / 60 % 60) & 1)) {
                s = (s / 60 + 1) * 60 - 1;
                continue;
            }
            if (!(c.second >> (s % 60) & 1)) continue;
            std::tm at{};
            at.tm_year = static_cast<int>(y - 1900);
            at.tm_mon = static_cast<int>(m - 1);
            at.tm_mday = static_cast<int>(d);
            at.tm_hour = s / 3600;
            at.tm_min = s / 60 % 60;
            at.tm_sec = s % 60;
            at.tm_isdst = -1; // a time that the clocks skip becomes the one an hour later
            std::time_t t = std::mktime(&at);
            if (t > now) {
                out = t;
                return true;
            }
        }
    }
    return false;
}

// The timers, by when they are due. ScheduledFutures share it.
class Scheduler {
public:
    using Steady = std::chrono::steady_clock;
    using Wall = std::chrono::system_clock;
    struct Task {
        ScheduleText::Kind kind;
        String name; // "shop.Cleaner.sweep"
        std::function<void()> run;
        std::chrono::milliseconds every{0}, initial{0};
        coil_cron cron{};
        // The rest is the scheduler's.
        Wall::time_point at{}; // Cron, Once: when it is due
        std::pair<Steady::time_point, std::uint64_t> key{};
        bool queued = false, running = false, cancelled = false, done = false;
    };
    using Timer = std::shared_ptr<Task>;

    Scheduler() = default;
    Scheduler(const Scheduler &) = delete;
    Scheduler &operator=(const Scheduler &) = delete;
    ~Scheduler() { stop(); }

    // An @Scheduled method: due from start() on.
    void add(Task t) { annotated_.push_back(std::make_shared<Task>(std::move(t))); }
    bool empty() const { return annotated_.empty(); }

    void start(std::size_t size) {
        std::lock_guard<std::mutex> lk(m_);
        size_ = size;
        started_ = true;
        for (const Timer &t : annotated_) {
            if (t->kind == ScheduleText::Cron) {
                if (next_cron(*t, std::time(nullptr))) push(t);
            } else {
                push(t, Steady::now() + t->initial);
            }
        }
        grow();
    }

    // Adds a timer at any time, from any thread. A Cron timer has no `at`; a
    // Once has one.
    bool schedule(const Timer &t) {
        std::lock_guard<std::mutex> lk(m_);
        if (stopping_) return false;
        if (t->kind == ScheduleText::Once) push(t);
        else if (t->kind != ScheduleText::Cron) push(t, Steady::now() + t->initial);
        else if (next_cron(*t, std::time(nullptr))) push(t);
        else t->done = true;
        grow();
        return true;
    }

    // Whether this kept it from running again.
    bool cancel(const Timer &t) {
        std::function<void()> dead; // destroyed outside the lock
        std::lock_guard<std::mutex> lk(m_);
        if (t->cancelled || t->done || (t->running && t->kind == ScheduleText::Once)) return false;
        t->cancelled = true;
        if (t->queued) {
            timers_.erase(t->key);
            t->queued = false;
        }
        if (!t->running) dead.swap(t->run);
        return true;
    }
    bool done(const Timer &t) {
        std::lock_guard<std::mutex> lk(m_);
        return t->done || t->cancelled;
    }
    bool cancelled(const Timer &t) {
        std::lock_guard<std::mutex> lk(m_);
        return t->cancelled;
    }

    // No method starts after this, and those that run finish first. One of
    // them may be what closes the application.
    void stop() {
        std::vector<std::function<void()>> dead;
        std::vector<std::thread> threads;
        {
            std::lock_guard<std::mutex> lk(m_);
            if (stopping_) return;
            stopping_ = true;
            for (auto &entry : timers_) {
                entry.second->queued = false;
                entry.second->cancelled = true;
                dead.push_back(std::move(entry.second->run));
                entry.second->run = nullptr;
            }
            timers_.clear();
            threads.swap(threads_);
        }
        cv_.notify_all();
        for (std::thread &t : threads) {
            if (t.get_id() == std::this_thread::get_id()) t.detach();
            else t.join();
        }
    }

private:
    static bool wall(const Task &t) { return t.kind == ScheduleText::Cron || t.kind == ScheduleText::Once; }

    static bool next_cron(Task &t, std::time_t after) {
        std::time_t at = 0;
        if (!cron_next(t.cron, after, at)) return false;
        t.at = Wall::from_time_t(at);
        return true;
    }

    void push(const Timer &t) { // by its wall-clock time
        auto wait = t->at - Wall::now();
        // The clock can be set, so look again after a minute. Also keeps far dates in range.
        push(t, Steady::now() + std::chrono::duration_cast<Steady::duration>(
                                    std::min<Wall::duration>(wait, std::chrono::minutes(1))));
    }
    void push(const Timer &t, Steady::time_point due) {
        t->key = {due, ++seq_};
        t->queued = true;
        const auto at = timers_.emplace(t->key, t).first; // before begin(), which it can change
        if (at == timers_.begin()) cv_.notify_all();
    }

    void grow() {
        while (started_ && !stopping_ && threads_.size() < size_ && threads_.size() < timers_.size() + running_) {
            threads_.emplace_back([this] { work(); });
        }
    }

    void work() {
        std::unique_lock<std::mutex> lk(m_);
        while (!stopping_) {
            if (timers_.empty()) {
                cv_.wait(lk);
                continue;
            }
            const Steady::time_point due = timers_.begin()->first.first;
            if (due > Steady::now()) {
                cv_.wait_until(lk, due);
                continue;
            }
            Timer t = timers_.begin()->second;
            timers_.erase(timers_.begin());
            t->queued = false;
            if (wall(*t) && Wall::now() < t->at) {
                push(t);
                continue;
            }
            t->running = true;
            running_++;
            grow();
            lk.unlock();
            run(*t);
            lk.lock();
            running_--;
            t->running = false;
            if (!t->cancelled && !stopping_) {
                switch (t->kind) {
                case ScheduleText::FixedRate: push(t, t->key.first + t->every); break;
                case ScheduleText::FixedDelay: push(t, Steady::now() + t->every); break;
                case ScheduleText::Cron:
                    if (next_cron(*t, std::max(std::time(nullptr), Wall::to_time_t(t->at)))) push(t);
                    else t->done = true;
                    break;
                case ScheduleText::Once: t->done = true; break;
                }
            }
            if (!t->queued) { // release what the task holds
                std::function<void()> dead;
                dead.swap(t->run);
                lk.unlock();
                dead = nullptr;
                lk.lock();
            }
        }
    }

    static void run(const Task &t) {
        static const Logger log("coil.scheduling.TaskScheduler");
        String why;
        try {
            t.run();
            return;
        } catch (const Panic &e) {
            why = e.trace();
        } catch (const std::exception &e) {
            why = e.what();
        }
        // A TaskScheduler task has no name that says anything.
        if (t.name.empty()) log.error("Unexpected error occurred in scheduled task: {}", why);
        else log.error("Unexpected error occurred in scheduled task '{}': {}", t.name, why);
    }

    std::mutex m_;
    std::condition_variable cv_;
    std::map<std::pair<Steady::time_point, std::uint64_t>, Timer> timers_;
    std::vector<Timer> annotated_; // none are added once started
    std::vector<std::thread> threads_;
    std::uint64_t seq_ = 0;
    std::size_t size_ = 1, running_ = 0;
    bool started_ = false, stopping_ = false;
};

} // namespace detail
} // namespace boot

namespace util {
namespace concurrent {

// The handle of a task that coil.boot.TaskScheduler runs; copies are the same.
class ScheduledFuture : public Object {
public:
    static constexpr bool coil_handle = true;
    static constexpr const char *coil_qualified = "coil.util.concurrent.ScheduledFuture";

    ScheduledFuture() = default;
    ScheduledFuture(std::shared_ptr<boot::detail::Scheduler> s, boot::detail::Scheduler::Timer t)
        : s_(std::move(s)), t_(std::move(t)) {}

    Nullable<Boolean> cancel(const Nullable<Boolean> &) { return s_->cancel(t_); }
    Nullable<Boolean> isDone() { return s_->done(t_); }
    Nullable<Boolean> isCancelled() { return s_->cancelled(t_); }

    String coil_str() const { return "ScheduledFuture"; }
    bool coil_eq(const ScheduledFuture &o) const { return t_ == o.t_; }
    Int coil_hash() const { return static_cast<Int>(reinterpret_cast<std::uintptr_t>(t_.get()) >> 4); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<ScheduledFuture> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

private:
    std::shared_ptr<boot::detail::Scheduler> s_;
    boot::detail::Scheduler::Timer t_;
};

} // namespace concurrent
} // namespace util
} // namespace coil
