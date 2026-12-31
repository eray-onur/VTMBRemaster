#include "openbl/game/npc_actions.hpp"

#include "openbl/anim/animation.hpp"
#include "openbl/formats/error.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/game/melee.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/sim/collision.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/player.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace openbl::game {

namespace {

// SetMovementMultiplier's scale on an NPC (sim::Entity::common_input): its
// animations' rate and the ground they cover.
float movement_multiplier(const sim::Entity& e) {
    if (e.value("npc_frozen") == "1") {
        return 0.001f; // npc_freeze: its playback rate 0 (sim::npc_toggle_freeze).
    }
    const std::string_view v = e.value("movement_multiplier");
    if (sabbat_gunman_class(e.classname())) {
        return 1.0f; // Its own pace takes the place of a script's as each activity starts.
    }
    return v.empty() ? 1.0f : std::max(static_cast<float>(std::atof(std::string(v).c_str())), 0.001f);
}

// The NPC's own part of it: a gunman's while its sequence moves.
float own_multiplier(const sim::Entity& e, const formats::MdlFile& file, const formats::MdlSequence& sequence) {
    const float quick = own_quickness(e);
    return quick != 1.0f && anim::sequence_ground_speed(file, sequence) > kGunmanMoving ? quick : 1.0f;
}

} // namespace

bool sabbat_gunman_class(std::string_view classname) { return formats::iequals(classname, "npc_VSabbatGunman"); }

float own_quickness(const sim::Entity& e) {
    const auto* npc = dynamic_cast<const sim::Npc*>(&e);
    return std::max(sabbat_gunman_class(e.classname()) ? kGunmanSpeed : 1.0f, npc ? npc->quickness() : 1.0f);
}

float NpcActions::own_pace(sim::EntityId id) const {
    const auto it = actors_.find(id);
    return it == actors_.end() ? 1.0f : it->second.own;
}

namespace {

constexpr float kDegrees = 57.29577951308232f;

// A runner small in a pipe (docs/scripting/andrei_blood.md#the-pipes) crawls:
// its idle, fidget, walk and run are its crawling ones (CNPC_VTzimisceRunner's
// SetActivity and NPC_EarlyTranslateActivity, 0x103c3d80 and 0x103c3e10).
std::string_view crawl_activity(const sim::Entity& e, std::string_view activity) {
    if (!sim::tzimisce_runner_class(e.classname()) || e.value("small_hull") != "1") {
        return activity;
    }
    if (formats::iequals(activity, "ACT_IDLE") || formats::iequals(activity, "ACT_DISPOSITION")) {
        return "ACT_TZ_IDLE2";
    }
    if (formats::iequals(activity, "ACT_FIDGET")) {
        return "ACT_TZ_FIDGET2";
    }
    if (formats::iequals(activity, "ACT_WALK")) {
        return "ACT_TZ_WALK2";
    }
    if (formats::iequals(activity, "ACT_RUN")) {
        return "ACT_TZ_RUN2";
    }
    return activity;
}
// The cycle of the flying knockback's landing (knockback_flyinggut_land_back)
// a dead NPC stays at: lying on its back.
constexpr float kDeathHold = 30.0f / 59.0f;

float angle_to(const formats::Vec3& at, const formats::Vec3& to) {
    return std::atan2(to[1] - at[1], to[0] - at[0]) * kDegrees;
}

} // namespace

StruckSide struck_side(const formats::Vec3& at, float yaw, const formats::Vec3& from) {
    // Where `from` is against the facing, left positive.
    const float off = std::remainder(angle_to(at, from) - yaw, 360.0f);
    if (std::abs(off) <= 45.0f) {
        return StruckSide::Front;
    }
    if (std::abs(off) >= 135.0f) {
        return StruckSide::Back;
    }
    return off < 0 ? StruckSide::Right : StruckSide::Left;
}

float struck_yaw(const formats::Vec3& at, const formats::Vec3& from, StruckSide side) {
    static constexpr float kTurn[] = {0.0f, 90.0f, 180.0f, -90.0f};
    return angle_to(at, from) + kTurn[static_cast<int>(side)];
}

std::string_view knockback_direction(std::string_view activity) {
    for (std::string_view d : {"BACK", "FORWARD", "LEFT", "RIGHT"}) {
        if (activity.size() > d.size() && activity.ends_with(d) && activity[activity.size() - d.size() - 1] == '_') {
            return d;
        }
    }
    return {};
}

std::shared_ptr<const formats::MdlFile> NpcActions::model(const std::string& name) {
    const std::string path = formats::normalize_game_path(name);
    if (const auto it = files_cache_.find(path); it != files_cache_.end()) {
        return it->second;
    }
    auto file = files_.model(path); // Parsed once for everyone (vfs::GameFileSystem::model).
    files_cache_[path] = file;
    return file;
}

template <typename Fn> void NpcActions::each_sequence(const std::string& model, Fn&& fn) {
    // Depth first through the includes, as the renderer finds sequences.
    std::vector<std::string> stack{model}, seen;
    while (!stack.empty() && seen.size() < 64) {
        const std::string path = stack.back();
        stack.pop_back();
        if (std::find(seen.begin(), seen.end(), path) != seen.end()) {
            continue;
        }
        seen.push_back(path);
        const auto file = this->model(path);
        if (!file) {
            continue;
        }
        for (std::size_t i = 0; i < file->sequences.size(); ++i) {
            if (fn(file, i)) {
                return;
            }
        }
        for (auto it = file->include_models.rbegin(); it != file->include_models.rend(); ++it) {
            stack.push_back(*it);
        }
    }
}

std::optional<NpcActions::Sequence> NpcActions::find(const std::string& model, std::string_view activity) {
    // A flying knockback: OpenBL's choice of its sequences first.
    if (const std::string_view label = flight_sequence(activity); !label.empty()) {
        if (auto s = find(model, label)) {
            return s;
        }
    }
    std::string lower(activity);
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    const auto key = std::pair(model, std::move(lower));
    if (const auto it = found_.find(key); it != found_.end()) {
        return it->second;
    }
    std::optional<Sequence> found;
    each_sequence(model, [&](const std::shared_ptr<const formats::MdlFile>& file, std::size_t i) {
        const formats::MdlSequence& s = file->sequences[i];
        if (s.animation >= 0 && (formats::iequals(s.activity_name, activity) || formats::iequals(s.label, activity))) {
            found = Sequence{file, i, anim::sequence_duration(*file, s),
                             formats::iequals(s.activity_name, activity) ? s.activity_name : std::string()};
            return true;
        }
        return false;
    });
    found_.emplace(key, found);
    return found;
}

std::vector<std::string> weapon_tables(std::string_view suffix) {
    // The tables' runs in vampire.dll's data (an ACT_IDLE row each,
    // 0x10666e5c to 0x10678000 for the melee weapons, 0x105b6d64 on for the
    // guns): one weapon class's tables lie 0x534 bytes apart.
    struct Chain {
        std::string_view weapon;
        std::array<std::string_view, 3> then;
    };
    static constexpr Chain kChains[] = {
        {"BASEBALLBAT", {"MELEESHARED_ONEHAND", "KATANA"}},
        {"KATANA", {"MELEESHARED_ONEHAND", "BASEBALLBAT"}},
        {"BUSHHOOK", {"MELEESHARED_TWOHAND", "SLEDGEHAMMER"}},
        {"SLEDGEHAMMER", {"MELEESHARED_TWOHAND", "BUSHHOOK"}},
        {"KNIFE", {"MELEESHARED_ONEHAND"}},
        {"TIREIRON", {"MELEESHARED_ONEHAND"}},
        {"CLAWS", {"MELEESHARED_ONEHAND"}},
        {"CLAW", {"MELEESHARED_ONEHAND"}},
        {"FISTS", {"MELEESHARED_ONEHAND"}},
        {"FIST", {"MELEESHARED_ONEHAND"}},
        {"CHANG_CLAW", {"CLAWS", "MELEESHARED_ONEHAND"}},
        {"CHANG_BLADE", {"KATANA", "MELEESHARED_ONEHAND", "BASEBALLBAT"}},
        {"SMITH", {"PISTOL"}},
        {"GLOCK", {"PISTOL"}},
        {"ANACONDA", {"PISTOL"}},
        {"DESERTEAGLE", {"PISTOL"}},
        {"M37", {"TWOHANDED"}},
        {"REM700", {"TWOHANDED"}},
        {"STEYR", {"TWOHANDED"}},
        {"SUPERSHOTGUN", {"TWOHANDED"}},
        {"CROSSBOW", {"TWOHANDED"}},
        {"ENFIELD", {"TWOHANDED"}}, // OpenBL's: its tables were not found.
    };
    std::vector<std::string> out{std::string(suffix)};
    for (const Chain& c : kChains) {
        if (formats::iequals(c.weapon, suffix)) {
            for (const std::string_view t : c.then) {
                if (!t.empty()) {
                    out.emplace_back(t);
                }
            }
            break;
        }
    }
    return out;
}

void NpcActions::arm(sim::EntityId id, std::string suffix) {
    if (suffix.empty()) {
        armed_.erase(id);
    } else {
        armed_[id] = std::move(suffix);
    }
}

std::optional<NpcActions::Sequence> NpcActions::find_for(const sim::Entity& e, const std::string& model,
                                                         std::string_view activity) {
    activity = crawl_activity(e, activity);
    const sim::EntityId id = e.id();
    const auto armed = armed_.find(id);
    if (armed != armed_.end() && activity.size() > 4 && formats::iequals(activity.substr(0, 4), "ACT_")) {
        const std::string& suffix = armed->second;
        const auto ends_with = [&](std::string_view tail) {
            return activity.size() > tail.size() &&
                   formats::iequals(activity.substr(activity.size() - tail.size()), tail);
        };
        // Not one that names a weapon already. The weapons' tables give
        // ACT_AIM as their ACT_READY; the rest take the suffix (some models
        // name the fists' and claws' in the plural), then the suffixes of
        // the tables the weapon falls back on, in their order.
        const std::vector<std::string> tables = weapon_tables(suffix);
        const bool named = std::any_of(tables.begin(), tables.end(), [&](const std::string& t) {
            return ends_with("_" + t) || ends_with("_" + t + "S");
        });
        if (!named) {
            const std::string base = formats::iequals(activity, "ACT_AIM") ? "ACT_READY" : std::string(activity);
            for (std::size_t k = 0; k < tables.size(); ++k) {
                if (auto s = find(model, base + "_" + tables[k])) {
                    return s;
                }
                if (k == 0) {
                    if (auto s = find(model, base + "_" + tables[k] + "S")) {
                        return s;
                    }
                }
            }
        }
    }
    if (auto s = find(model, activity)) {
        return s;
    }
    // A choreographed scene's extra animation models (LookupSequence, 0x1008f7b0).
    if (const auto extra = extra_models_.find(id); extra != extra_models_.end()) {
        for (const std::string& m : extra->second) {
            if (auto s = find(m, activity)) {
                return s;
            }
        }
    }
    // None for ACT_RUN: ACT_WALK (ResolveActivityToSequence, 0x1027232e). A
    // runner's model tags its run ACT_WALK and has no ACT_RUN.
    if (formats::iequals(activity, "ACT_RUN")) {
        return find_for(e, model, "ACT_WALK");
    }
    return std::nullopt;
}

std::string NpcActions::weapon_activity(const sim::World& world, sim::EntityId id, std::string_view activity) {
    const sim::Entity* e = world.entity(id);
    if (!e || !armed_.contains(id)) {
        return {};
    }
    const std::string model = formats::normalize_game_path(e->value("model"));
    const auto translated = find_for(*e, model, activity);
    const auto plain = find(model, activity);
    if (!translated || (plain && plain->file == translated->file && plain->index == translated->index)) {
        return {};
    }
    return translated->activity;
}

std::optional<NpcActions::SequenceInfo> NpcActions::sequence(const sim::World& world, sim::EntityId id,
                                                             std::string_view activity) {
    const sim::Entity* e = world.entity(id);
    const auto s = e ? find_for(*e, formats::normalize_game_path(e->value("model")), activity) : std::nullopt;
    if (!s) {
        return std::nullopt;
    }
    const formats::MdlSequence& seq = s->file->sequences[s->index];
    return SequenceInfo{seq.label, s->duration, (seq.flags & formats::sequence_flags::Looping) != 0};
}

std::optional<NpcActions::SequenceInfo> NpcActions::first_sequence(const sim::World& world, sim::EntityId id) {
    const sim::Entity* e = world.entity(id);
    if (!e) {
        return std::nullopt;
    }
    std::optional<SequenceInfo> first;
    each_sequence(formats::normalize_game_path(e->value("model")),
                  [&](const std::shared_ptr<const formats::MdlFile>& file, std::size_t i) {
                      const formats::MdlSequence& s = file->sequences[i];
                      first = SequenceInfo{s.label, anim::sequence_duration(*file, s),
                                           (s.flags & formats::sequence_flags::Looping) != 0};
                      return true;
                  });
    return first;
}

std::optional<NpcActions::SequenceInfo> NpcActions::heaviest(const sim::World& world, sim::EntityId id,
                                                             std::string_view activity) {
    const sim::Entity* e = world.entity(id);
    if (!e) {
        return std::nullopt;
    }
    std::optional<SequenceInfo> best;
    int weight = 0;
    each_sequence(formats::normalize_game_path(e->value("model")),
                  [&](const std::shared_ptr<const formats::MdlFile>& file, std::size_t i) {
                      const formats::MdlSequence& s = file->sequences[i];
                      if (s.animation >= 0 && formats::iequals(s.activity_name, activity) &&
                          (!best || s.activity_weight > weight)) {
                          best = SequenceInfo{s.label, anim::sequence_duration(*file, s),
                                              (s.flags & formats::sequence_flags::Looping) != 0};
                          weight = s.activity_weight;
                      }
                      return false;
                  });
    return best;
}

std::optional<NpcActions::SequenceInfo> NpcActions::weighted(const sim::World& world, sim::EntityId id,
                                                              std::string_view activity, std::mt19937& rng) {
    const sim::Entity* e = world.entity(id);
    if (!e) {
        return std::nullopt;
    }
    std::optional<SequenceInfo> pick;
    int total = 0;
    each_sequence(formats::normalize_game_path(e->value("model")),
                  [&](const std::shared_ptr<const formats::MdlFile>& file, std::size_t i) {
                      const formats::MdlSequence& s = file->sequences[i];
                      if (s.animation < 0 || !formats::iequals(s.activity_name, activity)) {
                          return false;
                      }
                      const int w = std::abs(s.activity_weight);
                      total += w;
                      if (total == 0 || std::uniform_int_distribution<int>(0, total - 1)(rng) < w) {
                          pick = SequenceInfo{s.label, anim::sequence_duration(*file, s),
                                              (s.flags & formats::sequence_flags::Looping) != 0};
                      }
                      return false;
                  });
    return pick;
}

float NpcActions::ground_speed(const sim::World& world, sim::EntityId id, std::string_view activity, float move_yaw) {
    const sim::Entity* e = world.entity(id);
    const auto s = e ? find_for(*e, formats::normalize_game_path(e->value("model")), activity) : std::nullopt;
    if (!s) {
        return 0.0f;
    }
    // A move_yaw blend's animation for the way it travels: forward (0) but
    // in a combat move.
    formats::MdlSequence seq = s->file->sequences[s->index];
    if (seq.grid[0] > 1 && seq.blend_end[0] > seq.blend_start[0] && !seq.blend_animations.empty()) {
        const float at = (move_yaw - seq.blend_start[0]) / (seq.blend_end[0] - seq.blend_start[0]);
        const auto row = static_cast<std::int32_t>(std::lround(at * static_cast<float>(seq.grid[0] - 1)));
        if (row >= 0 && row < seq.grid[0] && seq.blend(row, 0) >= 0) {
            seq.animation = seq.blend(row, 0);
        }
    }
    return anim::sequence_ground_speed(*s->file, seq) * movement_multiplier(*e) * own_multiplier(*e, *s->file, seq);
}

void NpcActions::set_extra_models(sim::EntityId id, std::vector<std::string> models) {
    if (models.empty()) {
        extra_models_.erase(id);
    } else {
        extra_models_[id] = std::move(models);
    }
}

std::optional<NpcActions::FoundSequence> NpcActions::find_sequence(const sim::World& world, sim::EntityId id,
                                                                   std::string_view name) {
    const sim::Entity* e = world.entity(id);
    if (!e) {
        return std::nullopt;
    }
    const auto s = find_for(*e, formats::normalize_game_path(e->value("model")), name);
    if (!s) {
        return std::nullopt;
    }
    return FoundSequence{s->file, s->index, s->duration};
}

std::optional<bool> NpcActions::loops(const sim::World& world, sim::EntityId id, std::string_view name) {
    const sim::Entity* e = world.entity(id);
    if (!e) {
        return std::nullopt;
    }
    const auto s = find_for(*e, formats::normalize_game_path(e->value("model")), name);
    if (!s) {
        return std::nullopt;
    }
    return (s->file->sequences[s->index].flags & 1) != 0;
}

bool NpcActions::has(const sim::World& world, sim::EntityId id, std::string_view activity) {
    const sim::Entity* e = world.entity(id);
    return e && find_for(*e, formats::normalize_game_path(e->value("model")), activity).has_value();
}

void NpcActions::start(Actor& actor, std::size_t step, float time) {
    actor.step = step;
    actor.started = time;
    actor.last_cycle = 0.0f;
    const Sequence& s = actor.chain[step];
    actor.playing.sequence = s.file->sequences[s.index].label;
    actor.playing.activity = s.activity;
    actor.playing.number = ++number_;
    actor.playing.from = 0.0f;
    actor.playing.hold = step + 1 == actor.chain.size() ? actor.hold : std::nullopt;
    actor.playing.rate = actor.rate;
}

void NpcActions::show(Actor& actor, const Sequence& s, float time) {
    actor.chain = {s};
    actor.step = 0;
    actor.started = time;
    actor.last_cycle = 0.0f;
    actor.playing.sequence = s.file->sequences[s.index].label;
    actor.playing.activity = s.activity;
    actor.playing.number = ++number_;
    actor.playing.from = 0.0f;
    actor.playing.hold.reset();
    actor.playing.rate = actor.rate;
}

std::array<float, 2> NpcActions::launch_speed(float attack_value) {
    const float t = attack_value * 0.1f;
    return {220.0f + (400.0f - 220.0f) * t, 200.0f + (310.0f - 200.0f) * t};
}

bool NpcActions::launch(sim::World& world, sim::EntityId id, const formats::Vec3& from, std::string_view into,
                        float attack_value, float time, std::optional<float> hold) {
    sim::Entity* e = world.entity(id);
    if (!e) {
        return false;
    }
    const std::string model = formats::normalize_game_path(e->value("model"));
    const auto first = find(model, into);
    Flight f;
    f.idle = find(model, "ACT_KNOCKBACK_FLYING_IDLE");
    f.land = find(model, "ACT_KNOCKBACK_FLYING_LAND");
    f.wall_hit = find(model, "ACT_KNOCKBACK_FLYING_WALL_HIT");
    f.wall_fall = find(model, "ACT_KNOCKBACK_FLYING_WALL_FALL");
    f.wall_land = find(model, "ACT_KNOCKBACK_FLYING_WALL_LAND");
    if (!first || !f.idle || !f.land) {
        return false;
    }
    // Away from the attacker over the ground.
    const formats::Vec3 at = e->position();
    float dx = at[0] - from[0], dy = at[1] - from[1];
    const float length = std::sqrt(dx * dx + dy * dy);
    if (length > 1e-3f) {
        dx /= length;
        dy /= length;
    } else {
        dx = -std::cos(e->yaw() / kDegrees);
        dy = -std::sin(e->yaw() / kDegrees);
    }
    const auto [ground, up] = launch_speed(attack_value);
    f.velocity = {dx * ground, dy * ground, up};
    f.last = time;
    Actor actor;
    actor.hold = hold;
    actor.knocked = actor.thrown = true;
    actor.flight = std::move(f);
    show(actor, *first, time);
    actors_[id] = std::move(actor);
    last_thrown_[id] = time;
    world.touch();
    return true;
}

std::optional<float> NpcActions::last_thrown(sim::EntityId id) const {
    const auto it = last_thrown_.find(id);
    return it == last_thrown_.end() ? std::nullopt : std::optional(it->second);
}

bool NpcActions::fly(sim::World& world, sim::Entity& e, Actor& a, float time) {
    Flight& f = *a.flight;
    // The throw's first moves, then the flight's loop (after a wall, its fall).
    const Sequence& now = a.chain.front();
    if (f.phase != Flight::Phase::Air && time - a.started >= now.duration) {
        show(a, f.phase == Flight::Phase::WallHit && f.wall_fall ? *f.wall_fall : *f.idle, a.started + now.duration);
        f.phase = Flight::Phase::Air;
        world.touch();
    }
    constexpr float kGravity = 800.0f; // sv_gravity.
    constexpr std::int32_t mask = sim::contents::Solid | sim::contents::Window | sim::contents::Grate |
                                  sim::contents::Moveable | sim::contents::MonsterClip | sim::contents::Monster;
    float dt = time - f.last;
    f.last = time;
    while (dt > 0.0f) {
        const float h = std::min(dt, 1.0f / 60.0f);
        dt -= h;
        f.velocity[2] -= kGravity * h;
        const formats::Vec3 p = e.position();
        const formats::Vec3 start{p[0], p[1], p[2] + 1.0f};
        const formats::Vec3 end{start[0] + f.velocity[0] * h, start[1] + f.velocity[1] * h,
                                start[2] + f.velocity[2] * h};
        const sim::Trace t = world.trace(start, end, sim::kNpcHullMins, sim::kNpcHullMaxs, mask, e.id());
        if (t.start_solid) {
            break;
        }
        e.place(world, {t.end[0], t.end[1], t.end[2] - 1.0f}, e.yaw());
        if (t.fraction >= 1.0f) {
            continue;
        }
        const sim::Player* player = world.player();
        const auto who = static_cast<sim::EntityId>(std::max(t.entity, 0));
        const bool into_player = player && player->id() == who;
        if ((t.contents & sim::contents::Monster) && t.entity > 0 && (into_player || world.character(who))) {
            // Into someone, who is no wall: they are thrown in turn
            // (take_bowled), and it goes on with what is left of its speed
            // past them, as Source's step clips it (OpenBL's: what the
            // original leaves it was not traced). On top of one who stays
            // where they are, it lands.
            const bool first = std::find(f.met.begin(), f.met.end(), who) == f.met.end();
            if (first) {
                f.met.push_back(who);
                const float ground = std::hypot(f.velocity[0], f.velocity[1]);
                if (!a.hold && !f.walled && ground > 1.0f && !into_player) {
                    bowled_.push_back({e.id(), who, {f.velocity[0] / ground, f.velocity[1] / ground, 0.0f}});
                }
            }
            if (first || t.normal[2] <= 0.7f) {
                const float into =
                    f.velocity[0] * t.normal[0] + f.velocity[1] * t.normal[1] + f.velocity[2] * t.normal[2];
                for (int k = 0; k < 3 && into < 0.0f; ++k) {
                    f.velocity[k] -= t.normal[k] * into;
                }
                continue;
            }
        }
        if (t.normal[2] > 0.7f && f.velocity[2] <= 0.0f) {
            // Down: the landing (on its back, or slid down a wall).
            const Sequence& land = f.walled && f.wall_land ? *f.wall_land : *f.land;
            a.flight.reset();
            show(a, land, time);
            a.playing.hold = a.hold;
            world.touch();
            return false;
        }
        if (t.normal[2] < -0.7f) {
            f.velocity[2] = std::min(f.velocity[2], 0.0f); // A ceiling.
        } else if (!f.walled) {
            // Into a wall: it stops there and drops.
            f.walled = true;
            f.velocity[0] = f.velocity[1] = 0.0f;
            if (f.wall_hit) {
                show(a, *f.wall_hit, time);
                f.phase = Flight::Phase::WallHit;
                world.touch();
            }
        } else {
            f.velocity[0] = f.velocity[1] = 0.0f;
        }
    }
    return true;
}

bool NpcActions::loop(sim::World& world, sim::EntityId id, std::string_view activity, float time,
                      float rate) {
    const sim::Entity* e = world.entity(id);
    if (!e) {
        return false;
    }
    // (A runner made small or normal again starts its other walk.)
    activity = crawl_activity(*e, activity);
    if (const auto it = actors_.find(id);
        it != actors_.end() && formats::iequals(it->second.looping, activity) &&
        it->second.multiplier == movement_multiplier(*e) && it->second.quick == own_quickness(*e)) {
        return true;
    }
    auto s = find_for(*e, formats::normalize_game_path(e->value("model")), activity);
    if (!s) {
        return false;
    }
    Actor actor;
    actor.looping = std::string(activity);
    actor.multiplier = movement_multiplier(*e);
    actor.quick = own_quickness(*e);
    actor.own = own_multiplier(*e, *s->file, s->file->sequences[s->index]);
    actor.rate = (rate > 0.0f ? rate : 1.0f) * actor.multiplier * actor.own;
    actor.chain.push_back(std::move(*s));
    start(actor, 0, time);
    actors_[id] = std::move(actor);
    world.touch();
    return true;
}

bool NpcActions::restart_loop(sim::World& world, sim::EntityId id, std::string_view activity, float time,
                              float rate) {
    const auto it = actors_.find(id);
    if (it == actors_.end() || !formats::iequals(it->second.looping, activity)) {
        return loop(world, id, activity, time, rate);
    }
    Actor kept = std::move(it->second);
    actors_.erase(it);
    if (!loop(world, id, activity, time, rate)) {
        actors_[id] = std::move(kept);
        return false;
    }
    // Told again: a change from none (ACT_RESET) to it.
    if (const auto told = told_activity_.find(id); told != told_activity_.end()) {
        told->second.clear();
    }
    return true;
}

void NpcActions::stop(sim::World& world, sim::EntityId id) {
    if (actors_.erase(id)) {
        world.touch();
    }
}

std::vector<NpcActions::ActivityChange> NpcActions::take_activity_changes() {
    std::vector<ActivityChange> out;
    for (auto it = told_activity_.begin(); it != told_activity_.end();) {
        const auto a = actors_.find(it->first);
        const std::string now = a == actors_.end() ? std::string() : a->second.playing.activity;
        if (formats::iequals(now, it->second)) {
            ++it;
            continue;
        }
        out.push_back({it->first, it->second, now});
        if (now.empty()) {
            it = told_activity_.erase(it);
            continue;
        }
        it->second = now;
        ++it;
    }
    for (const auto& [id, a] : actors_) {
        if (!a.playing.activity.empty() && !told_activity_.count(id)) {
            out.push_back({id, {}, a.playing.activity});
            told_activity_[id] = a.playing.activity;
        }
    }
    return out;
}

bool NpcActions::reacting(sim::EntityId id) const {
    const auto it = actors_.find(id);
    return it != actors_.end() && it->second.looping.empty();
}

bool NpcActions::knocked(sim::EntityId id) const {
    const auto it = actors_.find(id);
    return it != actors_.end() && it->second.knocked;
}

void NpcActions::hold(sim::EntityId id, float seconds, float time) {
    const auto it = actors_.find(id);
    if (it == actors_.end() || !it->second.looping.empty() || seconds <= 0.0f) {
        return;
    }
    Actor& a = it->second;
    // Its clocks put forward by as much as it now stands longer.
    const float more = time + seconds - std::max(a.held_until, time);
    if (more <= 0.0f) {
        return;
    }
    a.started += more;
    a.event_time += more;
    if (a.flight) {
        a.flight->last += more;
    }
    a.held_until = time + seconds;
}

bool NpcActions::held(sim::EntityId id, float time) const {
    const auto it = actors_.find(id);
    return it != actors_.end() && time < it->second.held_until;
}

bool NpcActions::thrown(sim::EntityId id) const {
    const auto it = actors_.find(id);
    return it != actors_.end() && it->second.thrown;
}

std::string NpcActions::bowl(sim::World& world, sim::EntityId id, const formats::Vec3& from, const formats::Vec3& way,
                             float time) {
    sim::Entity* e = world.entity(id);
    if (!e || thrown(id) || (unmoved_ && unmoved_(id))) {
        return {};
    }
    const formats::Vec3 at = e->position();
    // GetKnockbackActivity with no hit record (0x10344afb): the forward
    // throw, and it faces the one that struck it, whichever side that is.
    const float yaw = struck_yaw(at, from, StruckSide::Front);
    if (sim::tzimisce_runner_class(e->classname())) {
        // A runner's every knockback is its uppercut (react()).
        if (!play(world, id, {"ACT_KNOCKBACK_BIGUPPERCUT"}, time)) {
            return {};
        }
        actors_[id].knocked = true;
    } else if (!launch(world, id, {at[0] - way[0], at[1] - way[1], at[2]}, "ACT_KNOCKBACK_FLYING_INTO_FORWARD", 1.0f,
                       time)) {
        return {};
    }
    e->face(world, yaw);
    return playing(id)->sequence;
}

bool NpcActions::play(sim::World& world, sim::EntityId id, const std::vector<std::string>& activities,
                      float time, std::optional<float> hold, bool moving, float rate, float from) {
    const sim::Entity* e = world.entity(id);
    if (!e) {
        return false;
    }
    const std::string model = formats::normalize_game_path(e->value("model"));
    Actor actor;
    for (const std::string& activity : activities) {
        if (auto s = find_for(*e, model, activity)) {
            actor.chain.push_back(std::move(*s));
        }
    }
    if (actor.chain.empty()) {
        return false;
    }
    actor.hold = hold;
    actor.moving = moving;
    actor.multiplier = movement_multiplier(*e);
    // A step back or aside, not an attack (by its label: its rate is set
    // after it, 0x103ea297). (OpenBL's: nor a knockback or a death, which the
    // original hurries too.)
    if (moving && !hold && actor.chain.size() == 1 && activities.front().starts_with("ACT_") &&
        activities.front().find("KNOCKBACK") == std::string::npos) {
        actor.own = own_multiplier(*e, *actor.chain[0].file, actor.chain[0].file->sequences[actor.chain[0].index]);
    }
    actor.rate = (rate > 0.0f ? rate : 1.0f) * actor.multiplier * actor.own;
    start(actor, 0, time);
    if (from > 0.0f) {
        actor.playing.from = actor.last_cycle = from;
        actor.started -= from * actor.chain[0].duration / actor.rate;
    }
    actors_[id] = std::move(actor);
    world.touch();
    return true;
}

void NpcActions::footsteps(sim::World& world, sim::EntityId id, const Sequence& s, float from, float to) {
    if (to <= from) {
        return;
    }
    const bool watched = watched_.contains(id);
    for (const formats::MdlEvent& ev : s.file->sequences[s.index].events) {
        const bool script = ev.id == 1003;
        const bool step = ev.id >= 2050 && ev.id <= 2053;
        if (!script && !step && !watched) {
            continue;
        }
        for (float k = std::floor(from); k <= std::floor(to); k += 1.0f) {
            const float at = k + ev.cycle;
            if (at > from && at <= to) {
                if (script) {
                    if (script_events_.size() < 256) {
                        script_events_.push_back({id, std::atoi(ev.options.c_str())});
                    }
                } else if (step) {
                    sim::play_npc_footstep(world, id, ev.id);
                } else if (model_events_.size() < 256) {
                    model_events_.push_back({id, ev.id, ev.options});
                }
            }
        }
    }
}

void NpcActions::update(sim::World& world, float time) {
    for (auto it = actors_.begin(); it != actors_.end();) {
        Actor& a = it->second;
        sim::Entity* e = world.entity(it->first);
        if (!e || e->removed()) {
            it = actors_.erase(it);
            continue;
        }
        if (time < a.held_until) {
            ++it;
            continue;
        }
        if (!a.looping.empty() && !a.chain.empty() && a.chain[0].duration > 0) {
            const Sequence& s = a.chain[0];
            const float pass = s.duration / a.rate;
            footsteps(world, it->first, s, std::max(a.event_time - a.started, 0.0f) / pass,
                      (time - a.started) / pass);
            a.event_time = time;
        }
        if ((a.flight && fly(world, *e, a, time)) || !a.looping.empty()) {
            ++it;
            continue;
        }
        bool over = false;
        while (true) {
            const Sequence& s = a.chain[a.step];
            const bool last = a.step + 1 == a.chain.size();
            const float pass = s.duration / a.rate; // Seconds it takes at its rate.
            float cycle = s.duration > 0 ? (time - a.started) / pass : 1.0f;
            if (last && a.hold) {
                cycle = std::min(cycle, *a.hold);
            }
            // The root motion since the last update, turned to the facing,
            // swept as the NPC's hull.
            const formats::MdlSequence& seq = s.file->sequences[s.index];
            const auto from = anim::sequence_root_motion(*s.file, seq, a.last_cycle);
            const auto to = anim::sequence_root_motion(*s.file, seq, std::min(cycle, 1.0f));
            footsteps(world, it->first, s, a.last_cycle, std::min(cycle, 1.0f));
            a.last_cycle = std::min(cycle, 1.0f);
            const float dx = to[0] - from[0], dy = to[1] - from[1];
            if (a.moving && (dx != 0.0f || dy != 0.0f)) {
                const float yaw = e->yaw() / kDegrees;
                const float c = std::cos(yaw), sn = std::sin(yaw);
                const formats::Vec3 p = e->position();
                const formats::Vec3 lifted{p[0], p[1], p[2] + 2.0f};
                const formats::Vec3 end{lifted[0] + c * dx - sn * dy, lifted[1] + sn * dx + c * dy, lifted[2]};
                constexpr std::int32_t mask = sim::contents::Solid | sim::contents::Window | sim::contents::Grate |
                                              sim::contents::Moveable | sim::contents::MonsterClip |
                                              sim::contents::Monster;
                const sim::NpcHull hull = sim::npc_hull(*e);
                const sim::Trace t = world.trace(lifted, end, hull.mins, hull.maxs, mask, e->id());
                if (!t.start_solid) {
                    // Over the ground, up and down with it. (Until
                    // 2026-12-30 at the height it had: staggering up the
                    // slope of a beach, it went into the sand.)
                    e->place(world, {t.end[0], t.end[1], grounded_height(world, *e, p, t.end)},
                             e->yaw());
                }
            }
            if (cycle < 1.0f || (last && a.hold)) {
                break;
            }
            if (last) {
                over = true;
                break;
            }
            const float next = a.started + pass;
            start(a, a.step + 1, next);
            world.touch();
        }
        if (over) {
            it = actors_.erase(it);
            world.touch();
        } else {
            ++it;
        }
    }
}

std::string NpcActions::react(sim::World& world, sim::EntityId id, const formats::Vec3& from,
                              sim::DefenderReaction reaction, const std::array<std::vector<std::string>, 4>* reactions,
                              std::string_view weapon, bool killed, float attack_value, float time,
                              std::mt19937& rng) {
    sim::Entity* e = world.entity(id);
    if (!e || (!killed && unmoved_ && unmoved_(id))) {
        return {};
    }
    // Thrown, it neither dodges nor blocks until it is up (no flying
    // knockback is among what a dodge cuts into, 0x1029f940).
    if (!killed && reaction != sim::DefenderReaction::Hit && thrown(id)) {
        return {};
    }
    const formats::Vec3 at = e->position();
    const auto first = [&](const std::vector<std::string>& chain, std::optional<float> hold = std::nullopt) {
        const auto played = play(world, id, chain, time, hold);
        return played ? playing(id)->sequence : std::string();
    };
    if (!killed && reaction != sim::DefenderReaction::Hit) {
        static constexpr const char* kKinds[] = {"ACT_DODGE_ATTACK_", "ACT_DODGE_", "ACT_BLOCK_", "ACT_BLOCK_HEAVY_"};
        const std::string kind = kKinds[static_cast<int>(reaction)];
        e->face(world, angle_to(at, from));
        for (const std::string& w : {std::string(weapon), std::string(weapon) + "s"}) {
            if (!weapon.empty() && has(world, id, kind + w)) {
                return first({kind + w});
            }
        }
        return {};
    }
    const StruckSide side = struck_side(at, e->yaw(), from);
    std::string knockback;
    if (reactions) {
        // A side without reactions takes the front's (GetKnockbackActivity).
        const auto& slot = (*reactions)[static_cast<std::size_t>(side)].empty() ? (*reactions)[0]
                                                                                  : (*reactions)[static_cast<std::size_t>(side)];
        if (!slot.empty()) {
            knockback = slot[std::uniform_int_distribution<std::size_t>(0, slot.size() - 1)(rng)];
        }
    }
    if (knockback.empty()) {
        static constexpr const char* kAway[] = {"BACK", "LEFT", "FORWARD", "RIGHT"};
        knockback = std::string("ACT_KNOCKBACK_SMALL_HIGH_") + kAway[static_cast<int>(side)];
    }
    // In the air, only another throw changes its flight (OpenBL's: a lighter
    // knockback would leave it standing there).
    if (const auto it = actors_.find(id); !killed && it != actors_.end() && it->second.flight &&
                                          !std::string_view(knockback).starts_with("ACT_KNOCKBACK_FLYING_INTO")) {
        return {};
    }
    // Square to the side struck.
    e->face(world, struck_yaw(at, from, side));
    const auto thrown = [&](const std::string& into, std::optional<float> hold) {
        return launch(world, id, from, into, attack_value, time, hold) ? playing(id)->sequence : std::string();
    };
    if (killed) {
        // Thrown, and held where it lands, lying down (the landing's frame
        // 15 of 90).
        std::string direction(knockback_direction(knockback));
        if (direction.empty()) {
            direction = "BACK";
        }
        return thrown("ACT_KNOCKBACK_FLYING_INTO_" + direction, kDeathHold);
    }
    if (sim::tzimisce_runner_class(e->classname())) {
        // A runner's every knockback is its uppercut: each knockback goes
        // through the NPC's +0x500 (GetKnockbackActivity's, 0x10344f80,
        // among them), and the runner's (0x103c43f0) swaps in
        // ACT_KNOCKBACK_BIGUPPERCUT, its model's only one.
        knockback = "ACT_KNOCKBACK_BIGUPPERCUT";
    }
    if (std::string_view(knockback).starts_with("ACT_KNOCKBACK_FLYING_INTO")) {
        return thrown(knockback, std::nullopt);
    }
    // Its own, else the shared ones the weapon classes fall back on
    // (ACT_KNOCKBACK_BIGUPPERCUTLEFT_MELEESHARED_ONEHAND).
    for (const std::string& name : {knockback, knockback + "_MELEESHARED_ONEHAND", knockback + "_MELEESHARED_TWOHAND"}) {
        if (has(world, id, name)) {
            const std::string played = first({name});
            if (!played.empty()) {
                actors_[id].knocked = true;
            }
            return played;
        }
    }
    return {};
}

void NpcActions::set_move_yaw(sim::EntityId id, float yaw) {
    if (const auto it = actors_.find(id); it != actors_.end()) {
        it->second.playing.move_yaw = yaw;
    }
}

void NpcActions::set_pose(sim::EntityId id, std::string_view name, float value) {
    const auto it = actors_.find(id);
    if (it == actors_.end()) {
        return;
    }
    auto& poses = it->second.playing.poses;
    const auto pose =
        std::find_if(poses.begin(), poses.end(), [&](const auto& p) { return p.first == name; });
    if (pose != poses.end()) {
        pose->second = value;
    } else {
        poses.emplace_back(std::string(name), value);
    }
}

void NpcActions::set_flex(sim::EntityId id, std::string_view name, float value) {
    const auto it = actors_.find(id);
    if (it == actors_.end()) {
        return;
    }
    auto& flexes = it->second.playing.flexes;
    const auto flex =
        std::find_if(flexes.begin(), flexes.end(), [&](const auto& p) { return p.first == name; });
    if (flex != flexes.end()) {
        flex->second = value;
    } else {
        flexes.emplace_back(std::string(name), value);
    }
}

const NpcActions::Playing* NpcActions::playing(sim::EntityId id) const {
    const auto it = actors_.find(id);
    return it == actors_.end() ? nullptr : &it->second.playing;
}

} // namespace openbl::game
