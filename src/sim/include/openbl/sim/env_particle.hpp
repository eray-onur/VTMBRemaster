#pragma once

// env_particle switched by the map's scripts (docs/PARTICLES.md#scripted-effects):
// vampire.dll's CEnvParticle (datadesc 0x105669d4). The server keeps whether
// it is on and when it was last turned on; the client starts the effect.

#include "openbl/sim/entity.hpp"

#include <cstdint>
#include <string>

namespace openbl::sim {

class EnvParticle final : public Entity {
public:
    EnvParticle(EntityId id, formats::BspEntityPairs kv);

    void activate(World& world) override;
    // TurnOn (InputTurnOn 0x100fb7a0: on, and turned on now), TurnOff
    // (0x100fb7d0), SetParent (whom it follows: a name or !player; empty
    // none), SetAttachType, SetRateScale.
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override;
    void save_state(formats::KvNode& out) const override;
    void load_state(World& world, const formats::KvNode& in) override;

    // On ("active" 1 and not StartHidden at the start; TurnOn, TurnOff).
    bool on() const { return on_; }
    // How many times it has been turned on (m_flStartTime changing): the
    // client starts a new effect for a new one, once the last has ended.
    std::uint32_t starts() const { return starts_; }
    // On from the map's start and following no parent: the map's particle
    // renderer runs it (render::ParticleRenderer), not the scripts' path.
    // One on from the start with a parent counts as turned on once.
    bool from_start() const { return from_start_; }
    // Whom it follows (its parent, then SetParent); kNoEntity: its own place.
    EntityId attached() const { return attached_; }
    // m_nAttachType ("attach_type": 0 Origin, 1 Tree, 2 Bone, 4 HitBox,
    // 6 Attachment, 17 ModelAttachmentNoFollow...; the table at 0x10483bf0,
    // docs/scripting/disciplines.md#particles).
    int attach_type() const { return attach_type_; }
    float rate_scale() const { return rate_scale_; }

private:
    bool on_ = false;
    bool from_start_ = false;
    std::uint32_t starts_ = 0;
    EntityId attached_ = kNoEntity;
    int attach_type_ = 0;
    float rate_scale_ = 1.0f;
};

// env_steam (vampire.dll's CSteamJet, Source's: its keys Rate, Speed,
// SpreadSpeed, JetLength, Type, InitialState, StartSize, EndSize and
// m_bEmit): a jet of steam the client draws (client.dll's C_SteamJet;
// docs/PARTICLES.md#steam-jets). TurnOn, TurnOff and Toggle switch it; an
// input named after one of its keys (Rate, Speed, SpreadSpeed, JetLength,
// StartSize, EndSize) sets that key (*OpenBL's*: the Ocean House's
// logic_steamy shortens its jet so).
class EnvSteam final : public Entity {
public:
    EnvSteam(EntityId id, formats::BspEntityPairs kv);

    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override;
    void save_state(formats::KvNode& out) const override;
    void load_state(World& world, const formats::KvNode& in) override;

    bool on() const { return on_; } // m_bEmit: InitialState 1, then its inputs.

private:
    bool on_ = false;
};

} // namespace openbl::sim
