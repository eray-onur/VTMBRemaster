#include "openbl/sim/cops.hpp"

#include "openbl/formats/path.hpp"
#include "openbl/sim/area.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"

#include <algorithm>
#include <string>

namespace openbl::sim {
namespace {

Entity* events_world(World& world) {
    const auto ids = world.find_by_class("events_world");
    return ids.empty() ? nullptr : world.entity(ids.front());
}

// The map's own keys copwaitarea and copwaitgrace: worldspawn's (CWorld's
// +0x4a0 and +0x4a4, which the response reads at 0x1017ef66), where the 23
// maps with a wait area have them.
const Entity* worldspawn(World& world) {
    const auto ids = world.find_by_class("worldspawn");
    return ids.empty() ? nullptr : world.entity(ids.front());
}

} // namespace

void CopResponse::fire(World& world, std::string_view output, std::string_view parameter) {
    Entity* events = events_world(world);
    const Player* p = world.player();
    if (events) {
        events->fire_output(world, output, p ? p->id() : kNoEntity, parameter);
    }
}

void CopResponse::witnessed(World& world, int level, EntityId npc, const formats::Vec3& where) {
    if (level <= 0 || area_type(world) == AreaType::Combat) {
        return; // Combat areas have no law.
    }
    // Hunters are on the player: the line, and no cops (0x1017ed03).
    // *OpenBL's:* the line once in a response's time, not for each witness.
    if (hunting_ > 0) {
        if (world.time() >= told_until_) {
            world.infobar("Criminal_Violation", kCriminalViolation);
            told_until_ = world.time() + kResponseMax;
        }
        return;
    }
    // SpawnResponseCops: a new request, or the pending one raised.
    if (due_ < 0) {
        world.infobar("Criminal_Violation", kCriminalViolation);
        level_ = level;
        npc_ = npc;
        where_ = where;
        due_ = world.time() + std::uniform_real_distribution<double>(kResponseMin, kResponseMax)(rng_);
    } else if (level > level_) {
        world.infobar("Criminal_Violation", kCriminalViolation);
        level_ = level;
        npc_ = npc;
        where_ = where;
    }
}

void CopResponse::respond(World& world, int level, EntityId npc, const formats::Vec3& where) {
    const double now = world.time();
    // The grace: the first act's cops, then only what a higher level adds.
    int cops = 0, all = 0;
    if (now > grace_until_) {
        all = cops = cops_for(level);
        grace_level_ = level;
        grace_until_ = now + kGraceSeconds;
    } else if (level > grace_level_) {
        all = cops_for(level);
        cops = all - cops_for(grace_level_);
        grace_level_ = level;
        grace_until_ = now + kGraceSeconds;
    }
    if (const Entity* map = worldspawn(world); map && map->number("copwaitarea") != 0) {
        // A wait area: the map's cops come in copwaitgrace seconds (the
        // scripts and triggers spawn them); told once.
        if (!coming_) {
            coming_ = true;
            const float grace = map->number("copwaitgrace", 0.0f);
            if (grace != 0.0f) {
                fire(world, "OnCopsComing");
            }
            fire(world, "OnCopsOutside", std::to_string(grace));
        }
        // They wait outside: the landmark the player leaves by spawns their
        // cars (0x1017efe7; World::arrive).
        outside_ = std::max(outside_, all);
        return;
    }
    if (cops > 0) {
        suspect(now); // With each it makes (0x1017f0a7).
    }
    // The CopGenerator makes them (the original's CopGenerator: "Could not
    // find NPCMaker( CopGenerator )" without one), as many as the level says,
    // and they go to the scene (take_spawned).
    const auto makers = world.find_by_name("CopGenerator");
    if (makers.empty()) {
        return;
    }
    for (int i = 0; i < cops; ++i) {
        const auto at = place_ ? place_(world) : std::nullopt;
        if (place_ && !at) {
            continue; // Nowhere out of the player's sight: none is made.
        }
        const EntityId cop = spawn_from_maker(world, makers.front(), true);
        if (cop != kNoEntity) {
            if (at) {
                Entity* e = world.entity(cop);
                e->place(world, *at, e->yaw());
            }
            spawned_.push_back({cop, where});
        }
    }
    (void)npc;
}

void CopResponse::arrived(World& world, double alert_left) {
    coming_ = false;
    outside_ = 0;
    if (alert_left >= 0 && !alert_ && pursuing_ == 0) {
        alert_ = true;
        alert_until_ = world.time() + alert_left;
    }
}

void CopResponse::advance(World& world) {
    const double now = world.time();
    if (due_ >= 0 && now >= due_) {
        due_ = -1;
        // The witness must still be about (the original keeps its handle).
        if (const Entity* e = world.entity(npc_); e && !e->removed()) {
            respond(world, level_, npc_, where_);
        }
    }
    if (alert_ && pursuing_ == 0 && now >= alert_until_) {
        alert_ = false;
        suspect_until_ = -1;
        fire(world, "OnEndCopAlertMode");
        world.infobar("Cop_Heightened_Alert_End", kAlertEnd);
    }
}

void CopResponse::set_pursuing(World& world, int count) {
    count = std::max(count, 0);
    if (count > 0 && pursuing_ == 0) {
        fire(world, "OnStartCopPursuitMode");
        alert_ = false;
    } else if (count == 0 && pursuing_ > 0) {
        fire(world, "OnEndCopPursuitMode");
        // The heightened alert: 40 seconds of it, unless they take up the chase again.
        alert_ = true;
        suspect_until_ = -1;
        alert_until_ = world.time() + kAlertSeconds;
        fire(world, "OnStartCopAlertMode");
        world.infobar("Cop_Heightened_Alert_Start", kAlertStart);
    }
    pursuing_ = count;
}

void CopResponse::set_hunting(World& world, int count) {
    count = std::max(count, 0);
    if (count > 0 && hunting_ == 0) {
        fire(world, "OnStartHunterPursuitMode");
    } else if (count == 0 && hunting_ > 0) {
        fire(world, "OnEndHunterPursuitMode");
    }
    hunting_ = count;
}

} // namespace openbl::sim
