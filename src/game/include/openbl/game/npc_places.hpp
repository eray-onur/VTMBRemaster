#pragma once

// NPCs at interesting places (docs/scripting/interesting_places.md): an NPC
// with use_interesting picks a place of its groups, walks there, turns as
// the place faces, acts as the place's type has it for the place's time,
// and goes on to another, as vampire.dll's schedules have it
// (SCHED_TROIKA_WALK_TO_INTERESTING_PLACE_SETUP, _WALK_TO_INTERESTING_PLACE,
// _DO_INTEREST_ACTIVITY). Only while nothing else has the NPC: one that
// fights, flees or is scripted gives its place up and picks anew after.

#include "openbl/game/nav.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_owner.hpp"
#include "openbl/game/npc_walk.hpp"
#include "openbl/sim/disciplines.hpp"
#include "openbl/sim/interesting_place.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include <functional>
#include <map>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace openbl::game {

// A type of place (vdata/system/interestingplacetypelist.txt): what an NPC
// plays there, each activity with its share of a hundred (the file's
// frequencies are weights, scaled to it as they are read, 0x102dcf70).
struct PlaceType {
    using Activities = std::vector<std::pair<std::string, float>>;
    std::string name;
    Activities into, activities, outof, death, talker, listener;
    // Flags' InstantDeathPreference (0x102dd0a0; without Flags, or without
    // the key, whether it has a way in, 0x102dd450): one struck here dies
    // of it (docs/scripting/interesting_places.md#deaths-at-a-place).
    bool instant_death = false;
    // One of `list` by its frequencies (0x102dd470): a number from 0 to 100
    // is taken off by each in turn, the first to bring it under 0 chosen;
    // none, `list` being empty: `leftover` (the original's is empty, which an
    // activity list takes as standing about, ACT_IDLE).
    static std::string pick(const Activities& list, std::mt19937& rng, std::string_view leftover = "ACT_IDLE");
};

class PlaceTypes {
public:
    static PlaceTypes load(const vfs::GameFileSystem& files);
    static PlaceTypes parse(std::string_view text);
    const PlaceType* find(std::string_view name) const;
    std::size_t size() const { return types_.size(); }

private:
    std::vector<PlaceType> types_;
};

// What decides whether an armed NPC has its weapon out or put away, as
// vampire.dll's CAI_BaseNPCTroika asks it (UpdateWeaponHolster, 0x102ae310)
// as its state changes, as it comes to its interesting place
// (TASK_FACE_INTEREST's start) and as it leaves one
// (docs/scripting/interesting_places.md#the-weapon-put-away).
struct NpcWeaponFacts {
    bool enemy = false;          // It has one (GetEnemy): out, whatever else.
    bool place_holsters = false; // Its place, or its patrol stop's, says holster_weapon.
    sim::NpcState state = sim::NpcState::Idle;
    bool player_known = false;   // Its closest player (m_hClosestPlayer) is set.
    bool hates_player = false;   // It hates that player (D_HT).
};
// Put away: with no enemy, at a place that says so; else idle, in a
// script, in a dialogue or oblivious, with a player it does not hate.
// Anything else: out.
bool npc_weapon_away(const NpcWeaponFacts& facts);

class NpcPlaces {
public:
    explicit NpcPlaces(const vfs::GameFileSystem& files) : types_(PlaceTypes::load(files)) {}
    explicit NpcPlaces(PlaceTypes types) : types_(std::move(types)) {}

    // Who has a hint whose OnAnimEvent its animation event 1003 fires (the
    // werewolf's: game::Werewolf::event_hint); kNoEntity for none.
    void set_event_hint(std::function<sim::EntityId(sim::EntityId)> hint) { event_hint_ = std::move(hint); }
    // Has an NPC's weapon looked at again (npc_weapon_away; true: it has
    // come to a place with holster_weapon, false: it has left one), as
    // UpdateWeaponHolster (vampire.dll 0x102ae310) runs as
    // TASK_FACE_INTEREST starts and as it leaves.
    void set_holster(std::function<void(sim::EntityId, bool)> holster) { holster_ = std::move(holster); }
    // A new map: its graph (null: straight lines only), and its graph for
    // the rat hull (the rats'; null: theirs is the other).
    void reset(const NavGraph* graph, const NavGraph* rat_graph = nullptr);

    // Every NPC with use_interesting, to `time`, `dt` seconds on. `owner`:
    // which system has an NPC (one something else has leaves its place;
    // one talked to keeps it and goes on after). `in_player_pvs`: whether
    // the player could see where an NPC stands; one that has finished at a
    // place waits to be so before it sets off again (TASK_WAIT_PVS).
    // `may_show`: whether any picture could show it there (none given: each
    // may); one that none could walks ten times a second, as the
    // original's NPCs think, and as far (OpenBL's; docs/ARCHITECTURE.md,
    // decision 9).
    void update(sim::World& world, NpcActions& actions, float time, float dt, std::mt19937& rng,
                const std::function<NpcOwner(sim::EntityId)>& owner,
                const std::function<bool(sim::EntityId)>& in_player_pvs = {},
                const std::function<bool(sim::EntityId)>& may_show = {});

    enum class Stage : std::uint8_t {
        None,   // Nowhere to be yet.
        Walk,   // On its way.
        Face,   // There, turning as the place faces.
        Into,   // The type's way into its activity (sitting down, leaning back).
        Stay,   // Its activity, for the place's time.
        Outof,  // The way out of it.
        Wait,   // Done, until the player could see it.
        Dying,  // Struck at an instant-death place: its death activity, then death.
    };
    Stage stage(sim::EntityId id) const;
    // The place it goes to or is at; kNoEntity: none.
    sim::EntityId place(sim::EntityId id) const;
    // Whether this system moves or animates it now: on its way, turning,
    // or playing something of the place's (not while it merely idles there).
    bool driving(sim::EntityId id) const;
    // Where it heads this moment, on its way.
    std::optional<formats::Vec3> waypoint(sim::EntityId id) const;
    // Whom it listens to: the talker of its place's conversation, while it
    // stays there and is not the talker itself (its m_hTargetEnt, which
    // its eyes go to); kNoEntity: no one.
    sim::EntityId listening_to(const sim::World& world, sim::EntityId id) const;
    std::vector<std::string> take_log() { return std::exchange(log_, {}); }
    const PlaceTypes& types() const { return types_; }

    // A patrol's stop (docs/scripting/patrols.md#stops-at-points): the NPC,
    // at its patrol point, acts at `place` as at any (its way in, its
    // activities for the place's time, its way out), turning first to `yaw`
    // (the point's) if the place matches orientations; then it is done and
    // game::NpcPatrols takes it on. False if `place` is no interesting
    // place of a known type. It counts as visiting while it stops.
    bool stop_at(sim::World& world, sim::EntityId npc, sim::EntityId place, float yaw);
    // Stopping on its patrol now.
    bool stopping(sim::EntityId id) const;
    // At a place, or a patrol's stop, that says holster_weapon
    // (NpcWeaponFacts::place_holsters).
    bool holster_place(const sim::World& world, sim::EntityId id) const;
    // Playing its death at a place: nothing else is to have it.
    bool dying(sim::EntityId id) const { return stage(id) == Stage::Dying; }

    static constexpr float kReach = 4.0f;       // Within this of its spot it is there.
    static constexpr float kRetryMin = 5.0f, kRetryRandom = 5.0f; // ..._WALK_TO_INTERESTING_PLACE_FAILED.
    static constexpr float kThink = 0.1f; // An NPC's think in the player's sight (a rat's failed walk retries at the next).
    static constexpr float kChangeMin = 2.0f, kChangeMax = 10.0f; // Between picks of its activity.
    static constexpr float kListenerTurn = 0.75f; // Of its turning speed, towards the talker.

private:
    struct Visitor {
        Stage stage = Stage::None;
        sim::EntityId place = sim::kNoEntity, last = sim::kNoEntity;
        formats::Vec3 spot{};
        NpcWalk walk;
        float owed = 0; // Walking unseen: the time not walked yet.
        float retry_at = 0;
        float stay_until = 0;  // The place's time is up.
        float next_change = 0; // The activity is picked again.
        float act_until = 0;   // What it plays now is over (Into, Outof, a one-shot activity).
        std::string activity;  // What it plays in Stay; empty: its own idle.
        sim::TalkMode mode = sim::TalkMode::None; // The part its activity was picked for.
        bool looping = false;
        bool acting = false;   // This system has its animation.
        std::uint32_t played = 0; // That animation (NpcActions::Playing::number).
        bool paused = false;   // Talked to: it goes on after.
        bool patrol = false;   // A patrol's stop, not a place it chose.
        bool stopped = false;  // The stop's OnNPCArrived has fired.
        float stop_yaw = 0;    // The patrol point's yaw, faced at a stop.
        bool holstered = false; // Its weapon put away for the place.
        sim::EntityId killer = sim::kNoEntity; // Dying: who struck it.
        std::optional<formats::Vec3> wander; // A zombie with no place to go: the node it shuffles to.
    };
    void leave(sim::World& world, NpcActions& actions, sim::EntityId id, Visitor& v, bool stop);
    // Tells the NPC whether a blow would be its death where it is (sim::Npc::place_death).
    void arm_death(sim::World& world, sim::EntityId id);
    bool shut_off(const sim::World& world, const sim::Entity& npc, const sim::InterestingPlace& place) const;
    sim::EntityId find_place(sim::World& world, const sim::Entity& npc, const Visitor& v, std::mt19937& rng) const;
    void start_activity(sim::World& world, NpcActions& actions, sim::EntityId id, Visitor& v, const PlaceType& type,
                        float time, std::mt19937& rng);

    PlaceTypes types_;
    const NavGraph* graph_ = nullptr;
    const NavGraph* rat_graph_ = nullptr;
    std::function<sim::EntityId(sim::EntityId)> event_hint_;
    std::function<void(sim::EntityId, bool)> holster_;
    std::vector<sim::EntityId> npcs_;
    std::size_t counted_ = 0;
    // The map's crosswalk nodes, found at the first update (docs/scripting/interesting_places.md#crossings).
    std::vector<sim::EntityId> crosswalks_;
    bool crosswalks_known_ = false;
    std::map<sim::EntityId, Visitor> visitors_;
    std::vector<std::string> log_;
};

} // namespace openbl::game
