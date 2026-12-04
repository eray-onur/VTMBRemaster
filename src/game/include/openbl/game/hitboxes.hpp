#pragma once

// Hitboxes (docs/scripting/damage.md#hit-groups): a model's first hitbox
// set, posed by its bones in the world, and what a shot's line meets of
// them. The original traces its shots against them (Source's MASK_SHOT), and
// the group struck scales the damage (sk_npc_head and the rest).

#include "openbl/formats/bsp.hpp"
#include "openbl/formats/mdl.hpp"

#include <cstdint>
#include <optional>
#include <vector>

namespace openbl::game {

struct HitboxHit {
    float fraction = 1.0f;  // Along the line.
    std::int32_t group = 0; // 0 generic, 1 head, 2 chest, 3 stomach, 4/5 arms, 6/7 legs, 10 gear.
    std::int32_t bone = -1;
};

// The first of `mdl`'s hitboxes (its first set) the line from `start` to
// `end` meets, each posed by its bone in `bones` (every bone in the world, as
// the renderer gives them); nothing if it meets none, or the bones are not
// the model's.
std::optional<HitboxHit> trace_hitboxes(const formats::MdlFile& mdl, const std::vector<formats::MdlMatrix>& bones,
                                        const formats::Vec3& start, const formats::Vec3& end);

// What the group struck does to a shot's damage on an NPC (vampire.dll's
// TraceAttack, 0x10266780): the head times sk_npc_head (2), the chest,
// stomach, arms and legs times theirs (1 each), gear (10) a hundredth; the
// rest as it is.
float npc_hit_group_scale(std::int32_t group);
// The same on the player (vampire.dll's player TraceAttack, 0x10162c60):
// the head times sk_player_head (2), the chest, stomach, arms and legs
// times theirs (1 each); no gear case.
float player_hit_group_scale(std::int32_t group);

} // namespace openbl::game
