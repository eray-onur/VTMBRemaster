#include "openbl/core/jobs.hpp"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace openbl::core {

struct JobPool::State {
    std::mutex mutex;
    std::condition_variable wake;     // A loop to run, or quit.
    std::condition_variable finished; // The loop done, or a worker out of it.
    std::vector<std::thread> threads;
    bool quit = false;
    // The loop being run (set under the mutex; read by a worker once it has
    // seen `generation` change under it).
    std::uint64_t generation = 0;
    const std::function<void(std::size_t)>* body = nullptr;
    std::size_t count = 0;
    std::atomic<std::size_t> next{0}; // The next iteration to hand out.
    std::atomic<std::size_t> done{0}; // Iterations returned.
    unsigned busy = 0;                // Workers inside the loop.
    std::exception_ptr error;         // The first thrown (under the mutex).
    std::atomic<bool> taken{false};   // A caller's loop is on the workers.

    // Takes iterations until none are left.
    void run() {
        for (;;) {
            const std::size_t i = next.fetch_add(1, std::memory_order_relaxed);
            if (i >= count) {
                return;
            }
            try {
                (*body)(i);
            } catch (...) {
                const std::lock_guard lock(mutex);
                if (!error) {
                    error = std::current_exception();
                }
            }
            if (done.fetch_add(1, std::memory_order_acq_rel) + 1 == count) {
                const std::lock_guard lock(mutex);
                finished.notify_all();
            }
        }
    }

    void work() {
        std::uint64_t seen = 0;
        std::unique_lock lock(mutex);
        for (;;) {
            wake.wait(lock, [&] { return quit || generation != seen; });
            if (quit) {
                return;
            }
            seen = generation;
            ++busy;
            lock.unlock();
            run();
            lock.lock();
            if (--busy == 0) {
                finished.notify_all();
            }
        }
    }
};

JobPool::JobPool(unsigned workers) : state_(std::make_unique<State>()) {
    state_->threads.reserve(workers);
    for (unsigned i = 0; i < workers; ++i) {
        state_->threads.emplace_back([s = state_.get()] { s->work(); });
    }
}

JobPool::~JobPool() {
    {
        const std::lock_guard lock(state_->mutex);
        state_->quit = true;
    }
    state_->wake.notify_all();
    for (std::thread& t : state_->threads) {
        t.join();
    }
}

unsigned JobPool::workers() const { return static_cast<unsigned>(state_->threads.size()); }

void JobPool::parallel_for(std::size_t count, const std::function<void(std::size_t)>& body) {
    State& s = *state_;
    if (count == 0) {
        return;
    }
    // The workers busy with another caller's loop: this one alone. The
    // calls are independent, so the results are the same either way.
    if (s.threads.empty() || count == 1 || s.taken.exchange(true, std::memory_order_acquire)) {
        for (std::size_t i = 0; i < count; ++i) {
            body(i);
        }
        return;
    }
    struct Release {
        std::atomic<bool>& taken;
        ~Release() { taken.store(false, std::memory_order_release); }
    } release{s.taken};
    {
        std::unique_lock lock(s.mutex);
        // A worker late to the last loop leaves it before this one is set.
        s.finished.wait(lock, [&] { return s.busy == 0; });
        s.body = &body;
        s.count = count;
        s.next.store(0, std::memory_order_relaxed);
        s.done.store(0, std::memory_order_relaxed);
        s.error = nullptr;
        ++s.generation;
    }
    s.wake.notify_all();
    s.run();
    std::exception_ptr error;
    {
        std::unique_lock lock(s.mutex);
        s.finished.wait(lock, [&] { return s.done.load(std::memory_order_acquire) == s.count && s.busy == 0; });
        error = std::exchange(s.error, nullptr);
    }
    if (error) {
        std::rethrow_exception(error);
    }
}

JobPool& JobPool::shared() {
    static JobPool pool([] {
        if (const char* v = std::getenv("OPENBL_WORKERS")) {
            return static_cast<unsigned>(std::max(0, std::atoi(v)));
        }
        const unsigned hardware = std::thread::hardware_concurrency();
        return std::min(hardware > 1 ? hardware - 1 : 0u, kMaxWorkers);
    }());
    return pool;
}

} // namespace openbl::core
