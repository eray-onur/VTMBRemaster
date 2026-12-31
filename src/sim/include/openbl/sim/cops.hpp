#pragma once

// The cops' response to the player's crimes (docs/scripting/reactions.md#cops),
// as vampire.dll's CBasePlayer keeps it: an NPC fleeing or attacking a
// criminal act reports it (CriminalActWitnessed 0x1017f2a0: the
// Criminal_Violation line, and SpawnResponseCops 0x1017ed00), which after
// debug_response_timer_min..max seconds (5 to 7.5) becomes the response
// (0x1017ee80): one cop fewer than the act's level, at least one, unless an
// act of that level or higher was answered within debug_cop_grace_time (30
// s). In a cop wait area (events_world's copwaitarea: the shops and
// apartments) nothing is spawned: events_world fires OnCopsOutside with the
// copwaitgrace and OnCopsComing, and the map does the rest; elsewhere the
// npc_maker named CopGenerator makes them (the hubs). Cops chasing the
// player are the pursuit mode (0x1017f650, 0x1017f6e0: OnStartCopPursuitMode
// with the first, OnEndCopPursuitMode with the last), whose end starts the
// heightened alert, debug_heightened_alert_expire_time (40 s) of
// OnStartCopAlertMode and Cop_Heightened_Alert_Start, then
// OnEndCopAlertMode and Cop_Heightened_Alert_End (0x1017f900-0x1017fa14).
//
// The player is wanted (every npc_VCop hates them: IRelationType,
// 0x10372b70) during the pursuit and the alert, and for 30 seconds from when
// a response's cops were made or a cop that hates them last saw them (the
// suspect: 0x10370560); the alert's start and its end forget the suspect
// (0x103705b0). While hunters chase the player no cops are asked for
// (SpawnResponseCops's first test). What the cops do of it is the game's
// (game::Police).

#include "openbl/formats/bsp.hpp"
#include "openbl/sim/entity.hpp"

#include <algorithm>
#include <functional>
#include <optional>
#include <random>
#include <utility>
#include <vector>

namespace openbl::sim {

class World;

class CopResponse {
public:
    static constexpr double kResponseMin = 5.0, kResponseMax = 7.5; // debug_response_timer_min, _max.
    static constexpr double kGraceSeconds = 30.0;                   // debug_cop_grace_time.
    static constexpr double kAlertSeconds = 40.0;                   // debug_heightened_alert_expire_time.
    static constexpr double kSuspectSeconds = 30.0;                 // 0x10370560.
    static constexpr int kCriminalViolation = 5;                    // infobartypes.txt's Criminal_Violation.
    static constexpr int kAlertStart = 59, kAlertEnd = 60;          // Cop_Heightened_Alert_Start, _End.

    // A cop made for the player, and the scene it is sent to.
    struct Spawned {
        EntityId cop = kNoEntity;
        formats::Vec3 where{};
    };

    // NPC `npc` fled or attacked a criminal act of `level` done at `where`:
    // nothing outside a safe area (worldspawn's safearea 0); else the
    // player's Criminal_Violation line and a response asked for, or the
    // one pending raised to the level.
    void witnessed(World& world, int level, EntityId npc, const formats::Vec3& where);
    // Where a response's next cop is made (CopGenerator's, 0x10310d70: by
    // the node graph, out of the player's sight): nothing, none is made.
    // Not set (a map without a graph): where the maker stands, *OpenBL's*.
    void set_place(std::function<std::optional<formats::Vec3>(World&)> place) { place_ = std::move(place); }
    // World::advance: the response when its time comes, the alert's end.
    void advance(World& world);
    // How many cops chase the player now (the game's NpcCombat: its npc_VCops
    // fighting): the pursuit mode starts with the first and ends with the
    // last, into the heightened alert.
    void set_pursuing(World& world, int count);
    // How many hunters (npc_VHunter) chase the player now: their pursuit
    // mode (0x1017f7b0, 0x1017f830) fires OnStartHunterPursuitMode with
    // the first and OnEndHunterPursuitMode with the last, and no more (no
    // shipped map listens).
    void set_hunting(World& world, int count);

    // The player came into this map (the original's state is the player's,
    // and its arrival, 0x1017f170, forgets the wait area's cops): a wait
    // area's cops may come again, and an alert under way goes on for what
    // was left of it.
    void arrived(World& world, double alert_left);
    // The cops waiting outside a cop wait area (m_nCopsOutside, +0x1dcc):
    // those of the highest level answered there.
    int outside() const { return outside_; }
    // Seconds of the heightened alert left at `now`; below 0 with none.
    double alert_left(double now) const { return alert_ && pursuing_ == 0 ? std::max(alert_until_ - now, 0.0) : -1.0; }
    int pursuing() const { return pursuing_; }
    int hunting() const { return hunting_; }
    bool heightened() const { return alert_; }
    // A cop that hates the player sees them (CNPC_VCop's OnSeeEntity,
    // 0x10371ae0), or is made for them: all cops hate them for a while.
    void suspect(double now) { suspect_until_ = now + kSuspectSeconds; }
    bool wanted(double now) const { return now < suspect_until_ || alert_ || pursuing_ > 0; }
    // A response is due at this time (world time); below 0: none pending.
    double due() const { return due_; }
    int due_level() const { return level_; }
    // A wait area's cops are on their way (OnCopsOutside fired).
    bool coming() const { return coming_; }
    // How many cops a level brings (CopsForLevel 0x1017ec10).
    static int cops_for(int level) { return std::max(level - 1, 1); }
    // The cops made since last taken, for the game to send to the scene.
    std::vector<Spawned> take_spawned() { return std::exchange(spawned_, {}); }

private:
    void respond(World& world, int level, EntityId npc, const formats::Vec3& where);
    void fire(World& world, std::string_view output, std::string_view parameter = {});

    double due_ = -1;
    int level_ = 0;
    EntityId npc_ = kNoEntity;
    formats::Vec3 where_{};
    double grace_until_ = -1; // The grace after the last response, and the level it answered.
    int grace_level_ = 0;
    bool coming_ = false;
    int outside_ = 0;
    int pursuing_ = 0, hunting_ = 0;
    bool alert_ = false;
    double alert_until_ = -1;
    double suspect_until_ = -1;
    double told_until_ = -1; // The line told while hunters chase: not again until then.
    std::function<std::optional<formats::Vec3>(World&)> place_;
    std::vector<Spawned> spawned_;
    std::mt19937 rng_{19970101};
};

} // namespace openbl::sim
