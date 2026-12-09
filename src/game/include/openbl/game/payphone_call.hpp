#pragma once

// A call on a payphone (docs/scripting/feeding.md#payphones): a conversation
// with an npc_payphone is a grapple of type 5. vampire.dll's dialogue start
// (0x10178280) takes the player's weapon away (item_w_unarmed) and, its
// partner a CPayphone, StartGrappleAttack(phone, 5): the player plays
// ACT_PAYPHONE_<phase>_ATTACKER_<TALL|SHORT>VICTIM_FRONT and the receiver
// (payphonereceiver.mdl) ACT_PAYPHONE_<phase>_VICTIM_<TALL|SHORT>ATTACKER_FRONT,
// a man being tall and a woman short: PICKUP once, IDLE while the
// conversation lasts, HANGUP as it ends. Both stand on the receiver's
// origin, the player facing along its yaw: the receiver rests on its hook
// 24.5 units in front of it and is lifted to the player's ear.

#include "openbl/game/npc_actions.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"

#include <optional>
#include <string>

namespace openbl::game {

// The classes a call is made on.
bool payphone_class(std::string_view classname);

class PayphoneCall {
public:
    explicit PayphoneCall(NpcActions& models) : models_(models) {}

    // The player (body model `player_model`) picks up `phone`: placed on its
    // origin, turned along its yaw, the pickup begun. False (nothing done)
    // if the models lack the activities.
    bool start(sim::World& world, NpcActions& actions, sim::Player& player, const std::string& player_model,
               sim::EntityId phone, float time);
    // Each frame (`talking`: the conversation goes on): what the player's
    // body plays now (an activity); empty once the hangup is over.
    struct Body {
        std::string sequence;
        std::uint32_t restart = 0;
    };
    std::optional<Body> update(sim::World& world, NpcActions& actions, bool talking, float time);
    bool active() const { return phone_ != sim::kNoEntity; }
    sim::EntityId phone() const { return phone_; }
    // The player's facing while it lasts.
    float yaw() const { return yaw_; }

private:
    // ACT_PAYPHONE_<phase>_..., the player's side and the receiver's.
    std::string mine(std::string_view phase) const;
    std::string theirs(std::string_view phase) const;
    // Seconds of the player's side of `phase`; nullopt if the body lacks it.
    std::optional<float> length(std::string_view phase);
    // Both begin `phase` (the receiver looping it if `loop`).
    void begin(std::string_view phase, sim::World& world, NpcActions& actions, float time, bool loop);

    NpcActions& models_;
    sim::EntityId phone_ = sim::kNoEntity;
    std::string player_model_;
    std::string partner_size_ = "TALLVICTIM", player_size_ = "TALLATTACKER";
    float yaw_ = 0;
    enum class Phase { Pickup, Idle, Hangup } phase_ = Phase::Pickup;
    float phase_start_ = 0, phase_length_ = 0;
    Body body_;
    std::uint32_t number_ = 0x50000000u;
};

} // namespace openbl::game
