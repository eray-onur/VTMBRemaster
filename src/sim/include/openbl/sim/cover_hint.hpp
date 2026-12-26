#pragma once

// info_node_cover_med, info_node_cover_low, info_node_cover_corner: the spots
// NPCs with guns take cover at (docs/scripting/melee.md#taking-cover); and
// info_node_kick_over, a spot a gunman kicks something over at
// (docs/scripting/melee.md#kick-hints). In
// vampire.dll the node entity makes a CAI_Hint of itself (0x102d7d30), whose
// Spawn (0x102d0b60) fills in what the map leaves at 0; NPCs look for one
// (CAI_BaseNPCTroika::FindHintNode, 0x102b7110) and fight from it
// (game::NpcCombat).

#include "openbl/sim/entity.hpp"

#include <cstdint>
#include <vector>

namespace openbl::sim {

class CoverHint final : public Entity {
public:
    // Its kind: HINT_TACTICAL_COVER_MED (100), _LOW (101), _CORNER (10200),
    // the kick over (10300). The class decides, as the original corrects a
    // node of the wrong type ("... with the wrong hint type. Changing type
    // to ...", 0x102d7d30).
    enum class Kind : std::uint8_t { Med, Low, Corner, KickOver };

    CoverHint(EntityId id, formats::BspEntityPairs kv);

    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override;
    void save_state(formats::KvNode& out) const override;
    void load_state(World& world, const formats::KvNode& in) override;

    Kind kind() const { return kind_; }
    // How near its facing (its angles' yaw) the enemy must be, as the
    // cosine of the angle off it (m_flTargetAngleRangeDot): a med or low
    // hint's target_angle_range halved (60 if 0: 30 degrees either way), a
    // corner's plus 43 (17 if 0: 60 degrees). A corner's enemy must also be
    // further off its facing than acos(kCornerNear), about 43 degrees.
    float facing_dot() const { return facing_dot_; }
    static constexpr float kCornerNear = 0.731f;
    // How far from it the enemy may be across the ground: target_dist_min
    // (256 if 0) to target_dist_max (any distance if 0).
    float dist_min() const { return dist_min_; }
    float dist_max() const { return dist_max_; }
    // hint_rating (3 if 0): its row of rules_tables.txt's
    // NPC_Cover_Distance_Scalar (0 last resort, 6 superb).
    int rating() const { return rating_; }
    // group_id as a mask (bit n-1 for 1 to 32; all of them for another
    // number), against an NPC's hint_groups (sim::place_groups).
    std::uint32_t group() const { return group_; }
    // StartHintDisabled, then the EnableHint and DisableHint inputs; and a
    // hidden hint is disabled (CAI_Hint's own ScriptHide and ScriptUnhide,
    // 0x102d0860 and 0x102d0890: hiding one disables it, showing it enables
    // it; StartHidden runs the first). Hidden, it hears no EnableHint
    // (World::send_input): the 69 cover nodes the hub maps start hidden are
    // never used.
    bool disabled() const { return disabled_ || hidden(); }
    // An NPC kicks at it (CAI_Hint 0x102d0910, as TASK_KICK_HINT starts):
    // OnNPCKicked, the NPC its activator; then it is disabled, and with it
    // every hint of its "Group" when it has one.
    void kicked(World& world, EntityId npc);

private:
    Kind kind_ = Kind::Med;
    float facing_dot_ = 0, dist_min_ = 256, dist_max_ = 3.4e38f;
    int rating_ = 3;
    std::uint32_t group_ = 0xffffffffu;
    bool disabled_ = false;
};

// info_node_shoot_at, and an info_node_hint of hinttype 10400
// (docs/scripting/melee.md#shooting-at-a-hint): a point a gunman shoots at
// in place of its enemy, while the enemy stands where the hint asks
// (CAI_Hint's shoot-at kind; the test for one, 0x102961a0).
// ch_fishmarket_1's eight hang over the coolant tanks, each shown while an
// NPC stands in the trigger by its tank, for Yukie alone (target_name).
class ShootAtHint final : public Entity {
public:
    ShootAtHint(EntityId id, formats::BspEntityPairs kv);

    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override;
    void save_state(formats::KvNode& out) const override;
    void load_state(World& world, const formats::KvNode& in) override;

    // As a cover hint's: StartHintDisabled, EnableHint and DisableHint, and
    // disabled while hidden.
    bool disabled() const { return disabled_ || hidden(); }
    // Whether the NPC named `npc`, its enemy standing at `enemy`, may shoot
    // at it: not disabled; target_name none or the NPC's; the enemy
    // target_dist_min (64 if 0) to target_dist_max (any distance if 0) from
    // it across the ground, 64 more either way for the hint the NPC shoots
    // at already (`current`); and within half its target_angle_range (10
    // if 0: 5 degrees either way) of its facing.
    bool open_to(std::string_view npc, const formats::Vec3& enemy, bool current) const;

private:
    float facing_dot_ = 0, dist_min_ = 64, dist_max_ = 3.4e38f;
    bool disabled_ = false;
};

// info_node_crosswalk (docs/scripting/interesting_places.md#crossings): a node of the
// map's graph at a kerb, with a hint of type 11000 (the test for one,
// 0x102f98d0). The map's street lights tell it Walk and DontWalk (CAI_Hint's
// inputs, 0x102d0a50 and 0x102d0a80); either goes to every link of its node
// whose other end is a crosswalk node too (0x102f97c0), so a crossing is as
// the last told of its two ends was told. An NPC on its way to an
// interesting place waits at the near end of one told DontWalk
// (game::npc_walk_to).
class Crosswalk final : public Entity {
public:
    using Entity::Entity;

    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override;
    void save_state(formats::KvNode& out) const override;
    void load_state(World& world, const formats::KvNode& in) override;

    // Its turn among all that the map's crosswalk nodes were told (0: told
    // nothing yet), and whether that was DontWalk.
    std::uint32_t told() const { return told_; }
    bool dont_walk() const { return dont_walk_; }

private:
    std::uint32_t told_ = 0;
    bool dont_walk_ = false;
};

// The crosswalk node of `nodes` (World::find_by_class's for
// info_node_crosswalk) standing at `at`: within a unit across the ground,
// as a way's nodes are their entities' places. Null if none.
const Crosswalk* crosswalk_at(const World& world, const std::vector<EntityId>& nodes, const formats::Vec3& at);
// Whether the crossing between two crosswalk nodes is not to be walked: the
// one told last was told DontWalk (neither told anything: it is walked).
bool crossing_shut(const Crosswalk& a, const Crosswalk& b);

} // namespace openbl::sim
