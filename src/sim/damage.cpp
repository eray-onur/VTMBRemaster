// Damage, healing and death, as vampire.dll runs them (docs/scripting/damage.md).

#include "openbl/sim/damage.hpp"

#include "openbl/formats/vdata.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <string>

namespace openbl::sim {

HealthRules HealthRules::from_rules_txt(const formats::KvDocument& doc) {
    HealthRules r;
    // Numbers as the game reads them: "1%" is 1 (KeyValues' GetInt).
    const auto integer = [&](std::string_view path, int fallback) {
        const std::string_view v = formats::vdata_lookup(doc, path);
        return v.empty() ? fallback : std::atoi(std::string(v).c_str());
    };
    r.safe_fall_dist = formats::vdata_number(doc, "RuleData/Jumping/SafeFallDist", r.safe_fall_dist);
    r.fall_dist_per_dmg = formats::vdata_number(doc, "RuleData/Jumping/FallDistPerDmg", r.fall_dist_per_dmg);
    r.heal_rate = formats::vdata_number(doc, "RuleData/VampHeal_Info/Rate", r.heal_rate);
    r.heal_percent = integer("RuleData/VampHeal_Info/Percent", r.heal_percent);
    r.aggravated_heal_delay_percent =
        integer("RuleData/VampHeal_Info/Aggravated_Heal_Delay_Percent", r.aggravated_heal_delay_percent);
    r.blood_to_health = integer("RuleData/VampHeal_Info/VampFeedingHeal_Info/BloodToHealthRatio", r.blood_to_health);
    r.soak_difficulty_pc = integer("RuleData/Damage_Info/Soak_Difficulty_PC", r.soak_difficulty_pc);
    return r;
}

int hit_points(const Character& c) {
    return c.current("Max_Health") - c.current("Health");
}

bool dead(const Character& c) {
    return c.current("Max_Health") > 0 && c.current("Health") >= c.current("Max_Health");
}

int take_damage(Character& c, float amount, int bits, bool unkillable) {
    if (!(amount > 0)) {
        return 0;
    }
    int points = static_cast<int>(amount); // Truncated, as the original's ftol.
    const int before = c.current("Health");
    if (unkillable) {
        points = std::min(points, std::max(0, c.rules().health.unkillable_cap - before));
    }
    const int taken = c.add("Health", points) - before;
    if (bits & damage_bits::Aggravated) {
        c.add("Health_Aggravated_Dmg", taken);
    }
    return taken;
}

int heal(Character& c, int points) {
    int healed = 0;
    for (; healed < points; ++healed) {
        const int damage = c.current("Health");
        if (damage <= 0 || damage >= c.current("Max_Health")) {
            break;
        }
        // Down to the aggravated part, it goes too.
        const bool aggravated = damage <= c.current("Health_Aggravated_Dmg");
        c.add("Health", -1);
        if (aggravated) {
            c.add("Health_Aggravated_Dmg", -1);
        }
    }
    return healed;
}

DiceRoll roll_dice(int dice, int difficulty, std::mt19937& rng) {
    DiceRoll r;
    std::uniform_int_distribution<int> d10(0, 9); // A face, 0 for a 1 up to 9 for a 10.
    int left = dice;
    for (int rolled = 0; left > 0 && rolled < 250; ++rolled, --left) {
        const int face = d10(rng);
        if (face == 0) {
            ++r.ones;
        } else if (face == 9) {
            ++r.successes;
            ++left; // A 10 rolls again.
        } else if (face >= difficulty - 1) {
            ++r.successes;
        }
    }
    return r;
}

std::string_view soak_feat(DamageKind kind, int bits) {
    // vampire.dll picks by number: Kindred's bashing soak, then +1 lethal,
    // +3 aggravated, and one further for falls.
    static constexpr std::array<std::string_view, 5> kFeats{
        "Soak_vs_Bashing_Kindred", "Soak_vs_Lethal_Kindred", "Soak_vs_Lethal_Falling_Kindred",
        "Soak_vs_Aggravated_Kindred", "Damage"};
    static constexpr std::array<int, 3> kOffset{0, 1, 3};
    const int i = kOffset[static_cast<std::size_t>(kind)] + ((bits & damage_bits::Fall) ? 1 : 0);
    return kFeats[static_cast<std::size_t>(i)];
}

int roll_damage(const Character& target, const DiceDamage& damage, std::mt19937& rng) {
    if (damage.dice <= 0) {
        return 0;
    }
    const DiceRoll attack = roll_dice(damage.dice, 6, rng);
    int hits = attack.net();
    if (hits == 0 && !attack.botched()) {
        hits = 1;
    }
    int soak = target.current("Automatic_Soak_Successes");
    if (!(damage.bits & damage_bits::Aggravated)) {
        const int pool = target.trait(soak_feat(damage.kind, damage.bits)).value_or(0);
        soak = std::min(soak + roll_dice(pool, target.rules().health.soak_difficulty_pc, rng).net(), hits);
    }
    return std::max(0, hits - soak);
}

int fall_dice(const HealthRules& rules, float speed, float gravity) {
    if (gravity <= 0 || rules.fall_dist_per_dmg <= 0) {
        return 0;
    }
    const float height = speed * speed / (2 * gravity);
    return static_cast<int>((height - rules.safe_fall_dist) / rules.fall_dist_per_dmg);
}

DiceDamage fall_damage(int dice) {
    if (dice < 10) {
        return {DamageKind::Bashing, dice, 0};
    }
    return {DamageKind::Lethal, dice, damage_bits::Fall};
}

double heal_delay(const Character& c) {
    const HealthRules& r = c.rules().health;
    if (c.current("Health") == 0) {
        return 15.0;
    }
    double delay = r.heal_rate;
    if (c.current("Health_Aggravated_Dmg") > 0) {
        delay *= r.aggravated_heal_delay_percent * 0.01;
    }
    return delay;
}

int heal_amount(const Character& c) {
    const HealthRules& r = c.rules().health;
    const int damage = c.current("Health"), max = c.current("Max_Health");
    int amount = r.heal_percent * max / 100;
    if (c.current("VampHeal_Type") == 1) {
        amount = r.heal_percent * damage / 100;
    } else if (c.current("VampHeal_Type") == 2) {
        amount = (max - damage) * r.heal_percent / 100;
    }
    return std::max(amount, 1);
}

} // namespace openbl::sim
