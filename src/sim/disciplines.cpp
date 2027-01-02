#include "openbl/sim/disciplines.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/sim/creation.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/discipline_targets.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <sstream>

namespace openbl::sim {

namespace {

const formats::StatDef* discipline_def(const Rules& rules, std::string_view discipline) {
    for (const auto& category : rules.stats) {
        if (formats::iequals(category.key, "Disciplines")) {
            for (const auto& d : category.stats) {
                if (formats::iequals(d.internal_name, discipline) && !d.disabled) {
                    return &d;
                }
            }
        }
    }
    return nullptr;
}

std::string active_name(std::string_view discipline) {
    return "Active_" + std::string(discipline);
}

// An action's "Value": ">0", "<3", ">=2", "==1", "!=0" or a number (equal).
bool value_holds(std::string_view condition, int value) {
    std::size_t i = 0;
    while (i < condition.size() && (condition[i] == '<' || condition[i] == '>' || condition[i] == '=' || condition[i] == '!')) {
        ++i;
    }
    const std::string op(condition.substr(0, i));
    const int n = static_cast<int>(std::strtol(std::string(condition.substr(i)).c_str(), nullptr, 10));
    return op == ">"    ? value > n
           : op == "<"  ? value < n
           : op == ">=" ? value >= n
           : op == "<=" ? value <= n
           : op == "!=" ? value != n
                        : value == n;
}

// An action's Predependency keys all hold for the character (Protean's
// claws: one group for a Toreador, one for the rest).
bool action_allowed(const Character& character, const formats::StatAction& a) {
    return std::all_of(a.predependencies.begin(), a.predependencies.end(),
                       [&](const std::string& d) { return dependency_holds(character, d); });
}

// The trait effect groups the active stat's Effect actions put in force at
// `value`, in the actions' order.
std::vector<std::string> effects_at(const Character& character, const formats::StatDef& active, int value) {
    std::vector<std::string> out;
    for (const auto& a : active.actions) {
        if (!a.effect.empty() && a.triggers.empty() && value_holds(a.value, value) && action_allowed(character, a)) {
            out.push_back(a.effect);
        }
    }
    return out;
}

// Takes them off, the last action's first: a stat's change removes what no
// longer holds from its last action back to its first, then applies what
// newly holds from the first on (vampire.dll 0x1022ec20). The order is what
// keeps Protean's claws straight: its level 4 swaps the claws level 2 gave
// for stronger ones, and undone the other way round the swap would give the
// plain claws back after level 2's group had already taken them away.
void remove_effects_at(Character& character, const formats::StatDef& active, int value) {
    const std::vector<std::string> in_force = effects_at(character, active, value);
    for (auto e = in_force.rbegin(); e != in_force.rend(); ++e) {
        character.remove_effect(*e);
    }
}

// Whether raising `active` to `value` heals with blood: an Inc action whose
// function is BloodHealFunc (Active_Blood_Healing's; a mod may give it to
// another power, as the Antitribu mod does).
bool heals_with_blood(const Character& character, const formats::StatDef& active, int value) {
    return std::any_of(active.actions.begin(), active.actions.end(), [&](const formats::StatAction& a) {
        return formats::iequals(a.function, "BloodHealFunc") && formats::iequals(a.triggers, "Inc") &&
               value_holds(a.value, value) && action_allowed(character, a);
    });
}

// What healing with blood costs now (BloodHeal, vampire.dll 0x1033bf50, at
// 0x1033c170): a blood point, two once only aggravated damage is left;
// nothing unhurt.
int blood_heal_cost(const Character& character) {
    const int damage = character.current("Health");
    if (damage <= 0) {
        return 0;
    }
    return damage <= character.current("Health_Aggravated_Dmg") ? 2 : 1;
}

// Whether it also hurries the slow healing while it lasts: one of its
// effects a "Duration N%" on VampHeal_Type (the Unofficial Patch's and the
// Preludes' "Discipline (Blood_Heal)", 8%). Vanilla has no such group.
bool hurries_healing(const Character& character, const formats::StatDef& active) {
    return std::any_of(active.actions.begin(), active.actions.end(), [&](const formats::StatAction& a) {
        const formats::TraitEffectGroup* g = a.effect.empty() ? nullptr : character.rules().trait_effect(a.effect);
        return g && std::any_of(g->effects.begin(), g->effects.end(), [](const auto& e) {
                   return formats::iequals(e.trait, "VampHeal_Type") &&
                          formats::iequals(std::string_view(e.modifier).substr(0, 8), "Duration");
               });
    });
}

// The healing a use of it does by itself (docs/scripting/disciplines.md
// #blood-healing). *OpenBL's:* where it hurries the slow healing, that
// starts at once (Player::discipline_sounds) instead of at the next point's
// old time; where it does not, the blood heals as a drunk point does. The
// original heals one point, half a second later, for its blood.
void blood_heal(Character& character, const formats::StatDef& active) {
    if (hurries_healing(character, active)) {
        character.heal_at_once = true;
    } else {
        heal(character, character.rules().health.blood_to_health);
    }
    character.blood_heal_began = true;
}

// Its Inc actions at the value it was raised to: "BloodPool -1" changes a
// stat; BloodHealFunc heals.
void run_inc_actions(Character& character, const formats::StatDef& active, int value) {
    for (const auto& a : active.actions) {
        if (!formats::iequals(a.triggers, "Inc") || !value_holds(a.value, value) || !action_allowed(character, a)) {
            continue;
        }
        if (!a.stat.empty()) {
            std::istringstream in(a.stat);
            std::string stat;
            int amount = 0;
            in >> stat >> amount;
            character.add(stat, amount);
        }
        if (!a.effect.empty()) {
            // An effect raising it puts in force (once) until it ends: Blood Buff.
            const auto& in_force = character.effects();
            if (std::none_of(in_force.begin(), in_force.end(),
                             [&](const std::string& e) { return formats::iequals(e, a.effect); })) {
                character.add_effect(a.effect);
            }
        }
        if (formats::iequals(a.function, "BloodHealFunc")) {
            blood_heal(character, active);
        }
    }
}

bool flag(const formats::StatDef& d, std::string_view key) {
    return formats::vdata_field(d.fields, key) == "1";
}

// Initial_N or Add_N, read as whole seconds (CVStatInfo_t's load,
// 0x101fe4b1: (int) of the float, so Blood_Healing's 0.1 is 0).
double duration_of(const std::vector<float>& durations, int level) {
    if (durations.empty()) {
        return 0;
    }
    return std::trunc(durations[static_cast<std::size_t>(std::clamp(level, 1, static_cast<int>(durations.size())) - 1)]);
}

// That time as the character's effects make it: a "Duration N%" on the
// discipline (the occult items' Long Durations, Zharalketh's Obfuscate
// 140%, the Blood Buff one's 200%) scales it, the last such effect alone
// (the raise, 0x100d9220 at 0x100d92a1; renewing, 0x100d8830 at
// 0x100d8f20: percent x seconds x 0.01, not whole any more).
double duration_for(const Character& character, std::string_view discipline, double seconds) {
    const int percent = character.effect_percent("Duration", discipline);
    return percent == 100 ? seconds : percent * seconds * 0.01;
}

// Renewing passes this many blood points straight off the pool: three
// for Blood Buff (its id, 4, hard-coded at 0x100d8d97), else one.
int renew_cost(std::string_view discipline) {
    return formats::iequals(discipline, "Corpus_Vampirus") ? 3 : 1;
}

} // namespace

bool discipline_aimed(const Rules& rules, std::string_view discipline) {
    const formats::StatDef* def = discipline_def(rules, discipline);
    return def && formats::vdata_field(def->fields, "Is_Instant") == "0";
}

Activation activate_discipline(Character& character, std::string_view discipline, int level, bool allow_renewables) {
    const Rules& rules = character.rules();
    const formats::StatDef* def = discipline_def(rules, discipline);
    const std::string name = active_name(def ? std::string_view(def->internal_name) : discipline);
    const formats::StatDef* active = rules.stat(name);
    // An aimed one asks nothing of an active stat: a mod's may have none.
    const bool aimed = discipline_aimed(rules, discipline);
    if (!def || (!active && !aimed)) {
        return Activation::Unknown;
    }
    const int rating = character.current(def->internal_name);
    if (level <= 0) {
        level = rating;
    }
    if (rating < 1 || level > rating) {
        return Activation::NotHad;
    }
    if (aimed) {
        return Activation::Targeted;
    }
    const int now = character.own(name);
    // With Auto Renew (IsRenewable is the flag and the cvar, 0x101fec30),
    // using one that is on turns it off, at any level: no blood back.
    if (allow_renewables && flag(*def, "Is_Renewable") && now > 0) {
        end_discipline(character, def->internal_name);
        return Activation::TurnedOff;
    }
    if (now >= level) {
        // On at the level asked (a passive one, as every vanilla instant
        // one is, is raised to its dots, so: on at its dots): renewed,
        // whatever its Is_Renewable says (0x100d8d7c). The blood straight
        // off the pool, without its Inc actions or IncPredependencies; Add_N
        // more seconds; the HUD's bar full again. No sound, message or
        // output; without the blood, nothing.
        if (heals_with_blood(character, *active, now)) {
            // *OpenBL's* (agreed): healing with blood again goes on for as
            // long again, for its blood; the original takes the blood and
            // gives nothing (Add_N is 0).
            const int blood = blood_heal_cost(character);
            if (blood == 0) {
                return Activation::Silent; // Unhurt.
            }
            if (character.current("BloodPool") < blood) {
                return Activation::Conditions;
            }
            character.add("BloodPool", -blood);
            auto& time = character.discipline_time[name];
            time.remaining = std::max(time.remaining, 0.0) +
                             duration_for(character, def->internal_name, duration_of(active->initial_durations, now));
            time.duration = time.remaining;
            if (!hurries_healing(character, *active)) {
                blood_heal(character, *active);
            }
            return Activation::Renewed;
        }
        const int cost = renew_cost(def->internal_name);
        if (character.current("BloodPool") < cost) {
            return Activation::Silent;
        }
        character.add("BloodPool", -cost);
        auto& time = character.discipline_time[name];
        if (time.remaining >= 0) {
            time.remaining += duration_for(character, def->internal_name, duration_of(active->add_durations, now));
            time.duration = time.remaining;
        }
        return Activation::Renewed;
    }
    for (const std::string& condition : active->inc_predependencies) {
        // ObfuscateCanInc is the engine's, not a stat (0x101467b0): the
        // cover's own test at the level asked for, against what the player
        // does now, and no broken cover still within its reset delay
        // (openbl/sim/perception.hpp, which says why when it is refused).
        // Obfuscate failing with 2 blood or more says nothing more
        // (0x100d8cf1, 0x100d8d56); else "Need More Blood".
        bool held = false;
        if (condition.starts_with("ObfuscateCanInc")) {
            held = now >= 1 || // Up already, at a lower level: nothing asked.
                   ((obfuscate_breaking(level) & character.obfuscate_actions) == 0 && !character.obfuscate_recovering);
            if (!held) {
                character.obfuscate_refused = level;
            }
        } else {
            held = dependency_holds(character, condition);
        }
        if (!held) {
            return formats::iequals(def->internal_name, "Obfuscate") && character.current("BloodPool") >= 2
                       ? Activation::Silent
                       : Activation::Conditions;
        }
    }
    if (heals_with_blood(character, *active, level)) {
        // The blood goes as it is used (*OpenBL's*: the original's at the
        // point it heals, half a second later), less what the power's own
        // "BloodPool -1" takes. Unhurt there is nothing to heal, and nothing
        // happens (*OpenBL's*: the original hurries the healing all the
        // same, for nothing).
        int blood = blood_heal_cost(character);
        if (blood == 0) {
            return Activation::Silent;
        }
        if (character.current("BloodPool") < blood) {
            return Activation::Conditions;
        }
        for (const auto& a : active->actions) {
            std::istringstream in(a.stat);
            std::string stat;
            int amount = 0;
            if (formats::iequals(a.triggers, "Inc") && value_holds(a.value, level) && in >> stat >> amount &&
                formats::iequals(stat, "BloodPool") && action_allowed(character, a)) {
                blood += amount;
            }
        }
        if (blood > 0) {
            character.add("BloodPool", -blood);
        }
    }
    auto& time = character.discipline_time[name];
    remove_effects_at(character, *active, now);
    character.set(name, level);
    run_inc_actions(character, *active, level);
    for (const std::string& e : effects_at(character, *active, level)) {
        character.add_effect(e);
    }
    const double initial = duration_for(character, def->internal_name, duration_of(active->initial_durations, level));
    int order = 0;
    for (const auto& [other, t] : character.discipline_time) {
        order = std::max(order, t.order);
    }
    time = {initial, initial, order + 1};
    character.discipline_activations.push_back(name);
    return Activation::Activated;
}

bool healing_with_blood(const Character& character) {
    return std::any_of(character.discipline_time.begin(), character.discipline_time.end(), [&](const auto& t) {
        const formats::StatDef* active = character.rules().stat(t.first);
        return active && heals_with_blood(character, *active, character.own(t.first)) &&
               hurries_healing(character, *active);
    });
}

void end_discipline(Character& character, std::string_view discipline) {
    const std::string name = active_name(discipline);
    const formats::StatDef* active = character.rules().stat(name);
    const int now = character.own(name);
    if (!active || now <= 0) {
        character.discipline_time.erase(name);
        return;
    }
    remove_effects_at(character, *active, now);
    for (const auto& a : active->actions) {
        if (formats::iequals(a.triggers, "Inc") && !a.effect.empty()) {
            character.remove_effect(a.effect);
        }
    }
    character.set(name, 0);
    character.discipline_time.erase(name);
}

bool set_scripted_discipline(Character& character, std::string_view discipline, int level) {
    static constexpr std::pair<std::string_view, std::string_view> kNames[] = {
        {"auspex", "Auspex"},       {"celerity", "Celerity"},        {"corpus_vampirus", "Corpus_Vampirus"},
        {"fortitude", "Fortitude"}, {"obfuscate", "Obfuscate"},      {"potence", "Potence"},
        {"presence", "Presence"},   {"shield_of_faith", "Shield_Of_Faith"}, {"divine_vision", "Divine_Vision"},
        {"mind_shield", "Mind_Shield"},
    };
    if (level < 0 || level > 5) {
        return false;
    }
    std::string_view internal;
    if (!original_discipline(discipline)) {
        const formats::StatDef* added = discipline_def(character.rules(), discipline);
        if (added && formats::vdata_field(added->fields, "Is_Instant") != "0") {
            internal = added->internal_name;
        }
    }
    for (const auto& [key, stat] : kNames) {
        if (formats::iequals(key, discipline)) {
            internal = stat;
        }
    }
    const formats::StatDef* def = internal.empty() ? nullptr : discipline_def(character.rules(), internal);
    const std::string name = active_name(def ? std::string_view(def->internal_name) : internal);
    const formats::StatDef* active = character.rules().stat(name);
    if (!def || !active) {
        return false;
    }
    if (level == 0) {
        end_discipline(character, def->internal_name);
        return true;
    }
    remove_effects_at(character, *active, character.own(name));
    character.set(name, level);
    for (const std::string& e : effects_at(character, *active, level)) {
        character.add_effect(e);
    }
    character.discipline_time.erase(name); // No end of its own.
    return true;
}

bool begin_discipline(Character& character, std::string_view discipline, int level) {
    const formats::StatDef* def = discipline_def(character.rules(), discipline);
    const std::string name = active_name(def ? std::string_view(def->internal_name) : discipline);
    const formats::StatDef* active = character.rules().stat(name);
    if (!def || !active || level < 1 || level > 5) {
        return false;
    }
    remove_effects_at(character, *active, character.own(name));
    character.set(name, level);
    for (const std::string& e : effects_at(character, *active, level)) {
        character.add_effect(e);
    }
    const double seconds = duration_for(character, def->internal_name, duration_of(active->initial_durations, level));
    character.discipline_time[name] = {seconds, seconds, 1};
    return true;
}

float own_celerity(const Character& character) {
    const auto it = character.discipline_time.find("Active_Celerity");
    return it != character.discipline_time.end() && it->second.remaining > 0 ? celerity_rate(character) : 1.0f;
}

bool original_discipline(std::string_view discipline) {
    static constexpr std::string_view kNames[] = {
        "Animalism", "Auspex", "Blood_Healing", "Celerity", "Corpus_Vampirus", "Dementation", "Dominate",
        "Fortitude", "Obfuscate", "Potence", "Presence", "Protean", "Thaumaturgy", "Shield_of_Faith",
        "Divine_Vision", "Holy_Light", "Mind_Shield",
    };
    return std::any_of(std::begin(kNames), std::end(kNames),
                       [&](std::string_view n) { return formats::iequals(n, discipline); });
}

void added_discipline_event(World& world, const Player& player, std::string_view discipline, int level, bool ended) {
    const Character* c = player.character();
    const formats::StatDef* def = c && !original_discipline(discipline) ? discipline_def(c->rules(), discipline) : nullptr;
    if (!def) {
        return;
    }
    const std::string key = ended ? "OnDeactivate" : "OnActivate";
    for (const EntityId e : world.player_events()) {
        world.entity(e)->fire_output(world, key + def->internal_name, player.id(), std::to_string(level));
    }
    std::string statement(formats::vdata_field(def->fields, key));
    constexpr std::string_view kLevel = "{level}";
    for (std::size_t at = 0; (at = statement.find(kLevel, at)) != std::string::npos;) {
        const std::string n = std::to_string(level);
        statement.replace(at, kLevel.size(), n);
        at += n.size();
    }
    if (!statement.empty()) {
        world.queue_script(statement, 0, {player.id(), player.id()});
    }
}

void end_all_disciplines(Character& character) {
    for (const auto& a : active_disciplines(character)) {
        end_discipline(character, a.discipline);
    }
}

void run_disciplines(Character& character, double seconds, bool allow_renewables) {
    std::vector<std::string> ended;
    for (auto& [name, time] : character.discipline_time) {
        if (time.remaining < 0) {
            continue; // No end.
        }
        if (character.lurking && formats::iequals(name, "Active_Obfuscate")) {
            continue; // Keeping still: its timer paused.
        }
        time.remaining -= seconds;
        if (time.remaining > 0) {
            continue;
        }
        // Auto Renew (AutoRenew, 0x100d94a0, from the expiry, 0x10230910):
        // a renewable one restarts itself for a blood point (Blood Buff's
        // too) while the pool has one, its new time Initial_N at twice its
        // level (PostRaise given the level as both what is added and what
        // was there, 0x100d9220: Initial_2 at level 1, Initial_5 from 3),
        // with OnActivate<X> again.
        const formats::StatDef* def = discipline_def(character.rules(), std::string_view(name).substr(7));
        const formats::StatDef* active = character.rules().stat(name);
        const int level = character.current(name);
        if (allow_renewables && def && active && flag(*def, "Is_Renewable") && level > 0 &&
            character.current("BloodPool") >= 1) {
            character.add("BloodPool", -1);
            const double initial =
                duration_for(character, def->internal_name, duration_of(active->initial_durations, std::min(2 * level, 5)));
            time.remaining = initial;
            time.duration = initial;
            character.discipline_restarts.push_back(name);
            continue;
        }
        // Protean's does not run out while its bearer is in a paired act:
        // the expiry asks the character (its vtbl 0x4a0, 0x10348ba0: the
        // pair state set and the stat Active_Protean) and, told so, tries
        // again a second later (0x10230a2c).
        if (character.paired && formats::iequals(name, "Active_Protean")) {
            time.remaining = 1.0;
            continue;
        }
        ended.push_back(name.substr(7)); // After "Active_".
    }
    for (const std::string& d : ended) {
        end_discipline(character, d);
    }
}

AuraSight aura_sight(const Character& character) {
    AuraSight sight;
    const int auspex = character.current("Active_Auspex");
    const int divine = character.current("Active_Divine_Vision");
    const int protean = character.current("Active_Protean");
    int level = std::max(auspex, 0);
    if (level > 0) {
        sight.kind = AuraSight::Kind::Aura;
    }
    if (divine > level) {
        level = divine;
        sight.kind = AuraSight::Kind::Aura;
        sight.divine = true;
    }
    if (protean > level) {
        level = protean;
        sight.kind = AuraSight::Kind::Heat;
        sight.divine = false;
    }
    if (level <= 0) {
        return {};
    }
    sight.level = level;
    if (const formats::StatDef* def = discipline_def(character.rules(), "Auspex")) {
        if (const auto it = def->tables.find("Auspex_Radius"); it != def->tables.end() && !it->second.empty()) {
            sight.radius = static_cast<float>(it->second[std::min<std::size_t>(level, it->second.size() - 1)]);
        }
    }
    return sight;
}

std::string aura_effect(std::string_view mood, bool kindred, bool diablerist) {
    return "D_AuspexAura_" + std::string(mood) + "_" + (diablerist ? "Diablerist_" : kindred ? "Kindred_" : "") +
           "Emitter";
}

void discipline_acts(World& world, const Player& player) {
    const Character* c = player.character();
    if (!c) {
        return;
    }
    if (const int celerity = std::min(c->current("Active_Celerity"), 5); celerity > 1) {
        const formats::Vec3 v = player.velocity(), b = player.base_velocity();
        if (v[0] * v[0] + v[1] * v[1] + v[2] * v[2] > 12.0f || b[0] * b[0] + b[1] * b[1] + b[2] * b[2] > 0.0f) {
            world.supernatural_act(celerity - 1, 0.5, "Celerity " + std::to_string(celerity));
        }
    }
    static constexpr int kProtean[] = {1, 2, 2, 4, 5};
    if (const int protean = std::min(c->current("Active_Protean"), 5); protean > 0) {
        world.supernatural_act(kProtean[protean - 1], -1, "Protean " + std::to_string(protean));
    }
}

std::string_view aura_mood(NpcState state, bool hates_player, bool frenzied, bool confused) {
    if (frenzied) {
        return "Frenzied";
    }
    if (confused) {
        return "Confused";
    }
    switch (state) {
    case NpcState::Combat:
    case NpcState::Hunting:
        return "Angry";
    case NpcState::Alert:
    case NpcState::CriminalSuspicion:
        return "Suspicious";
    case NpcState::Playdead:
    case NpcState::Prone:
    case NpcState::Fleeing:
    case NpcState::Retreating:
    case NpcState::Cowering:
    case NpcState::Oblivious:
        return "Afraid";
    case NpcState::Dead:
        return "";
    default:
        return hates_player ? "Calm" : "Innocent";
    }
}

float celerity_rate(const Character& character) {
    static constexpr float kWorld[6] = {1.0f, 0.84f, 0.73f, 0.62f, 0.51f, 0.40f};
    const int level = std::clamp(character.current("Active_Celerity"), 0, 5);
    const float lag = character.celerity_lag;
    return lag == 0.0f ? 1.0f / kWorld[level] : std::exp(lag) / kWorld[level];
}

float celerity_wait(const Character& character, float seconds) {
    const float lag = character.celerity_lag, speed = character.celerity_lag_speed;
    if (lag == 0.0f || speed <= 0.0f || seconds <= 0.0f) {
        return seconds / celerity_rate(character);
    }
    // While it eases, e^(speed t) of the pace it has now; then its level's.
    const float eased = std::min(std::abs(lag) / speed, seconds), way = lag > 0 ? speed : -speed;
    const float now = 1.0f / celerity_rate(character);
    return now * (std::exp(way * eased) - 1.0f) / way + (seconds - eased) * now * std::exp(lag);
}

void ease_celerity(Character& character, double seconds) {
    const int level = std::clamp(character.current("Active_Celerity"), 0, 5);
    const float step = character.celerity_lag_speed * static_cast<float>(std::max(seconds, 0.0));
    character.celerity_lag = character.celerity_lag > 0 ? std::max(character.celerity_lag - step, 0.0f)
                                                        : std::min(character.celerity_lag + step, 0.0f);
    if (character.celerity_seen >= 0 && character.celerity_seen != level) {
        // From the pace it had: celerity_rate's as it was, over what it is to be.
        static constexpr float kWorld[6] = {1.0f, 0.84f, 0.73f, 0.62f, 0.51f, 0.40f};
        character.celerity_lag += std::log(kWorld[level] / kWorld[character.celerity_seen]);
        character.celerity_lag_speed = std::abs(character.celerity_lag) / kCelerityEase;
    }
    character.celerity_seen = level;
}

float celerity_ending(const Character& character, bool allow_renewables) {
    const auto it = character.discipline_time.find("Active_Celerity");
    if (it == character.discipline_time.end() || it->second.remaining <= 0 || it->second.remaining >= 1.0) {
        return 0.0f;
    }
    const formats::StatDef* def = discipline_def(character.rules(), "Celerity");
    if (allow_renewables && def && flag(*def, "Is_Renewable") && character.current("BloodPool") >= 1) {
        return 0.0f;
    }
    const float t = 1.0f - static_cast<float>(it->second.remaining);
    return t * 0.5f * (1.0f - std::cos(t * 3.0f * 6.2831853f));
}

MotionTrail motion_trail(const Character& character, float movement_multiplier, bool player) {
    const int level = std::clamp(character.fx("Fx_Motion_Trail") + (movement_multiplier > 1.0f ? 3 : 0), 0, 5);
    if (level <= 0) {
        return {};
    }
    // C_BaseAnimating's DrawModel (client.dll 0x10098822); others' are
    // npc_motiontrailscale (4) times as far apart.
    const float share = static_cast<float>(level) * 0.2f;
    const int count = level + 2;
    return {count, (share * share * 0.06f + 0.015f) / static_cast<float>(count) * (player ? 1.0f : 4.0f)};
}

int potence_hit(const Character& attacker, float points, bool killed) {
    if (attacker.current("Active_Potence") <= 0) {
        return 0;
    }
    return killed ? 4 : points > 5 ? 3 : points > 1 ? 2 : 1;
}

std::vector<DisciplineParticle> discipline_particles(const Character& character) {
    std::vector<DisciplineParticle> out;
    if (!character.any_active_discipline()) {
        return out; // Most characters, most of the time.
    }
    for (const auto& category : character.rules().stats) {
        if (!formats::iequals(category.key, "ActiveDisciplines")) {
            continue;
        }
        for (const auto& s : category.stats) {
            const int level = character.own(s.internal_name); // (Not one held up by its minimum alone.)
            if (level <= 0 || s.internal_name.size() <= 7) {
                continue;
            }
            for (const auto& a : s.actions) {
                if (a.triggers.empty() && value_holds(a.value, level) && action_allowed(character, a)) {
                    for (const auto& p : a.particles) {
                        out.push_back({s.internal_name.substr(7), p, a.value});
                    }
                }
            }
        }
    }
    return out;
}

std::vector<DisciplineParticle> discipline_particles(const Character& character, std::string_view discipline, int level) {
    std::vector<DisciplineParticle> out;
    if (const formats::StatDef* active = character.rules().stat(active_name(discipline))) {
        for (const auto& a : active->actions) {
            if (a.triggers.empty() && value_holds(a.value, level) && action_allowed(character, a)) {
                for (const auto& p : a.particles) {
                    out.push_back({std::string(discipline), p, a.value});
                }
            }
        }
    }
    return out;
}

std::vector<ActiveDiscipline> active_disciplines(const Character& character) {
    std::vector<ActiveDiscipline> out;
    std::vector<int> orders;
    for (const auto& category : character.rules().stats) {
        if (!formats::iequals(category.key, "ActiveDisciplines")) {
            continue;
        }
        for (const auto& s : category.stats) {
            const int level = character.own(s.internal_name); // (Not one held up by its minimum alone.)
            if (level <= 0 || s.internal_name.size() <= 7) {
                continue;
            }
            ActiveDiscipline a{s.internal_name.substr(7), level, 0, 0, 0};
            int order = 0;
            if (const auto it = character.discipline_time.find(s.internal_name); it != character.discipline_time.end()) {
                a.remaining = it->second.remaining;
                a.duration = it->second.duration;
                order = it->second.order;
            }
            // Its colour: how many disciplines the character has before it.
            for (const auto& c : character.rules().stats) {
                if (!formats::iequals(c.key, "Disciplines")) {
                    continue;
                }
                for (const auto& d : c.stats) {
                    if (formats::iequals(d.internal_name, a.discipline)) {
                        break;
                    }
                    if (!d.disabled && !hidden_on_sheet(d) && character.current(d.internal_name) >= 1) {
                        ++a.colour;
                    }
                }
            }
            out.push_back(std::move(a));
            orders.push_back(order);
        }
    }
    // In the order they were turned on.
    std::vector<std::size_t> index(out.size());
    for (std::size_t i = 0; i < index.size(); ++i) {
        index[i] = i;
    }
    std::stable_sort(index.begin(), index.end(), [&](std::size_t a, std::size_t b) { return orders[a] < orders[b]; });
    std::vector<ActiveDiscipline> sorted;
    for (std::size_t i : index) {
        sorted.push_back(out[i]);
    }
    return sorted;
}

std::string select_next_discipline(Character& character, bool previous) {
    const auto usable = usable_disciplines(character);
    const auto shown = character.shown_discipline();
    if (usable.empty() || !shown) {
        return {};
    }
    // Its powers first: the next one up to those it offers, the previous
    // one down to the first.
    if (character.has_powers(shown->discipline) &&
        (previous ? shown->level > 1 : shown->level < character.power_count(shown->discipline))) {
        character.selected_discipline = shown->discipline;
        character.selected_level = shown->level + (previous ? -1 : 1);
        return shown->discipline;
    }
    // Then the discipline after (before) it, around the ends; with no
    // other, nothing changes (the powers do not wrap).
    std::size_t at = 0; // The original's place for one not found.
    for (std::size_t i = 0; i < usable.size(); ++i) {
        if (formats::iequals(usable[i], shown->discipline)) {
            at = i;
            break;
        }
    }
    const std::size_t n = usable.size();
    if (n < 2) {
        return shown->discipline;
    }
    const std::string& picked = usable[previous ? (at + n - 1) % n : (at + 1) % n];
    character.selected_discipline = picked;
    // Forward: its first power; back: its last (0 for one used whole).
    character.selected_level = previous ? character.power_count(picked) : character.has_powers(picked) ? 1 : 0;
    return picked;
}

bool discipline_unready(const World& world, const Character& character, const DisciplinePower& shown,
                        bool allow_renewables) {
    const formats::StatDef* def = character.rules().stat(shown.discipline);
    if (allow_renewables && def && formats::vdata_field(def->fields, "Is_Renewable") == "1" &&
        character.current("Active_" + shown.discipline) != 0) {
        return true;
    }
    if (!character.has_powers(shown.discipline)) {
        return false; // Used whole: no power of its own recovers.
    }
    const formats::DisciplineTarget* power = character.rules().discipline_power(shown.discipline, shown.level);
    return power && world.discipline_hits().ready_at(power->internal_name) > world.time();
}

Activation activate_selected_discipline(Character& character, bool allow_renewables) {
    const auto shown = character.shown_discipline();
    return shown ? activate_discipline(character, shown->discipline, shown->level, allow_renewables)
                 : Activation::Unknown;
}

std::string discipline_feedback(const Character& character, std::string_view discipline, int level, bool lowered) {
    if (discipline.starts_with("Active_")) {
        discipline.remove_prefix(7);
    }
    const formats::StatDef* def = discipline_def(character.rules(), discipline);
    const std::string name = def && !def->name.empty() ? def->name : std::string(discipline);
    return (lowered ? "-" : "") + name + " ( " + std::to_string(level) + " )";
}

std::string_view activation_message(Activation a) {
    switch (a) {
    case Activation::Activated:
    case Activation::Renewed:
    case Activation::TurnedOff:
    case Activation::Silent:
        return {};
    case Activation::Unknown:
    case Activation::NotHad:
        return "You have no such discipline.";
    case Activation::Targeted:
        return "That power is aimed at others: the game casts it at whoever is in view.";
    case Activation::Conditions:
        return "Need More Blood";
    }
    return {};
}

std::vector<std::string> usable_disciplines(const Character& character) {
    std::vector<std::string> out;
    for (const auto& category : character.rules().stats) {
        if (!formats::iequals(category.key, "Disciplines")) {
            continue;
        }
        // Each one's place: its Force_Ordering, else the next number from 1
        // that no other has.
        std::vector<int> place(category.stats.size(), -1);
        for (std::size_t i = 0; i < place.size(); ++i) {
            const int forced =
                std::atoi(std::string(formats::vdata_field(category.stats[i].fields, "Force_Ordering")).c_str());
            place[i] = forced != 0 ? forced : -1;
        }
        int next = 1;
        for (std::size_t i = 0; i < place.size(); ++i) {
            if (place[i] != -1) {
                continue;
            }
            while (std::find(place.begin(), place.end(), next) != place.end()) {
                ++next;
            }
            place[i] = next++;
        }
        std::vector<std::size_t> order(place.size());
        for (std::size_t i = 0; i < order.size(); ++i) {
            order[i] = i;
        }
        std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return place[a] < place[b]; });
        for (std::size_t i : order) {
            const auto& d = category.stats[i];
            if (!d.disabled && character.current(d.internal_name) >= 1) {
                out.push_back(d.internal_name);
            }
        }
    }
    return out;
}

bool action_predependencies_hold(const Character& character, const formats::StatAction& action) {
    return action_allowed(character, action);
}

bool action_value_holds(std::string_view condition, int value) {
    return value_holds(condition, value);
}

} // namespace openbl::sim
