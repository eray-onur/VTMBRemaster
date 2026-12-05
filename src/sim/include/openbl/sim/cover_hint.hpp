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
    // StartHintDisabled, then the EnableHint and DisableHint inputs.
    bool disabled() const { return disabled_; }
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

} // namespace openbl::sim
