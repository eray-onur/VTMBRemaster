#include "openbl/sim/discipline_targets.hpp"
#include "openbl/sim/disciplines.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/feeding.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/perception.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/reactions.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/sim/zombie.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace openbl::sim {
namespace {

bool general_flag(const formats::CharTemplate& t, std::string_view key) {
    return std::atoi(std::string(formats::vdata_field(t.general, key)).c_str()) != 0;
}

// The character of `id`: the player's own, or an NPC's.
Character* character_of(World& world, EntityId id) {
    Player* player = world.player();
    return player && id == player->id() ? player->character() : world.character(id);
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
        const formats::Vec3 o = e->position();
        const float dx = o[0] - at[0], dy = o[1] - at[1], dz = o[2] - at[2];
        if (dx * dx + dy * dy + dz * dz <= radius * radius) {
            out.push_back(id);
        }
    }
    return out;
}

// How far a spread power reaches from where it spreads: its MaxRadius, a
// Radius power's (vampire.dll 0x101e1d72; the AoE block read at 0x101dbb20
// puts Range at +0, MaxRadius at +0x10) and a Cone's (0x101e2b80) alike.
// Range is how far the target may be from the caster (0x101e1c79), not the
// spread: Mass Suicide and Bedlam (Range 900, MaxRadius 450) reached twice
// as far, and Pestilence (900 and 512).
float spread_radius(const formats::DisciplineTarget& power) {
    const float max_radius =
        static_cast<float>(std::atof(std::string(formats::vdata_field(power.aoe, "MaxRadius")).c_str()));
    return max_radius > 0 ? max_radius : power.range;
}

// Whether a Cone power of the player's reaches `id` (0x101e2b80): its middle
// in the caster's view cone (FInViewCone, 0x103268e0, asked with -0.7).
// debug_view_cone_2d3d (3) has that be FinViewCone3dNew, whose -0.7 lets
// through all that is in front of the eyes along the way they look, up and
// down too; so the cone is that whole half.
bool in_players_cone(const World& world, const Player& player, EntityId id) {
    const Entity* e = world.entity(id);
    if (!e) {
        return false;
    }
    const NpcHull hull = npc_hull(*e);
    formats::Vec3 middle = e->position();
    for (int k = 0; k < 3; ++k) {
        middle[k] += (hull.mins[k] + hull.maxs[k]) * 0.5f;
    }
    return in_view_cone(player.eye(), player.view_direction(), middle, -0.7f);
}

// Whether `id` is a friend of `user` as a power's No_Friends has it
// (CanAffect, vampire.dll 0x101e1b9e: the two have the same boss, one is
// the other's, or they share a squad): here, a follower of theirs, or one
// of its squad (docs/scripting/squads.md).
bool friend_of(const World& world, EntityId id, EntityId user) {
    const Npc* npc = dynamic_cast<const Npc*>(world.entity(id));
    return npc && (npc->follower_boss(world) == user || world.squads().same_squad(id, user));
}

// A stat's table at `index`, held within it ("Clamping" 1).
int table_at(const formats::StatDef& def, const char* name, std::size_t index, int fallback) {
    const auto it = def.tables.find(name);
    return it == def.tables.end() || it->second.empty() ? fallback : it->second[std::min(index, it->second.size() - 1)];
}

// The first value of a stat's table as written; 0 for none.
float number_at(const formats::StatDef& def, const char* name) {
    const auto it = def.table_first.find(name);
    return it == def.table_first.end() ? 0.0f : it->second;
}

// Where a character stands: the player's feet, an NPC's place.
formats::Vec3 standing(const World& world, EntityId id) {
    const Player* player = world.player();
    if (player && id == player->id()) {
        return player->feet();
    }
    const Entity* e = world.entity(id);
    return e ? e->position() : formats::Vec3{};
}

// Nothing solid between the middles of the two (CanAffect's trace, 0x101e206e).
bool in_sight(World& world, EntityId from, EntityId to) {
    if (!world.entity(from) || !world.entity(to)) {
        return false;
    }
    formats::Vec3 start = standing(world, from), end = standing(world, to);
    start[2] += 36.0f;
    end[2] += 36.0f;
    const Trace t = world.trace(start, end, {0, 0, 0}, {0, 0, 0},
                                contents::Solid | contents::Moveable | contents::Window | contents::Monster, from);
    return t.fraction >= 1.0f || (t.entity >= 0 && static_cast<EntityId>(t.entity) == to);
}

} // namespace

TargetKind target_kind(World& world, EntityId id) {
    TargetKind kind;
    const Player* player = world.player();
    if (player && id == player->id()) {
        kind.critter = true;
        kind.player = true;
        kind.supernatural = true; // Kindred.
        kind.invulnerable = player->unkillable || player->god; // FL_GODMODE (0x101dabfb); OpenBL's: MakePlayerUnkillable too.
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

namespace {

// One Affects_Table's pick (0x101db430), its filters passed.
std::string pick_in(const formats::DisciplineTarget::Table& table, const TargetKind& kind, int roll, bool self,
                    bool friendly, bool primary, HitPicks* picks) {
    int r = roll;
    for (std::size_t i = 0; i < table.chances.size(); ++i) {
        const auto& [chance, hit] = table.chances[i];
        if (r < chance) {
            const int count = i < table.counts.size() ? table.counts[i] : 0;
            if (count == 0 || !picks) {
                return hit;
            }
            auto& [stamp, used] = picks->used[&table.chances[i]];
            if (stamp != picks->stamp) {
                stamp = picks->stamp;
                used = 0;
            }
            if (used < count) {
                ++used;
                return hit;
            }
        }
        r -= chance;
    }
    if (!table.nested.empty()) {
        int r2 = picks && picks->rng ? std::uniform_int_distribution<int>(0, 100)(*picks->rng) : roll;
        for (const formats::DisciplineTarget::Table& n : table.nested) {
            if (!affects(n.filters, kind, self, friendly, primary)) {
                continue;
            }
            const std::string_view c = formats::vdata_field(n.filters, "Chance");
            const int chance = c.empty() ? 100 : std::atoi(std::string(c).c_str());
            if (chance != 100 && r2 > chance) {
                r2 -= chance;
                continue;
            }
            const int again = picks && picks->rng ? std::uniform_int_distribution<int>(0, 100)(*picks->rng) : roll;
            return pick_in(n, kind, again, self, friendly, primary, picks);
        }
    }
    if (table.default_hit.empty() && !table.chances.empty()) {
        return table.chances.front().second;
    }
    return table.default_hit;
}

} // namespace

std::string pick_hit(const formats::DisciplineTarget& power, const TargetKind& kind, int roll, bool self, bool friendly,
                     bool primary, HitPicks* picks) {
    if (!affects(power.filters, kind, self, friendly, primary)) {
        return {};
    }
    for (const formats::DisciplineTarget::Table& table : power.tables) {
        if (!affects(table.filters, kind, self, friendly, primary)) {
            continue;
        }
        return pick_in(table, kind, roll, self, friendly, primary, picks);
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

// A MiscFlag's bit by its name (vampire.dll's table, 0x10619ec8, in order).
static std::uint32_t misc_flag_bit(std::string_view name) {
    static constexpr std::string_view kNames[] = {
        "Unconscious",          "D_Targeted",          "Allow_Fort_Soak",     "Allow_Thaum_Exp",
        "Gave_Fighting_Wpns",   "Allow_Discipline_Fx", "Update_Auto_Leveling", "Picked_Up_Item",
        "Obf_Bumped_Object",    "Has_Special_Dmg_Mod", "Has_Special_Hit_Mod", "Was_Hateful",
        "Double_Humanity_Mods", "Feed_Bonus_Opp_Gender", "Feed_Bonus_Tramps", "Increased_Rat_Feed",
        "Cannot_Rat_Feed",      "Forced_BloodShield",  "No_Resist_Feeding",   "No_Ragdoll_Death",
        "Gain_Stealth_Atk_Bonus", "Fired_Gun"};
    for (std::size_t i = 0; i < std::size(kNames); ++i) {
        if (formats::iequals(kNames[i], name)) {
            return 1u << i;
        }
    }
    return 0;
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
    // The cost: the power's BloodCost and its caster's "BloodCost N" on the
    // power's discipline (0x101e2da0 through 0x101e0650: the last such
    // effect's value, added; only a test history sets one). *OpenBL's:*
    // never below nothing, where the original's would give blood back.
    const int cost = std::max(0, power.blood_cost + c->effect_value("BloodCost", power.discipline, 0));
    if (c->current("BloodPool") < cost) {
        return UseOutcome::NoBlood;
    }
    c->set("BloodPool", c->current("BloodPool") - cost);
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
                at = e->position();
            }
        }
        affected = characters_within(world, at, spread_radius(power));
        if (formats::iequals(power.affects, "Cone")) {
            // Those in front of the caster only; the one aimed at is no
            // exception, nor is one beyond the MaxRadius.
            std::erase_if(affected, [&](EntityId id) { return !in_players_cone(world, player, id); });
        } else if (target != kNoEntity && std::find(affected.begin(), affected.end(), target) == affected.end()) {
            affected.push_back(target);
        }
    } else {
        affected.push_back(target);
    }
    // events_player's OnActivate<X>Lvl1 and Lvl2, the caster the activator:
    // only for the first two levels of the four targeted disciplines with
    // lessons in the tutorial (CVTgt_DisciplineFXMgr_t's ActivateEffect_
    // Trigger, vampire.dll 0x101e3125: player events 15 to 22). The original
    // fires them once it has found whom the power reaches.
    if (!affected.empty() && (power.level == 1 || power.level == 2)) {
        for (const char* discipline : {"Animalism", "Dementation", "Dominate", "Thaumaturgy"}) {
            if (formats::iequals(power.discipline, discipline)) {
                const std::string output = "OnActivate" + std::string(discipline) + "Lvl" + std::to_string(power.level);
                for (const EntityId e : world.player_events()) {
                    world.entity(e)->fire_output(world, output, player.id());
                }
            }
        }
    }
    if (!affected.empty()) {
        added_discipline_event(world, player, power.discipline, power.level, false); // A mod's own.
        world.tell({World::Happening::Kind::Power, target, player.id(), static_cast<float>(power.level), 0, power.discipline});
    }
    // A power cast at someone is an attack to Obfuscate's cover, at any level
    // (the caster's misc flag 0x200000, vampire.dll 0x101e35d0).
    if (!affected.empty()) {
        world.perception().note_player_action(kObfuscateAttacking | kObfuscateAttackingNotStealth);
        // And a cast counted: a blood shot's return flying back to the
        // caster breaks on it (Syncs).
        ++cast_counts_[player.id()];
    }
    rng_.seed(rng());
    ++picks_.stamp; // A new cast: the Mappings' Counts start again (inferred: the stamp's writer was not read).
    for (const EntityId id : affected) {
        if (power.projectile) {
            launch(world, power, player.id(), id, player.eye(), id == target);
        } else {
            land(world, power, player.id(), id, id == target);
        }
    }
    return UseOutcome::Used;
}

void DisciplineHits::launch(World& world, const formats::DisciplineTarget& power, EntityId caster, EntityId id,
                            const formats::Vec3& from, bool primary) {
    const Entity* e = world.entity(id);
    if (!e || !power.projectile) {
        return;
    }
    const Player* player = world.player();
    formats::Vec3 to = e->position();
    if (player && id == player->id()) {
        to = player->feet(); // The player's entity stays where it spawned.
    }
    const float speed = std::max(1.0f, static_cast<float>(std::atof(std::string(power.projectile->field("Speed")).c_str())));
    const float dx = to[0] - from[0], dy = to[1] - from[1], dz = to[2] + 48.0f - from[2];
    const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
    DisciplineFlight f;
    f.power = power.internal_name;
    f.name = power.name;
    f.caster = caster;
    f.target = id;
    f.from = from;
    f.started = world.time();
    f.arrives = world.time() + distance / speed;
    f.particle = power.projectile->field("Particle");
    f.model = power.projectile->field("Model");
    f.particle_dies_on_hit = std::atoi(std::string(power.projectile->field("ParticleDiesOnHit")).c_str()) != 0;
    f.sound = power.projectile->sounds.empty() ? std::string() : power.projectile->sounds.front();
    f.primary = primary;
    // "Syncs" "DisciplineCastCounter": it tracks its target's cast count
    // and breaks when that changes (m_bTrackingSyncsToVal, 0x101eea57).
    if (formats::iequals(power.projectile->field("Syncs"), "DisciplineCastCounter")) {
        f.sync = cast_count(id);
    }
    // Removed once it is further than the power's Range from where it
    // left (0x101da7b0; 0 for no limit). Its way is straight here, so that
    // is a time.
    if (power.range > 0 && distance > power.range) {
        f.out_of_range = f.started + power.range / speed;
    }
    f.last = from;
    f.serial = next_serial_++;
    flights_.push_back(f);
    flights_begun_.push_back(f);
}

void DisciplineHits::land(World& world, const formats::DisciplineTarget& power, EntityId caster, EntityId id,
                          bool primary, const LandAs* as) {
    Player* player = world.player();
    const double now = world.time();
    const TargetKind kind = target_kind(world, id);
    const int roll = std::uniform_int_distribution<int>(0, 100)(rng_);
    picks_.rng = &rng_;
    // No_Friends: not on the caster's followers nor its squad (CanAffect,
    // 0x101e1b9e). Until 2026-12-22 OpenBL counted no one a friend here.
    const bool friendly = id != caster && friend_of(world, id, caster);
    const std::string table = as ? as->table : pick_hit(power, kind, roll, id == caster, friendly, primary, &picks_);
    const formats::DisciplineBlock* hit = table.empty() ? nullptr : power.hit(table);
    if (!hit) {
        return;
    }
    // One hit at a time on a target: the newer replaces the older.
    // Presence's is apart, beside whatever else holds the target.
    const bool aura = formats::iequals(power.discipline, "Presence");
    for (std::size_t i = 0; i < hits_.size(); ++i) {
        if (hits_[i].target == id && hits_[i].aura == aura) {
            end(world, i, true);
            break;
        }
    }
    DisciplineHit h;
    h.aura = aura;
    h.power = power.internal_name;
    h.name = power.name;
    h.table = table;
    h.target = id;
    h.caster = caster;
    h.schedule = hit->field("AI_Schedule");
    h.npc_flag = hit->field("AI_NPCFlag");
    h.flinch = std::atoi(std::string(hit->field("Flinch")).c_str()) != 0 && (!as || as->flinch);
    h.knockback = std::atoi(std::string(hit->field("Knockback")).c_str()) != 0;
    h.possession = std::atoi(std::string(hit->field("DoPossession")).c_str()) != 0;
    h.frenzy = std::atoi(std::string(hit->field("DoFrenzy")).c_str()) != 0;
    h.comfort = std::atoi(std::string(hit->field("AddToComfort")).c_str()) != 0;
    h.effect = hit->field("Effect");
    // Or its TraitEffect block's (Blood Shield's Fx_Bloodshield, Presence's
    // and Dementation's: 33 hits name theirs so).
    if (h.effect.empty()) {
        if (const formats::DisciplineBlock* trait = hit->block("TraitEffect")) {
            h.effect = trait->field("Effect");
        }
    }
    h.remove_on_damage = power.remove_on_damage || (as && as->breaks);
    h.remove_on_bump = power.remove_on_bump;
    if (const formats::DisciplineBlock* on_end = hit->block("OnEnd")) {
        h.end_schedule = on_end->field("AI_Schedule");
    }
    if (const formats::DisciplineBlock* on_interrupt = hit->block("OnInterrupt")) {
        h.interrupt_schedule = on_interrupt->field("AI_Schedule");
    }
    // The caster's "Duration N%" and "Damage N%" on the power's discipline
    // scale the hit's time (0x101dfc20 at 0x101dfce1) and its Dmg_Health
    // (0x101de660 at 0x101de862): the Long Durations occult item's
    // Presence 125%, the Daimonori's Thaumaturgy damage 138%.
    const Character* by = character_of(world, caster);
    const float duration_scale = by ? by->effect_percent("Duration", power.discipline) * 0.01f : 1.0f;
    const float damage_scale = by ? by->effect_percent("Damage", power.discipline) * 0.01f : 1.0f;
    const std::string_view duration = hit->field("Duration");
    const float seconds = as && as->seconds > 0 ? static_cast<float>(as->seconds)
                          : duration.empty()    ? 0.0f
                                                : roll_range(duration, rng_) * duration_scale;
    h.until = seconds < 0 ? -1.0 : now + seconds;
    Character* victim = character_of(world, id);
    Character* source = id == caster ? nullptr : character_of(world, caster);
    // Blood_Suck (0x101de765): a percent of the source's blood pool (15
    // with no source) moved to the target a point at a time (IncBloodPool,
    // DecBloodPool): the bats' return gives the player 40% of the blood of
    // the one the bats fed on. A source drained dry dies (Die, no attacker:
    // not the player's kill), blown apart with GibOnDeath.
    bool drained = false;
    if (const std::string_view suck = hit->field("Blood_Suck"); !suck.empty() && victim) {
        const int pool = source ? source->current("BloodPool") : 15;
        const int points = static_cast<int>(roll_range(suck, rng_)) * pool / 100;
        for (int k = 0; k < points; ++k) {
            victim->add("BloodPool", 1); // Up to the pool's Max.
            if (source) {
                source->add("BloodPool", -1);
            }
        }
        if (source && points > 0 && points == pool && (!player || caster != player->id())) {
            drained = true;
            if (world.kill_npc(caster, kNoEntity) && std::atoi(std::string(hit->field("GibOnDeath")).c_str()) != 0) {
                gib_corpse(world, caster);
            }
        }
    }
    // Dmg_Health_Src (0x101de7d9): a percent of the source's Max_Health,
    // dealt to it by the target, scaled by the target's damage percent on
    // the power's discipline (the bats' return: half the health of the one
    // they fed on, the player's kill if it dies of it).
    if (const std::string_view dmg = hit->field("Dmg_Health_Src"); !dmg.empty() && source && !dead(*source)) {
        const float scale = victim ? victim->effect_percent("Damage", power.discipline) * 0.01f : 1.0f;
        hurt_by_power(world, caster, *source,
                      std::round(source->current("Max_Health") * roll_range(dmg, rng_) * scale / 100.0f), id);
    }
    // A source drained dry by a power the player cannot start (the
    // return, BloodCost 0: the loader's UserActivatable) ends the hit there
    // (0x101de81f): no Dmg_Health or the rest.
    if (drained && power.blood_cost <= 0) {
        begun_.push_back(h);
        return;
    }
    // The damage: a percent of the target's Max_Health, soaked.
    if (const std::string_view dmg = hit->field("Dmg_Health"); !dmg.empty() && victim) {
        const float percent = roll_range(dmg, rng_) * damage_scale;
        h.damage = hurt_by_power(world, id, *victim, std::round(victim->current("Max_Health") * percent / 100.0f), caster);
    }
    // Blood back to the one it lands on (the blood shot's return to its
    // caster), and a buffer of health (Bloodshield).
    if (const std::string_view blood = hit->field("Heal_Blood"); !blood.empty() && victim) {
        victim->add("BloodPool", static_cast<int>(roll_range(blood, rng_))); // Up to the pool's Max (15).
    }
    // Blood Shield: a buffer of health (80; the Blood Guardian's 300) that
    // takes Health_Buffer_Block_Percent of each damage (50%) until spent
    // (docs/scripting/damage.md#taking-damage).
    if (const std::string_view buffer = hit->field("Health_Buffer"); !buffer.empty() && victim) {
        victim->set("HealthBuffer", static_cast<int>(roll_range(buffer, rng_)));
        victim->health_buffer_block_percent =
            std::atoi(std::string(hit->field("Health_Buffer_Block_Percent")).c_str());
        h.buffer = victim->current("HealthBuffer") > 0;
    }
    // MiscFlag: a flag of the victim's set for good (0x101de6b5; the hit's
    // end leaves it): the Blood Guardian's Forced_BloodShield, by which it
    // looks shielded after its buffer is spent.
    if (const std::string_view flag = hit->field("MiscFlag"); !flag.empty() && victim) {
        victim->misc_flags |= misc_flag_bit(flag);
    }
    // GibOnDeath: one it kills is blown apart (Blood Boil's inner blast).
    if (victim && dead(*victim) && (!player || id != player->id()) &&
        std::atoi(std::string(hit->field("GibOnDeath")).c_str()) != 0) {
        gib_corpse(world, id);
        return;
    }
    if (!h.effect.empty() && victim && !dead(*victim)) {
        victim->add_effect(h.effect);
    }
    // Its own Trigger_Casting: another power cast back as it lands (the
    // block's loader reads one in any effect block, 0x101de1e9; the shipped
    // files have them in OnEnd alone, the Unofficial Patch's "Use_Spell"
    // plays the caster's hands).
    const formats::DisciplineBlock* at_once = hit->block("Trigger_Casting");
    if (seconds == 0.0f || (victim && dead(*victim))) {
        begun_.push_back(h);
        if (at_once) {
            cast_back(world, *at_once, caster, id);
        }
        // Over as it lands: what its end casts back goes at once.
        if (const formats::DisciplineBlock* on_end = hit->block("OnEnd")) {
            if (const formats::DisciplineBlock* casting = on_end->block("Trigger_Casting")) {
                cast_back(world, *casting, caster, id);
            }
        }
        return;
    }
    hits_.push_back(h);
    begun_.push_back(h);
    if (at_once) {
        cast_back(world, *at_once, caster, id);
    }
}

float DisciplineHits::hurt_by_power(World& world, EntityId id, const Character& victim, float points, EntityId by) {
    if (points <= 0) {
        return 0;
    }
    const float left = soaked_discipline(victim, points, rng_);
    if (Player* player = world.player(); player && id == player->id()) {
        world.note_struck(id); // Fortitude shows and sounds, soaked whole or not (Player::hurt).
        player->hurt(world, left, 0, by);
    } else {
        world.hurt_npc(id, left, 0, by);
    }
    return left;
}

void DisciplineHits::cast_back(World& world, const formats::DisciplineBlock& casting, EntityId caster, EntityId from) {
    // Trigger_Casting: another power (DisciplineFX, by InternalName) cast
    // from the hit's target (Source Target) at the caster (Affects Self):
    // the blood shot's return.
    const std::string_view name = casting.field("DisciplineFX");
    if (name.empty() || !world.rules()) {
        return;
    }
    for (const formats::DisciplineTarget& p : world.rules()->discipline_targets) {
        if (!formats::iequals(p.internal_name, name)) {
            continue;
        }
        // The hit's target casts it (Source Target), so it is no cast at
        // oneself for the power's No_Self. A power that spreads (Blood
        // Boil's blasts) takes everyone within its range of there.
        const Entity* source = world.entity(from);
        formats::Vec3 at = source ? source->position() : formats::Vec3{};
        if (formats::iequals(p.affects, "Radius") || formats::iequals(p.affects, "Cone")) {
            cast_spread(world, p, from);
            return;
        }
        at[2] += 48.0f;
        if (p.projectile) {
            launch(world, p, from, caster, at, true);
        } else {
            land(world, p, from, caster, true);
        }
        return;
    }
}

bool DisciplineHits::cast_on_self(World& world, std::string_view power, EntityId caster) {
    return cast_on(world, power, caster, caster);
}

bool DisciplineHits::cast_on(World& world, std::string_view power, EntityId caster, EntityId target) {
    if (!world.rules()) {
        return false;
    }
    for (const formats::DisciplineTarget& p : world.rules()->discipline_targets) {
        if (formats::iequals(p.internal_name, power)) {
            land(world, p, caster, target, true);
            return true;
        }
    }
    return false;
}

void DisciplineHits::end_on(World& world, std::string_view power, EntityId target) {
    for (std::size_t i = 0; i < hits_.size(); ++i) {
        if (hits_[i].target == target && formats::iequals(hits_[i].power, power)) {
            end(world, i, false);
            return;
        }
    }
}

void DisciplineHits::end_all_on(World& world, EntityId target) {
    for (std::size_t i = 0; i < hits_.size();) {
        if (hits_[i].target == target) {
            end(world, i, false);
        } else {
            ++i;
        }
    }
}

void DisciplineHits::cast_spread(World& world, const formats::DisciplineTarget& power, EntityId from) {
    const Entity* source = world.entity(from);
    if (!source) {
        return;
    }
    const formats::Vec3 at = source->position();
    const float radius = spread_radius(power);
    const float nearest =
        static_cast<float>(std::atof(std::string(formats::vdata_field(power.aoe, "MinRadius")).c_str()));
    for (const EntityId id : characters_within(world, at, radius)) {
        const Entity* e = world.entity(id);
        if (!e || e->removed()) {
            continue;
        }
        const formats::Vec3 o = e->position();
        if (nearest > 0 && std::hypot(o[0] - at[0], o[1] - at[1], o[2] - at[2]) < nearest) {
            continue;
        }
        land(world, power, from, id, false);
    }
}

void DisciplineHits::blood_explode(World& world, EntityId victim, EntityId killer) {
    const Entity* e = world.entity(victim);
    if (!e || e->removed()) {
        return;
    }
    if (!target_kind(world, victim).boss && world.rules()) {
        std::string gib_particle;
        if (const Rules* rules = world.rules()) {
            const std::string name(e->value("stattemplate"));
            const auto t = formats::resolve_char_template(rules->templates, name.empty() ? "NPCGeneric" : name);
            gib_particle = std::string(formats::vdata_field(t.general, "DeathGibParticle"));
        }
        bursts_.push_back({victim, e->position(), "Thaumaturgy_Bloodboil_Explode_Inner", gib_particle});
        for (const char* name : {"Thaumaturgy_Bloodboil_Explode_Inner", "Thaumaturgy_Bloodboil_Explode_Outer"}) {
            for (const formats::DisciplineTarget& p : world.rules()->discipline_targets) {
                if (formats::iequals(p.internal_name, name)) {
                    cast_spread(world, p, victim);
                    break;
                }
            }
        }
    }
    world.hurt_npc(victim, 1.0e6f, 0, killer, {.certain = true});
    gib_corpse(world, victim);
}

namespace {

// The level a Presence hit weighs by: its effect group's own ("Discipline
// (Presence-Level3)": a supernatural's hit has the group of two levels
// lower), else the power's; 0 for a hit with no effect (shrugged off).
int presence_weight(const DisciplineHit& hit) {
    if (hit.effect.empty()) {
        return 0;
    }
    for (const std::string_view s : {std::string_view(hit.effect), std::string_view(hit.power)}) {
        const auto at = s.find_last_of("12345");
        if (at != std::string_view::npos) {
            return s[at] - '0';
        }
    }
    return 1;
}

} // namespace

void DisciplineHits::sway(World& world, const formats::DisciplineTarget& power, EntityId caster, EntityId id,
                          bool again) {
    const double now = world.time();
    const TargetKind kind = target_kind(world, id);
    const PresenceFoe foe = presence_foe_ ? presence_foe_(id) : PresenceFoe{};
    Sway& s = swayed_[id];
    picks_.rng = &rng_;
    const auto whole = [&](int least, int most) { return std::uniform_int_distribution<int>(least, most)(rng_); };
    LandAs as;
    as.flinch = !again && !s.rolled;
    bool struck = false; // Entranced or put to flight.
    if (now >= s.next_roll && (!s.rolled || foe.fights)) {
        s.rolled = true;
        s.next_roll = now + kPresenceRoll;
        const std::string table = pick_hit(power, kind, whole(0, 100), false, false, false, &picks_);
        const formats::DisciplineBlock* hit = table.empty() ? nullptr : power.hit(table);
        if (hit && !hit->field("AI_Schedule").empty()) {
            as.table = table;
            as.seconds = std::uniform_real_distribution<double>(kTranceLeast, kTranceMost)(rng_);
            as.breaks = struck = true;
        } else if (const Character* c = world.character(id); c && power.level >= 4 && foe.fights && !foe.steady && !kind.supernatural &&
                                                             !kind.boss && kind.strata <= 0 && power.hit("Hit_Human_Afraid")) {
            // One in ten at level 4, three in twenty at 5; twice that for who
            // is alone, and again for who has lost half their health.
            int chance = power.level >= 5 ? 15 : 10;
            chance *= foe.alone ? 2 : 1;
            chance *= c->current("Health") * 2 > c->current("Max_Health") ? 2 : 1; // (Health counts what is lost.)
            if (whole(0, 99) < chance) {
                as.table = "Hit_Human_Afraid";
                as.seconds = kFearLasts;
                struck = true;
            }
        }
        if (struck) {
            s.next_roll = now + as.seconds + kPresenceRest;
        }
    }
    if (!struck) {
        if (!again) {
            as.table = pick_hit(power, kind, 101, false, false, false, &picks_); // Past every chance: the plain hit.
            as.seconds = -1;
        }
        const formats::DisciplineBlock* hit = again ? nullptr : power.hit(as.table);
        const formats::DisciplineBlock* trait = hit ? hit->block("TraitEffect") : nullptr;
        if (now >= s.next_falter && (again ? foe.fights : hit && (trait || !hit->field("Effect").empty()))) {
            s.next_falter = now + std::uniform_real_distribution<double>(5.0, 9.0)(rng_);
            falters_.push_back(id);
        }
    }
    if (struck || !again) {
        land(world, power, caster, id, false, &as);
    }
}

int DisciplineHits::presence_awe(World& world, EntityId id) const {
    const Player* player = world.player();
    const Character* me = player ? player->character() : nullptr;
    if (!presence_beyond || !me || id == player->id() || dead(*me) || me->fx("Fx_Presence") <= 0 || !world.rules()) {
        return 0;
    }
    const int level = std::clamp(me->current("Active_Presence"), 0, 5);
    const Entity* e = world.entity(id);
    const Character* c = world.character(id);
    const formats::StatDef* def = world.rules()->stat("Presence");
    if (level <= 0 || !def || !e || e->removed() || e->hidden() || !c || dead(*c)) {
        return 0;
    }
    const formats::Vec3 at = e->position(), feet = player->feet();
    const float away = std::hypot(at[0] - feet[0], at[1] - feet[1], at[2] - feet[2]);
    if (away >= static_cast<float>(table_at(*def, "Presence_Effect_Radius", static_cast<std::size_t>(level), 0))) {
        return 0;
    }
    const TargetKind kind = target_kind(world, id);
    return kind.boss || kind.strata >= 7 ? 0 : 20 + 10 * (level - 1);
}

void DisciplineHits::update_presence(World& world) {
    const Rules* rules = world.rules();
    Player* player = world.player();
    const formats::StatDef* def = rules ? rules->stat("Presence") : nullptr;
    // Those with Presence about them: the player and any NPC with
    // Fx_Presence up.
    struct Bearer {
        EntityId id = kNoEntity;
        int level = 0;
        const formats::DisciplineTarget* power = nullptr;
        float radius = 0;
        formats::Vec3 at{};
    };
    std::vector<Bearer> bearers;
    const auto bears = [&](EntityId id, const Character* c) {
        if (!c || !c->any_active_discipline() || dead(*c) || c->fx("Fx_Presence") <= 0) {
            return;
        }
        Bearer b;
        b.id = id;
        b.level = std::clamp(c->current("Active_Presence"), 0, 5);
        if (b.level <= 0) {
            return;
        }
        for (const formats::DisciplineTarget& p : rules->discipline_targets) {
            if (formats::iequals(p.discipline, "Presence") && p.level == b.level) {
                b.power = &p;
                break;
            }
        }
        b.radius = def ? static_cast<float>(table_at(*def, "Presence_Effect_Radius", static_cast<std::size_t>(b.level), 0)) : 0.0f;
        b.at = standing(world, id);
        bearers.push_back(b);
    };
    if (rules) {
        if (player) {
            bears(player->id(), player->character());
        }
        for (const EntityId id : world.ids_of<Npc>()) {
            const Entity* e = world.entity(id);
            if (e && !e->removed() && !e->hidden() && (!player || id != player->id())) {
                bears(id, world.character(id));
            }
        }
    }
    const auto unmark = [&](EntityId id) {
        if (Character* c = character_of(world, id)) {
            c->presence_penalty = 0;
            c->presence_benefit = 0;
            c->presence_pace = 1.0f;
        }
    };
    const EntityId me = presence_beyond && player ? player->id() : kNoEntity;
    if (me == kNoEntity || std::ranges::none_of(bearers, [&](const Bearer& b) { return b.id == me; })) {
        swayed_.clear();
    }
    if (bearers.empty()) {
        if (!presence_on_) {
            return;
        }
        // No one on the list: each character's next look takes its Presence
        // hit off and its numbers back to nothing (0x10322bec, 0x101e3ff0).
        // Here at once.
        presence_on_ = false;
        for (std::size_t i = hits_.size(); i-- > 0;) {
            if (hits_[i].aura) {
                unmark(hits_[i].target);
                end(world, i, false);
            }
        }
        for (const EntityId id : presence_marked_) {
            unmark(id);
        }
        presence_marked_.clear();
        presence_next_.clear();
        return;
    }
    presence_on_ = true;
    // The strongest first: whose hit a character in reach of several takes.
    std::stable_sort(bearers.begin(), bearers.end(), [](const Bearer& a, const Bearer& b) { return a.level > b.level; });
    const int bands = def ? std::max(table_at(*def, "Presence_Combat_Ranges", 0, 10), 1) : 10;
    const double now = world.time();
    // Those who look: everyone alive within the farther of the two reaches,
    // and those it has a hold of, to let them go.
    std::set<EntityId> looking;
    const auto reach = [](const Bearer& b) { return std::max(b.radius, b.power ? b.power->range : 0.0f); };
    const auto away = [](const formats::Vec3& a, const formats::Vec3& b) {
        return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
    };
    for (const Bearer& b : bearers) {
        for (const EntityId id : characters_within(world, b.at, reach(b))) {
            looking.insert(id);
        }
        if (player && player->character() && b.id != player->id() && away(player->feet(), b.at) <= reach(b)) {
            looking.insert(player->id());
        }
    }
    looking.insert(presence_marked_.begin(), presence_marked_.end());
    for (const DisciplineHit& h : hits_) {
        if (h.aura) {
            looking.insert(h.target);
        }
    }
    // A friend of the bearer's: their follower, one of their squad or the
    // one they follow; for the numbers also one their kind likes (the
    // relation D_LI, 0x10322e03), which OpenBL knows between an NPC and the
    // player alone.
    const auto friends = [&](EntityId id, EntityId bearer) {
        return friend_of(world, id, bearer) || friend_of(world, bearer, id);
    };
    const auto likes = [&](EntityId id, EntityId bearer) {
        if (!player || (id != player->id() && bearer != player->id())) {
            return false;
        }
        const Entity* npc = world.entity(id == player->id() ? bearer : id);
        return npc && player_disposition(*npc) == Disposition::Like;
    };
    for (const EntityId id : looking) {
        double& next = presence_next_[id];
        if (now < next) {
            continue;
        }
        next = now + std::uniform_real_distribution<double>(0.2, 0.4)(rng_);
        const bool is_player = player && id == player->id();
        const Entity* e = is_player ? nullptr : world.entity(id);
        Character* c = character_of(world, id);
        // (The Gargoyle's UpdatePresenceEffect only clears its marks.)
        if (!c || dead(*c) || (!is_player && (!e || e->removed() || gargoyle_class(e->classname())))) {
            unmark(id); // (Its hit goes with it, in advance().)
            presence_marked_.erase(id);
            continue;
        }
        const formats::Vec3 o = standing(world, id);
        const auto held = std::find_if(hits_.begin(), hits_.end(),
                                       [&](const DisciplineHit& h) { return h.aura && h.target == id; });
        // Its hit stays while the bearer it came from is in reach of it.
        const bool holds = held != hits_.end() && std::any_of(bearers.begin(), bearers.end(), [&](const Bearer& b) {
            // (OpenBL's: one put to flight by it, which has a time, runs on out of reach.)
            return b.id == held->caster && b.power &&
                   (away(o, b.at) <= b.power->range ||
                    (held->until >= 0 && formats::iequals(held->schedule, "SCHED_TROIKA_D_AFRAID")));
        });
        if (held != hits_.end() && !holds) {
            end(world, static_cast<std::size_t>(held - hits_.begin()), false);
        }
        if (!holds) {
            for (const Bearer& b : bearers) {
                if (b.id != id && b.power && away(o, b.at) <= b.power->range && !friends(id, b.id) &&
                    in_sight(world, b.id, id)) {
                    if (b.id == me) {
                        sway(world, *b.power, b.id, id, false);
                    } else {
                        land(world, *b.power, b.id, id, false);
                    }
                    break;
                }
            }
        } else if (held->caster == me && held->schedule.empty()) {
            const auto mine = std::ranges::find_if(bearers, [&](const Bearer& b) { return b.id == me; });
            sway(world, *mine->power, me, id, true);
        }
        c->presence_pace = 1.0f;
        for (const DisciplineHit& h : hits_) {
            if (h.aura && h.target == id && h.caster == me && !is_player) {
                c->presence_pace += 0.1f * static_cast<float>(presence_weight(h));
            }
        }
        // The numbers, strictly within the effect radius: the highest level
        // of an enemy's, the nearest friend's benefit.
        c->presence_penalty = 0;
        c->presence_benefit = 0;
        float deep = 0; // How deep it stands in the radius of an enemy: 1 at the bearer, 0 at its edge (+0xe84).
        bool marked = false;
        for (const Bearer& b : bearers) {
            const float distance = away(o, b.at);
            if (b.id == id || b.radius <= 0 || distance >= b.radius) {
                continue;
            }
            marked = true;
            if (friends(id, b.id) || likes(id, b.id)) {
                // The band it stands in, of the radius' ten: the whole
                // units away over a band's width, at least the first.
                const float band = b.radius / static_cast<float>(bands);
                const int index = std::max(static_cast<int>(std::floor(distance) / band), 1);
                c->presence_benefit = std::max(
                    c->presence_benefit, def ? table_at(*def, "Presence_Combat_Benefit", static_cast<std::size_t>(index), 0) : 0);
            } else {
                c->presence_penalty = std::max(c->presence_penalty, b.level);
                deep = std::max(deep, (b.radius - distance) / b.radius);
            }
        }
        if (marked) {
            presence_marked_.insert(id);
        } else {
            presence_marked_.erase(id);
        }
        // The player's view shakes with it (0x10322f65 to 0x10323088), but
        // not while they are paired with someone: a shake of the screen for
        // a second, and a punch of the view, up or down and to either side.
        if (is_player && deep > 0 && def && !c->paired && player->grabbed_by() == kNoEntity) {
            const float amplitude = number_at(*def, "Presence_Jitter_Scalar") * deep;
            const float speed = number_at(*def, "Presence_Jitter_Speed") * deep;
            World::Shake shake;
            shake.origin = {o[0], o[1], o[2] + 36.0f};
            shake.amplitude = amplitude;
            shake.frequency = speed;
            shake.duration = 1.0f;
            shake.in_air = true;
            world.request_shake(shake);
            std::uniform_real_distribution<float> either(-speed * 0.1f, speed * 0.1f);
            const float pitch = either(rng_);
            world.request_view_kick(pitch, either(rng_));
        }
    }
}

formats::Vec3 DisciplineHits::flight_point(const World& world, const DisciplineFlight& f, double now) {
    formats::Vec3 to = f.from;
    if (const Player* p = world.player(); p && f.target == p->id()) {
        to = p->eye();
    } else if (const Entity* e = world.entity(f.target)) {
        to = e->position();
        to[2] += 48.0f;
    }
    const double span = f.arrives - f.started;
    const float t = span > 0 ? static_cast<float>(std::clamp((now - f.started) / span, 0.0, 1.0)) : 1.0f;
    return {f.from[0] + (to[0] - f.from[0]) * t, f.from[1] + (to[1] - f.from[1]) * t,
            f.from[2] + (to[2] - f.from[2]) * t};
}

void DisciplineHits::advance(World& world) {
    update_presence(world);
    const double now = world.time();
    for (std::size_t i = 0; i < flights_.size();) {
        DisciplineFlight& g = flights_[i];
        // On its way (CDisciplineProjectile, every 0.03 s): its target
        // casting again breaks a syncing one, its Range ends it, and the
        // world or a solid brush entity in its way stops it (its Touch:
        // the world and brush models, triggers aside; characters other than
        // its target and props do not). None of them lands its hit.
        const formats::Vec3 at = flight_point(world, g, std::min(now, g.arrives));
        DisciplineFlight::Broken broken = DisciplineFlight::Broken::No;
        formats::Vec3 where = at;
        if (g.sync >= 0 && cast_count(g.target) != g.sync) {
            broken = DisciplineFlight::Broken::Interrupted;
        } else if (g.out_of_range >= 0 && now >= g.out_of_range) {
            broken = DisciplineFlight::Broken::OutOfRange;
        } else {
            const Trace tr = world.trace(g.last, at, {0, 0, 0}, {0, 0, 0},
                                         contents::Solid | contents::Window | contents::Moveable | contents::SkipProps,
                                         g.caster, g.target);
            if (tr.fraction < 1.0f && !tr.start_solid) {
                broken = DisciplineFlight::Broken::Blocked;
                where = tr.end;
            }
        }
        g.last = at;
        if (broken != DisciplineFlight::Broken::No) {
            g.broken = broken;
            g.at = where;
            broken_.push_back(g);
            flights_.erase(flights_.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        if (now < g.arrives) {
            ++i;
            continue;
        }
        const DisciplineFlight f = g;
        flights_.erase(flights_.begin() + static_cast<std::ptrdiff_t>(i));
        const Character* c = character_of(world, f.target);
        if (c && !dead(*c) && world.rules()) {
            for (const formats::DisciplineTarget& p : world.rules()->discipline_targets) {
                if (formats::iequals(p.internal_name, f.power)) {
                    land(world, p, f.caster, f.target, f.primary);
                    break;
                }
            }
        }
    }
    for (std::size_t i = 0; i < hits_.size();) {
        const Character* c = character_of(world, hits_[i].target);
        const bool gone = !c || dead(*c);
        // A buffer spent ends its hit (OnTakeDamage_Alive ends the power
        // as the damage empties it, 0x103307e9).
        const bool spent = hits_[i].buffer && c && c->current("HealthBuffer") <= 0;
        if (gone || spent || (hits_[i].until >= 0 && now >= hits_[i].until)) {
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

float DisciplineHits::callback(World& world, EntityId target, std::string_view power) {
    const DisciplineHit* h = nullptr;
    for (const DisciplineHit& hit : hits_) {
        if (hit.target == target && formats::iequals(hit.power, power)) {
            h = &hit;
            break;
        }
    }
    if (!h || !world.rules()) {
        return 0; // Over (or never): nothing (the hit's end forgets it).
    }
    const formats::DisciplineBlock* table = nullptr;
    std::string_view discipline;
    for (const formats::DisciplineTarget& p : world.rules()->discipline_targets) {
        if (formats::iequals(p.internal_name, h->power)) {
            table = p.hit(h->table);
            discipline = p.discipline;
            break;
        }
    }
    const formats::DisciplineBlock* on_callback = table ? table->block("OnCallback") : nullptr;
    Character* victim = character_of(world, target);
    if (!on_callback || !victim || dead(*victim)) {
        return 0;
    }
    float damage = 0;
    if (const std::string_view dmg = on_callback->field("Dmg_Health"); !dmg.empty()) {
        // The caster's "Damage N%" on the discipline, as the hit's (OpenBL's:
        // the callback's own scaling was not traced).
        const Character* by = character_of(world, h->caster);
        const float scale = by ? by->effect_percent("Damage", discipline) * 0.01f : 1.0f;
        damage = hurt_by_power(world, target, *victim,
                               std::round(victim->current("Max_Health") * roll_range(dmg, rng_) * scale / 100.0f), h->caster);
    }
    return damage;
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
        if (Character* victim = character_of(world, h.target)) {
            victim->remove_effect(h.effect);
        }
    }
    h.interrupted = interrupted;
    // Its end's cast back (OnEnd's or OnInterrupt's Trigger_Casting).
    if (world.rules()) {
        for (const formats::DisciplineTarget& p : world.rules()->discipline_targets) {
            if (!formats::iequals(p.internal_name, h.power)) {
                continue;
            }
            if (const formats::DisciplineBlock* table = p.hit(h.table)) {
                if (const formats::DisciplineBlock* after = table->block(interrupted ? "OnInterrupt" : "OnEnd")) {
                    // Blood Shield's end: "Health_Buffer" "-1", the buffer gone.
                    if (const std::string_view buffer = after->field("Health_Buffer"); !buffer.empty()) {
                        if (Character* victim = character_of(world, h.target); victim && std::atoi(std::string(buffer).c_str()) < 0) {
                            victim->set("HealthBuffer", 0);
                            victim->health_buffer_block_percent = 0;
                        }
                    }
                    if (const formats::DisciplineBlock* casting = after->block("Trigger_Casting")) {
                        cast_back(world, *casting, h.caster, h.target);
                    }
                }
            }
            break;
        }
    }
    ended_.push_back(std::move(h));
}

} // namespace openbl::sim
