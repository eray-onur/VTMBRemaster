#include "openbl/game/werewolf.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/collision.hpp"
#include "openbl/sim/npc.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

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
void clear_zone_word(sim::World& world) {
    for (const sim::EntityId id : world.find_by_class("trigger_werewolf_zone")) {
        if (auto* z = dynamic_cast<sim::WerewolfZone*>(world.entity(id))) {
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

// The floor under a point (GetHintGroundpoint: the hint dropped to the floor).
formats::Vec3 ground_point(const sim::World& world, sim::EntityId id, const formats::Vec3& p) {
    const sim::Trace t = world.trace({p[0], p[1], p[2] + 8.0f}, {p[0], p[1], p[2] - 256.0f}, {0, 0, 0}, {0, 0, 0},
                                     kWorld, id);
    return !t.start_solid && t.fraction < 1.0f ? t.end : p;
}

// What a hint's target_name names: the hint it opens (GetForwardHintForHint)
// or the point_target it leads to (GetHintEndEntity).
const sim::Entity* end_entity(const sim::World& world, const sim::WerewolfHint& h) {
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

float hint_yaw(const sim::Entity& h) {
    float p = 0, y = 0, r = 0;
    std::sscanf(std::string(h.value("angles")).c_str(), "%f %f %f", &p, &y, &r);
    return y;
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

const MeleeAttack* Werewolf::pick_attack(const sim::World& world, sim::EntityId id, Wolf& w, const sim::Entity& e,
                                         const formats::Vec3& target, std::mt19937& rng) {
    // The troika melee's choice (ChooseMeleeAttackSequence, 0x10347180; as
    // game::NpcCombat makes it): of its attacks, those made from this
    // distance (origin to the victim's middle, over the ground), whose own
    // movement nothing but the victim stops, and whose swing passes through
    // where the victim stands; one by their weights.
    if (!w.moves_read) {
        w.moves = MeleeMoves::load(files_, formats::normalize_game_path(e.value("model")), "WEREWOLF");
        w.moves_read = true;
    }
    const formats::Vec3 at = e.position();
    const float distance = flat(at, target);
    const float dz = target[2] - at[2];
    const float yaw = yaw_to(at, target) / kDegrees;
    const sim::NpcHull hull = sim::npc_hull(e);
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

void Werewolf::begin_finale(sim::World& world, NpcActions& actions, sim::EntityId id, Wolf& w, float time) {
    // TASK_VWEREWOLF_DEATH_FINALE (StartTask 0x103cda62): death_finale, not
    // solid, OnBeginCrushAnimation (the activator its enemy).
    sim::Entity* e = world.entity(id);
    const sim::Player* p = world.player();
    w.fighter.stop();
    w.walk = {};
    w.move_hint = w.break_hint = sim::kNoEntity;
    w.doing = Doing::Finale;
    w.activity = "ACT_DEATH_FINALE";
    const auto info = actions.sequence(world, id, "ACT_DEATH_FINALE");
    actions.play(world, id, {"ACT_DEATH_FINALE"}, time, std::nullopt, false);
    w.finale_end = time + (info ? info->duration : 6.4f);
    if (e) {
        e->set_value("small_hull", "0");
        e->fire_output(world, "OnBeginCrushAnimation", p ? p->id() : sim::kNoEntity);
        say(*e, "dies (death_finale)");
    }
}

bool Werewolf::has_path(const sim::World& world, sim::EntityId id, const formats::Vec3& from,
                        const formats::Vec3& to) const {
    // Within its tolerance it is there already (it snaps to a hint from
    // that far: TASK_SET_TOLERANCE_DISTANCE).
    if (flat(from, to) <= kHintTolerance && std::abs(from[2] - to[2]) <= 40.0f) {
        return true;
    }
    if (NavGraph::clear(world, id, from, to)) {
        return true;
    }
    return graph_ && !graph_->path(world, id, from, to).empty();
}

bool Werewolf::valid_move_hint(const sim::World& world, const Wolf& w, const sim::WerewolfHint& h, int door_state,
                               float time) const {
    // IsValidMoveHint (0x103d8060): enabled, one of its types (not
    // WINDOW_LEAP: FValidateHintType, 0x103d7ce0), never BREAK_ZONE or
    // FILTHY_CHEATER; DEATH_SEQUENCE only with the doors open; ROOF_EGRESS
    // only to teleport (to come); its end there; not used lately.
    const HintType t = h.type();
    if (!h.enabled() || t == HintType::None || t == HintType::WindowLeap || t == HintType::BreakZone ||
        t == HintType::FilthyCheater) {
        return false;
    }
    if (t == HintType::RoofEgress) {
        const sim::Entity* end = end_entity(world, h);
        const sim::Player* p = world.player();
        if (!w.can_teleport || !end || !p || player_sees(world, *p, end->position())) {
            return false;
        }
    }
    if (t == HintType::DeathSequence && door_state != 2) {
        return false;
    }
    if (!end_entity(world, h)) {
        return false;
    }
    const auto lock = w.locked.find(h.id());
    return lock == w.locked.end() || time >= lock->second;
}

sim::EntityId Werewolf::imperative_move_hint(const sim::World& world, sim::EntityId id, std::uint32_t zones,
                                             int state) const {
    // IsImperativeMoveHint (0x103d2070): the level's hard-coded routes.
    const sim::Entity* e = world.entity(id);
    if (!e) {
        return sim::kNoEntity;
    }
    const formats::Vec3 at = e->position();
    const bool open = doors_open_enough(world, state);
    const auto usable = [&](std::string_view name, HintType type, bool need_path) -> sim::EntityId {
        const sim::WerewolfHint* h = hint_named(world, name);
        if (!h || !h->enabled() || h->type() != type) {
            return sim::kNoEntity;
        }
        if (need_path && !has_path(world, id, at, ground_point(world, id, h->position()))) {
            return sim::kNoEntity;
        }
        return h->id();
    };
    const auto first = [&](std::initializer_list<std::pair<const char*, HintType>> list, bool need_path) {
        for (const auto& [name, type] : list) {
            if (const sim::EntityId h = usable(name, type, need_path); h != sim::kNoEntity) {
                return h;
            }
        }
        return sim::kNoEntity;
    };
    // 1. On the platform, the player not: out through the doors to a player
    // outside if they are open enough, else down off it.
    if ((zones & zone::WolfOnPlatform) && !(zones & zone::PlayerOnPlatform)) {
        if ((zones & zone::PlayerOutside) && open) {
            return usable("obs_door_squeeze_hint", HintType::ObsDoorSqueeze, false);
        }
        return first({{"platform_jumpdown_hint", HintType::JumpDown}}, false);
    }
    // 2. The player in the bathroom: through its wall or door.
    if (zones & zone::PlayerInBathroom) {
        if (const sim::EntityId h = first({{"wall_b_1_breakthrough_r", HintType::SmashDoorRight},
                                           {"wall_b_1_breakthrough_f", HintType::SmashDoorFront},
                                           {"wall_b_1_breakthrough_l", HintType::SmashDoorLeft},
                                           {"wall_b_1_squeeze_right", HintType::SqueezeRight},
                                           {"wall_b_1_squeeze_front", HintType::SqueezeFront},
                                           {"wall_b_1_squeeze_left", HintType::SqueezeLeft},
                                           {"door_b_5_breakthrough", HintType::SmashDoorFront},
                                           {"door_b_5_squeeze_front", HintType::SqueezeFront}},
                                          true);
            h != sim::kNoEntity) {
            return h;
        }
    }
    // 3. The player in the station: through its door.
    if (zones & zone::PlayerInStation) {
        if (const sim::EntityId h = first({{"tramdoor_b_1_breakthrough_f", HintType::SmashDoorFront},
                                           {"tramdoor_b_1_squeeze_front", HintType::SqueezeFront},
                                           {"tramdoor_a_1_squeeze_right", HintType::SqueezeRight},
                                           {"tramdoor_a_1_squeeze_front", HintType::SqueezeFront},
                                           {"tramdoor_a_1_squeeze_left", HintType::SqueezeLeft}},
                                          true);
            h != sim::kNoEntity) {
            return h;
        }
    }
    // 4. The player on the platform, it not: up onto it; with the doors
    // open enough, to the death hint, or a jump onto the platform; with them
    // shut, the archways round to it.
    if ((zones & zone::PlayerOnPlatform) && !(zones & zone::WolfOnPlatform)) {
        if (const sim::EntityId h = first({{"platform_jump_up_hint", HintType::JumpUp}}, true); h != sim::kNoEntity) {
            return h;
        }
        if (open) {
            if (const sim::EntityId h = first({{"death_hint", HintType::DeathSequence}}, true); h != sim::kNoEntity) {
                return h;
            }
            return first({{"jump_to_platform_hint_1", HintType::JumpToEndpoint},
                          {"jump_to_platform_hint_2", HintType::JumpToEndpoint}},
                         false);
        }
        return first({{"archway_a_5_squeeze_front", HintType::SqueezeFront},
                      {"archway_b_6_squeeze_front", HintType::SqueezeFront}},
                     false);
    }
    return sim::kNoEntity;
}

sim::EntityId Werewolf::find_move_hint(const sim::World& world, sim::EntityId id, const Wolf& w,
                                       const sim::Player& player, std::uint32_t zones, int state, float time) const {
    // FindMoveHint (0x103d2a10): an imperative hint at once; else a valid
    // one it can reach whose far side leads on to the player. (The
    // original's ranking was not decoded: OpenBL's, the nearest by the way
    // there and on from its end to the player.)
    if (const sim::EntityId h = imperative_move_hint(world, id, zones, state); h != sim::kNoEntity) {
        const auto lock = w.locked.find(h);
        if (lock == w.locked.end() || time >= lock->second) {
            return h;
        }
    }
    const sim::Entity* e = world.entity(id);
    if (!e) {
        return sim::kNoEntity;
    }
    const formats::Vec3 at = e->position(), target = player.feet();
    sim::EntityId best = sim::kNoEntity;
    float best_score = 1e30f;
    for (const sim::EntityId hid : world.find_by_class("info_node_werewolf_hint")) {
        const sim::WerewolfHint* h = hint_of(world, hid);
        if (!h || !valid_move_hint(world, w, *h, state, time)) {
            continue;
        }
        // Its far side: the end its chain comes to (a smash opens a squeeze,
        // which leads to its endpoint).
        const sim::Entity* end = end_entity(world, *h);
        for (int k = 0; k < 4 && end; ++k) {
            const auto* next = dynamic_cast<const sim::WerewolfHint*>(end);
            if (!next) {
                break;
            }
            const sim::Entity* after = end_entity(world, *next);
            if (!after) {
                break;
            }
            end = after;
        }
        if (!end) {
            continue;
        }
        const formats::Vec3 hint_at = ground_point(world, id, h->position());
        const formats::Vec3 far_side = ground_point(world, id, end->position());
        const float score = flat(at, hint_at) + flat(far_side, target);
        if (score >= best_score || flat(far_side, target) >= flat(at, target)) {
            continue; // No nearer the player for it.
        }
        if (!has_path(world, id, at, hint_at)) {
            continue;
        }
        best = hid;
        best_score = score;
    }
    return best;
}

bool Werewolf::start_hint_move(sim::World& world, NpcActions& actions, sim::EntityId id, Wolf& w,
                               sim::WerewolfHint& h, float time, std::mt19937& rng) {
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
        const bool quick = std::uniform_real_distribution<float>(0.0f, 100.0f)(rng) < kFastBreakChance;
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
    case HintType::FilthyCheater: act = std::uniform_int_distribution<int>(0, 1)(rng) ? "ACT_SNIFFING" : "ACT_SEARCH"; break;
    case HintType::ObsDoorSqueeze: act = "ACT_OBS_DOOR_SQUEEZE"; break;
    default: return false;
    }
    sim::Entity* e = world.entity(id);
    const auto info = actions.sequence(world, id, act);
    if (!e || !info) {
        return false;
    }
    e->set_value("small_hull", "1"); // UpdateFakeHull: through the opening on its small hull.
    e->place(world, ground_point(world, id, h.position()), hint_yaw(h));
    actions.play(world, id, {act}, time);
    w.activity = act;
    w.move_hint = h.id();
    w.until = time + info->duration;
    say(*e, "plays " + act + " at " + name_of(h));
    return true;
}

void Werewolf::finish_special_move(sim::World& world, sim::EntityId id, Wolf& w, float time, float lock) {
    // FINISH_SPECIAL_MOVE: the hint locked, the zone word cleared, no move
    // hint, its own hull again.
    if (w.move_hint != sim::kNoEntity) {
        w.locked[w.move_hint] = time + lock;
        w.last_move_hint = w.move_hint;
    }
    w.move_hint = sim::kNoEntity;
    clear_zone_word(world);
    if (sim::Entity* e = world.entity(id)) {
        e->set_value("small_hull", "0");
    }
    w.doing = Doing::Hunt;
    w.next_think = time;
    w.walk = {};
}

void Werewolf::after_hint_move(sim::World& world, NpcActions& actions, sim::EntityId id, Wolf& w, float time,
                               std::mt19937& rng) {
    // SnapToAnimationPoint, then DO_MOVEMENT_ACTIVITY_FOLLOWUP: the hint
    // unlocked and remembered, locked 3 s; then on through the hint its
    // target_name names, if it names one (a smash opens a squeeze).
    sim::Entity* e = world.entity(id);
    sim::WerewolfHint* h = hint_of(world, w.move_hint);
    if (!e || !h) {
        finish_special_move(world, id, w, time, kHintLock);
        return;
    }
    const sim::Entity* end = end_entity(world, *h);
    w.locked[h->id()] = time + (h->type() == HintType::FenceLeap ? kJumpLock : kHintLock);
    w.last_move_hint = h->id();
    if (h->type() == HintType::RoofEgress) {
        // Out by the roof: TeleportOut, then DO_TELEPORT.
        finish_special_move(world, id, w, time, kHintLock);
        teleport_out(world, actions, id, w, time);
        return;
    }
    if (auto* next = end ? hint_of(world, end->id()) : nullptr; next && next != h) {
        if (start_hint_move(world, actions, id, w, *next, time, rng)) {
            return;
        }
    }
    // (Where its move ends: the original snaps to its animation's end;
    // OpenBL puts it at the hint's endpoint, where its root motion leaves
    // off in the maps' layout, for the climbs and drops the motion keeps flat.)
    if (end && !dynamic_cast<const sim::WerewolfHint*>(end)) {
        const formats::Vec3 to = ground_point(world, id, end->position());
        if (std::abs(to[2] - e->position()[2]) > 18.0f) {
            e->place(world, to, e->yaw());
        }
    }
    finish_special_move(world, id, w, time, kHintLock);
}

bool Werewolf::player_sees(const sim::World& world, const sim::Player& player, const formats::Vec3& point) {
    const formats::Vec3 eye = player.eye();
    const float yaw = player.facing() / kDegrees;
    const float dx = point[0] - eye[0], dy = point[1] - eye[1];
    const float length = std::hypot(dx, dy);
    if (length > 1.0f && (dx * std::cos(yaw) + dy * std::sin(yaw)) / length < 0.5f) {
        return false;
    }
    const sim::Trace t = world.trace(eye, point, {0, 0, 0}, {0, 0, 0}, kWorld, player.id());
    return !t.start_solid && t.fraction >= 0.99f;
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

void Werewolf::teleport_out(sim::World& world, NpcActions& actions, sim::EntityId id, Wolf& w, float time) {
    // TeleportOut (0x103d4a60): hidden and not solid, its hints cleared,
    // the zone word cleared, OnTeleportOut.
    sim::Entity* e = world.entity(id);
    if (!e) {
        return;
    }
    w.fighter.stop();
    w.walk = {};
    w.move_hint = w.break_hint = sim::kNoEntity;
    w.run_goal.reset();
    w.out = true;
    w.out_at = time;
    w.doing = Doing::Out;
    actions.stop(world, id);
    e->set_value("small_hull", "0");
    // CBaseEntity::Hide (0x1009d2a0, the virtual 0x108): EF_NODRAW, not
    // m_bScriptHidden, so the map's inputs still reach it. (Until 2026-12-18
    // OpenBL sent itself ScriptHide through its class's input alone, which
    // has none: it never vanished.)
    e->show(world, false, false);
    clear_zone_word(world);
    e->fire_output(world, "OnTeleportOut", id);
    say(*e, "teleports out");
}

sim::EntityId Werewolf::find_teleport_hint(const sim::World& world, sim::EntityId id, const Wolf& w,
                                           const sim::Player& player, std::uint32_t zones, int state,
                                           float time) const {
    // IsImperativeTeleportHint (0x103d3360): the anti-cheese for a player
    // hiding where it cannot path.
    const auto named = [&](std::string_view name, HintType type) -> sim::EntityId {
        const sim::WerewolfHint* h = hint_named(world, name);
        return h && h->enabled() && h->type() == type ? h->id() : sim::kNoEntity;
    };
    const auto either = [&](sim::EntityId a, sim::EntityId b) { return a != sim::kNoEntity ? a : b; };
    if (zones & zone::PlayerInBathroom) {
        if (const sim::EntityId h = either(named("cheater_outside_hint_2", HintType::FilthyCheater),
                                           named("shard_hint_3", HintType::RoofJumpDown));
            h != sim::kNoEntity) {
            return h;
        }
    }
    if (zones & zone::PlayerInStation) {
        if (const sim::EntityId h = named("cheater_outside_hint_3", HintType::FilthyCheater); h != sim::kNoEntity) {
            return h;
        }
    }
    if (zones & zone::PlayerOnPlatform) {
        if (state == 0 || state == 1) {
            if (const sim::EntityId h = either(named("skylight_2_teleports", HintType::RoofJumpDown),
                                               named("fulldoor_a_3_breakthrough_f", HintType::SmashDoorFront));
                h != sim::kNoEntity) {
                return h;
            }
        } else {
            if (const sim::EntityId h = named("cheater_outside_hint_1", HintType::FilthyCheater); h != sim::kNoEntity) {
                return h;
            }
            for (const char* name : {"jump_to_platform_hint_1", "jump_to_platform_hint_2"}) {
                const sim::EntityId h = named(name, HintType::JumpToEndpoint);
                if (h != sim::kNoEntity && !player_sees(world, player, world.entity(h)->position())) {
                    return h;
                }
            }
        }
    }
    // Else (IsValidTeleportHint, 0x103d8300): enabled, one of its types but
    // the jumps, stairs and roof exits (15011 to 15016), on the player's side
    // (inside or outside: its group), its end there, not used lately. Ranked
    // by GetHintTeleportPriority (the roof drops 1, the front smashes 2, the
    // side smashes 3) and nearness to the player. (The original's ranking
    // was read only in part: OpenBL takes the highest priority, then the
    // nearest, out of the player's sight, with a way on to them; after 25 s
    // out the way is not asked.)
    const bool inside = (zones & zone::PlayerInside) != 0;
    const bool relaxed = time - w.out_at >= kForceTeleportInTime;
    const formats::Vec3 target = player.feet();
    sim::EntityId best = sim::kNoEntity;
    int best_priority = -1;
    float best_distance = 1e30f;
    for (const sim::EntityId hid : world.find_by_class("info_node_werewolf_hint")) {
        const sim::WerewolfHint* h = hint_of(world, hid);
        if (!h || !h->enabled()) {
            continue;
        }
        const int t = static_cast<int>(h->type());
        if (h->type() == HintType::None || h->type() == HintType::WindowLeap || (t >= 15011 && t <= 15016)) {
            continue;
        }
        if ((h->group() == 1) != inside || !end_entity(world, *h)) {
            continue;
        }
        if (const auto lock = w.locked.find(hid); lock != w.locked.end() && time < lock->second) {
            continue;
        }
        const formats::Vec3 at = h->position();
        if (player_sees(world, player, at)) {
            continue;
        }
        const int priority = h->type() == HintType::RoofJumpDown     ? 1
                             : h->type() == HintType::SmashDoorFront ? 2
                             : (h->type() == HintType::SmashDoorLeft || h->type() == HintType::SmashDoorRight) ? 3
                                                                                                               : 0;
        const float distance = flat(at, target);
        if (priority < best_priority || (priority == best_priority && distance >= best_distance)) {
            continue;
        }
        if (!relaxed) {
            const sim::Entity* end = end_entity(world, *h);
            const formats::Vec3 from = ground_point(world, id, end->position());
            if (!dynamic_cast<const sim::WerewolfHint*>(end) && !has_path(world, id, from, target)) {
                continue;
            }
        }
        best = hid;
        best_priority = priority;
        best_distance = distance;
    }
    return best;
}

void Werewolf::choose(sim::World& world, NpcActions& actions, sim::Player& player, sim::EntityId id, Wolf& w,
                      std::uint32_t zones, float time, std::mt19937& rng) {
    sim::Entity* e = world.entity(id);
    if (!e) {
        return;
    }
    const int state = door_state(*e);
    const formats::Vec3 at = e->position(), target = player.feet();
    // CAN_TELEPORT (0x103cc0d0): unseen by the player 4 s, and far enough off;
    // ShouldPursueEnemy (0x103cf5f0): the player on the platform, or seen in
    // the last 3 s, or within 800 units. Not pursuing, it retreats
    // (RETREATING): out of sight it teleports out, else off to a node.
    const float unseen = time - w.last_seen, distance = flat(at, target);
    w.can_teleport = unseen >= kTeleportOutTime && distance >= kTeleportMinDistance;
    const bool pursue = (zones & zone::PlayerOnPlatform) || unseen < kPursuitUnseen || distance <= kPursuitDistance;
    if (w.can_teleport) {
        teleport_out(world, actions, id, w, time);
        return;
    }
    if (!pursue) {
        if (w.doing != Doing::RunToTeleport) {
            w.doing = Doing::RunToTeleport;
            w.run_goal.reset();
            w.walk = {};
            say(*e, "retreats");
        }
        return;
    }
    // ENEMY_UNREACHABLE (0x103cc320): sticky until a way to the player is
    // found; turning unreachable with no special move to make, it plays
    // its unreachable fidget next.
    const bool was = w.unreachable;
    w.unreachable = !has_path(world, id, at, target);
    // SHOULD_BREAKHINT (0x103cc450): the player on breakable stairs, their
    // zone's target a stairs hint it can reach.
    w.break_hint = sim::kNoEntity;
    if (zones & zone::PlayerOnBreakable) {
        for (const sim::EntityId zid : world.find_by_class("trigger_werewolf_zone")) {
            const auto* z = dynamic_cast<const sim::WerewolfZone*>(world.entity(zid));
            if (!z || z->zone_type() != 2 || !(z->reports() & zone::PlayerOnBreakable)) {
                continue;
            }
            const sim::WerewolfHint* h = hint_named(world, z->target_name());
            if (h && h->enabled() && h->type() == HintType::BreakZone &&
                has_path(world, id, at, ground_point(world, id, h->position()))) {
                w.break_hint = h->id();
            }
        }
    }
    // CAN_SPECIAL_MOVE (0x103cc5c0): the death hint dropped when the doors
    // shut; a hint kept while imperative or still to be reached; with none,
    // a new one while the player cannot be reached.
    if (const sim::WerewolfHint* h = hint_of(world, w.move_hint)) {
        const bool death = h->type() == HintType::DeathSequence;
        const bool keep = (!death || doors_open_enough(world, state)) && h->enabled() &&
                          (imperative_move_hint(world, id, zones, state) == h->id() ||
                           has_path(world, id, at, ground_point(world, id, h->position())));
        if (!keep) {
            w.move_hint = sim::kNoEntity;
        }
    } else {
        w.move_hint = sim::kNoEntity;
    }
    if (w.move_hint == sim::kNoEntity && w.unreachable) {
        w.move_hint = find_move_hint(world, id, w, player, zones, state, time);
        if (!was && w.move_hint == sim::kNoEntity) {
            w.show_unreachable = true;
        }
    }
    if (!w.unreachable && imperative_move_hint(world, id, zones, state) == sim::kNoEntity) {
        w.move_hint = sim::kNoEntity;
    }
    // SelectSchedule (0x103cee70), COMBAT and HUNTING.
    if (w.break_hint != sim::kNoEntity && !(zones & zone::WolfOnPlatform)) {
        w.doing = Doing::Break;
        w.phase = 0;
        w.walk = {};
        say(*e, "goes to break the stairs under the player");
        return;
    }
    if (w.show_unreachable) {
        // SCHED_VWEREWOLF_UNREACHABLE: stop, face the player, roar (or sniff
        // and search where it cannot stand tall).
        w.show_unreachable = false;
        std::string act = "ACT_ROAR_LONG";
        if (zones & zone::NoTallAnims) {
            act = std::uniform_int_distribution<int>(0, 1)(rng) ? "ACT_SNIFFING" : "ACT_SEARCH";
        }
        const auto info = actions.sequence(world, id, act);
        if (info) {
            e->face(world, yaw_to(at, target));
            actions.play(world, id, {act}, time, std::nullopt, false);
            w.activity = act;
            w.until = time + info->duration;
            w.doing = Doing::Unreachable;
            say(*e, "cannot reach the player (" + act + ")");
            return;
        }
    }
    if (w.move_hint != sim::kNoEntity) {
        const sim::WerewolfHint* h = hint_of(world, w.move_hint);
        w.doing = h && h->type() == HintType::DeathSequence     ? Doing::DeathHint
                  : h && h->type() == HintType::ObsDoorSqueeze  ? Doing::ObsDoor
                  : h && h->type() == HintType::JumpToEndpoint  ? Doing::Jump
                                                                : Doing::RunToHint;
        w.phase = 0;
        w.walk = {};
        say(*e, "goes to " + (h ? name_of(*h) : std::string("a hint")));
        return;
    }
    if (w.unreachable) {
        // RUN_TO_TELEPORT: off out of the player's sight to teleport.
        if (w.doing != Doing::RunToTeleport) {
            w.doing = Doing::RunToTeleport;
            w.run_goal.reset();
            w.walk = {};
            say(*e, "runs off to teleport");
        }
        return;
    }
    w.doing = Doing::Hunt;
}

std::vector<NpcBlow> Werewolf::update(sim::World& world, NpcActions& actions, sim::Player& player, float time,
                                      float dt, std::mt19937& rng, const std::function<bool(sim::EntityId)>& taken) {
    std::vector<NpcBlow> blows;
    if (!weapon_) {
        if (const sim::Rules* rules = world.rules()) {
            if (const auto item = rules->item_defs.find("item_w_werewolf_attacks");
                item != rules->item_defs.end() && !item->second.activations.empty()) {
                weapon_ = sim::MeleeWeapon::from_activation(item->second.activations[item->second.primary()]);
            }
        }
    }
    const formats::Vec3 target = player.feet();
    const formats::Vec3 lo{target[0] + player.mins()[0], target[1] + player.mins()[1], target[2] + player.mins()[2]};
    const formats::Vec3 hi{target[0] + player.maxs()[0], target[1] + player.maxs()[1], target[2] + player.maxs()[2]};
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
                e->fire_output(world, "OnFinishCrushAnimation", player.id());
            }
            continue;
        }
        // Teleported out (DO_TELEPORT): it waits werewolf_teleport_in_time,
        // then looks for a hint each think (QUERY_TELEPORT); TeleportIn
        // (0x103d4d60): at the hint, shown and solid, seen now, OnTeleportIn;
        // then the hint's own move (a cheater hint has none).
        if (w.out && w.doing == Doing::Out) {
            if (time >= w.out_at + kTeleportInTime && time >= w.next_think) {
                w.next_think = time + kThink;
                sim::WerewolfHint* h =
                    hint_of(world, find_teleport_hint(world, id, w, player, zones, door_state(*e), time));
                if (h) {
                    w.out = false;
                    e->place(world, ground_point(world, id, h->position()), hint_yaw(*h));
                    // CBaseEntity::Unhide (0x1009d380, the virtual 0x10c):
                    // EF_NODRAW cleared; a ScriptHidden one stays hidden.
                    if (!e->script_hidden()) {
                        e->show(world, true);
                    }
                    w.last_seen = time;
                    e->fire_output(world, "OnTeleportIn", id);
                    say(*e, "teleports in at " + name_of(*h));
                    w.locked[h->id()] = time + kTeleportLock;
                    if (h->type() != HintType::FilthyCheater &&
                        start_hint_move(world, actions, id, w, *h, time, rng)) {
                        w.doing = Doing::SpecialMove;
                    } else {
                        if (h->type() == HintType::FilthyCheater) {
                            // Its sniff or search there.
                            const char* act = std::uniform_int_distribution<int>(0, 1)(rng) ? "ACT_SNIFFING" : "ACT_SEARCH";
                            const auto info = actions.sequence(world, id, act);
                            actions.play(world, id, {act}, time, std::nullopt, false);
                            w.activity = act;
                            w.until = time + (info ? info->duration : 2.0f);
                            w.doing = Doing::Unreachable;
                        } else {
                            w.doing = Doing::Hunt;
                        }
                    }
                }
            }
            continue;
        }
        // Hidden (StartHidden until the cutscene's end unhides it): nothing.
        if (e->hidden() || e->think_disabled() || (taken && taken(id))) {
            if (w.doing != Doing::None) {
                w.fighter.stop();
                w.walk = {};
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
            teleport_out(world, actions, id, w, time);
            continue;
        }
        // The last time the player could see it (its Bip01, about its middle).
        {
            const formats::Vec3 p = e->position();
            if (player_sees(world, player, {p[0], p[1], p[2] + 55.0f})) {
                w.last_seen = time;
            }
        }
        // The trap (UpdateConditionDeathTriggered, 0x103cc890): reaching in
        // (ACT_DEATH_ATTACK) as the doors close on it. OnConditionDeathTriggered,
        // then its death (OnDeath fires at once, as there), and the finale.
        if (w.doing == Doing::DeathHint && w.activity == "ACT_DEATH_ATTACK" && door_state(*e) == 1) {
            e->fire_output(world, "OnConditionDeathTriggered", player.id());
            say(*e, "is caught between the closing doors");
            world.hurt_npc(id, static_cast<float>(sim::hit_points(*c)) + 1000.0f, 0, player.id(), {.certain = true});
            continue;
        }
        const formats::Vec3 at = e->position();
        switch (w.doing) {
        case Doing::Attack: {
            // The attack's strikes, its own motion (the leaps), and it turns
            // to keep facing the player through it (0x102ab2b2).
            npc_turn_to(world, *e, yaw_to(at, target), dt);
            const auto v = w.fighter.root_velocity(time, e->yaw());
            if (v[0] != 0.0f || v[1] != 0.0f) {
                npc_step(world, *e, v[0] * dt, v[1] * dt);
            }
            for (const MeleeStrike& s : w.fighter.update(w.moves, time, e->position(), e->yaw())) {
                if (!w.fighter.struck(s, player.id()) && strike_meets_box(s, lo, hi)) {
                    w.fighter.mark_struck(s, player.id());
                    blows.push_back({id, w.fighter.current(), s.hit});
                }
            }
            if (!w.fighter.current()) {
                w.doing = Doing::Hunt;
                w.next_think = time;
            }
            continue;
        }
        case Doing::Unreachable:
            // PLAY_UNREACHABLE_FIDGET, then a special move toward them if
            // there is one (else its teleport, to come).
            if (time >= w.until) {
                w.doing = Doing::Hunt;
                w.next_think = time;
            }
            continue;
        case Doing::SpecialMove:
            // DO_MOVEMENT_ACTIVITY: its move's root motion until it ends.
            if (time >= w.until) {
                after_hint_move(world, actions, id, w, time, rng);
            }
            continue;
        case Doing::Break:
        case Doing::RunToHint:
        case Doing::DeathHint:
        case Doing::ObsDoor:
        case Doing::Jump: {
            sim::WerewolfHint* h = hint_of(world, w.doing == Doing::Break ? w.break_hint : w.move_hint);
            if (!h || h->removed()) {
                finish_special_move(world, id, w, time, 0.0f);
                continue;
            }
            if (w.phase == 0) {
                // Its run to the hint's ground point.
                const formats::Vec3 goal = ground_point(world, id, h->position());
                const auto there =
                    npc_walk_to(world, actions, graph(), *e, w.walk, goal, "ACT_RUN", kHintTolerance, time, dt);
                w.activity = "ACT_RUN";
                if (!there) {
                    // TaskFail: no way there; the hint locked, chosen anew.
                    say(*e, "can't reach " + name_of(*h));
                    w.locked[h->id()] = time + kHintLock;
                    w.break_hint = sim::kNoEntity;
                    finish_special_move(world, id, w, time, kHintLock);
                    w.unreachable = true;
                    continue;
                }
                if (!*there) {
                    continue;
                }
                actions.stop(world, id);
                w.walk = {};
                w.phase = 1;
                if (w.doing == Doing::RunToHint || w.doing == Doing::Break) {
                    // START_SPECIAL_MOVE (turned to the hint's yaw), then its move.
                    if (w.doing == Doing::Break) {
                        w.move_hint = sim::kNoEntity;
                    }
                    const sim::EntityId keep_break = w.break_hint;
                    if (!start_hint_move(world, actions, id, w, *h, time, rng)) {
                        finish_special_move(world, id, w, time, kHintLock);
                        continue;
                    }
                    if (w.doing == Doing::Break) {
                        // DO_BREAKHINT_ACTIVITY: the stairs hint as its event's hint.
                        w.move_hint = sim::kNoEntity;
                        w.break_hint = keep_break;
                        w.phase = 2;
                    } else {
                        w.doing = Doing::SpecialMove;
                    }
                    continue;
                }
                if (w.doing == Doing::Jump) {
                    // INIT_JUMPVARS: from here to the hint's endpoint, the
                    // apex (the climb and 100 up, or a quarter of the way
                    // across down) and its UserData higher; TASK_JUMP, TASK_LAND.
                    const sim::Entity* end = end_entity(world, *h);
                    if (!end) {
                        finish_special_move(world, id, w, time, kJumpLock);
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
                e->place(world, ground_point(world, id, h->position()), hint_yaw(*h));
                const auto info = actions.sequence(world, id, "ACT_DEATH_INTO");
                actions.play(world, id, {"ACT_DEATH_INTO"}, time, std::nullopt, false);
                w.activity = "ACT_DEATH_INTO";
                w.until = time + (info ? info->duration : 0.5f);
                continue;
            }
            if (w.doing == Doing::Break) {
                // ACT_DESTROY_STAIRS until it ends; the break hint cleared and
                // the stairs' zone bit dropped.
                if (time >= w.until) {
                    w.break_hint = sim::kNoEntity;
                    finish_special_move(world, id, w, time, kHintLock);
                }
                continue;
            }
            if (w.doing == Doing::Jump) {
                const float span = std::max(w.jump_end - w.jump_start, 1e-3f);
                const float t = std::clamp((time - w.jump_start) / span, 0.0f, 1.0f);
                if (w.phase == 1) {
                    // The arc: across at an even pace, up and down as thrown.
                    const float s = time - w.jump_start;
                    const float vz = std::sqrt(2.0f * kGravity * w.jump_apex);
                    const float z = w.jump_from[2] + vz * s - 0.5f * kGravity * s * s;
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
                    // FINISH_JUMP: locked 15 s.
                    finish_special_move(world, id, w, time, kJumpLock);
                }
                continue;
            }
            // DO_DEATH_HINT: into, the reach (its attack), out of it; DO_OBS_DOOR_HINT:
            // into, then out through the doors.
            if (time < w.until) {
                continue;
            }
            if (w.doing == Doing::DeathHint) {
                if (w.phase == 1) {
                    const auto info = actions.sequence(world, id, "ACT_DEATH_ATTACK");
                    actions.play(world, id, {"ACT_DEATH_ATTACK"}, time, std::nullopt, false);
                    w.activity = "ACT_DEATH_ATTACK";
                    w.until = time + (info ? info->duration : 1.5f);
                    w.phase = 2;
                    say(*e, "reaches in through the telescope doors");
                } else if (w.phase == 2) {
                    const auto info = actions.sequence(world, id, "ACT_DEATH_OUTOF");
                    actions.play(world, id, {"ACT_DEATH_OUTOF"}, time, std::nullopt, false);
                    w.activity = "ACT_DEATH_OUTOF";
                    w.until = time + (info ? info->duration : 0.5f);
                    w.phase = 3;
                } else {
                    finish_special_move(world, id, w, time, 0.0f);
                }
                continue;
            }
            // The obs door: its squeeze, then where it ends.
            if (w.phase == 1) {
                w.doing = Doing::SpecialMove;
                if (!start_hint_move(world, actions, id, w, *h, time, rng)) {
                    finish_special_move(world, id, w, time, kHintLock);
                }
            }
            continue;
        }
        case Doing::RunToTeleport: {
            // RUN_TO_TELEPORT: to a random node up to 5000 away
            // (GET_PATH_TO_RANDOM_NODE), until it may teleport out, or a
            // special move or a way to the player turns up.
            if (time >= w.next_think) {
                w.next_think = time + kThink;
                const Doing before = w.doing;
                choose(world, actions, player, id, w, zones, time, rng);
                if (w.doing != before && w.doing != Doing::Hunt) {
                    continue;
                }
                if (w.doing == Doing::Hunt && !w.unreachable &&
                    (zones & zone::PlayerOnPlatform || time - w.last_seen < kPursuitUnseen ||
                     flat(at, target) <= kPursuitDistance)) {
                    w.run_goal.reset();
                    break;
                }
                w.doing = Doing::RunToTeleport;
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
                w.run_goal.reset(); // (Its path done: OpenBL's, another node.)
                w.walk = {};
            }
            continue;
        }
        case Doing::Out:
            continue;
        case Doing::Hunt:
        default:
            break;
        }
        // Hunting: its choice each think; then run at the player by its
        // hull's graph, striking once an attack fits (COND_CAN_MELEE_ATTACK),
        // not across the platform's step.
        if (player.dead()) {
            actions.loop(world, id, "ACT_IDLE", time);
            w.activity = "ACT_IDLE";
            continue;
        }
        if (time >= w.next_think) {
            w.next_think = time + kThink;
            choose(world, actions, player, id, w, zones, time, rng);
            if (w.doing != Doing::Hunt) {
                continue;
            }
            const bool on_platform = (zones & (zone::PlayerOnPlatform | zone::WolfOnPlatform)) != 0;
            const bool step = on_platform && std::abs(target[2] - at[2]) > kPlatformStep;
            const formats::Vec3 middle{target[0], target[1], target[2] + (player.mins()[2] + player.maxs()[2]) * 0.5f};
            if (!step) {
                if (const MeleeAttack* attack = pick_attack(world, id, w, *e, middle, rng)) {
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
        }
        const auto there = npc_walk_to(world, actions, graph(), *e, w.walk, target, "ACT_RUN", kTooClose, time, dt);
        if (!there || *there) {
            // (No way to the player and no special move: its teleport comes
            // later; it stands facing them for now.)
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
