#include "openbl/core/load_progress.hpp"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <utility>

namespace openbl::core {

namespace {

using Clock = std::chrono::steady_clock;
constexpr std::size_t kStages = LoadProgress::kStages;

std::atomic<LoadProgress*> g_current{nullptr};

constexpr std::array<const char*, kStages> kNames = {"session", "map",   "collision",  "start",   "read",  "world",
                                                     "props",   "characters", "effects", "people", "send"};
// What share of a load each takes: hundredths of a second, about, for the
// hubs as a whole.
constexpr std::array<float, kStages> kWeights = {11, 9, 2, 3, 31, 22, 11, 7, 7, 4, 1};

constexpr std::size_t at(LoadProgress::Stage s) { return static_cast<std::size_t>(s); }

float share(std::size_t begin, std::size_t end) {
    float all = 0, part = 0;
    for (std::size_t i = 0; i < kStages; ++i) {
        all += kWeights[i];
        part += i >= begin && i < end ? kWeights[i] : 0.0f;
    }
    return part / all;
}

} // namespace

LoadProgress::LoadProgress(std::function<void(float)> show, std::chrono::milliseconds interval)
    : show_(std::move(show)), interval_(interval), owner_(std::this_thread::get_id()) {
    LoadProgress* none = nullptr;
    watching_ = g_current.compare_exchange_strong(none, this);
}

LoadProgress::~LoadProgress() {
    if (watching_) {
        g_current.store(nullptr);
    }
}

LoadProgress* LoadProgress::current() {
    LoadProgress* p = g_current.load();
    return p && p->owner_ == std::this_thread::get_id() ? p : nullptr;
}

void LoadProgress::enter(Stage stage) {
    LoadProgress* p = current();
    if (!p) {
        return;
    }
    const auto now = Clock::now();
    if (p->entered_) {
        p->seconds_[at(p->stage_)] += std::chrono::duration<double>(now - p->stage_start_).count();
    }
    p->stage_ = stage;
    p->entered_ = true;
    p->stage_start_ = now;
    p->move(0);
}

void LoadProgress::within(std::size_t done, std::size_t total) {
    if (LoadProgress* p = current(); p && total > 0) {
        p->move(std::min(1.0f, static_cast<float>(done) / static_cast<float>(total)));
    }
}

void LoadProgress::map_of(std::size_t index, std::size_t count) {
    if (LoadProgress* p = current(); p && index < count) {
        p->map_ = index;
        p->maps_ = count;
    }
}

void LoadProgress::move(float part) {
    const std::size_t s = at(stage_);
    constexpr std::size_t first = at(Stage::Map), last = at(Stage::Start);
    float now = share(0, s) + share(s, s + 1) * part;
    if (s >= first && s <= last) {
        const float before = share(0, first);
        now = before + (static_cast<float>(map_) * share(first, last + 1) + (now - before)) / static_cast<float>(maps_);
    }
    progress_ = std::max(progress_, now);
    const auto t = Clock::now();
    if (show_ && t - shown_ >= interval_) {
        show_(progress_);
        shown_ = Clock::now(); // After it: the time showing takes is not the load's.
    }
}

void LoadProgress::finish() {
    if (!watching_) {
        return;
    }
    if (entered_) {
        seconds_[at(stage_)] += std::chrono::duration<double>(Clock::now() - stage_start_).count();
        entered_ = false;
    }
    progress_ = 1;
    if (show_) {
        show_(progress_);
    }
}

std::string LoadProgress::times() const {
    std::string out;
    double all = 0;
    char text[64];
    for (std::size_t i = 0; i < kStages; ++i) {
        std::snprintf(text, sizeof(text), "%s%s %.2f", i ? ", " : "", kNames[i], seconds_[i]);
        out += text;
        all += seconds_[i];
    }
    std::snprintf(text, sizeof(text), "%.2f s: ", all);
    return text + out;
}

} // namespace openbl::core
