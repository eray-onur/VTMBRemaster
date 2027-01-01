#pragma once

// env_particle switched by the map's scripts (docs/PARTICLES.md#scripted-effects):
// vampire.dll's CEnvParticle (datadesc 0x105669d4). The server keeps whether
// it is on and when it was last turned on; the client starts the effect.
// func_particle is one whose particles start in its brush (CFuncParticle,
// datadesc 0x10566ef0, its base CEnvParticle's): the same inputs.

#include "openbl/sim/entity.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace openbl::sim {

class EnvParticle final : public Entity {
public:
    EnvParticle(EntityId id, formats::BspEntityPairs kv);

    void activate(World& world) override;
    // TurnOn (InputTurnOn 0x100fb7a0: on, and turned on now), TurnOff
    // (0x100fb7d0), SetParent (whom it follows: a name or !player; empty
    // none), SetAttachType, SetRateScale, SetRampTime.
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
    // renderer runs it (render::ParticleRenderer), not the scripts' path,
    // until it is turned off or gone; a TurnOn after that is the scripts'.
    // One on from the start with a parent counts as turned on once.
    bool from_start() const { return from_start_; }
    // Whom it follows (its parent, then SetParent); kNoEntity: its own place.
    EntityId attached() const { return attached_; }
    // m_nAttachType ("attach_type": 0 Origin, 1 Tree, 2 Bone, 4 HitBox,
    // 6 Attachment, 17 ModelAttachmentNoFollow...; the table at 0x10483bf0,
    // docs/scripting/disciplines.md#particles).
    int attach_type() const { return attach_type_; }
    // In a box round the player: PlayerBox (10, to every side) or PlayerSky
    // (11, from the eyes up).
    bool round_player() const { return attach_type_ == 10 || attach_type_ == 11; }
    // m_fRateScaleTarget: what its emission rates are scaled to ("ramp_scale",
    // 1 by default; SetRateScale, InputSetRateScale 0x100fb980, below 0
    // taken as 0).
    float rate_scale() const { return rate_scale_; }
    // m_fRampTime ("ramp_time", 0 by default; SetRampTime, 0x100fba40).
    float ramp_time() const { return ramp_time_; }
    // The scale its effect emits at, at `now` (client.dll's C_EnvParticle,
    // 0x100af259): it moves toward rate_scale() by ramp_rate a second, or is
    // there at once with no ramp time. The rate is 1 at first and |1 /
    // ramp_time| from the first SetRateScale or SetRampTime on (both mark
    // m_nRampFrame, which the client's OnDataChanged, 0x100aee51, reads).
    // *OpenBL's:* it starts at its target; the original's client starts at
    // 1 and ramps down, so sm_hub_1's rain (ramp_scale 0, ramp_time 10)
    // falls for a second as the map comes in.
    float rate_scale_at(double now) const;
    // *OpenBL's* (enhanced rain, wet ground and storm sounds go by them):
    // whether it is the maps' rain, by its effect's name (rain...): one that
    // follows the player (attach types 10 and 11), or a brush of it (rain_box(): the
    // pier of the Unofficial Patch and the mods built on it). Not the ash
    // over the observatory, nor the NoPrecip boxes, which rain under roofs.
    bool rain() const { return rain_; }
    bool rain_box() const { return rain_ && !round_player(); }
    // How hard its rain falls at `now`, 0..1, 0 if it is off or hidden: its
    // rate, and for a box how many drops that makes of the room it fills
    // against the rain that follows the player.
    float rain_at(double now) const;
    // On the screen (ScreenBorder 5, ScreenBottomAndSides 7, ScreenCenter
    // 14, ScreenRandom 16).
    bool on_screen() const;
    // m_bHUDDrawThird ("hud_draw_third"): a screen effect drawn in third
    // person too (CViewRender::DrawViewModel otherwise skips it there).
    bool hud_draw_third() const { return number("hud_draw_third") != 0; }
    // env_particle_hud (its own class, vtable 0x1045685c, on CEnvParticle):
    // its Spawn (0x100fc500) removes one whose attach type is not a screen
    // type ("%s has an invalid attach type!"); its TurnOn (vtable 0x3c4,
    // 0x100fc570) first puts it on the player's view model.
    bool hud() const { return classname() == "env_particle_hud"; }

private:
    bool on_ = false;
    bool from_start_ = false;
    std::uint32_t starts_ = 0;
    EntityId attached_ = kNoEntity;
    int attach_type_ = 0;
    bool rain_ = false;
    float rate_scale_ = 1.0f;
    float ramp_time_ = 0.0f;
    // The ramp under way: from `ramp_from_` at `ramp_since_`, `ramp_rate_` a second.
    float ramp_from_ = 1.0f;
    double ramp_since_ = 0.0;
    float ramp_rate_ = 1.0f;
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

// inspection_node and inspection_brush (docs/scripting/inspection.md): the
// glints on things worth a look, vampire.dll's CInspectionNode (an
// env_particle: its factory 0x100fbef0) and CInspectionBrush (a
// func_particle: 0x100fd000, not solid). Their keys (datadescs 0x10566e84,
// 0x1056706c) are "inspection" (m_iDetectionRating: the Inspection feat the
// player needs to see one) and "start_enabled" (m_bActive, which the rule of
// inspection_glints sets again every frame, so it is not read). Every other
// input is env_particle's or every entity's: Kill, ScriptHide. A node
// follows its parent and goes once that has gone (or when it has none, as
// 0x100fc1e0 finds its parent handle empty).
class InspectionNode final : public Entity {
public:
    InspectionNode(EntityId id, formats::BspEntityPairs kv);

    void activate(World& world) override;
    void think(World& world) override;

    bool brush() const { return brush_; }
    int rating() const { return rating_; }

private:
    bool brush_ = false;
    int rating_ = 0;
};

// A glint on now, for the client to draw (each frame: the rule of
// CInspectionNode's update, 0x100fc1e0, and CInspectionBrush's, 0x100fd270,
// which ShouldTransmit runs for the player).
struct InspectionGlint {
    EntityId source = kNoEntity; // The node, the brush, or the item that glints itself.
    EntityId on = kNoEntity;     // Whose box it fills: the node's parent, the brush, the item.
    bool brush = false;          // Inspection_Brush_Emitter's, not Inspection_Emitter's.
    bool insight = false;        // A Malkavian's: the _Insight_ emitter.
    float rate = 1.0f;           // How fast its stars come, by the player's distance (SetRateScale).
    std::array<formats::Vec3, 2> box{}; // Where its stars start, in the world.
};

// The glints the player sees now. Each one's box is its entity's
// (World::entity_box: a node's parent's, measured from its middle to the
// player's eye; a brush's own); it is off from 600 units on (a brush's, 800),
// its stars' rate scaled by 1 - distance / range (at least 0.05), and only if the
// player's Inspection feat is at least its rating. A Malkavian's take the
// Insight emitters (the player's clan template is Player_Malkavian). A node
// ScriptHide hid is off. The items: as each node with rating 0 its Spawn
// gives them (item_glints).
std::vector<InspectionGlint> inspection_glints(const World& world);

// Whether an item lying about glints: the original's items spawn an
// inspection_node on themselves, of rating 0 (0x103f4400, the Spawn of
// CWeaponIGeneric and the classes under it: item_g_*, item_k_*, item_m_*,
// item_p_*), but the warrens' passkey (item_g_warrens4_passkey); and a
// weapon gets one as it is dropped (CBaseCombatWeapon's Drop, 0x10252a90:
// World::lay_item, which marks it "glints"). *OpenBL's:* the item glints
// itself rather than through a node of its own, and not while it is hidden.
bool item_glints(const Entity& item);

} // namespace openbl::sim
