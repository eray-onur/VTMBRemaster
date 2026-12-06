#include "openbl/sim/disciplines.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/sim/creation.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/discipline_targets.hpp"
#include "openbl/sim/world.hpp"

#include <algorithm>
#include <cctype>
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

// The trait effect groups the active stat's Effect actions put in force at `value`.
std::vector<std::string> effects_at(const formats::StatDef& active, int value) {
    std::vector<std::string> out;
    for (const auto& a : active.actions) {
        if (!a.effect.empty() && a.triggers.empty() && value_holds(a.value, value)) {
            out.push_back(a.effect);
        }
    }
    return out;
}

// Its Inc actions at the value it was raised to: "BloodPool -1" changes a
// stat; BloodHealFunc heals (rules.txt: a blood point is 10 health).
void run_inc_actions(Character& character, const formats::StatDef& active, int value) {
    for (const auto& a : active.actions) {
        if (!formats::iequals(a.triggers, "Inc") || !value_holds(a.value, value)) {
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
            // A blood point's health, healed as feeding heals it.
            heal(character, character.rules().health.blood_to_health);
        }
    }
}

bool flag(const formats::StatDef& d, std::string_view key) {
    return formats::vdata_field(d.fields, key) == "1";
}

double duration_of(const std::vector<float>& durations, int level) {
    if (durations.empty()) {
        return 0;
    }
    return durations[static_cast<std::size_t>(std::clamp(level, 1, static_cast<int>(durations.size())) - 1)];
}

} // namespace

Activation activate_discipline(Character& character, std::string_view discipline, int level) {
    const Rules& rules = character.rules();
    const formats::StatDef* def = discipline_def(rules, discipline);
    const std::string name = active_name(def ? std::string_view(def->internal_name) : discipline);
    const formats::StatDef* active = rules.stat(name);
    if (!def || !active) {
        return Activation::Unknown;
    }
    const int rating = character.current(def->internal_name);
    if (level <= 0) {
        level = rating;
    }
    if (rating < 1 || level > rating) {
        return Activation::NotHad;
    }
    if (formats::vdata_field(def->fields, "Is_Instant") == "0") {
        return Activation::Targeted;
    }
    for (const std::string& condition : active->inc_predependencies) {
        // ObfuscateCanInc is the engine's, not a stat: whether no one sees the
        // player (openbl/sim/perception.hpp).
        if (condition.starts_with("ObfuscateCanInc")) {
            if (character.watched) {
                return Activation::Conditions;
            }
            continue;
        }
        if (!dependency_holds(character, condition)) {
            return Activation::Conditions;
        }
    }
    const int now = character.current(name);
    auto& time = character.discipline_time[name];
    if (now == level) {
        // Renewing: more time, at the cost of activating.
        if (!flag(*def, "Is_Renewable")) {
            return Activation::NotRenewable;
        }
        run_inc_actions(character, *active, level);
        const double add = duration_of(active->add_durations, level);
        if (time.remaining >= 0) {
            time.remaining += add;
            time.duration += add;
        }
        character.discipline_activations.push_back(name);
        return Activation::Renewed;
    }
    for (const std::string& e : effects_at(*active, now)) {
        character.remove_effect(e);
    }
    character.set(name, level);
    run_inc_actions(character, *active, level);
    for (const std::string& e : effects_at(*active, level)) {
        character.add_effect(e);
    }
    const double initial = duration_of(active->initial_durations, level);
    int order = 0;
    for (const auto& [other, t] : character.discipline_time) {
        order = std::max(order, t.order);
    }
    time = {initial, initial, order + 1};
    character.discipline_activations.push_back(name);
    return Activation::Activated;
}

void end_discipline(Character& character, std::string_view discipline) {
    const std::string name = active_name(discipline);
    const formats::StatDef* active = character.rules().stat(name);
    const int now = character.current(name);
    if (!active || now <= 0) {
        character.discipline_time.erase(name);
        return;
    }
    for (const std::string& e : effects_at(*active, now)) {
        character.remove_effect(e);
    }
    for (const auto& a : active->actions) {
        if (formats::iequals(a.triggers, "Inc") && !a.effect.empty()) {
            character.remove_effect(a.effect);
        }
    }
    character.set(name, 0);
    character.discipline_time.erase(name);
}

void end_all_disciplines(Character& character) {
    for (const auto& a : active_disciplines(character)) {
        end_discipline(character, a.discipline);
    }
}

void run_disciplines(Character& character, double seconds) {
    std::vector<std::string> ended;
    for (auto& [name, time] : character.discipline_time) {
        if (time.remaining < 0) {
            continue; // No end.
        }
        if (character.lurking && formats::iequals(name, "Active_Obfuscate")) {
            continue; // Keeping still: its timer paused.
        }
        time.remaining -= seconds;
        if (time.remaining <= 0) {
            ended.push_back(name.substr(7)); // After "Active_".
        }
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

float celerity_rate(const Character& character) {
    static constexpr float kWorld[6] = {1.0f, 0.84f, 0.73f, 0.62f, 0.51f, 0.40f};
    const int level = std::clamp(character.current("Active_Celerity"), 0, 5);
    return 1.0f / kWorld[level];
}

int potence_hit(const Character& attacker, float points, bool killed) {
    if (attacker.current("Active_Potence") <= 0) {
        return 0;
    }
    return killed ? 4 : points > 5 ? 3 : points > 1 ? 2 : 1;
}

std::vector<DisciplineParticle> discipline_particles(const Character& character) {
    std::vector<DisciplineParticle> out;
    for (const auto& category : character.rules().stats) {
        if (!formats::iequals(category.key, "ActiveDisciplines")) {
            continue;
        }
        for (const auto& s : category.stats) {
            const int level = character.current(s.internal_name);
            if (level <= 0 || s.internal_name.size() <= 7) {
                continue;
            }
            for (const auto& a : s.actions) {
                if (a.triggers.empty() && value_holds(a.value, level)) {
                    for (const auto& p : a.particles) {
                        out.push_back({s.internal_name.substr(7), p, a.value});
                    }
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
            const int level = character.current(s.internal_name);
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
                    const bool blood = formats::iequals(d.internal_name, "Corpus_Vampirus") ||
                                       formats::iequals(d.internal_name, "Blood_Healing");
                    if (!d.disabled && !blood && character.current(d.internal_name) >= 1) {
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

Activation activate_selected_discipline(Character& character) {
    const auto shown = character.shown_discipline();
    return shown ? activate_discipline(character, shown->discipline, shown->level) : Activation::Unknown;
}

std::string_view activation_message(Activation a) {
    switch (a) {
    case Activation::Activated:
    case Activation::Renewed:
        return {};
    case Activation::Unknown:
    case Activation::NotHad:
        return "You have no such discipline.";
    case Activation::Targeted:
        return "That power is aimed at others: the game casts it at whoever is in view.";
    case Activation::Conditions:
        return "You cannot use that discipline now.";
    case Activation::NotRenewable:
        return "That discipline is already active.";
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

} // namespace openbl::sim
