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

// The side an NPC goes round someone in its way by, kept from one step to
// the next (npc_step): choosing afresh at every step, it could change its
// mind halfway and shuffle before them.
struct NpcPass {
    sim::EntityId whom = sim::kNoEntity; // Who was in its way.
    int way = 0;      // 1: round them by its right; -1: by its left; 0: not chosen.
    int turned = 0;   // How often it has turned to the other side, the first not clear.
    bool met = false; // Set by a step that met someone.
    // One character its steps are not stopped by (npc_walk_to: who held it
    // up where no way leads round them), and whether none stops them (a
    // scripted sequence with spawnflag 4096: the original's NAV_IGNORE_NPC).
    sim::EntityId through = sim::kNoEntity;
    bool through_all = false;
};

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
    float still = 0;   // Seconds its steps have not moved it: it stands (npc_walk_to).
    // How little of its way has been left to walk so far (to where it
    // heads and on along its nodes), and of its way to the point it goes
    // round by: getting on is leaving less (npc_walk_to); < 0: not measured.
    float left = -1, detour_left = -1;
    formats::Vec3 left_goal{}; // The goal `left` was measured to.
    // The node it last came by (or left out), so that a way found again
    // does not send it back there.
    std::optional<formats::Vec3> passed;
    // Whether, held up for good (someone standing in a narrow place), it
    // gets on all the same before it gives up (npc_walk_to): by another
    // way round by the graph, if one is no more than `round_about` longer
    // (whatever its length, held up by the world), and else through
    // whoever holds it up (`pass.through`, until it is clear of them or
    // `through_until`). What it found no way past is kept off its ways
    // until `avoid_until`, and until `no_straight_until` it goes by the
    // graph though its goal is straight ahead.
    bool reroute = false;
    float round_about = 384.0f;
    NavGraph::Avoid avoid;
    float avoid_until = 0, no_straight_until = 0, through_until = 0;
    int reroutes = 0; // How often it has taken another way so.
    int throughs = 0; // How often it has gone through someone so.
    // Who held it up as it last looked for a way round and found none,
    // where they stood, and how often running it has been the same one in
    // the same place: the second time, they stand, and one that gets on
    // all the same (`reroute`) does not wait three seconds out.
    sim::EntityId held_by = sim::kNoEntity;
    formats::Vec3 held_at{};
    int held = 0;
    NpcPass pass;         // Whom it goes round, and by which side.
    float pass_until = 0; // When that is forgotten.
    // Its look along the way (npc_walk_to): when it is next taken, and
    // whether the goal was then straight ahead with nothing between.
    float next_look = 0;
    bool direct = false;
    // How far the goal was as it last stopped being straight ahead (< 0:
    // it has not), and that goal: straight ahead again it is only from
    // kNearer units nearer (npc_walk_to).
    float direct_lost = -1;
    formats::Vec3 direct_goal{};
    // How near the goal it is there all the same where the world or a prop
    // lets it no nearer (the original's goal tolerance: a hull's width for
    // an interesting place); 0: only within `reach`.
    float stops_short = 0;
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

// Where a character stands: an NPC's place, the player's feet (the player's
// entity keeps the spot the map made it at).
formats::Vec3 npc_stands(const sim::World& world, const sim::Entity& e);

// The character (an NPC or the player) in whose box `e`'s hull, wider by
// `pad` to every side, would be at `at`, on its floor (within a step and a
// crouch of its height); null for none. (World::trace's sweep of a
// character's box leaves out one the hull starts in, so no sweep along the
// ground from `at` finds them: the hull is let down on the spot from above.)
const sim::Entity* npc_standing_at(const sim::World& world, const sim::Entity& e, const formats::Vec3& at,
                                   float pad = 0.0f);

// Who holds it up on its way to `target`: the first character its hull
// meets within 64 units on it, or with nobody there one it stands against
// (within 8 units of its hull); null: the world.
const sim::Entity* npc_held_by(const sim::World& world, const sim::Entity& e, const formats::Vec3& target);

// Whether one that goes through `pass.through` is done with it: they are
// gone, 8 units clear of it, or it is `until`. Then it goes through nobody.
bool npc_through(const sim::World& world, const sim::Entity& e, NpcPass& pass, float time, float until);

// How long it goes through someone at most.
constexpr float kNpcThroughSeconds = 6.0f;

// Turns it towards `yaw` at the walkers' rate (or `turn_rate` degrees a
// second); true once it faces it.
bool npc_turn_to(sim::World& world, sim::Entity& e, float yaw, float dt, float turn_rate = 0.0f);

// A big monster at its think, moving at `v`, pushes a physics prop in its way
// aside (the Tzimisce creation's, 0x103c0160 and 0x103c05e0; the Hengeyokai's;
// the Gargoyle's). `steps_over`: not one it clears a step higher (the last
// two's); `except`: a prop left alone (the fish he is after). Returns what
// stands in its way, pushed or not; kNoEntity: nothing but the world.
sim::EntityId npc_push_obstruction(sim::World& world, sim::EntityId id, const formats::Vec3& v, bool steps_over = false,
                                   sim::EntityId except = sim::kNoEntity);

} // namespace openbl::game
