#include "openbl/game/rain_cover.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace openbl::game {

namespace {

constexpr std::size_t kSlotCount = static_cast<std::size_t>(RainCover::kCells) * RainCover::kCells;

std::uint16_t to_half(float f) {
    std::uint32_t x = 0;
    std::memcpy(&x, &f, sizeof x);
    const std::uint32_t sign = (x >> 16) & 0x8000u;
    std::int32_t exponent = static_cast<std::int32_t>((x >> 23) & 0xffu) - 127 + 15;
    std::uint32_t mantissa = (x & 0x7fffffu) + 0x1000u; // Rounded to nearest.
    if (mantissa & 0x800000u) { // Up into the next power of two.
        mantissa = 0;
        ++exponent;
    }
    if (exponent <= 0) {
        return static_cast<std::uint16_t>(sign); // Too small for this use: 0.
    }
    if (exponent >= 31) {
        return static_cast<std::uint16_t>(sign | 0x7bffu); // The largest.
    }
    return static_cast<std::uint16_t>(sign | (static_cast<std::uint32_t>(exponent) << 10) | (mantissa >> 13));
}

float from_half(std::uint16_t h) {
    const std::uint32_t sign = (h & 0x8000u) << 16;
    const std::uint32_t exponent = (h >> 10) & 0x1fu;
    const std::uint32_t mantissa = h & 0x3ffu;
    if (exponent == 0) {
        return sign ? -0.0f : 0.0f;
    }
    const std::uint32_t x = sign | ((exponent - 15 + 127) << 23) | (mantissa << 13);
    float f = 0;
    std::memcpy(&f, &x, sizeof f);
    return f;
}

std::int32_t positive_mod(std::int32_t v, std::int32_t n) {
    const std::int32_t m = v % n;
    return m < 0 ? m + n : m;
}

} // namespace

RainCover::RainCover(World world, bool threaded) : world_(std::move(world)) {
    const int half = kCells / 2;
    order_.reserve(kSlotCount);
    for (int y = -half; y < half; ++y) {
        for (int x = -half; x < half; ++x) {
            order_.push_back({static_cast<std::int16_t>(x), static_cast<std::int16_t>(y)});
        }
    }
    std::stable_sort(order_.begin(), order_.end(), [](const auto& a, const auto& b) {
        return a[0] * a[0] + a[1] * a[1] < b[0] * b[0] + b[1] * b[1];
    });
    slots_.resize(kSlotCount);
    published_.halves.assign(kSlotCount / 2, (static_cast<std::uint32_t>(to_half(kNone)) << 16) | to_half(kNone));
    published_.surfaces.assign(kSlotCount / 32, 0);
    published_.gloss.assign(kSlotCount / 4, 0);
    if (threaded) {
        worker_ = std::thread([this] { run(); });
    }
}

RainCover::~RainCover() {
    {
        std::lock_guard lock(mutex_);
        stop_ = true;
    }
    wake_.notify_all();
    if (worker_.joinable()) {
        worker_.join();
    }
}

std::size_t RainCover::slot_of(std::int32_t x, std::int32_t y) {
    return static_cast<std::size_t>(positive_mod(x, kCells)) +
           static_cast<std::size_t>(positive_mod(y, kCells)) * static_cast<std::size_t>(kCells);
}

void RainCover::follow(const std::array<float, 3>& eye) {
    Target t;
    t.x = static_cast<std::int32_t>(std::floor(eye[0] / kCellSize));
    t.y = static_cast<std::int32_t>(std::floor(eye[1] / kCellSize));
    t.set = true;
    {
        std::lock_guard lock(mutex_);
        // The level moves in steps, and only well past one: walking a ramp
        // does not ask for every column again.
        t.level = wanted_.set && std::abs(eye[2] - wanted_.level) < kLevel * 0.75f
                      ? wanted_.level
                      : std::round(eye[2] / kLevel) * kLevel;
        if (t == wanted_) {
            return;
        }
        wanted_ = t;
    }
    wake_.notify_all();
}

bool RainCover::take(Grid& out) const {
    std::lock_guard lock(mutex_);
    if (published_.version == out.version) {
        return false;
    }
    out = published_;
    return true;
}

std::optional<std::size_t> RainCover::slot_in_reach(float x, float y) const {
    const auto cx = static_cast<std::int32_t>(std::floor(x / kCellSize));
    const auto cy = static_cast<std::int32_t>(std::floor(y / kCellSize));
    const auto& c = published_.corner;
    if (published_.version == 0 || cx < c[0] || cy < c[1] || cx >= c[0] + kCells || cy >= c[1] + kCells) {
        return std::nullopt;
    }
    return slot_of(cx, cy);
}

std::optional<float> RainCover::floor_at(float x, float y) const {
    std::lock_guard lock(mutex_);
    const auto s = slot_in_reach(x, y);
    if (!s) {
        return std::nullopt;
    }
    const std::uint32_t word = published_.halves[*s / 2];
    return from_half(static_cast<std::uint16_t>(*s % 2 ? word >> 16 : word & 0xffffu));
}

std::optional<bool> RainCover::surface_at(float x, float y) const {
    std::lock_guard lock(mutex_);
    const auto s = slot_in_reach(x, y);
    if (!s) {
        return std::nullopt;
    }
    return ((published_.surfaces[*s / 32] >> (*s % 32)) & 1u) != 0;
}

std::optional<float> RainCover::gloss_at(float x, float y) const {
    std::lock_guard lock(mutex_);
    const auto s = slot_in_reach(x, y);
    if (!s) {
        return std::nullopt;
    }
    return static_cast<float>((published_.gloss[*s / 4] >> (8 * (*s % 4))) & 0xffu) / 255.0f;
}

RainCover::Column RainCover::column(std::int32_t x, std::int32_t y, float level) const {
    const float wx = (static_cast<float>(x) + 0.5f) * kCellSize, wy = (static_cast<float>(y) + 0.5f) * kCellSize;
    for (float top = level + kAbove; top >= level - kBelow; top -= kStep) {
        if (!world_.outdoors({wx, wy, top})) {
            continue;
        }
        if (world_.open_sky && !world_.open_sky({wx, wy, top})) {
            return {};
        }
        const Hit h = world_.floor({wx, wy, top}, level - kBelow - kAbove);
        const float hit = h.z;
        // Down to the surface, unless it leaves the outdoor leaves first:
        // found in steps, then to within a unit or so.
        constexpr float kWalk = 32.0f;
        for (float z = top - kWalk; z > hit + 1.0f; z -= kWalk) {
            if (!world_.outdoors({wx, wy, z})) {
                float out = z, in = z + kWalk;
                for (int i = 0; i < 5; ++i) {
                    const float mid = (out + in) * 0.5f;
                    (world_.outdoors({wx, wy, mid}) ? in : out) = mid;
                }
                return {in, false};
            }
        }
        return {hit, true, static_cast<std::uint8_t>(std::lround(std::clamp(h.gloss, 0.0f, 1.0f) * 255.0f))};
    }
    return {};
}

std::size_t RainCover::fill_some(std::size_t budget) {
    std::size_t done = 0;
    while (cursor_ < order_.size() && done < budget) {
        const auto& o = order_[cursor_];
        const std::int32_t x = filling_.x + o[0], y = filling_.y + o[1];
        Slot& slot = slots_[slot_of(x, y)];
        if (slot.x != x || slot.y != y || slot.level != filling_.level) {
            slot.x = x;
            slot.y = y;
            slot.level = filling_.level;
            const Column c = column(x, y, filling_.level);
            slot.floor = c.floor;
            slot.surface = c.surface;
            slot.gloss = c.gloss;
            ++done;
        }
        ++cursor_;
    }
    return done;
}

void RainCover::publish() {
    Grid g;
    g.corner = {filling_.x - kCells / 2, filling_.y - kCells / 2};
    g.halves.resize(kSlotCount / 2);
    g.surfaces.assign(kSlotCount / 32, 0);
    g.gloss.assign(kSlotCount / 4, 0);
    const std::uint16_t none = to_half(kNone);
    for (std::size_t s = 0; s < kSlotCount; s += 2) {
        std::uint16_t h[2];
        for (std::size_t k = 0; k < 2; ++k) {
            const Slot& slot = slots_[s + k];
            const bool in = slot.level == filling_.level && slot.x >= g.corner[0] && slot.x < g.corner[0] + kCells &&
                            slot.y >= g.corner[1] && slot.y < g.corner[1] + kCells;
            h[k] = in ? to_half(slot.floor) : none;
            if (in && slot.surface) {
                g.surfaces[(s + k) / 32] |= 1u << ((s + k) % 32);
                g.gloss[(s + k) / 4] |= static_cast<std::uint32_t>(slot.gloss) << (8 * ((s + k) % 4));
            }
        }
        g.halves[s / 2] = static_cast<std::uint32_t>(h[0]) | (static_cast<std::uint32_t>(h[1]) << 16);
    }
    std::lock_guard lock(mutex_);
    g.version = published_.version + 1;
    published_ = std::move(g);
}

void RainCover::fill() {
    {
        std::lock_guard lock(mutex_);
        if (!wanted_.set) {
            return;
        }
        if (!(wanted_ == filling_)) {
            filling_ = wanted_;
            cursor_ = 0;
        }
    }
    fill_some(order_.size());
    publish();
}

void RainCover::run() {
    for (;;) {
        Target t;
        {
            std::unique_lock lock(mutex_);
            wake_.wait(lock, [&] {
                return stop_ || (wanted_.set && (!(wanted_ == filling_) || cursor_ < order_.size()));
            });
            if (stop_) {
                return;
            }
            t = wanted_;
        }
        if (!(t == filling_)) {
            filling_ = t;
            cursor_ = 0;
        }
        // In batches, each shown as it is done: the nearest columns first.
        fill_some(256);
        publish();
    }
}

} // namespace openbl::game
