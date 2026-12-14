#pragma once

// A few worker threads that run the iterations of a loop together with the
// thread that asks (docs/ARCHITECTURE.md, decision 7). For work that is
// independent per instance, such as posing each character or stepping each
// particle effect: each iteration touches only its own instance, so the
// results do not depend on which thread runs which, or when.

#include <cstddef>
#include <functional>
#include <memory>

namespace openbl::core {

class JobPool {
public:
    // `workers` threads besides the caller's; with 0 every loop runs on the
    // caller alone.
    explicit JobPool(unsigned workers);
    ~JobPool();
    JobPool(const JobPool&) = delete;
    JobPool& operator=(const JobPool&) = delete;

    // Calls body(i) for every i in [0, count), on the workers and the caller
    // together, and returns once every call has returned. The calls must
    // not touch each other's data. If any throws, the first exception caught
    // is thrown here once the others have run. While the pool runs one
    // caller's loop, another's (from another thread, or from a body) runs
    // on its caller alone: the main thread and the render thread may both
    // ask at once.
    void parallel_for(std::size_t count, const std::function<void(std::size_t)>& body);
    unsigned workers() const;

    // The process's pool: one worker per hardware thread but the caller's,
    // at most kMaxWorkers. OPENBL_WORKERS sets the count (0: everything on
    // the calling thread, as before threads).
    static JobPool& shared();
    static constexpr unsigned kMaxWorkers = 7;

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace openbl::core
