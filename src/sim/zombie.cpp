#include "openbl/sim/zombie.hpp"

#include "openbl/formats/path.hpp"
#include "openbl/formats/vdata.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <string>

namespace openbl::sim {

bool zombie_class(std::string_view classname) {
    return formats::iequals(classname, "npc_VZombie");
}

int zombie_ai_from_name(std::string_view name) {
    static constexpr std::string_view kNames[] = {"None", "AttackPlayer", "AttackNearestGate", "AttackNextNearestGate",
                                                  "AttackRandom", "Idle", "Wander", "FearPlayer", "FearFacing"};
    for (int i = 0; i < 9; ++i) {
        if (formats::iequals(name, kNames[i])) {
            return i;
        }
    }
    return 0;
}

bool gibs_on_death(std::string_view classname, int bits) {
    if (formats::iequals(classname, "npc_VTzimisceRunner")) {
        return true;
    }
    return (bits & damage_bits::AlwaysGib) && !(bits & damage_bits::NeverGib);
}

void gib_corpse(World& world, std::uint32_t zombie, bool remove) {
    Entity* e = world.entity(zombie);
    if (!e || e->removed()) {
        return;
    }
    std::mt19937& rng = world.sound_rng();
    const formats::Vec3 at = e->position();
    const Character* c = world.character(zombie);
    // (*OpenBL's:* a gargoyle has no skull to throw, where the original
    // throws a man's out of the stone: HasHumanGibs is every class's.)
    const bool stone = gargoyle_class(e->classname());
    // The head gib (HL2's SpawnHeadGib): from the eyes; one time in twenty
    // at the player, else up and anywhere; slower the less it was overkilled.
    formats::Vec3 velocity{std::uniform_real_distribution<float>(-100.0f, 100.0f)(rng),
                           std::uniform_real_distribution<float>(-100.0f, 100.0f)(rng),
                           std::uniform_real_distribution<float>(200.0f, 300.0f)(rng)};
    const formats::Vec3 head{at[0], at[1], at[2] + 64.0f};
    if (const Player* p = world.player(); p && std::uniform_int_distribution<int>(0, 100)(rng) <= 5) {
        const formats::Vec3 eye = p->eye();
        const formats::Vec3 d{eye[0] - head[0], eye[1] - head[1], eye[2] - head[2]};
        const float length = std::max(std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]), 1.0f);
        velocity = {d[0] / length * 300.0f, d[1] / length * 300.0f, d[2] / length * 300.0f + 100.0f};
    }
    const int health = c ? hit_points(*c) : 0;
    const float scale = health > -50 ? 0.7f : health > -200 ? 2.0f : 4.0f;
    if (!stone) {
        throw_point_gib(world, "models/gibs/hgibs.mdl", head,
                        {velocity[0] * scale, velocity[1] * scale, velocity[2] * scale},
                        {std::uniform_real_distribution<float>(100.0f, 200.0f)(rng),
                         std::uniform_real_distribution<float>(100.0f, 300.0f)(rng), 0.0f},
                        25.0f);
    }
    // The template's DeathGib, broken where the zombie stood.
    std::string model = "models/gibs/hgibs.mdl";
    std::string collide = "0";
    if (const Rules* rules = world.rules()) {
        const std::string name(e->value("stattemplate"));
        const auto t = formats::resolve_char_template(rules->templates, name.empty() ? "NPCGeneric" : name);
        if (const std::string_view v = formats::vdata_field(t.general, "DeathGib"); !v.empty()) {
            model = std::string(v);
        }
        if (const std::string_view v = formats::vdata_field(t.general, "GibsCollide"); !v.empty()) {
            collide = std::string(v);
        }
    }
    char origin_text[96], angles_text[96];
    std::snprintf(origin_text, sizeof origin_text, "%g %g %g", at[0], at[1], at[2]);
    std::snprintf(angles_text, sizeof angles_text, "0 %g 0", e->yaw());
    const EntityId prop = world.create({{"classname", "prop_physics"},
                                        {"model", model},
                                        {"origin", origin_text},
                                        {"angles", angles_text},
                                        {"collideable_gibs", collide}});
    world.spawn(prop);
    world.fire_input(prop, "Break", "", zombie, zombie);
    // A severed arm (IsKine, one in twenty; the gargoyle's says no).
    if (!stone && std::uniform_int_distribution<int>(1, 20)(rng) == 20) {
        std::snprintf(angles_text, sizeof angles_text, "0 %g 0", std::uniform_real_distribution<float>(0.0f, 359.0f)(rng));
        std::snprintf(origin_text, sizeof origin_text, "%g %g %g", at[0], at[1], at[2] + 36.0f);
        const EntityId arm =
            world.create({{"classname", "item_w_severed_arm"}, {"origin", origin_text}, {"angles", angles_text}});
        world.spawn(arm);
    }
    if (remove) {
        world.remove(zombie);
    }
}

ZombieGrabRules ZombieGrabRules::from_rules_txt(const formats::KvDocument& doc) {
    ZombieGrabRules r;
    const auto number = [&](std::string_view key, float& out) {
        out = formats::vdata_number(doc, "RuleData/Zombie_Grapple_Info/" + std::string(key), out);
    };
    const auto integer = [&](std::string_view key, int& out) {
        const std::string_view v = formats::vdata_lookup(doc, "RuleData/Zombie_Grapple_Info/" + std::string(key));
        if (!v.empty()) {
            out = std::atoi(std::string(v).c_str());
        }
    };
    number("LungeDistanceMin", r.lunge_min);
    number("LungeDistanceMax", r.lunge_max);
    number("LungeTimeMin", r.lunge_time_min);
    number("LungeTimeMax", r.lunge_time_max);
    number("GrappleDistanceMax", r.reach);
    integer("Percent", r.percent);
    number("DamageTimeInitial", r.damage_first);
    number("DamageTimeStep", r.damage_step);
    integer("DamagePerTick", r.damage);
    number("BreakTime", r.break_time);
    number("BreakTimeSub", r.break_press);
    number("DelayInitial", r.delay_first);
    number("DelayBetween", r.delay_between);
    return r;
}

} // namespace openbl::sim
