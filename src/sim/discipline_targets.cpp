#include "openbl/sim/discipline_targets.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/feeding.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace openbl::sim {
namespace {

bool general_flag(const formats::CharTemplate& t, std::string_view key) {
    return std::atoi(std::string(formats::vdata_field(t.general, key)).c_str()) != 0;
}

bool on(const formats::VdataFields& filters, std::string_view key) {
    return formats::vdata_field(filters, key) == "1";
}

// The characters within `radius` of `at`, alive, the player left out.
std::vector<EntityId> characters_within(World& world, const formats::Vec3& at, float radius) {
    std::vector<EntityId> out;
    for (EntityId id = 0; id < world.entity_count(); ++id) {
        const Entity* e = world.entity(id);
        if (!e || e->removed() || e->hidden() || !npc_character_class(e->classname())) {
            continue;
        }
        const Character* c = world.character(id);
        if (!c || dead(*c)) {
            continue;
        }
        const formats::Vec3 o = e->origin();
        const float dx = o[0] - at[0], dy = o[1] - at[1], dz = o[2] - at[2];
        if (dx * dx + dy * dy + dz * dz <= radius * radius) {
            out.push_back(id);
        }
    }
    return out;
}

} // namespace

TargetKind target_kind(World& world, EntityId id) {
    TargetKind kind;
    const Player* player = world.player();
    if (player && id == player->id()) {
        kind.critter = true;
        kind.player = true;
        kind.supernatural = true; // Kindred.
        kind.invulnerable = player->unkillable;
        return kind;
    }
    const Entity* e = world.entity(id);
    if (!e || !npc_character_class(e->classname()) || !world.character(id)) {
        return kind;
    }
    const formats::CharTemplate t = template_of(world, id);
    kind.critter = true;
    kind.supernatural = general_flag(t, "Supernatural");
    kind.boss = general_flag(t, "Boss");
    kind.template_name = t.template_name;
    kind.strata = std::atoi(std::string(formats::vdata_field(t.general, "DisciplineStrata")).c_str());
    return kind;
}

bool affects(const formats::VdataFields& filters, const TargetKind& kind, bool self, bool friendly, bool primary) {
    for (const auto& [key, value] : filters) {
        if (formats::iequals(key, "CharTemplate")) {
            if (!formats::iequals(kind.template_name, value)) {
                return false;
            }
            continue;
        }
        if (formats::iequals(key, "DisciplineStrata")) {
            if (kind.strata != std::atoi(value.c_str())) {
                return false;
            }
            continue;
        }
        if (value != "1") {
            continue;
        }
        bool ok = true;
        if (formats::iequals(key, "Critter")) {
            ok = kind.critter;
        } else if (formats::iequals(key, "Human")) {
            ok = !kind.supernatural && !kind.boss;
        } else if (formats::iequals(key, "Supernatural")) {
            ok = kind.supernatural;
        } else if (formats::iequals(key, "No_Supernatural")) {
            ok = !kind.supernatural;
        } else if (formats::iequals(key, "Boss")) {
            ok = kind.boss;
        } else if (formats::iequals(key, "No_Boss")) {
            ok = !kind.boss;
        } else if (formats::iequals(key, "No_Self")) {
            ok = !self;
        } else if (formats::iequals(key, "No_Friends")) {
            ok = !friendly;
        } else if (formats::iequals(key, "Invulnerable")) {
            ok = kind.invulnerable;
        } else if (formats::iequals(key, "No_Invulnerable")) {
            ok = !kind.invulnerable;
        } else if (formats::iequals(key, "Player")) {
            ok = kind.player;
        } else if (formats::iequals(key, "Primary_Target")) {
            ok = primary;
        }
        if (!ok) {
            return false;
        }
    }
    return true;
}

std::string pick_hit(const formats::DisciplineTarget& power, const TargetKind& kind, int roll, bool self, bool friendly,
                     bool primary) {
    if (!affects(power.filters, kind, self, friendly, primary)) {
        return {};
    }
    for (const formats::DisciplineTarget::Table& table : power.tables) {
        if (!affects(table.filters, kind, self, friendly, primary)) {
            continue;
        }
        int r = roll;
        for (const auto& [chance, hit] : table.chances) {
            if (r < chance) {
                return hit;
            }
            r -= chance;
        }
        return table.default_hit;
    }
    return {};
}

EntityId find_discipline_target(World& world, const Player& player, float pitch, float yaw, float range) {
    const float p = pitch * 3.14159265f / 180.0f, y = yaw * 3.14159265f / 180.0f;
    const formats::Vec3 forward{std::cos(p) * std::cos(y), std::cos(p) * std::sin(y), -std::sin(p)};
    const formats::Vec3 eye = player.eye();
    const formats::Vec3 end{eye[0] + range * forward[0], eye[1] + range * forward[1], eye[2] + range * forward[2]};
    const Trace t = world.trace(eye, end, {0, 0, 0}, {0, 0, 0},
                                contents::Solid | contents::Moveable | contents::Window | contents::Monster, player.id());
    if (t.fraction < 1.0f && t.entity >= 0) {
        const auto id = static_cast<EntityId>(t.entity);
        const Entity* e = world.entity(id);
        const Character* c = e && npc_character_class(e->classname()) ? world.character(id) : nullptr;
        if (c && !dead(*c)) {
            return id;
        }
    }
    return kNoEntity;
}

float roll_range(std::string_view text, std::mt19937& rng) {
    std::string s(text);
    s.erase(std::remove(s.begin(), s.end(), '%'), s.end());
    const std::size_t dash = s.find('-', 1);
    if (dash == std::string::npos) {
        return static_cast<float>(std::atof(s.c_str()));
    }
    const float low = static_cast<float>(std::atof(s.substr(0, dash).c_str()));
    const float high = static_cast<float>(std::atof(s.substr(dash + 1).c_str()));
    if (high <= low) {
        return low;
    }
    return std::uniform_real_distribution<float>(low, high)(rng);
}

UseOutcome DisciplineHits::use(World& world, Player& player, const formats::DisciplineTarget& power, EntityId target,
                               std::mt19937& rng) {
    Character* c = player.character();
    if (!c) {
        return UseOutcome::NoTarget;
    }
    const double now = world.time();
    const bool from_target = formats::iequals(power.source, "Target");
    const bool spreads = formats::iequals(power.affects, "Radius") || formats::iequals(power.affects, "Cone");
    const bool self = formats::iequals(power.affects, "Self");
    if (target == kNoEntity && (from_target || (!spreads && !self))) {
        return UseOutcome::NoTarget;
    }
    if (ready_at(power.internal_name) > now) {
        return UseOutcome::Recovering;
    }
    if (c->current("BloodPool") < power.blood_cost) {
        return UseOutcome::NoBlood;
    }
    c->set("BloodPool", c->current("BloodPool") - power.blood_cost);
    if (power.recovery_time > 0) {
        ready_[power.internal_name] = now + power.recovery_time;
    }
    if (power.supernatural_level > 0) {
        world.supernatural_act(power.supernatural_level, -1, power.name);
    }
    // Who is affected: the one aimed at, the caster, or everyone within the
    // range of the caster or of the target.
    std::vector<EntityId> affected;
    if (self) {
        affected.push_back(player.id());
    } else if (spreads) {
        formats::Vec3 at = player.feet();
        if (from_target) {
            if (const Entity* e = world.entity(target)) {
                at = e->origin();
            }
        }
        float radius = power.range;
        if (radius <= 0) {
            radius = static_cast<float>(std::atof(std::string(formats::vdata_field(power.aoe, "MaxRadius")).c_str()));
        }
        affected = characters_within(world, at, radius);
        if (target != kNoEntity && std::find(affected.begin(), affected.end(), target) == affected.end()) {
            affected.push_back(target);
        }
    } else {
        affected.push_back(target);
    }
    for (const EntityId id : affected) {
        const TargetKind kind = target_kind(world, id);
        const int roll = std::uniform_int_distribution<int>(0, 100)(rng);
        const std::string table = pick_hit(power, kind, roll, id == player.id(), false, id == target);
        const formats::DisciplineBlock* hit = table.empty() ? nullptr : power.hit(table);
        if (!hit) {
            continue;
        }
        // One hit at a time on a target: the newer replaces the older.
        for (std::size_t i = 0; i < hits_.size(); ++i) {
            if (hits_[i].target == id) {
                end(world, i, true);
                break;
            }
        }
        DisciplineHit h;
        h.power = power.internal_name;
        h.name = power.name;
        h.table = table;
        h.target = id;
        h.caster = player.id();
        h.schedule = hit->field("AI_Schedule");
        h.effect = hit->field("Effect");
        h.remove_on_damage = power.remove_on_damage;
        h.remove_on_bump = power.remove_on_bump;
        if (const formats::DisciplineBlock* on_end = hit->block("OnEnd")) {
            h.end_schedule = on_end->field("AI_Schedule");
        }
        if (const formats::DisciplineBlock* on_interrupt = hit->block("OnInterrupt")) {
            h.interrupt_schedule = on_interrupt->field("AI_Schedule");
        }
        const std::string_view duration = hit->field("Duration");
        const float seconds = duration.empty() ? 0.0f : roll_range(duration, rng);
        h.until = seconds < 0 ? -1.0 : now + seconds;
        // The damage: a percent of the target's Max_Health, plain.
        Character* victim = world.character(id);
        if (const std::string_view dmg = hit->field("Dmg_Health"); !dmg.empty() && victim) {
            const float percent = roll_range(dmg, rng);
            h.damage = std::round(victim->current("Max_Health") * percent / 100.0f);
            if (h.damage > 0) {
                if (id == player.id()) {
                    player.hurt(world, h.damage, 0, player.id());
                } else {
                    world.hurt_npc(id, h.damage, 0, player.id());
                }
            }
        }
        // The caster's blood back, and a buffer of health (Bloodshield).
        if (const std::string_view blood = hit->field("Heal_Blood"); !blood.empty()) {
            const int max = c->current("BloodPool_Max");
            c->set("BloodPool", std::min(max, c->current("BloodPool") + static_cast<int>(roll_range(blood, rng))));
        }
        if (const std::string_view buffer = hit->field("Health_Buffer"); !buffer.empty() && victim) {
            victim->set("HealthBuffer", static_cast<int>(roll_range(buffer, rng)));
        }
        if (!h.effect.empty() && victim && !dead(*victim)) {
            victim->add_effect(h.effect);
        }
        if (seconds == 0.0f || (victim && dead(*victim))) {
            begun_.push_back(h);
            continue; // Over as it lands.
        }
        hits_.push_back(h);
        begun_.push_back(h);
    }
    return UseOutcome::Used;
}

void DisciplineHits::advance(World& world) {
    const double now = world.time();
    for (std::size_t i = 0; i < hits_.size();) {
        const Character* c = world.character(hits_[i].target);
        const bool gone = !c || dead(*c);
        if (gone || (hits_[i].until >= 0 && now >= hits_[i].until)) {
            end(world, i, false);
        } else {
            ++i;
        }
    }
}

void DisciplineHits::on_damage(World& world, EntityId victim) {
    for (std::size_t i = 0; i < hits_.size();) {
        if (hits_[i].target == victim && hits_[i].remove_on_damage) {
            end(world, i, true);
        } else {
            ++i;
        }
    }
}

void DisciplineHits::on_bump(World& world, EntityId victim) {
    for (std::size_t i = 0; i < hits_.size();) {
        if (hits_[i].target == victim && hits_[i].remove_on_bump) {
            end(world, i, true);
        } else {
            ++i;
        }
    }
}

const DisciplineHit* DisciplineHits::on(EntityId target) const {
    for (const DisciplineHit& h : hits_) {
        if (h.target == target) {
            return &h;
        }
    }
    return nullptr;
}

double DisciplineHits::ready_at(std::string_view power) const {
    const auto it = ready_.find(std::string(power));
    return it == ready_.end() ? 0.0 : it->second;
}

void DisciplineHits::end(World& world, std::size_t index, bool interrupted) {
    DisciplineHit h = std::move(hits_[index]);
    hits_.erase(hits_.begin() + static_cast<std::ptrdiff_t>(index));
    if (!h.effect.empty()) {
        if (Character* victim = world.character(h.target)) {
            victim->remove_effect(h.effect);
        }
    }
    h.interrupted = interrupted;
    ended_.push_back(std::move(h));
}

} // namespace openbl::sim
