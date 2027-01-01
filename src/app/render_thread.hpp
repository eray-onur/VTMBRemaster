#pragma once

// The render thread (docs/ARCHITECTURE.md, decision 7): a frame's draws are
// recorded and submitted on it while the main thread runs the next frame's
// simulation. What the drawing reads is the renderers, reached through
// Drawn<> (whose use on the main thread first waits for the frame being
// drawn), and copies made for it before it starts; so every frame comes out
// as it did when one step followed another.

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <thread>

namespace openbl::app {

class RenderThread {
public:
    // Made on the main thread, which is then the one Drawn<> waits on.
    // OPENBL_RENDER_THREAD=0: each job runs at once on the main thread, as
    // before the thread (for comparing).
    RenderThread();
    ~RenderThread();
    RenderThread(const RenderThread&) = delete;
    RenderThread& operator=(const RenderThread&) = delete;

    // Runs `job` on the render thread once the one before is done (waiting
    // for it first); returns at once.
    void run(std::function<void()> job);
    // Waits for the job under way, if any, and throws what it threw.
    void join();
    bool threaded() const { return thread_.joinable(); }

    // Called by Drawn<> before each use: on the main thread, waits for the
    // job under way; on any other thread, nothing.
    static void sync() {
        if (RenderThread* t = instance_; t && on_main_ && t->busy_.load(std::memory_order_acquire)) {
            t->sync_wait();
        }
    }
    // Inside a job (what the simulation's guard refuses).
    static bool on_render_thread() { return on_render_; }

    // OPENBL_RENDER_JOINS=1: where on the main thread a renderer's use had
    // to wait for the drawing (return addresses in the executable, for a
    // symbolizer), how often, and how long in all; printed by report().
    void report() const;
    // The main thread's time spent waiting since the last call, seconds.
    double take_waited();

private:
    void loop();
    void sync_wait();

    std::thread thread_;
    std::mutex mutex_;
    std::condition_variable wake_; // A job, or quit.
    std::condition_variable done_; // The job done.
    std::function<void()> job_;
    std::atomic<bool> busy_{false};
    bool quit_ = false;
    std::exception_ptr error_;
    double waited_ = 0.0;
    bool trace_ = false;
    struct Joins {
        std::size_t count = 0;
        double seconds = 0.0;
    };
    static constexpr std::size_t kTraced = 4;
    std::map<std::array<std::uintptr_t, kTraced>, Joins> joins_; // By return addresses, from the image's base.

    static inline RenderThread* instance_ = nullptr;
    static inline thread_local bool on_main_ = false;
    static inline thread_local bool on_render_ = false;
};

// A renderer the render thread may be drawing with. Reached from the main
// thread it waits first for the frame under way, so that the main thread
// touches a renderer only once the drawing is done with it; from the render
// thread and the job pool's threads it is a plain pointer.
template <class T>
class Drawn {
public:
    Drawn() = default;
    template <class U>
    Drawn(std::unique_ptr<U> p) : p_(std::move(p)) {}
    ~Drawn() { RenderThread::sync(); }
    Drawn(const Drawn&) = delete;
    Drawn& operator=(const Drawn&) = delete;

    template <class U>
    Drawn& operator=(std::unique_ptr<U> p) {
        RenderThread::sync();
        p_ = std::move(p);
        return *this;
    }
    void reset() {
        RenderThread::sync();
        p_.reset();
    }
    T* operator->() const {
        RenderThread::sync();
        return p_.get();
    }
    T& operator*() const {
        RenderThread::sync();
        return *p_;
    }
    T* get() const {
        RenderThread::sync();
        return p_.get();
    }
    // Whether there is one: only the main thread changes that, after waiting.
    explicit operator bool() const { return p_ != nullptr; }
    // Without waiting: only for reading what the drawing never writes and
    // the main thread alone does (a character's pose, which only the scene's
    // update() changes: CharacterRenderer::eyes, bone_position,
    // attachment_position, bone_pose, posed).
    const T* peek() const { return p_.get(); }

private:
    std::unique_ptr<T> p_;
};

// The simulation, which the drawing must never read: copies made by the
// scene's update() carry what it needs. Read on the render thread it throws,
// so that a read added there by mistake shows at once.
template <class T>
class Simulated {
public:
    Simulated& operator=(T* p) {
        p_ = p;
        return *this;
    }
    T* operator->() const { return checked(); }
    T& operator*() const { return *checked(); }
    operator T*() const { return checked(); }
    explicit operator bool() const { return p_ != nullptr; }

private:
    T* checked() const {
        if (RenderThread::on_render_thread()) {
            throw std::logic_error("the simulation read while drawing (render thread)");
        }
        return p_;
    }
    T* p_ = nullptr;
};

} // namespace openbl::app
