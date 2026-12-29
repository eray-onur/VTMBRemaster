#include "openbl/game/dogs.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/perception.hpp"
#include "openbl/sim/reactions.hpp"
#include "openbl/sim/triggers.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::game {
namespace {

constexpr float kDegrees = 57.29577951308232f;

float distance(const formats::Vec3& a, const formats::Vec3& b) {
    return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
}

bool alive(sim::World& world, sim::EntityId id) {
    const sim::Entity* e = world.entity(id);
    const sim::Character* c = world.character(id);
    return e && !e->removed() && !e->hidden() && c && !sim::dead(*c);
}

// Whether `id` is what `what` is tied to, at any remove.
bool goes_about_with(const sim::World& world, sim::EntityId what, sim::EntityId id) {
    const sim::Entity* e = world.entity(what);
    for (int steps = 0; e && steps < 8; ++steps) {
        const sim::EntityId up = e->parent();
        if (up == id) {
            return true;
        }
        e = up == sim::kNoEntity ? nullptr : world.entity(up);
    }
    return false;
}

} // namespace

void Dogs::reset() {
    counted_ = 0;
    dogs_.clear();
    log_.clear();
}

bool Dogs::map_bites(const sim::World& world, sim::EntityId id) {
    for (const sim::EntityId t : world.find_by_class("trigger_hurt")) {
        if (goes_about_with(world, t, id)) {
            return true;
        }
    }
    return false;
}

bool Dogs::harmless(const sim::World& world, sim::EntityId id) const {
    const auto it = dogs_.find(id);
    if (it == dogs_.end() || it->second.bites) {
        return false;
    }
    for (const sim::EntityId t : world.find_by_class("trigger_hurt")) {
        const auto* bite = dynamic_cast<const sim::Trigger*>(world.entity(t));
        if (bite && (bite->active() || bite->active_for_npcs()) && goes_about_with(world, t, id)) {
            return false;
        }
    }
    return true;
}

void Dogs::say(const sim::World& world, sim::EntityId id, std::string_view what) {
    const sim::Entity* e = world.entity(id);
    log_.push_back((e && !e->targetname().empty() ? std::string(e->targetname()) : std::string("a dog")) + " " +
                   std::string(what));
}

void Dogs::begin(sim::World& world, NpcActions& actions, sim::EntityId id, Dog& d, Doing doing, float time,
                 std::mt19937& rng) {
    const auto wait = [&](float least, float more) {
        return time + least + std::uniform_real_distribution<float>(0.0f, more)(rng);
    };
    const bool seated = d.doing == Doing::Sit;
    d.snarls = false;
    d.doing = doing;
    switch (doing) {
    case Doing::Snarl:
        d.snarls = actions.play(world, id, {"ACT_SNARL"}, time, std::nullopt, false);
        d.until = wait(kSnarlFor, kSnarlMore);
        break;
    case Doing::Sit:
        // *OpenBL's:* it stays seated. The animation ends so, but the
        // original's think (0x103747e0) then puts it back to ACT_IDLE.
        if (!seated) {
            actions.play(world, id, {"ACT_SIT"}, time, 1.0f, false);
        }
        d.until = wait(kSitFor, kSitMore);
        break;
    case Doing::Fidget: actions.play(world, id, {"ACT_FIDGET"}, time, std::nullopt, false); break;
    case Doing::None: break;
    }
}

void Dogs::end(sim::World& world, NpcActions& actions, sim::EntityId id, Dog& d) {
    if (d.doing != Doing::None) {
        actions.stop(world, id);
    }
    d.doing = Doing::None;
    d.snarls = false;
}

bool Dogs::schedule(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::EntityId id, std::string_view name,
                    float time, std::mt19937& rng) {
    const bool snarl = formats::iequals(name, "SCHED_VDOG_SNARL");
    if (!snarl && !formats::iequals(name, "SCHED_VDOG_MADEFRIEND")) {
        return false;
    }
    const sim::Entity* e = world.entity(id);
    if (!e || !sim::dog(*e) || !alive(world, id)) {
        return false;
    }
    if (!combat.fighting(id)) {
        begin(world, actions, id, dogs_[id], snarl ? Doing::Snarl : Doing::Sit, time, rng);
        say(world, id, snarl ? "snarls (told to)" : "sits (told to)");
    }
    return true;
}

std::vector<NpcBlow> Dogs::update(sim::World& world, NpcActions& actions, NpcCombat& combat, const sim::Player& player,
                                  float time, float dt, std::mt19937& rng, const Senses& senses) {
    std::vector<NpcBlow> bites;
    for (; counted_ < world.entity_count(); ++counted_) {
        const auto id = static_cast<sim::EntityId>(counted_);
        const sim::Entity* e = world.entity(id);
        if (e && !e->removed() && sim::dog(*e)) {
            Dog& d = dogs_[id];
            d.moves = MeleeMoves::load(files_, formats::normalize_game_path(e->value("model")), "");
            d.bites = !map_bites(world, id);
            actions.watch_events(id);
        }
    }
    if (dogs_.empty()) {
        return bites;
    }
    // Its bite, where its attack marks it (HandleAnimEvent, 0x10374280, to
    // 0x10374f40): nothing between its eyes and its enemy's. (*OpenBL's:*
    // near enough too; the original asks no distance.)
    for (const NpcActions::ModelEvent& ev :
         actions.take_model_events([this](sim::EntityId id) { return dogs_.contains(id); })) {
        const Dog& d = dogs_[ev.npc];
        if (ev.id != kBiteEvent || !d.bites || d.moves.ground().empty() || !alive(world, ev.npc) ||
            !combat.fighting(ev.npc)) {
            continue;
        }
        const sim::EntityId other = combat.foe(ev.npc);
        if (other == sim::kNoEntity ? player.dead() : !alive(world, other)) {
            continue;
        }
        const sim::Entity& e = *world.entity(ev.npc);
        const Foe foe = other == sim::kNoEntity ? Foe::of(player) : Foe::of(world, *world.entity(other));
        const formats::Vec3 at = e.position(), to = foe.feet();
        const sim::Trace line = world.trace(sim::npc_eye(world, e), foe.eye(), {0, 0, 0}, {0, 0, 0},
                                            sim::contents::Solid | sim::contents::Moveable, ev.npc);
        const bool clear = line.fraction >= 1.0f || line.entity == static_cast<std::int32_t>(foe.id());
        if (!clear || std::hypot(to[0] - at[0], to[1] - at[1]) > kBiteReach || std::abs(to[2] - at[2]) > kBiteReach) {
            say(world, ev.npc, "snaps at the air");
            continue;
        }
        NpcBlow blow;
        blow.attacker = ev.npc;
        blow.attack = &d.moves.ground().front();
        blow.victim = other;
        bites.push_back(std::move(blow));
    }
    for (auto& [id, d] : dogs_) {
        sim::Entity* e = world.entity(id);
        if (!alive(world, id)) {
            d.doing = Doing::None;
            d.snarls = false;
            continue;
        }
        if (e->think_disabled() || (senses.taken && senses.taken(id))) {
            d.doing = Doing::None; // Something else has it: what it was doing is over.
            d.snarls = false;
            continue;
        }
        d.snarls = d.snarls && actions.reacting(id);
        const bool fighting = combat.fighting(id);
        // Facing the player (TASK_FACE_PLAYER), or whom it fights.
        if (driving(id)) {
            const sim::EntityId foe = fighting ? combat.foe(id) : sim::kNoEntity;
            const formats::Vec3 at = e->position(),
                                to = foe == sim::kNoEntity ? player.feet() : world.entity(foe)->position();
            const float want = std::atan2(to[1] - at[1], to[0] - at[0]) * kDegrees;
            const float turn = std::clamp(std::remainder(want - e->yaw(), 360.0f), -kTurnRate * dt, kTurnRate * dt);
            if (turn != 0.0f) {
                e->face(world, e->yaw() + turn);
            }
        }
        if (time < d.next_think) {
            continue;
        }
        d.next_think = time + kThink;
        const formats::Vec3 at = e->position();
        const float off = distance(player.feet(), at); // Origin to origin.
        const auto* npc = dynamic_cast<const sim::Npc*>(e);
        const bool struck = npc && npc->hits() != std::exchange(d.hits, npc->hits());

        // Fighting. One time in two a dog that finds its enemy snarls first
        // (SelectIdealState, 0x103743c0: SHOULD_SNARL with the combat);
        // *OpenBL's:* once, and no longer once it is struck or its enemy is
        // upon it.
        if (fighting) {
            if (!d.fought) {
                d.fought = true;
                d.regard = Regard::Warned;
                if (d.doing != Doing::Snarl && !struck && off > kCornered && combat.foe(id) == sim::kNoEntity &&
                    std::uniform_int_distribution<int>(0, 1)(rng) == 0) {
                    begin(world, actions, id, d, Doing::Snarl, time, rng);
                    say(world, id, "snarls at its enemy");
                } else {
                    end(world, actions, id, d);
                }
            } else if (d.doing == Doing::Snarl) {
                if (time >= d.until || off <= std::max(kCornered, e->number("conflict_range")) || struck) {
                    end(world, actions, id, d);
                }
            } else {
                d.doing = Doing::None;
            }
            continue;
        }
        d.fought = false;

        // What it notices (GatherConditions, 0x10374b00).
        const sim::Awareness* a = world.perception().awareness(id);
        const bool heard = a && a->heard_player_at >= 0.0 && world.time() - a->heard_player_at <= kThink + 1e-3;
        const bool sensed = !player.dead() && a && (a->sees || heard);
        const int level = static_cast<int>(e->number("friendship_level"));
        bool snarl = false, sit = false, moved_away = false;
        if (sensed && sim::player_disposition(*e) == sim::Disposition::Fear) {
            // It sees whom it fears (SEE_FEAR): it runs.
            end(world, actions, id, d);
            if (senses.frighten) {
                senses.frighten(id);
            }
            continue;
        }
        if (level == 6) {
            // It takes no notice of the player.
        } else if (!sensed) {
            moved_away = true;
        } else {
            if (d.regard == Regard::Unknown && level == 5) {
                d.regard = Regard::Friend;
                say(world, id, "makes friends with the player");
            } else if (d.regard == Regard::Unknown && level == 4) {
                d.regard = Regard::Warned;
            }
            if (d.regard == Regard::Friend) {
                sit = true;
            } else if (d.snarls && off < e->number("conflict_range")) {
                if (d.regard == Regard::Unknown) {
                    d.regard = Regard::Warned; // Once more: the next think.
                    snarl = true;
                } else {
                    // COND_VDOG_PLAYER_TOOCLOSE: the player is its enemy (0x10374e50).
                    end(world, actions, id, d);
                    combat.provoke(world, id);
                    d.fought = true;
                    say(world, id, "goes for the player: too close");
                    continue;
                }
            } else if (off < e->number("warn_range")) {
                snarl = true;
            } else {
                moved_away = true;
            }
        }
        // What it does (SelectSchedule, 0x103742d0).
        switch (d.doing) {
        case Doing::Snarl:
            if (sit) {
                begin(world, actions, id, d, Doing::Sit, time, rng);
            } else if (d.snarls && moved_away) {
                end(world, actions, id, d);
            } else if (time >= d.until) {
                if (snarl) {
                    begin(world, actions, id, d, Doing::Snarl, time, rng); // It repeats itself.
                } else {
                    end(world, actions, id, d);
                }
            }
            break;
        case Doing::Sit:
            if (time >= d.until) {
                if (sit) {
                    begin(world, actions, id, d, Doing::Sit, time, rng);
                } else {
                    end(world, actions, id, d);
                }
            }
            break;
        case Doing::Fidget:
        case Doing::None:
            if (snarl || sit) {
                begin(world, actions, id, d, snarl ? Doing::Snarl : Doing::Sit, time, rng);
                say(world, id, snarl ? "snarls at the player" : "sits before the player");
            } else if (d.doing == Doing::Fidget) {
                if (!actions.reacting(id)) {
                    d.doing = Doing::None;
                }
            } else if (senses.free && senses.free(id) &&
                       (e->number("use_interesting") == 0 ||
                        std::uniform_int_distribution<int>(0, kFidgetIn - 1)(rng) == 0)) {
                // SCHED_VDOG_LOITER; and its think's own (0x103747e0).
                begin(world, actions, id, d, Doing::Fidget, time, rng);
            }
            break;
        }
    }
    return bites;
}

} // namespace openbl::game
