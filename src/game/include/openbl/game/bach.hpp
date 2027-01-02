#pragma once

// Bach's fight (sp_soc_4; docs/scripting/bach.md), as vampire.dll's
// CNPC_VBach picks and runs it: his rifle from his perch and the spots he
// runs to, the warning before each shot, the katana up close, his holy
// light and the teleport behind it, his shield against shots, and the
// grenades for a player hiding from him. What the simulation keeps of it is
// sim::BachState (on his sim::Npc). With the katana he fights as any NPC
// does (game::NpcCombat), asked first at the end of each melee schedule
// (choose); otherwise his own moves run him (busy).

#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/game/npc_walk.hpp"
#include "openbl/sim/bach.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"

#include <optional>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace openbl::game {

class Bach {
public:
    // A new map, or a loaded game.
    void reset();

    // His fight, to `time`. The blows: his rifle's shots and his grenades'
    // blasts reaching the player, to resolve as combat's.
    void update(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::Player& player, float time, float dt,
                std::mt19937& rng);
    // His SelectSchedule at the end of a melee schedule (NpcCombat::
    // set_chooser): true if he begins a move of his own (the holy light, or
    // the switch to his rifle), which busy() then says.
    bool choose(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::EntityId id, float time);

    // In a move of his own: combat leaves him alone.
    bool busy(sim::EntityId id) const;
    // Unable to walk (sim::BachState::can_move): NpcCombat::set_rooted.
    bool rooted(const sim::World& world, sim::EntityId id) const;

    // Whose weapon changed since the last call (a Weapon_Switch, the holy
    // light taken up and put away): the program puts the new one in his hand.
    std::vector<sim::EntityId> take_rearmed() { return std::exchange(rearmed_, {}); }
    std::vector<NpcBlow> take_blows() { return std::exchange(blows_, {}); }
    // "Bach teleports", "Bach throws a grenade from grenade_spawn_5".
    std::vector<std::string> take_log() { return std::exchange(log_, {}); }
    // Where his grenades went off since the last call (the program's
    // grenade_frag_emitter, its light over kGrenadeLight, its shake over
    // kGrenadeRadius).
    std::vector<formats::Vec3> take_bursts() { return std::exchange(bursts_, {}); }
    // Until when the player is blinded by his holy light (world time; the
    // player's m_flHolyLightEndTime, +0x13d4), 0 if never.
    double holy_light_until() const { return holy_light_until_; }
    // OpenBL's: blinded by another's (game::NpcPowers), the same way.
    void blind(double until) { holy_light_until_ = std::max(holy_light_until_, until); }
    // The player's view of it (client.dll 0x1019231d, CViewEffects): on
    // while blinded, its fades put on the world's screen (white: in over
    // 0.5 s and out to its end as it begins, in over 0.75 s as it ends).
    bool holy_light_active() const { return holy_active_; }
    // It has just begun: the view is pulled at once to face kHolyLightYaw,
    // kHolyLightPitch (PullTowardsHolyLight(1.0), applied in ApplyShake:
    // VectorAngles of (-17, -97, 10)), an offset to the view kept while it
    // lasts (the mouse still turns it; shots go where the player aims).
    bool take_holy_light_pull() { return std::exchange(holy_pull_, false); }
    static constexpr float kHolyLightYaw = 260.0566f;
    static constexpr float kHolyLightPitch = 5.7996f; // Up positive.

    // The holy light's distances by teleport state (GatherAttackConditions,
    // 0x10363db0): the player within this, hurt, he casts it.
    static float holy_light_reach(int teleport_state);
    // The first shot's wait from a new place, by teleport state
    // (TASK_VBACH_FIND_RUN_TARGET, TASK_VBACH_ARRIVED_RUN_TARGET).
    static float skip_time(int teleport_state);

    // The figures read from vampire.dll.
    static constexpr float kThink = 0.1f;            // His conditions are gathered each think.
    static constexpr float kMeleeRange = 72.0f;      // MELEE_RANGE within, else RANGED_RANGE.
    static constexpr float kSwitchPause = 0.5f;      // Between weapon switches (m_flNextWeaponSwitchTime).
    static constexpr float kSwitchWait = 1.0f;       // A switch's TASK_WAIT.
    static constexpr float kHolyLightPause = 15.0f;  // Between holy lights.
    static constexpr float kHolyLightWield = 0.6f;   // From taking it up to its flash.
    static constexpr float kShieldPause = 20.0f;     // Between shields raised when hurt;
    static constexpr float kShieldTime = 6.0f;       // each lasting this.
    static constexpr float kTeleportShieldPause = 6.0f; // A teleport's shield: the next put off this more;
    static constexpr float kTeleportShieldTime = 3.0f;  // it lasts this.
    static constexpr float kAimWait = 0.2f;          // A shot's wait: this,
    static constexpr float kAimDodge = 0.08f;        // and this a dot of the player's Defensive_Maneuvers,
    static constexpr float kAimClose = 0.1f;         // and this a dot of their Close_Combat_Melee or _Brawl;
    static constexpr float kAimWarning = 1.5f;       // the warning, then the shot this after.
    static constexpr float kCamperShot = 0.15f;      // A camper seen again is shot this soon.
    static constexpr float kNever = 1.0e9f;          // A camper hidden: the wait (and warning) put this far off.
    static constexpr float kAfterShot = 1.0f;        // After a shot, a wait of up to this.
    static constexpr float kTeleportSearch = 5000.0f; // A teleport node is looked for within this.
    static constexpr float kCamperArea = 20000.0f;   // A hiding place left and found again: |dx| times |dy| under this;
    static constexpr int kCamperReuses = 2;          // that many times, a camper.
    static constexpr float kCamperStay = 4.0f;       // Or hidden this long
    static constexpr float kCamperMove = 200.0f;     // without moving this far on either axis.
    static constexpr float kGrenadePause = 5.0f;     // Between grenades.
    static constexpr float kGrenadeFuse = 3.0f;      // A grenade goes off this after it is thrown.
    // The frag grenade's m_flDmgRadius (its Spawn, 0x103ee274): its light's
    // reach; its blast and shake reach twice it (Detonate, 0x103ef260).
    // OpenBL's: with ground this near under its point, a grenade is tossed
    // up this fast too (docs/scripting/bach.md#his-grenades).
    static constexpr float kGrenadeLedge = 64.0f;
    static constexpr float kGrenadeToss = 300.0f;
    static constexpr float kGrenadeLight = 512.0f;
    static constexpr float kGrenadeRadius = 1024.0f;
    static constexpr int kSightTraces = 10;          // His look for a camper: ten lines.
    static constexpr float kCampVolume = 1.0f;       // His lines' volume, on CHAN_VOICE,
    static constexpr int kCampLevel = 75;            // at attenuation 0.8 (soundlevel 75).

private:
    enum class Phase {
        None,       // The melee (combat's), or nothing yet.
        Switch,     // TASK_VBACH_RANGED_SWITCH / _MELEE_SWITCH, then its wait.
        HolyWield,  // SCHED_VBACH_HOLY_LIGHT: taken up, the 0.6 s wait;
        Teleport,   // SCHED_VBACH_TELEPORT (after the flash).
        Run,        // SCHED_VBACH_AFTER_TELEPORT: to his run node.
        AtTarget,   // SCHED_VBACH_AT_TARGET.
        Aim,        // SCHED_VBACH_RANGE_ATTACK1: TASK_WAIT_ATTACK_TIME;
        AfterShot,  // its shot taken, its last wait.
        Reload,     // His ranged choice's reload (combat's).
    };
    struct Conditions {
        bool sees = false;       // COND_SEE_ENEMY.
        bool visible = false;    // His ten lines: one reaches the player.
        bool holy_light = false; // COND_VBACH_HOLY_LIGHT.
        bool melee_range = false, ranged_range = false;
    };
    struct Grenade {
        sim::EntityId id = sim::kNoEntity;
        float fuse = 0;
    };
    void find(sim::World& world);
    // His GatherConditions (each think): the conditions, the camper.
    void gather(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::Player& player, sim::BachState& s,
                float time);
    void camper(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::Player& player, sim::BachState& s,
                float time);
    void throw_grenade(sim::World& world, sim::BachState& s, std::string_view spawn, float speed);
    void grenades(sim::World& world);
    void raise_shield(sim::World& world, sim::BachState& s, double now, float lasts);
    // SelectSchedule: his next schedule; false for the melee (combat's).
    bool select(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::Player& player, sim::BachState& s,
                float time, float dt, std::mt19937& rng);
    void run(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::Player& player, sim::BachState& s,
             float time, float dt, std::mt19937& rng);
    void begin_aim(sim::World& world, NpcActions& actions, const sim::Player& player, sim::BachState& s, float time);
    void begin_switch(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::BachState& s,
                      std::string_view item, float time);
    void begin_holy_light(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::BachState& s, float time);
    void teleport(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::Player& player, sim::BachState& s,
                  float time);
    // His weapon now ("additionalequipment") made the other one
    // (Weapon_Switch): false if he holds it already.
    bool wield(sim::World& world, NpcCombat& combat, std::string_view item);
    std::string held(const sim::World& world) const;
    void say(std::string what) { log_.push_back("Bach " + std::move(what)); }
    void voice(sim::World& world, const char* sound);

    bool looked_ = false;
    sim::EntityId id_ = sim::kNoEntity;
    bool engaged_ = false;  // He has the player for his enemy.
    bool katana_ = false;   // The katana in his hand: the melee is combat's.
    float next_think_ = 0;
    Conditions cond_;
    Phase phase_ = Phase::None;
    float phase_end_ = 0;
    // The aim: when the warning sounds and when the shot is due
    // (m_flWarningTime, m_flWaitFinished).
    double wait_finished_ = 0;
    std::string last_weapon_;      // Before the holy light.
    std::optional<formats::Vec3> run_to_;
    NpcWalk walk_;
    std::vector<Grenade> grenades_;
    double holy_light_until_ = 0;
    bool holy_active_ = false, holy_pull_ = false;
    std::vector<sim::EntityId> rearmed_;
    std::vector<NpcBlow> blows_;
    std::vector<std::string> log_;
    std::vector<formats::Vec3> bursts_;
};

} // namespace openbl::game
