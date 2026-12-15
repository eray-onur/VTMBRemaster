#pragma once

// The unseen cameras (docs/scripting/cameras.md): npc_VCamera and
// npc_VCameraSecurity, vampire.dll's CNPC_VCamera and CNPC_VCameraSecurity
// (NPC_VCamera.cpp). NPCs with no body (models/null.mdl, not solid, flying,
// never drawn) that only look: from their origin, with an NPC's seek
// distance and 0.2 view cone, by the player's stealth. One that hates the
// player and sees them, or whose squad has them in its memory, takes them
// for its enemy: OnFoundPlayer and OnFoundEnemy fire, and what it sees its
// squad knows (openbl/sim/squads.hpp), which brings the squad's fighters.
// So the maps hide them as a squad's eyes over doors and yards. An
// npc_VCameraSecurity sees through the security camera it is linked to
// (openbl/sim/security_camera.hpp), and only once that has sounded its
// alarm.
//
// Threading (docs/ARCHITECTURE.md, decision 7): a camera's look reads the
// perception's last look and its squad's memory, and writes only itself and
// its own report place in the squad; its outputs fire after every camera
// has looked, in the order of their ids (World::advance).

#include "openbl/sim/entity.hpp"

#include <string_view>

namespace openbl::sim {

class SecurityCamera;
class World;

// npc_VCamera, npc_VCameraSecurity (case as the maps write them).
bool camera_npc_class(std::string_view classname);
// npc_VCameraSecurity alone.
bool security_camera_npc_class(std::string_view classname);

class NpcCamera final : public Entity {
public:
    NpcCamera(EntityId id, formats::BspEntityPairs kv);

    // An npc_VCameraSecurity finds its linked_camera by name.
    void activate(World& world) override;

    // TweakParam, as every NPC has it (npc_tweak_param). SetRelationship,
    // ScriptHide, ScriptUnhide and Kill are every entity's.
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override;

    // After each of the perception's looks (every 0.1 s, World::advance):
    // what it saw then, and what its squad remembers, decide its enemy.
    // True when it took the player for a new one: the caller fires its
    // OnFoundPlayer and OnFoundEnemy. Writes only itself and its report
    // place (Squads::report_seen). An npc_VCameraSecurity whose security
    // camera is gone, once it had one, removes itself.
    bool look(World& world);
    // An npc_VCameraSecurity's security camera (GetLinkedCamera,
    // 0x10369e70: its linked_camera, by name); null when it has none, and
    // for the plain cameras. Its look is that camera's: FInViewCone
    // (0x10369fb0) the camera's cone, FVisible (0x10369ff0) the camera
    // having spotted the player and seeing them still.
    const SecurityCamera* linked_camera(const World& world) const;
    // It has the player for its enemy.
    bool has_enemy() const { return enemy_; }

    void save_state(formats::KvNode& out) const override;
    void load_state(World& world, const formats::KvNode& in) override;

private:
    void link(World& world);

    bool enemy_ = false;
    EntityId linked_ = kNoEntity;
    bool link_found_ = false; // It has had one (+0x6668).
    // When it last saw the player itself: its memory when it is in no
    // squad (a squad's is the squad's).
    double seen_at_ = -1;
};

} // namespace openbl::sim
