// coil.boot.Retryable: what runs an @Retryable method. Included by programs with one.
#pragma once

#include <coil/runtime.hpp>
#include <coil/lang/throwable.hpp>

#include <algorithm>
#include <chrono>
#include <thread>

namespace coil {
namespace boot {
namespace retry {

struct Policy {
    int attempts; // the first call included
    long long delay_ms;
    double multiplier;
    long long max_delay_ms; // as far as the multiplier takes the delay
};

// attempt() is the method's body, retries(c) whether c is worth another try,
// and recover(c) what happens once none is left: it may rethrow with `throw;`.
template <class Attempt, class Retries, class Recover>
auto run(const Policy &p, const Attempt &attempt, const Retries &retries, const Recover &recover)
    -> decltype(Attempt(attempt)()) {
    double wait = static_cast<double>(p.delay_ms);
    const double longest = static_cast<double>(std::max(p.delay_ms, p.max_delay_ms));
    for (int n = 1;; ++n) {
        try {
            Attempt fresh(attempt); // each try has the arguments as they were
            return fresh();
        } catch (...) {
            const rt::Caught caught;
            if (n >= p.attempts || !retries(caught)) return recover(caught);
        }
        std::this_thread::sleep_for(std::chrono::duration<double, std::milli>(wait));
        wait = std::min(wait * p.multiplier, longest);
    }
}

} // namespace retry
} // namespace boot
} // namespace coil
