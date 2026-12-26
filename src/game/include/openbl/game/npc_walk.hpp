#pragma once

// An NPC walking to a place, as OpenBL's patrollers and scripted NPCs do
// (game::NpcPatrols, game::ScriptedSequences): straight where the way is
// clear, else by the map's node graph, looping a gait at its ground speed,
// turning at 360 degrees a second, opening the doors in its way and
// stepping round what stands in it (a door's open leaf, a chair).

#include "openbl/game/nav.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/sim/world.hpp"

#include <optional>
#include <string_view>
#include <vector>

namespace openbl::game {

// One walker's way, kept between steps.
struct NpcWalk {
    std::vector<formats::Vec3> path;
    float next_plan = 0;
    formats::Vec3 planned_for{}; // The goal its way was found for.
    // Where it heads now: the next node of its way, or the goal.
    std::optional<formats::Vec3> next;
    // A point to the side it goes by first, round something in its way.
    std::optional<formats::Vec3> detour;
    float detour_until = 0;
    float blocked = 0; // Seconds it has not got on.
    // Its look along the way (npc_walk_to): when it is next taken, and
    // whether the goal was then straight ahead with nothing between.
    float next_look = 0;
    bool direct = false;
    float steer = 0;   // Degrees its steps turn off the way (a rat's weave); 0: none.
    // How fast its gait plays, and it goes as fast with it (the original's
    // SetPlaybackAndSpeedScalar sets both, 0x1008d230: Ming Xiao's).
    float rate = 1;
    // Degrees a second it turns (its MaxYawSpeed times 10, as Source's
    // UpdateYaw turns); 0: the walkers' 360.
    float turn_rate = 0;
    // A yaw it keeps facing on the way (Source's AddFacingTarget: Ming
    // Xiao's on her way to a prop): it turns to that rather than to its way
    // and steps along its way to the side or back, its gait's move_yaw the
    // way against its facing. None: it faces its way.
    std::optional<float> facing;
    // The map's crosswalk nodes, for one that waits at crossings (an NPC on
    // its way to an interesting place,
    // docs/scripting/interesting_places.md#crossings); null: it waits at none.
    const std::vector<sim::EntityId>* crosswalks = nullptr;
    bool waiting = false; // At a crossing told DontWalk, this step.
};

// A step of `dt` seconds towards `goal`, looping `activity` (ACT_RUN where
// the model lacks it). True once within `reach` of the goal (or where the
// way ends short of it); false while walking; nullopt if no way leads
// there. `graph` null: straight lines only.
std::optional<bool> npc_walk_to(sim::World& world, NpcActions& actions, const NavGraph* graph, sim::Entity& e,
                                NpcWalk& walk, const formats::Vec3& goal, std::string_view activity, float reach,
                                float time, float dt);

// Turns it towards `yaw` at the walkers' rate (or `turn_rate` degrees a
// second); true once it faces it.
bool npc_turn_to(sim::World& world, sim::Entity& e, float yaw, float dt, float turn_rate = 0.0f);

// A big monster at its think, moving at `v`, pushes a physics prop in its way
// aside (the Tzimisce creation's, 0x103c0160 and 0x103c05e0; the Hengeyokai's).
// `steps_over`: not one it clears a step higher (the Hengeyokai's);
// `except`: a prop left alone (the fish he is after).
void npc_push_obstruction(sim::World& world, sim::EntityId id, const formats::Vec3& v, bool steps_over = false,
                          sim::EntityId except = sim::kNoEntity);

} // namespace openbl::game
