#include "openbl/core/jobs.hpp"

#include <doctest/doctest.h>

#include <atomic>
#include <mutex>
#include <set>
#include <stdexcept>
#include <thread>
#include <vector>

using namespace openbl;

TEST_CASE("Jobs: a loop's iterations each run once, on the workers and the caller") {
    core::JobPool pool(3);
    CHECK(pool.workers() == 3);
    std::vector<int> runs(10000, 0);
    std::mutex mutex;
    std::set<std::thread::id> threads;
    pool.parallel_for(runs.size(), [&](std::size_t i) {
        ++runs[i];
        // Slow enough that the workers get some.
        volatile double x = 0;
        for (int k = 0; k < 200; ++k) {
            x = x + k;
        }
        const std::lock_guard lock(mutex);
        threads.insert(std::this_thread::get_id());
    });
    for (const int r : runs) {
        REQUIRE(r == 1);
    }
    CHECK(threads.size() > 1);

    // Many loops one after another, of every size (a worker late to one
    // must not run the next's iterations twice or miss them).
    for (std::size_t n = 0; n < 300; ++n) {
        std::vector<std::atomic<int>> seen(n);
        pool.parallel_for(n, [&](std::size_t i) { seen[i].fetch_add(1); });
        for (std::size_t i = 0; i < n; ++i) {
            REQUIRE(seen[i].load() == 1);
        }
    }

    // A throw comes back to the caller once the rest have run.
    std::atomic<int> ran{0};
    CHECK_THROWS_AS(pool.parallel_for(100,
                                      [&](std::size_t i) {
                                          ran.fetch_add(1);
                                          if (i == 37) {
                                              throw std::runtime_error("one");
                                          }
                                      }),
                    std::runtime_error);
    CHECK(ran.load() == 100);
    // The pool still works after it.
    std::atomic<int> after{0};
    pool.parallel_for(50, [&](std::size_t) { after.fetch_add(1); });
    CHECK(after.load() == 50);

    // No workers: everything on the caller, in order.
    core::JobPool alone(0);
    std::vector<std::size_t> order;
    alone.parallel_for(5, [&](std::size_t i) { order.push_back(i); });
    CHECK(order == std::vector<std::size_t>{0, 1, 2, 3, 4});
}
