#include "openbl/sim/ming_xiao.hpp"

#include "openbl/formats/vdata.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/world.hpp"

#include <algorithm>
#include <cstdlib>
#include <initializer_list>
#include <string>

namespace openbl::sim {

bool ming_xiao_class(std::string_view classname) {
    return formats::iequals(classname, "npc_VMingXiao");
}

bool ming_xiao_tentacle_class(std::string_view classname) {
    return formats::iequals(classname, "npc_VMingXiaoTentacle");
}

MingXiaoRules MingXiaoRules::from_rules_txt(const formats::KvDocument& doc) {
    MingXiaoRules r;
    const auto number = [&](std::string_view section, std::string_view key, float& out) {
        out = formats::vdata_number(
            doc, "RuleData/Ming_Xiao_Info/" + std::string(section) + "/" + std::string(key), out);
    };
    const auto integer = [&](std::string_view key, int& out) {
        const std::string_view v =
            formats::vdata_lookup(doc, "RuleData/Ming_Xiao_Info/General/" + std::string(key));
        if (!v.empty()) {
            out = std::atoi(std::string(v).c_str());
        }
    };
    const auto general = [&](std::string_view key, float& out) { number("General", key, out); };
    const auto scaled = [&](std::string_view key, Scaled& out) {
        number("TentacleCountDependent", std::string(key) + "Base", out.base);
        number("TentacleCountDependent", std::string(key) + "Delta", out.delta);
    };
    general("TentacleHPInitial", r.tentacle_hp_initial);
    general("TentacleHPRegrown", r.tentacle_hp_regrown);
    integer("ThrowChance", r.throw_chance);
    general("ChargeResetTimeNormal", r.charge_reset_normal);
    general("ChargeResetTimeDesperate", r.charge_reset_desperate);
    general("ProxySpeedXGeneral", r.proxy_speed_general);
    general("ProxySpeedXAttack", r.proxy_speed_attack);
    general("ProxySpeedXMovement", r.proxy_speed_movement);
    general("ProxySpitAttackTime", r.proxy_spit_time);
    general("NohitDamageDivide", r.nohit_damage_divide);
    general("MeleeDamageScalar", r.melee_damage_scalar);
    integer("MeleeTentacleHitPercent", r.melee_tentacle_hit_percent);
    general("FrontAttackTimeLongRange", r.front_time_long);
    general("FrontAttackTimeMediumRange", r.front_time_medium);
    general("FrontAttackTimeShortRange", r.front_time_short);
    general("MiddleAttackTimeMediumRange", r.middle_time_medium);
    general("MiddleAttackTimeShortRange", r.middle_time_short);
    general("TurnSpeedNormal", r.turn_speed_normal);
    general("TurnSpeedAttack", r.turn_speed_attack);
    scaled("MingXiaoSpeedXGeneral", r.speed_general);
    scaled("MingXiaoSpeedXAttack", r.speed_attack);
    scaled("MingXiaoSpeedXMovement", r.speed_movement);
    scaled("ProxyRespawnTime", r.proxy_respawn);
    scaled("SpitAttackTime", r.spit_time);
    scaled("AttackTimeScalar", r.attack_scalar);
    scaled("ThrowAttackTimeFar", r.throw_far);
    scaled("ThrowAttackTimeNear", r.throw_near);
    return r;
}

float ming_xiao_ideal_range(const MingXiaoState& state) {
    float sum = 0;
    int count = 0;
    for (int i = 0; i < 4; ++i) {
        if (state.connected_tentacle(i)) {
            sum += i < 2 ? 400.0f : 300.0f;
            count += 2;
        }
    }
    return count > 0 ? sum / static_cast<float>(count) : 300.0f;
}

float ming_xiao_attack_delay(const MingXiaoRules& rules, const MingXiaoState& state, int tentacle,
                             float player_distance) {
    const auto scaled = [&](float time) {
        return time * std::max(0.0f, rules.attack_scalar.at(state.connected));
    };
    switch (tentacle) {
    case 0:
    case 1:
        return scaled(player_distance > 150.0f ? rules.front_time_medium : rules.front_time_short);
    case 2:
    case 3:
        return scaled(player_distance > 150.0f ? rules.middle_time_medium : rules.middle_time_short);
    case 4:
    case 5:
        return std::max(0.0f,
                        (player_distance > 200.0f ? rules.throw_far : rules.throw_near).at(state.connected));
    default:
        return 20.0f;
    }
}

float ming_xiao_spit_delay(const MingXiaoRules& rules, const MingXiaoState& state) {
    if (state.proxy()) {
        return rules.proxy_spit_time;
    }
    return std::max(0.0f, rules.spit_time.at(state.connected));
}

std::string_view ming_xiao_tentacle_bone(int tentacle) {
    static constexpr std::string_view kBones[kMingTentacles] = {
        "Bip01 R Forearm",         "Bip01 L Forearm",         "Bip01 R ForearmPiercing",
        "Bip01 L ForearmPiercing", "Bip01 R ForearmThrowing", "Bip01 L ForearmThrowing"};
    return tentacle >= 0 && tentacle < kMingTentacles ? kBones[tentacle] : kBones[0];
}

int ming_xiao_struck_tentacle(const MingXiaoRules& rules, const MingXiaoState& state, bool melee,
                              std::mt19937& rng) {
    // The first of `order` still on, else her body.
    const auto first_on = [&](std::initializer_list<int> order) {
        for (const int t : order) {
            if (state.connected_tentacle(t)) {
                return t;
            }
        }
        return -1;
    };
    if (melee) { // 0x103952b0
        switch (state.last_hit_group) {
        case 1:
            return -2;
        case 4:
            return first_on({1, 3, 5});
        case 5:
            return first_on({0, 2, 4});
        case 6:
            return first_on({5});
        case 7:
            return first_on({4});
        case 8:
            return first_on({3, 5});
        case 9:
            return first_on({2, 4});
        default: // The body (2, 3) or no group.
            if (std::uniform_int_distribution<int>(0, 99)(rng) < rules.melee_tentacle_hit_percent) {
                return first_on({1, 0, 3, 2, 5, 4});
            }
            return -1;
        }
    }
    switch (state.last_hit_group) {
    case 1:
        return -2;
    case 4:
        return 1;
    case 5:
        return 0;
    case 6:
        return 5;
    case 7:
        return 4;
    case 8:
        return 3;
    case 9:
        return 2;
    default: // 2, 3 and the rest: her body.
        return -1;
    }
}

float ming_xiao_body_damage(const MingXiaoRules& rules, float damage) {
    // (int)damage / NohitDamageDivide, at most 1 taken as 1, else made whole.
    // *OpenBL's:* a divisor of 0 or less divides nothing.
    if (rules.nohit_damage_divide <= 0) {
        return damage;
    }
    const float share = static_cast<float>(static_cast<int>(damage)) / rules.nohit_damage_divide;
    return share <= 1.0f ? 1.0f : static_cast<float>(static_cast<int>(share));
}

namespace {

// Sever (0x10397410), the part that is the simulation's: the tentacle she
// lost last, and gone from her mask, her count, her body and her ideal
// range once the maker can make the severed tentacle (it always can, made
// as it is with force). game::MingXiao plays the rest out from the event:
// the burst, the severed tentacle put where there is room for it.
void sever(World& world, Npc& npc, MingXiaoState& state, int tentacle) {
    state.last_lost = tentacle;
    bool made = false;
    for (const EntityId maker : world.find_by_name(kMingTentacleMaker)) {
        const Entity* e = world.entity(maker);
        if (e && !e->removed() && formats::iequals(e->classname(), "npc_maker")) {
            made = true;
            break;
        }
    }
    if (made) {
        state.severed_mask |= 1u << tentacle;
        --state.connected;
        npc.ming_xiao_body(world);
        state.ideal_range = ming_xiao_ideal_range(state);
    }
    state.events.push_back({MingXiaoState::Event::Kind::Severed, tentacle, {}, made});
}

} // namespace

MingXiaoHurt ming_xiao_take_damage(World& world, Npc& npc, float points, const HurtFrom& from) {
    MingXiaoState* state = npc.ming_xiao();
    if (!state) {
        return {points, std::nullopt};
    }
    // TraceAttack's m_LastHitGroup, before (any character's).
    if (from.group) {
        state->last_hit_group = *from.group;
    }
    if (state->proxy()) {
        return {points, std::nullopt};
    }
    const MingXiaoRules rules = world.rules() ? world.rules()->ming_xiao : MingXiaoRules{};
    const int tentacle = ming_xiao_struck_tentacle(rules, *state, from.melee, world.sound_rng());
    // The number her code goes by: dice damage's points (GetDmg), else the
    // plain damage, a melee weapon's times MeleeDamageScalar (the dice's
    // product is put in the float, never read again).
    const float plain = from.melee ? points * rules.melee_damage_scalar : points;
    const float damage = from.dice ? static_cast<float>(static_cast<int>(points)) : plain;
    // Where it struck: the damage position, else her middle.
    formats::Vec3 at = npc.position();
    if (from.at) {
        at = *from.at;
    } else {
        const NpcHull hull = npc_hull(npc);
        for (int k = 0; k < 3; ++k) {
            at[k] += (hull.mins[k] + hull.maxs[k]) * 0.5f;
        }
    }
    MingXiaoHurt hurt{plain, std::nullopt};
    if (tentacle >= 0 && state->connected_tentacle(tentacle)) {
        float& hp = state->hit_points[static_cast<std::size_t>(tentacle)];
        hp -= damage;
        if (hp <= 0) {
            sever(world, npc, *state, tentacle);
        }
        state->events.push_back({MingXiaoState::Event::Kind::TentacleStruck, tentacle, at, false});
        // Her own floater of the tentacle's damage (0x1023e4b0), unless she
        // is invincible (+0x63d8, m_bInvincible: never so here, as the
        // troika's OnTakeDamage refused the blow before, World::hurt_npc),
        // and the blow's own damage made nothing (0x101c2b10: no floater
        // from the base either).
        hurt.floater = static_cast<int>(damage);
        hurt.health = 0;
    } else if (tentacle >= 0) {
        hurt.health = ming_xiao_body_damage(rules, damage); // A severed tentacle's group.
    } else if (tentacle == -2 && state->connected <= 2) {
        state->events.push_back({MingXiaoState::Event::Kind::HeadStruck, -2, at, false});
    } else {
        hurt.health = ming_xiao_body_damage(rules, damage);
    }
    // The base applies dice damage again from the sheet (CVDmg_t::Apply,
    // 0x101fb200, at 0x10330687), whatever her code made of the number:
    // a weapon's blow takes its whole points from her health wherever it
    // lands (docs/ORIGINAL_ISSUES.md).
    if (from.dice) {
        hurt.health = points;
    }
    return hurt;
}

MingXiaoTentacleHurt ming_xiao_tentacle_take_damage(World& world, Npc& npc, float points, EntityId attacker) {
    MingXiaoTentacleState* t = npc.ming_xiao_tentacle();
    const Character* c = world.character(npc.id());
    if (!t || !c) {
        return {};
    }
    // OnTakeDamage_Alive (0x1039e890): ready to hide again at once, and
    // SetSchedule(SCHED_VMING_XIAO_TENTACLE_TAKE_HIT), before the base's.
    t->hide_ready = 0;
    t->take_hit = true;
    // The base's: health gone, Event_Killed (0x1039e900). The first (its
    // death not begun) is Die (0x1039e970): dying, its death schedule (by
    // its phase: game::MingXiaoTentacle's), its death begun and invincible.
    if (t->played_death_anim || !(points > 0) || static_cast<int>(points) < hit_points(*c)) {
        return {};
    }
    t->played_death_anim = true;
    t->dying = true;
    t->killer = attacker;
    npc.set_value("invincible", "1");
    world.touch();
    return {true};
}

void ming_xiao_tentacle_lost(World& world, Npc& ming, int tentacle) {
    MingXiaoState* state = ming.ming_xiao();
    if (!state || tentacle < 0 || tentacle >= kMingTentacles) {
        return;
    }
    const auto i = static_cast<std::size_t>(tentacle);
    const MingXiaoRules rules = world.rules() ? world.rules()->ming_xiao : MingXiaoRules{};
    state->severed[i] = kNoEntity;
    state->proxy_registered[i] = false;
    state->proxies[i] = kNoEntity;
    state->hit_points[i] = rules.tentacle_hp_regrown;
    state->attack_timers[i] = world.time() + 10.0;
    state->regrow_timers[i] = world.time() + 1.0;
    world.touch();
}

} // namespace openbl::sim
