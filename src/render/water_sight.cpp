#include "openbl/render/water_sight.hpp"

#include <algorithm>
#include <atomic>

namespace openbl::render {

namespace {

// How long the answer must have been none (frames), and how far the eye may
// have come and turned since the view it was given for.
constexpr int kNoneInARow = 30;
constexpr float kMoved = 64.0f;
constexpr float kTurned = 0.94f; // The cosine of 20 degrees.

} // namespace

std::uint64_t WaterSight::ask(Look look) {
    static std::atomic<std::uint64_t> last{0};
    const std::uint64_t number = ++last;
    asked_.push_back({number, std::move(look)});
    if (asked_.size() > 8) {
        asked_.pop_front(); // Never answered (the frame was not shown).
    }
    return number;
}

void WaterSight::told(std::uint64_t number, bool any) {
    if (number <= heard_) {
        return;
    }
    heard_ = number;
    while (!asked_.empty() && asked_.front().number < number) {
        asked_.pop_front();
    }
    if (any || asked_.empty() || asked_.front().number != number) {
        none_ = 0;
        return;
    }
    none_ = std::min(none_ + 1, kNoneInARow);
    last_ = std::move(asked_.front().look);
    asked_.pop_front();
}

bool WaterSight::hidden(const Look& now) const {
    if (none_ < kNoneInARow) {
        return false;
    }
    float moved2 = 0.0f, turned = 0.0f;
    for (std::size_t k = 0; k < 3; ++k) {
        moved2 += (now.eye[k] - last_.eye[k]) * (now.eye[k] - last_.eye[k]);
        turned += now.ahead[k] * last_.ahead[k];
    }
    return moved2 <= kMoved * kMoved && turned >= kTurned &&
           std::all_of(now.planes.begin(), now.planes.end(), [&](std::size_t p) {
               return std::find(last_.planes.begin(), last_.planes.end(), p) != last_.planes.end();
           });
}

} // namespace openbl::render
