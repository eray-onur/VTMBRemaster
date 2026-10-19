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
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <string_view>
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

class NpcActions {
public:
    explicit NpcActions(const vfs::GameFileSystem& files) : files_(files) {}

    // Starts `activities` on NPC `id` at `time`, one after another, each by
    // activity name (or sequence label). An activity its model lacks is
    // skipped; false if it lacks them all. `hold`: the last stops at this
    // cycle and stays (a death). Replaces what the NPC was playing.
    bool play(sim::World& world, sim::EntityId id, const std::vector<std::string>& activities, float time,
              std::optional<float> hold = std::nullopt);
    // To `time`: moves the NPCs playing by their root motion, starts their
    // next sequences, and ends their chains.
    void update(sim::World& world, float time);
    // An NPC's answer to a melee blow from `from` (docs/scripting/melee.md#reactions):
    // - a dodge or block (`reaction` not Hit): ACT_DODGE_ATTACK_, ACT_DODGE_,
    //   ACT_BLOCK_ or ACT_BLOCK_HEAVY_ and the weapon it holds (`weapon`,
    //   its anim_prefix; the plural too, ACT_BLOCK_claws), facing the blow;
    // - hit: turned square to the side struck, a knockback the hit record
    //   names for that side (`reactions`; null or none: a small one away
    //   from the blow), a flying one being thrown, then the landing;
    // - killed: thrown down away from the blow and held on the ground
    //   (OpenBL's stand-in for the original's ragdoll).
    // Returns what it plays first; empty if its model has none of it.
    std::string react(sim::World& world, sim::EntityId id, const formats::Vec3& from, sim::DefenderReaction reaction,
                      const std::array<std::vector<std::string>, 4>* reactions, std::string_view weapon, bool killed,
                      float time, std::mt19937& rng);
    // Whether the NPC's model has a sequence for `activity`.
    bool has(const sim::World& world, sim::EntityId id, std::string_view activity);

    // What an NPC plays now, for the renderer: the sequence's label, a number
    // new with each sequence started, and the cycle it holds at.
    struct Playing {
        std::string sequence;
        std::uint32_t number = 0;
        std::optional<float> hold;
    };
    // Null: its idle.
    const Playing* playing(sim::EntityId id) const;
    bool busy(sim::EntityId id) const { return actors_.count(id) != 0; }

private:
    struct Sequence {
        std::shared_ptr<const formats::MdlFile> file;
        std::size_t index = 0;
        float duration = 0;
    };
    struct Actor {
        std::vector<Sequence> chain;
        std::size_t step = 0;
        float started = 0;     // Of the step.
        float last_cycle = 0;  // Root motion taken up to here.
        std::optional<float> hold;
        Playing playing;
    };
    std::optional<Sequence> find(const std::string& model, std::string_view activity);
    std::shared_ptr<const formats::MdlFile> load(const std::string& path);
    void start(Actor& actor, std::size_t step, float time);

    const vfs::GameFileSystem& files_;
    std::map<std::string, std::shared_ptr<const formats::MdlFile>> files_cache_;
    std::map<sim::EntityId, Actor> actors_;
    std::uint32_t number_ = 0;
};

} // namespace openbl::game
