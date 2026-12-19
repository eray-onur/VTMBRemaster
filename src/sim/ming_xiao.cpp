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

int ming_xiao_health_percent(const MingXiaoRules& rules, const MingXiaoState& state, int max_health, int damage,
                             int scale) {
    const int m = max_health, s = damage, h = scale;
    const int whole = static_cast<int>(rules.tentacle_hp_initial * 6.0f * 0.25f);
    if (m <= 0 || m + whole == 0) {
        return 0;
    }
    // (The tentacles' quarters taken from the whole, each truncated toward
    // zero: int(-0.25 x hit points).)
    int t = whole;
    for (int i = 0; i < kMingTentacles; ++i) {
        if (state.connected_tentacle(i)) {
            t += static_cast<int>(state.hit_points[static_cast<std::size_t>(i)] * -0.25f);
        }
    }
    const int x = h * (m - s) / m;
    const int y = (m + whole - t - s) * h / (m + whole);
    const double r = static_cast<double>(m - s) / static_cast<double>(m);
    return static_cast<int>(static_cast<double>(x) * (1.0 - r) + static_cast<double>(y) * r);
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
    ming_xiao_tentacle_die(world, npc, attacker);
    return {true};
}

void ming_xiao_tentacle_die(World& world, Npc& tentacle, EntityId killer) {
    MingXiaoTentacleState* t = tentacle.ming_xiao_tentacle();
    if (!t) {
        return;
    }
    t->played_death_anim = true;
    t->dying = true;
    t->killer = killer;
    tentacle.set_value("invincible", "1");
    world.touch();
}

bool ming_xiao_blood_boil(World& world, Npc& npc) {
    if (MingXiaoState* state = npc.ming_xiao()) {
        if (!state->played_death_anim && !state->blood_boil) {
            state->blood_boil = true;
            world.touch();
        }
        return true;
    }
    if (const MingXiaoTentacleState* t = npc.ming_xiao_tentacle()) {
        if (!t->played_death_anim) {
            ming_xiao_tentacle_die(world, npc, kNoEntity);
        }
        return true;
    }
    return false;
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
    state->regrow_gestures[i] = world.time();
    world.touch();
}

std::string_view ming_xiao_regrow_activity(int i) {
    static constexpr std::array<std::string_view, kMingTentacles> kActs{
        "ACT_TENTACLE_REGROW_FRONT_RIGHT", "ACT_TENTACLE_REGROW_FRONT_LEFT", "ACT_TENTACLE_REGROW_MID_RIGHT",
        "ACT_TENTACLE_REGROW_MID_LEFT",    "ACT_TENTACLE_REGROW_BACK_RIGHT", "ACT_TENTACLE_REGROW_BACK_LEFT"};
    return i >= 0 && i < kMingTentacles ? kActs[static_cast<std::size_t>(i)] : std::string_view{};
}

bool ming_xiao_regrow(World& world, Npc& ming) {
    MingXiaoState* state = ming.ming_xiao();
    if (!state || state->proxy()) {
        return false;
    }
    // The entity's time over the timer (0x10394be0: fcomp, neither below
    // nor equal), so a tentacle is on again only after its time.
    bool any = false;
    for (std::size_t i = 0; i < state->regrow_timers.size(); ++i) {
        if (!(world.time() > state->regrow_timers[i])) {
            continue;
        }
        state->severed_mask &= ~(1u << i);
        state->regrow_timers[i] = MingXiaoState::kNever;
        ++state->connected;
        ming.ming_xiao_body(world);
        state->ideal_range = ming_xiao_ideal_range(*state);
        any = true;
    }
    if (any) {
        world.touch();
    }
    return any;
}

bool ming_xiao_request_proxy(World& world, Npc& ming, EntityId grub) {
    MingXiaoState* state = ming.ming_xiao();
    const auto* t = dynamic_cast<const Npc*>(world.entity(grub));
    const MingXiaoTentacleState* own = t ? t->ming_xiao_tentacle() : nullptr;
    if (!state || !own || world.time() < state->proxy_ready || own->tentacle_id < 0 ||
        own->tentacle_id >= kMingTentacles) {
        return false;
    }
    const auto i = static_cast<std::size_t>(own->tentacle_id);
    if (state->severed[i] != grub) {
        return false;
    }
    if (state->proxy_registered[i]) {
        return true;
    }
    // One at a time: each tentacle's proxy alive, or registered for one.
    int proxies = 0;
    for (std::size_t j = 0; j < state->proxies.size(); ++j) {
        const Entity* p = world.entity(state->proxies[j]);
        if ((p && !p->removed()) || state->proxy_registered[j]) {
            ++proxies;
        }
    }
    if (proxies >= 1) {
        return false;
    }
    state->proxy_registered[i] = true;
    world.touch();
    return true;
}

EntityId ming_xiao_spawn_proxy(World& world, Npc& ming, Npc& grub) {
    MingXiaoState* state = ming.ming_xiao();
    const MingXiaoTentacleState* own = grub.ming_xiao_tentacle();
    if (!state || !own || own->tentacle_id < 0 || own->tentacle_id >= kMingTentacles) {
        return kNoEntity;
    }
    const auto i = static_cast<std::size_t>(own->tentacle_id);
    if (state->severed[i] != grub.id() || !state->proxy_registered[i]) {
        return kNoEntity;
    }
    EntityId made = kNoEntity;
    for (const EntityId maker : world.find_by_name(kMingProxyMaker)) {
        made = spawn_from_maker(world, maker, true);
        if (made != kNoEntity) {
            break;
        }
    }
    auto* proxy = made != kNoEntity ? dynamic_cast<Npc*>(world.entity(made)) : nullptr;
    MingXiaoState* its = proxy ? proxy->ming_xiao() : nullptr;
    if (!its) {
        return kNoEntity;
    }
    // At the grub's place (0x10310cf0's, as for a severed tentacle; on the
    // floor at once, as OpenBL's NPCs put somewhere are, Npc::land), facing
    // as it does (vt+0x368 of the grub's vt+0x36c).
    proxy->place(world, grub.position(), grub.yaw());
    proxy->land(world);
    state->proxies[i] = made;
    its->tentacle_id = own->tentacle_id;
    its->parent = ming.id();
    proxy->set_ming_transformed();
    world.touch();
    return made;
}

void ming_xiao_proxy_killed(World& world, Npc& ming, EntityId proxy) {
    MingXiaoState* state = ming.ming_xiao();
    const auto* p = dynamic_cast<const Npc*>(world.entity(proxy));
    const MingXiaoState* its = p ? p->ming_xiao() : nullptr;
    if (!state || !its) {
        return;
    }
    const MingXiaoRules rules = world.rules() ? world.rules()->ming_xiao : MingXiaoRules{};
    state->proxy_ready = world.time() + std::max(rules.proxy_respawn.at(state->connected), 0.0f);
    world.touch();
    const int i = its->tentacle_id;
    if (i >= 0 && i < kMingTentacles && state->proxies[static_cast<std::size_t>(i)] == proxy) {
        ming_xiao_tentacle_lost(world, ming, i);
    }
}

bool ming_xiao_take_killing_blow(World& world, Npc& npc, float points, EntityId attacker) {
    MingXiaoState* state = npc.ming_xiao();
    const Character* c = world.character(npc.id());
    if (!state || !c || (!state->proxy() && !npc.ming_transformed()) || state->played_death_anim ||
        !(points > 0) || static_cast<int>(points) < hit_points(*c)) {
        return false;
    }
    ming_xiao_die(world, npc, attacker);
    return true;
}

void ming_xiao_die(World& world, Npc& npc, EntityId killer) {
    MingXiaoState* state = npc.ming_xiao();
    if (!state) {
        return;
    }
    state->played_death_anim = true;
    state->dying = true;
    state->killer = killer;
    npc.set_value("invincible", "1");
    world.touch();
}

void ming_xiao_kill_brood(World& world, Npc& ming) {
    const MingXiaoState* state = ming.ming_xiao();
    if (!state) {
        return;
    }
    for (const EntityId id : state->severed) {
        auto* t = dynamic_cast<Npc*>(world.entity(id));
        MingXiaoTentacleState* its = t && !t->removed() ? t->ming_xiao_tentacle() : nullptr;
        if (its && !its->played_death_anim) {
            ming_xiao_tentacle_die(world, *t, kNoEntity);
        }
    }
    for (const EntityId id : state->proxies) {
        auto* p = dynamic_cast<Npc*>(world.entity(id));
        if (MingXiaoState* its = p && !p->removed() ? p->ming_xiao() : nullptr; its && !its->played_death_anim) {
            ming_xiao_die(world, *p, kNoEntity);
        }
    }
}

} // namespace openbl::sim
