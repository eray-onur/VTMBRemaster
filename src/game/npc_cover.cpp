// NPCs with guns taking cover (docs/scripting/melee.md#taking-cover): the
// hint a gunman looks for (CAI_BaseNPCTroika::FindHintNode, 0x102b7110,
// through the hint manager's 0x102d2980), the test a hint must pass
// (FValidateHintType, 0x10295c20; 0x10296c40) and what it does there (the
// hint schedule choice, 0x102b7690, and the cover schedules:
// SCHED_TROIKA_TAKE_COVER_HINT and the attack, peek and wait ones).

#include "openbl/game/npc_combat.hpp"

#include "openbl/formats/vdata.hpp"
#include "openbl/sim/collision.hpp"
#include "openbl/sim/interesting_place.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/physics.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/sound.hpp"
#include "openbl/sim/world.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace openbl::game {
namespace {

constexpr float kDegrees = 57.29577951308232f;
constexpr float kTurnRate = 360.0f; // Degrees a second, as the rest of the fight.
constexpr std::int32_t kShotMask =
    sim::contents::Solid | sim::contents::Moveable | sim::contents::LightProps;
// OpenBL's: a hint it found no way to (or could not get to in time) waits
// this long before it is tried again; and it snaps to its spot from within
// kSnap of it, else it gives the hint up.
constexpr float kNoWayLock = 10.0f;
constexpr float kSnap = 32.0f;

std::string name_of(const sim::Entity& e) {
    return e.targetname().empty() ? e.classname() : e.targetname();
}

float uniform(std::mt19937& rng, float lo, float hi) {
    return std::uniform_real_distribution<float>(lo, hi)(rng);
}

// The first of `names` the NPC's model has; empty if none.
std::string first_had(sim::World& world, NpcActions& actions, sim::EntityId id, const std::vector<std::string>& names) {
    for (const std::string& name : names) {
        if (actions.has(world, id, name)) {
            return name;
        }
    }
    return {};
}

// The cover's activities by the hint's kind (TASK_PLAY_COVER_INTO, _IDLE,
// _OUTOF, _AIM and the reload's, 0x102a13d0 to 0x102a1510): going back in,
// hidden, coming out, aiming out of it, reloading. The shot's by the names
// the models give it (TASK_RANGE_ATTACK1's translation was not traced).
struct CoverActivities {
    const char* in;
    const char* hidden;
    const char* out;
    const char* aim;
    const char* attack;
    const char* reload;
};

CoverActivities cover_activities(sim::CoverHint::Kind kind, bool lean_left) {
    switch (kind) {
    case sim::CoverHint::Kind::Med:
        return {"ACT_MIDCRUNCH_INTO", "ACT_MIDCRUNCH_IDLE", "ACT_MIDCRUNCH_OUTOF", "ACT_MIDCROUCH",
                "ACT_RANGE_ATTACK_MIDCROUCHED", "ACT_MIDCRUNCH_IDLE"};
    case sim::CoverHint::Kind::Low:
        return {"ACT_CRUNCH_INTO", "ACT_CRUNCH_IDLE", "ACT_CRUNCH_OUTOF", "ACT_CROUCH", "ACT_RANGE_ATTACK_CROUCHED",
                "ACT_CRUNCH_IDLE"};
    case sim::CoverHint::Kind::Corner:
        break;
    }
    if (lean_left) {
        return {"ACT_LEAN_LEFT_OUTOF", "ACT_CORNER_COVER_IDLE", "ACT_LEAN_LEFT_INTO", "ACT_LEAN_LEFT_IDLE",
                "ACT_RANGE_ATTACK_LEANING_LEFT", "ACT_RELOAD_FAST"};
    }
    return {"ACT_LEAN_RIGHT_OUTOF", "ACT_CORNER_COVER_IDLE", "ACT_LEAN_RIGHT_INTO", "ACT_LEAN_RIGHT_IDLE",
            "ACT_RANGE_ATTACK_LEANING_RIGHT", "ACT_RELOAD_FAST"};
}

// Behind furniture (OpenBL's): hidden as low as it is, and up to the half
// crouched aim, which looks over all of it.
CoverActivities furniture_activities(bool low) {
    CoverActivities a = cover_activities(low ? sim::CoverHint::Kind::Low : sim::CoverHint::Kind::Med, false);
    a.aim = "ACT_MIDCROUCH";
    a.attack = "ACT_RANGE_ATTACK_MIDCROUCHED";
    return a;
}

// `names` then `fallback` (the standing ones, when the model has none of the cover's).
std::vector<std::string> then(std::vector<std::string> names, std::initializer_list<std::string> fallback) {
    names.insert(names.end(), fallback.begin(), fallback.end());
    return names;
}

} // namespace

int fake_reload_count(const sim::World& world, std::string_view stat_template, std::mt19937& rng) {
    int lo = 8, hi = 8;
    if (const sim::Rules* rules = world.rules()) {
        const formats::CharTemplate t = formats::resolve_char_template(rules->templates, std::string(stat_template));
        const auto number = [&](std::string_view key, int fallback) {
            const std::string_view v = formats::vdata_field(t.general, key);
            return v.empty() ? fallback : static_cast<int>(std::atof(std::string(v).c_str()));
        };
        lo = number("NpcFakeReloadCountMin", lo);
        hi = number("NpcFakeReloadCountMax", lo);
    }
    return std::uniform_int_distribution<int>(std::min(lo, hi), std::max(lo, hi))(rng);
}

bool NpcCombat::reload_think(sim::World& world, NpcActions& actions, const Foe& foe, sim::EntityId id, Fighter& f,
                             sim::Entity& e, bool sees, float time, float dt, std::mt19937& rng) {
    using Kind = Fighter::Reload::Kind;
    Fighter::Reload& r = f.reload;
    // COND_HEAVY_DAMAGE: a new blow of kHeavyDamage or more.
    bool heavy = false;
    const auto* npc = dynamic_cast<const sim::Npc*>(&e);
    const sim::Character* sheet = world.character(id);
    const float health = sheet ? static_cast<float>(sheet->current("Health")) : 0.0f;
    if (npc && npc->hits() != f.hits_seen) {
        heavy = f.health_seen - health >= kHeavyDamage;
        f.hits_seen = npc->hits();
    }
    f.health_seen = health;
    if (!f.fake_reload_count) {
        f.fake_reload_count = fake_reload_count(world, e.value("stattemplate"), rng); // (NPCInit, 0x1029a556.)
    }

    const auto end = [&] {
        r = {};
        f.reloading = false;
        return false;
    };
    if (r.kind != Kind::None) {
        // Every reload schedule's interrupts: COND_HEAVY_DAMAGE; the real
        // one's at the end (_HIDE_AND_RELOAD2's) also COND_SEE_ENEMY. A
        // real reload cut short is still due.
        if (heavy || (r.seeing_breaks && sees && !r.cover)) {
            log_.push_back(name_of(e) + (r.kind == Kind::Fake ? " stops faking a reload" : " stops reloading"));
            return end();
        }
    } else {
        // The choice (0x102b8620, early in the ranged one, 0x102b7fc0): a
        // gunman whose shots to a fake reload are spent fakes one, the
        // count drawn again (debug_allow_fake_reload is 1); else one fired
        // empty reloads. At a hint cover_think does it.
        if (f.cover.hint != sim::kNoEntity || actions.reacting(id)) {
            return false;
        }
        const bool fake = *f.fake_reload_count <= 0;
        if (!fake && !f.reload_due) {
            return false;
        }
        r.kind = fake ? Kind::Fake : Kind::Real;
        if (fake) {
            f.fake_reload_count = fake_reload_count(world, e.value("stattemplate"), rng);
        }
        // SCHED_TROIKA_HIDE_AND_FAKE_RELOAD1 runs for cover
        // (TASK_FIND_COVER_FROM_ENEMY) and plays it there; with none, its
        // fail schedule plays it where it stands. A real reload runs for
        // cover only when the enemy is in sight (_HIDE_AND_RELOAD1, its
        // fail schedule SCHED_RELOAD, which nothing in sight ends); out of
        // sight, it reloads where it stands (_HIDE_AND_RELOAD2), until it
        // sees them.
        const bool runs = fake || sees;
        if (runs && graph_ && !(rooted_ && rooted_(id))) {
            r.cover = graph_->cover_node(world, id, e.position(), foe.feet(), foe.eye(), kReloadCover);
        }
        r.seeing_breaks = !fake && (!runs || r.cover);
        r.give_up = time + kReloadRun;
        log_.push_back(name_of(e) + (fake ? " fakes a reload" : " reloads") +
                       (r.cover ? " behind cover" : ""));
    }

    if (r.cover) {
        // TASK_RUN_PATH, TASK_WAIT_FOR_MOVEMENT (OpenBL's: given up after
        // kReloadRun, then played where it is).
        const std::string run = actions.has(world, id, "ACT_RUN_" + f.suffix) ? "ACT_RUN_" + f.suffix : "ACT_RUN";
        const std::optional<bool> there =
            npc_walk_to(world, actions, graph(), e, r.walk, *r.cover, run, 16.0f, time, dt);
        if (there && !*there && time < r.give_up) {
            return true;
        }
        r.cover.reset();
    }
    if (r.playing) {
        if (actions.reacting(id)) {
            return true;
        }
        if (r.kind == Kind::Real) {
            // Full once its reload is over (TASK_RELOAD).
            f.magazine = f.magazine_size;
            f.reload_due = false;
        }
        return end();
    }
    // TASK_FACE_ENEMY.
    const formats::Vec3 here = e.position();
    const float yaw = std::atan2(foe.feet()[1] - here[1], foe.feet()[0] - here[0]) * kDegrees;
    if (!npc_turn_to(world, e, yaw, dt)) {
        actions.loop(world, id, "ACT_IDLE", time);
        return true;
    }
    if (r.kind == Kind::Fake) {
        // TASK_PLAY_SEQUENCE ACT_RELOAD_FAST as the gun has it: no sound,
        // nothing put in the gun (OpenBL's: the gun's reload on a model
        // without it).
        const std::string reload = first_had(world, actions, id,
                                             then(gun_activity("ACT_RELOAD_FAST", f.suffix),
                                                  {"ACT_RELOAD_" + f.suffix, "ACT_RELOAD"}));
        if (!reload.empty() && actions.play(world, id, {reload}, time, std::nullopt, false)) {
            r.playing = true;
            return true;
        }
        return end();
    }
    // TASK_RELOAD: the weapon's reload (ACT_RELOAD_<class>: the .38's
    // 3.2 s) with the magazine's reload_npc sound.
    const std::string reload = first_had(world, actions, id, {"ACT_RELOAD_" + f.suffix, "ACT_RELOAD"});
    if (!reload.empty() && actions.play(world, id, {reload}, time, std::nullopt, false)) {
        sim::play_item_sound(world, e.value("additionalequipment"), "reload_npc", id);
        reloaders_.push_back(id);
        f.reloading = true;
        r.playing = true;
        return true;
    }
    f.magazine = f.magazine_size; // (No reload of its own: full at once.)
    f.reload_due = false;
    return end();
}

std::string_view gun_family(std::string_view gun_class) {
    const std::vector<std::string> tables = weapon_tables(gun_class);
    for (const std::string_view family : {"PISTOL", "TWOHANDED"}) {
        if (tables.size() > 1 && tables[1] == family) {
            return family;
        }
    }
    return {};
}

std::vector<std::string> gun_activity(std::string_view activity, std::string_view gun_class) {
    const std::string base(activity);
    std::vector<std::string> out{base + "_" + std::string(gun_class)};
    if (const std::string_view family = gun_family(gun_class); !family.empty()) {
        out.push_back(base + "_" + std::string(family));
    }
    out.push_back(base);
    return out;
}

bool cover_hint_valid(const sim::World& world, sim::EntityId npc, std::uint32_t groups, const formats::Vec3& at,
                      float range, const sim::CoverHint& hint, const formats::Vec3& floor, const formats::Vec3& enemy,
                      const formats::Vec3& enemy_eye, bool current, bool entrenched, bool line) {
    // FValidateHintType: a group in common ("Hint group id %s usable %s").
    if ((hint.group() & groups) == 0 || hint.disabled() || hint.removed()) {
        return false;
    }
    // The cover test. The hint it holds while entrenched holds.
    if (current && entrenched) {
        return true;
    }
    if (range <= 0.0f) {
        return false; // "No active weapon".
    }
    const formats::Vec3 h = hint.position();
    if (std::abs(h[2] - at[2]) > NpcCombat::kCoverHeight) {
        return false; // "Height diff (%d) > %d".
    }
    const float ex = enemy[0] - h[0], ey = enemy[1] - h[1];
    const float distance = std::hypot(ex, ey);
    if (distance < hint.dist_min()) {
        return false; // "Distance (%d) < %d".
    }
    if (!entrenched && (distance > range || distance > hint.dist_max())) {
        return false; // "Distance (%d) > %d or %d": the gun's reach (m_fMaxRange1), the hint's.
    }
    if (!current) {
        // "Projection (%.2f) < 0.2": the ways from the enemy to the NPC and
        // to the hint, each normalized with its rise, alike in the ground plane.
        formats::Vec3 a{at[0] - enemy[0], at[1] - enemy[1], at[2] - enemy[2]};
        formats::Vec3 b{h[0] - enemy[0], h[1] - enemy[1], h[2] - enemy[2]};
        const float la = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
        const float lb = std::sqrt(b[0] * b[0] + b[1] * b[1] + b[2] * b[2]);
        if (la < 1e-6f || lb < 1e-6f || (a[0] * b[0] + a[1] * b[1]) / (la * lb) < NpcCombat::kCoverSide) {
            return false;
        }
    }
    // Its cone: "Enemy outside of good range (%.2f) <= %.2f", "Enemy inside
    // of bad range (%.2f) >= %.2f" (a med or low hint's bad range is 1.1:
    // never).
    const float yaw = hint.yaw() / kDegrees;
    const float facing = (std::cos(yaw) * ex + std::sin(yaw) * ey) / (distance + 1.1920929e-7f);
    const float bad = hint.kind() == sim::CoverHint::Kind::Corner ? sim::CoverHint::kCornerNear : 1.1f;
    if (facing <= hint.facing_dot() || facing >= bad) {
        return false;
    }
    if (line) {
        // "Failed hint LOS": the enemy's eyes seen from the hint at the top
        // of the NPC's hull.
        const formats::Vec3 from{floor[0], floor[1], floor[2] + sim::kNpcHullMaxs[2]};
        const sim::Trace t = world.trace(from, enemy_eye, {0, 0, 0}, {0, 0, 0}, kShotMask, npc);
        if (t.fraction < 1.0f || t.start_solid || t.all_solid) {
            return false;
        }
    }
    return true;
}

// A kick hint (info_node_kick_over) a gunman with allow_kick_hint_use may
// go to (FValidateHintType's kick test, 0x10295ed0): a group in common, not
// disabled; the enemy across the ground within its distances (64 units
// more either way for the hint it holds); in front of it within its angle
// range (its facing_dot); the NPC within 512 units of it (but for the one it
// holds); and the enemy's eyes in sight from it at the top of the NPC's
// hull (0x102968f0, as for cover).
bool kick_hint_valid(const sim::World& world, sim::EntityId npc, std::uint32_t groups, const formats::Vec3& at,
                     const sim::CoverHint& hint, const formats::Vec3& floor, const formats::Vec3& enemy,
                     const formats::Vec3& enemy_eye, bool current) {
    if ((hint.group() & groups) == 0 || hint.disabled() || hint.removed()) {
        return false;
    }
    const formats::Vec3 h = hint.position();
    const float ex = enemy[0] - h[0], ey = enemy[1] - h[1];
    const float distance = std::hypot(ex, ey);
    const float slack = current ? 64.0f : 0.0f;
    if (distance < hint.dist_min() - slack || distance > hint.dist_max() + slack) {
        return false;
    }
    const float yaw = hint.yaw() / kDegrees;
    if ((std::cos(yaw) * ex + std::sin(yaw) * ey) / (distance + 1.2e-7f) <= hint.facing_dot()) {
        return false;
    }
    if (!current && std::hypot(h[0] - at[0], h[1] - at[1], h[2] - at[2]) > 512.0f) {
        return false;
    }
    const formats::Vec3 from{floor[0], floor[1], floor[2] + sim::kNpcHullMaxs[2]};
    const sim::Trace t = world.trace(from, enemy_eye, {0, 0, 0}, {0, 0, 0}, kShotMask, npc);
    return t.fraction >= 1.0f && !t.start_solid && !t.all_solid;
}

formats::Vec3 cover_stand(const sim::CoverHint& hint, const formats::Vec3& floor, bool lean_left) {
    if (hint.kind() != sim::CoverHint::Kind::Corner) {
        return floor;
    }
    const float yaw = (hint.yaw() + (lean_left ? -45.0f : 45.0f)) / kDegrees;
    const float off = 1.4f * sim::kNpcHullMaxs[1];
    return {floor[0] + std::cos(yaw) * off, floor[1] + std::sin(yaw) * off, floor[2]};
}

sim::EntityId NpcCombat::cover_hint(sim::EntityId id) const {
    const auto it = fighters_.find(id);
    return it == fighters_.end() ? sim::kNoEntity : it->second.cover.hint;
}

bool NpcCombat::in_cover(sim::EntityId id) const {
    const auto it = fighters_.find(id);
    return it != fighters_.end() && it->second.cover.hint != sim::kNoEntity && it->second.cover.arrived;
}

bool NpcCombat::out_of_cover(sim::EntityId id) const {
    const auto it = fighters_.find(id);
    if (it == fighters_.end() || !in_cover(id)) {
        return false;
    }
    using Step = Fighter::Cover::Step;
    const Step s = it->second.cover.step;
    return s == Step::Aim || s == Step::Fire || s == Step::In || s == Step::Linger;
}

const formats::Vec3& NpcCombat::hint_floor(const sim::World& world, sim::EntityId id, const sim::CoverHint& hint) {
    if (const auto it = hint_floors_.find(hint.id()); it != hint_floors_.end()) {
        return it->second;
    }
    // The node's place on the ground (CAI_Hint::GetPosition: its node's, for
    // the NPC's hull): straight down from a little over it.
    const formats::Vec3 at = hint.position();
    const sim::Trace down = world.trace({at[0], at[1], at[2] + 8.0f}, {at[0], at[1], at[2] - 64.0f}, {0, 0, 0},
                                        {0, 0, 0}, sim::contents::Solid | sim::contents::Moveable, id);
    formats::Vec3 floor = at;
    if (!down.start_solid && down.fraction < 1.0f) {
        floor = down.end;
    }
    return hint_floors_.emplace(hint.id(), floor).first->second;
}

sim::EntityId NpcCombat::find_cover(sim::World& world, sim::EntityId id, const Fighter& f, const sim::Entity& e,
                                    const formats::Vec3& enemy, float time) {
    if (!hints_) {
        hints_.emplace();
        for (sim::EntityId h = 0; h < world.entity_count(); ++h) {
            if (dynamic_cast<const sim::CoverHint*>(world.entity(h))) {
                hints_->push_back(h);
            }
        }
    }
    const formats::Vec3 at = e.position();
    const std::string_view list = e.value("hint_groups");
    const std::uint32_t groups = list.empty() ? 0xffffffffu : sim::place_groups(list);
    const bool entrenched = e.value("stay_entrenched") == "1";
    // Kick hints too, for one that may (the ranged choice's flag 4 with
    // m_bAllowKickHintUse, 0x102b7cf0 into 0x102b7690).
    const bool kicks = e.value("allow_kick_hint_use") == "1";
    const formats::Vec3 eye{enemy[0], enemy[1], enemy[2] + 64.0f};
    const sim::Rules* rules = world.rules();
    sim::EntityId best = sim::kNoEntity;
    float best_score = 3.4e38f;
    for (const sim::EntityId h : *hints_) {
        const auto* hint = dynamic_cast<const sim::CoverHint*>(world.entity(h));
        if (!hint) {
            continue;
        }
        // Taken by another, or given up a while ago (the hint's lock and
        // next use time).
        if (const auto free = hint_free_at_.find(h); free != hint_free_at_.end() && time < free->second) {
            continue;
        }
        bool taken = false;
        for (const auto& [other, of] : fighters_) {
            taken = taken || (other != id && of.cover.hint == h);
        }
        if (taken) {
            continue;
        }
        const formats::Vec3 p = hint->position();
        const float dx = p[0] - at[0], dy = p[1] - at[1], dz = p[2] - at[2];
        const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (distance >= kCoverSearch) {
            continue;
        }
        const formats::Vec3& floor = hint_floor(world, id, *hint);
        if (hint->kind() == sim::CoverHint::Kind::KickOver
                ? !kicks || !kick_hint_valid(world, id, groups, at, *hint, floor, enemy, eye, false)
                : !cover_hint_valid(world, id, groups, at, f.range, *hint, floor, enemy, eye, false, entrenched, true)) {
            continue;
        }
        // Its distance times its rating's NPC_Cover_Distance_Scalar (3:
        // 2.5; superb, 6: 1). OpenBL takes the least: the original works
        // it out but takes the first hint that passes, going round the
        // hints from the last one any NPC took (0x102d2980).
        const float scalar = rules ? rules->table("NPC_Cover_Distance_Scalar", hint->rating(), 2.5f) : 2.5f;
        const float score = distance * scalar;
        if (score < best_score) {
            best_score = score;
            best = h;
        }
    }
    return best;
}

std::optional<FurnitureSpot> NpcCombat::find_furniture(const sim::World& world, sim::EntityId id, const Fighter& f,
                                                       const sim::Entity& e, const formats::Vec3& enemy,
                                                       const formats::Vec3& eye, float time) const {
    const formats::Vec3 at = e.position();
    std::optional<FurnitureSpot> best;
    float best_distance = kFurnitureReach;
    if (!kFurnitureCover) {
        return best;
    }
    for (const sim::EntityId prop : world.physics().heavy(kFurnitureMass)) {
        const formats::Vec3 x = world.physics().body(prop)->x;
        const float distance = std::hypot(x[0] - at[0], x[1] - at[1]);
        if (distance >= best_distance || std::abs(x[2] - at[2]) > 64.0f + sim::kNpcHullMaxs[2]) {
            continue;
        }
        const float far = std::hypot(enemy[0] - x[0], enemy[1] - x[1]);
        if (far < kFurnitureNear || (f.range > 0 && far > f.range)) {
            continue;
        }
        // On its side of the enemy, as a hint must be.
        const float to_npc = std::max(std::hypot(at[0] - enemy[0], at[1] - enemy[1]), 1.0f);
        if (((x[0] - enemy[0]) * (at[0] - enemy[0]) + (x[1] - enemy[1]) * (at[1] - enemy[1])) / (far * to_npc) < 0.2f) {
            continue;
        }
        // One there at a time, and not one given up a while ago.
        if (const auto free = hint_free_at_.find(prop); free != hint_free_at_.end() && time < free->second) {
            continue;
        }
        if (std::any_of(fighters_.begin(), fighters_.end(),
                        [&](const auto& other) { return other.first != id && other.second.cover.hint == prop; })) {
            continue;
        }
        auto spot = behind_furniture(world, prop, std::atan2(enemy[1] - x[1], enemy[0] - x[0]) * kDegrees,
                                           sim::kNpcHullMaxs[0], id);
        if (!spot || std::abs(spot->feet[2] - at[2]) > 64.0f || !furniture_hides(world, *spot, eye, id)) {
            continue;
        }
        // A shot over it, and a way there that does not lead through it.
        const formats::Vec3 gun{spot->feet[0], spot->feet[1], spot->feet[2] + 56.0f};
        const sim::Trace shot = world.trace(gun, eye, {0, 0, 0}, {0, 0, 0}, kShotMask, id,
                                            world.player() ? world.player()->id() : sim::kNoEntity);
        if (shot.fraction < 1.0f || shot.start_solid) {
            continue;
        }
        if (way_behind(world, *spot, at, sim::kNpcHullMaxs[0])) {
            best = spot;
            best_distance = distance;
        }
    }
    return best;
}

void NpcCombat::leave_cover(sim::World& world, sim::EntityId id, Fighter& f, float lock, float time) {
    if (f.cover.hint != sim::kNoEntity && lock > 0.0f) {
        hint_free_at_[f.cover.hint] = time + lock;
    }
    if (f.cover.hint != sim::kNoEntity) {
        if (const sim::Entity* e = world.entity(id)) {
            log_.push_back(name_of(*e) + " leaves its cover");
        }
    }
    f.cover = {};
    f.aiming = false; // In the open it aims anew before its first shot.
}

bool NpcCombat::cover_think(sim::World& world, NpcActions& actions, const Foe& player, sim::EntityId id,
                            Fighter& f, sim::Entity& e, bool sees, bool knows, bool in_shot, const formats::Vec3& aim,
                            float time, float dt, std::mt19937& rng, std::vector<NpcBlow>& blows) {
    using Cover = Fighter::Cover;
    Cover& c = f.cover;
    const formats::Vec3 at = e.position();
    const bool entrenched = e.value("stay_entrenched") == "1";
    // m_flCanSeekCoverTimer (0x102ad340): seeing the player with none set, it
    // is set 1 to 3 s on; while it cannot see them there is none.
    if (sees) {
        if (f.seek_cover_at < 0) {
            f.seek_cover_at = time + uniform(rng, 1.0f, 3.0f);
        }
    } else {
        f.seek_cover_at = -1;
    }
    // Told to seek none (npc_VLasombra's DisableCover, 0x103893f0; its
    // ShouldSeekCover, 0x103893c0): the hint it has let go for a second.
    if (const std::string_view off = e.value("cover_off_until");
        !off.empty() && world.time() < std::atof(std::string(off).c_str())) {
        if (c.hint != sim::kNoEntity) {
            leave_cover(world, id, f, 1.0f, time);
        }
        return false;
    }
    // The hint it holds, no longer good (COND_HINT_INVALID): given up.
    if (c.hint != sim::kNoEntity && time >= c.next_check) {
        c.next_check = time + 0.1f;
        const auto* hint = dynamic_cast<const sim::CoverHint*>(world.entity(c.hint));
        const std::string_view list = e.value("hint_groups");
        const std::uint32_t groups = list.empty() ? 0xffffffffu : sim::place_groups(list);
        const formats::Vec3 eye{aim[0], aim[1], aim[2] + 64.0f};
        const bool valid =
            c.furniture ? furniture_holds(world, *c.furniture) && furniture_hides(world, *c.furniture, eye, id) &&
                              std::hypot(aim[0] - c.spot[0], aim[1] - c.spot[1]) >= kFurnitureClose
            : hint && (hint->kind() == sim::CoverHint::Kind::KickOver
                         ? c.kicked || kick_hint_valid(world, id, groups, at, *hint, hint_floor(world, id, *hint), aim, eye, true)
                         : cover_hint_valid(world, id, groups, at, f.range, *hint, hint_floor(world, id, *hint), aim, eye,
                                            true, entrenched, false));
        if (!valid) {
            leave_cover(world, id, f, 0.0f, time);
            return false;
        }
    }
    if (c.hint == sim::kNoEntity) {
        // ShouldSeekCover (0x102953e0): the player out of sight, the timer
        // run out, or within its last second unless it has a shot. Then
        // the hint schedule's search (no hint yet, not dodging, no prop to
        // kick), which OpenBL makes every half second.
        const bool seek = !sees || time >= f.seek_cover_at || (time > f.seek_cover_at - 1.0f && !in_shot);
        if (!knows || !seek || time < f.next_cover_look) {
            return false;
        }
        f.next_cover_look = time + kCoverLook;
        const sim::EntityId h = find_cover(world, id, f, e, aim, time);
        const auto* hint = dynamic_cast<const sim::CoverHint*>(world.entity(h));
        if (!hint) {
            // OpenBL's: no hint of the map's; behind loose furniture, if its
            // model can crouch there.
            const auto spot = entrenched ? std::nullopt
                                         : find_furniture(world, id, f, e, aim, {aim[0], aim[1], aim[2] + 64.0f}, time);
            if (!spot || first_had(world, actions, id, gun_activity(furniture_activities(spot->low()).hidden, f.suffix)).empty()) {
                return false;
            }
            c = {};
            c.hint = spot->prop;
            c.furniture = spot;
            c.spot = spot->feet;
            c.give_up = time + kCoverGiveUp;
            c.next_check = time + 0.1f;
            log_.push_back(name_of(e) + " takes cover behind " + std::string(world.entity(spot->prop)->value("model")));
            return true;
        }
        c = {};
        c.hint = h;
        c.give_up = time + kCoverGiveUp;
        c.next_check = time + 0.1f;
        // At a corner it leans out on the side the player is (0x102b7110):
        // the enemy to the left of the hint's facing, it leans left.
        const formats::Vec3 p = hint->position();
        const float yaw = hint->yaw() / kDegrees;
        const float cross = std::cos(yaw) * (aim[1] - p[1]) - std::sin(yaw) * (aim[0] - p[0]);
        c.lean_left = cross >= 0.0f;
        c.spot = cover_stand(*hint, hint_floor(world, id, *hint), c.lean_left);
        log_.push_back(name_of(e) + (hint->kind() == sim::CoverHint::Kind::KickOver ? " goes to kick something over"
                                                                                    : " takes cover"));
    }
    const auto* hint = dynamic_cast<const sim::CoverHint*>(world.entity(c.hint));
    if (!hint && !c.furniture) {
        leave_cover(world, id, f, 0.0f, time);
        return false;
    }
    const bool kick = hint && hint->kind() == sim::CoverHint::Kind::KickOver;
    const CoverActivities acts =
        c.furniture ? furniture_activities(c.furniture->low()) : cover_activities(hint->kind(), c.lean_left);
    const auto hidden = [&] {
        const std::string name = first_had(world, actions, id,
                                           then(gun_activity(acts.hidden, f.suffix), {"ACT_IDLE_" + f.suffix, "ACT_IDLE"}));
        actions.loop(world, id, name.empty() ? "ACT_IDLE" : name, time);
    };
    const auto aiming = [&] {
        const std::string name = first_had(world, actions, id,
                                           then(gun_activity(acts.aim, f.suffix), {"ACT_IDLE_" + f.suffix, "ACT_IDLE"}));
        actions.loop(world, id, name.empty() ? "ACT_IDLE" : name, time);
    };
    // (One activity: play() would play every one of a list it finds, one
    // after another.)
    const auto play = [&](const char* activity) {
        const std::string name = first_had(world, actions, id, gun_activity(activity, f.suffix));
        return !name.empty() && actions.play(world, id, {name}, time, std::nullopt, false);
    };

    // SCHED_TROIKA_TAKE_COVER_HINT: running to the hint (its node:
    // TASK_GET_PATH_TO_HINTNODE; FORCE_RELAXED_ANIMS: ACT_RUN), snapped onto
    // its spot (TASK_SNAP_TO_HINT), facing the player, hidden.
    if (!c.arrived) {
        const formats::Vec3& node = c.furniture ? c.spot : hint_floor(world, id, *hint);
        if (c.furniture && !c.furniture->round.empty()) {
            // Round its corners first.
            const formats::Vec3 corner = c.furniture->round.front();
            const auto at_corner = npc_walk_to(world, actions, graph(), e, c.walk, corner, "ACT_RUN", kCoverReach, time, dt);
            if (!at_corner || time >= c.give_up) {
                leave_cover(world, id, f, kNoWayLock, time);
                return false;
            }
            if (*at_corner) {
                c.furniture->round.erase(c.furniture->round.begin());
                c.walk = {};
            }
            return true;
        }
        const auto there = npc_walk_to(world, actions, graph(), e, c.walk, node, "ACT_RUN", kCoverReach, time, dt);
        if (!there || time >= c.give_up || (*there && std::hypot(node[0] - at[0], node[1] - at[1]) > kSnap)) {
            leave_cover(world, id, f, kNoWayLock, time);
            return false;
        }
        if (!*there) {
            return true;
        }
        e.place(world, c.spot, e.yaw());
        c.arrived = true;
        c.step = Cover::Step::Choose;
        if (!kick) {
            hidden();
            log_.push_back(name_of(e) + " is in cover");
        }
    }

    // SCHED_TROIKA_HINT_KICK_OVER, there: TASK_FACE_HINTNODE (turned the way
    // the hint faces), then TASK_KICK_HINT (0x10f, 0x102a5f86):
    // ACT_KICK_MELEESHARED_ONEHAND, the hint told as it starts (OnNPCKicked:
    // the beach house's table tips over), and the hint let go with 60 s
    // before it is used again (ClearHintNode(60)) once the kick is done.
    if (kick) {
        if (!c.kicked) {
            const float off = std::remainder(hint->yaw() - e.yaw(), 360.0f);
            if (std::abs(off) > 2.0f) {
                e.face(world, e.yaw() + std::clamp(off, -kTurnRate * dt, kTurnRate * dt));
                actions.loop(world, id, "ACT_IDLE", time);
                return true;
            }
            const std::string kicks = first_had(world, actions, id, {"ACT_KICK_MELEESHARED_ONEHAND"});
            if (kicks.empty() || !actions.play(world, id, {kicks}, time, std::nullopt, false)) {
                leave_cover(world, id, f, 60.0f, time); // (No kick of its own: the task fails.)
                return false;
            }
            if (auto* kicked = dynamic_cast<sim::CoverHint*>(world.entity(c.hint))) {
                kicked->kicked(world, id);
            }
            c.kicked = true;
            log_.push_back(name_of(e) + " kicks something over");
            return true;
        }
        if (actions.reacting(id)) {
            return true;
        }
        leave_cover(world, id, f, 60.0f, time);
        return false;
    }

    // There it keeps facing the player (TASK_FACE_ENEMY, TASKS_FACE_ENEMY);
    // out for a shot at a hint, the hint (OpenBL's: the original's
    // TASK_SET_SHOOT_TARGET_OVERRIDE, how it turns there not read).
    const formats::Vec3 here = e.position();
    const sim::ShootAtHint* shot_at = nullptr;
    formats::Vec3 look = aim;
    if (c.plan == Cover::Plan::Hint && (c.step == Cover::Step::Aim || c.step == Cover::Step::Fire)) {
        shot_at = dynamic_cast<const sim::ShootAtHint*>(world.entity(f.shoot_hint));
        if (shot_at) {
            look = shot_at->position();
        }
    }
    const float off = std::remainder(std::atan2(look[1] - here[1], look[0] - here[0]) * kDegrees - e.yaw(), 360.0f);
    if (const float turn = std::clamp(off, -kTurnRate * dt, kTurnRate * dt); turn != 0.0f) {
        e.face(world, e.yaw() + turn);
    }

    // A clear shot (0x102b5de0): no character on the way to its enemy that it
    // does not hate (their relationship like or neutral).
    const auto can_shoot = [&] { return in_shot && !friend_on_line(world, id, e, player); };

    switch (c.step) {
    case Cover::Step::Choose:
        // Its next schedule once it faces them (the take-cover schedule's
        // TASK_FACE_ENEMY ends only then), hidden meanwhile.
        if (std::abs(off) > 15.0f) {
            hidden();
            return true;
        }
        break;
    case Cover::Step::Reload:
        // The reload in cover is over: full (a fake one puts nothing in).
        if (f.reloading) {
            f.magazine = f.magazine_size;
            f.reload_due = false;
            f.reloading = false;
        }
        c.step = Cover::Step::Choose;
        break;
    case Cover::Step::Aim:
        // TASK_PLAY_COVER_AIM, then a wait: up to half a second; the wait
        // out of cover lasts until it sees the player (COND_SEE_ENEMY).
        aiming();
        if (c.until < 0) {
            c.until = time + uniform(rng, 0.0f, 0.5f);
        }
        if (c.plan == Cover::Plan::Wait) {
            if (can_shoot()) {
                c.after_wait = true;
                c.step = Cover::Step::Choose;
                c.until = -1;
                break;
            }
            return true;
        }
        if (time < c.until) {
            return true;
        }
        c.until = -1;
        if (c.plan == Cover::Plan::Peek) {
            // The peek: back in, hidden up to 1 s and up to 4 s more.
            play(acts.in);
            c.step = Cover::Step::Hide;
            c.hide_for = uniform(rng, 0.0f, 1.0f) + uniform(rng, 0.0f, 4.0f);
            return true;
        }
        c.step = Cover::Step::Fire;
        [[fallthrough]];
    case Cover::Step::Fire: {
        // TASK_ANNOUNCE_ATTACK, TASK_RANGE_ATTACK1: the shot, from where it
        // stands; its pause to the next is the gun's.
        const std::string attack =
            first_had(world, actions, id, then(gun_activity(acts.attack, f.suffix), {"ACT_RANGE_ATTACK_" + f.suffix}));
        if (c.plan == Cover::Plan::Hint) {
            // At the hint, whether or not it has a shot at its enemy; a
            // hint that passes no longer ends it (COND_HINT_INVALID).
            if (!shot_at || !shot_at->open_to(e.targetname(), player.feet(), true)) {
                f.shoot_hint = sim::kNoEntity;
                play(acts.in);
                c.step = Cover::Step::Hide;
                c.hide_for = 0.0f;
                c.plan = Cover::Plan::Return;
                return true;
            }
            if (std::abs(off) > 10.0f) {
                aiming();
                return true;
            }
            const formats::Vec3 p = shot_at->position();
            shoot(world, actions, player, id, f, e, {attack}, time, rng, blows, &p);
            log_.push_back(name_of(e) + " fires from cover at " + std::string(shot_at->targetname()));
            c.step = Cover::Step::In;
            return true;
        }
        if (!can_shoot()) {
            c.step = Cover::Step::Choose;
            break;
        }
        shoot(world, actions, player, id, f, e, {attack}, time, rng, blows);
        log_.push_back(name_of(e) + " fires from cover");
        // Against a fighter without a gun it stays out: the attack time and
        // up to 2 s more (..._VS_MELEE_ATK); else back in.
        c.step = c.plan == Cover::Plan::Melee ? Cover::Step::Linger : Cover::Step::In;
        return true;
    }
    case Cover::Step::In:
        // TASK_PLAY_COVER_INTO, TASK_PLAY_COVER_IDLE, TASK_WAIT_ATTACK_TIME1,
        // TASK_WAIT_RANDOM 2.
        play(acts.in);
        c.step = Cover::Step::Hide;
        c.hide_for = uniform(rng, 0.0f, 2.0f);
        c.until = -1;
        return true;
    case Cover::Step::Hide:
        hidden();
        if (c.until < 0) {
            const bool shot =
                c.plan == Cover::Plan::Attack || c.plan == Cover::Plan::Fire || c.plan == Cover::Plan::Hint;
            c.until = (shot ? std::max(time, f.next_attack) : time) + c.hide_for;
        }
        if (time < c.until) {
            return true;
        }
        c.until = -1;
        c.step = Cover::Step::Choose;
        break;
    case Cover::Step::Linger:
        aiming();
        if (c.until < 0) {
            c.until = std::max(time, f.next_attack) + uniform(rng, 0.0f, 2.0f);
        }
        if (time < c.until) {
            return true;
        }
        c.until = -1;
        c.step = Cover::Step::Choose;
        break;
    }

    // The next schedule (0x102b7690, at the hint).
    // Its shots to a fake reload spent: one in cover
    // (SCHED_TROIKA_HIDE_AND_FAKE_RELOAD_COVER, 0x102b8620: ACT_RELOAD_FAST
    // as the hint has it, hidden at a med or low one), with no sound and
    // nothing put in the gun; the count drawn again.
    if (f.fake_reload_count && *f.fake_reload_count <= 0) {
        f.fake_reload_count = fake_reload_count(world, e.value("stattemplate"), rng);
        const std::string reload = first_had(
            world, actions, id, then(gun_activity(acts.reload, f.suffix), {"ACT_RELOAD_" + f.suffix, "ACT_RELOAD"}));
        log_.push_back(name_of(e) + " fakes a reload in cover");
        if (!reload.empty() && actions.play(world, id, {reload}, time, std::nullopt, false)) {
            c.step = Cover::Step::Reload;
            return true;
        }
    }
    // Its gun empty: a reload in cover, the same move with the
    // magazine's sound, full after (OpenBL's: the original's real reload
    // is _HIDE_AND_RELOAD1's, which leaves the hint).
    if (f.reload_due) {
        const std::string reload = first_had(
            world, actions, id, then(gun_activity(acts.reload, f.suffix), {"ACT_RELOAD_" + f.suffix, "ACT_RELOAD"}));
        sim::play_item_sound(world, e.value("additionalequipment"), "reload_npc", id);
        reloaders_.push_back(id);
        f.reloading = true;
        c.step = Cover::Step::Reload;
        log_.push_back(name_of(e) + " reloads in cover");
        if (!reload.empty() && actions.play(world, id, {reload}, time, std::nullopt, false)) {
            return true;
        }
        f.magazine = f.magazine_size; // No reload of its own: full at once.
        f.reload_due = false;
        f.reloading = false;
        c.step = Cover::Step::Choose;
    }
    // A hint to shoot at in place of its enemy, before the rest
    // (SCHED_TROIKA_TAKE_COVER_HINT_SHOOT_AT_HINT, 0x102b78f0: the one it
    // has, or FindShootAtHint's): out, aim up to half a second, the shot at
    // the hint, back in, hidden for the gun's pause and up to 2 s more.
    if (shoot_hint_of(world, player, id, f, e, time, rng)) {
        const bool out = c.after_wait || c.melee_mode; // Out of cover already.
        c.after_wait = false;
        c.melee_mode = false;
        c.plan = Cover::Plan::Hint;
        c.step = Cover::Step::Aim;
        c.until = -1;
        if (!out) {
            play(acts.out);
        }
        return true;
    }
    const bool after_wait = std::exchange(c.after_wait, false);
    if (can_shoot()) {
        c.peeks = std::max(c.peeks - 2, 0);
        if (!(player.player ? player_gun_ : shoots(player.id()))) {
            // A fighter without a gun: out, aiming, then firing from there
            // (_HINT_VS_MELEE, then _VS_MELEE_ATK while out).
            c.plan = Cover::Plan::Melee;
            c.step = Cover::Step::Aim;
            c.until = -1;
            if (!after_wait && !c.melee_mode) {
                play(acts.out);
            }
            c.melee_mode = true;
            return true;
        }
        if (!after_wait && !c.melee_mode) {
            // _HINT_ATTACK: out, aim, fire, back in.
            c.plan = Cover::Plan::Attack;
            c.step = Cover::Step::Aim;
            c.until = -1;
            play(acts.out);
            return true;
        }
        c.melee_mode = false;
        if (std::uniform_int_distribution<int>(0, 99)(rng) < 30) {
            // _PEEK_OUT_RETURN: back in, hidden up to 1 s and up to 4 s more.
            c.plan = Cover::Plan::Return;
            play(acts.in);
            c.step = Cover::Step::Hide;
            c.hide_for = uniform(rng, 0.0f, 1.0f) + uniform(rng, 0.0f, 4.0f);
            c.until = -1;
            return true;
        }
        // _PEEK_OUT_FIRE: out already; aim, fire, back in.
        c.plan = Cover::Plan::Fire;
        c.step = Cover::Step::Aim;
        c.until = -1;
        return true;
    }
    // No shot from there: a peek, four times at most while the player is not
    // out of sight; then it gives the hint up (and no one takes it for a
    // minute), or entrenched waits out of cover until it sees them.
    if (++c.peeks <= kMaxPeeks && sees) {
        c.plan = Cover::Plan::Peek;
        c.step = Cover::Step::Aim;
        c.until = -1;
        play(acts.out);
        log_.push_back(name_of(e) + " peeks out");
        return true;
    }
    c.melee_mode = false;
    if (!entrenched) {
        leave_cover(world, id, f, kCoverLock, time);
        return false;
    }
    c.plan = Cover::Plan::Wait;
    c.step = Cover::Step::Aim;
    c.until = -1;
    play(acts.out);
    return true;
}

} // namespace openbl::game
