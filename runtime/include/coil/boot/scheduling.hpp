// @Scheduled: runs methods of an application's components at intervals, or at
// the times of a cron expression, on threads of their own: one, unless
// coil.task.scheduling.pool.size says more (Spring's ThreadPoolTaskScheduler).
#pragma once

#include <coil/boot/convert.hpp>
#include <coil/boot/cron.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>

namespace coil {
namespace boot {

// What an annotation says: texts, as they may have ${placeholders}.
struct ScheduleText {
    enum Kind { FixedRate, FixedDelay, Cron } kind;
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

class Scheduler {
public:
    struct Task {
        ScheduleText::Kind kind;
        String name; // "shop.Cleaner.sweep"
        std::function<void()> run;
        std::chrono::milliseconds every{0}, initial{0};
        coil_cron cron{};
    };

    Scheduler() = default;
    Scheduler(const Scheduler &) = delete;
    Scheduler &operator=(const Scheduler &) = delete;
    ~Scheduler() { stop(); }

    void add(Task t) { tasks_.push_back(Entry{std::move(t), {}, 0, true}); }
    bool empty() const { return tasks_.empty(); }

    void start(std::size_t threads) {
        for (Entry &e : tasks_) {
            if (e.task.kind == ScheduleText::Cron) e.idle = cron_next(e.task.cron, std::time(nullptr), e.at);
            else e.due = Steady::now() + e.task.initial;
        }
        threads = std::min(threads, tasks_.size());
        for (std::size_t i = 0; i < threads; i++) threads_.emplace_back([this] { work(); });
    }

    // No method starts after this, and those that run finish first. One of
    // them may be what closes the application.
    void stop() {
        {
            std::lock_guard<std::mutex> lk(m_);
            if (stopping_) return;
            stopping_ = true;
        }
        cv_.notify_all();
        for (std::thread &t : threads_) {
            if (t.get_id() == std::this_thread::get_id()) t.detach();
            else t.join();
        }
    }

private:
    using Steady = std::chrono::steady_clock;
    struct Entry {
        Task task;
        Steady::time_point due;
        std::time_t at; // cron: when it is due
        bool idle;      // not running, and due again some time
    };

    static Steady::time_point due(const Entry &e) {
        if (e.task.kind != ScheduleText::Cron) return e.due;
        auto wait = std::chrono::system_clock::from_time_t(e.at) - std::chrono::system_clock::now();
        // The clock can be set, so look again after a minute. Also keeps far dates in range.
        return Steady::now() + std::chrono::duration_cast<Steady::duration>(
                                   std::min<std::chrono::system_clock::duration>(wait, std::chrono::minutes(1)));
    }

    void work() {
        std::unique_lock<std::mutex> lk(m_);
        while (!stopping_) {
            Entry *next = nullptr;
            Steady::time_point when{};
            for (Entry &e : tasks_) {
                if (!e.idle) continue;
                Steady::time_point d = due(e);
                if (!next || d < when) next = &e, when = d;
            }
            if (!next) {
                cv_.wait(lk);
                continue;
            }
            if (when > Steady::now()) {
                cv_.wait_until(lk, when);
                continue;
            }
            next->idle = false;
            lk.unlock();
            run(next->task);
            lk.lock();
            next->idle = true;
            switch (next->task.kind) {
            case ScheduleText::FixedRate: next->due += next->task.every; break;
            case ScheduleText::FixedDelay: next->due = Steady::now() + next->task.every; break;
            case ScheduleText::Cron:
                next->idle = cron_next(next->task.cron, std::max(std::time(nullptr), next->at), next->at);
                break;
            }
            cv_.notify_all();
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
        log.error("Unexpected error occurred in scheduled task '{}': {}", t.name, why);
    }

    std::mutex m_;
    std::condition_variable cv_;
    std::vector<Entry> tasks_; // none are added once started
    std::vector<std::thread> threads_;
    bool stopping_ = false;
};

} // namespace detail
} // namespace boot
} // namespace coil
