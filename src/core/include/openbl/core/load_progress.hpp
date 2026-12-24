#pragma once

// How far a level's load has got, for the loading screen's bar
// (docs/scripting/travel.md#the-loading-screen). The program makes one as a
// load begins; whatever does the loading (the session, the renderers) says
// which stage it is at, and how much of it is done, through the static calls,
// which do nothing while no load is being watched. Each stage has the share
// of the bar its time takes, measured (docs/scripting/travel.md).

#include <array>
#include <chrono>
#include <cstddef>
#include <functional>
#include <string>
#include <thread>

namespace openbl::core {

class LoadProgress {
public:
    // In the order they come.
    enum class Stage {
        Session,    // The rules and the script host.
        Map,        // The map's file.
        Collision,  // Its props' collision.
        Start,      // Its entities made and started.
        Read,       // Its materials and textures.
        World,      // The renderers of its brushes,
        Props,      // props
        Characters, // and characters,
        Effects,    // particles, sprites, grass, ropes and the sky.
        People,     // The simulation set up to be drawn: weapons, ragdolls.
        Send,       // The device done with it all.
        Count
    };
    static constexpr std::size_t kStages = static_cast<std::size_t>(Stage::Count);

    // `show` is called with the progress (0 to 1, never less than before) on
    // the thread that made this, from inside the load: as a stage begins and
    // as it runs, at most every `interval`. While another is watching, this
    // one does nothing.
    explicit LoadProgress(std::function<void(float)> show,
                          std::chrono::milliseconds interval = std::chrono::milliseconds(33));
    ~LoadProgress();
    LoadProgress(const LoadProgress&) = delete;
    LoadProgress& operator=(const LoadProgress&) = delete;

    float progress() const { return progress_; }
    // The load over: shows the bar full.
    void finish();
    // Each stage's seconds so far, "map 0.12, collision 0.30, ...".
    std::string times() const;

    // For the code that loads. Only the thread that made the LoadProgress
    // moves it, so within() may be called from a parallel loop's body: the
    // caller's own iterations then show it.
    static void enter(Stage stage);
    static void within(std::size_t done, std::size_t total);
    // A save holding several maps: the `index`th of `count` begins. The
    // stages Map to Start are then that map's part of their share.
    static void map_of(std::size_t index, std::size_t count);

private:
    static LoadProgress* current();
    void move(float part);

    std::function<void(float)> show_;
    std::chrono::milliseconds interval_;
    std::thread::id owner_;
    bool watching_ = false;
    Stage stage_ = Stage::Session;
    bool entered_ = false;
    std::size_t map_ = 0, maps_ = 1;
    float progress_ = 0;
    std::chrono::steady_clock::time_point shown_{}, stage_start_{};
    std::array<double, kStages> seconds_{};
};

} // namespace openbl::core
