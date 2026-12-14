#include "render_thread.hpp"

#include <array>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <utility>

#ifdef _MSC_VER
extern "C" char __ImageBase; // The executable's first byte (MSVC's linker).
extern "C" __declspec(dllimport) unsigned short __stdcall RtlCaptureStackBackTrace(unsigned long, unsigned long, void**,
                                                                                  unsigned long*);
#endif

namespace openbl::viewer {

RenderThread::RenderThread() {
    on_main_ = true;
    instance_ = this;
    const char* threaded = std::getenv("OPENBL_RENDER_THREAD");
    if (!threaded || std::strcmp(threaded, "0") != 0) {
        thread_ = std::thread([this] { loop(); });
    }
    const char* trace = std::getenv("OPENBL_RENDER_JOINS");
    trace_ = trace && std::strcmp(trace, "0") != 0;
}

RenderThread::~RenderThread() {
    try {
        join();
    } catch (...) {
        // Its error went with the frame it was drawing.
    }
    if (thread_.joinable()) {
        {
            const std::lock_guard lock(mutex_);
            quit_ = true;
        }
        wake_.notify_one();
        thread_.join();
    }
    instance_ = nullptr;
}

void RenderThread::run(std::function<void()> job) {
    join();
    if (!thread_.joinable()) {
        job();
        return;
    }
    {
        const std::lock_guard lock(mutex_);
        job_ = std::move(job);
        busy_.store(true, std::memory_order_release);
    }
    wake_.notify_one();
}

void RenderThread::join() {
    if (busy_.load(std::memory_order_acquire)) {
        const auto start = std::chrono::steady_clock::now();
        std::unique_lock lock(mutex_);
        done_.wait(lock, [this] { return !busy_.load(std::memory_order_acquire); });
        waited_ += std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    }
    if (error_) {
        std::rethrow_exception(std::exchange(error_, nullptr));
    }
}

#ifdef _MSC_VER
__declspec(noinline)
#endif
void RenderThread::sync_wait() {
    if (!trace_) {
        join();
        return;
    }
    // The callers of the Drawn<> use: the first is the function it is
    // inlined into, or Drawn<>'s own when it is not.
    std::array<std::uintptr_t, kTraced> at{};
#ifdef _MSC_VER
    void* frames[kTraced] = {};
    const unsigned short n = RtlCaptureStackBackTrace(1, kTraced, frames, nullptr);
    for (unsigned short i = 0; i < n; ++i) {
        at[i] = reinterpret_cast<std::uintptr_t>(frames[i]) - reinterpret_cast<std::uintptr_t>(&__ImageBase);
    }
#endif
    const double before = waited_;
    join();
    Joins& j = joins_[at];
    ++j.count;
    j.seconds += waited_ - before;
}

double RenderThread::take_waited() { return std::exchange(waited_, 0.0); }

void RenderThread::report() const {
    if (!trace_) {
        return;
    }
    std::cout << "render joins (return addresses from the image base, innermost first: count, ms):\n";
    for (const auto& [at, j] : joins_) {
        std::cout << " ";
        for (const std::uintptr_t a : at) {
            std::cout << " 0x" << std::hex << a << std::dec;
        }
        std::cout << ": " << j.count << ", " << 1000.0 * j.seconds << "\n";
    }
}

void RenderThread::loop() {
    on_render_ = true;
    std::unique_lock lock(mutex_);
    for (;;) {
        wake_.wait(lock, [this] { return quit_ || job_; });
        if (!job_) {
            return;
        }
        std::function<void()> job = std::move(job_);
        job_ = nullptr;
        lock.unlock();
        std::exception_ptr error;
        try {
            job();
        } catch (...) {
            error = std::current_exception();
        }
        job = nullptr; // What it held goes before the main thread goes on.
        lock.lock();
        error_ = error;
        busy_.store(false, std::memory_order_release);
        done_.notify_all();
    }
}

} // namespace openbl::viewer
