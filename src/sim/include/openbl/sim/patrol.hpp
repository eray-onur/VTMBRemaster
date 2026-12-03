#pragma once

// NPC patrols (docs/scripting/patrols.md): a path of patrol points an NPC
// walks, set up by its inputs SetupPatrolType, FollowPatrolPath and
// ClearPatrolPath (vampire.dll 0x1029eb30, 0x1029ed90, 0x1029ef60). The
// path is the simulation's, saved with the NPC; walking it is the game's
// (game::NpcPatrols).

#include "openbl/sim/entity.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace openbl::sim {

class World;

// How the NPC goes: FOLLOW_PATROL_PATH runs, _WALK walks, _HUNT walks its
// hunting walk. None: no schedule named yet (a path only followed).
enum class PatrolKind : std::uint8_t { None, Run, Walk, Hunt };

struct PatrolPath {
    // 0: forward, round again; 1: backward, round again; 2: forward, then
    // back; 3: backward, then forward (the table at 0x1049df20).
    int type = 0;
    int repeats = 0; // Further passes after the first.
    PatrolKind kind = PatrolKind::None;
    std::vector<EntityId> points; // Patrol points (hints), at most 64.
    int index = -1;               // The point it heads for; -1: none.

    // The first point of the path's type.
    void begin();
    // On to the next point; at an end, the next pass if any is left (the
    // type turning for 2 and 3, the end point heading the way back). False:
    // the patrol is over.
    bool advance();
};

// "RepeatCount PathType Schedule", split at spaces or commas. Not ok: a
// negative repeat count (the input is dropped). A path type other than 0-3
// counts as 0, with a warning. The schedule is found as NAME, SCHED_NAME or
// SCHED_TROIKA_NAME, in any case; unknown: PatrolKind::None.
struct PatrolSetup {
    int repeats = 0;
    int type = 0;
    PatrolKind kind = PatrolKind::None;
    std::vector<std::string> warnings;
    bool ok = false;
};
PatrolSetup parse_patrol_setup(std::string_view text);

// The patrol point `group` names: the last entity made (the highest id)
// whose "hinttype" is 10000 or 800 and whose "Group" is exactly `group`
// (0x102d2840); kNoEntity if none.
EntityId find_patrol_point(const World& world, std::string_view group);

} // namespace openbl::sim
