#pragma once

// Squads (docs/scripting/squads.md): NPCs that share a `squadname` share one
// memory of their enemies, as vampire.dll's CAI_Squad has it. Where an
// enemy was last seen, and when, is the squad's, whoever saw them; so one
// member that sees the player brings the rest.
//
// Threading (docs/ARCHITECTURE.md, decision 7): while the NPCs update, the
// memory is only read, as it stood when the world's step began. What an
// NPC sees it reports into a place of its own (report_seen), and
// World::advance merges the reports before the next step, the NPCs in the
// order of their ids. No NPC's update writes what another's reads, so what
// a squad knows does not depend on which NPC was updated first, nor on
// which thread.

#include "openbl/formats/bsp.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/sim/entity.hpp"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace openbl::sim {

class World;

// Whether NPCs of this class join their `squadname` when they are made
// (bits_CAP_SQUAD, added by the class's Spawn; ReadyNPC joins only them).
// Pedestrians, the first Tzimisce creation, werewolves, rats and a few
// others never do. TweakParam SQUAD puts an NPC of any class in one.
bool squad_class(std::string_view classname);

// What a squad remembers of one enemy (AI_EnemyInfo_t).
struct SquadEnemy {
    EntityId enemy = kNoEntity;
    formats::Vec3 known{};    // Where it was last known to be (vLastKnownLocation).
    formats::Vec3 velocity{}; // Its velocity then.
    double first_seen = -1;   // World times.
    double seen_at = -1;      // timeLastSeen.
    // Who saw it at seen_at, and when anyone else last did: what
    // others_see reads (OpenBL's). Not saved: a loaded game's sighting is
    // anyone's.
    EntityId seen_by = kNoEntity;
    double others_seen_at = -1;
};

class Squads {
public:
    // A squad's member list holds 16; the 17th to join takes the last
    // one's place in it ("Squad %s is too big!!! Replacing last member").
    // The one put out keeps its squad, and its memory, but is no longer
    // listed.
    static constexpr std::size_t kListed = 16;
    // COND_SQUAD_SEE_ENEMY: the squad's memory saw the enemy this lately.
    static constexpr double kSeeWindow = 0.2;
    // A report moves where an enemy is known to be only this far or farther.
    static constexpr float kMoveToUpdate = 12.0f;
    // Unseen this long, an enemy is forgotten (AI_DEF_ENEMY_DISCARD_TIME).
    static constexpr double kDiscard = 60.0;
    // For this long after it was last seen, where it is is known
    // (AI_DEF_FREE_KNOWLEDGE_DURATION).
    static constexpr double kFreeKnowledge = 2.5;

    // On the simulation thread, outside the NPCs' updates.
    //
    // `npc` leaves its squad, then joins (or makes) the one named, without
    // case (TweakParam SQUAD; an empty name leaves).
    void join(EntityId npc, std::string_view name);
    void leave(EntityId npc);
    // Cut off from its squad (m_iSquadDisconnected: Dominate's Mesmerize
    // and Forgetful Mind, possession): counted, so each cut needs its own
    // reconnect. Cut off, it has no squad and an empty memory.
    void disconnect(EntityId npc);
    void reconnect(EntityId npc);

    // Read anywhere.
    //
    // Whether a squad of that name was ever made (FindSquad).
    bool exists(std::string_view name) const;
    // Its squad (GetSquad): in one and not cut off; "" when not.
    std::string_view squad_of(EntityId npc) const;
    bool same_squad(EntityId a, EntityId b) const;
    // The members listed in the squad of that name, in the order they joined.
    std::vector<EntityId> listed(std::string_view name) const;
    // What `npc`'s squad remembers of `enemy`; null when it is in no squad,
    // is cut off, or its squad has no memory of them.
    const SquadEnemy* recall(EntityId npc, EntityId enemy) const;
    // COND_SQUAD_SEE_ENEMY: its squad saw `enemy` within kSeeWindow of `now`.
    bool sees(EntityId npc, EntityId enemy, double now) const;
    // The same, counting only the sightings of `npc`'s squadmates, not its
    // own (*OpenBL's*: a gunman's choice out of sight,
    // docs/scripting/melee.md#out-of-sight-out-of-reach).
    bool others_see(EntityId npc, EntityId enemy, double now) const;

    // From an NPC's own update: it sees `enemy` at `at` now (world time).
    // Writes only `npc`'s own place; read at the next advance.
    void report_seen(EntityId npc, EntityId enemy, const formats::Vec3& at, const formats::Vec3& velocity,
                     double time);

    // World::advance, first: NPCs met for the first time join their
    // `squadname` (squad classes only: ReadyNPC), the dead and the removed
    // leave, the reports are merged and the memories refreshed.
    void advance(World& world);
    // The enemies the last advance put in a squad's memory for the first
    // time, in the order merged (a member's report of an enemy its squad
    // did not remember): the news SquadNewEnemy (0x103161a0) gives every
    // member (docs/scripting/ghoul_crouchers.md#waking).
    struct News {
        std::string squad;
        EntityId enemy = kNoEntity;
    };
    const std::vector<News>& news() const { return news_; }
    void clear();
    void save_state(formats::KvNode& out) const;
    // Null (a save from before squads): every NPC joins as when made.
    void load_state(const World& world, const formats::KvNode* in);

private:
    struct Squad {
        std::string name;
        std::vector<EntityId> listed;
        std::vector<SquadEnemy> memory; // In the order first seen.
    };
    struct Sighting {
        EntityId enemy = kNoEntity;
        formats::Vec3 at{}, velocity{};
        double time = 0;
        EntityId npc = kNoEntity; // Who saw it.
    };
    struct Member {
        int squad = -1; // Into squads_; -1: none.
        int disconnected = 0;
        bool met = false;              // Seen by advance (ReadyNPC came).
        std::vector<Sighting> reports; // Its own place: written by its update only.
    };
    int find(std::string_view name) const;
    int connected_squad(EntityId npc) const;
    Member* member(EntityId npc);
    const Member* member(EntityId npc) const;
    void list(int squad, EntityId npc);
    void unlist(int squad, EntityId npc);

    std::vector<Squad> squads_;   // Made in order, kept for the map's life.
    std::vector<Member> members_; // By entity id.
    std::vector<News> news_;
};

} // namespace openbl::sim
