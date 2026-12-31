#include "openbl/game/police.hpp"

#include "openbl/sim/collision.hpp"
#include "openbl/sim/cops.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/perception.hpp"
#include "openbl/sim/player.hpp"

#include <cmath>
#include <map>
#include <memory>
#include <vector>

namespace openbl::game {
namespace {

constexpr double kNodeUsed = 1.0; // A node a cop was made at is not used again for a second.

// The floor a cop made at `node` stands on (it is made at the node and
// falls); nothing if its hull does not fit there.
std::optional<formats::Vec3> stands_at(const sim::World& world, const formats::Vec3& node) {
    const sim::NpcHull hull = sim::npc_hull(std::string_view("npc_VCop"));
    const sim::Trace t = world.trace(node, {node[0], node[1], node[2] - 128.0f}, hull.mins, hull.maxs,
                                     sim::contents::Solid | sim::contents::Window | sim::contents::Grate |
                                         sim::contents::Moveable | sim::contents::MonsterClip,
                                     sim::kNoEntity);
    if (t.start_solid || t.fraction >= 1.0f) {
        return std::nullopt;
    }
    return t.end;
}

// Whether a character stands within a hull's width of `at`.
bool occupied(sim::World& world, const formats::Vec3& at) {
    for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
        const sim::Entity* e = world.entity(id);
        const sim::Character* c = e && !e->removed() && !e->hidden() ? world.character(id) : nullptr;
        if (!c || sim::dead(*c)) {
            continue;
        }
        const formats::Vec3 p = e->position();
        if (std::abs(p[0] - at[0]) < 32.0f && std::abs(p[1] - at[1]) < 32.0f && std::abs(p[2] - at[2]) < 72.0f) {
            return true;
        }
    }
    return false;
}

} // namespace

void Police::reset(sim::World& world, const NavGraph* graph) {
    graph_ = graph;
    heightened_ = false;
    vanishing_.clear();
    if (!graph_ || graph_->size() == 0) {
        world.cops().set_place(nullptr);
        return;
    }
    // (The used nodes with it, in the world's time.)
    world.cops().set_place(
        [graph, used = std::make_shared<std::map<formats::Vec3, double>>()](
            sim::World& w) -> std::optional<formats::Vec3> {
            const sim::Player* p = w.player();
            if (!p) {
                return std::nullopt;
            }
            const auto node = graph->unseen_node(w, p->id(), p->feet(), p->eye(), [&](const formats::Vec3& n) {
                const auto it = used->find(n);
                if (it != used->end() && w.time() - it->second < kNodeUsed) {
                    return false;
                }
                const auto floor = stands_at(w, n);
                return floor && !occupied(w, *floor);
            });
            if (!node) {
                return std::nullopt;
            }
            (*used)[*node] = w.time();
            return stands_at(w, *node);
        });
}

void Police::update(sim::World& world, NpcActions& actions, NpcCombat& combat, NpcReactions& reactions, float time,
                    std::mt19937& rng, const std::function<bool(sim::EntityId)>& idle) {
    sim::CopResponse& response = world.cops();
    const double now = world.time();
    // The living cops, and who is after the player (m_nCopsPursuing: a cop
    // in combat with them; the hunters' likewise).
    std::vector<sim::EntityId> cops;
    int pursuing = 0, hunting = 0;
    for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
        const sim::Entity* e = world.entity(id);
        if (!e || e->removed()) {
            continue;
        }
        const bool cop = formats::iequals(e->classname(), "npc_VCop");
        if (!cop && !formats::iequals(e->classname(), "npc_VHunter")) {
            continue;
        }
        const sim::Character* c = world.character(id);
        if (!c || sim::dead(*c)) {
            continue;
        }
        const bool after_player = combat.fighting(id) && combat.foe(id) == sim::kNoEntity;
        if (!cop) {
            hunting += after_player ? 1 : 0;
            continue;
        }
        cops.push_back(id);
        pursuing += after_player ? 1 : 0;
        // One that hates them sees them: the suspect's 30 s begin again.
        const sim::Awareness* a = world.perception().awareness(id);
        if (a && a->sees && !e->hidden() && e->hates_player()) {
            response.suspect(now);
        }
    }
    const bool chased = response.pursuing() > 0;
    response.set_pursuing(world, pursuing);
    response.set_hunting(world, hunting);
    if (!chased && pursuing > 0) {
        // The chase begins: whoever suspected them joins it.
        for (const sim::EntityId id : cops) {
            if (reactions.state(id) == NpcReactions::State::Suspicion && !world.reactions().busy(id)) {
                reactions.turn_on_player(world, actions, combat, id, time, "the chase begins");
            }
        }
    } else if ((chased && pursuing == 0) || (heightened_ && !response.heightened() && pursuing == 0)) {
        // The alert begins, or ends: nobody hates them of their own accord.
        for (const sim::EntityId id : cops) {
            combat.stop_hating(world, actions, id);
        }
    }
    heightened_ = response.heightened();
    for (const sim::CopResponse::Spawned& s : response.take_spawned()) {
        reactions.send(world, actions, s.cop, s.where, time);
    }
    const bool wanted = response.wanted(now);
    int vanishing = 0;
    for (const sim::EntityId id : cops) {
        world.entity(id)->set_wanted(wanted);
        // (A state but idle takes the mark off again.)
        const auto s = reactions.state(id);
        if (vanishing_.contains(id) && (combat.fighting(id) || (s != NpcReactions::State::None &&
                                                                 s != NpcReactions::State::Leaving))) {
            vanishing_.erase(id);
        }
        vanishing += vanishing_.contains(id) ? 1 : 0;
    }
    // The idle ones a maker made (m_bCameFromSpawner): three may stay in the
    // map, the rest leave it. One with a patrol walks that while the police
    // are after the player.
    const bool modes = response.heightened() || response.pursuing() > 0;
    for (const sim::EntityId id : cops) {
        const sim::Entity* e = world.entity(id);
        const auto* npc = dynamic_cast<const sim::Npc*>(e);
        if (!npc || e->value("made_by").empty() || e->hidden() || e->think_disabled() || (npc->patrol() && modes) ||
            combat.fighting(id) || reactions.state(id) != NpcReactions::State::None || !idle(id)) {
            continue;
        }
        if (!vanishing_.contains(id) && static_cast<int>(cops.size()) - vanishing > kPatrolling) {
            vanishing_.insert(id);
            ++vanishing;
        }
        reactions.wander(world, actions, id, vanishing_.contains(id), time, rng);
    }
}

} // namespace openbl::game
