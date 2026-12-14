// The threads that handle requests: they start when needed, up to a limit, and
// end when they have had nothing to do for a while. More jobs than threads wait.
#pragma once

#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <system_error>
#include <thread>

namespace coil {
namespace web {

class Workers {
public:
    explicit Workers(std::size_t max) : s_(std::make_shared<State>()) { s_->max = max < 1 ? 1 : max; }

    // Jobs must not throw.
    void submit(std::function<void()> job) {
        std::unique_lock<std::mutex> lk(s_->m);
        s_->jobs.push_back(std::move(job));
        if (s_->idle >= s_->jobs.size() || s_->threads >= s_->max) {
            lk.unlock();
            s_->cv.notify_one();
            return;
        }
        s_->threads++;
        try {
            std::thread([s = s_] { work(*s); }).detach();
        } catch (const std::system_error &) {
            if (--s_->threads > 0) return; // one of the others gets to it
            s_->jobs.pop_back();
            throw;
        }
    }

    // Ends the threads, but doesn't wait long for those that are stuck in a
    // job, or for the calling one.
    void finish(bool called_by_worker) {
        std::unique_lock<std::mutex> lk(s_->m);
        s_->stopping = true;
        s_->cv.notify_all();
        std::size_t left = called_by_worker ? 1 : 0;
        s_->ended.wait_for(lk, std::chrono::seconds(1), [&] { return s_->threads <= left; });
    }

private:
    struct State { // the threads share it, as they may outlive Workers
        std::mutex m;
        std::condition_variable cv, ended;
        std::deque<std::function<void()>> jobs;
        std::size_t max = 1, threads = 0, idle = 0;
        bool stopping = false;
    };

    static void work(State &s) {
        std::unique_lock<std::mutex> lk(s.m);
        for (;;) {
            s.idle++;
            bool woken = s.cv.wait_for(lk, std::chrono::seconds(60), [&] { return s.stopping || !s.jobs.empty(); });
            s.idle--;
            if (!woken || s.jobs.empty()) break;
            std::function<void()> job = std::move(s.jobs.front());
            s.jobs.pop_front();
            lk.unlock();
            job();
            job = nullptr;
            lk.lock();
        }
        s.threads--;
        s.ended.notify_all();
    }

    std::shared_ptr<State> s_;
};

} // namespace web
} // namespace coil
