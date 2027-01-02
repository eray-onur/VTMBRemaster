// Feeding (docs/scripting/feeding.md): vampire.dll's CBasePlayer::Replenish
// (0x10168320), LookForGrappleVictim (0x101690b0), AttemptFeed
// (0x10168910) and CBaseCombatCharacter's CanBeFedUponBy, ResistsFeeding,
// FeedBegin, Feed, DecBloodPool and GrappleSoundCmd (0x103395f0-0x1033b400).

#include "openbl/sim/feeding.hpp"

#include "openbl/formats/path.hpp"
#include "openbl/sim/area.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/sound.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/sim/zombie.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace openbl::sim {
namespace {

// A character's template: the player's clan's ("Player_Ventrue"), an NPC's
// stattemplate (else Clear).
} // namespace

formats::CharTemplate template_of(const World& world, EntityId id) {
    const Rules* rules = world.rules();
    const Entity* e = world.entity(id);
    if (!rules || !e) {
        return {};
    }
    if (const Player* p = world.player(); p && p->id() == id) {
        const Character* c = p->character();
        return c ? formats::resolve_char_template(rules->templates, c->clan_template())
                 : formats::CharTemplate{};
    }
    const std::string name(e->value("stattemplate"));
    if (auto t = formats::resolve_char_template(rules->templates, name); !name.empty() && !t.template_name.empty()) {
        return t;
    }
    // None, or one no table has: the original leaves the NPC on the first of
    // its templates (SetTemplate, 0x10206c30, does nothing for an unknown
    // name), clandoc000's Clear. Not NPCGeneric, which the Unofficial Patch
    // makes AlwaysInnocent: Dennis (BeachhouseThugDennis, in no table) cost
    // Humanity.
    auto t = formats::resolve_char_template(rules->templates, "Clear");
    return t.template_name.empty() ? formats::resolve_char_template(rules->templates, "NPCGeneric") : t;
}

namespace {

bool general_flag(const formats::CharTemplate& t, std::string_view key) {
    return std::atoi(std::string(formats::vdata_field(t.general, key)).c_str()) != 0;
}

} // namespace

namespace {

// 32 ahead and 32 below, in the view's frame.
EntityId feed_sweep(World& world, const Player& player, float pitch, float yaw) {
    const float p = pitch * 3.14159265f / 180.0f, y = yaw * 3.14159265f / 180.0f;
    const formats::Vec3 forward{std::cos(p) * std::cos(y), std::cos(p) * std::sin(y), -std::sin(p)};
    const formats::Vec3 up{std::sin(p) * std::cos(y), std::sin(p) * std::sin(y), std::cos(p)};
    const formats::Vec3 eye = player.eye();
    const formats::Vec3 end{eye[0] + 32 * forward[0] - 32 * up[0], eye[1] + 32 * forward[1] - 32 * up[1],
                            eye[2] + 32 * forward[2] - 32 * up[2]};
    const Trace t = world.trace(eye, end, {-8, -8, -8}, {8, 8, 8},
                                contents::Solid | contents::Moveable | contents::Window | contents::Monster, player.id());
    if (t.fraction < 1.0f && t.entity >= 0) {
        const auto id = static_cast<EntityId>(t.entity);
        const Entity* e = world.entity(id);
        Character* c = e && npc_character_class(e->classname()) ? world.character(id) : nullptr;
        if (c && !dead(*c)) {
            return id;
        }
    }
    return kNoEntity;
}

} // namespace

EntityId find_feed_victim(World& world, const Player& player, float pitch, float yaw) {
    if (const EntityId id = feed_sweep(world, player, pitch, yaw); id != kNoEntity) {
        return id;
    }
    const float y = yaw * 3.14159265f / 180.0f;
    const formats::Vec3 eye = player.eye();
    // Nothing in front: the nearest living rat in the cone (rat_feed_arc 90
    // degrees, rat_feed_radius 120 units; LookForGrappleVictim's RatFilter,
    // Classify 13) the eyes can see.
    constexpr float kRadius = 120.0f, kCosHalfArc = 0.70710678f;
    const formats::Vec3 feet = player.feet();
    EntityId nearest = kNoEntity;
    float best = kRadius;
    for (const EntityId id : world.find_by_class("npc_VRat")) {
        const Entity* e = world.entity(id);
        if (!e || e->hidden() || e->removed()) {
            continue;
        }
        const formats::Vec3 at = e->position();
        const float dx = at[0] - feet[0], dy = at[1] - feet[1], dz = at[2] - feet[2];
        const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
        const float flat = std::sqrt(dx * dx + dy * dy);
        if (distance > best || (flat > 1.0f && (dx * std::cos(y) + dy * std::sin(y)) / flat < kCosHalfArc)) {
            continue;
        }
        const Character* c = world.character(id);
        if (!c || dead(*c)) {
            continue;
        }
        const Trace sight = world.trace(eye, {at[0], at[1], at[2] + 4.0f}, {}, {},
                                        contents::Solid | contents::Moveable | contents::Window, player.id());
        if (sight.fraction < 1.0f) {
            continue;
        }
        nearest = id;
        best = distance;
    }
    // *OpenBL's:* the steeper the look down, the nearer the sweep ends to
    // the player, at 45 degrees no way ahead at all: nobody was found in
    // looking down at somebody cowering (the Hallowbrook's victims: the
    // owner's report). Then whoever a level look would find.
    if (nearest == kNoEntity && pitch > 0) {
        return feed_sweep(world, player, 0.0f, yaw);
    }
    return nearest;
}

bool rat_victim(const World& world, EntityId victim) {
    const Entity* e = world.entity(victim);
    return e && formats::iequals(e->classname(), "npc_VRat");
}

int feed_bonus(const Character& me, const Character& them, const formats::CharTemplate& theirs) {
    // The gates (FeedBegin's flag checks), then the modifiers' sum
    // (CVTraitEffectList_t::Effect_ModInfo on BloodPool).
    const bool other_sex = me.fx("Fx_Feed_Bonus_Opp_Gender") > 0;
    const bool tramps = me.fx("Fx_Feed_Bonus_Tramps") > 0;
    if (other_sex && me.current("Gender") == them.current("Gender")) {
        return 0;
    }
    if (tramps && !general_flag(theirs, "Tramp")) {
        return 0;
    }
    int bonus = me.damage_mod("BloodPool");
    if (bonus == 0 && (other_sex || tramps)) {
        bonus = 1; // OpenBL's: the gate over nothing (Perv, Slut) gives a point.
    }
    const int blood = them.current("BloodPool");
    if (bonus + blood < 1) {
        bonus = 1 - blood;
    }
    return bonus;
}

bool thrown_back(const World& world, EntityId victim, EntityId player) {
    const Entity* e = world.entity(victim);
    if (!e) {
        return false;
    }
    const formats::Vec3 at = e->position();
    const float yaw = e->yaw() * 3.14159265f / 180.0f;
    const formats::Vec3 behind{at[0] - std::cos(yaw) * 100.0f, at[1] - std::sin(yaw) * 100.0f, at[2]};
    const Trace t = world.trace(at, behind, kNpcHullMins, kNpcHullMaxs,
                                contents::Solid | contents::Moveable | contents::Window | contents::Monster, player);
    return t.fraction < 1.0f || t.start_solid || t.all_solid;
}

bool prey(World& world, EntityId id) {
    const Entity* e = world.entity(id);
    const Character* c = e ? world.character(id) : nullptr;
    return c && npc_character_class(e->classname()) && !scurrying_class(e->classname()) &&
           !zombie_class(e->classname()) && !dog(*e) && !c->kindred && !dead(*c) && c->current("BloodPool") > 0 &&
           !general_flag(template_of(world, id), "NoBiting");
}

FeedAttempt attempt_feed(World& world, Player& player, EntityId victim, bool fighting, std::mt19937& rng) {
    Character* me = player.character();
    Character* them = victim != kNoEntity ? world.character(victim) : nullptr;
    if (!me || !them) {
        return FeedAttempt::NoVictim;
    }
    const formats::CharTemplate theirs = template_of(world, victim);
    // CanBeFedUponBy, CanBeFedUpon: alive, with blood, not "NoBiting", and
    // the player not feeding already.
    // OpenBL's: one with a stake through its heart can be, "NoBiting" or not
    // (docs/scripting/melee.md#staking).
    // *OpenBL's:* nor a dog: the embrace's animations are two people's.
    // Nor a zombie: the undead's models have none of the fed on's, without
    // which the original's grab does not begin (0x1032908e).
    const auto* held = dynamic_cast<const Npc*>(world.entity(victim));
    if (dead(*them) || them->current("BloodPool") <= 0 || dog(*world.entity(victim)) ||
        zombie_class(world.entity(victim)->classname()) ||
        (general_flag(theirs, "NoBiting") && !(held && held->staked())) || player.feeding() != kNoEntity ||
        player.vomiting()) {
        return FeedAttempt::NotFeedable;
    }
    // A full pool refuses nothing: the original's AttemptFeed (0x10168a24)
    // reads the blood and its maximum and lets them be; Feed_Failed_Sated is
    // never shown. Its pulses then give no more blood (IncBloodPool's cap).
    // ResistsFeeding: only when fighting the player, unless "FastFood" or
    // Fx_No_Resist_Feeding.
    const bool resists = fighting && !general_flag(theirs, "FastFood") && them->fx("Fx_No_Resist_Feeding") == 0;
    if (resists) {
        const int brawl = me->trait("Close_Combat_Brawl").value_or(0);
        const int hacking = them->trait("Hacking").value_or(0);
        if (brawl <= roll_dice(hacking, 6, rng).net()) {
            player.infobar(world, "feed_attempt_failed");
            return FeedAttempt::Resisted;
        }
    }
    // StartGrappleAttack (0x10328df0): the victim's way into the grapple
    // first (OnGrappleBegin), which a burning ghoul croucher refuses.
    if (auto* npc = dynamic_cast<Npc*>(world.entity(victim));
        npc && !npc->enter_grapple(world, player.id())) {
        return FeedAttempt::Refused;
    }
    // The histories' bonus or penalty is FeedBegin's (the bite's), but the
    // blood it is held to is the same now.
    player.begin_feeding(world, victim, feed_bonus(*me, *them, theirs));
    // StartGrappleAttack's criminal act (1), then Feed's (3, supernatural 2)
    // with each pulse (docs/scripting/reactions.md).
    world.criminal_act(1, -1, "Grapple");
    return FeedAttempt::Fed;
}

FeedAttempt seductive_feed(World& world, Player& player, EntityId victim) {
    Character* me = player.character();
    Character* them = victim != kNoEntity && victim != player.id() ? world.character(victim) : nullptr;
    if (!me || !them) {
        return FeedAttempt::NoVictim;
    }
    if (dead(*them) || player.feeding() != kNoEntity || player.vomiting()) {
        return FeedAttempt::NotFeedable;
    }
    if (auto* npc = dynamic_cast<Npc*>(world.entity(victim));
        npc && !npc->enter_grapple(world, player.id())) {
        return FeedAttempt::Refused; // (StartGrappleAttack's, as attempt_feed.)
    }
    player.begin_feeding(world, victim, feed_bonus(*me, *them, template_of(world, victim)), true);
    return FeedAttempt::Fed;
}

bool can_drink_blood_pack(const Character& c) {
    const formats::StatDef* pool = c.rules().stat("BloodPool");
    const bool full = pool && c.current("BloodPool") >= pool->max;
    return !full || c.current("Health") > 0;
}

bool drink_blood_pack(World& world, Character& c, std::string_view item) {
    const auto def = c.rules().item_defs.find(item);
    const auto had = c.items.find(std::string(item));
    if (def == c.rules().item_defs.end() || !def->second.type.starts_with("bloodpack") || had == c.items.end() ||
        had->second <= 0 || !can_drink_blood_pack(c)) {
        return false;
    }
    const formats::StatDef* pool = c.rules().stat("BloodPool");
    if (formats::iequals(item, "item_g_eldervitaepack")) {
        // CElderVitaePack: its file names no points; FillBloodPool and HealthHeal(250).
        if (pool) {
            c.add("BloodPool", pool->max - c.current("BloodPool"));
        }
        heal(c, 250);
    }
    for (int i = 0; i < def->second.blood_points; ++i) {
        c.add("BloodPool", 1);
        heal(c, c.rules().health.blood_to_health);
        if (pool && c.current("BloodPool") >= pool->max) {
            break; // IsBloodPoolFull.
        }
    }
    if (--had->second <= 0) {
        c.items.erase(had);
    }
    world.touch();
    return true;
}

namespace {

bool carries_chalice(const Character& c) {
    for (const auto& [item, count] : c.items) {
        const auto def = c.rules().item_defs.find(item);
        if (count > 0 && def != c.rules().item_defs.end() && formats::iequals(def->second.occult_power, "regen")) {
            return true;
        }
    }
    return false;
}

} // namespace

void chalice_kill(Character& c) {
    if (!carries_chalice(c)) {
        return;
    }
    const HealthRules& r = c.rules().health;
    if (--c.chalice_kills > 0) {
        return;
    }
    c.chalice_kills = r.occult_regen_kill_count;
    if (c.chalice_blood < r.occult_regen_max_blood) {
        ++c.chalice_blood;
    }
}

bool can_drink_chalice(const Character& c) {
    return c.chalice_blood > 0 && carries_chalice(c) && can_drink_blood_pack(c);
}

bool drink_chalice(World& world, Character& c) {
    if (!can_drink_chalice(c)) {
        return false;
    }
    while (c.chalice_blood > 0 && can_drink_blood_pack(c)) {
        c.add("BloodPool", 1);
        --c.chalice_blood;
        heal(c, c.rules().health.blood_to_health);
    }
    world.touch();
    return true;
}

// The player's side: the hold, the bite (FeedBegin), Feed's pulses, letting
// go (FeedInterrupt) and the end of the hold (FeedEnd).

namespace {

std::string voice_folder(const Character* c) {
    return std::string("character/") + (c && c->male() ? "male" : "female");
}

} // namespace

void Player::begin_feeding(World& world, EntityId victim, int bonus, bool seductive) {
    Character* them = world.character(victim);
    if (!them) {
        return;
    }
    Feeding f;
    f.victim = victim;
    f.bonus = bonus;
    f.seductive = seductive;
    f.rat = rat_victim(world, victim);
    // Fx_Cannot_Rat_Feed (the Ventrue): the rat is taken, and its pulses give
    // nothing (Feed, 0x1033a5f1), counted all the same.
    f.cannot_rat = f.rat && character() && character()->fx("Fx_Cannot_Rat_Feed") > 0;
    // Feed: a rat gives the Nosferatu (FX_Increased_Rat_Feed) three points a
    // pulse, and a penalty is forgotten on one.
    if (f.rat && character() && character()->fx("FX_Increased_Rat_Feed") > 0) {
        f.per_pulse = 3;
        f.bonus = std::max(f.bonus, 0);
    }
    // What the blood will cost is asked of the victim now: the hold may
    // outlast it (end_feed).
    const formats::CharTemplate theirs = template_of(world, victim);
    f.commoner = general_flag(template_of(world, id()), "Is_BlueBlood") && !general_flag(theirs, "Is_BlueBlood");
    f.tramp = general_flag(theirs, "Tramp");
    f.bad_blood = general_flag(theirs, "Has_Badblood");
    // The hold's sounds (StartGrappleAttack, 0x10328df0: the feeder's
    // Feed_On_Start and the victim's Fed_Upon_Start, whose command also makes
    // the noise the AI hears, 0x1033b336) are for the grapple types 0 and 1,
    // so neither for the seduction nor for a rat. OpenBL's: a rat's feed has
    // the Feed_On_Animal_ sounds the game ships and never plays.
    const std::string mine = voice_folder(character());
    if (f.rat) {
        world.play_sound(id(), world.scheme_sound(mine, "feed_on_animal_start"));
    } else if (!seductive) {
        world.make_noise(NoiseType::PlayerAggressiveFeed, feet(), id());
        world.play_sound(id(), world.scheme_sound(mine, "feed_on_start"));
        play_character_sound(world, victim, "fed_upon_start");
    }
    fed_.reset();
    feeding_ = f;
}

void Player::bite(World& world) {
    if (!feeding_ || feeding_->bitten) {
        return;
    }
    Feeding& f = *feeding_;
    Character* them = world.character(f.victim);
    if (!them || sim::dead(*them)) {
        return;
    }
    f.bitten = true;
    f.unnoticed = feeds_unnoticed(world);
    // The victim's blood when full, against which its health falls.
    f.victim_full = std::max(them->stat("BloodPool") ? them->stat("BloodPool")->base : 0, 1);
    // The first pulse comes after (its blood + 1) x 0.15 + 0.3 seconds.
    f.interval = static_cast<float>(them->current("BloodPool") + 1) * 0.15f + 0.3f;
    f.next_pulse = world.time() + f.interval;
    // GrappleSoundCmd: the heartbeat (heard everywhere), the feeder's and
    // the victim's loops (sndscheme_char.txt's Feed_On_ and Fed_Upon_).
    auto loop = [&](EntityId source, const std::string& path, int soundlevel) -> SoundId {
        if (path.empty()) {
            return 0;
        }
        Sound s;
        s.path = path;
        s.source = source;
        s.soundlevel = soundlevel;
        s.loop = true;
        return world.start_sound(std::move(s));
    };
    f.heartbeat = loop(id(), "Interface/heartbeat_loop.wav", 0);
    f.loop = loop(id(), world.scheme_sound(voice_folder(character()), f.rat ? "feed_on_animal_loop" : "feed_on_loop"), 75);
    f.victim_loop = loop(f.victim, world.scheme_sound(character_sound_folder(world, f.victim), "fed_upon_loop"), 75);
    // The victim's OnFedUponBegin, the feeder its activator (vampire.dll
    // 0x1026cf3d; not for a zombie's feed, grapple type 8).
    if (Entity* e = world.entity(f.victim)) {
        e->fire_output(world, "OnFedUponBegin", id());
    }
}

bool Player::fed_dry(World& world) const {
    const Character* them = feeding_ ? world.character(feeding_->victim) : nullptr;
    return them && !sim::dead(*them) && them->current("BloodPool") <= 0;
}

void Player::stop_feeding(World& world) {
    if (!feeding_) {
        return;
    }
    const Feeding f = *feeding_;
    feeding_.reset();
    fed_ = f;
    if (!f.bitten) {
        // Let go before the teeth are in: nothing was begun that ends. Of an
        // ordinary feed, a criminal act (FeedInterrupt, 0x1033a9e0).
        if (!f.seductive && !f.rat) {
            world.criminal_act(1, -1, "FeedInterrupt");
        }
        return;
    }
    for (const SoundId s : {f.heartbeat, f.loop, f.victim_loop}) {
        world.stop_sound(s);
    }
    world.play_sound(id(), world.scheme_sound(voice_folder(character()), f.rat ? "feed_on_animal_end" : "feed_on_end"));
    // FeedInterrupt (0x1033a9e0), which every feed ends by, the seductive
    // one too: a victim drained dies of it now, by the player's hand
    // (Event_Killed, no blow: 0x103392c0), and one with blood left is put on
    // its daze (game::DisciplineVictims::let_go).
    if (const Character* them = world.character(f.victim); them && !sim::dead(*them)) {
        if (them->current("BloodPool") > 0) {
            world.note_let_go(f.victim);
        } else {
            world.kill_npc(f.victim, id());
        }
        play_character_sound(world, f.victim, "fed_upon_end");
    }
    // The victim's OnFedUponEnd as the feed ends, drained or let go
    // (vampire.dll 0x1026d00c), the feeder its activator.
    if (Entity* e = world.entity(f.victim)) {
        e->fire_output(world, "OnFedUponEnd", id());
    }
}

void Player::end_feed(World& world) {
    if (feeding_ || !fed_) {
        return;
    }
    const Feeding f = *fed_;
    fed_.reset();
    // FeedEnd (0x10169660), called as the grapple ends (EndGrapple,
    // 0x10329560), for blood that was drunk: a Ventrue (the player's template
    // Is_Blueblood, FeedsOnBlueBloodsOnly) who drank a commoner: of a Tramp,
    // sick one time in two; of anyone else, nothing (nor the checks below).
    // Then bad blood; then a rat under Fx_Cannot_Rat_Feed.
    if (f.drunk <= 0 || dead()) {
        return;
    }
    if (f.commoner) {
        if (f.tramp && std::uniform_int_distribution<int>(0, 100)(world.sound_rng()) < 50) {
            infobar(world, "feed_failed_was_lowborn");
            start_vomit(world, f.drunk);
        }
        return;
    }
    if (f.bad_blood) {
        infobar(world, "feed_failed_badblood");
        start_vomit(world, f.drunk);
        return;
    }
    if (f.cannot_rat) {
        world.infobar("Feed_Failed_Cannot_Rat_Feed", 53);
    }
}

void Player::free(World& world) {
    stop_feeding(world);
    end_feed(world);
    vomit_.reset(); // (What is not yet lost is kept.)
    grab_.reset();
    stealth_victim_ = kNoEntity;
    immobile = false;
}

void Player::start_vomit(World& world, int blood) {
    const std::string model(value("model"));
    const auto into = world.sequence_seconds(model, "vomit_into");
    if (!into || !world.sequence_seconds(model, "vomit_idle")) {
        if (Character* me = character()) {
            me->add("BloodPool", -blood); // No sequences to throw it up by: at once.
        }
        return;
    }
    Vomit v;
    v.left = blood;
    v.until = world.time() + *into;
    vomit_ = v;
    world.touch();
}

void Player::feed_tick(World& world) {
    // Vomiting: its sequences in turn, the idle's loops losing the blood.
    while (vomit_ && world.time() >= vomit_->until) {
        Vomit& v = *vomit_;
        const std::string model(value("model"));
        const auto seconds = [&](const char* label) {
            return static_cast<double>(std::max(world.sequence_seconds(model, label).value_or(0.0f), 0.1f));
        };
        if (v.phase == Vomit::Phase::Into) {
            v.phase = Vomit::Phase::Idle;
            ++v.loops;
            v.until += seconds("vomit_idle");
        } else if (v.phase == Vomit::Phase::Idle && v.done) {
            v.phase = Vomit::Phase::Getout;
            v.until += seconds("vomit_getout");
        } else if (v.phase == Vomit::Phase::Idle) {
            // A loop's end: two points lost (at least one while any are
            // left); none left, done, unless Thaumaturgy_Purge holds.
            const int lost = std::min(v.left, 2);
            if (Character* me = character(); me && lost > 0) {
                me->add("BloodPool", -lost);
            }
            v.left -= lost;
            if (v.left <= 0) {
                const Character* me = character();
                const bool purging = me && std::any_of(me->effects().begin(), me->effects().end(), [](const std::string& e) {
                                         return formats::iequals(e, "Thaumaturgy_Purge");
                                     });
                v.done = !purging;
            }
            ++v.loops;
            v.until += seconds("vomit_idle");
        } else {
            vomit_.reset();
        }
        world.touch();
    }
    if (!feeding_) {
        return;
    }
    Character* me = character();
    Character* them = world.character(feeding_->victim);
    if (!me || !them || sim::dead(*them) || dead()) {
        stop_feeding(world);
        return;
    }
    // Nothing is drunk before the bite; a victim that is dry gives no more
    // (CanFeed), and is held until the release lets it fall (stop_feeding).
    while (feeding_ && feeding_->bitten && them->current("BloodPool") > 0 && world.time() >= feeding_->next_pulse) {
        if (!feeding_->seductive) {
            world.criminal_act(3, -1, "Feed");
            world.supernatural_act(2, -1, "Feed");
        }
        // A pulse: its points of blood (a bonus once, with the first; a
        // penalty skipping points until it is paid), each healing the
        // player by VampFeedingHeal_Info's ratio.
        int points = feeding_->per_pulse;
        if (feeding_->bonus > 0) {
            points += std::exchange(feeding_->bonus, 0);
        }
        while (feeding_->bonus < 0 && points > 0) {
            ++feeding_->bonus;
            --points;
        }
        // (A rat under Fx_Cannot_Rat_Feed gives nothing, its pulses counted;
        // else each point the pool takes counts, IncBloodPool's cap leaving
        // a full one's uncounted.)
        if (feeding_->cannot_rat) {
            feeding_->drunk += points;
            points = 0;
        }
        for (int i = 0; i < points; ++i) {
            const int had = me->current("BloodPool");
            if (me->add("BloodPool", 1) > had) {
                ++feeding_->drunk;
            }
            heal(*me, me->rules().health.blood_to_health);
        }
        // DecBloodPool: the victim loses it, its health falling with its
        // blood (its damage at least Max_Health x the share drained).
        const int blood = them->add("BloodPool", -1);
        const int max_health = them->current("Max_Health");
        const int drained = feeding_->victim_full - std::max(blood, 0);
        // (Alive with none left: it dies as the player lets go of it, by
        // stop_feeding, which has its OnDeath fire: the tutorial's warehouse
        // counts its thugs by it.)
        const int damage = std::min(static_cast<int>(static_cast<float>(max_health) / feeding_->victim_full * drained),
                                    max_health - 1);
        if (them->current("Health") < damage) {
            them->set("Health", damage);
        }
        // The pulses come faster: 0.15 s sooner each, down to 0.3 s.
        if (feeding_->interval > 0.3f) {
            feeding_->interval -= 0.15f;
        }
        feeding_->next_pulse += feeding_->interval;
    }
}

} // namespace openbl::sim
