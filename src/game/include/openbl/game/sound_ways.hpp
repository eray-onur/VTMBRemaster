#pragma once

// OpenBL's: the ways sound goes round walls, through the openings between the
// map's rooms (docs/AUDIO.md#round-walls). The original has the straight line
// alone.

#include "openbl/formats/bsp.hpp"
#include "openbl/sim/world.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <queue>
#include <span>
#include <utility>
#include <vector>

namespace openbl::game {

// The map's open space as its BSP tree divides it: convex cells (the leaves
// that are not solid) and the openings between them, polygons cut from the
// tree's planes. Doors and other brush entities are not in the tree; flood
// is given them.
class SoundWays {
public:
    // What it needs of the map, so that it can be built beside it.
    struct Tree {
        std::vector<formats::BspNode> nodes;
        std::vector<formats::BspPlane> planes;
        std::vector<bool> solid; // By leaf.
        std::int32_t head = 0;
        formats::Vec3 lo{}, hi{};
    };
    static Tree tree(const formats::BspFile& bsp);
    explicit SoundWays(Tree tree);

    static constexpr float kReach = 3000.0f; // Units, a shut door counted as kShut more.
    static constexpr float kShut = 500.0f;
    // What a shut door or another brush in the way leaves of a sound: -16 dB.
    static constexpr float kThroughShut = 0.15f;

    // From `from`, the shortest ways to every opening within the reach.
    void flood(const formats::Vec3& from, std::span<const sim::SoundBlocker> blockers, const sim::Collision& collision);
    // The same a piece at a time: `way` goes by the last search until step,
    // which goes on over `count` more openings, finishes this one (true).
    void begin(const formats::Vec3& from, std::span<const sim::SoundBlocker> blockers, const sim::Collision& collision);
    bool step(std::size_t count);
    bool searching() const { return searching_; }

    struct Way {
        float length = 0;        // Units.
        float bend = 0;          // Radians turned on the way, all told.
        float through = 1;       // What the doors on it leave, kThroughShut..1.
        formats::Vec3 toward{};  // From the listener: a unit's length to where it seems to come from.
        formats::Vec3 corner{};  // The first corner (the sound itself, with none).
    };
    // The way from `from` (near where the last flood began) to a sound at
    // `to`; nullopt if there is none within the reach.
    std::optional<Way> way(const formats::Vec3& from, const formats::Vec3& to) const;

    std::size_t openings() const { return openings_.size(); }
    std::size_t cells() const { return solid_leaf_.size(); }
    std::size_t reached() const { return search_[now_].reached.size(); }
    std::size_t leaf_at(const formats::Vec3& at) const;

private:
    struct Opening {
        std::array<std::uint32_t, 2> cell{}; // In front of its plane, behind it.
        std::uint32_t first = 0, count = 0;  // In points_.
        formats::Vec3 normal{};
        float dist = 0;
    };
    // What the last flood found of an opening.
    struct Found {
        std::uint32_t stamp = 0;
        std::uint32_t before = 0; // The opening come from, kNone the listener.
        float cost = 0;           // Length, and the doors'.
        float through = 1;
        formats::Vec3 at{};
        bool done = false;
        std::uint8_t into = 0;    // The side it goes on to.
    };
    static constexpr std::uint32_t kNone = 0xffffffff;

    std::span<const formats::Vec3> points(const Opening& o) const { return {points_.data() + o.first, o.count}; }
    formats::Vec3 nearest(const Opening& o, const formats::Vec3& p) const;
    formats::Vec3 between(const Opening& o, const formats::Vec3& a, const formats::Vec3& b) const;
    using Entry = std::pair<float, std::uint32_t>; // An opening by its cost.
    // One search: what it was given, and what it found.
    struct Search {
        std::uint32_t stamp = 0;
        std::vector<Found> found;
        std::vector<std::uint32_t> reached;
        std::size_t from_cell = 0;
        std::vector<sim::SoundBlocker> blockers;
        std::vector<std::vector<std::uint16_t>> in_cell; // The blockers by cell.
        std::vector<std::uint32_t> touched;
        std::priority_queue<Entry, std::vector<Entry>, std::greater<>> next;
    };
    void expand(Search& s, std::size_t cell, std::uint32_t before, const formats::Vec3& at, float cost, float through) const;
    // What the brushes in this cell leave of a sound on the line.
    float open_share(const Search& s, std::uint32_t cell, const formats::Vec3& a, const formats::Vec3& b) const;
    std::size_t sounding_cell(const formats::Vec3& at) const;

    std::vector<formats::BspNode> nodes_;
    std::vector<formats::BspPlane> planes_;
    std::vector<bool> solid_leaf_;
    std::int32_t head_ = 0;
    std::vector<Opening> openings_;
    std::vector<formats::Vec3> points_;
    std::vector<std::uint32_t> first_, of_cell_; // Each cell's openings: of_cell_[first_[c]..first_[c + 1]).

    std::array<Search, 2> search_; // The last one done (now_), and the next.
    std::size_t now_ = 0;
    bool searching_ = false;
    const sim::Collision* collision_ = nullptr;
};

} // namespace openbl::game
