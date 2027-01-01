#include "openbl/game/werewolf.hpp"

#include "openbl/anim/animation.hpp"
#include "openbl/formats/error.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/collision.hpp"
#include "openbl/sim/npc.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <utility>

namespace openbl::game {
namespace {

constexpr float kDegrees = 57.29577951308232f;
constexpr std::int32_t kWorld = sim::contents::Solid | sim::contents::Window | sim::contents::Grate |
                                sim::contents::Moveable | sim::contents::MonsterClip;
using HintType = sim::WerewolfHintType;
namespace zone = sim::werewolf_zone;

float yaw_to(const formats::Vec3& from, const formats::Vec3& to) {
    return std::atan2(to[1] - from[1], to[0] - from[0]) * kDegrees;
}

float flat(const formats::Vec3& a, const formats::Vec3& b) {
    return std::hypot(a[0] - b[0], a[1] - b[1]);
}

std::string name_of(const sim::Entity& e) {
    return e.targetname().empty() ? std::string(e.classname()) : std::string(e.targetname());
}

// The werewolf's zone word: every zone's reports (trigger_werewolf_zone).
std::uint32_t zone_word(const sim::World& world) {
    std::uint32_t word = 0;
    for (const sim::EntityId id : world.find_by_class("trigger_werewolf_zone")) {
        if (const auto* z = dynamic_cast<const sim::WerewolfZone*>(world.entity(id))) {
            word |= z->reports();
        }
    }
    return word;
}

// Where the werewolf clears its word (TeleportOut, FINISH_TELEPORT,
// FINISH_SPECIAL_MOVE, FINISH_JUMP, TaskFail): every zone's reports
// (those still touched report again at once).
void clear_zone_word(sim::World& world, std::uint32_t bits = ~0u) {
    for (const sim::EntityId id : world.find_by_class("trigger_werewolf_zone")) {
        if (auto* z = dynamic_cast<sim::WerewolfZone*>(world.entity(id)); z && (z->reports() & bits)) {
            z->clear_reports();
        }
    }
}

sim::WerewolfHint* hint_of(sim::World& world, sim::EntityId id) {
    return dynamic_cast<sim::WerewolfHint*>(world.entity(id));
}
const sim::WerewolfHint* hint_of(const sim::World& world, sim::EntityId id) {
    return dynamic_cast<const sim::WerewolfHint*>(world.entity(id));
}

const sim::WerewolfHint* hint_named(const sim::World& world, std::string_view name) {
    for (const sim::EntityId id : world.find(name)) {
        if (const auto* h = hint_of(world, id); h && !h->removed()) {
            return h;
        }
    }
    return nullptr;
}

// The floor under a hint or its end (InitializeHintData, 0x103d7710): its
// small hull let down from 60 over the point, 1000 at most; else the point
// itself. (OpenBL's: where that starts in something, a closed door, a line.)
formats::Vec3 ground_point(const sim::World& world, sim::EntityId id, const formats::Vec3& p) {
    const formats::Vec3 down{p[0], p[1], p[2] - 940.0f};
    sim::Trace t = world.trace({p[0], p[1], p[2] + 60.0f}, down, sim::kWerewolfSmallHullMins,
                               sim::kWerewolfSmallHullMaxs, kWorld, id);
    if (t.start_solid) {
        t = world.trace({p[0], p[1], p[2] + 8.0f}, down, {0, 0, 0}, {0, 0, 0}, kWorld, id);
    }
    return !t.start_solid && t.fraction < 1.0f ? t.end : p;
}

// What a hint's target_name names: the hint it opens (GetForwardHintForHint)
// or the point_target it leads to.
const sim::Entity* target_entity(const sim::World& world, const sim::WerewolfHint& h) {
    const std::string_view name = h.target_name();
    if (name.empty()) {
        return nullptr;
    }
    for (const sim::EntityId id : world.find(name)) {
        const sim::Entity* e = world.entity(id);
        if (e && !e->removed()) {
            return e;
        }
    }
    return nullptr;
}

// Where a hint leads (GetHintEndEntity, 0x103d6390): its target, or that
// one's own if it has one (a smash opens a squeeze, which leads to its
// endpoint).
const sim::Entity* end_entity(const sim::World& world, const sim::WerewolfHint& h) {
    const sim::Entity* e = target_entity(world, h);
    const auto* next = dynamic_cast<const sim::WerewolfHint*>(e);
    const sim::Entity* after = next ? target_entity(world, *next) : nullptr;
    return after ? after : e;
}

int door_state(const sim::Entity& e) {
    return std::atoi(std::string(e.value("door_state")).c_str());
}

// A telescope door's centre now (its brush's box, moved as it is).
std::optional<formats::Vec3> panel_centre(const sim::World& world, std::string_view name) {
    for (const sim::EntityId id : world.find(name)) {
        const sim::Entity* e = world.entity(id);
        const std::string_view model = e ? e->value("model") : std::string_view();
        if (model.size() < 2 || model[0] != '*') {
            continue;
        }
        const auto index = static_cast<std::size_t>(std::strtoul(std::string(model.substr(1)).c_str(), nullptr, 10));
        if (index >= world.bsp().models.size()) {
            continue;
        }
        const auto& m = world.bsp().models[index];
        const formats::Vec3 at = e->position();
        return formats::Vec3{(m.mins[0] + m.maxs[0]) * 0.5f + at[0], (m.mins[1] + m.maxs[1]) * 0.5f + at[1],
                             (m.mins[2] + m.maxs[2]) * 0.5f + at[2]};
    }
    return std::nullopt;
}

// How high its Bip01 is as it stands (about the middle of its hull).
constexpr float kBodyHeight = 55.0f;

} // namespace

void Werewolf::reset(std::string_view map) {
    reset(NavGraph::load(files_, map, kHull));
}

void Werewolf::reset(std::optional<NavGraph> graph) {
    graph_ = std::move(graph);
    wolves_.clear();
    log_.clear();
    groups_done_ = false;
}

bool Werewolf::driving(sim::EntityId id) const {
    const auto it = wolves_.find(id);
    return it != wolves_.end() && it->second.doing != Doing::None;
}

bool Werewolf::fighting_anyone() const {
    return std::any_of(wolves_.begin(), wolves_.end(), [](const auto& w) {
        return w.second.doing != Doing::None && w.second.doing != Doing::Finale && w.second.doing != Doing::Dead;
    });
}

sim::EntityId Werewolf::event_hint(sim::EntityId id) const {
    const auto it = wolves_.find(id);
    if (it == wolves_.end()) {
        return sim::kNoEntity;
    }
    return it->second.move_hint != sim::kNoEntity ? it->second.move_hint : it->second.break_hint;
}

sim::EntityId Werewolf::move_hint(sim::EntityId id) const {
    const auto it = wolves_.find(id);
    return it == wolves_.end() ? sim::kNoEntity : it->second.move_hint;
}

void Werewolf::say(const sim::Entity& e, std::string_view what) {
    log_.push_back(name_of(e) + " " + std::string(what));
}

bool Werewolf::doors_open_enough(const sim::World& world, int state) {
    if (state == 2) {
        return true;
    }
    if (state != 1 && state != 3) {
        return false;
    }
    // Moving: the panels' centres (looked up by the names rotdoor1 and
    // rotdoor2, hard-coded, 0x103cade0) by the octagonal estimate (the
    // largest difference and a quarter of the other two).
    const auto a = panel_centre(world, "rotdoor1"), b = panel_centre(world, "rotdoor2");
    if (!a || !b) {
        return false;
    }
    float d[3] = {std::abs((*a)[0] - (*b)[0]), std::abs((*a)[1] - (*b)[1]), std::abs((*a)[2] - (*b)[2])};
    std::sort(d, d + 3);
    return d[2] + 0.25f * (d[0] + d[1]) > 135.0f;
}

std::string Werewolf::event_sound(const sim::World& world, sim::EntityId id, std::mt19937& rng) const {
    const auto it = wolves_.find(id);
    if (it == wolves_.end()) {
        return {};
    }
    const std::string& a = it->second.activity;
    const auto pick = [&](std::initializer_list<const char*> names) {
        const auto* list = names.begin();
        const std::size_t n = names.size();
        return std::string("character/monster/werewolf/") +
               list[std::uniform_int_distribution<std::size_t>(0, n - 1)(rng)] + ".wav";
    };
    (void)world;
    // 0x103d8df0: by the activity it plays.
    if (a == "ACT_LEAP" || a == "ACT_ROOF_EGRESS") {
        return pick({"exert_heavy_1", "exert_heavy_2", "exert_heavy_3"});
    }
    if (a == "ACT_LAND" || a == "ACT_PLATFORM_JUMPDOWN" || a == "ACT_PLATFORM_JUMPUP") {
        return pick({"jump_landing_1"});
    }
    if (a == "ACT_ROAR_LONG") {
        return pick({"roar_long_1"});
    }
    if (a == "ACT_ROOF_JUMP_DOWN") {
        return pick({"skylight_smash_1", "skylight_smash_2"});
    }
    if (a == "ACT_PATIO_LEAP") {
        return pick({"patio_leap"});
    }
    if (a == "ACT_FENCE_LEAP") {
        return pick({"fence_leap_1", "fence_leap_2"});
    }
    if (a.find("_QUICK") != std::string::npos && a.find("SQUEEZETHROUGH") != std::string::npos) {
        return pick({"squeezethough_front_quick_1", "squeezethough_front_quick_2"});
    }
    if (a.find("SQUEEZETHROUGH") != std::string::npos) {
        return pick({"squeezethough_front_slow_1", "squeezethough_front_slow_2"});
    }
    if (a.starts_with("ACT_SMASH_DOOR") || a == "ACT_DEATH_INTO" || a == "ACT_DEATH_OUTOF") {
        return pick({"smash_door_1", "smash_door_2"});
    }
    if (a == "ACT_DEATH_FINALE") {
        return pick({"death_finale"});
    }
    if (a == "ACT_SNIFFING") {
        return pick({"air_sniff_1"});
    }
    if (a == "ACT_MELEE_ATTACK" || a == "ACT_STEPBACK" || a == "ACT_DESTROY_STAIRS" || a == "ACT_DEATH_ATTACK" ||
        a == "ACT_MELEE_ATTACK_WEREWOLF") {
        // The Exert_Heavy or the Pain voice, at random.
        return std::uniform_int_distribution<int>(0, 1)(rng) == 0
                   ? pick({"exert_heavy_1", "exert_heavy_2", "exert_heavy_3"})
                   : pick({"pain_1", "pain_2", "pain_3"});
    }
    return {};
}

const MeleeAttack* Werewolf::pick_attack(const sim::World& world, sim::EntityId id, const Wolf& w, const sim::Entity& e,
                                         const formats::Vec3& target, std::mt19937& rng) {
    // The troika melee's choice (ChooseMeleeAttackSequence, 0x10347180; as
    // game::NpcCombat makes it): of its attacks, those made from this
    // distance (origin to the victim's middle, over the ground), whose own
    // movement nothing but the victim stops, and whose swing passes through
    // where the victim stands; one by their weights.
    // First the weapon's condition (0x103ea7e0): it faces them, within about
    // 45 degrees, they are open to attack (not knocked back a moment ago),
    // and nothing solid stands between the two's middles
    // (COND_ENEMY_BLOCKED, 0x103472f2).
    const formats::Vec3 at = e.position();
    const float distance = flat(at, target);
    const float dz = target[2] - at[2];
    const float yaw = yaw_to(at, target) / kDegrees;
    const sim::NpcHull hull = sim::npc_hull(e);
    if (!player_open_ || std::cos(yaw - e.yaw() / kDegrees) <= 0.7f) {
        return nullptr;
    }
    const sim::Trace line = world.trace({at[0], at[1], at[2] + (hull.mins[2] + hull.maxs[2]) * 0.5f}, target,
                                        {0, 0, 0}, {0, 0, 0}, kWorld, id);
    if (line.start_solid || line.fraction < 1.0f) {
        return nullptr;
    }
    std::vector<const MeleeAttack*> fit;
    int total = 0;
    for (const MeleeAttack& a : w.moves.ground()) {
        if (distance < a.range[0] || distance > a.range[1]) {
            continue;
        }
        const float way = std::min(a.travel, std::max(distance - 29.0f, 0.0f));
        if (way > 8.0f) {
            const formats::Vec3 from{at[0], at[1], at[2] + 2.0f};
            const formats::Vec3 to{from[0] + std::cos(yaw) * way, from[1] + std::sin(yaw) * way, from[2]};
            const sim::Trace t = world.trace(from, to, hull.mins, hull.maxs, kWorld, id);
            if (t.start_solid || (1.0f - t.fraction) * way > 8.0f) {
                continue;
            }
        }
        bool swept = a.sweep.empty();
        for (const auto& box : a.sweep) {
            if (box[0] < distance + 16.0f && box[3] > distance - 16.0f && box[1] < 16.0f && box[4] > -16.0f &&
                box[2] < dz + 72.0f && box[5] > dz) {
                swept = true;
                break;
            }
        }
        if (swept) {
            fit.push_back(&a);
            total += std::max(a.weight, 0);
        }
    }
    if (fit.empty()) {
        return nullptr;
    }
    if (fit.size() == 1 || total < 1) {
        return fit[std::uniform_int_distribution<std::size_t>(0, fit.size() - 1)(rng)];
    }
    int r = std::uniform_int_distribution<int>(0, total - 1)(rng);
    for (const MeleeAttack* a : fit) {
        r -= std::max(a->weight, 0);
        if (r < 0) {
            return a;
        }
    }
    return fit.back();
}

void Werewolf::read_moves(Wolf& w, const sim::Entity& e) {
    if (!w.moves_read) {
        w.moves = MeleeMoves::load(files_, formats::normalize_game_path(e.value("model")), "WEREWOLF",
                                   {"ACT_STEPBACK", "ACT_DEATH_ATTACK", "ACT_DEATH_OUTOF"});
        w.moves_read = true;
    }
}

void Werewolf::begin_finale(sim::World& world, NpcActions& actions, sim::EntityId id, Wolf& w, float time) {
    // TASK_VWEREWOLF_DEATH_FINALE (StartTask 0x103cda62): death_finale, not
    // solid, OnBeginCrushAnimation (the activator its enemy).
    sim::Entity* e = world.entity(id);
    const sim::Player* p = world.player();
    w.fighter.stop();
    w.walk = {};
    w.move = {};
    w.move_hint = w.break_hint = sim::kNoEntity;
    w.doing = Doing::Finale;
    w.activity = "ACT_DEATH_FINALE";
    const auto info = actions.sequence(world, id, "ACT_DEATH_FINALE");
    actions.play(world, id, {"ACT_DEATH_FINALE"}, time, std::nullopt, false);
    w.finale_end = time + (info ? info->duration : 6.4f);
    if (e) {
        e->set_value("small_hull", "0");
        tell_death(world, *e, "OnBeginCrushAnimation", p ? p->id() : sim::kNoEntity);
        say(*e, "dies (death_finale)");
    }
}

void Werewolf::tell_death(sim::World& world, sim::Entity& e, std::string_view output, sim::EntityId activator) {
    // What the map does to the doors and their lever belongs to the crush:
    // it slows and stops them on the body, and the Unofficial Patch then
    // takes the doors away and puts a block where they were. Dead by other
    // means (OpenBL's), it leaves them as they are, and the lever works on.
    if (e.value("crushed") == "1") {
        e.fire_output(world, output, activator);
        return;
    }
    e.fire_output(world, output, activator, {}, [&world](std::string_view target) {
        for (const sim::EntityId id : world.find_by_name(target)) {
            const sim::Entity* t = world.entity(id);
            if (t && (formats::iequals(t->classname(), "func_movelinear") || formats::iequals(t->classname(), "prop_switch") ||
                      formats::iequals(t->classname(), "prop_dynamic"))) {
                return false;
            }
        }
        return true;
    });
}

std::optional<Werewolf::Stand> Werewolf::stand_at(const formats::MdlFile& file, std::size_t sequence, float cycle,
                                                  const formats::Vec3& feet, float yaw) {
    std::size_t root = 0;
    while (root < file.bones.size() && !formats::iequals(file.bones[root].name, "Bip01")) {
        ++root;
    }
    if (root == file.bones.size() || sequence >= file.sequences.size()) {
        return std::nullopt;
    }
    std::vector<formats::MdlMatrix> pose;
    try {
        const std::vector<float> params(file.pose_parameters.size(), 0.0f);
        pose = formats::mdl_world_transforms(file.bones, anim::sample_sequence(file, sequence, cycle, params));
    } catch (const formats::FormatError&) {
        return std::nullopt;
    }
    // Where the model's origin, and the way its bind pose faces (-y), are
    // with the bone where it is now: through the bone's bind pose and back.
    const auto& in = file.bones[root].pose_to_bone;
    const formats::MdlMatrix& out = pose[root];
    float at[3]{}, ahead[3]{};
    for (std::size_t i = 0; i < 3; ++i) {
        at[i] = out[i][3];
        for (std::size_t k = 0; k < 3; ++k) {
            at[i] += out[i][k] * in[k][3];
            ahead[i] -= out[i][k] * in[k][1];
        }
    }
    const float c = std::cos(yaw / kDegrees), s = std::sin(yaw / kDegrees);
    const auto place = [&](float x, float y, float z) -> formats::Vec3 {
        return {feet[0] + c * x - s * y, feet[1] + s * x + c * y, feet[2] + z};
    };
    return Stand{place(at[0], at[1], at[2]), yaw + std::atan2(ahead[1], ahead[0]) * kDegrees,
                 place(out[0][3], out[1][3], out[2][3])};
}

std::optional<float> Werewolf::play_move(const Scene& s, Wolf& w, const std::string& activity) {
    sim::Entity* e = s.world.entity(s.id);
    const auto found = e ? s.actions.find_sequence(s.world, s.id, activity) : std::nullopt;
    if (!found) {
        return std::nullopt;
    }
    s.actions.play(s.world, s.id, {activity}, s.time, std::nullopt, false);
    w.activity = activity;
    w.move = *found;
    w.move_start = s.time;
    w.until = s.time + found->duration;
    // Its blows, if it has any: whatever it plays strikes by its hit records.
    read_moves(w, *e);
    w.fighter.stop();
    if (const auto blows = w.moves.of_activity(activity); !blows.empty()) {
        w.fighter.start(*blows.front(), s.time);
    }
    return found->duration;
}

std::optional<Werewolf::Stand> Werewolf::body_now(const sim::World& world, sim::EntityId id, const Wolf& w,
                                                  float time) const {
    const sim::Entity* e = world.entity(id);
    if (!e || !w.move.file || w.move.duration <= 0.0f) {
        return std::nullopt;
    }
    return stand_at(*w.move.file, w.move.index, std::clamp((time - w.move_start) / w.move.duration, 0.0f, 1.0f),
                    e->position(), e->yaw());
}

void Werewolf::snap(const Scene& s, Wolf& w) {
    // SnapToAnimationPoint (0x103d9f90): it stands where the move left its
    // body, facing as that does (none of its hints' moves has root motion),
    // on its small hull.
    sim::Entity* e = s.world.entity(s.id);
    const auto stand = body_now(s.world, s.id, w, w.move_start + w.move.duration);
    w.move = {};
    w.body.reset();
    w.fighter.stop();
    if (!e || !stand) {
        return;
    }
    e->set_value("small_hull", "1");
    // On the floor there: some end a little in or over it.
    formats::Vec3 to = stand->feet;
    const sim::Trace t = s.world.trace({to[0], to[1], to[2] + 18.0f}, {to[0], to[1], to[2] - 64.0f},
                                       sim::kWerewolfSmallHullMins, sim::kWerewolfSmallHullMaxs, kWorld, s.id);
    if (!t.start_solid && t.fraction < 1.0f) {
        to = t.end;
    }
    e->place(s.world, to, stand->yaw);
}

void Werewolf::run_over(sim::World& world, sim::EntityId id, Wolf& w, const sim::Player& player, float time,
                        std::vector<NpcBlow>& blows) {
    // Its small hull, a quarter larger, at its Bip01, meeting the player as
    // it moves: 20 points once a second, and they are knocked the way they
    // stand from it. (The original has them play that at every think they
    // still touch, which begins it again and again: here with each hurt.)
    const sim::Entity* e = world.entity(id);
    if (!e || player.dead()) {
        w.body.reset();
        return;
    }
    const auto stand = body_now(world, id, w, time);
    const formats::Vec3 at = stand ? stand->bone
                                   : formats::Vec3{e->position()[0], e->position()[1], e->position()[2] + kBodyHeight};
    const auto before = std::exchange(w.body, at);
    if (!before || *before == at || time < w.ran_over + 1.0f) {
        return;
    }
    const formats::Vec3 feet = player.feet();
    for (std::size_t i = 0; i < 3; ++i) {
        if (at[i] + sim::kWerewolfSmallHullMins[i] * kFakeHull > feet[i] + player.maxs()[i] ||
            at[i] + sim::kWerewolfSmallHullMaxs[i] * kFakeHull < feet[i] + player.mins()[i]) {
            return;
        }
    }
    w.ran_over = time;
    // The way they are knocked against their facing (0x10344dd0).
    const float off = std::remainder(player.facing() - yaw_to(e->position(), feet), 360.0f);
    NpcBlow blow;
    blow.attacker = id;
    blow.points = kRunOver;
    blow.knockback = off > 45.0f && off <= 135.0f     ? "ACT_KNOCKBACK_BIGUPPERCUTRIGHT"
                     : off < -44.0f && off >= -135.0f ? "ACT_KNOCKBACK_BIGUPPERCUTLEFT"
                                                      : "ACT_KNOCKBACK_BIGUPPERCUT";
    blows.push_back(std::move(blow));
    say(*e, "runs into the player");
}

bool Werewolf::check_stuck(const Scene& s, Wolf& w, bool may_leave) {
    // Its hull or, on its small one, that one clear where it stands: nothing.
    // Else from its middle, then from its eyes, its small hull let down to
    // where it stands: the first that starts clear puts it there. (The
    // original's traces take in the characters, OpenBL's do not.)
    sim::Entity* e = s.world.entity(s.id);
    if (!e) {
        return false;
    }
    const formats::Vec3 at = e->position();
    const auto solid = [&](const formats::Vec3& mins, const formats::Vec3& maxs, float up) {
        const formats::Vec3 p{at[0], at[1], at[2] + up};
        return s.world.trace(p, p, mins, maxs, kWorld, s.id).start_solid;
    };
    if (!solid(sim::kWerewolfHullMins, sim::kWerewolfHullMaxs, 2.0f)) {
        return false;
    }
    if (!solid(sim::kWerewolfSmallHullMins, sim::kWerewolfSmallHullMaxs, 2.0f)) {
        e->set_value("small_hull", "1");
        return false;
    }
    const formats::Vec3 eye = sim::npc_eye(s.world, *e);
    for (const formats::Vec3& from :
         {formats::Vec3{at[0], at[1], at[2] + sim::kWerewolfHullMaxs[2] * 0.5f}, eye}) {
        const sim::Trace t =
            s.world.trace(from, at, sim::kWerewolfSmallHullMins, sim::kWerewolfSmallHullMaxs, kWorld, s.id);
        if (!t.start_solid) {
            e->set_value("small_hull", "1");
            e->place(s.world, t.end, e->yaw());
            say(*e, "was stuck, and is out");
            return false;
        }
    }
    if (may_leave && w.can_teleport) {
        say(*e, "is stuck, and leaves");
        teleport_out(s, w);
        return true;
    }
    return false;
}

formats::Vec3 Werewolf::enemy_at(const Scene& s, sim::EntityId break_hint) {
    // The player, or, on breakable stairs, those stairs' hint (0x103d9c90).
    const sim::WerewolfHint* h = hint_of(s.world, break_hint);
    return h && (s.zones & zone::PlayerOnBreakable) ? ground_point(s.world, s.id, h->position()) : s.player.feet();
}

float Werewolf::hint_yaw(const sim::World& world, const sim::WerewolfHint& h) {
    const sim::Entity* end = end_entity(world, h);
    const HintType t = h.type();
    if (!end || t == HintType::BreakZone || t == HintType::DeathSequence) {
        float p = 0, y = 0, r = 0;
        std::sscanf(std::string(h.value("angles")).c_str(), "%f %f %f", &p, &y, &r);
        return y;
    }
    const bool left = t == HintType::SmashDoorLeft || t == HintType::SqueezeLeft;
    const bool right = t == HintType::SmashDoorRight || t == HintType::SqueezeRight;
    const sim::WerewolfHint* from = &h;
    if (left || right || t == HintType::PatioLeap) {
        const auto& all = world.find_by_class("info_node_werewolf_hint");
        for (auto it = all.rbegin(); it != all.rend(); ++it) {
            const auto* front = hint_of(world, *it);
            if (front && front->type() == HintType::SqueezeFront && end_entity(world, *front) == end) {
                from = front;
                break;
            }
        }
    }
    return yaw_to(from->position(), end->position()) + (left ? 90.0f : right ? -90.0f : 0.0f);
}

bool Werewolf::has_path(const sim::World& world, sim::EntityId id, const formats::Vec3& from,
                        const formats::Vec3& to) const {
    // CNPC_VWerewolf::HasPath (0x103d0db0), CAI_Pathfinder's (0x102fdcc0): a
    // node near each end that it can walk to, and links from one to the
    // other; a straight line between the two is not asked. Asked of many
    // hints in one think, so each way is looked for once while nothing moves.
    if (!graph_) {
        return NavGraph::clear(world, id, from, to); // (No graph: OpenBL's.)
    }
    const sim::Entity* e = world.entity(id);
    const float wide = e ? sim::npc_hull(*e).maxs[0] : 0.0f;
    if (wide != ways_.wide) {
        ways_ = {};
        ways_.wide = wide;
    }
    const auto [it, added] = ways_.known.try_emplace({from, to});
    if (added) {
        it->second = graph_->reaches(world, id, from, to, ways_.near);
    }
    return it->second;
}

void Werewolf::use_lately(Wolf& w, sim::EntityId hint, float until, float time) {
    // One on the list already stays as it is (0x103cd4da, 0x103cd7bc).
    float& at = w.lately[hint];
    if (at <= time) {
        at = until;
    }
}

bool Werewolf::imperative_move(const Scene& s, const sim::WerewolfHint& h) const {
    // IsImperativeMoveHint (0x103d2070): the level's hard-coded routes, asked
    // of each hint as a search comes to it.
    const sim::Entity* e = s.world.entity(s.id);
    if (!e || !h.enabled()) {
        return false;
    }
    const std::string_view name = h.targetname();
    const auto is = [&](std::string_view n, HintType type) { return h.type() == type && formats::iequals(name, n); };
    const auto reached = [&] { return has_path(s.world, s.id, e->position(), ground_point(s.world, s.id, h.position())); };
    const bool open = doors_open_enough(s.world, s.doors);
    // 1. On the platform, the player not: out through the doors to a player
    // outside if they are open enough, else down off it.
    if ((s.zones & zone::WolfOnPlatform) && !(s.zones & zone::PlayerOnPlatform)) {
        if ((s.zones & zone::PlayerOutside) && open) {
            if (h.type() == HintType::ObsDoorSqueeze) {
                return true;
            }
        } else if (h.type() == HintType::JumpDown) {
            return true;
        }
    }
    // 2. The player in the bathroom: through its wall or door.
    if ((s.zones & zone::PlayerInBathroom) &&
        (is("wall_b_1_breakthrough_r", HintType::SmashDoorRight) ||
         is("wall_b_1_breakthrough_f", HintType::SmashDoorFront) ||
         is("wall_b_1_breakthrough_l", HintType::SmashDoorLeft) || is("wall_b_1_squeeze_right", HintType::SqueezeRight) ||
         is("wall_b_1_squeeze_front", HintType::SqueezeFront) || is("wall_b_1_squeeze_left", HintType::SqueezeLeft) ||
         is("door_b_5_breakthrough", HintType::SmashDoorFront) || is("door_b_5_squeeze_front", HintType::SqueezeFront)) &&
        reached()) {
        return true;
    }
    // 3. The player in the station: through its door.
    if ((s.zones & zone::PlayerInStation) &&
        (is("tramdoor_b_1_breakthrough_f", HintType::SmashDoorFront) ||
         is("tramdoor_b_1_squeeze_front", HintType::SqueezeFront) ||
         is("tramdoor_a_1_squeeze_right", HintType::SqueezeRight) ||
         is("tramdoor_a_1_squeeze_front", HintType::SqueezeFront) ||
         is("tramdoor_a_1_squeeze_left", HintType::SqueezeLeft)) &&
        reached()) {
        return true;
    }
    // 4. The player on the platform, it not: up onto it; with the doors open
    // enough, to the death hint, or a jump onto the platform; with them
    // shut, the archways round to it.
    if ((s.zones & zone::PlayerOnPlatform) && !(s.zones & zone::WolfOnPlatform)) {
        const bool way =
            h.type() == HintType::JumpUp ||
            (open ? h.type() == HintType::DeathSequence || is("jump_to_platform_hint_1", HintType::JumpToEndpoint) ||
                        is("jump_to_platform_hint_2", HintType::JumpToEndpoint)
                  : is("archway_a_5_squeeze_front", HintType::SqueezeFront) ||
                        is("archway_b_6_squeeze_front", HintType::SqueezeFront));
        return way && reached();
    }
    return false;
}

bool Werewolf::imperative_random(const Scene& s, const sim::WerewolfHint& h) const {
    // IsImperativeRandomMoveHint (0x103d2810): out by the roof, the player
    // far off and not looking where it comes out.
    const sim::Entity* e = s.world.entity(s.id);
    if (e && h.enabled() && h.type() == HintType::RoofEgress &&
        flat(e->position(), s.player.feet()) > kPursuitDistance) {
        const sim::Entity* end = end_entity(s.world, h);
        if (end && !player_sees(s.world, s.player, end->position(), true) &&
            has_path(s.world, s.id, e->position(), ground_point(s.world, s.id, h.position()))) {
            return true;
        }
    }
    return imperative_move(s, h);
}

bool Werewolf::imperative_teleport(const Scene& s, const sim::WerewolfHint& h) const {
    // IsImperativeTeleportHint (0x103d3360): the anti-cheese for a player
    // hiding where it cannot path.
    if (!h.enabled()) {
        return false;
    }
    const std::string_view name = h.targetname();
    const auto is = [&](std::string_view n, HintType type) { return h.type() == type && formats::iequals(name, n); };
    if ((s.zones & zone::PlayerInBathroom) && (is("cheater_outside_hint_2", HintType::FilthyCheater) ||
                                               is("shard_hint_3", HintType::RoofJumpDown))) {
        return true;
    }
    if ((s.zones & zone::PlayerInStation) && is("cheater_outside_hint_3", HintType::FilthyCheater)) {
        return true;
    }
    if (!(s.zones & zone::PlayerOnPlatform)) {
        return false;
    }
    if (s.doors == 2 || s.doors == 3) {
        return is("cheater_outside_hint_1", HintType::FilthyCheater) ||
               ((is("jump_to_platform_hint_1", HintType::JumpToEndpoint) ||
                 is("jump_to_platform_hint_2", HintType::JumpToEndpoint)) &&
                !player_sees(s.world, s.player, ground_point(s.world, s.id, h.position()), true));
    }
    return is("skylight_2_teleports", HintType::RoofJumpDown) ||
           is("fulldoor_a_3_breakthrough_f", HintType::SmashDoorFront);
}

bool Werewolf::valid_move(const Scene& s, const Wolf& w, const sim::WerewolfHint& h) const {
    // IsValidMoveHint (0x103d8060): enabled, one of its types (not
    // WINDOW_LEAP: FValidateHintType, 0x103d7ce0), never BREAK_ZONE or
    // FILTHY_CHEATER; DEATH_SEQUENCE only with the doors open; ROOF_EGRESS
    // only to teleport, its end unseen; its end there; not used lately.
    const HintType t = h.type();
    const sim::Entity* end = end_entity(s.world, h);
    if (!h.enabled() || !end || t == HintType::None || t == HintType::WindowLeap || t == HintType::BreakZone ||
        t == HintType::FilthyCheater || (t == HintType::DeathSequence && s.doors != 2) ||
        (t == HintType::RoofEgress &&
         (!w.can_teleport || player_sees(s.world, s.player, end->position(), true)))) {
        return false;
    }
    const auto used = w.lately.find(h.id());
    return used == w.lately.end() || s.time >= used->second;
}

bool Werewolf::valid_random(const Scene& s, const Wolf& w, const sim::WerewolfHint& h) const {
    // IsValidRandomMoveHint (0x103d7dc0).
    const HintType t = h.type();
    const sim::Entity* end = end_entity(s.world, h);
    if (!h.enabled() || !end) {
        return false;
    }
    switch (t) {
    case HintType::None:
    case HintType::WindowLeap:
    case HintType::FilthyCheater:
    case HintType::DeathSequence:
    case HintType::JumpUp:
    case HintType::RoofJumpDown:
    case HintType::BreakZone: return false;
    case HintType::RoofEgress: return !player_sees(s.world, s.player, end->position(), true);
    case HintType::SmashDoorFront:
    case HintType::SmashDoorLeft:
    case HintType::SmashDoorRight: {
        // It smashes on as long as it was seen just now; later only in the
        // part of the graph it last set off in.
        if (s.time - w.last_seen < kSmashUnseen) {
            return true;
        }
        const sim::Entity* e = s.world.entity(s.id);
        const auto here = e && graph_ ? graph_->zone_near(s.world, s.id, e->position()) : std::nullopt;
        return here && here == w.zone;
    }
    default: break;
    }
    const auto used = w.lately.find(h.id());
    return used == w.lately.end() || s.time >= used->second;
}

bool Werewolf::valid_teleport(const Scene& s, const sim::WerewolfHint& h) const {
    // IsValidTeleportHint (0x103d8300): never with the player on the
    // platform (only the imperative ones then); one of its types but the
    // stairs, the jumps and the roof exits (15011 to 15016); one inside the
    // observatory (its group) not with the player in there too; its end
    // there. It does not ask whether it was used lately.
    const int t = static_cast<int>(h.type());
    return !(s.zones & zone::PlayerOnPlatform) && h.enabled() && h.type() != HintType::None &&
           h.type() != HintType::WindowLeap && !(t >= 15011 && t <= 15016) &&
           !(h.group() == 1 && (s.zones & zone::PlayerInside)) && end_entity(s.world, h);
}

namespace {

// The hints in the order the game's list has them: the newest first (the
// constructor puts each at the front, 0x102d2e84), so the map's last first,
// from the one after `after` and round.
std::vector<const sim::WerewolfHint*> hints_after(const sim::World& world, sim::EntityId after) {
    std::vector<const sim::WerewolfHint*> out;
    std::size_t start = 0;
    const auto& all = world.find_by_class("info_node_werewolf_hint");
    for (auto it = all.rbegin(); it != all.rend(); ++it) {
        if (const auto* h = hint_of(world, *it); h && !h->removed()) {
            out.push_back(h);
            if (*it == after) {
                start = out.size();
            }
        }
    }
    std::rotate(out.begin(), out.begin() + static_cast<std::ptrdiff_t>(start), out.end());
    return out;
}

// Which ends a search has found a way from, and which not.
struct Ends {
    std::set<sim::EntityId> yes, no;
};

} // namespace

bool Werewolf::check_all_moves(const Scene& s, Wolf& w) {
    // CheckAllMoveHints (0x103cfc50), as the player goes out of its reach:
    // the first of the whole list near it, its end near them.
    if (!w.pursue) {
        return false;
    }
    const sim::Entity* e = s.world.entity(s.id);
    const formats::Vec3 at = e->position(), target = enemy_at(s, w.break_hint);
    const auto leads = [&](const sim::WerewolfHint& h) {
        const sim::Entity* end = end_entity(s.world, h);
        return end && has_path(s.world, s.id, ground_point(s.world, s.id, end->position()), target);
    };
    if (const auto* held = hint_of(s.world, w.move_hint); held && leads(*held)) {
        return true;
    }
    for (const sim::WerewolfHint* h : hints_after(s.world, sim::kNoEntity)) {
        if (!imperative_move(s, *h)) {
            const formats::Vec3 ground = ground_point(s.world, s.id, h->position());
            const sim::Entity* end = end_entity(s.world, *h);
            if (!valid_move(s, w, *h) || flat(at, ground) > kPursuitDistance ||
                flat(end->position(), target) > kPursuitDistance || !leads(*h) || !has_path(s.world, s.id, at, ground)) {
                continue;
            }
        }
        w.move_hint = h->id();
        return true;
    }
    return false;
}

bool Werewolf::check_all_random(const Scene& s, Wolf& w) {
    // CheckAllRandomMoveHints (0x103cf770), retreating: the one it has while
    // it can get there, else the first of the list near it.
    const formats::Vec3 at = s.world.entity(s.id)->position();
    if (const auto* held = hint_of(s.world, w.move_hint);
        held && has_path(s.world, s.id, at, ground_point(s.world, s.id, held->position()))) {
        return true;
    }
    w.move_hint = sim::kNoEntity;
    for (const sim::WerewolfHint* h : hints_after(s.world, sim::kNoEntity)) {
        if (!imperative_random(s, *h)) {
            const formats::Vec3 ground = ground_point(s.world, s.id, h->position());
            if (flat(at, ground) > kRandomHintReach || !valid_random(s, w, *h) || !has_path(s.world, s.id, at, ground)) {
                continue;
            }
        }
        w.move_hint = h->id();
        return true;
    }
    return false;
}

bool Werewolf::find_move(const Scene& s, Wolf& w) {
    // FindMoveHint (0x103d2a10): an imperative one as the search comes to
    // it; else the one nearest the werewolf whose end leads on to the player
    // and which it can get to. The search goes on from the last one found,
    // and after so many ways looked for, the next time from there.
    if (!w.pursue || s.time < w.next_move_search) {
        return false;
    }
    w.next_move_search = s.time + kMoveSearch;
    const formats::Vec3 at = s.world.entity(s.id)->position(), target = enemy_at(s, w.break_hint);
    const sim::WerewolfHint* best = nullptr;
    float nearest = kMoveHintReach;
    int ways = 0;
    Ends ends;
    for (const sim::WerewolfHint* h : hints_after(s.world, w.move_cursor)) {
        if (ways >= kMoveWays) {
            break;
        }
        if (imperative_move(s, *h)) {
            best = h;
            break;
        }
        if (!valid_move(s, w, *h)) {
            continue;
        }
        const formats::Vec3 ground = ground_point(s.world, s.id, h->position());
        const float d = std::hypot(ground[0] - at[0], ground[1] - at[1], ground[2] - at[2]);
        const sim::Entity* end = end_entity(s.world, *h);
        if ((d >= nearest && h->type() != HintType::DeathSequence) || ends.no.count(end->id())) {
            continue;
        }
        if (!best) {
            w.move_cursor = h->id(); // (Where it would go on from.)
        }
        if (!ends.yes.count(end->id())) {
            ++ways;
            if (!has_path(s.world, s.id, ground_point(s.world, s.id, end->position()), target)) {
                ends.no.insert(end->id());
                continue;
            }
            ends.yes.insert(end->id());
        }
        ++ways;
        if (has_path(s.world, s.id, at, ground)) {
            best = h;
            nearest = d;
        }
    }
    if (!best) {
        return false;
    }
    w.move_hint = w.move_cursor = best->id();
    return true;
}

bool Werewolf::find_random(const Scene& s, Wolf& w) {
    // FindRandomMoveHint (0x103d14f0): the one it can get to whose end lies
    // nearest the player.
    if (s.time < w.next_random_search) {
        return false;
    }
    w.next_random_search = s.time + kRandomSearch;
    const formats::Vec3 at = s.world.entity(s.id)->position(), target = enemy_at(s, w.break_hint);
    const sim::WerewolfHint* best = nullptr;
    float nearest = 1e30f;
    int ways = 0;
    for (const sim::WerewolfHint* h : hints_after(s.world, w.move_cursor)) {
        if (ways >= kRandomWays) {
            break;
        }
        if (imperative_random(s, *h)) {
            best = h;
            break;
        }
        const sim::Entity* end = end_entity(s.world, *h);
        const float d = end ? flat(end->position(), target) : 1e30f;
        if (d >= nearest || !valid_random(s, w, *h)) {
            continue;
        }
        if (!best) {
            w.move_cursor = h->id();
        }
        ++ways;
        if (has_path(s.world, s.id, at, ground_point(s.world, s.id, h->position()))) {
            best = h;
            nearest = d;
        }
    }
    if (!best) {
        return false;
    }
    w.move_hint = w.move_cursor = best->id();
    w.zone = graph_ ? graph_->zone_near(s.world, s.id, at) : std::nullopt;
    return true;
}

sim::EntityId Werewolf::find_teleport(const Scene& s, Wolf& w) {
    // FindTeleportHint (0x103d3c20): an imperative one as the search comes
    // to it; else, of those the player does not see (whichever way they
    // look, werewolf_teleport_ignore_viewcone) whose end leads on to them,
    // one after another replaces the best so far when its end is nearer
    // them and its priority is higher (GetHintTeleportPriority: the side
    // smashes 3, the front ones 2, the roof drops 1; the rest 0, and so
    // never taken). Out for 25 s, the way on is not asked.
    if (s.time < w.next_teleport_search) {
        return sim::kNoEntity;
    }
    w.next_teleport_search = s.time + kTeleportSearch;
    const bool any_end = s.time - w.out_at > kForceTeleportInTime;
    const formats::Vec3 target = enemy_at(s, w.break_hint);
    const sim::WerewolfHint* best = nullptr;
    float nearest = 1e30f;
    int highest = 0, ways = 0;
    Ends ends;
    for (const sim::WerewolfHint* h : hints_after(s.world, w.teleport_cursor)) {
        if (ways >= kTeleportWays) {
            break;
        }
        if (imperative_teleport(s, *h)) {
            best = h;
            break;
        }
        const HintType t = h->type();
        const int priority = t == HintType::RoofJumpDown                                      ? 1
                             : t == HintType::SmashDoorFront                                  ? 2
                             : t == HintType::SmashDoorLeft || t == HintType::SmashDoorRight ? 3
                                                                                              : 0;
        if (priority <= highest || !valid_teleport(s, *h)) {
            continue;
        }
        const sim::Entity* end = end_entity(s.world, *h);
        const formats::Vec3 far_side = ground_point(s.world, s.id, end->position());
        const float d = flat(far_side, target);
        if (d >= nearest || ends.no.count(end->id())) {
            continue;
        }
        if (!best) {
            w.teleport_cursor = h->id();
        }
        if (!any_end && !ends.yes.count(end->id())) {
            ++ways;
            if (!has_path(s.world, s.id, far_side, target)) {
                ends.no.insert(end->id());
                continue;
            }
            ends.yes.insert(end->id());
        }
        if (player_sees(s.world, s.player, ground_point(s.world, s.id, h->position()), true)) {
            continue;
        }
        best = h;
        nearest = d;
        highest = priority;
    }
    if (!best) {
        return sim::kNoEntity;
    }
    return w.teleport_cursor = best->id();
}

bool Werewolf::start_hint_move(const Scene& s, Wolf& w, sim::WerewolfHint& h) {
    // SetHintActivity (0x103d6000): PositionAtHint, then the type's activity.
    std::string act;
    switch (h.type()) {
    case HintType::RoofJumpDown: act = "ACT_ROOF_JUMP_DOWN"; break;
    case HintType::SmashDoorFront: act = "ACT_SMASH_DOOR_SHOULDER_FRONT"; break;
    case HintType::SmashDoorLeft: act = "ACT_SMASH_DOOR_SHOULDER_LEFT"; break;
    case HintType::SmashDoorRight: act = "ACT_SMASH_DOOR_SHOULDER_RIGHT"; break;
    case HintType::SqueezeFront:
    case HintType::SqueezeLeft:
    case HintType::SqueezeRight: {
        // The quick squeeze werewolf_fastbreak_chance in a hundred, else the slow.
        const bool quick = std::uniform_real_distribution<float>(0.0f, 100.0f)(s.rng) < kFastBreakChance;
        const char* side = h.type() == HintType::SqueezeFront ? "FRONT" : h.type() == HintType::SqueezeLeft ? "LEFT"
                                                                                                           : "RIGHT";
        act = std::string("ACT_SQUEEZETHROUGH_") + side + (quick ? "_QUICK" : "_SLOW");
        break;
    }
    case HintType::FenceLeap: act = "ACT_FENCE_LEAP"; break;
    case HintType::RockLeap: act = "ACT_ROCK_LEAP"; break;
    case HintType::PatioLeap: act = "ACT_PATIO_LEAP"; break;
    case HintType::BreakZone: act = "ACT_DESTROY_STAIRS"; break;
    case HintType::JumpDown: act = "ACT_PLATFORM_JUMPDOWN"; break;
    case HintType::JumpUp: act = "ACT_PLATFORM_JUMPUP"; break;
    case HintType::RoofEgress: act = "ACT_ROOF_EGRESS"; break;
    case HintType::FilthyCheater:
        act = std::uniform_int_distribution<int>(0, 1)(s.rng) ? "ACT_SNIFFING" : "ACT_SEARCH";
        break;
    case HintType::ObsDoorSqueeze: act = "ACT_OBS_DOOR_SQUEEZE"; break;
    default: return false;
    }
    sim::Entity* e = s.world.entity(s.id);
    if (!e || !s.actions.has(s.world, s.id, act)) {
        return false;
    }
    e->set_value("small_hull", "1"); // Through the opening on its small hull.
    // One of the air (a skylight's, a roof's) is where it is; the others' floors.
    e->place(s.world, h.type() == HintType::RoofJumpDown ? h.position() : ground_point(s.world, s.id, h.position()),
             hint_yaw(s.world, h));
    w.body.reset();
    play_move(s, w, act);
    w.move_hint = h.id();
    say(*e, "plays " + act + " at " + name_of(h));
    return true;
}

void Werewolf::finish_special_move(const Scene& s, Wolf& w, float lock) {
    // FINISH_SPECIAL_MOVE: the hint used lately, the zone word cleared, no
    // move hint. It keeps its small hull until there is room for its own
    // (CAI_BaseNPC::TryRestoreHull). FINISH_TELEPORT the same, and it counts
    // as seen now.
    if (w.move_hint != sim::kNoEntity) {
        use_lately(w, w.move_hint, s.time + (w.arriving ? kTeleportLock : lock), s.time);
    }
    if (w.arriving) {
        w.last_seen = s.time;
        w.arriving = false;
    }
    w.move_hint = sim::kNoEntity;
    w.move = {};
    w.body.reset();
    w.fighter.stop();
    clear_zone_word(s.world);
    w.doing = Doing::Hunt;
    w.next_think = s.time;
    w.walk = {};
}

void Werewolf::task_failed(const Scene& s, Wolf& w) {
    // TaskFail (0x103ce750): its hints let go.
    w.move_hint = w.break_hint = sim::kNoEntity;
    w.run_goal.reset();
    w.walk = {};
    w.move = {};
    w.fighter.stop();
    w.arriving = false;
    w.doing = Doing::Hunt;
    w.next_think = s.time;
}

void Werewolf::after_hint_move(const Scene& s, Wolf& w) {
    // SnapToAnimationPoint, then DO_MOVEMENT_ACTIVITY_FOLLOWUP: the hint
    // used, for 3 s (a fence leap's 15), and on through the hint its
    // target_name names, if it names one (a smash opens a squeeze).
    const sim::WerewolfHint* h = hint_of(s.world, w.move_hint);
    snap(s, w);
    if (!h) {
        finish_special_move(s, w, kHintLock);
        return;
    }
    if (h->type() == HintType::RoofEgress) {
        // Out by the roof: TeleportOut, then DO_TELEPORT (RunTask 0x103ce34d).
        teleport_out(s, w);
        return;
    }
    use_lately(w, h->id(),
               s.time + (w.arriving ? kTeleportLock : h->type() == HintType::FenceLeap ? kJumpLock : kHintLock), s.time);
    const sim::Entity* end = target_entity(s.world, *h);
    if (auto* next = end ? hint_of(s.world, end->id()) : nullptr; next && next != h && start_hint_move(s, w, *next)) {
        return;
    }
    finish_special_move(s, w, kHintLock);
}

bool Werewolf::player_sees(const sim::World& world, const sim::Player& player, const formats::Vec3& feet,
                           bool any_way) {
    constexpr std::int32_t kSight = sim::contents::Solid | sim::contents::Moveable | sim::contents::Opaque; // 0x4081
    const formats::Vec3 eye = player.eye();
    const float yaw = player.facing() / kDegrees;
    const formats::Vec3& lo = sim::kWerewolfHullMins;
    const formats::Vec3& hi = sim::kWerewolfHullMaxs;
    for (const formats::Vec3& off : {formats::Vec3{0.0f, 0.0f, (lo[2] + hi[2]) * 0.5f}, lo, hi}) {
        const formats::Vec3 point{feet[0] + off[0], feet[1] + off[1], feet[2] + off[2]};
        const float dx = point[0] - eye[0], dy = point[1] - eye[1], length = std::hypot(dx, dy);
        if (!any_way && length > 1.0f && (dx * std::cos(yaw) + dy * std::sin(yaw)) / length < 0.5f) {
            continue;
        }
        const sim::Trace t = world.trace(eye, point, {0, 0, 0}, {0, 0, 0}, kSight, player.id());
        if (!t.start_solid && t.fraction >= 1.0f) {
            return true;
        }
    }
    return false;
}

void Werewolf::init_hint_groups(sim::World& world) {
    // InitHintFlags (0x103daa30), from the werewolf's first think: the hints
    // inside player_inside_trigger are group 1, inside player_outside_trigger 0.
    for (const sim::EntityId zid : world.find_by_class("trigger_werewolf_zone")) {
        const sim::Entity* z = world.entity(zid);
        if (!z) {
            continue;
        }
        const bool inside = formats::iequals(z->targetname(), "player_inside_trigger");
        const bool outside = formats::iequals(z->targetname(), "player_outside_trigger");
        if (!inside && !outside) {
            continue;
        }
        for (const sim::EntityId hid : world.find_by_class("info_node_werewolf_hint")) {
            if (auto* h = hint_of(world, hid); h && sim::in_brush(world, zid, h->position())) {
                h->set_group(inside ? 1 : 0);
            }
        }
    }
    groups_done_ = true;
}

void Werewolf::teleport_out(const Scene& s, Wolf& w) {
    // TeleportOut (0x103d4a60): hidden and not solid, its hints cleared,
    // the zone word cleared, OnTeleportOut.
    sim::Entity* e = s.world.entity(s.id);
    if (!e) {
        return;
    }
    w.fighter.stop();
    w.walk = {};
    w.move = {};
    w.body.reset();
    w.move_hint = w.break_hint = sim::kNoEntity;
    w.run_goal.reset();
    w.arriving = false;
    w.out = true;
    w.out_at = s.time;
    w.doing = Doing::Out;
    s.actions.stop(s.world, s.id);
    e->set_value("small_hull", "0");
    // CBaseEntity::Hide (0x1009d2a0, the virtual 0x108): EF_NODRAW, not
    // m_bScriptHidden, so the map's inputs still reach it. (Until 2026-12-18
    // OpenBL sent itself ScriptHide through its class's input alone, which
    // has none: it never vanished.)
    e->show(s.world, false, false);
    clear_zone_word(s.world);
    e->fire_output(s.world, "OnTeleportOut", s.id);
    say(*e, "teleports out");
}

void Werewolf::gather(const Scene& s, Wolf& w) {
    // GatherConditions (0x103d0410), in its order.
    const sim::Entity* e = s.world.entity(s.id);
    const formats::Vec3 at = e->position(), feet = s.player.feet();
    const float distance = flat(at, feet), unseen = s.time - w.last_seen;
    const float radii = std::hypot(sim::npc_hull(*e).maxs[0], sim::npc_hull(*e).maxs[1]) +
                        std::hypot(s.player.maxs()[0], s.player.maxs()[1]);
    // TOO_CLOSE_TO_ATTACK; CAN_MELEE_ATTACK, not across the platform's step
    // (GatherAttackConditions, 0x103d02b0).
    w.too_close = distance < radii + 1.0f;
    const bool step = (s.zones & (zone::PlayerOnPlatform | zone::WolfOnPlatform)) &&
                      std::abs(feet[2] - at[2]) > kPlatformStep;
    const formats::Vec3 middle{feet[0], feet[1], feet[2] + (s.player.mins()[2] + s.player.maxs()[2]) * 0.5f};
    read_moves(w, *e);
    w.attack = step ? nullptr : pick_attack(s.world, s.id, w, *e, middle, s.rng);
    // CAN_TELEPORT (0x103cc0d0); ShouldPursueEnemy (0x103cf5f0).
    w.can_teleport = unseen > kTeleportOutTime && distance > radii + kTeleportMinDistance;
    w.pursue = (s.zones & zone::PlayerOnPlatform) || unseen <= kPursuitUnseen || distance <= kPursuitDistance;
    // ENEMY_UNREACHABLE (0x103cc320): turning so, it looks for a move at once.
    const bool was = std::exchange(w.unreachable, !has_path(s.world, s.id, at, enemy_at(s, w.break_hint)));
    const bool on_its_way = w.doing == Doing::RunToHint; // CAN_SPECIAL_MOVE is not asked then.
    if (w.unreachable && !was && !on_its_way) {
        check_all_moves(s, w);
    }
    // CAN_SPECIAL_MOVE (0x103cc5c0): the death hint dropped when the doors
    // shut; one held kept while the routes make it, or while its end leads
    // on to the player; with none and the player out of reach, one looked for.
    if (!on_its_way) {
        if (const sim::WerewolfHint* h = hint_of(s.world, w.move_hint)) {
            const sim::Entity* end = end_entity(s.world, *h);
            const bool shut = h->type() == HintType::DeathSequence && !doors_open_enough(s.world, s.doors);
            if (shut || (!imperative_move(s, *h) &&
                         !(h->enabled() && end &&
                           has_path(s.world, s.id, ground_point(s.world, s.id, end->position()), enemy_at(s, w.break_hint))))) {
                w.move_hint = sim::kNoEntity;
            }
        } else {
            w.move_hint = sim::kNoEntity;
        }
        if (w.move_hint == sim::kNoEntity && w.unreachable) {
            w.pursue ? find_move(s, w) : find_random(s, w);
        }
    }
    w.special = w.move_hint != sim::kNoEntity;
    // SHOULD_BREAKHINT (0x103cc450): the player on breakable stairs, their
    // zone's target a stairs hint it can reach.
    w.break_hint = sim::kNoEntity;
    if (s.zones & zone::PlayerOnBreakable) {
        for (const sim::EntityId zid : s.world.find_by_class("trigger_werewolf_zone")) {
            const auto* z = dynamic_cast<const sim::WerewolfZone*>(s.world.entity(zid));
            if (!z || z->zone_type() != 2 || !(z->reports() & zone::PlayerOnBreakable)) {
                continue;
            }
            const sim::WerewolfHint* h = hint_named(s.world, z->target_name());
            if (h && h->enabled() && h->type() == HintType::BreakZone &&
                has_path(s.world, s.id, at, ground_point(s.world, s.id, h->position()))) {
                w.break_hint = h->id();
            }
        }
    }
}

void Werewolf::go_to_hint(const Scene& s, Wolf& w) {
    // SelectScheduleForHint (0x103ce9b0).
    const sim::WerewolfHint* h = hint_of(s.world, w.move_hint);
    const Doing next = !h                                          ? Doing::Hunt
                       : h->type() == HintType::DeathSequence      ? Doing::DeathHint
                       : h->type() == HintType::ObsDoorSqueeze     ? Doing::ObsDoor
                       : h->type() == HintType::JumpToEndpoint     ? Doing::Jump
                                                                   : Doing::RunToHint;
    if (h && next == w.doing && w.going_to == w.move_hint) {
        return; // On its way there already.
    }
    w.doing = next;
    w.going_to = w.move_hint;
    w.phase = 0;
    w.walk = {};
    w.run_goal.reset();
    if (h) {
        say(*s.world.entity(s.id), "goes to " + name_of(*h));
    }
}

void Werewolf::select(const Scene& s, Wolf& w) {
    // SelectIdealState (0x103d0820) and SelectSchedule (0x103cee70). (Its
    // roar at a player out of reach, SCHED_VWEREWOLF_UNREACHABLE, is chosen
    // only in COMBAT, where one of its interrupts holds already: it is cut
    // at the next think, and OpenBL leaves it out.)
    sim::Entity* e = s.world.entity(s.id);
    if (w.can_teleport) {
        teleport_out(s, w);
        return;
    }
    const auto run_off = [&](std::string_view why) {
        // RUN_TO_TELEPORT, from its start: cut short and chosen again, it
        // makes for another node.
        if (w.doing != Doing::RunToTeleport) {
            say(*e, why);
        }
        w.doing = Doing::RunToTeleport;
        w.run_goal.reset();
        w.walk = {};
    };
    if (!w.pursue) {
        // RETREATING.
        if (check_all_random(s, w)) {
            go_to_hint(s, w);
        } else {
            run_off("retreats");
        }
        return;
    }
    if (w.break_hint != sim::kNoEntity && !(s.zones & zone::WolfOnPlatform)) {
        w.doing = Doing::Break;
        w.phase = 0;
        w.walk = {};
        say(*e, "goes to break the stairs under the player");
        return;
    }
    if (w.attack || (!w.special && !w.unreachable)) {
        // COMBAT: too close, the step back, itself a blow; out of its reach,
        // off to teleport, whatever claw might get there.
        if (w.too_close) {
            if (const auto back = w.moves.of_activity("ACT_STEPBACK"); !back.empty()) {
                w.walk = {};
                w.fighter.start(*back.front(), s.time);
                s.actions.play(s.world, s.id, {back.front()->label}, s.time, std::nullopt, false);
                w.doing = Doing::Attack;
                w.activity = "ACT_STEPBACK";
                say(*e, "steps back");
                return;
            }
        }
        if (w.unreachable) {
            run_off("runs off to teleport");
        } else {
            w.doing = Doing::Hunt;
        }
        return;
    }
    // HUNTING.
    if (w.special) {
        if (w.unreachable) {
            go_to_hint(s, w);
        } else {
            w.doing = Doing::Hunt;
        }
        return;
    }
    if (w.doing != Doing::RunToTeleport && find_random(s, w)) {
        go_to_hint(s, w);
        return;
    }
    run_off("runs off to teleport");
}

void Werewolf::strike(sim::World& world, sim::EntityId id, Wolf& w, const sim::Player& player, float time,
                      std::vector<NpcBlow>& blows) {
    const sim::Entity* e = world.entity(id);
    const formats::Vec3 at = player.feet();
    const formats::Vec3 lo{at[0] + player.mins()[0], at[1] + player.mins()[1], at[2] + player.mins()[2]};
    const formats::Vec3 hi{at[0] + player.maxs()[0], at[1] + player.maxs()[1], at[2] + player.maxs()[2]};
    const MeleeAttack* attack = w.fighter.current();
    for (const MeleeStrike& hit : w.fighter.update(w.moves, time, e->position(), e->yaw())) {
        if (!w.fighter.struck(hit, player.id()) && strike_meets_box(hit, lo, hi)) {
            w.fighter.mark_struck(hit, player.id());
            blows.push_back({id, attack, hit.hit});
        }
    }
}

std::vector<NpcBlow> Werewolf::update(sim::World& world, NpcActions& actions, sim::Player& player, float time,
                                      float dt, std::mt19937& rng, const std::function<bool(sim::EntityId)>& taken,
                                      bool player_open) {
    std::vector<NpcBlow> blows;
    player_open_ = player_open;
    if (!weapon_) {
        if (const sim::Rules* rules = world.rules()) {
            if (const auto item = rules->item_defs.find("item_w_werewolf_attacks");
                item != rules->item_defs.end() && !item->second.activations.empty()) {
                weapon_ = sim::MeleeWeapon::from_activation(item->second.activations[item->second.primary()]);
            }
        }
    }
    const std::uint32_t zones = zone_word(world);
    if (!groups_done_ && !world.find_by_class("npc_VWerewolf").empty()) {
        init_hint_groups(world);
    }
    for (const sim::EntityId id : world.find_by_class("npc_VWerewolf")) {
        sim::Entity* e = world.entity(id);
        const sim::Character* c = world.character(id);
        if (!e || e->removed() || !c) {
            wolves_.erase(id);
            continue;
        }
        Wolf& w = wolves_[id];
        ways_ = {};
        // Dead (by damage, or the crush): the finale, then the pose for good.
        if (sim::dead(*c)) {
            if (w.doing != Doing::Finale && w.doing != Doing::Dead) {
                begin_finale(world, actions, id, w, time);
            }
            if (w.doing == Doing::Finale && time >= w.finale_end) {
                // RunTask 0x103ce480: its life over, OnFinishCrushAnimation;
                // then TASK_VWEREWOLF_PLAY_DEAD, the play_dead pose, never done.
                w.doing = Doing::Dead;
                w.activity = "ACT_PLAY_DEAD";
                actions.loop(world, id, "ACT_PLAY_DEAD", time);
                tell_death(world, *e, "OnFinishCrushAnimation", player.id());
            }
            continue;
        }
        const Scene s{world, actions, player, id, zones, door_state(*e), time, rng};
        // Teleported out (DO_TELEPORT): it waits werewolf_teleport_in_time,
        // then looks for a hint (QUERY_TELEPORT); TeleportIn (0x103d4d60): at
        // the hint, shown and solid, seen now, OnTeleportIn; then the hint's
        // own move, and on through those it opens (at a cheater hint none,
        // 0x103cd3b9).
        if (w.out && w.doing == Doing::Out) {
            sim::WerewolfHint* h =
                time >= w.out_at + kTeleportInTime ? hint_of(world, find_teleport(s, w)) : nullptr;
            if (h) {
                w.out = false;
                e->place(world, ground_point(world, id, h->position()), hint_yaw(world, *h));
                // CBaseEntity::Unhide (0x1009d380, the virtual 0x10c):
                // EF_NODRAW cleared; a ScriptHidden one stays hidden.
                if (!e->script_hidden()) {
                    e->show(world, true);
                }
                w.last_seen = time;
                e->fire_output(world, "OnTeleportIn", id);
                say(*e, "teleports in at " + name_of(*h));
                w.arriving = true;
                w.move_hint = h->id();
                if (h->type() != HintType::FilthyCheater && start_hint_move(s, w, *h)) {
                    w.doing = Doing::SpecialMove;
                } else {
                    finish_special_move(s, w, kHintLock);
                }
            }
            continue;
        }
        // Hidden (StartHidden until the cutscene's end unhides it): nothing.
        if (e->hidden() || e->think_disabled() || (taken && taken(id))) {
            if (w.doing != Doing::None) {
                w.fighter.stop();
                w.walk = {};
                w.move = {};
                w.body.reset();
                w.move_hint = w.break_hint = sim::kNoEntity;
                e->set_value("small_hull", "0");
            }
            w.doing = Doing::None;
            continue;
        }
        if (w.doing == Doing::None) {
            // TASK_VWEREWOLF_ESTABLISH_ENEMY: the player, always.
            w.doing = Doing::Hunt;
            w.last_seen = time;
            world.perception().set_alert(id, true);
            say(*e, "hunts the player");
        }
        // Fallen through the map (the underground zone): out at once.
        if (zones & zone::Underground) {
            teleport_out(s, w);
            continue;
        }
        const formats::Vec3 target = player.feet();
        // The last time the player could see it, where its body is; near
        // enough, whichever way they look.
        {
            const auto body = body_now(world, id, w, time);
            if (player_sees(world, player, body ? body->feet : e->position(),
                            flat(e->position(), target) < kPursuitDistance)) {
                w.last_seen = time;
            }
        }
        // The trap (UpdateConditionDeathTriggered, 0x103cc890): reaching in
        // (ACT_DEATH_ATTACK) as the doors close on it. OnConditionDeathTriggered,
        // then its death (OnDeath fires at once, as there), and the finale.
        if (w.doing == Doing::DeathHint && w.activity == "ACT_DEATH_ATTACK" && s.doors == 1) {
            e->fire_output(world, "OnConditionDeathTriggered", player.id());
            say(*e, "is caught between the closing doors");
            e->set_value("crushed", "1");
            world.hurt_npc(id, static_cast<float>(sim::hit_points(*c)) + 1000.0f, 0, player.id(), {.certain = true});
            continue;
        }
        const bool moving = w.move.file != nullptr; // A hint's move, its place its hint's.
        const bool small = e->value("small_hull") == "1";
        if (moving || small) {
            run_over(world, id, w, player, time, blows);
        } else {
            w.body.reset();
        }
        if (!moving && w.doing != Doing::Jump) {
            // CAI_BaseNPC::TryRestoreHull (0x1026ab50): its own hull again
            // where there is room; CheckStuck, one think in five.
            if (small) {
                const formats::Vec3 p{e->position()[0], e->position()[1], e->position()[2] + 1.0f};
                if (!world.trace(p, p, sim::kWerewolfHullMins, sim::kWerewolfHullMaxs, kWorld, id).start_solid) {
                    e->set_value("small_hull", "0");
                }
            }
            if (time >= w.next_think && std::uniform_int_distribution<int>(0, 4)(rng) == 0 && check_stuck(s, w, true)) {
                continue;
            }
        }
        const formats::Vec3 at = e->position();
        switch (w.doing) {
        case Doing::Attack: {
            // The attack's strikes, its own motion (the leaps, the step
            // back), and it turns to keep facing the player through it
            // (0x102ab2b2, TASK_PLAY_SEQUENCE_FACE_ENEMY).
            npc_turn_to(world, *e, yaw_to(at, target), dt);
            const auto v = w.fighter.root_velocity(time, e->yaw());
            if (v[0] != 0.0f || v[1] != 0.0f) {
                npc_step(world, *e, v[0] * dt, v[1] * dt);
            }
            strike(world, id, w, player, time, blows);
            if (!w.fighter.current()) {
                w.doing = Doing::Hunt;
                w.next_think = time;
            }
            continue;
        }
        case Doing::SpecialMove:
            // DO_MOVEMENT_ACTIVITY: its move until it ends.
            strike(world, id, w, player, time, blows);
            if (time >= w.until) {
                after_hint_move(s, w);
            }
            continue;
        case Doing::Break:
        case Doing::RunToHint:
        case Doing::DeathHint:
        case Doing::ObsDoor:
        case Doing::Jump: {
            sim::WerewolfHint* h = hint_of(world, w.doing == Doing::Break ? w.break_hint : w.move_hint);
            if (!h || h->removed()) {
                task_failed(s, w);
                continue;
            }
            if (w.phase == 0) {
                // RUN_TO_SPECIAL_MOVEMENT is cut by a claw that would land
                // or a way to the player; the others by nothing.
                if (w.doing == Doing::RunToHint && time >= w.next_think) {
                    w.next_think = time + kThink;
                    gather(s, w);
                    if (w.attack || !w.unreachable) {
                        const Doing before = w.doing;
                        select(s, w);
                        if (w.doing != before) {
                            continue;
                        }
                        h = hint_of(world, w.move_hint);
                    }
                }
                // Its run to the hint's ground point.
                const formats::Vec3 goal = ground_point(world, id, h->position());
                const auto there =
                    npc_walk_to(world, actions, graph(), *e, w.walk, goal, "ACT_RUN", kHintTolerance, time, dt);
                w.activity = "ACT_RUN";
                if (!there) {
                    // No way there after all: the hint is let be for 3 s
                    // (OpenBL's: the original's failed run takes none out).
                    say(*e, "can't reach " + name_of(*h));
                    use_lately(w, h->id(), time + kHintLock, time);
                    task_failed(s, w);
                    continue;
                }
                if (!*there) {
                    continue;
                }
                actions.stop(world, id);
                w.walk = {};
                w.phase = 1;
                if (w.doing == Doing::RunToHint) {
                    // START_SPECIAL_MOVE (turned to the hint's yaw), then its move.
                    if (start_hint_move(s, w, *h)) {
                        w.doing = Doing::SpecialMove;
                    } else {
                        finish_special_move(s, w, kHintLock);
                    }
                    continue;
                }
                if (w.doing == Doing::Break) {
                    // DO_BREAKHINT_ACTIVITY: the stairs hint as its event's hint.
                    if (start_hint_move(s, w, *h)) {
                        w.break_hint = h->id();
                    } else {
                        w.doing = Doing::Hunt;
                    }
                    w.move_hint = sim::kNoEntity;
                    continue;
                }
                if (w.doing == Doing::Jump) {
                    // INIT_JUMPVARS: from here to the hint's endpoint, the
                    // apex (the climb and 100 up, or a quarter of the way
                    // across down) and its UserData higher; TASK_JUMP, TASK_LAND.
                    const sim::Entity* end = end_entity(world, *h);
                    if (!end) {
                        finish_special_move(s, w, kJumpLock);
                        continue;
                    }
                    w.jump_from = e->position();
                    w.jump_to = ground_point(world, id, end->position());
                    const float rise = w.jump_to[2] - w.jump_from[2];
                    float apex = rise > 0.0f ? rise + 100.0f
                                             : 0.25f * (std::abs(w.jump_to[0] - w.jump_from[0]) +
                                                        std::abs(w.jump_to[1] - w.jump_from[1]));
                    apex += h->user_data();
                    w.jump_apex = std::max(apex, std::max(rise, 0.0f) + 1.0f);
                    const float up = std::sqrt(2.0f * w.jump_apex / kGravity);
                    const float down = std::sqrt(2.0f * std::max(w.jump_apex - rise, 1.0f) / kGravity);
                    w.jump_start = time;
                    w.jump_end = time + up + down;
                    e->face(world, yaw_to(w.jump_from, w.jump_to));
                    actions.loop(world, id, "ACT_LEAP", time);
                    w.activity = "ACT_LEAP";
                    say(*e, "jumps from " + name_of(*h));
                    continue;
                }
                // DO_DEATH_HINT / DO_OBS_DOOR_HINT: snapped to the hint, the
                // death's wind-up (the obs door's too: a slip kept).
                e->set_value("small_hull", "1");
                e->place(world, ground_point(world, id, h->position()), hint_yaw(world, *h));
                w.body.reset();
                if (!play_move(s, w, "ACT_DEATH_INTO")) {
                    w.until = time;
                }
                continue;
            }
            if (w.doing == Doing::Break) {
                // ACT_DESTROY_STAIRS until it ends (RunTask 0x103ce3c1): the
                // break hint and the stairs' bit let go; it has not moved.
                if (time >= w.until) {
                    w.break_hint = sim::kNoEntity;
                    w.move = {};
                    w.body.reset();
                    clear_zone_word(world, zone::PlayerOnBreakable);
                    w.doing = Doing::Hunt;
                    w.next_think = time;
                }
                continue;
            }
            if (w.doing == Doing::Jump) {
                const float span = std::max(w.jump_end - w.jump_start, 1e-3f);
                const float t = std::clamp((time - w.jump_start) / span, 0.0f, 1.0f);
                if (w.phase == 1) {
                    // The arc: across at an even pace, up and down as thrown.
                    const float gone = time - w.jump_start;
                    const float vz = std::sqrt(2.0f * kGravity * w.jump_apex);
                    const float z = w.jump_from[2] + vz * gone - 0.5f * kGravity * gone * gone;
                    e->place(world,
                             {w.jump_from[0] + (w.jump_to[0] - w.jump_from[0]) * t,
                              w.jump_from[1] + (w.jump_to[1] - w.jump_from[1]) * t,
                              t >= 1.0f ? w.jump_to[2] : z},
                             e->yaw());
                    if (t >= 1.0f) {
                        const auto info = actions.sequence(world, id, "ACT_LAND");
                        actions.play(world, id, {"ACT_LAND"}, time, std::nullopt, false);
                        w.activity = "ACT_LAND";
                        w.until = time + (info ? info->duration : 0.3f);
                        w.phase = 2;
                    }
                } else if (time >= w.until) {
                    // FINISH_JUMP: CheckStuck, and the hint used for 15 s.
                    check_stuck(s, w, false);
                    finish_special_move(s, w, kJumpLock);
                }
                continue;
            }
            // DO_DEATH_HINT: into, the reach, out of it, the last two with
            // their blows; DO_OBS_DOOR_HINT: into, then out through the doors.
            strike(world, id, w, player, time, blows);
            if (time < w.until) {
                continue;
            }
            if (w.doing == Doing::DeathHint) {
                if (w.phase == 1) {
                    play_move(s, w, "ACT_DEATH_ATTACK");
                    w.phase = 2;
                    say(*e, "reaches in through the telescope doors");
                } else if (w.phase == 2) {
                    play_move(s, w, "ACT_DEATH_OUTOF");
                    w.phase = 3;
                } else {
                    // It stands where that leaves it, and chooses again.
                    snap(s, w);
                    w.move_hint = sim::kNoEntity;
                    w.doing = Doing::Hunt;
                    w.next_think = time;
                }
                continue;
            }
            // The obs door: its squeeze, then where it ends.
            if (start_hint_move(s, w, *h)) {
                w.doing = Doing::SpecialMove;
            } else {
                finish_special_move(s, w, kHintLock);
            }
            continue;
        }
        case Doing::RunToTeleport: {
            // RUN_TO_TELEPORT: to a random node up to 5000 away
            // (GET_PATH_TO_RANDOM_NODE), until it may teleport out, or a
            // claw, a special move or a way to the player turns up
            // (WAIT_FOR_MOVEMENT_TELEPORT, RunTask 0x103ce0a5).
            if (time >= w.next_think) {
                w.next_think = time + kThink;
                gather(s, w);
                if (w.can_teleport || w.attack || w.special || !w.unreachable || !w.pursue ||
                    w.break_hint != sim::kNoEntity) {
                    select(s, w);
                    if (w.doing != Doing::RunToTeleport) {
                        continue;
                    }
                }
            }
            if (!w.run_goal && graph_ && graph_->size() > 0) {
                for (int k = 0; k < 8 && !w.run_goal; ++k) {
                    const formats::Vec3 n = graph_->nodes()[std::uniform_int_distribution<std::size_t>(
                        0, graph_->size() - 1)(rng)];
                    if (flat(n, at) <= 5000.0f && has_path(world, id, at, n)) {
                        w.run_goal = n;
                    }
                }
            }
            if (!w.run_goal) {
                actions.loop(world, id, "ACT_IDLE", time);
                w.activity = "ACT_IDLE";
                continue;
            }
            const auto there = npc_walk_to(world, actions, graph(), *e, w.walk, *w.run_goal, "ACT_RUN", 32.0f, time, dt);
            w.activity = "ACT_RUN";
            if (!there || *there) {
                // "Did not path out of player's sight": the task fails, and
                // it chooses again. (It looks for a roof exit out of sight
                // there, FindEgressHint, 0x103d1200, whose find the failure
                // then lets go.)
                task_failed(s, w);
            }
            continue;
        }
        case Doing::Out: continue;
        case Doing::Hunt:
        default: break;
        }
        // Its choice each think; then run at the player by its hull's graph,
        // striking once an attack fits (COND_CAN_MELEE_ATTACK).
        if (player.dead()) {
            actions.loop(world, id, "ACT_IDLE", time);
            w.activity = "ACT_IDLE";
            continue;
        }
        if (time >= w.next_think) {
            w.next_think = time + kThink;
            gather(s, w);
            select(s, w);
            if (w.doing != Doing::Hunt) {
                continue;
            }
            if (w.attack) {
                const MeleeAttack* attack = w.attack;
                e->face(world, yaw_to(at, target));
                w.walk = {};
                w.fighter.start(*attack, time);
                actions.play(world, id, {attack->label}, time, std::nullopt, false);
                w.doing = Doing::Attack;
                w.activity = "ACT_MELEE_ATTACK_WEREWOLF";
                say(*e, "strikes (" + attack->label + ")");
                continue;
            }
        }
        const auto there = npc_walk_to(world, actions, graph(), *e, w.walk, target, "ACT_RUN", kTooClose, time, dt);
        if (!there || *there) {
            // (As near as it gets for now: it faces them.)
            if (!there) {
                w.walk = {};
            }
            actions.loop(world, id, "ACT_IDLE", time);
            w.activity = "ACT_IDLE";
            npc_turn_to(world, *e, yaw_to(at, target), dt);
        } else {
            w.activity = "ACT_RUN";
        }
    }
    return blows;
}

} // namespace openbl::game
