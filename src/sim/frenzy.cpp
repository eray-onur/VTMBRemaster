#include "openbl/sim/frenzy.hpp"

#include "openbl/formats/vdata.hpp"
#include "openbl/sim/area.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/feeding.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::sim {
namespace {

// (0x1023b570.)
bool no_frenzy_area(World& world) {
    if (in_elysium(world)) {
        return true;
    }
    for (const char* cls : {"events_world", "worldspawn"}) {
        for (const EntityId id : world.find_by_class(cls)) {
            if (const Entity* e = world.entity(id); e && e->number("nofrenzyarea", 0.0f) != 0) {
                return true;
            }
        }
    }
    return false;
}

// Someone to turn on within the box about the player.
bool anyone_near(World& world, const Player& p) {
    for (EntityId id = 0; id < world.entity_count(); ++id) {
        if (frenzy_prey(world, p, id)) {
            return true;
        }
    }
    return false;
}

void tell_events(World& world, const Player& p, std::string_view output) {
    for (const EntityId e : world.player_events()) {
        world.entity(e)->fire_output(world, output, p.id());
    }
}

} // namespace

bool frenzy_prey(World& world, const Player& player, EntityId id) {
    const Entity* e = world.entity(id);
    if (!e || e->removed() || e->hidden() || !npc_character_class(e->classname())) {
        return false;
    }
    const Character* c = world.character(id);
    if (!c || dead(*c)) {
        return false;
    }
    const formats::Vec3 at = player.feet();
    const formats::Vec3 o = e->position();
    return std::abs(o[0] - at[0]) <= Frenzy::kReach && std::abs(o[1] - at[1]) <= Frenzy::kReach &&
           std::abs(o[2] - at[2]) <= Frenzy::kReachUp;
}

// The player holds a feed's victim or a stealth kill's.
static bool hands_full(const Player& p) { return p.feeding() != kNoEntity || p.stealth_victim() != kNoEntity; }

Frenzy::Outcome Frenzy::check(World& world, int difficulty) {
    Player* p = world.player();
    Character* c = p ? p->character() : nullptr;
    if (!c || p->dead() || !world.rules() || count_ > 0 || no_frenzy_area(world)) {
        return Outcome::Skipped;
    }
    // "FrenzyCheck - Being grappled by zombie" (0x1033ec37): none meanwhile.
    if (p->grabbed_by() != kNoEntity) {
        return Outcome::Skipped;
    }
    const double now = world.time();
    // Changing into the war form or in it (render fx 30, or m_bWolf:
    // 0x1033ed64): none, and the next no sooner than after one resisted.
    if (p->wolf() || p->wolf_morph_start() >= 0) {
        next_check_ = now + world.rules()->health.frenzy_failure_cooldown;
        return Outcome::Skipped;
    }
    if (now < next_check_ && difficulty < kForced) {
        return Outcome::Skipped;
    }
    if (waits_for_hands && hands_full(*p)) {
        waiting_ = std::max(waiting_.value_or(difficulty), difficulty);
        return Outcome::Skipped;
    }
    const HealthRules& r = world.rules()->health;
    const int blood = c->current("BloodPool");
    const int dice = std::max(c->current("Humanity") - std::max(0, r.frenzy_blood_min_penalty - blood), 0);
    const int target = difficulty - c->current("Frenzy_Check_Mod");
    const DiceRoll roll = roll_dice(dice, target, rng_);
    const bool resisted = roll.net() > 1 && difficulty < kForced;
    if (!resisted && begin(world, false)) {
        next_check_ = now + r.frenzy_success_cooldown;
        return Outcome::Frenzied;
    }
    if (blood < kNeedBlood) {
        world.infobar("Need_Blood");
    }
    next_check_ = now + r.frenzy_failure_cooldown;
    return Outcome::Resisted;
}

bool Frenzy::trigger(World& world) {
    return count_ == 0 && begin(world, true);
}

Frenzy::Outcome Frenzy::hunger_check(World& world, int difficulty) {
    if (count_ > 0) {
        return Outcome::Skipped;
    }
    // Nothing to wait for: hunger asks again by itself (advance), if the
    // blood is still low by then.
    if (const Player* p = world.player(); waits_for_hands && p && hands_full(*p)) {
        return Outcome::Skipped;
    }
    const Outcome outcome = check(world, difficulty);
    if (outcome == Outcome::Frenzied) {
        hunger_ = true;
    }
    return outcome;
}

void Frenzy::on_damage(World& world, int points, int bits) {
    if (!world.rules()) {
        return;
    }
    const HealthRules& r = world.rules()->health;
    if (points >= r.frenzy_dmg_amount || ((bits & damage_bits::Aggravated) && points >= r.frenzy_aggr_dmg_amount)) {
        check(world, r.frenzy_default_difficulty);
    }
}

bool Frenzy::begin(World& world, bool anyone) {
    Player* p = world.player();
    Character* c = p ? p->character() : nullptr;
    if (!c || p->dead()) {
        return false;
    }
    // The player's own start (CheckForPlayerFrenzy): not while it holds
    // someone (0x10161fc3), a feed's victim or a stealth kill's, and only
    // with someone near to turn on; a script's trigger begins it regardless.
    if (!anyone && (hands_full(*p) || !anyone_near(world, *p))) {
        return false;
    }
    count_ = kCount;
    next_update_ = world.time() + kUpdate;
    hunger_ = false;
    effect_ = std::string(formats::vdata_field(template_of(world, p->id()).general, "FrenzyEffect"));
    if (!effect_.empty()) {
        c->add_effect(effect_);
    }
    shadow_ = world.create({{"classname", "npc_VFrenzyShadow"}});
    world.infobar("Frenzy");
    tell_events(world, *p, "OnFrenzyBegin");
    change_ = true;
    return true;
}

void Frenzy::advance(World& world) {
    Player* p = world.player();
    Character* c = p ? p->character() : nullptr;
    if (!c || !world.rules()) {
        return;
    }
    const double now = world.time();
    if (count_ > 0) {
        // The updates a second apart, as many as the step passed over (the
        // world's systems run once per advance, whatever its length).
        while (count_ > 1 && now >= next_update_) {
            --count_;
            next_update_ += kUpdate;
        }
        if (count_ == 1 && now >= next_update_) {
            end(world);
        }
        return;
    }
    if (p->dead()) {
        waiting_.reset();
        return;
    }
    if (waiting_ && !hands_full(*p)) {
        if (check(world, *std::exchange(waiting_, std::nullopt)) == Outcome::Frenzied) {
            return;
        }
    }
    const HealthRules& r = world.rules()->health;
    const int blood = c->current("BloodPool");
    if (blood < r.frenzy_blood_min_for_hunger) {
        hunger_check(world, r.frenzy_hunger_difficulty - blood);
    }
}

void Frenzy::fed(World& world) {
    if (count_ <= 0) {
        return;
    }
    grapple_ = true;
    end(world);
}

void Frenzy::end(World& world) {
    const bool was = count_ > 0;
    count_ = 0;
    hunger_ = false;
    Player* p = world.player();
    Character* c = p ? p->character() : nullptr;
    if (c && !effect_.empty()) {
        c->remove_effect(effect_);
    }
    effect_.clear();
    if (const EntityId shadow = std::exchange(shadow_, kNoEntity); shadow != kNoEntity) {
        world.remove(shadow);
    }
    if (was && p) {
        tell_events(world, *p, "OnFrenzyEnd");
        change_ = false;
    }
}

} // namespace openbl::sim
