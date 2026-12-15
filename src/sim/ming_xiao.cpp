#include "openbl/sim/ming_xiao.hpp"

#include "openbl/formats/vdata.hpp"

#include <algorithm>
#include <cstdlib>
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

} // namespace openbl::sim
