#include "openbl/game/npc_voices.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/game/npc_bodies.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/sound.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::game {
namespace {

constexpr float kFloatDistance = 50.0f; // rules_tables.txt's Float_Sound_Info[0].
constexpr float kFloatPause = 5.0f;     // Float_Sound_Info[1]: seconds between floats.
constexpr int kFloatOff = 8;            // A floatfreq of 8 turns floats off (0x1027a547).
constexpr int kFloatHeardDialog = 80;   // An NPC with a dialogue floats at 80 dB.

// Whose voices these are: the troika's NPCs (humans, pedestrians, cops,
// vampires, the rats); the zombies' floats are their own (game::Zombies),
// the werewolf's and the bosses' voices too.
bool speaks(const sim::Entity& e) {
    return (disposition_idle_class(e.classname()) && !formats::iequals(e.classname(), "npc_VVampireBoss")) ||
           sim::scurrying_class(e.classname());
}

std::string name_of(const sim::Entity& e) {
    return e.targetname().empty() ? std::string(e.classname()) : std::string(e.targetname());
}

} // namespace

void NpcVoices::reset() {
    npcs_.clear();
    log_.clear();
    next_give_up_ = 0;
}

float NpcVoices::think_interval(float distance, bool in_pvs, bool in_sight, float spread) {
    if (in_sight) {
        return 0.1f;
    }
    float base = std::clamp((distance - 2048.0f) / 1365.3f, 0.1f, 3.0f);
    if (base >= 3.0f) {
        base += 0.3f * spread;
    }
    return in_pvs ? std::min(base * 3.0f, 6.0f) : std::min(base * 10.0f, 16.0f);
}

void NpcVoices::say(sim::World& world, sim::EntityId id, std::string_view name, int soundlevel) {
    if (sim::play_character_sound(world, id, name, soundlevel)) {
        if (const sim::Entity* e = world.entity(id)) {
            log_.push_back(name_of(*e) + ": " + std::string(name));
        }
    }
}

std::vector<std::string> NpcVoices::activity_sounds(const sim::World& world, std::string_view activity) {
    std::vector<std::string> out;
    if (activity.empty()) {
        return out;
    }
    for (const auto& [name, sound] : world.character_sounds()) {
        // (The feed plays its own: sim::Player's feeding.)
        if (formats::iequals(std::string_view(name).substr(0, 8), "fed_upon") ||
            formats::iequals(std::string_view(name).substr(0, 7), "feed_on")) {
            continue;
        }
        for (const std::string& a : sound.activities) {
            if (formats::iequals(a, activity)) {
                out.push_back(name);
                break;
            }
        }
    }
    return out;
}

void NpcVoices::update(sim::World& world, float time, std::mt19937& rng, const Senses& senses,
                       const std::vector<std::pair<sim::EntityId, NpcCombat::Cue>>& fight,
                       const std::vector<std::pair<sim::EntityId, NpcReactions::Cue>>& fright,
                       const std::vector<NpcActions::ActivityChange>& activities) {
    const auto roll = [&](int below, int of) { return std::uniform_int_distribution<int>(0, of - 1)(rng) < below; };
    // The activities' sounds (the scheme's activity hook, 0x101f6010, from
    // the NPC's SetActivity at 0x10272564): the old activity's stopped on
    // the voice channel, the new one's played there (volume 1, attenuation
    // 1.25), every NPC's.
    for (const NpcActions::ActivityChange& c : activities) {
        const sim::Entity* e = world.entity(c.id);
        if (!e || e->removed() || !sim::npc_character_class(e->classname())) {
            continue;
        }
        Npc& n = npcs_[c.id];
        if (n.activity_sound != 0) {
            if (world.voice(c.id) == n.activity_sound) {
                world.stop_sound(n.activity_sound);
            }
            n.activity_sound = 0;
        }
        for (const std::string& name : activity_sounds(world, c.to)) {
            if (const sim::SoundId s = sim::play_character_sound(world, c.id, name)) {
                n.activity_sound = s;
                log_.push_back(name_of(*e) + ": " + name);
            }
        }
    }
    const auto alive = [&](sim::EntityId id) {
        const sim::Entity* e = world.entity(id);
        if (!e || e->removed() || !speaks(*e)) {
            return false; // Asked of every entity: the sheet only of one that speaks.
        }
        const sim::Character* c = world.character(id);
        return c && !sim::dead(*c);
    };
    const auto owner = [&](sim::EntityId id) { return senses.owner ? senses.owner(id) : NpcOwner::Idle; };
    // The fight's barks.
    for (const auto& [id, cue] : fight) {
        if (!alive(id)) {
            continue;
        }
        switch (cue) {
        case NpcCombat::Cue::Spotted:
            // Surprised at a new enemy, one time in five (SelectIdealState,
            // 0x102ad928); then SCHED_TROIKA_START_COMBAT says
            // Target_Acquired once it has faced it 0.2 s, cutting it short.
            if (roll(20, 100)) {
                say(world, id, "surprised");
            }
            npcs_[id].acquired_at = time + 0.2f;
            break;
        case NpcCombat::Cue::Lost:
            // Its enemy forgotten: Target_Lost one time in four (0x102944c9).
            // *OpenBL's:* else Target_GiveUp, whose slot (0x10294dc0)
            // nothing calls in the original; one voice for a group that
            // gives up together (docs/scripting/voices.md#barks).
            if (roll(25, 100)) {
                say(world, id, "target_lost");
            } else if (time >= next_give_up_) {
                say(world, id, "target_giveup");
                next_give_up_ = time + kGiveUpApart;
            }
            break;
        case NpcCombat::Cue::Reacquired:
            // Found again (UpdateEnemyMemory, 0x10270a37); not while a power holds it.
            if (owner(id) != NpcOwner::Held) {
                say(world, id, "target_reacquired");
            }
            break;
        }
    }
    // The frights': Flee once a flight (0x102b03e1), Fear_Start at what hurt it.
    for (const auto& [id, cue] : fright) {
        if (alive(id)) {
            say(world, id, cue == NpcReactions::Cue::Flee ? "flee" : "fear_start");
        }
    }
    const sim::Player* player = world.player();
    for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
        const auto it = npcs_.find(id);
        if (it != npcs_.end() && it->second.acquired_at >= 0 && time >= it->second.acquired_at) {
            it->second.acquired_at = -1;
            if (alive(id) && owner(id) == NpcOwner::Fighting) {
                say(world, id, "target_acquired");
            }
        }
        if (!player || !alive(id)) {
            continue;
        }
        // Frenzied by Dementation (D_INSANE, 0x8000 of m_bfAINPCFlags):
        // Scream_Death one think in a hundred (0x102931c9), whatever it does.
        if (senses.insane && senses.insane(id)) {
            Npc& n = npcs_[id];
            if (time >= n.next_insane) {
                const formats::Vec3 at = world.entity(id)->position(), f = player->feet();
                const float distance = std::hypot(at[0] - f[0], at[1] - f[1]);
                const bool pvs = !senses.in_pvs || senses.in_pvs(id);
                const bool sight = senses.in_sight && senses.in_sight(id);
                n.next_insane =
                    time + think_interval(distance, pvs, sight, std::uniform_real_distribution<float>(0, 1)(rng));
                if (roll(1, 100)) {
                    say(world, id, "scream_death");
                }
            }
        }
        // Idle lines (GatherConditions, 0x1026ec30, each think): the Idle
        // state (idle, at a place, patrolling, following) or the Alert
        // state (looking into something), the gate's 1 and 3 (0x1027a424;
        // the game's own names, 0x1027e660: 2 is Combat, 3 Alert), not
        // gagged (spawnflag 2), not talking, held or under a power.
        // *OpenBL's:* also fighting and suspicion, the states whose mask
        // picks Idle_Agitated (Combat 0x8f, Criminal Suspicion 0x7f), which
        // the original's gate shuts out, so the line never played
        // (docs/scripting/voices.md, slip 2).
        const sim::Entity& e = *world.entity(id);
        const NpcOwner o = owner(id);
        const bool alert = o == NpcOwner::Reacting && senses.alert && senses.alert(id);
        const bool suspicious = o == NpcOwner::Reacting && senses.suspicious && senses.suspicious(id);
        const bool agitated = o == NpcOwner::Fighting || suspicious;
        const bool comforting = o == NpcOwner::Reacting && senses.comforting && senses.comforting(id);
        if (o != NpcOwner::Idle && o != NpcOwner::Visiting && o != NpcOwner::Patrolling && o != NpcOwner::Following &&
            !alert && !agitated && !comforting) {
            continue;
        }
        if (e.spawnflags() & 2) {
            continue; // SF_NPC_GAG.
        }
        Npc& n = npcs_[id];
        if (time < n.next_think) {
            continue;
        }
        const formats::Vec3 at = e.position(), f = player->feet();
        const float distance = std::sqrt((at[0] - f[0]) * (at[0] - f[0]) + (at[1] - f[1]) * (at[1] - f[1]) +
                                         (at[2] - f[2]) * (at[2] - f[2]));
        const bool pvs = !senses.in_pvs || senses.in_pvs(id);
        const bool sight = senses.in_sight && senses.in_sight(id);
        n.next_think = time + think_interval(distance, pvs, sight, std::uniform_real_distribution<float>(0, 1)(rng));
        // A float first (ShouldFloat, 0x10294070, and 0x1027a530): in the
        // Idle state alone (0x102940db, 0x102940ee), the player
        // within 50 units and not talking, its floatfreq neither 0 nor 8, 5 s
        // since its last, one time in floatfreq + 1. That think says nothing else.
        const int frequency = static_cast<int>(e.number("floatfreq"));
        if (!alert && !agitated && distance <= kFloatDistance && !senses.player_talking && frequency != 0 &&
            frequency != kFloatOff && time >= n.next_float) {
            if (std::uniform_int_distribution<int>(0, std::max(frequency, 0))(rng) == 0) {
                say(world, id, "float", e.has_dialogue() ? kFloatHeardDialog : sim::kVoiceSoundLevel);
                n.next_float = time + kFloatPause;
                continue;
            }
        }
        // Else one time in a thousand, one in 21 while comforting someone
        // (SCHED_TROIKA_COMFORT; CAI_BaseNPC_IdleSound, 0x1026ed47):
        // Idle_Agitated when its state's mask has 0x2 (fighting, suspicion),
        // else Upset when calmed (D_CALM), else Comfort while comforting,
        // else Idle_Calm.
        if (roll(1, comforting ? 21 : 1000)) {
            say(world, id,
                agitated                       ? "idle_agitated"
                : senses.calm && senses.calm(id) ? "upset"
                : comforting                   ? "comfort"
                                               : "idle_calm");
        }
    }
}

} // namespace openbl::game
