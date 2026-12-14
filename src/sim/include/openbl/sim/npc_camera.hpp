#pragma once

// The unseen cameras (docs/scripting/cameras.md): npc_VCamera and
// npc_VCameraSecurity, vampire.dll's CNPC_VCamera and CNPC_VCameraSecurity
// (NPC_VCamera.cpp). NPCs with no body (models/null.mdl, not solid, flying,
// never drawn) that only look: from their origin, with an NPC's seek
// distance and 0.2 view cone, by the player's stealth. One that hates the
// player and sees them, or whose squad has them in its memory, takes them
// for its enemy: OnFoundPlayer and OnFoundEnemy fire, and what it sees its
// squad knows (openbl/sim/squads.hpp), which brings the squad's fighters.
// So the maps hide them as a squad's eyes over doors and yards.
//
// Threading (docs/ARCHITECTURE.md, decision 7): a camera's look reads the
// perception's last look and its squad's memory, and writes only itself and
// its own report place in the squad; its outputs fire after every camera
// has looked, in the order of their ids (World::advance).

#include "openbl/sim/entity.hpp"

#include <string_view>

namespace openbl::sim {

class World;

// npc_VCamera, npc_VCameraSecurity (case as the maps write them).
bool camera_npc_class(std::string_view classname);

class NpcCamera final : public Entity {
public:
    NpcCamera(EntityId id, formats::BspEntityPairs kv);

    // TweakParam, as every NPC has it (npc_tweak_param). SetRelationship,
    // ScriptHide, ScriptUnhide and Kill are every entity's.
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override;

    // After each of the perception's looks (every 0.1 s, World::advance):
    // what it saw then, and what its squad remembers, decide its enemy.
    // True when it took the player for a new one: the caller fires its
    // OnFoundPlayer and OnFoundEnemy. Writes only itself and its report
    // place (Squads::report_seen).
    bool look(World& world);
    // It has the player for its enemy.
    bool has_enemy() const { return enemy_; }

    void save_state(formats::KvNode& out) const override;
    void load_state(World& world, const formats::KvNode& in) override;

private:
    bool enemy_ = false;
    // When it last saw the player itself: its memory when it is in no
    // squad (a squad's is the squad's).
    double seen_at_ = -1;
};

} // namespace openbl::sim
