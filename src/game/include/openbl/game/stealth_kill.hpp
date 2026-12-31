#pragma once

// A stealth kill's paired animation (docs/scripting/stealth_kills.md), as
// vampire.dll's StartGrappleAttack (type 3) sets it up: the player and the
// victim on one origin (the victim's, less its first frame's Bip01 offset
// turned to the player's facing), the victim facing away; the player plays
// ACT_SNEAKATTACK_SUCCESS_ATTACKER_<TALL|SHORT>VICTIM_<WEAPON> and the
// victim ACT_SNEAKATTACK_SUCCESS_VICTIM_<TALL|SHORT>ATTACKER_<WEAPON>, a man
// being tall and a woman short (GetGrappleSize), the weapon the player's
// melee weapon's anim_prefix in capitals (FISTS, KNIFE, KATANA, ...; both
// sequences live in the shared weapon models every character includes). The
// attacker's events 4050 ("Stealth_Kill") and 4051 bracket the original's
// cinematic camera; when its sequence ends the victim is killed (CBasePlayer
// 0x10165d90) and the hold ends, the victim left as its sequence leaves it.

#include "openbl/game/npc_actions.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"

#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace openbl::game {

class StealthKillAnimation {
public:
    // Reads its models through `models`' cache.
    explicit StealthKillAnimation(NpcActions& models) : models_(models) {}

    // The player (body model `player_model`, holding a weapon whose
    // animations are `weapon`'s: "FISTS") takes `victim`: both placed, both
    // sides started. False (nothing done) if either model lacks its side
    // (`weapon` and `weapon` + "S" are both tried), or (refused()) the
    // victim's way into the grapple refuses it: a burning ghoul croucher,
    // which burns the player instead (sim::Npc::enter_grapple; its
    // OnGrappleBegin fires otherwise).
    bool start(sim::World& world, NpcActions& actions, sim::Player& player, const std::string& player_model,
               sim::EntityId victim, std::string_view weapon, float time);
    // Each frame: what the player's body plays (by activity name: the
    // labels repeat across the shared weapon models); empty once it is over.
    // OpenBL's: the player dead, it is over at once; the victim dies with
    // them if the blow has landed, else is let go, alive, where it stood.
    struct Body {
        std::string sequence;
        std::uint32_t restart = 0;
    };
    std::optional<Body> update(sim::World& world, float time);
    bool active() const { return victim_ != sim::kNoEntity; }
    sim::EntityId victim() const { return victim_; }
    // The last start() refused by its victim.
    bool refused() const { return refused_; }
    // The deadly blow has landed: from the first event 5118 (the weapon's
    // blood) of the victim's sequence on; from halfway through the move with
    // those that have none (the fists, the tire iron, the Sheriff's sword),
    // OpenBL's.
    bool landed(float time) const { return active() && time >= started_ + lands_; }
    // The victim, once, when the attacker's sequence has ended: the caller
    // kills it (it stays as its own sequence left it).
    sim::EntityId take_killed() { return std::exchange(killed_, sim::kNoEntity); }
    // The player's facing while it lasts.
    float yaw() const { return yaw_; }
    // Between the attacker's events 4050 and 4051: the original's camera shot
    // (stealth_kill.txt) runs.
    bool shot(float time) const { return active() && time >= started_ + shot_from_ && time < started_ + shot_to_; }
    // The sequences chosen (their labels).
    const std::string& attacker_sequence() const { return attacker_sequence_; }
    const std::string& victim_sequence() const { return victim_sequence_; }

private:
    struct Found {
        std::string label, activity;
        float duration = 0;
        std::shared_ptr<const formats::MdlFile> file;
        std::size_t index = 0;
    };
    std::optional<Found> find(const std::string& model, const std::string& activity);

    NpcActions& models_;
    sim::EntityId victim_ = sim::kNoEntity, killed_ = sim::kNoEntity;
    bool refused_ = false;
    formats::Vec3 stood_{}; // Where the player stood as it began,
    formats::Vec3 victim_stood_{}; // and the victim.
    float lands_ = 0; // When the blow lands, from the start.
    float yaw_ = 0, started_ = 0, duration_ = 0, shot_from_ = 0, shot_to_ = 0;
    Body body_;
    std::string attacker_sequence_, victim_sequence_;
    std::uint32_t number_ = 0x50000000u;
};

} // namespace openbl::game
