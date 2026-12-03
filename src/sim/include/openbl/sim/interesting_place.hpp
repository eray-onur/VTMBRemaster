#pragma once

// intersting_place (the maps' spelling; docs/scripting/interesting_places.md):
// a spot NPCs with use_interesting walk to and act at a while, as
// vampire.dll's CAI_InterestingPlace has it. The place keeps who may come
// (its group and rating, whether it is enabled, how many it holds) and who
// is there; what an NPC does there is its type's (game::PlaceTypes), and the
// going there game::NpcPlaces'.

#include "openbl/sim/entity.hpp"

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace openbl::sim {

// "1 10 32" as a mask, bit n-1 for each number from 1 to 32 (an NPC's
// interesting_place_groups; 0x10298910). A place's group_id is one such
// bit, the first for a number out of range (0x102d9d13).
std::uint32_t place_groups(std::string_view list);

class InterestingPlace final : public Entity {
public:
    InterestingPlace(EntityId id, formats::BspEntityPairs kv);

    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override;

    std::string_view type() const { return value("type"); }
    std::uint32_t group() const { return group_; }
    int rating() const { return rating_; } // 0 to 5; the best rated places are gone to first.
    bool enabled() const { return enabled_; }
    int capacity() const { return capacity_; } // max_npcs.
    float min_stay() const { return min_stay_; }
    float max_stay() const { return max_stay_; }
    bool match_orientation() const { return match_orientation_; }
    bool holster_weapon() const { return holster_; }
    const std::vector<EntityId>& visitors() const { return visitors_; }

    // Whether an NPC of these groups standing at `from` may come
    // (0x102dad60): the place enabled, room left, a group in common, and
    // within 10,000 units.
    bool open_to(std::uint32_t groups, const formats::Vec3& from) const;
    // A spot for `npc` (0x102da0d0, 0x102d9fa0): within the place's bounds
    // less the body's width (a 16-unit hull grown by one), by two numbers
    // from 0 to 1. Nothing if there is no room. The NPC counts as a visitor
    // from now on.
    std::optional<formats::Vec3> reserve(EntityId npc, float u, float v);
    // It has got there: OnNPCArrived.
    void arrive(World& world, EntityId npc);
    // It leaves, or gives the place up on its way (0x102da600): OnNPCLeft
    // if it had arrived.
    void release(World& world, EntityId npc);
    bool arrived(EntityId npc) const;

private:
    std::uint32_t group_ = 1;
    int rating_ = 3, capacity_ = 1;
    bool enabled_ = true, match_orientation_ = true, holster_ = false;
    float min_stay_ = 0, max_stay_ = 0;
    formats::Vec3 mins_{}, maxs_{};
    std::vector<EntityId> visitors_, arrived_;
};

} // namespace openbl::sim
