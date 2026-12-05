#include "openbl/game/rats.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/collision.hpp"
#include "openbl/sim/perception.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace openbl::game {
namespace {

constexpr float kPi = 3.14159265358979f;
// CanStandAt's and IsAreaClear's mask (0x202400b): the world, windows,
// grates, movers, monster clips and the standing.
constexpr std::int32_t kMask = sim::contents::Solid | sim::contents::Window | sim::contents::Grate |
                               sim::contents::Moveable | sim::contents::MonsterClip | sim::contents::Monster;

float uniform(std::mt19937& rng, float lo, float hi) {
    return std::uniform_real_distribution<float>(lo, hi)(rng);
}

float distance3(const formats::Vec3& a, const formats::Vec3& b) {
    return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

std::string name_of(const sim::Entity& e) {
    return e.targetname().empty() ? std::string(e.classname()) : std::string(e.targetname());
}

// A rat's keys, with CNPC_VScurrying's own defaults (0x103abb00) where a
// maker's child has none.
float key(const sim::Entity& e, std::string_view name, float fallback) {
    const std::string_view v = e.value(name);
    return v.empty() ? fallback : static_cast<float>(std::atof(std::string(v).c_str()));
}

} // namespace

void Rats::reset(std::string_view map) {
    reset(NavGraph::load(files_, map, sim::kRatHull));
}

void Rats::reset(std::optional<NavGraph> graph) {
    graph_ = std::move(graph);
    rats_.clear();
    log_.clear();
}

bool Rats::driving(sim::EntityId id) const {
    const auto it = rats_.find(id);
    return it != rats_.end() && it->second.doing != Doing::None;
}

std::optional<formats::Vec3> Rats::evade_goal(sim::EntityId id) const {
    const auto it = rats_.find(id);
    if (it == rats_.end() || it->second.doing != Doing::Evade) {
        return std::nullopt;
    }
    return it->second.goal;
}

void Rats::say(const sim::Entity& e, std::string_view what) {
    log_.push_back(name_of(e) + " " + std::string(what));
}

std::optional<formats::Vec3> Rats::find_evade_point(const sim::World& world, sim::EntityId id,
                                                    const formats::Vec3& from, float distance,
                                                    std::mt19937& rng) const {
    const sim::Entity* e = world.entity(id);
    if (!e) {
        return std::nullopt;
    }
    const sim::NpcHull hull = sim::npc_hull(e->classname());
    const auto clear_at = [&](const formats::Vec3& p) {
        return !world.trace(p, p, hull.mins, hull.maxs, kMask, id).start_solid;
    };
    // 1. FindBackAwayNode, with CanStandAt (0x102a0ed0) at each node.
    if (graph_) {
        if (const auto node = graph_->back_away_node(world, id, from, distance, clear_at)) {
            // 2. Up to five jittered points round it, each kept if
            // IsAreaClear (0x102a0fb0); else the node itself. Along the axis
            // where the threat lies farther off, 0 to 60 units in the sign of
            // threat minus node (toward the threat, as the original has it);
            // along the other, -80 to 80; half a step up.
            const float dx = from[0] - (*node)[0], dy = from[1] - (*node)[1];
            for (int i = 0; i < 5; ++i) {
                const bool along_x = std::abs(dx) > std::abs(dy);
                const float major = along_x ? dx : dy;
                const float lean = major > 0.0f ? uniform(rng, 0.0f, 60.0f) : uniform(rng, -60.0f, 0.0f);
                const float side = uniform(rng, -80.0f, 80.0f);
                const formats::Vec3 p{(*node)[0] + (along_x ? lean : side), (*node)[1] + (along_x ? side : lean),
                                      (*node)[2] + kStepHeight * 0.5f};
                if (clear_at(p)) {
                    return p;
                }
            }
            return *node;
        }
    }
    // 3. No node: a straight line away from the threat, from half a step up;
    // what it hits turns it half along the hit's normal and halves the
    // distance, until a line is clear or the distance is down to 1.
    const formats::Vec3 at = e->position();
    const formats::Vec3 start{at[0], at[1], at[2] + kStepHeight * 0.5f};
    float dir[3] = {start[0] - from[0], start[1] - from[1], start[2] - from[2]};
    const auto normalize = [&] {
        const float l = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
        if (l > 1e-4f) {
            for (float& d : dir) {
                d /= l;
            }
        } else {
            dir[0] = 1.0f;
            dir[1] = dir[2] = 0.0f;
        }
    };
    normalize();
    for (float d = distance; d > 1.0f; d *= 0.5f) {
        const formats::Vec3 to{start[0] + dir[0] * d, start[1] + dir[1] * d, start[2]};
        const sim::Trace t = world.trace(start, to, hull.mins, hull.maxs, kMask, id);
        if (t.fraction >= 1.0f && !t.start_solid) {
            return to;
        }
        for (int k = 0; k < 3; ++k) {
            dir[k] += t.normal[k] * 0.5f;
        }
        normalize();
    }
    return std::nullopt;
}

void Rats::update(sim::World& world, NpcActions& actions, const sim::Player& player, float time, float dt,
                  std::mt19937& rng, const std::function<bool(sim::EntityId)>& taken,
                  const std::function<bool(sim::EntityId)>& in_player_pvs) {
    const sim::Character* me = player.character();
    // GetCharTemplate(player) == "Player_Nosferatu": the Nosferatu's clan.
    const bool nosferatu = me && sim::clan_number("Nosferatu") && me->current("Clan") == *sim::clan_number("Nosferatu");
    for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
        sim::Entity* e = world.entity(id);
        if (!e || !sim::scurrying_class(e->classname())) {
            continue;
        }
        const sim::Character* c = world.character(id);
        auto found = rats_.find(id);
        if (e->removed() || !c || sim::dead(*c)) {
            if (found != rats_.end()) {
                rats_.erase(found);
            }
            continue;
        }
        Rat& r = found != rats_.end() ? found->second : rats_[id];
        if (!r.seen) {
            // CNPC_VScurrying::Spawn: the fright ends now.
            r.seen = true;
            r.fright_end = time;
            r.next_think = time + kThink * static_cast<float>(id % 10) / 10.0f;
        }
        if (e->think_disabled() || (taken && taken(id))) {
            // Something else has it: what it was doing is over.
            if (r.doing != Doing::None) {
                r.doing = Doing::None;
                r.walk = {};
            }
            continue;
        }
        // The run goes on each frame; the AI thinks ten times a second.
        if (r.doing == Doing::Evade) {
            r.walk.steer = 0.0f;
            if (formats::iequals(e->classname(), "npc_VRat")) {
                // CAI_RatPlaneSolver (0x103ad270): a heading swinging 20
                // degrees either side every 1.5 s, begun again when the
                // rat's heading has moved more than 45. (How its suggestion
                // weighs against the way's is not read: OpenBL turns its
                // steps by it.)
                const float yaw = e->yaw();
                if (time > r.weave_reset || std::abs(std::remainder(r.weave_yaw - yaw, 360.0f)) > kWeaveReset) {
                    r.weave_yaw = yaw;
                    r.weave_reset = time + kWeaveCycle;
                }
                r.walk.steer = kWeave * std::sin((r.weave_reset - time) / kWeaveCycle * 2.0f * kPi);
            }
            const auto there = npc_walk_to(world, actions, graph(), *e, r.walk, r.goal, "ACT_RUN", kTolerance, time, dt);
            if (!there) {
                // No way on: SCHED_VSCURRYING_EVADE_FAILED.
                r.doing = Doing::EvadeFailed;
                r.until = time + 0.25f + uniform(rng, 0.0f, 0.5f) + 0.25f + uniform(rng, 0.0f, 0.75f);
                r.walk = {};
                actions.loop(world, id, "ACT_IDLE", time);
            } else if (*there) {
                actions.stop(world, id);
                r.doing = Doing::None;
                r.walk = {};
            }
        }
        if (time < r.next_think) {
            continue;
        }
        r.next_think = time + kThink;
        // GatherConditions (0x103ac500): the player is its threat within
        // detection_distance (3D, origin to origin), unless a Nosferatu to a
        // rat that ignores them, and, with must_detect, only while it sees
        // or hears them this think (COND_SEE_PLAYER, COND_HEAR_PLAYER).
        const sim::Awareness* a = world.perception().awareness(id);
        const formats::Vec3 at = e->position();
        const float detection = key(*e, "detection_distance", 256.0f);
        bool threat = !player.dead() && distance3(player.feet(), at) < detection;
        if (threat && nosferatu && key(*e, "ignore_nosferatu", 1.0f) != 0.0f) {
            threat = false;
        }
        if (threat && key(*e, "must_detect", 1.0f) != 0.0f) {
            const bool heard = a && a->heard_player_at >= 0.0 && world.time() - a->heard_player_at <= kThink + 1e-3;
            threat = (a && a->sees) || heard;
        }
        // A bullet's impact heard (COND_HEAR_BULLET_IMPACT): its react
        // origin is the shooter's place (GetSoundReactOrigin, 0x101b99d0),
        // else the noise's.
        bool bullet = false;
        formats::Vec3 shooter{};
        if (a && a->heard_at >= 0.0 && a->heard_at != r.last_noise) {
            r.last_noise = a->heard_at;
            if (a->heard_class == sim::NoiseClass::BulletImpact) {
                bullet = true;
                shooter = a->heard_from;
                if (const sim::Entity* owner = world.entity(a->heard_owner)) {
                    shooter = owner->position();
                }
            }
        }
        if (r.doing == Doing::Evade) {
            continue; // Only COND_LOST_ENEMY interrupts the run.
        }
        if (r.doing == Doing::EvadeFailed) {
            if (time < r.until) {
                continue; // Nothing interrupts it.
            }
            r.doing = Doing::None;
        }
        // A fidgeting rat (SCHED_VSCURRYING_LOITER) heeds only its threat
        // until TASK_WAIT_PVS lets its schedule end: the player could see it.
        if (r.doing == Doing::Loiter && !threat && !(in_player_pvs ? in_player_pvs(id) : true)) {
            continue;
        }
        // SelectSchedule (0x103ac610).
        bool evade = time < r.fright_end || threat;
        if (!evade && bullet) {
            r.fright_from = shooter;
            r.fright_end = time + key(*e, "fright_duration", 5.0f);
            evade = true;
        }
        if (evade) {
            // TASK_VSCURRYING_FIND_EVADE_PATH: from the player, to twice the
            // detection distance; else from the shot, to fright_distance.
            const formats::Vec3 from = threat ? player.feet() : r.fright_from;
            const float far_off = threat ? 2.0f * detection : key(*e, "fright_distance", 128.0f);
            const auto point = find_evade_point(world, id, from, far_off, rng);
            r.walk = {};
            if (point) {
                r.doing = Doing::Evade;
                r.goal = *point;
                char where[64];
                std::snprintf(where, sizeof where, " (from %.0f %.0f to %.0f %.0f)", at[0], at[1], r.goal[0], r.goal[1]);
                say(*e, std::string(threat ? "runs from the player" : "runs from the shot") + where);
            } else {
                r.doing = Doing::EvadeFailed;
                r.until = time + 0.25f + uniform(rng, 0.0f, 0.5f) + 0.25f + uniform(rng, 0.0f, 0.75f);
                actions.loop(world, id, "ACT_IDLE", time);
                say(*e, "finds nowhere to run");
            }
            continue;
        }
        // Idle. With use_interesting, its places (game::NpcPlaces); without,
        // the troika's IDLE_DISPOSITION, which it makes SCHED_VSCURRYING_
        // LOITER: it stops and fidgets (ACT_FIDGET).
        if (e->number("use_interesting") != 0) {
            if (r.doing == Doing::Loiter) {
                r.doing = Doing::None;
            }
            continue;
        }
        if (r.doing != Doing::Loiter) {
            r.doing = Doing::Loiter;
            actions.loop(world, id, "ACT_FIDGET", time);
        }
    }
}

} // namespace openbl::game
