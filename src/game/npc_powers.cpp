#include "openbl/game/npc_powers.hpp"

#include "openbl/formats/path.hpp"
#include "openbl/formats/vdata.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/discipline_targets.hpp"
#include "openbl/sim/disciplines.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/player.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::game {
namespace {

constexpr float kDegrees = 57.29578f;
constexpr float kReach = 200.0f;        // About to trade blows.
constexpr float kPresenceNear = 350.0f; // Within a Presence's hits, not only its numbers.
constexpr float kFar = 300.0f, kTooFar = 1200.0f;
constexpr float kPressed = 250.0f;      // Too near for a gunman.
constexpr float kLost = 2.0f;           // Seconds without the player before one calls on its sight.
constexpr std::int32_t kSight = 0x2804091; // What the holy light does not pass (Bach's look).
constexpr int kSoundLevel = 85;         // dB: heard across a room.

// The keys the NPC keeps, so that a save has them: the weapon its claws took
// the place of, and that its shield is used up.
constexpr std::string_view kPutAway = "openbl_claws_over", kShieldUsed = "openbl_shield_used";

float health_left(const sim::Character& c) {
    return std::clamp(static_cast<float>(sim::hit_points(c)) / static_cast<float>(std::max(c.max_health(), 1)), 0.0f, 1.0f);
}

float apart(const formats::Vec3& a, const formats::Vec3& b) {
    return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
}

std::string name_of(const sim::Entity& e) {
    return std::string(e.targetname().empty() ? e.classname() : e.targetname());
}

bool claws(std::string_view item) { return item.starts_with("item_w_claws"); }

void sound_of(sim::World& world, sim::EntityId id, std::string_view discipline, std::string_view key) {
    const formats::StatDef* def = world.rules() ? world.rules()->stat(discipline) : nullptr;
    std::string_view file = def ? formats::vdata_field(def->fields, key) : std::string_view();
    if (def && file.empty()) {
        // The holy ones have none in stats.txt: those of the vampires' like them.
        const bool on = key == "Snd_ActivateUI";
        if (discipline == "Shield_of_Faith") {
            file = on ? "Disciplines/Fortitude/Activate.wav" : "Disciplines/Fortitude/Deactivate.wav";
        } else if (discipline == "Divine_Vision") {
            file = on ? "Disciplines/Auspex/Activate.wav" : "Disciplines/Auspex/Deactivate.wav";
        }
    }
    if (!file.empty()) {
        world.play_sound(id, std::string(file), 1.0f, kSoundLevel);
    }
}

} // namespace

std::string_view power_name(NpcPower power) {
    switch (power) {
    case NpcPower::BloodShield: return "Thaumaturgy";
    case NpcPower::Fortitude: return "Fortitude";
    case NpcPower::Presence: return "Presence";
    case NpcPower::Celerity: return "Celerity";
    case NpcPower::Potence: return "Potence";
    case NpcPower::Protean: return "Protean";
    case NpcPower::HolyLight: return "Holy_Light";
    case NpcPower::DivineVision: return "Divine_Vision";
    case NpcPower::ShieldOfFaith: return "Shield_of_Faith";
    }
    return {};
}

int power_urgency(NpcPower power, int level, const FightView& v) {
    if (level < 1) {
        return 0;
    }
    switch (power) {
    case NpcPower::BloodShield:
        return v.health <= 0.5f ? 2 : 0;
    case NpcPower::Fortitude:
    case NpcPower::ShieldOfFaith:
        // Against what it takes, not for what it may take.
        return v.lost >= 0.2f || (v.lost > 0 && v.health < 0.5f) ? 2 : v.lost >= 0.1f ? 1 : 0;
    case NpcPower::Presence: {
        // For the group's sake; alone, against one near it as it goes badly.
        const float reach = 512.0f + 128.0f * static_cast<float>(std::min(level, 5) - 1); // Presence_Effect_Radius.
        if (v.presence_about || v.distance >= reach) {
            return 0;
        }
        if (v.distance > kPresenceNear) {
            return v.friends >= 2 ? 1 : 0;
        }
        return v.health < 0.5f ? 2 : v.friends >= 1 || v.fought > 8.0f ? 1 : 0;
    }
    case NpcPower::Celerity:
        if (!v.hand_to_hand) {
            // A gunman's: to get away from one who has come too near.
            return v.lost >= 0.15f || (v.distance < kPressed && v.lost > 0) ? 2 : v.distance < kPressed ? 1 : 0;
        }
        if (v.distance > kFar) {
            // To close with one who shoots at it.
            return !v.foe_gun || v.distance > kTooFar ? 0 : v.lost > 0 ? 2 : 1;
        }
        return v.lost >= 0.15f ? 2 : v.foe_health < 0.3f || v.fought > 10.0f ? 1 : 0;
    case NpcPower::Potence:
        // For the blows: through a guard, to finish, or as the fight drags on.
        if (!v.hand_to_hand || v.distance > kReach) {
            return 0;
        }
        return v.foe_guards || v.foe_health < 0.35f ? 2 : v.fought > 5.0f || v.lost >= 0.1f ? 1 : 0;
    case NpcPower::Protean:
        // Its first level sharpens the senses alone.
        if (level < 2 || !v.hand_to_hand || v.distance > kReach) {
            return 0;
        }
        return v.health < 0.5f ? 2 : v.fought > 5.0f || v.lost >= 0.1f ? 1 : 0;
    case NpcPower::HolyLight:
        // To get away from one too near, or as it goes badly.
        if (!v.foe_kindred || !v.sees || v.distance > NpcPowers::kLightReach) {
            return 0;
        }
        return v.lost > 0 && (v.distance < kPressed || v.health < 0.5f) ? 2 : v.distance < kPressed || v.fought > 8.0f ? 1 : 0;
    case NpcPower::DivineVision:
        // Whatever hides the player: it cannot know whether a wall or the blood does.
        return !v.sees && v.unseen >= kLost ? 2 : 0;
    }
    return 0;
}

bool NpcPowers::may_use(const sim::Entity& e) {
    // Bosses whose fights have an order of their own.
    const std::string_view c = e.classname();
    return sim::npc_character_class(c) && c != "npc_VBach" && c != "npc_VSabbatLeader" && c != "npc_VSheriffMan" &&
           !c.starts_with("npc_VChangBros") && !sim::hengeyokai_class(c) && !sim::gargoyle_class(c) &&
           !sim::andrei_blood_class(c) &&
           !formats::iequals(e.value("stattemplate"), "Bach"); // Him as he talks (npc_VHumanCombatant).
}

std::array<int, kNpcPowers> NpcPowers::levels(sim::World& world, sim::EntityId id) {
    std::array<int, kNpcPowers> out{};
    const sim::Entity* e = world.entity(id);
    const sim::Character* c = world.character(id);
    if (!e || !c || !may_use(*e)) {
        return out;
    }
    for (std::size_t i = 0; i < kNpcPowers; ++i) {
        const auto power = static_cast<NpcPower>(i);
        if (holy(power) == c->kindred) {
            continue; // Vampires have the blood's, mortals the holy.
        }
        const std::string name(power_name(power));
        const int rating = std::clamp(c->current(name), 0, 5);
        if (rating < 1) {
            continue;
        }
        if (power == NpcPower::BloodShield) {
            // Bishop Vick's, once.
            out[i] = formats::iequals(e->value("stattemplate"), "BishopVick") && rating >= 3 && e->value(kShieldUsed) != "1" ? 3 : 0;
        } else if (c->own("Active_" + name) <= 0) {
            out[i] = power == NpcPower::Protean     ? std::min(rating, 4) // No war form.
                     : power == NpcPower::HolyLight ? std::min(rating, kMostLight)
                                                    : rating;
        }
    }
    return out;
}

FightView NpcPowers::view(sim::World& world, const NpcCombat& combat, const PlayerState& state, sim::EntityId id,
                          float time) const {
    FightView v;
    const sim::Player* player = world.player();
    const sim::Entity* e = world.entity(id);
    const sim::Character* c = world.character(id);
    if (!player || !e || !c) {
        return v;
    }
    const formats::Vec3 at = e->position();
    v.hand_to_hand = !combat.shoots(id);
    v.distance = apart(at, player->feet());
    v.health = health_left(*c);
    v.foe_health = player->character() ? health_left(*player->character()) : 1.0f;
    v.foe_guards = state.guards;
    v.foe_gun = state.gun;
    v.blood = c->current("BloodPool");
    v.sees = !combat.hunting(id);
    v.foe_kindred = player->character() && player->character()->kindred;
    if (const auto m = minds_.find(id); m != minds_.end()) {
        v.fought = m->second.saw_at >= 0 ? time - m->second.saw_at : 0.0f;
        v.unseen = !v.sees && m->second.lost_at >= 0 ? time - m->second.lost_at : 0.0f;
        for (const auto& [when, share] : m->second.losses) {
            v.lost += time - when <= kLately ? share : 0.0f;
        }
    }
    for (const auto& [other, mind] : minds_) {
        const sim::Entity* o = other != id && mind.saw_at >= 0 ? world.entity(other) : nullptr;
        if (o && apart(o->position(), at) < kGroup) {
            ++v.friends;
            const sim::Character* theirs = world.character(other);
            const auto cast = casts_.find(other);
            v.presence_about |= (theirs && theirs->own("Active_Presence") > 0) ||
                                (cast != casts_.end() && cast->second.power == NpcPower::Presence);
        }
    }
    return v;
}

void NpcPowers::reset() { *this = {}; }

void NpcPowers::begin(sim::World& world, NpcActions& actions, sim::EntityId id, NpcPower power, int level, float time) {
    sim::Entity& e = *world.entity(id);
    if (!holy(power)) {
        world.character(id)->add("BloodPool", -1);
    }
    if (power == NpcPower::BloodShield) {
        e.set_value(std::string(kShieldUsed), "1");
    }
    casts_[id] = {power, level, time + kWarning};
    if (power == NpcPower::HolyLight) {
        light_at_ = time;
    }
    group_.emplace_back(id, time);
    begun_.emplace_back(id, power);
    sound_of(world, id, power_name(power), "Snd_ActivateUI");
    // It stands ready, its run stopped.
    actions.stop(world, id);
    const std::string held = world.rules() ? NpcCombat::weapon_suffix(*world.rules(), e.value("additionalequipment")) : "";
    // The holy light: the cross held up (every mortal's body has it).
    if (!(power == NpcPower::HolyLight && actions.loop(world, id, "ACT_IDLE_HOLY_LIGHT", time)) &&
        !actions.loop(world, id, "ACT_READY_" + held, time) && !actions.loop(world, id, "ACT_IDLE_" + held, time)) {
        actions.loop(world, id, "ACT_IDLE", time);
    }
    log_.push_back(name_of(e) + " calls on " + std::string(power_name(power)) + " " + std::to_string(level));
}

void NpcPowers::flash(sim::World& world, NpcActions& actions, sim::EntityId id, int level, float time) {
    // As Bach's (docs/scripting/bach.md#the-holy-light-and-the-teleport):
    // pow(level, 1.43) seconds. OpenBL's: it needs a clear line to the
    // player's eyes, where his asks the map's visibility alone, so that who
    // gets behind something during the warning is not blinded.
    actions.play(world, id, {"ACT_CAST_HOLY_LIGHT"}, time, 1.0f, false);
    const sim::Player* player = world.player();
    const sim::Entity& e = *world.entity(id);
    if (!player || player->dead() || !player->character() || !player->character()->kindred) {
        return;
    }
    const sim::Trace t = world.trace(sim::npc_eye(world, e), player->eye(), {0, 0, 0}, {0, 0, 0}, kSight, id);
    if (t.fraction >= 1.0f || t.entity == static_cast<std::int32_t>(player->id())) {
        blinding_ = std::max(blinding_, std::pow(static_cast<float>(level), 1.43f));
        log_.push_back(name_of(e) + " blinds the player with the holy light");
    } else {
        log_.push_back(name_of(e) + "'s holy light does not reach the player");
    }
}

void NpcPowers::take_effect(sim::World& world, NpcCombat& combat, sim::EntityId id, const Cast& cast) {
    if (cast.power == NpcPower::BloodShield) {
        world.discipline_hits().cast_on_self(world, "Thaumaturgy_Bloodshield", id);
        return;
    }
    sim::Character& c = *world.character(id);
    if (c.own("Active_" + std::string(power_name(cast.power))) > 0) {
        return; // A script gave it meanwhile: the script's.
    }
    sim::begin_discipline(c, power_name(cast.power), cast.level);
    if (const auto t = c.discipline_time.find("Active_" + std::string(power_name(cast.power)));
        holy(cast.power) && t != c.discipline_time.end()) {
        t->second.remaining = t->second.duration = kFaithLasts;
    }
    if (cast.power != NpcPower::Protean || cast.level < 2) {
        return;
    }
    // Claws in place of what it holds: those of the level.
    sim::Entity& e = *world.entity(id);
    const std::string now(e.value("additionalequipment"));
    const std::string wanted = cast.level >= 4 ? "item_w_claws_protean4" : "item_w_claws";
    if (now != wanted && (cast.level >= 4 || !claws(now)) && !combat.shoots(id) && combat.hold_weapon(world, id, wanted)) {
        e.set_value(std::string(kPutAway), now);
    }
}

void NpcPowers::run_out(sim::World& world, NpcActions& actions, NpcCombat& combat, float time, float dt) {
    static constexpr NpcPower kTimed[] = {NpcPower::Fortitude, NpcPower::Presence, NpcPower::Celerity, NpcPower::Potence,
                                          NpcPower::Protean, NpcPower::DivineVision, NpcPower::ShieldOfFaith};
    for (const sim::EntityId id : world.ids_of<sim::Npc>()) {
        auto* npc = dynamic_cast<sim::Npc*>(world.entity(id));
        sim::Character* c = npc && !npc->removed() ? world.character(id) : nullptr;
        if (!c) {
            continue;
        }
        if (!c->discipline_time.empty()) {
            std::array<bool, std::size(kTimed)> was{};
            for (std::size_t i = 0; i < was.size(); ++i) {
                was[i] = c->discipline_time.contains("Active_" + std::string(power_name(kTimed[i])));
            }
            if (sim::dead(*c)) {
                sim::end_all_disciplines(*c);
            } else {
                sim::run_disciplines(*c, dt);
            }
            for (std::size_t i = 0; i < was.size(); ++i) {
                if (was[i] && !c->discipline_time.contains("Active_" + std::string(power_name(kTimed[i])))) {
                    minds_[id].next_use = time + (holy(kTimed[i]) ? kFaithWait : kWait);
                    if (!sim::dead(*c)) {
                        sound_of(world, id, power_name(kTimed[i]), "Snd_DeactivateUI");
                        log_.push_back(name_of(*npc) + "'s " + std::string(power_name(kTimed[i])) + " ends");
                    }
                }
            }
        }
        npc->set_quickness(sim::own_celerity(*c));
        // What the claws took the place of, once they are gone and no swing
        // of theirs is under way.
        if (const std::string before(npc->value(kPutAway));
            !before.empty() && c->own("Active_Protean") <= 0 && !sim::dead(*c) && !actions.reacting(id)) {
            npc->set_value(std::string(kPutAway), "");
            combat.hold_weapon(world, id, before);
        }
    }
}

void NpcPowers::update(sim::World& world, NpcActions& actions, NpcCombat& combat, const PlayerState& state,
                       const std::function<bool(sim::EntityId)>& held, bool on, float time) {
    const float dt = last_ >= 0 ? std::clamp(time - last_, 0.0f, 0.25f) : 0.0f;
    last_ = time;
    run_out(world, actions, combat, time, dt);
    const sim::Player* player = world.player();

    // The warnings under way: a stake alone cuts one short, its blood gone.
    for (auto it = casts_.begin(); it != casts_.end();) {
        auto* npc = dynamic_cast<sim::Npc*>(world.entity(it->first));
        const sim::Character* c = npc ? world.character(it->first) : nullptr;
        if (!c || npc->removed() || sim::dead(*c)) {
            if (it->second.power == NpcPower::HolyLight) {
                lowered_.push_back(it->first);
            }
            it = casts_.erase(it);
            continue;
        }
        // A mortal's: whatever takes hold of them, a power or a bite.
        if (holy(it->second.power) && !it->second.flashed &&
            ((held && held(it->first)) || (player && player->feeding() == it->first))) {
            log_.push_back(name_of(*npc) + " loses " + std::string(power_name(it->second.power)) + ": held");
            minds_[it->first].next_use = time + kFaithWait;
            if (it->second.power == NpcPower::HolyLight) {
                lowered_.push_back(it->first);
            }
            it = casts_.erase(it);
            continue;
        }
        if (npc->staked()) {
            log_.push_back(name_of(*npc) + " loses " + std::string(power_name(it->second.power)) + ": staked");
            minds_[it->first].next_use = time + kWait;
            it = casts_.erase(it);
            continue;
        }
        if (time >= it->second.until) {
            const auto [id, cast] = *it;
            if (cast.power == NpcPower::HolyLight) {
                if (!cast.flashed) {
                    it->second.flashed = true;
                    it->second.until = time + kLightAfter;
                    flash(world, actions, id, cast.level, time);
                    ++it;
                    continue;
                }
                minds_[id].next_use = time + kFaithWait;
                lowered_.push_back(id);
                it = casts_.erase(it);
                continue;
            }
            it = casts_.erase(it);
            take_effect(world, combat, id, cast);
            continue;
        }
        if (player && !actions.reacting(it->first) && !combat.hunting(it->first)) {
            const formats::Vec3 at = npc->position(), to = player->feet();
            const float turn = std::remainder(std::atan2(to[1] - at[1], to[0] - at[0]) * kDegrees - npc->yaw(), 360.0f);
            npc->face(world, npc->yaw() + std::clamp(turn, -360.0f * dt, 360.0f * dt));
        }
        ++it;
    }
    if (!on || !player || player->dead()) {
        minds_.clear();
        return;
    }
    std::erase_if(group_, [&](const auto& g) { return time - g.second > kApart; });

    for (const sim::EntityId id : world.ids_of<sim::Npc>()) {
        // One that fights the player and sees them now.
        auto* npc = dynamic_cast<sim::Npc*>(world.entity(id));
        const sim::Character* c = npc && !npc->removed() && !npc->hidden() && combat.fighting(id) ? world.character(id) : nullptr;
        if (!c || sim::dead(*c) || combat.foe(id) != sim::kNoEntity || !combat.hates_player(world, id)) {
            if (const auto m = minds_.find(id); m != minds_.end()) {
                m->second.saw_at = m->second.lost_at = -1;
                m->second.health = -1;
                m->second.losses.clear();
            }
            continue;
        }
        Mind& mind = minds_[id];
        const float health = health_left(*c);
        if (mind.health >= 0 && health < mind.health) {
            mind.losses.emplace_back(time, mind.health - health);
        }
        mind.health = health;
        while (!mind.losses.empty() && time - mind.losses.front().first > kLately) {
            mind.losses.pop_front();
        }
        if (mind.saw_at < 0) {
            mind.saw_at = time;
            mind.next_think = std::max(mind.next_think, time + 1.0f); // It takes the player in first.
        }
        const bool hunts = combat.hunting(id);
        mind.lost_at = !hunts ? -1.0f : mind.lost_at < 0 ? time : mind.lost_at;
        if (time < mind.next_think) {
            continue;
        }
        mind.next_think = time + kThink;
        if (casting(id) || npc->staked() || actions.reacting(id) || (held && held(id)) ||
            (combat.in_cover(id) && !combat.out_of_cover(id)) || player->feeding() == id) {
            continue;
        }
        std::array<int, kNpcPowers> level = levels(world, id);
        // One power at a time, and a while after it; Vick's shield whenever.
        if (time < mind.next_use || !c->discipline_time.empty()) {
            std::fill(level.begin() + 1, level.end(), 0);
        }
        if (hunts) {
            // Looking for the player: only what helps it find them.
            const int sight = level[static_cast<std::size_t>(NpcPower::DivineVision)];
            level = {};
            level[static_cast<std::size_t>(NpcPower::DivineVision)] = sight;
        }
        if (time - light_at_ < kLightApart) {
            level[static_cast<std::size_t>(NpcPower::HolyLight)] = 0;
        }
        if (std::ranges::all_of(level, [](int l) { return l == 0; })) {
            continue;
        }
        const FightView v = view(world, combat, state, id, time);
        if (c->kindred && v.blood <= kKeptBlood) {
            continue;
        }
        int most = c->kindred && v.blood <= kSavedBlood ? 1 : 0;
        std::optional<NpcPower> chosen;
        for (std::size_t i = 0; i < kNpcPowers; ++i) {
            if (const int u = power_urgency(static_cast<NpcPower>(i), level[i], v); u > most) {
                most = u;
                chosen = static_cast<NpcPower>(i);
            }
        }
        if (!chosen) {
            continue;
        }
        const formats::Vec3 at = npc->position();
        if (std::ranges::any_of(group_, [&](const auto& g) {
                const sim::Entity* o = world.entity(g.first);
                return g.first != id && o && apart(o->position(), at) < kGroup;
            })) {
            continue; // One of its group has just begun one.
        }
        begin(world, actions, id, *chosen, level[static_cast<std::size_t>(*chosen)], time);
    }
}

} // namespace openbl::game
