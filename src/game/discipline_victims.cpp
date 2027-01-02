#include "openbl/game/discipline_victims.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/game/npc_reactions.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/disciplines.hpp"
#include "openbl/sim/ming_xiao.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/reactions.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/sim/zombie.hpp"

#include <array>
#include <cstdlib>
#include <random>

namespace openbl::game {
namespace {

std::string name_of(const sim::World& world, sim::EntityId id) {
    const sim::Entity* e = world.entity(id);
    return e ? (e->targetname().empty() ? e->classname() : e->targetname()) : std::string("?");
}

// The schedules that are a chain on an oblivious victim (the server's,
// read with sched2.py): a way in played once, a loop while the hit
// lasts, a way out, and what follows. `act`: a supernatural act of that
// level for 2 seconds where the victim stands (TASK_SUPERNATURAL_ACT).
struct Chain {
    const char* schedule;
    const char* into;
    const char* loop;
    const char* getout;
    bool die;         // The way out is a death sequence, then TASK_DIE_DUE_TO_PLAYER.
    bool disoriented; // SCHED_TROIKA_DISORIENTED after.
    int act;
    const char* said;
    // TASK_DIE_EXPLODE_GIB instead of the plain death: the victim bursts
    // (sim::DisciplineHits::blood_explode).
    bool explode = false;
    // TASK_MAKE_OBLIVIOUS TRUE: the victim oblivious until the schedule
    // changes (sim::Npc::make_oblivious). All but Mass Hallucination's.
    bool oblivious = true;
    // The loop ends by itself: TASK_WAIT's seconds and TASK_WAIT_RANDOM's
    // (0 to that many more). 0: it lasts while its hit does.
    float wait = 0, wait_random = 0;
    // COND_LIGHT_DAMAGE, _HEAVY_DAMAGE and _REPEATED_DAMAGE interrupt it. (A
    // hit's chain is broken by its hit: ShouldRemove_OnTakeDamage.)
    bool wakes = false;
};
constexpr Chain kChains[] = {
    {"SCHED_TROIKA_D_TRANCE", "", "ACT_DISPOSITION_MESMERIZED", "", false, true, 0, "entranced"},
    {"SCHED_TROIKA_D_MESMERIZE", "", "ACT_DISPOSITION_MESMERIZED", "", false, true, 0, "mesmerized"},
    {"SCHED_TROIKA_D_HYSTERIA", "ACT_LAUGH_INTO", "ACT_LAUGH_IDLE", "ACT_LAUGH_GETOUT", false, true, 0, "laughs"},
    {"SCHED_TROIKA_D_PURGE", "ACT_VOMIT_INTO", "ACT_VOMIT_IDLE", "ACT_VOMIT_GETOUT", false, true, 2, "purges"},
    {"SCHED_TROIKA_D_RAVENS", "ACT_RAVENS_INTO", "ACT_RAVENS_IDLE", "ACT_RAVENS_OUTOF", false, false, 0,
     "beset by ravens"},
    {"SCHED_TROIKA_D_SPECTRAL_WOLVES", "ACT_SPECTRAL_WOLF_INTO", "ACT_SPECTRAL_WOLF_IDLE", "ACT_SPECTRAL_WOLF_OUTOF",
     false, false, 0, "savaged by the wolf"},
    // The escape's way out is ACT_SPECTRAL_WOLF_BREAK (until 2026-12-21
    // OpenBL played the mauling's OUTOF).
    {"SCHED_TROIKA_D_SPECTRAL_WOLVES_ESCAPE", "ACT_SPECTRAL_WOLF_INTO", "ACT_SPECTRAL_WOLF_IDLE",
     "ACT_SPECTRAL_WOLF_BREAK", false, false, 0, "fights the wolf off"},
    {"SCHED_TROIKA_D_BLOODSUCKERS_COMMUNION", "ACT_BLOODSUCKERS_COMMUNION", "", "", false, true, 0,
     "drained by the bats"},
    {"SCHED_TROIKA_SWAT_INSECTS", "ACT_PESTILENCE_INTO", "ACT_PESTILENCE_IDLE", "ACT_PESTILENCE_OUTOF", false, false,
     0, "swats at insects"},
    {"SCHED_TROIKA_D_PESTILENCE", "ACT_PESTILENCE_INTO", "ACT_PESTILENCE_IDLE", "ACT_PESTILENCE_OUTOF", true, false,
     0, "eaten by the pestilence"},
    {"SCHED_TROIKA_D_BLOODBOIL_EXPLODE", "ACT_CAULDRON_DEATH", "", "", true, false, 2, "boils", true},
    {"SCHED_TROIKA_D_SUICIDE", "ACT_CHOKING", "", "", true, false, 2, "chokes"},
    {"SCHED_TROIKA_D_VISION_OF_DEATH", "ACT_VISION_OF_DEATH", "", "", true, false, 0, "sees death"},
    {"SCHED_TROIKA_D_MASS_HALLUCINATION", "", "ACT_IDLE", "", false, false, 0, "hallucinates", false, false},
    // No shipped power names these; the mods' do (Bloodlines Prelude I's
    // Divine Light blinds with the first, the Unofficial Patch's others).
    {"SCHED_TROIKA_DO_BLOODYEYE_ACTIVITY", "ACT_BLEEDINGEYES_INTO", "ACT_BLEEDINGEYES_IDLE", "ACT_BLEEDINGEYES_GETOUT",
     false, true, 0, "blinded"},
    {"SCHED_TROIKA_DO_VOMIT_ACTIVITY", "ACT_VOMIT_INTO", "ACT_VOMIT_IDLE", "ACT_VOMIT_GETOUT", false, true, 0,
     "vomits"},
    {"SCHED_TROIKA_DO_THEFTOFVITAE_ACTIVITY", "ACT_THEFTPAIN_INTO", "ACT_THEFTPAIN_IDLE", "ACT_THEFTPAIN_GETOUT", false,
     true, 0, "drained"},
    {"SCHED_TROIKA_DO_HAUNTING_ACTIVITY", "ACT_SOBBING_INTO", "ACT_SOBBING_IDLE", "ACT_SOBBING_GETOUT", false, true, 0,
     "sobs"},
    {"SCHED_TROIKA_DO_MADNESS_ACTIVITY", "ACT_MADNESS_INTO", "ACT_MADNESS_IDLE", "ACT_MADNESS_GETOUT", false, true, 0,
     "maddened"},
    {"SCHED_TROIKA_DO_DANCE_ACTIVITY", "", "ACT_DANCE", "", false, false, 0, "dances", false, false},
    // The knockout (schedule 250; the Faint input, 0x1029f250): TASK_KNOCKOUT
    // (0x102a3339) falls asleep, ACT_SLEEP_IDLE for TASK_WAIT 60 and
    // TASK_WAIT_RANDOM 120, TASK_UNKNOCKOUT (0x102a3364, 0x102ab045) gets up
    // and then plays ACT_DISORIENTED. No interrupts.
    {"SCHED_TROIKA_KNOCKOUT", "ACT_SLEEP_FALL_INTO", "ACT_SLEEP_IDLE", "ACT_SLEEP_GETUP", false, true, 0,
     "knocked out", false, true, 60.0f, 120.0f},
    // The one fed on, let go with blood left (schedule 251, forced by
    // FeedInterrupt at 0x1033abf0; the game's code uses it nowhere else):
    // TASK_MAKE_OBLIVIOUS TRUE, D_IS_BUSY, DONT_INVESTIGATE, NO_DIALOG,
    // ACT_DISPOSITION_MESMERIZED for TASK_WAIT 30 and TASK_WAIT_RANDOM 120.
    // Nothing follows: no disoriented end, as the powers' trances have.
    {"SCHED_TROIKA_MESMERIZED", "", "ACT_DISPOSITION_MESMERIZED", "", false, false, 0, "dazed", false, true, 30.0f,
     120.0f, true},
};

// The chains with summoned creatures copying the victim (game::CopyProps):
// their TASK_ACTIVITY_COPY_PROP_* (the troika's start cases 0x13e to
// 0x144). The spawn comes before the way in; _SET_RANDOM 0 and _FADEOUT
// before the way out (none for the bats); _CLEAR after it.
struct Copies {
    const char* schedule;
    const char* model;
    int count;      // _SET_COUNT.
    bool random;    // _SET_RANDOM 1.
    float forward;  // _FORWARD.
    float colour;   // _NIVBED_COLOR.
    float fade;     // _FADEOUT's seconds.
};
constexpr Copies kCopies[] = {
    {"SCHED_TROIKA_D_RAVENS", "models/character/monster/Animalism_raven/Animalism_Raven.mdl", 5, true, 0, 0, 1.0f},
    {"SCHED_TROIKA_D_SPECTRAL_WOLVES", "models/character/monster/wolf_form/Wolf_Form.mdl", 1, false, 18, 0, 3.0f},
    {"SCHED_TROIKA_D_SPECTRAL_WOLVES_ESCAPE", "models/character/monster/wolf_form/Wolf_Form.mdl", 1, false, 0, 0,
     1.833f},
    {"SCHED_TROIKA_D_BLOODSUCKERS_COMMUNION", "models/character/monster/Animalism_bat/Animalism_bat.mdl", 1, false, 0,
     4, 0},
};

// The hit table a hit was given, from its power (nullptr if gone).
const formats::DisciplineBlock* hit_block(const sim::World& world, const sim::DisciplineHit& hit) {
    if (!world.rules()) {
        return nullptr;
    }
    for (const formats::DisciplineTarget& p : world.rules()->discipline_targets) {
        if (formats::iequals(p.internal_name, hit.power)) {
            return p.hit(hit.table);
        }
    }
    return nullptr;
}

// How the staked stand (OpenBL's): the victim's part of the cut stake's
// stealth kill, from just after the stake goes in (its event 5118 at 0.18, blood
// at the head) until it is arched back, stopped there with its feet on the
// floor. Men and women have it; whoever has not stands as they were.
constexpr const char* kStakedPose = "ACT_SNEAKATTACK_SUCCESS_VICTIM_TALLATTACKER_STAKE";
constexpr float kStakedPoseFrom = 0.19f; // Its cycles: 1.5 s of it.
constexpr float kStakedPoseAt = 0.6f;

const Copies* copies_of(std::string_view schedule) {
    for (const Copies& c : kCopies) {
        if (formats::iequals(schedule, c.schedule)) {
            return &c;
        }
    }
    return nullptr;
}

const Chain* chain_of(std::string_view schedule) {
    for (const Chain& chain : kChains) {
        if (formats::iequals(schedule, chain.schedule)) {
            return &chain;
        }
    }
    return nullptr;
}

} // namespace

void possess(sim::World& world, NpcCombat& combat, sim::EntityId victim, sim::EntityId caster) {
    auto* npc = dynamic_cast<sim::Npc*>(world.entity(victim));
    const sim::Entity* by = world.entity(caster);
    if (!npc || !by) {
        return;
    }
    // Its enemy, when it hated it, and the caster no longer its enemies
    // (0x102c51b0 to 0x102c5200): its fight forgotten.
    combat.forget(victim);
    // Fists, when it holds no weapon (the troika's vtable slot 0x4c0).
    if (!combat.armed(world, victim)) {
        npc->set_value("additionalequipment", "item_w_fists");
        combat.refit(world, victim);
    }
    const sim::Player* p = world.player();
    const bool player = p && caster == p->id();
    if (player) {
        npc->set_value("player_reaction", "D_LI 99");
    }
    npc->input(world, "SetFollowerBoss", player ? std::string("!player") : std::string(by->targetname()), caster,
               caster);
    npc->input(world, "SetFollowerType", "Combat", caster, caster);
    npc->set_value("will_talk", "0");
}

bool DisciplineVictims::begin(sim::World& world, NpcActions& actions, NpcCombat& combat, NpcReactions& reactions,
                              const sim::DisciplineHit& hit, float time) {
    // A power aimed at a staked one brings it to, as any hit but the
    // finishing blow does; Presence, laid on whoever is near, does not.
    if (staked(hit.target) && !hit.aura) {
        if (auto* npc = dynamic_cast<sim::Npc*>(world.entity(hit.target))) {
            npc->set_staked(false);
        }
        log_.push_back(name_of(world, hit.target) + " comes to (" + hit.name + ")");
        actions.stop(world, hit.target);
        victims_.erase(hit.target);
    }
    start(world, actions, combat, reactions, hit, time);
    if (hit.flinch) {
        const sim::Entity* e = world.entity(hit.target);
        const sim::Entity* by = world.entity(hit.caster);
        if (e && by && hit.caster != hit.target) {
            const formats::Vec3 at = e->position(), from = by->position();
            world.flinch(hit.target, {at[0] - from[0], at[1] - from[1], at[2] - from[2]});
        }
    }
    return knock_back(world, actions, combat, hit, time);
}

bool DisciplineVictims::knock_back(sim::World& world, NpcActions& actions, NpcCombat& combat,
                                   const sim::DisciplineHit& hit, float time) {
    // The two schedules set the knockback themselves
    // (TASK_SET_KNOCKBACK_ACTIVITY ACT_KNOCKBACK_SMALLLOW,
    // TASK_MELEE_KNOCKBACK), whatever side it was struck from; a hit's
    // Knockback picks it by the side (0x10344f80, with 0 and 1: the table at
    // 0x10579690), and not for a template with Disallow_Knockbacks.
    const bool scheduled = formats::iequals(hit.schedule, "SCHED_TROIKA_D_BLOODSHOT_KNOCKBACK") ||
                           formats::iequals(hit.schedule, "SCHED_TROIKA_D_BURROWING_BEETLE");
    const sim::Entity* e = world.entity(hit.target);
    const sim::Entity* by = world.entity(hit.caster);
    const sim::Character* c = world.character(hit.target);
    if ((!scheduled && !hit.knockback) || !e || !by || hit.caster == hit.target || !c || sim::dead(*c) ||
        (!scheduled && !c->knockbacks) || (world.player() && world.player()->id() == hit.target) ||
        sim::zombie_class(e->classname()) || sim::werewolf_class(e->classname()) ||
        sim::tzimisce_creation_class(e->classname()) || sim::ming_xiao_tentacle_class(e->classname())) {
        return false;
    }
    static const std::array<std::vector<std::string>, 4> kLow = {
        {{"ACT_KNOCKBACK_SMALLLOW"}, {"ACT_KNOCKBACK_SMALLLOW"}, {"ACT_KNOCKBACK_SMALLLOW"}, {"ACT_KNOCKBACK_SMALLLOW"}}};
    static const std::array<std::vector<std::string>, 4> kBySide = {{{"ACT_KNOCKBACK_SMALL_LOW_BACK"},
                                                                     {"ACT_KNOCKBACK_SMALL_HIGH_LEFT"},
                                                                     {"ACT_KNOCKBACK_SMALL_HIGH_FORWARD"},
                                                                     {"ACT_KNOCKBACK_SMALL_HIGH_RIGHT"}}};
    combat.interrupt(hit.target);
    if (actions.react(world, hit.target, by->position(), sim::DefenderReaction::Hit, scheduled ? &kLow : &kBySide, {},
                      false, 0.0f, time, world.sound_rng())
            .empty()) {
        return false;
    }
    // Its chain's loop (Presence's trance) after it. OpenBL's: the
    // original's knockback takes the schedule's place (0x102a0230 after
    // 0x101de9bd), and the trance it asked for is not seen.
    if (const auto v = victims_.find(hit.target); v != victims_.end() && v->second.phase == Phase::Loop) {
        v->second.phase = Phase::Into;
        v->second.until = time + kKnockedMost;
    }
    if (!scheduled) {
        log_.push_back(name_of(world, hit.target) + " knocked back (" + hit.name + ")");
    }
    return true;
}

// An effect block's Gesture_Anim over whoever it is applied to (0x101dea19),
// for its Gesture_Duration. A hit's own block and its end's are applied by the
// same code (0x101de660). The shipped files have it in OnEnd alone; the mods'
// powers cast one back at the player for the gesture of casting (Use_Spell).
void DisciplineVictims::gesture(sim::World& world, const formats::DisciplineBlock& block, sim::EntityId target) {
    const std::string_view name = block.field("Gesture_Anim");
    const sim::Player* player = world.player();
    const sim::Character* c = player && player->id() == target ? player->character() : world.character(target);
    if (name.empty() || !c || sim::dead(*c)) {
        return;
    }
    gestures_.push_back({target, std::string(name), world.time(),
                         static_cast<float>(std::atof(std::string(block.field("Gesture_Duration")).c_str()))});
}

void DisciplineVictims::start(sim::World& world, NpcActions& actions, NpcCombat& combat, NpcReactions& reactions,
                              const sim::DisciplineHit& hit, float time) {
    const std::string& s = hit.schedule;
    const std::string who = name_of(world, hit.target);
    const sim::Entity* e = world.entity(hit.target);
    if (formats::iequals(hit.npc_flag, "D_CALM") && e) {
        calm_.insert(hit.target);
    }
    // The hit table's Clear_Copy_Prop and Expression (applied with the hit,
    // 0x101de6a5 and 0x101de9e8): its creatures gone; the expression on its
    // face for the hit's rolled duration (SetExpression 0x10106580, fading
    // in and out over 0.15 s at full weight; Hysteria's Smile, Vision of
    // Death's Scared, its duration -1 for good).
    if (const formats::DisciplineBlock* table = e ? hit_block(world, hit) : nullptr) {
        if (std::atoi(std::string(table->field("Clear_Copy_Prop")).c_str()) != 0) {
            copies_.clear(hit.target);
        }
        if (const std::string_view x = table->field("Expression"); !x.empty()) {
            expressions_[hit.target] = {std::string(x), hit.until};
        }
        gesture(world, *table, hit.target);
    }
    if (s.empty() || !e) {
        return;
    }
    // Killed by what struck it (Blood Strike's bolt): no schedule for the
    // dead; it falls (the program's ragdoll).
    if (const sim::Character* c = world.character(hit.target); c && sim::dead(*c)) {
        return;
    }
    // Blood Boil on Ming Xiao's brood: their TranslateSchedule makes it
    // their own (docs/scripting/ming_xiao.md#blood-boil). A proxy's
    // (0x10394570: SCHED_VMING_XIAO_D_BLOODBOIL_EXPLODE) is game::MingXiao's.
    // A severed tentacle's (SCHED_VMING_XIAO_TENTACLE_D_BLOODBOIL_EXPLODE):
    // TASK_MAKE_OBLIVIOUS, D_IS_BUSY, DONT_INVESTIGATE, NO_DIALOG,
    // NOT_FEEDABLE, SET_DYING, PRESERVE_PATH, STOP_MOVING, SUPERNATURAL_ACT
    // 2, then TENTACLE_FORCED_DEATH (0x1039ea60): its own death
    // (game::MingXiaoTentacle's), not the boil's burst.
    if (formats::iequals(s, "SCHED_TROIKA_D_BLOODBOIL_EXPLODE")) {
        if (auto* npc = dynamic_cast<sim::Npc*>(world.entity(hit.target));
            npc && (npc->ming_xiao() || npc->ming_xiao_tentacle())) {
            if (npc->ming_xiao_tentacle() && !npc->ming_xiao_tentacle()->played_death_anim) {
                npc->make_oblivious(world);
                if (const sim::Player* p = world.player()) {
                    const bool players = hit.caster == p->id();
                    world.reactions().add_static_act({true, npc->position(), 2, world.time() + 2.0,
                                                      players ? p->id() : sim::kNoEntity, hit.target, 0, players});
                }
            }
            sim::ming_xiao_blood_boil(world, *npc);
            log_.push_back(who + " boils (" + hit.name + ")");
            return;
        }
    }
    // Mesmerize's and Brainwipe's TASK_DISCONNECT_FROM_SQUAD (0x102a5370),
    // the hit's DoPossession (0x102c5200) and its DoFrenzy (Berserk's and
    // Bedlam's, 0x102c5310) cut it off from its squad
    // (docs/scripting/squads.md), with the flag D_DISCONNECT_SQUAD that the
    // hit's end looks for.
    if (formats::iequals(s, "SCHED_TROIKA_D_MESMERIZE") || formats::iequals(s, "SCHED_TROIKA_D_BRAINWIPE") ||
        hit.possession || hit.frenzy) {
        world.squads().disconnect(hit.target);
        cut_off_.insert(hit.target);
    }
    // The ones that are no chain.
    if (formats::iequals(s, "SCHED_TROIKA_D_BLOODSHOT_KNOCKBACK") ||
        formats::iequals(s, "SCHED_TROIKA_D_BURROWING_BEETLE")) {
        // Struck by the player: as by a blow (docs/scripting/reactions.md#struck).
        const sim::EntityId by = world.player() ? world.player()->id() : sim::kNoEntity;
        combat.struck(world, hit.target, by);
        reactions.struck(world, actions, combat, hit.target, by, time);
        // Oblivious for the knockback (its TASK_MAKE_OBLIVIOUS TRUE): while
        // it plays (knock_back, update).
        if (auto* npc = dynamic_cast<sim::Npc*>(world.entity(hit.target))) {
            if (knocked_.emplace(hit.target, 0.0f).second) {
                npc->make_oblivious(world);
            }
            knocked_[hit.target] = time + kKnockedMost;
        }
        log_.push_back(who + " knocked back (" + hit.name + ")");
        return;
    }
    if (formats::iequals(s, "SCHED_TROIKA_D_AFRAID")) {
        if (hit.aura && hit.until >= 0) {
            combat.forget(hit.target); // Its fight, till it is over (afraid).
            afraid_.insert(hit.target);
        }
        reactions.frighten(world, actions, hit.target, time);
        log_.push_back(who + " afraid (" + hit.name + ")");
        return;
    }
    if (formats::iequals(s, "SCHED_TROIKA_D_BERSERK")) {
        combat.provoke(world, hit.target);
        log_.push_back(who + " berserk (" + hit.name + ")");
        return;
    }
    if (formats::iequals(s, "SCHED_TROIKA_D_BRAINWIPE")) {
        // TASK_DISCONNECT_FROM_SQUAD, and the hit's calm: it forgets its fight.
        combat.forget(hit.target);
        log_.push_back(who + " forgets (" + hit.name + ")");
        return;
    }
    if (formats::iequals(s, "SCHED_TROIKA_D_POSSESSION")) {
        // The hit's DoPossession, then SCHED_TROIKA_FOLLOW: following the
        // caster, broken off for the enemies it sees.
        possess(world, combat, hit.target, hit.caster);
        possessed_.insert(hit.target);
        actions.stop(world, hit.target);
        log_.push_back(who + " possessed, follows " + name_of(world, hit.caster) + " (" + hit.name + ")");
        return;
    }
    if (!start_chain(world, actions, combat, hit.target, s, hit.name, time)) {
        log_.push_back(who + ": " + s + " not built (" + hit.name + ")");
    }
}

bool DisciplineVictims::start_chain(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::EntityId target,
                                    const std::string& schedule, const std::string& name, float time) {
    const std::string who = name_of(world, target);
    const sim::Entity* e = world.entity(target);
    const sim::Player* p = world.player();
    const Chain* found = chain_of(schedule);
    if (!e || !found) {
        return false;
    }
    sim::DisciplineHit hit;
    hit.target = target;
    hit.name = name;
    {
        const Chain& chain = *found;
        Victim v;
        v.name = hit.name;
        v.oblivious = true;
        v.after = chain.die ? After::Die : chain.disoriented ? After::Disoriented : After::None;
        v.explode = chain.explode;
        v.wakes = chain.wakes;
        v.loop_activity = chain.loop;
        v.getout_activity = chain.getout;
        // Pestilence's TASK_BURN_MODEL and TASK_DROP_ALL_WEAPONS after the way in.
        v.burns = formats::iequals(schedule, "SCHED_TROIKA_D_PESTILENCE");
        if (chain.wait > 0) {
            v.lasts = chain.wait +
                      std::uniform_real_distribution<float>(0.0f, chain.wait_random)(world.sound_rng());
        }
        // TASK_KNOCKOUT's flags (0x440a0000: SLEEPING, NO_DIALOG,
        // DONT_INVESTIGATE, ONE_HIT_KILL), until TASK_UNKNOCKOUT is over.
        v.knockout = formats::iequals(schedule, "SCHED_TROIKA_KNOCKOUT");
        combat.interrupt(hit.target);
        if (chain.act > 0 && p) {
            // (*OpenBL's:* another's power is not the player's offence.)
            const bool players = hit.caster == p->id();
            world.reactions().add_static_act({true, e->position(), chain.act, world.time() + 2.0,
                                              players ? p->id() : sim::kNoEntity, hit.target, 0, players});
        }
        // The way in, held at its end when it is the whole and a death
        // (TASK_PLAY_DEATH_SEQUENCE). Blood Boil's is a plain
        // TASK_PLAY_SEQUENCE played through (ACT_CAULDRON_DEATH, 6.2 s), the
        // burst when it is over.
        const bool whole = *chain.loop == 0 && *chain.getout == 0;
        const bool held = whole && chain.die && !chain.explode;
        if (*chain.into != 0 &&
            actions.play(world, hit.target, {chain.into}, time, held ? std::optional<float>(1.0f) : std::nullopt)) {
            v.phase = Phase::Into;
            if (held) {
                v.until = time + 4.0f; // Held at its end: death by then.
            } else if (chain.explode) {
                // Played through (ACT_CAULDRON_DEATH, 6.2 s), the burst at
                // its end whatever else plays meanwhile (a frenzy's blows
                // until 2026-12-09 cut it short: it burst as the flinch
                // ended).
                const auto info = actions.sequence(world, hit.target, chain.into);
                v.until = time + (info && info->duration > 0 ? info->duration : 6.2f);
                v.timed = true;
            }
        } else if (*chain.loop != 0) {
            v.phase = Phase::Loop;
            v.loop_until = v.lasts >= 0 ? time + v.lasts : -1.0f;
            if (!actions.loop(world, hit.target, chain.loop, time)) {
                actions.stop(world, hit.target);
            }
        } else {
            // Nothing to play: straight to what follows.
            v.phase = Phase::Into;
            v.until = time;
        }
        log_.push_back(who + " " + chain.said + " (" + hit.name + ")");
        if (const Copies* c = copies_of(schedule)) {
            v.copy_fade = c->fade;
            copies_.spawn(world, hit.target, {c->model, c->count, c->random, c->forward, c->colour}, time);
        } else {
            copies_.clear(hit.target);
        }
        if (v.knockout) {
            if (auto* npc = dynamic_cast<sim::Npc*>(world.entity(hit.target))) {
                npc->set_one_hit_kill(true);
                knocked_out_.insert(hit.target);
            }
        }
        victims_[hit.target] = std::move(v);
        // Its TASK_MAKE_OBLIVIOUS TRUE. A chain after another keeps the
        // hold (the original lets it go at the change and makes it again).
        if (chain.oblivious && chain_held_.insert(hit.target).second) {
            if (auto* npc = dynamic_cast<sim::Npc*>(world.entity(hit.target))) {
                npc->make_oblivious(world);
            }
        }
    }
    return true;
}

void DisciplineVictims::falter(const sim::World& world, sim::EntityId id) {
    gestures_.push_back({id, "ACT_PRESENCE_DAZED", world.time(), kFalter});
}

void DisciplineVictims::end(sim::World& world, NpcActions& actions, NpcCombat& combat, const sim::DisciplineHit& hit,
                            float time) {
    // Presence's plain hit holds nobody, so its end lets nobody go: a trance
    // or a fright that took its place begins before this end is told.
    const bool held_nobody = hit.aura && hit.schedule.empty();
    if (hit.aura && formats::iequals(hit.schedule, "SCHED_TROIKA_D_AFRAID")) {
        afraid_.erase(hit.target);
    }
    // Back in its squad, at any end of its hit (0x101def94).
    if (!held_nobody && cut_off_.erase(hit.target) != 0) {
        world.squads().reconnect(hit.target);
    }
    // The end's block (OnEnd, or OnInterrupt when broken) applied as a hit
    // is (0x101dfe37, 0x101dfe67): Clear_Copy_Prop takes the creatures
    // away at once (the Communion's bats: they fly back as its return), and
    // Gesture_Anim plays over the victim for Gesture_Duration (AddGesture,
    // 0x1001212a, when its model has the activity: Blood Strike's victim
    // flinches, ACT_FLINCH_CHEST for 0.6 s, as the hit ends).
    if (const formats::DisciplineBlock* table = hit_block(world, hit)) {
        if (const formats::DisciplineBlock* after = table->block(hit.interrupted ? "OnInterrupt" : "OnEnd")) {
            if (std::atoi(std::string(after->field("Clear_Copy_Prop")).c_str()) != 0) {
                copies_.clear(hit.target);
            }
            gesture(world, *after, hit.target);
        }
    }
    const sim::Character* c = world.character(hit.target);
    if (held_nobody && c && !sim::dead(*c)) {
        return;
    }
    const bool was_possessed = possessed_.erase(hit.target) != 0;
    if (!c || sim::dead(*c)) {
        victims_.erase(hit.target);
        copies_.clear(hit.target);
        return;
    }
    const auto it = victims_.find(hit.target);
    if (it == victims_.end()) {
        // No chain of its own (possession, berserk): the OnEnd's schedule,
        // when the hit ran its time.
        if (was_possessed) {
            log_.push_back(name_of(world, hit.target) + (hit.interrupted ? " broken out of " : " out of ") + hit.name);
        }
        if (!hit.interrupted && !hit.end_schedule.empty()) {
            if (formats::iequals(hit.end_schedule, "SCHED_TROIKA_DISORIENTED")) {
                Victim v;
                v.name = hit.name;
                v.after = After::Disoriented;
                victims_[hit.target] = std::move(v);
                finish(world, actions, combat, hit.target, victims_[hit.target], time);
            } else {
                combat.interrupt(hit.target);
                start_chain(world, actions, combat, hit.target, hit.end_schedule, hit.name, time);
            }
        }
        return;
    }
    Victim& v = it->second;
    if (v.stake || v.phase == Phase::Dying || v.phase == Phase::Disoriented || v.phase == Phase::GetOut) {
        return; // On its way out already, or held by a stake and not by the hit.
    }
    log_.push_back(name_of(world, hit.target) + (hit.interrupted ? " broken out of " : " out of ") + hit.name);
    if (hit.interrupted) {
        // Broken by a blow or a bump: no way out, the interrupt's end at once.
        v.after = formats::iequals(hit.interrupt_schedule, "SCHED_TROIKA_DISORIENTED") ? After::Disoriented
                                                                                       : After::None;
        finish(world, actions, combat, hit.target, v, time);
        return;
    }
    // Its OnEnd's schedule, when it names one, follows the way out.
    if (formats::iequals(hit.end_schedule, "SCHED_TROIKA_DISORIENTED")) {
        v.after = After::Disoriented;
    } else if (chain_of(hit.end_schedule) && v.after != After::Die) {
        v.after = After::Then;
        v.then = hit.end_schedule;
    }
    v.ended = true;
    if (v.phase == Phase::Loop) {
        leave(world, actions, combat, hit.target, v, time);
    }
    // In the way in still: it leaves once that is over.
}

// The way out, then what follows.
void DisciplineVictims::leave(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::EntityId id, Victim& v,
                              float time) {
    // The creatures' random start off, and their fade.
    copies_.set_random(id, false);
    copies_.fade(id, v.copy_fade, time);
    if (!v.getout_activity.empty() &&
        actions.play(world, id, {v.getout_activity}, time, v.after == After::Die ? std::optional<float>(1.0f) : std::nullopt)) {
        v.phase = Phase::GetOut;
        v.oblivious = v.after == After::Die;
        v.until = time + 6.0f;
        return;
    }
    finish(world, actions, combat, id, v, time);
}

// What follows the chain.
void DisciplineVictims::finish(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::EntityId id, Victim& v,
                               float time) {
    // The creatures gone (_CLEAR after the way out; ACTIVITY_COPY_PROP_CLEAN
    // when broken off).
    copies_.clear(id);
    switch (v.after) {
    case After::Then: {
        const std::string then = v.then, name = v.name;
        victims_.erase(id);
        start_chain(world, actions, combat, id, then, name, time);
        return;
    }
    case After::Die: {
        const sim::Player* p = world.player();
        if (v.explode) {
            const std::string who = name_of(world, id);
            world.discipline_hits().blood_explode(world, id, p ? p->id() : sim::kNoEntity);
            log_.push_back(who + " bursts");
            victims_.erase(id);
            return;
        }
        world.hurt_npc(id, 1.0e6f, 0, p ? p->id() : sim::kNoEntity, {.certain = true});
        log_.push_back(name_of(world, id) + " dies");
        victims_.erase(id);
        return;
    }
    case After::Disoriented:
        v.oblivious = false;
        v.phase = Phase::Disoriented;
        v.until = time + (actions.play(world, id, {"ACT_DISORIENTED"}, time) ? 10.0f : 0.0f);
        return;
    case After::None:
        actions.stop(world, id);
        victims_.erase(id);
        return;
    }
}

void DisciplineVictims::let_go(const sim::World& world, const NpcCombat& combat, sim::EntityId id) {
    // Its IRelationType to the feeder (vt+0x650) anything but D_HT: an
    // indifferent one, a friend, one that fears them.
    if (!combat.hates_player(world, id)) {
        let_go_.insert(id);
    }
}

void DisciplineVictims::hurt(sim::World& world, NpcActions& actions, sim::EntityId id) {
    // (Not begun yet, the blow still counts as it begins: its conditions
    // are gathered first, DELAY_INTERRUPTS.)
    let_go_.erase(id);
    const auto it = victims_.find(id);
    if (it == victims_.end() || !it->second.wakes) {
        return;
    }
    log_.push_back(name_of(world, id) + " woken by a blow");
    // Out of the stance, not out of what the blow has it play.
    if (const NpcActions::Playing* playing = actions.playing(id);
        playing && formats::iequals(playing->activity, it->second.loop_activity)) {
        actions.stop(world, id);
    }
    victims_.erase(it);
}

bool DisciplineVictims::stake(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::EntityId id, float time) {
    auto* npc = dynamic_cast<sim::Npc*>(world.entity(id));
    sim::Character* c = world.character(id);
    if (!npc || !c || sim::dead(*c) || held(id) || doomed(id) || knocked_.contains(id)) {
        return false;
    }
    combat.interrupt(id);
    copies_.clear(id);
    sim::end_all_disciplines(*c);
    Victim v;
    v.name = "a stake";
    v.after = After::Disoriented;
    v.oblivious = true;
    v.stake = true;
    v.loop_until = time + sim::kStakedFor;
    if (!actions.play(world, id, {kStakedPose}, time, kStakedPoseAt, false, 1.0f, kStakedPoseFrom)) {
        actions.stop(world, id);
    }
    victims_[id] = std::move(v);
    npc->set_staked(true);
    staked_.insert(id);
    if (chain_held_.insert(id).second) {
        npc->make_oblivious(world);
    }
    expressions_[id] = {"Scared", -1.0};
    log_.push_back(name_of(world, id) + " staked");
    return true;
}

void DisciplineVictims::run_stake(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::EntityId id,
                                  Victim& v, float time) {
    if (grappled_ && grappled_(id)) {
        v.gripped = true; // The feed's, until it lets go.
        return;
    }
    const auto* npc = dynamic_cast<const sim::Npc*>(world.entity(id));
    const bool struck = !npc || !npc->staked();
    if (!struck && !v.gripped && time < v.loop_until) {
        return;
    }
    log_.push_back(name_of(world, id) + " comes to" + (struck ? " (struck)" : v.gripped ? " (let go)" : ""));
    v.stake = false;
    // Out of the pose, not out of what the blow has it play.
    const NpcActions::Playing* playing = actions.playing(id);
    if (playing && actions.reacting(id) && !formats::iequals(playing->activity, kStakedPose)) {
        victims_.erase(id);
        return;
    }
    finish(world, actions, combat, id, v, time);
}

void DisciplineVictims::replaced(sim::EntityId id) {
    let_go_.erase(id);
    if (doomed(id)) {
        return; // It dies all the same.
    }
    copies_.clear(id);
    victims_.erase(id);
}

void DisciplineVictims::update(sim::World& world, NpcActions& actions, NpcCombat& combat, float time) {
    for (auto it = let_go_.begin(); it != let_go_.end();) {
        const sim::EntityId id = *it;
        if (grappled_ && grappled_(id)) {
            ++it;
            continue;
        }
        it = let_go_.erase(it);
        if (const sim::Character* c = world.character(id); c && !sim::dead(*c)) {
            start_chain(world, actions, combat, id, "SCHED_TROIKA_MESMERIZED", "fed on", time);
        }
    }
    for (auto it = victims_.begin(); it != victims_.end();) {
        Victim& v = it->second;
        const sim::EntityId id = it->first;
        const auto next = std::next(it);
        // Killed meanwhile by something else (a frenzy's claws): its chain
        // is over, no burst after.
        if (const sim::Character* c = world.character(id); c && sim::dead(*c) && v.phase != Phase::Dying) {
            copies_.clear(id);
            victims_.erase(it);
            it = next;
            continue;
        }
        switch (v.phase) {
        case Phase::Into:
            if ((!v.timed && !actions.reacting(id)) || (v.until >= 0 && time >= v.until)) {
                if (v.burns) {
                    burn_and_drop(world, actions, combat, id);
                    v.burns = false;
                }
                if (!v.loop_activity.empty() && !v.ended) {
                    v.phase = Phase::Loop;
                    v.loop_until = v.lasts >= 0 ? time + v.lasts : -1.0f;
                    if (!actions.loop(world, id, v.loop_activity, time)) {
                        actions.stop(world, id);
                    }
                } else if (v.loop_activity.empty() && v.getout_activity.empty() && !v.ended &&
                           v.after != After::Die) {
                    // The way in is the whole, and the hit still holds: stand.
                    v.phase = Phase::Loop;
                    actions.stop(world, id);
                } else if (v.ended || v.after == After::Die) {
                    leave(world, actions, combat, id, v, time);
                }
            }
            break;
        case Phase::Loop:
            if (v.stake) {
                run_stake(world, actions, combat, id, v, time);
                break;
            }
            // A loop with a length of its own (the knockout's sleep) is over.
            if (v.loop_until >= 0 && time >= v.loop_until) {
                v.ended = true;
                leave(world, actions, combat, id, v, time);
            }
            break;
        case Phase::GetOut:
            if (!actions.reacting(id) || time >= v.until) {
                finish(world, actions, combat, id, v, time);
            }
            break;
        case Phase::Disoriented:
            if (!actions.reacting(id) || time >= v.until) {
                actions.stop(world, id);
                victims_.erase(it);
            }
            break;
        case Phase::Dying:
            break;
        }
        it = next;
    }
    copies_.update(world, actions, time);
    std::erase_if(gestures_, [&](const Gesture& g) { return world.time() > g.start + (g.seconds > 0.0f ? g.seconds : 1.0f); });
    // The holds whose schedule has changed, let go (OnScheduleChange,
    // 0x102a0a45): a chain over or on to the disoriented end, a knockback
    // played out.
    for (auto it = chain_held_.begin(); it != chain_held_.end();) {
        const auto v = victims_.find(*it);
        if (v != victims_.end() && v->second.phase != Phase::Disoriented) {
            ++it;
            continue;
        }
        if (auto* npc = dynamic_cast<sim::Npc*>(world.entity(*it))) {
            npc->make_not_oblivious(world);
        }
        it = chain_held_.erase(it);
    }
    // The knockout's flags off once its chain is gone (the end of
    // TASK_UNKNOCKOUT, 0x102ab072) or another has taken its place.
    for (auto it = knocked_out_.begin(); it != knocked_out_.end();) {
        const auto v = victims_.find(*it);
        if (v != victims_.end() && v->second.knockout) {
            ++it;
            continue;
        }
        if (auto* npc = dynamic_cast<sim::Npc*>(world.entity(*it))) {
            npc->set_one_hit_kill(false);
        }
        it = knocked_out_.erase(it);
    }
    // The stake's marks off once it is over, however it ended.
    for (auto it = staked_.begin(); it != staked_.end();) {
        if (staked(*it)) {
            ++it;
            continue;
        }
        if (auto* npc = dynamic_cast<sim::Npc*>(world.entity(*it))) {
            npc->set_staked(false);
        }
        expressions_.erase(*it);
        it = staked_.erase(it);
    }
    for (auto it = knocked_.begin(); it != knocked_.end();) {
        if (actions.reacting(it->first) && time < it->second) {
            ++it;
            continue;
        }
        if (auto* npc = dynamic_cast<sim::Npc*>(world.entity(it->first))) {
            npc->make_not_oblivious(world);
        }
        it = knocked_.erase(it);
    }
}

// Pestilence's TASK_BURN_MODEL (BurnModel with its skeleton: the victim
// burns away alive) and TASK_DROP_ALL_WEAPONS (Weapon_Drop_All, the
// troika's vtable 0x60c, 0x1032d2e0: the death's Weapon_Drop, so not with
// "cantdropweapons").
void DisciplineVictims::burn_and_drop(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::EntityId id) {
    world.burn_model(id);
    if (world.drop_weapon(id) != sim::kNoEntity) {
        if (sim::Entity* e = world.entity(id)) {
            e->set_value("additionalequipment", "");
        }
        combat.refit(world, id);
        actions.arm(id, "");
        disarmed_.push_back(id);
    }
    log_.push_back(name_of(world, id) + " burns away");
}

bool DisciplineVictims::doomed(sim::EntityId id) const {
    const auto it = victims_.find(id);
    return it != victims_.end() && it->second.after == After::Die;
}

bool DisciplineVictims::held(sim::EntityId id) const {
    if (let_go_.contains(id)) {
        return true;
    }
    const auto it = victims_.find(id);
    return it != victims_.end() && it->second.oblivious;
}

} // namespace openbl::game
