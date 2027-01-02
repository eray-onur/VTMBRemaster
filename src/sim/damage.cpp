// Damage, healing and death, as vampire.dll runs them (docs/scripting/damage.md).

#include "openbl/sim/damage.hpp"

#include "openbl/formats/vdata.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>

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
    r.occult_regen_kill_count = integer("RuleData/Occult_Info/Occult_Regen_Kill_Count", r.occult_regen_kill_count);
    r.occult_regen_max_blood = integer("RuleData/Occult_Info/Occult_Regen_Max_Blood", r.occult_regen_max_blood);
    r.soak_difficulty_pc = integer("RuleData/Damage_Info/Soak_Difficulty_PC", r.soak_difficulty_pc);
    r.soak_difficulty_npc = integer("RuleData/Damage_Info/Soak_Difficulty_NPC", r.soak_difficulty_npc);
    r.defense_difficulty_pc = integer("RuleData/Damage_Info/Defense_Difficulty_PC", r.defense_difficulty_pc);
    r.defense_difficulty_npc = integer("RuleData/Damage_Info/Defense_Difficulty_NPC", r.defense_difficulty_npc);
    const auto threshold = [&](std::string_view key, float& out) {
        out = formats::vdata_number(doc, "RuleData/Melee_Reactions/" + std::string(key), out);
    };
    threshold("SuccessesForAttackerBlockedMajor", r.attacker_blocked_major);
    threshold("SuccessesForAttackerBlocked", r.attacker_blocked);
    threshold("SuccessesForDefenderDodgeAttack", r.defender_dodge_attack);
    threshold("SuccessesForDefenderDodge", r.defender_dodge);
    threshold("SuccessesForDefenderBlock", r.defender_block);
    threshold("SuccessesForDefenderBlockStagger", r.defender_block_stagger);
    const auto shake = [&](std::string_view key, float& out) {
        out = formats::vdata_number(doc, "RuleData/Discipline_Info/Potence_ScreenShake/" + std::string(key), out);
    };
    shake("Amplitude", r.potence_shake_amplitude);
    shake("Frequency", r.potence_shake_frequency);
    shake("Duration", r.potence_shake_duration);
    shake("Radius", r.potence_shake_radius);
    r.obfuscate_reset_delay =
        formats::vdata_number(doc, "RuleData/Obfuscate_Info/Obf_Broke_Reset_Delay", r.obfuscate_reset_delay);
    for (std::size_t n = 0; n < r.obfuscate_stealth_attack_percent.size(); ++n) {
        r.obfuscate_stealth_attack_percent[n] = formats::vdata_number(
            doc, "RuleData/Obfuscate_Info/Obf_StealthAtk_Bonus_Percent" + std::to_string(n + 1),
            r.obfuscate_stealth_attack_percent[n]);
    }
    r.stealth_meter_fudge_percent = formats::vdata_number(doc, "RuleData/Obfuscate_Info/StealthMeter_FudgePercent",
                                                          r.stealth_meter_fudge_percent);
    const auto frenzy = [&](std::string_view key, auto& out) {
        out = static_cast<std::remove_reference_t<decltype(out)>>(
            formats::vdata_number(doc, "RuleData/VampFrenzy_Info/" + std::string(key), static_cast<float>(out)));
    };
    frenzy("Dmg_Amount", r.frenzy_dmg_amount);
    frenzy("AggrDmg_Amount", r.frenzy_aggr_dmg_amount);
    frenzy("Default_Difficulty", r.frenzy_default_difficulty);
    frenzy("BloodPool_Min_Penalty", r.frenzy_blood_min_penalty);
    frenzy("BloodPool_Min_For_Hunger", r.frenzy_blood_min_for_hunger);
    frenzy("Hunger_Difficulty", r.frenzy_hunger_difficulty);
    frenzy("Success_CoolDown_Time", r.frenzy_success_cooldown);
    frenzy("Failure_CoolDown_Time", r.frenzy_failure_cooldown);
    return r;
}

int hit_points(const Character& c) {
    return c.max_health() - c.health();
}

bool dead(const Character& c) {
    const int max = c.max_health();
    return max > 0 && c.health() >= max;
}

int take_damage(Character& c, float amount, int bits, bool unkillable) {
    if (!(amount > 0)) {
        return 0;
    }
    // Blood Shield's buffer first (OnTakeDamage_Alive, 0x10330733): the
    // block percent of the damage, truncated, is taken off it; a share as
    // large as what is left of the buffer is still blocked whole, and the
    // buffer is gone (the shield's hit then ends: DisciplineHits::advance).
    if (const int buffer = c.current("HealthBuffer"); buffer != 0) {
        const int share = static_cast<int>(static_cast<float>(c.health_buffer_block_percent) * amount * 0.01f);
        amount -= static_cast<float>(share);
        c.set("HealthBuffer", share >= buffer ? 0 : buffer - share);
        if (!(amount > 0)) {
            return 0;
        }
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

std::string_view soak_feat(DamageKind kind, int bits, bool kindred) {
    // vampire.dll picks by number in feats.txt: the bashing soak (mortals' or
    // Kindred's), then +1 lethal, +3 aggravated, and one further for falls.
    static constexpr std::array<std::string_view, 9> kFeats{
        "Soak_vs_Bashing",         "Soak_vs_Lethal",         "Soak_vs_Lethal_Falling",
        "Soak_vs_Aggravated",      "Soak_vs_Bashing_Kindred", "Soak_vs_Lethal_Kindred",
        "Soak_vs_Lethal_Falling_Kindred", "Soak_vs_Aggravated_Kindred", "Damage"};
    static constexpr std::array<int, 3> kOffset{0, 1, 3};
    const int i = (kindred ? 4 : 0) + kOffset[static_cast<std::size_t>(kind)] + ((bits & damage_bits::Fall) ? 1 : 0);
    return kFeats[static_cast<std::size_t>(i)];
}

int soak_difficulty(const Character& c) {
    const HealthRules& r = c.rules().health;
    return c.npc ? r.soak_difficulty_npc : r.soak_difficulty_pc;
}

int defense_difficulty(const Character& c) {
    const HealthRules& r = c.rules().health;
    return c.npc ? r.defense_difficulty_npc : r.defense_difficulty_pc;
}

float damage_filter(const Character& c, DamageKind kind, int bits) {
    if (bits & damage_bits::Burn) {
        return c.damage_filter[3];
    }
    return c.damage_filter[std::min<std::size_t>(static_cast<std::size_t>(kind), 2)];
}

bool fortitude_sheen(const Character& c) {
    return c.kindred && !dead(c) && c.current("Active_Fortitude") > 0;
}

float unsoaked_share(int level) {
    return 1.0f - 0.1f * static_cast<float>(std::clamp(level, 0, 5));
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
        const int pool = target.trait(soak_feat(damage.kind, damage.bits, target.kindred)).value_or(0);
        soak = std::min(soak + roll_dice(pool, soak_difficulty(target), rng).net(), hits);
    }
    return static_cast<int>(static_cast<float>(std::max(0, hits - soak)) *
                            damage_filter(target, damage.kind, damage.bits));
}

namespace {

// `points` less the target's soak, never below 0.
float less_soak(const Character& target, DamageKind kind, float points, int bits, std::mt19937& rng) {
    int soak = target.current("Automatic_Soak_Successes");
    if (!(bits & damage_bits::Aggravated)) {
        const int pool = target.trait(soak_feat(kind, bits, target.kindred)).value_or(0);
        soak += roll_dice(pool, soak_difficulty(target), rng).net();
    }
    return std::max(0.0f, points - static_cast<float>(soak));
}

} // namespace

float soaked_points(const Character& target, DamageKind kind, float points, int bits, std::mt19937& rng) {
    return less_soak(target, kind, points, bits, rng) * damage_filter(target, kind, bits);
}

float soaked_discipline(const Character& target, float points, std::mt19937& rng) {
    return less_soak(target, DamageKind::Lethal, points, damage_bits::Club, rng);
}

formats::Vec3 blast_throw(const formats::Vec3& centre, const formats::Vec3& from, const formats::Vec3& velocity,
                          float points) {
    const formats::Vec3 dir{centre[0] - from[0], centre[1] - from[1], centre[2] - from[2]};
    const float length = std::max(std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]), 1e-3f);
    const float speed = blast_throw_speed(points) / length;
    return {velocity[0] + dir[0] * speed, velocity[1] + dir[1] * speed,
            std::max(velocity[2] + dir[2] * speed * 3.0f, kBlastLift)};
}

float DamageRange::share(float distance) const {
    if (half <= 0.0f || distance <= full) {
        return 1.0f;
    }
    return distance >= half ? 0.5f : 1.0f - 0.5f * (distance - full) / (half - full);
}

float headshot_scale(const Character& victim, bool marked) {
    return victim.boss || marked ? 1.25f : victim.kindred || victim.supernatural ? 1.5f : 2.0f;
}

bool headshots(const MeleeWeapon& gun) {
    return (gun.damage.bits & damage_bits::Burn) == 0;
}

MeleeWeapon MeleeWeapon::from_activation(const formats::VdataFields& activation) {
    MeleeWeapon w;
    const auto integer = [&](std::string_view key, int fallback) {
        const std::string_view v = formats::vdata_field(activation, key);
        return v.empty() ? fallback : std::atoi(std::string(v).c_str());
    };
    w.base_lethality = integer("BaseLethality", w.base_lethality);
    w.skill_requirement = integer("SkillRequirement", w.skill_requirement);
    {
        const std::string text(formats::vdata_field(activation, "DamageRange"));
        char* end = nullptr;
        w.range.full = std::strtof(text.c_str(), &end);
        w.range.half = std::strtof(end, nullptr);
        if (!(w.range.full >= 0.0f) || !(w.range.half > w.range.full)) {
            w.range = {};
        }
    }
    // "<dice> <kind> <feat> <damage names...>"
    std::vector<std::string> words;
    const std::string_view dmg = formats::vdata_field(activation, "Dmg");
    for (std::size_t i = 0; i < dmg.size();) {
        while (i < dmg.size() && (dmg[i] == ' ' || dmg[i] == '\t')) {
            ++i;
        }
        std::size_t j = i;
        while (j < dmg.size() && dmg[j] != ' ' && dmg[j] != '\t') {
            ++j;
        }
        if (j > i) {
            words.emplace_back(dmg.substr(i, j - i));
        }
        i = j;
    }
    // CVDmg_t::Parse (0x101fb010): a first word that is not a number
    // (isdigit) names a stat, and the number follows.
    if (!words.empty() && !std::isdigit(static_cast<unsigned char>(words[0][0]))) {
        w.dice_stat = words[0];
        words.erase(words.begin());
    }
    if (words.size() > 0) {
        w.damage.dice = std::atoi(words[0].c_str());
    }
    if (words.size() > 1) {
        static constexpr std::array<std::string_view, 3> kKinds{"Bashing", "Lethal", "Aggravated"};
        for (std::size_t k = 0; k < kKinds.size(); ++k) {
            if (formats::iequals(words[1], kKinds[k])) {
                w.damage.kind = static_cast<DamageKind>(k);
            }
        }
    }
    if (words.size() > 2) {
        w.feat = words[2];
    }
    // CVDmg_t::StrToDMGFlags (0x101fab10): each name looked for anywhere in
    // the string (strstr).
    static constexpr std::pair<std::string_view, int> kNames[] = {
        {"DMG_CLUB", damage_bits::Club},           {"DMG_SLASH", damage_bits::Slash},
        {"DMG_BULLET", damage_bits::Bullet},       {"DMG_BUCKSHOT", damage_bits::Buckshot},
        {"DMG_BLAST", damage_bits::Blast},         {"DMG_CLAWBITE", damage_bits::ClawBite},
        {"DMG_BURN", damage_bits::Burn},           {"DMG_FAITH", damage_bits::Faith},
        {"DMG_SUNLIGHT", damage_bits::Sunlight},   {"DMG_SUPERCLAWBITE", damage_bits::SuperClawBite},
        {"DMG_FALL", damage_bits::Fall}, // (OpenBL's: falls are dice damage too.)
    };
    for (const auto& [name, bit] : kNames) {
        if (dmg.find(name) != std::string_view::npos) {
            w.damage.bits |= bit;
        }
    }
    return w;
}

bool melee_item(const formats::ItemDef& item) {
    return !item.activations.empty() &&
           MeleeWeapon::from_activation(item.activations[item.primary()]).feat.starts_with("Close_Combat");
}

float stealth_attack_scale(const HealthRules& rules, int obfuscate_level) {
    // The level's percent (0x101e8f20: 0 for no level), over 100
    // (0x10257ed7). The original multiplies by it as it is, so a 0 makes
    // the blow harmless: the shipped file's levels 1 and 2, and a blow
    // landing after Obfuscate ran out. OpenBL takes a percent of 0 or less
    // as no change (docs/ORIGINAL_ISSUES.md).
    const int level = std::min(obfuscate_level, static_cast<int>(rules.obfuscate_stealth_attack_percent.size()));
    const float percent = level > 0 ? rules.obfuscate_stealth_attack_percent[static_cast<std::size_t>(level - 1)] : 0;
    return percent > 0 ? percent / 100.0f : 1.0f;
}

bool ranged_item(const formats::ItemDef& item) {
    return item.type.starts_with("weapon_firearm") || (item.type.starts_with("weapon_thrown") && item.fires_projectile);
}

int blow_dice(const Character* attacker, const MeleeWeapon& weapon) {
    // SetSrc (0x101fa960): the attacker's value of the stat, when the Dmg
    // names one, added to the number.
    const int stat = attacker && !weapon.dice_stat.empty() ? attacker->trait(weapon.dice_stat).value_or(0) : 0;
    return weapon.damage.dice + stat;
}

int weapon_number(const Character* attacker, const MeleeWeapon& weapon) {
    // Twice the stat: in the number since SetSrc, and the "DamageModifier"
    // added to it (0x10257d0c, the same stat asked again).
    return 2 * blow_dice(attacker, weapon) - weapon.damage.dice;
}

float blow_points(const Character* attacker, const MeleeWeapon& weapon, bool breakable) {
    // No roll and no soak: the number itself goes through (GetDmg).
    const int through = std::max(blow_dice(attacker, weapon), attacker ? potence_points(*attacker) : 0);
    const int points = through * weapon_number(attacker, weapon);
    return static_cast<float>(breakable && (weapon.damage.bits & damage_bits::Club) ? 2 * points : points);
}

float throw_chance(float weapon_chance, const Character& attacker, const Character& victim, int braced) {
    const int over = attacker.current("Strength") - victim.current("Stamina") - braced;
    return std::clamp((weapon_chance > 0.0f ? weapon_chance : kThrowChance) + kThrowPerPoint * static_cast<float>(over),
                      0.0f, 1.0f);
}

float stake_chance(int skill, const Character& victim, bool in_chest) {
    const int over = skill - 2 * victim.current("Stamina");
    return std::clamp(kStakeChance + kStakePerPoint * static_cast<float>(over) + (in_chest ? kStakeInChest : 0.0f), 0.0f,
                      kStakeMost);
}

int melee_attack_value(const Character& attacker, const MeleeWeapon& weapon) {
    const int skill = attacker.trait(weapon.feat).value_or(0);
    return std::max(0, weapon.base_lethality + skill - weapon.skill_requirement);
}

MeleeRoll roll_melee(const Character& attacker, const Character& defender, const MeleeWeapon& weapon,
                     std::mt19937& rng, int guard) {
    MeleeRoll r;
    r.attack = melee_attack_value(attacker, weapon);
    r.sure = potence_points(attacker);
    r.stat = weapon_number(&attacker, weapon) - weapon.damage.dice;
    const int defense = defender.trait("Defensive_Maneuvers").value_or(0) + guard;
    r.defense = roll_dice(defense, defense_difficulty(defender), rng).net();
    const int soak = defender.trait(soak_feat(weapon.damage.kind, weapon.damage.bits, defender.kindred)).value_or(0);
    r.soak = roll_dice(soak, soak_difficulty(defender), rng).net();
    return r;
}

int potence_points(const Character& attacker) { return std::max(attacker.current("Active_Potence"), 0); }

int guard_dice(const Character& defender) {
    return std::max(defender.trait("Dexterity").value_or(0), 0);
}

int MoveMemory::least() const {
    int least = seen_[0].times;
    for (const Seen& s : seen_) {
        least = std::min(least, s.times);
    }
    return least;
}

int MoveMemory::bonus(std::string_view move, double now) const {
    for (const Seen& s : seen_) {
        if (!move.empty() && s.move == move) {
            return now - s.at < kFor ? std::clamp(s.times - least(), 0, kMost) : 0;
        }
    }
    return 0;
}

void MoveMemory::note(std::string_view move, double now) {
    if (move.empty()) {
        return;
    }
    Seen* oldest = &seen_[0];
    for (Seen& s : seen_) {
        if (s.move == move) {
            ++s.times;
            s.at = now;
            return;
        }
        if (s.at < oldest->at) {
            oldest = &s;
        }
    }
    *oldest = {std::string(move), least(), now};
}

AttackerReaction attacker_reaction(const HealthRules& rules, int margin) {
    const float m = static_cast<float>(margin);
    if (m <= rules.attacker_blocked_major) {
        return AttackerReaction::BlockedMajor;
    }
    return m <= rules.attacker_blocked ? AttackerReaction::Blocked : AttackerReaction::Hit;
}

DefenderReaction defender_reaction(const HealthRules& rules, int margin) {
    const float m = static_cast<float>(margin);
    if (m <= rules.defender_dodge_attack) {
        return DefenderReaction::DodgeAttack;
    }
    if (m <= rules.defender_dodge) {
        return DefenderReaction::Dodge;
    }
    if (m <= rules.defender_block) {
        return DefenderReaction::Block;
    }
    return m <= rules.defender_block_stagger ? DefenderReaction::BlockStagger : DefenderReaction::Hit;
}

bool avoids(DefenderReaction reaction) {
    return reaction != DefenderReaction::Hit;
}

bool blocks(DefenderReaction reaction) {
    return reaction == DefenderReaction::Block || reaction == DefenderReaction::BlockStagger;
}

int special_damage(const Character& carrier, std::string_view attacker) {
    int percent = 0;
    for (const auto& [name, count] : carrier.items) {
        const auto def = carrier.rules().item_defs.find(name);
        if (count > 0 && def != carrier.rules().item_defs.end() && !def->second.special_damage.critter.empty() &&
            formats::iequals(def->second.special_damage.critter, attacker)) {
            percent = std::max(percent, def->second.special_damage.percent);
        }
    }
    return percent;
}

float melee_damage(const Character& defender, const MeleeRoll& roll, const DiceDamage& damage, float scale, int special) {
    const float hits = static_cast<float>(std::max(1, roll.margin())) * scale;
    float soak = static_cast<float>(defender.current("Automatic_Soak_Successes"));
    if (!(damage.bits & damage_bits::Aggravated)) {
        soak += static_cast<float>(roll.soak);
    }
    soak = std::min(soak, hits);
    float through = hits - soak;
    if (special > 0) {
        through = static_cast<float>(static_cast<int>(through) * special / 100); // (0x1022fcf9: whole points.)
    }
    // (Potence's Strength is in the attack already: its level is the least
    // that goes through, not on top, 0x10257da7.)
    through = std::max(through, static_cast<float>(roll.sure) * scale);
    // "Final damage: DamageInflicted * (BaseDamage + DamageModifier) *
    // Multiplier" (0x10257e9f), put in the plain damage, which is what is
    // taken: the multi-damage has no CVDmg_t (0x101c28ab, 0x10330687).
    return std::max(through * static_cast<float>(damage.dice + roll.stat) * damage_filter(defender, damage.kind, damage.bits),
                    blocked_damage(defender, roll, damage, special) * scale);
}

float avoided_damage(const Character& defender, const MeleeRoll& roll, const DiceDamage& damage, int special) {
    if (roll.margin() > 0) {
        return melee_damage(defender, roll, damage, 1.0f, special);
    }
    return blocks(defender_reaction(defender.rules().health, roll.margin())) ? blocked_damage(defender, roll, damage, special)
                                                                            : 0.0f;
}

float blocked_damage(const Character& defender, const MeleeRoll& roll, const DiceDamage& damage, int special) {
    const int points = special > 0 ? roll.sure * special / 100 : roll.sure;
    // (Times the weapon's number, as all that goes through is. To the nearest
    // point: what is taken is cut to whole ones.)
    return std::round(static_cast<float>(points * (damage.dice + roll.stat)) * damage_filter(defender, damage.kind, damage.bits));
}

RangedHit ranged_damage(const Character& attacker, const Character& victim, const MeleeWeapon& gun, float multiplier,
                        std::mt19937& rng, bool firearm, int special) {
    RangedHit h;
    // RangedDamage: the attack value as a CVDmg_t's hits, rolled ahead
    // (flag 8), at least 1 (0x10268474).
    h.lethality = std::max(1, melee_attack_value(attacker, gun));
    // The callback (0x1022f7a5): a gun's lethal damage on a supernatural
    // victim is bashing, unless its template disallows it.
    h.kind = gun.damage.kind;
    if (firearm && h.kind == DamageKind::Lethal && (victim.kindred || victim.supernatural) && victim.firearms_to_bashing) {
        h.kind = DamageKind::Bashing;
    }
    // The soak as for any dice damage, by the kind it now is: the automatic
    // successes, and unless aggravated a roll of the soak feat, at most the
    // hits.
    int soak = victim.current("Automatic_Soak_Successes");
    if (!(gun.damage.bits & damage_bits::Aggravated)) {
        const int pool = victim.trait(soak_feat(h.kind, gun.damage.bits, victim.kindred)).value_or(0);
        soak = std::min(soak + roll_dice(pool, soak_difficulty(victim), rng).net(), h.lethality);
    }
    h.soak = soak;
    int left = std::max(0, h.lethality - soak);
    if (special > 0) {
        left = left * special / 100;
    }
    // RangedDamage (0x10268568): a kindred victim then rolls its defence,
    // Defensive_Maneuvers at Defense_Difficulty_PC or _NPC.
    if (victim.kindred) {
        const int pool = victim.trait("Defensive_Maneuvers").value_or(0);
        h.defense = roll_dice(pool, defense_difficulty(victim), rng).net();
    }
    h.through = std::max(0, left - h.defense);
    // "Final damage: Lethality that went through * BaseDamage * Multiplier"
    // (0x10268706), the multiplier the damage info's scale times the
    // CVDmg_t's, which the callback set to the victim's filter.
    h.damage = static_cast<float>(h.through) * static_cast<float>(gun.damage.dice) * multiplier *
               damage_filter(victim, h.kind, gun.damage.bits);
    return h;
}

int ranged_lethality(const Character& attacker, const MeleeWeapon& gun) {
    return std::max(1, melee_attack_value(attacker, gun));
}

float ranged_damage(const Character& attacker, const MeleeWeapon& gun, float multiplier) {
    return static_cast<float>(ranged_lethality(attacker, gun)) * static_cast<float>(gun.damage.dice) * multiplier;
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
    // The time a "Duration N%" on VampHeal_Type makes of it (0x101e90f0,
    // from 0x10324d7b): the Heal Rate occult item's 80% heals sooner.
    if (const int percent = c.effect_percent("Duration", "VampHeal_Type"); percent != 100) {
        delay = percent * delay * 0.01;
    }
    if (c.current("Health_Aggravated_Dmg") > 0) {
        delay *= r.aggravated_heal_delay_percent * 0.01;
    }
    return delay;
}

std::string bullet_decal(char material, bool soaked, std::mt19937& rng) {
    const int variant = std::uniform_int_distribution<int>(1, 5)(rng);
    std::string kind;
    switch (material) {
    case 'M':
        kind = "metal/shot";
        break;
    case 'W':
        kind = "wood/shot";
        break;
    case 'Y':
        kind = "glass/shot";
        break;
    case 'F':
        kind = soaked ? "flesh/soak" : "flesh/blood";
        break;
    default:
        kind = "concrete/shot";
        break;
    }
    return "decals/hits/" + kind + std::to_string(variant);
}

std::string breakable_decal(int material, std::mt19937& rng) {
    if (material == 0) {
        return "decals/break" + std::to_string(std::uniform_int_distribution<int>(1, 3)(rng));
    }
    return material == 7 ? "decals/bproof1" : std::string();
}

Bleed trace_bleed(int bits, float amount) {
    using namespace damage_bits;
    constexpr int kCrush = 1;
    if ((bits & (kCrush | Bullet | Slash | Blast | Club)) == 0) {
        return {};
    }
    if (amount < 10.0f) {
        return {1, 0.1f};
    }
    if (amount < 25.0f) {
        return {2, 0.2f};
    }
    return {4, 0.3f};
}

std::string blood_stain(std::mt19937& rng) {
    return blood_stains()[static_cast<std::size_t>(std::uniform_int_distribution<int>(0, 6)(rng))];
}

std::vector<std::string> blood_stains() {
    std::vector<std::string> out;
    for (char letter = 'a'; letter <= 'g'; ++letter) {
        out.push_back(std::string("decals/stains/blood") + letter);
    }
    return out;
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
