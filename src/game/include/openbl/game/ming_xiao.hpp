#pragma once

// Ming Xiao's fight (ch_temple_4; docs/scripting/ming_xiao.md): what
// CNPC_VMingXiao does beyond what the simulation keeps of her (sim::Npc: her
// change, her tentacles' state, her damage). Built so far: the effects of
// her change, and what her damage leads to (the tentacles' effects, the
// severed tentacles made).

#include "openbl/sim/world.hpp"

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace openbl::game {

// Where Sever (0x10397410) puts a severed tentacle, its bone at `bone`:
// there if MING_XIAO_TENTACLE_HULL is clear there (IsAreaClear, 0x102a0fb0:
// the hull swept nowhere through the brushes and props, MASK_NPCSOLID_BRUSHONLY,
// Ming herself let through), else the first clear of eight points round it
// at the bone's height, 20 units out, then 40 and so on: (+r, +r), (+r, 0),
// (+r, -r), (0, -r), (-r, -r), (-r, 0), (-r, +r), (0, +r). The original
// looks for ever (with a warning past 32 tries); *OpenBL's:* past 1,024
// tries, the bone.
formats::Vec3 ming_xiao_severed_spot(const sim::World& world, sim::EntityId ming, const formats::Vec3& bone);

class MingXiao {
public:
    // Where a character's bone is now, as it is drawn (Source's
    // GetBonePosition); nullopt if it is not posed or has no such bone.
    using BonePosition = std::function<std::optional<formats::Vec3>(sim::EntityId, std::string_view)>;

    // A new map.
    void reset();

    // Moves her on to the world's time. `bone_position` places what her
    // severed tentacles leave (without it, or for a bone not posed, her
    // middle).
    void update(sim::World& world, const BonePosition& bone_position = {});

    // A particle effect to play: on her, over her body's bones (`tree`,
    // attach type 1), at one of them (`bone`, attach type 2) or at her
    // place (0), or at a spot in the world (`at`, the troika's 0x102c41d0:
    // a temp entity where it is put), for `seconds`.
    struct Effect {
        std::string name;
        sim::EntityId on = sim::kNoEntity;
        bool tree = false;
        float seconds = 3.0f;
        std::string bone;
        std::optional<formats::Vec3> at;
    };
    std::vector<Effect> take_effects() { return std::exchange(effects_, {}); }
    // "MingXiao2 changes into the monster", "...'s tentacle 2 is severed".
    std::vector<std::string> take_log() { return std::exchange(log_, {}); }

private:
    void severed(sim::World& world, sim::Npc& ming, int tentacle, bool made, const BonePosition& bone_position);

    std::map<sim::EntityId, double> changes_; // The change starts already seen, by Ming.
    std::vector<Effect> effects_;
    std::vector<std::string> log_;
};

} // namespace openbl::game
