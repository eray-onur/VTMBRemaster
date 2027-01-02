#pragma once

// What NPCs do about the player's acts and noises (docs/scripting/reactions.md):
// the answers to sim::Reactions, as the original's states and schedules have
// them. Fleeing (NPC_STATE_FLEEING, SCHED_TROIKA_FLEE_AND_COWER): a run
// (ACT_PANIC_RUN) by the node graph to the node farthest from the player,
// then cowering there (ACT_COWER_INTO, ACT_COWER, facing the player) until
// the witnessed act is 20 seconds old, then up (ACT_COWER_OUTOF).
// Attacking: the fight (NpcCombat::provoke) and the relationship turned to
// hate; unarmed, it flees instead. Suspicion (NPC_STATE_CRIMINAL_SUSPICION):
// it walks up to the player and faces them a while; another act meanwhile
// is the fight. Investigating a zone (COND_INVESTIGATE_LEVEL): it walks to
// where the act was, looks about, and walks back.
//
// Noises (NPC_STATE_ALERT and its schedules, 0x102b9060, 0x102b8980): a
// noise an NPC's investigate_mode has it look into raises its alert level,
// and the level says how far it goes: 1 turns to the noise
// (SCHED_TROIKA_ALERT_TURN_TO_SOUND), 2 walks two seconds towards it and
// looks about (ALERT_STEP_TOWARDS_SOUND), 3 walks all the way
// (INVESTIGATE_SOUND); each ends with a look around and the walk back
// (ALERT_LOOK_AROUND). A gun or an impact heard is heightened at once, with
// a flinch and a run; danger (feeding, an NPC hurt or fleeing) is always
// looked into. A noise it does not look into may still have it look about
// where it stands (allow_alert_lookaround, ALERT_LOOK_AROUND_NI);
// no_alert_state hears nothing; full_investigate starts heightened.
//
// Struck (docs/scripting/reactions.md#struck): a pedestrian flees; a cop
// the player strikes fights them; anyone
// else who does not hate who struck it takes shelter out of their sight,
// looks about there, and walks back (SCHED_TROIKA_SHOT_BY_UNKNOWN).

#include "openbl/game/nav.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/sim/perception.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/reactions.hpp"
#include "openbl/sim/world.hpp"

#include <functional>
#include <map>
#include <random>
#include <string>
#include <vector>

namespace openbl::game {

class NpcReactions {
public:
    // Alert: turned to a noise. Investigating: on its way to a place (a zone's
    // act, or a noise, by its errand) and back. LookAround: looking about
    // where it stands.
    // Leaving: walking off until the player cannot see it, then gone
    // (SCHED_VCOP_WANDER_AND_VANISH).
    // Sheltering: struck by one it does not hate, out of their sight.
    enum class State { None, Fleeing, Cowering, Suspicion, Investigating, Alert, LookAround, Leaving, Sheltering };
    // What its fright gives an NPC to say, since the last call
    // (docs/scripting/voices.md#barks): Flee, a flight begun at a crime or
    // a supernatural act (the INITIAL_FLEE flag, once a flight); Fear, a
    // flight from what struck it (SCHED_TROIKA's fear of its enemy, hurt).
    enum class Cue { Flee, Fear };
    std::vector<std::pair<sim::EntityId, Cue>> take_cues() { return std::exchange(cues_, {}); }
    // What an investigation is after: the player's act in a zone (as before);
    // a noise, a step towards it (two seconds' walk) or all the way; an
    // unknown seen far off (the player), to where it stands.
    enum class Errand { Zone, Step, Sound, Sight };
    // The original's m_eAlertLevel: idle (0) to heightened (3), raised by
    // each noise looked into, never lowered until the map is left.
    static constexpr int kHeightened = 3;

    // A new map: nothing under way; `graph` (NpcCombat's) to find the way by.
    void reset(const NavGraph* graph) {
        graph_ = graph;
        npcs_.clear();
        log_.clear();
    }
    // Takes the world's reactions and the noises NPCs heard and moves the
    // NPCs' answers on to `time` (the fight clock NpcCombat runs on).
    void update(sim::World& world, NpcActions& actions, NpcCombat& combat, const sim::Player& player, float time,
                float dt, std::mt19937& rng);
    // NPC `id` struck by `by` (a blow, a shot) and not fighting for it
    // (NpcCombat::struck, asked first): what its class's SelectIdealState
    // makes of the damage conditions. A pedestrian flees (0x103a2e30); one
    // that suspected the player fights (0x102adceb), and a cop the player
    // strikes whatever it was at (0x103723f0); anyone else takes
    // shelter (from idle to NPC_STATE_ALERT, 0x102ad6bb, and there
    // SCHED_TROIKA_SHOT_BY_UNKNOWN, 0x102b8c40), or, with no_alert_state,
    // does nothing; nor does an invincible one, which had no damage. One
    // that hates `by` with nothing to fight with flees, and animals do:
    // OpenBL's.
    void struck(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::EntityId id, sim::EntityId by,
                float time);
    // NPC `id` put to flight whatever it is (a power's fear,
    // SCHED_TROIKA_D_AFRAID), but one whose fight is its own code's.
    void frighten(sim::World& world, NpcActions& actions, sim::EntityId id, float time);
    // NPC `id` put on one of the schedules these are, by name, for a script:
    // SCHED_TROIKA_FLEE_AND_COWER, _FLEE_AND_DIE, SCHED_VCOP_WANDER_AND_VANISH.
    // False for any other.
    bool schedule(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::EntityId id,
                  std::string_view schedule, float time, std::mt19937& rng);
    // NPC `id` sent to `where` at a run, heightened (a cop made for the
    // player's crime: the original tells them where the player was).
    void send(sim::World& world, NpcActions& actions, sim::EntityId id, const formats::Vec3& where, float time);
    // NPC `id` turns on the player: hating them, it fights; unarmed, it
    // runs (OpenBL's). Not the dead, nor one that flees already. `why` for
    // the log.
    void turn_on_player(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::EntityId id, float time,
                        std::string_view why);
    // NPC `id`, fighting the player and made to fear them, leaves its fight
    // and runs (the Chiropteran Marauder's ScareMinions, vampire.dll
    // 0x1038fc80). One that does not fight them runs at their sight, as any
    // that fears them.
    void scare(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::EntityId id, float time);
    // NPC `id`, made to fear the player a while and hating them again, is back
    // in its fight at once: its flight or its cowering is over (the
    // Chiropteran Marauder's RouseMinions, vampire.dll 0x1038fd40). Nothing
    // for the dead, nor one that does not hate the player.
    void rouse(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::EntityId id, float time);
    // Cop `id`, idle, wanders (docs/scripting/reactions.md#cops): to a
    // random node within 4096 units (SCHED_VCOP_WANDER_PATROL), or, to
    // vanish there if the player cannot see it, within 2048
    // (SCHED_VCOP_WANDER_AND_VANISH); 3 to 6 s there, then idle again.
    void wander(sim::World& world, NpcActions& actions, sim::EntityId id, bool vanish, float time, std::mt19937& rng);
    State state(sim::EntityId id) const {
        const auto it = npcs_.find(id);
        return it == npcs_.end() ? State::None : it->second.state;
    }
    Errand errand(sim::EntityId id) const {
        const auto it = npcs_.find(id);
        return it == npcs_.end() ? Errand::Zone : it->second.errand;
    }
    int alert_level(sim::EntityId id) const {
        const auto it = npcs_.find(id);
        return it == npcs_.end() ? 0 : it->second.alert_level;
    }
    // Whether anyone who does not fight the player is after them: looking
    // into a place they acted in, sent for them, suspecting them, or, hating
    // them, turned to or on the way to a noise of theirs or to where it saw
    // someone; not on its way back. For OpenBL's Hunted Music.
    bool searching(sim::World& world) const;
    // Whether the reactions move or turn NPC `id` now (NpcCombat leaves its
    // own turning to noises to them then).
    bool handling(sim::EntityId id) const { return state(id) != State::None; }
    // NPCs that take no notice of what they hear now (the one talked to, one
    // held): skipped by hear().
    void set_skip(std::function<bool(sim::EntityId)> skip) { skip_ = std::move(skip); }
    // NPCs held by a power, a daze or a stake: what they were at (a flight,
    // a noise looked into) waits, their body being the hold's.
    void set_held(std::function<bool(sim::EntityId)> held) { held_ = std::move(held); }
    // NPCs something else has taken from what they were at, by its state: a
    // choreographed scene its actors, a scripted_sequence or a talk one that
    // looks around or into a noise. The reaction is over at once, and lets the body be: it is the
    // taker's now, playing what the taker gave it.
    void set_taken(std::function<bool(sim::EntityId, State)> taken) { taken_ = std::move(taken); }
    // *OpenBL's:* NPCs put to flight by the player's Presence
    // (DisciplineVictims::afraid): struck, they run on.
    void set_afraid(std::function<bool(sim::EntityId)> afraid) { afraid_ = std::move(afraid); }
    // *OpenBL's:* an idle passer-by with the player's Presence about it
    // (`awed`) and the player in clear sight turns to watch them, and turns
    // back once it is over (docs/scripting/disciplines.md#presence-beyond).
    void watch(sim::World& world, sim::EntityId id, bool awed, float time, float dt);
    // An idle NPC looks around where it stands (ALERT_LOOK_AROUND_NI: 3 s
    // and up to 3 more of it, then up to 2 idle), unless something has it.
    // The idle schedule rolls for it (NpcBodies::update).
    void look_around(sim::World& world, NpcActions& actions, sim::EntityId id, float time, std::mt19937& rng);
    // What happened, one line each ("pedestrian_male flees (criminal 3)"),
    // since last taken.
    std::vector<std::string> take_log() { return std::exchange(log_, {}); }
    // Where NPC `id` is in its state, for a debug line.
    std::string describe(sim::EntityId id) const;

private:
    struct Npc {
        State state = State::None;
        Errand errand = Errand::Zone;
        formats::Vec3 goal{}, start{};
        float start_yaw = 0;
        std::vector<formats::Vec3> path;
        float next_plan = 0;
        float until = 0;    // When the state (or its phase) ends.
        bool arrived = false;
        bool returning = false;
        float look_yaw = 0; // Looking about: the way it looks now.
        float next_turn = 0;
        // Noises.
        int alert_level = 0;
        float ignore_until = 0;                   // Hears nothing until then (two seconds after a combat sound).
        sim::EntityId noise_owner = sim::kNoEntity; // Whose noise it is looking into.
        bool sent = false;                        // Sent to the player (send).
        double last_noise = -1;                   // The last noise it weighed (Awareness::heard_at).
        float next_roll = 0;                      // When it may next roll to look around.
        float line_at = 0, move_at = 0;           // When it says its line, when it sets off.
        float walk_until = 0;                     // Step: walks towards the noise until then.
        bool run = false;                         // A combat sound: at a run.
        bool vanishes = false;                    // Fleeing: gone once unseen (FLEE_AND_DIE), never cowering.
        bool wanders = false;                     // Leaving: a cop's own wandering (wander),
        bool stays = false;                       // and not to vanish.
        bool said = false;
        int phase = 0;                            // Sheltering: which of the schedule's waits.
        formats::Vec3 blow_from{};                // Sheltering: where the blow came from,
        sim::EntityId struck_by = sim::kNoEntity; // and whose it was.
        float best_distance = 0;                  // The nearest it has got to its goal, and when.
        float moved_at = 0;
        // An unknown seen (the player far off, Awareness::unknown).
        bool unknown = false;         // It has one now: seen within the last second and a half.
        bool unknown_known = false;   // Its last unknown was the player: OnUnknownVisionPlayer has fired.
        int unknown_repeats = 0;      // Times it has seen that one anew (m_iSeeUnknownRepeatSightings).
        bool unknown_ignored = false; // It lets this sighting be (IGNORE_UNKNOWN) ...
        bool unknown_shrugged = false; // ... and has had its look at it (FINISHED_IGNORE_UNKNOWN).
        // The player's Presence (OpenBL's).
        bool watching = false;        // Turned to them (watch), from facing `watch_yaw`;
        bool watch_sees = false;      // they are in clear sight, as last looked at.
        float watch_yaw = 0, watch_look = 0;
        bool awed = false;            // It lets a petty crime pass, as rolled, till then.
        float awed_until = 0;
        float unknown_run_at = 0;     // m_flSeeUnknownRunTimer: an ignored one walking up is looked into from then.
    };
    // Moves `e` towards `goal` along the graph at its `activity`'s speed;
    // true once within `reach`.
    bool go(sim::World& world, NpcActions& actions, sim::Entity& e, Npc& n, const formats::Vec3& goal,
            std::string_view activity, float reach, float time, float dt);
    void begin(sim::World& world, NpcActions& actions, sim::EntityId id, Npc& n, State state, float time);
    formats::Vec3 flee_goal(sim::World& world, sim::EntityId id, const formats::Vec3& from) const;
    bool vanish_unseen(sim::World& world, const sim::Player& player, sim::Entity& e);
    // The noises heard this update: what each NPC does about them.
    void hear(sim::World& world, NpcActions& actions, NpcCombat& combat, float time, std::mt19937& rng);
    // The player seen far off as an unknown: what each NPC does about it.
    void see_unknowns(sim::World& world, NpcActions& actions, NpcCombat& combat, const sim::Player& player, float time,
                      std::mt19937& rng);
    // The player in the sight of those that fear them: they run.
    void fear(sim::World& world, NpcActions& actions, NpcCombat& combat, float time);
    // Struck and out of sight: its run to the shelter, its waits there, the walk back.
    void shelter(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::Entity& e, Npc& n, float time,
                 float dt, std::mt19937& rng);
    // Looking about where it stands: the alert fidget if its model has it,
    // else its idle, turning now and then.
    void look_about(sim::World& world, NpcActions& actions, sim::Entity& e, Npc& n, std::string_view fidget,
                    float time, float dt, std::mt19937& rng);
    std::string name_of(const sim::Entity& e) const;

    const NavGraph* graph_ = nullptr;
    std::map<sim::EntityId, Npc> npcs_;
    std::vector<std::string> log_;
    std::vector<std::pair<sim::EntityId, Cue>> cues_;
    std::function<bool(sim::EntityId)> skip_;
    std::function<bool(sim::EntityId)> held_;
    std::function<bool(sim::EntityId)> afraid_;
    std::function<bool(sim::EntityId, State)> taken_;
};

} // namespace openbl::game
