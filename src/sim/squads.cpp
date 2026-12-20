#include "openbl/sim/squads.hpp"

#include "openbl/formats/state_tree.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/npc_camera.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iterator>

namespace openbl::sim {

bool squad_class(std::string_view classname) {
    // The classes whose Spawn adds bits_CAP_SQUAD (0x4000000), read class
    // by class (CNPC_VHuman's Spawn, 0x10384690, adds it for every class
    // built on it; the animals, cameras, dogs, Ming Xiao and his tentacle,
    // the second Tzimisce creation, the runners and the zombies add it
    // themselves). CNPC_VPedestrian (npc_VPedestrian, npc_VDialogPedestrian),
    // CNPC_VTzimisce, CNPC_VWerewolf, CNPC_VGuard1, CNPC_VHunter,
    // CNPC_VRat, CNPC_VBatSwarm, CNPC_VFrenzyShadow, CNPC_VMoleman,
    // CNPC_VSheriffSwarm and the bosses' base do not.
    static constexpr std::string_view kSquad[] = {"npc_VAndreiBlood",
                                                  "npc_VAnimal",
                                                  "npc_VAsianVampire",
                                                  "npc_VBach",
                                                  "npc_VBrujah",
                                                  "npc_VCamera",
                                                  "npc_VCameraSecurity",
                                                  "npc_VChangBros",
                                                  "npc_VChangBrosBlade",
                                                  "npc_VChangBrosClaw",
                                                  "npc_VCombatman",
                                                  "npc_VCop",
                                                  "npc_VDog",
                                                  "npc_VGangrel",
                                                  "npc_VGargoyle",
                                                  "npc_VGhoulCroucher",
                                                  "npc_VHengeyokai",
                                                  "npc_VHuman",
                                                  "npc_VHumanCombatant",
                                                  "npc_VHumanCombatPatrol",
                                                  "npc_VLasombra",
                                                  "npc_VMalkavian",
                                                  "npc_VManBat",
                                                  "npc_VMingXiao",
                                                  "npc_VMingXiaoTentacle",
                                                  "npc_VNosferatu",
                                                  "npc_VSabbatGunman",
                                                  "npc_VSabbatLeader",
                                                  "npc_VScurrying",
                                                  "npc_VSheriffMan",
                                                  "npc_VStalker",
                                                  "npc_VTaxiDriver",
                                                  "npc_VToreador",
                                                  "npc_VTremere",
                                                  "npc_VTzimisceHeadClaw",
                                                  "npc_VTzimisceRunner",
                                                  "npc_VVampire",
                                                  "npc_VVampireBoss",
                                                  "npc_VVentrue",
                                                  "npc_VWolfMorph",
                                                  "npc_VYukie",
                                                  "npc_VZombie"};
    return std::any_of(std::begin(kSquad), std::end(kSquad),
                       [&](std::string_view c) { return iequals(c, classname); });
}

int Squads::find(std::string_view name) const {
    for (std::size_t i = 0; i < squads_.size(); ++i) {
        if (iequals(squads_[i].name, name)) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

Squads::Member* Squads::member(EntityId npc) {
    return npc < members_.size() ? &members_[npc] : nullptr;
}

const Squads::Member* Squads::member(EntityId npc) const {
    return npc < members_.size() ? &members_[npc] : nullptr;
}

int Squads::connected_squad(EntityId npc) const {
    const Member* m = member(npc);
    return m && m->disconnected <= 0 ? m->squad : -1;
}

void Squads::list(int squad, EntityId npc) {
    // CAI_Squad's AddToSquad (0x10315800): a full list has its last place
    // taken.
    std::vector<EntityId>& listed = squads_[squad].listed;
    if (listed.size() >= kListed) {
        std::fprintf(stderr, "Error!! Squad %s is too big!!! Replacing last member\n",
                     squads_[squad].name.c_str());
        listed.back() = npc;
        return;
    }
    listed.push_back(npc);
}

void Squads::unlist(int squad, EntityId npc) {
    // RemoveFromSquad (0x103158f0).
    std::vector<EntityId>& listed = squads_[squad].listed;
    const auto it = std::find(listed.begin(), listed.end(), npc);
    if (it == listed.end()) {
        std::fprintf(stderr, "ERROR: Attempting to remove non-existing squad membmer!\n");
        return;
    }
    listed.erase(it);
}

void Squads::join(EntityId npc, std::string_view name) {
    // TweakParam SQUAD (0x1029a930): out of its squad, then into the one
    // named (made if there is none).
    leave(npc);
    if (name.empty()) {
        return;
    }
    if (members_.size() <= npc) {
        members_.resize(static_cast<std::size_t>(npc) + 1);
    }
    int squad = find(name);
    if (squad < 0) {
        squads_.push_back({std::string(name), {}, {}});
        squad = static_cast<int>(squads_.size()) - 1;
    }
    members_[npc].squad = squad;
    members_[npc].met = true;
    list(squad, npc);
}

void Squads::leave(EntityId npc) {
    Member* m = member(npc);
    if (!m || m->squad < 0) {
        return;
    }
    unlist(m->squad, npc);
    m->squad = -1;
    m->reports.clear();
}

void Squads::disconnect(EntityId npc) {
    if (members_.size() <= npc) {
        members_.resize(static_cast<std::size_t>(npc) + 1);
    }
    ++members_[npc].disconnected; // (0x1026d050.)
}

void Squads::reconnect(EntityId npc) {
    if (Member* m = member(npc)) {
        m->disconnected = std::max(m->disconnected - 1, 0); // (0x1026d0c0.)
    }
}

bool Squads::exists(std::string_view name) const {
    return find(name) >= 0;
}

std::string_view Squads::squad_of(EntityId npc) const {
    const int squad = connected_squad(npc);
    return squad < 0 ? std::string_view{} : std::string_view(squads_[squad].name);
}

bool Squads::same_squad(EntityId a, EntityId b) const {
    const int squad = connected_squad(a);
    return squad >= 0 && squad == connected_squad(b);
}

std::vector<EntityId> Squads::listed(std::string_view name) const {
    const int squad = find(name);
    return squad < 0 ? std::vector<EntityId>{} : squads_[squad].listed;
}

const SquadEnemy* Squads::recall(EntityId npc, EntityId enemy) const {
    const int squad = connected_squad(npc);
    if (squad < 0) {
        return nullptr;
    }
    for (const SquadEnemy& e : squads_[squad].memory) {
        if (e.enemy == enemy) {
            return &e;
        }
    }
    return nullptr;
}

bool Squads::sees(EntityId npc, EntityId enemy, double now) const {
    // (0x102b2730.)
    const SquadEnemy* e = recall(npc, enemy);
    return e && e->seen_at >= 0 && now - e->seen_at <= kSeeWindow;
}

bool Squads::others_see(EntityId npc, EntityId enemy, double now) const {
    const SquadEnemy* e = recall(npc, enemy);
    if (!e) {
        return false;
    }
    const double at = e->seen_by == npc ? e->others_seen_at : e->seen_at;
    return at >= 0 && now - at <= kSeeWindow;
}

void Squads::report_seen(EntityId npc, EntityId enemy, const formats::Vec3& at, const formats::Vec3& velocity,
                         double time) {
    // Its own place only: no other NPC's update touches it.
    Member* m = member(npc);
    if (!m || m->squad < 0 || m->disconnected > 0 || enemy == kNoEntity) {
        return;
    }
    for (Sighting& s : m->reports) {
        if (s.enemy == enemy) {
            s = {enemy, at, velocity, time, npc};
            return;
        }
    }
    m->reports.push_back({enemy, at, velocity, time, npc});
}

void Squads::advance(World& world) {
    news_.clear();
    if (members_.size() < world.entity_count()) {
        members_.resize(world.entity_count());
    }
    const auto gone = [&](EntityId id) {
        const Entity* e = world.entity(id);
        if (!e || e->removed()) {
            return true;
        }
        const Character* c = world.character(id);
        return c && dead(*c);
    };
    // ReadyNPC: an NPC met for the first time joins its squadname, if its
    // class may. (A maker passes its own squadname to what it makes; its
    // NPCSquadname is not read.) The cameras are NPCs too: all of them in
    // the order of their ids.
    const std::vector<EntityId>& npcs = world.ids_of<Npc>();
    const std::vector<EntityId>& cameras = world.ids_of<NpcCamera>();
    for (std::size_t i = 0, j = 0; i < npcs.size() || j < cameras.size();) {
        const EntityId id =
            j >= cameras.size() || (i < npcs.size() && npcs[i] < cameras[j]) ? npcs[i++] : cameras[j++];
        Member& m = members_[id];
        if (m.met) {
            continue;
        }
        m.met = true;
        const Entity* e = world.entity(id);
        if (e && !gone(id) && squad_class(e->classname()) && !e->value("squadname").empty()) {
            join(id, e->value("squadname"));
        }
    }
    // At its death an NPC leaves its squad (0x10265d5c).
    for (std::size_t id = 0; id < members_.size(); ++id) {
        if (members_[id].squad >= 0 && gone(static_cast<EntityId>(id))) {
            leave(static_cast<EntityId>(id));
        }
    }
    // The reports, in the NPCs' order (UpdateEnemyMemory, 0x102709c0, on
    // the squad's memory): a new enemy is remembered where it was seen; one
    // already remembered is seen now, and moved if it went 12 units or more.
    for (Member& m : members_) {
        if (m.reports.empty()) {
            continue;
        }
        if (m.squad >= 0 && m.disconnected <= 0) {
            std::vector<SquadEnemy>& memory = squads_[m.squad].memory;
            for (const Sighting& s : m.reports) {
                auto it = std::find_if(memory.begin(), memory.end(),
                                       [&](const SquadEnemy& e) { return e.enemy == s.enemy; });
                if (it == memory.end()) {
                    memory.push_back({s.enemy, s.at, s.velocity, s.time, s.time, s.npc});
                    news_.push_back({squads_[m.squad].name, s.enemy});
                    continue;
                }
                const float dx = s.at[0] - it->known[0], dy = s.at[1] - it->known[1],
                            dz = s.at[2] - it->known[2];
                if (dx * dx + dy * dy + dz * dz >= kMoveToUpdate * kMoveToUpdate) {
                    it->known = s.at;
                    it->velocity = s.velocity;
                }
                // Who saw it last, and when anyone else did (others_see).
                if (s.time >= it->seen_at) {
                    if (s.npc != it->seen_by) {
                        it->others_seen_at = it->seen_at;
                        it->seen_by = s.npc;
                    }
                    it->seen_at = s.time;
                } else if (s.npc != it->seen_by) {
                    it->others_seen_at = std::max(it->others_seen_at, s.time);
                }
            }
        }
        m.reports.clear();
    }
    // RefreshMemories: the dead and the long unseen forgotten; seen lately,
    // where they are is known.
    const Player* player = world.player();
    const double now = world.time();
    for (Squad& squad : squads_) {
        std::erase_if(squad.memory, [&](const SquadEnemy& e) {
            if (now - e.seen_at > kDiscard) {
                return true;
            }
            if (player && e.enemy == player->id()) {
                return player->dead();
            }
            return gone(e.enemy);
        });
        for (SquadEnemy& e : squad.memory) {
            if (now - e.seen_at > kFreeKnowledge) {
                continue;
            }
            if (player && e.enemy == player->id()) {
                e.known = player->feet();
                e.velocity = player->velocity();
            } else if (const Entity* enemy = world.entity(e.enemy)) {
                e.known = enemy->position();
            }
        }
    }
}

void Squads::clear() {
    squads_.clear();
    members_.clear();
    news_.clear();
}

void Squads::save_state(formats::KvNode& out) const {
    for (const Squad& squad : squads_) {
        formats::KvNode& s = formats::add_block(out, "squad");
        formats::add_value(s, "name", squad.name);
        std::string listed;
        for (const EntityId id : squad.listed) {
            listed += (listed.empty() ? "" : " ") + std::to_string(id);
        }
        formats::add_value(s, "listed", listed);
        for (const SquadEnemy& e : squad.memory) {
            formats::KvNode& m = formats::add_block(s, "enemy");
            char text[256];
            std::snprintf(text, sizeof text, "%u %g %g %g %g %g %g %.9g %.9g", e.enemy, e.known[0],
                          e.known[1], e.known[2], e.velocity[0], e.velocity[1], e.velocity[2], e.first_seen,
                          e.seen_at);
            formats::add_value(m, "memory", text);
        }
    }
    formats::KvNode& members = formats::add_block(out, "members");
    // The cuts are not kept: whoever made one and is kept makes it again
    // after the load (Entity::loaded: a script's oblivious NPC); the game's
    // (a power's hold) are gone with their hits.
    for (std::size_t id = 0; id < members_.size(); ++id) {
        if (const Member& m = members_[id]; m.squad >= 0) {
            formats::add_value(members, std::to_string(id), std::to_string(m.squad));
        }
    }
}

void Squads::load_state(const World& world, const formats::KvNode* in) {
    clear();
    if (!in) {
        return; // Every NPC joins at the next advance, as when made.
    }
    for (const formats::KvNode& s : in->children) {
        if (s.key != "squad") {
            continue;
        }
        Squad squad;
        squad.name = std::string(formats::value_of(s, "name"));
        const std::string listed(formats::value_of(s, "listed"));
        for (const char* p = listed.c_str(); *p;) {
            char* end = nullptr;
            const long id = std::strtol(p, &end, 10);
            if (end == p) {
                break;
            }
            squad.listed.push_back(static_cast<EntityId>(id));
            p = end;
        }
        for (const formats::KvNode& m : s.children) {
            if (m.key != "enemy") {
                continue;
            }
            SquadEnemy e;
            unsigned enemy = kNoEntity;
            const std::string text(formats::value_of(m, "memory"));
            if (std::sscanf(text.c_str(), "%u %f %f %f %f %f %f %lf %lf", &enemy, &e.known[0], &e.known[1],
                            &e.known[2], &e.velocity[0], &e.velocity[1], &e.velocity[2], &e.first_seen,
                            &e.seen_at) == 9) {
                e.enemy = static_cast<EntityId>(enemy);
                squad.memory.push_back(e);
            }
        }
        squads_.push_back(std::move(squad));
    }
    // Every NPC there now has been met: those in squads are restored, the
    // rest stay out of them.
    members_.resize(world.entity_count());
    for (Member& m : members_) {
        m.met = true;
    }
    if (const formats::KvNode* members = formats::block_of(*in, "members")) {
        for (const formats::KvNode& kv : members->children) {
            const auto id = static_cast<std::size_t>(std::strtoul(kv.key.c_str(), nullptr, 10));
            // "squad" (a save from before 2026-12-14: "squad cuts", the
            // cuts not taken).
            int squad = -1;
            if (id < members_.size() && std::sscanf(kv.value.c_str(), "%d", &squad) == 1) {
                members_[id].squad = squad >= 0 && squad < static_cast<int>(squads_.size()) ? squad : -1;
            }
        }
    }
}

} // namespace openbl::sim
