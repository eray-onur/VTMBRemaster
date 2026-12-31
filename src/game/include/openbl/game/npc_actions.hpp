#pragma once

// What NPCs play in a fight (docs/scripting/melee.md#reactions): a knockback
// when a blow lands, a block or dodge, a fall when killed. Each is a chain of
// activities found through the NPC's model and its includes, played from
// the start; their root motion moves the NPC in the world (stopped by walls
// and other NPCs), and when the chain is over the NPC is back to its idle,
// unless its last sequence holds (a death, until there are ragdolls).

#include "openbl/formats/mdl.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace openbl::game {

// The side of an NPC a blow comes from, as the hit records' reaction slots
// count them: in front, at its right, behind, at its left (vampire.dll's
// GetKnockbackActivity).
enum class StruckSide { Front = 0, Right = 1, Back = 2, Left = 3 };
// From where the NPC stands facing `yaw` (degrees), the side `from` is on.
StruckSide struck_side(const formats::Vec3& at, float yaw, const formats::Vec3& from);
// The facing GetKnockbackActivity turns a struck NPC to: square to the blow
// on that side (facing `from`, `from` at its right, behind it, at its left).
float struck_yaw(const formats::Vec3& at, const formats::Vec3& from, StruckSide side);
// The direction a knockback activity names ("ACT_KNOCKBACK_SMALL_HIGH_BACK"
// is "BACK"): BACK, FORWARD, LEFT or RIGHT; empty if none.
std::string_view knockback_direction(std::string_view activity);

// A weapon class's activity tables in vampire.dll's order (the classes'
// ActivityLists, docs/ANIMATION.md#armed-npcs): its own suffix, then the
// tables it falls back on. The bat's: BASEBALLBAT, MELEESHARED_ONEHAND,
// KATANA; the pistols' (SMITH, GLOCK, ANACONDA, DESERTEAGLE) on PISTOL; the
// long guns' on TWOHANDED. A suffix the tables do not know: itself alone.
std::vector<std::string> weapon_tables(std::string_view suffix);

// npc_VSabbatGunman's own Celerity (docs/scripting/disciplines.md#the-sabbat-gunmens;
// CNPC_VSabbatGunman, vampire.dll 0x103a56f0, asked as its activity changes):
// one whose sequence covers more than sabbat_gunman_speed_threshold (0.1)
// units a second plays it sabbat_gunman_speed_scalar (3) times as fast, with
// sabbat_gunman_speed_trails (3) levels of the trail of copies; any other at
// its own pace. Its steps back and its circling last a third of the time
// (0x103a5650).
bool sabbat_gunman_class(std::string_view classname);
inline constexpr float kGunmanSpeed = 3.0f;
inline constexpr float kGunmanMoving = 0.1f;
// A Celerity an NPC uses itself has it move the faster too (*OpenBL's*:
// sim::Npc::quickness); a gunman no faster than his own pace.
float own_quickness(const sim::Entity& e);

class NpcActions {
public:
    explicit NpcActions(const vfs::GameFileSystem& files) : files_(files) {}

    // Starts `activities` on NPC `id` at `time`, one after another, each by
    // activity name (or sequence label). An activity its model lacks is
    // skipped; false if it lacks them all. `hold`: the last stops at this
    // cycle and stays (a death). `moving` false: played where it stands,
    // its root motion left out (an NPC's attack). Replaces what the NPC was
    // playing. `rate` (above 0): how fast it plays, its root motion and
    // events with it (the original's m_flPlaybackRate, which each new
    // sequence resets to 1 and a class may set as its activity changes:
    // Ming Xiao's hook, 0x103947b0). `from`: the first begins at this cycle,
    // what comes before it left out.
    bool play(sim::World& world, sim::EntityId id, const std::vector<std::string>& activities, float time,
              std::optional<float> hold = std::nullopt, bool moving = true, float rate = 1.0f, float from = 0.0f);
    // Keeps NPC `id` looping `activity` (running, a fighting stance) until
    // something else is played or stop(); moving it is left to the caller.
    // Unchanged if it loops that already (its rate too, as the original
    // sets it only as the activity changes). False if its model has none.
    bool loop(sim::World& world, sim::EntityId id, std::string_view activity, float time, float rate = 1.0f);
    // Starts NPC `id`'s loop of `activity` afresh, from its start, even if it
    // loops that already, and tells the change again (take_activity_changes:
    // from none). The original's ResetIdealActivity (vampire.dll 0x10289ee0):
    // m_Activity (+0xfec) set to ACT_RESET when it is that activity already,
    // then SetIdealActivity (0x10272650), so the next SetActivity is a change,
    // and the sound scheme's activity hook plays the activity's sounds again.
    bool restart_loop(sim::World& world, sim::EntityId id, std::string_view activity, float time,
                      float rate = 1.0f);
    // Back to its idle.
    void stop(sim::World& world, sim::EntityId id);
    // Playing a chain (a reaction or an attack), not a loop.
    bool reacting(sim::EntityId id) const;
    // How many times as fast as it is made what NPC `id` plays goes by the
    // NPC's own nature (sabbat_gunman_class); 1 for most.
    float own_pace(sim::EntityId id) const;
    // To `time`: moves the NPCs playing by their root motion, starts their
    // next sequences, and ends their chains.
    void update(sim::World& world, float time);
    // An NPC's answer to a melee blow from `from` (docs/scripting/melee.md#reactions):
    // - a dodge or block (`reaction` not Hit): ACT_DODGE_ATTACK_, ACT_DODGE_,
    //   ACT_BLOCK_ or ACT_BLOCK_HEAVY_ and the weapon it holds (`weapon`,
    //   its anim_prefix; the plural too, ACT_BLOCK_claws), facing the blow;
    // - hit: turned square to the side struck, a knockback the hit record
    //   names for that side (`reactions`; null or none: a small one away
    //   from the blow); a flying one throws it through the air (launch);
    // - killed: thrown the same way and held where it lands (OpenBL's
    //   stand-in for the original's ragdoll).
    // `attack_value`: the attacker's raw attack value (the weapon feat's
    // value, sim::melee_attack_value without the lethality), which throws
    // harder. Returns what it plays first; empty if its model has none of it.
    // NPCs no blow moves while they live (a Blood Boil victim's death
    // played through): react() plays nothing for them unless killed.
    void set_unmoved(std::function<bool(sim::EntityId)> unmoved) { unmoved_ = std::move(unmoved); }
    std::string react(sim::World& world, sim::EntityId id, const formats::Vec3& from, sim::DefenderReaction reaction,
                      const std::array<std::vector<std::string>, 4>* reactions, std::string_view weapon, bool killed,
                      float attack_value, float time, std::mt19937& rng);
    // A flying knockback (vampire.dll 0x102a0290): away from `from` over the
    // ground at 220 + 180 t units/s and up at 200 + 110 t, t a tenth of the
    // attack value; the NPC plays `into` (ACT_KNOCKBACK_FLYING_INTO_BACK),
    // then the flight's loop while in the air, then the landing (and getting
    // up, unless `hold`). Struck against a wall it drops there
    // (ACT_KNOCKBACK_FLYING_WALL_HIT, _FALL, _LAND).
    bool launch(sim::World& world, sim::EntityId id, const formats::Vec3& from, std::string_view into,
                float attack_value, float time, std::optional<float> hold = std::nullopt);
    // Someone a thrown NPC flew into (CAI_BaseNPCTroikaKnockbackTouch,
    // 0x1029ff40, and the flight's task, 0x102a0870;
    // docs/scripting/melee.md#knocked-over): each once a flight, never the
    // player; not of a dead one's flight, nor of one that struck a wall and
    // drops. `way`: how the thrown one flew, over the ground, 1 long.
    struct Bowled {
        sim::EntityId thrown = sim::kNoEntity, struck = sim::kNoEntity;
        formats::Vec3 way{};
    };
    std::vector<Bowled> take_bowled() { return std::exchange(bowled_, {}); }
    // Throws NPC `id`, flown into by one that is at `from` and flew `way`:
    // turned to it, along its way at a launch's speed for an attack value of
    // 1 (0x102a02cf), unless it is in the air or lying from a throw already.
    // Its damage: none. Returns what it plays; empty if nothing.
    std::string bowl(sim::World& world, sim::EntityId id, const formats::Vec3& from, const formats::Vec3& way,
                     float time);
    // Playing a knockback, a flying one too: nothing it decides for itself
    // cuts it short (the original's knockback schedules have no interrupts).
    bool knocked(sim::EntityId id) const;
    // *OpenBL's* (docs/scripting/melee.md#the-weight-of-a-blow): what NPC `id`
    // plays stands still from `time` for `seconds`, its motion and flight
    // too, then goes on from there. Nothing for one playing nothing or a loop.
    void hold(sim::EntityId id, float seconds, float time);
    bool held(sim::EntityId id, float time) const;
    // Thrown: in the air, or landed and not up yet (the original's
    // activities 0x8b to 0x93, 0x10344da0).
    bool thrown(sim::EntityId id) const;
    // When it was last thrown, by whatever threw it (the time given to
    // launch); nullopt: never.
    std::optional<float> last_thrown(sim::EntityId id) const;
    // Where a launch sends an NPC: its speed over the ground and upwards.
    static std::array<float, 2> launch_speed(float attack_value);
    // How fast `activity`'s sequence moves over the ground (its root
    // motion); 0 without one. `move_yaw`: the way it travels against its
    // facing, for a sequence blended by it (a combat move goes faster
    // sideways than forward).
    float ground_speed(const sim::World& world, sim::EntityId id, std::string_view activity, float move_yaw = 0.0f);
    // Whether the NPC's model has a sequence for `activity`.
    bool has(const sim::World& world, sim::EntityId id, std::string_view activity);
    // Whether NPC `id`'s sequence (or activity) `name` loops (its STUDIO_LOOPING
    // flag); nullopt if its model has none.
    std::optional<bool> loops(const sim::World& world, sim::EntityId id, std::string_view name);
    // A choreographed scene's extra animation models for NPC `id`, searched
    // after its own model, in order (game paths); empty: none again.
    void set_extra_models(sim::EntityId id, std::vector<std::string> models);
    // Its sequence `name` (own model, then the extra models): the file
    // holding it, its index and length.
    struct FoundSequence {
        std::shared_ptr<const formats::MdlFile> file;
        std::size_t index = 0;
        float duration = 0;
    };
    std::optional<FoundSequence> find_sequence(const sim::World& world, sim::EntityId id, std::string_view name);
    // The weapon an NPC holds, as its activities name it ("KNIFE"; empty:
    // none). From then on an activity asked of it is its weapon's where its
    // model has one, as vampire.dll's weapons translate them by their
    // activity tables (docs/ANIMATION.md#armed-npcs): ACT_IDLE is
    // ACT_IDLE_KNIFE, ACT_WALK ACT_WALK_KNIFE, ACT_AIM ACT_READY_KNIFE.
    void arm(sim::EntityId id, std::string suffix);
    // `activity` as the NPC's weapon has it, if its model has that; else empty.
    std::string weapon_activity(const sim::World& world, sim::EntityId id, std::string_view activity);
    // A sequence of the NPC's model, by label or activity as play() finds
    // it: its label, seconds per pass and whether it loops.
    struct SequenceInfo {
        std::string label;
        float duration = 0;
        bool looping = false;
    };
    std::optional<SequenceInfo> sequence(const sim::World& world, sim::EntityId id, std::string_view activity);
    // The model's sequence 0: its own first, else its includes' first, in
    // the order sequence() searches them.
    std::optional<SequenceInfo> first_sequence(const sim::World& world, sim::EntityId id);
    // The heaviest of the model's sequences for `activity` (Source's
    // SelectHeaviestSequence; the first of the heaviest).
    std::optional<SequenceInfo> heaviest(const sim::World& world, sim::EntityId id, std::string_view activity);
    // One of the model's sequences for `activity` at random by their weights
    // (Source's SelectWeightedSequence: each in turn replaces the pick with
    // a chance of its weight in the weights so far).
    std::optional<SequenceInfo> weighted(const sim::World& world, sim::EntityId id, std::string_view activity,
                                         std::mt19937& rng);

    // What an NPC plays now, for the renderer: the sequence's label, a number
    // new with each sequence started, and the cycle it holds at.
    // NPCs whose activity changed since the last call: the one its
    // sequence was found by before and now (empty: none, its idle standing
    // in). The original's SetActivity tells the character sound scheme of
    // each change (docs/scripting/voices.md#activities).
    struct ActivityChange {
        sim::EntityId id = sim::kNoEntity;
        std::string from, to;
    };
    std::vector<ActivityChange> take_activity_changes();

    struct Playing {
        std::string sequence; // Its label.
        // Its activity, when it was asked for by one: what to draw it by,
        // since shared weapon models repeat labels (stealth_success_attacker_...).
        std::string activity;
        std::uint32_t number = 0;
        std::optional<float> hold;
        float from = 0; // The cycle it began at.
        // Which way it travels against its facing, degrees, to its right
        // positive (the models' move_yaw pose parameter): a combat move's
        // strafe.
        float move_yaw = 0;
        float rate = 1; // How fast it plays (1: as authored).
        // Other pose parameters set on it (Source's SetPoseParameter: Ming
        // Xiao's hit_yaw), kept as an entity keeps them, from one sequence
        // to the next.
        std::vector<std::pair<std::string, float>> poses;
        // Flex controllers set on it by name (Source's SetFlexWeight: a grub
        // of Ming Xiao's morphing into a proxy), kept as the poses are.
        std::vector<std::pair<std::string, float>> flexes;
    };
    // The way NPC `id` travels in what it plays now (a loop started anew
    // travels forward again).
    void set_move_yaw(sim::EntityId id, float yaw);
    // A pose parameter of what NPC `id` plays now and after it, until its
    // actions end (as set_move_yaw: nothing while it idles unplayed).
    void set_pose(sim::EntityId id, std::string_view name, float value);
    // A flex controller of what NPC `id` plays now and after it, as set_pose.
    void set_flex(sim::EntityId id, std::string_view name, float value);
    // Null: its idle.
    const Playing* playing(sim::EntityId id) const;
    bool busy(sim::EntityId id) const { return actors_.count(id) != 0; }
    // Animation event 1003 (Source's SCRIPT_EVENT_FIREEVENT) as the NPCs'
    // sequences reached it since the last call: whose, and the event's
    // number (its option). An NPC at an interesting place fires the place's
    // OnAnimEvent of that number (game::NpcPlaces).
    struct ScriptEvent {
        sim::EntityId npc = sim::kNoEntity;
        int number = 0;
    };
    std::vector<ScriptEvent> take_script_events() { return std::exchange(script_events_, {}); }
    // The other animation events of the NPCs a class of its own runs (its
    // HandleAnimEvent: game::Tzimisce's sounds, pickups and throws,
    // game::TzimisceHeadClaw's shots), as their sequences reached them since
    // the last call. Only those of NPCs watched (watch_events) are kept;
    // footsteps and 1003 are not among them.
    struct ModelEvent {
        sim::EntityId npc = sim::kNoEntity;
        std::int32_t id = 0;
        std::string options;
    };
    void watch_events(sim::EntityId id) { watched_.insert(id); }
    void unwatch_events() {
        watched_.clear();
        model_events_.clear();
    }
    std::vector<ModelEvent> take_model_events() { return std::exchange(model_events_, {}); }
    // Those of the NPCs `mine` owns; the others are left for their own.
    std::vector<ModelEvent> take_model_events(const std::function<bool(sim::EntityId)>& mine) {
        std::vector<ModelEvent> out;
        std::erase_if(model_events_, [&](ModelEvent& ev) {
            if (!mine(ev.npc)) {
                return false;
            }
            out.push_back(std::move(ev));
            return true;
        });
        return out;
    }
    // A model read once (by its game path), shared with the embrace's
    // animations; null if it cannot be read.
    std::shared_ptr<const formats::MdlFile> model(const std::string& path);

private:
    struct Sequence {
        std::shared_ptr<const formats::MdlFile> file;
        std::size_t index = 0;
        float duration = 0;
        std::string activity; // Found by its activity name (empty: by label).
    };
    // A flying knockback under way.
    struct Flight {
        formats::Vec3 velocity{};
        float last = 0; // Time of the last step.
        enum class Phase { Into, Air, WallHit } phase = Phase::Into;
        bool walled = false;
        std::vector<sim::EntityId> met; // Whom it flew into.
        std::optional<Sequence> idle, land, wall_hit, wall_fall, wall_land;
    };
    struct Actor {
        std::optional<Flight> flight;
        std::string looping; // The activity looped (loop()); empty: a chain.
        bool moving = true;  // Its root motion moves it.
        bool knocked = false, thrown = false; // A knockback's; a flying one's.
        std::vector<Sequence> chain;
        std::size_t step = 0;
        float started = 0;     // Of the step.
        float last_cycle = 0;  // Root motion taken up to here.
        float event_time = 0;  // A loop's animation events fired up to here.
        float held_until = 0;  // hold()'s.
        float rate = 1;        // Playback rate: a pass of `s` takes s.duration / rate.
        float multiplier = 1;  // SetMovementMultiplier's part of it.
        float own = 1;         // The NPC's own (sabbat_gunman_class).
        float quick = 1;       // own_quickness as a loop began: another begins it anew.
        std::optional<float> hold;
        Playing playing;
    };
    std::optional<Sequence> find(const std::string& model, std::string_view activity);
    // find, for NPC `id`: its weapon's form of the activity first.
    // `activity` for NPC `e` (of `model`): a small runner's crawl, its
    // weapon's, then its own; ACT_RUN as ACT_WALK where the model has no run.
    std::optional<Sequence> find_for(const sim::Entity& e, const std::string& model,
                                     std::string_view activity);
    // `fn(file, index)` for the model's sequences, depth first through its
    // includes as the renderer finds them, until it returns true.
    template <typename Fn> void each_sequence(const std::string& model, Fn&& fn);
    // The footstep events (2050, 2051 normal; 2052, 2053 heavy) of `s` passed
    // between cycles `from` and `to` (counted from the sequence's start; a
    // loop's run past 1): their footsteps.
    void footsteps(sim::World& world, sim::EntityId id, const Sequence& s, float from, float to);
    std::vector<ScriptEvent> script_events_;
    std::vector<Bowled> bowled_;
    std::map<sim::EntityId, float> last_thrown_;
    std::set<sim::EntityId> watched_;
    std::vector<ModelEvent> model_events_;
    void start(Actor& actor, std::size_t step, float time);
    // Shows `s` from `time` (a flight's sequences).
    void show(Actor& actor, const Sequence& s, float time);
    // A flight to `time`; false once it has landed.
    bool fly(sim::World& world, sim::Entity& e, Actor& actor, float time);

    const vfs::GameFileSystem& files_;
    std::map<std::string, std::shared_ptr<const formats::MdlFile>> files_cache_;
    // find()'s answers by model and activity (lowercase): models do not change.
    std::map<std::pair<std::string, std::string>, std::optional<Sequence>> found_;
    std::map<sim::EntityId, Actor> actors_;
    std::map<sim::EntityId, std::string> armed_; // By NPC: its weapon's suffix.
    std::map<sim::EntityId, std::vector<std::string>> extra_models_; // By NPC.
    std::uint32_t number_ = 0;
    std::function<bool(sim::EntityId)> unmoved_;
    std::map<sim::EntityId, std::string> told_activity_; // take_activity_changes's last.
};

} // namespace openbl::game
