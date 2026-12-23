#pragma once

// Enhanced rain's cover (OpenBL's; docs/RENDERING.md#enhanced-rain): where
// rain falling straight down stops, over a square of the map round the
// player, for the drops, splashes and curtains to stop there too. Each
// column of kCellSize units is looked at once: from high above the player,
// the first point down in an outdoor leaf (contents bit 0x800, as the
// original keeps its precipitation: docs/PARTICLES.md) is where its rain
// starts, if the sky is open above it, and the first surface below that (a
// roof, an awning, the street, water) is where it ends; or, before that,
// where it leaves the outdoor leaves (the original ends its precipitation
// there: a roof the world's collision does not hold, a brush entity's). A column with no
// such point in its reach has no rain at all (an arcade under a building,
// which the compiler may mark outdoor, has the building over it). A worker thread fills the columns, nearest the player
// first, while the game runs; the grid is a ring, so moving on only asks for
// the columns newly in reach. Each column also keeps how glossy its ground
// gets wet (wet reflections, OpenBL's: docs/RENDERING.md#wet-reflections).

#include <array>
#include <climits>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

namespace openbl::game {

class RainCover {
public:
    static constexpr int kCells = 192;           // On a side: 3072 units.
    static constexpr float kCellSize = 16.0f;
    static constexpr float kAbove = 1000.0f;     // How far above the player's level rain is looked for.
    static constexpr float kBelow = 700.0f;      // And below it.
    static constexpr float kStep = 48.0f;        // The search's step, down a column.
    static constexpr float kLevel = 256.0f;      // The player's level, in steps of this.
    static constexpr float kNone = 60000.0f;     // A column without rain (fits a half float).

    // Where a drop stops: the height, and how glossy that ground gets wet
    // (0 none, as water, which has reflections of its own; 1 the most, as
    // concrete or tile).
    struct Hit {
        float z = 0;
        float gloss = 1.0f;
        Hit() = default;
        Hit(float z_, float gloss_ = 1.0f) : z(z_), gloss(gloss_) {} // NOLINT: a height alone is a hit.
    };

    struct World {
        // A point in an outdoor leaf.
        std::function<bool(const std::array<float, 3>&)> outdoors;
        // Nothing but sky straight above a point (null: taken as so).
        std::function<bool(const std::array<float, 3>&)> open_sky;
        // Where a drop falling from `from` stops, as z, going no lower than
        // `bottom`; from inside something solid, `from`'s z.
        std::function<Hit(const std::array<float, 3>& from, float bottom)> floor;
    };

    // The columns as the GPU reads them: a ring of kCells x kCells, the
    // column of cell (x, y) (x = floor(world x / kCellSize)) at
    // (x mod kCells) + (y mod kCells) * kCells, two half floats to a word
    // (the even column in the low half). Those not in reach of `corner`
    // (cells corner..corner + kCells - 1 on each axis), or not yet known,
    // read kNone.
    struct Grid {
        std::array<std::int32_t, 2> corner{};
        std::vector<std::uint32_t> halves; // kCells * kCells / 2.
        // A bit a column, in the same order (bit s % 32 of word s / 32): it
        // ends on a surface (where drops splash), not at a leaf's edge.
        std::vector<std::uint32_t> surfaces;
        // A byte a column, in the same order (byte s % 4 of word s / 4, the
        // lowest first): its ground's gloss wet, 0..255 (0 off a surface).
        std::vector<std::uint32_t> gloss;
        std::uint64_t version = 0;
    };

    // `threaded`: filled by a worker thread; else only by fill().
    explicit RainCover(World world, bool threaded = true);
    ~RainCover();
    RainCover(const RainCover&) = delete;
    RainCover& operator=(const RainCover&) = delete;

    // Centres the square on the player's eye.
    void follow(const std::array<float, 3>& eye);
    // The grid, into `out`, if it changed since `out` was taken; whether it did.
    bool take(Grid& out) const;
    // Fills every column not known yet, now, on the calling thread (tests,
    // and without a worker).
    void fill();
    // Where rain stops in the column at (x, y), if it is known and in reach
    // (kNone: no rain there); nothing otherwise.
    std::optional<float> floor_at(float x, float y) const;
    // Whether rain in that column ends on a surface (known, in reach).
    std::optional<bool> surface_at(float x, float y) const;
    // That column's ground's gloss wet, 0..1 (known, in reach; 0 off a surface).
    std::optional<float> gloss_at(float x, float y) const;

private:
    struct Target {
        std::int32_t x = 0, y = 0; // The centre cell.
        float level = 0;
        bool set = false;
        bool operator==(const Target&) const = default;
    };
    struct Slot {
        std::int32_t x = INT32_MIN, y = INT32_MIN;
        float level = 0;
        float floor = kNone;
        bool surface = false;
        std::uint8_t gloss = 0;
    };
    struct Column {
        float floor = kNone;
        bool surface = false;
        std::uint8_t gloss = 0;
    };
    static std::size_t slot_of(std::int32_t x, std::int32_t y);
    Column column(std::int32_t x, std::int32_t y, float level) const;
    std::optional<std::size_t> slot_in_reach(float x, float y) const; // Under mutex_.
    // Fills up to `budget` columns nearest the target first; how many it did.
    std::size_t fill_some(std::size_t budget);
    void publish();
    void run();

    World world_;
    // The nearest-first order of the cells about the centre.
    std::vector<std::array<std::int16_t, 2>> order_;
    // Worker's (or fill()'s): the ring, the target it fills for, how far down the order it is.
    std::vector<Slot> slots_;
    Target filling_;
    std::size_t cursor_ = 0;
    // Shared, under mutex_.
    mutable std::mutex mutex_;
    std::condition_variable wake_;
    Target wanted_;
    Grid published_;
    bool stop_ = false;
    std::thread worker_;
};

} // namespace openbl::game
