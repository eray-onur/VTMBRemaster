#include "openbl/sim/npc_camera.hpp"

#include "classes.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/state_tree.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/perception.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/reactions.hpp"
#include "openbl/sim/security_camera.hpp"
#include "openbl/sim/squads.hpp"
#include "openbl/sim/world.hpp"

namespace openbl::sim {

bool camera_npc_class(std::string_view classname) {
    return formats::iequals(classname, "npc_VCamera") || formats::iequals(classname, "npc_VCameraSecurity");
}

bool security_camera_npc_class(std::string_view classname) {
    return formats::iequals(classname, "npc_VCameraSecurity");
}

NpcCamera::NpcCamera(EntityId id, formats::BspEntityPairs kv) : Entity(id, std::move(kv)) {}

void NpcCamera::activate(World& world) {
    Entity::activate(world);
    link(world);
}

// GetLinkedCamera (0x10369e70): the entity of its linked_camera's name, if
// that is a security camera (the first of the name only); had once, it is
// had for good.
void NpcCamera::link(World& world) {
    if (!security_camera_npc_class(classname()) || linked_camera(world)) {
        return;
    }
    const std::vector<EntityId> named = world.find_by_name(value("linked_camera"));
    linked_ = !named.empty() && dynamic_cast<const SecurityCamera*>(world.entity(named.front()))
                  ? named.front()
                  : kNoEntity;
    link_found_ = link_found_ || linked_ != kNoEntity;
}

const SecurityCamera* NpcCamera::linked_camera(const World& world) const {
    const Entity* e = linked_ == kNoEntity ? nullptr : world.entity(linked_);
    return e && !e->removed() ? dynamic_cast<const SecurityCamera*>(e) : nullptr;
}

bool NpcCamera::input(World& world, std::string_view name, std::string_view parameter, EntityId, EntityId) {
    if (formats::iequals(name, "TweakParam")) {
        npc_tweak_param(world, *this, parameter);
        return true;
    }
    return false;
}

bool NpcCamera::look(World& world) {
    // Hidden (the precognition cameras wait so until a botch unhides them),
    // it neither looks nor forgets, as the NPCs hidden.
    if (removed() || hidden() || think_disabled()) {
        return false;
    }
    // An npc_VCameraSecurity whose camera is gone (broken: the museum's
    // OnBreak kills them besides) removes itself, once it has had one. The
    // original's asks for its camera when it looks at the player within its
    // seek distance; OpenBL's at each look (*OpenBL's*: nothing tells).
    if (security_camera_npc_class(classname())) {
        link(world);
        if (!linked_camera(world) && link_found_) {
            world.remove(id());
            return false;
        }
    }
    // Its enemy is one it hates (UpdateEnemyMemory takes only those it
    // hates or fears, CAI_BaseNPC's look; the cameras the maps place hate
    // the player or are neutral to them): the player, here (vt+0x750, the
    // security one's, takes only the player; the plain one's NPC enemies,
    // ch_zhaos_1's eyes on the Tong, wait for NPCs fighting NPCs). Dead,
    // the player is forgotten.
    const Player* p = world.player();
    if (!p || p->dead() || player_disposition(*this) != Disposition::Hate) {
        enemy_ = false;
        return false;
    }
    const double now = world.time();
    const Awareness* a = world.perception().awareness(id());
    const bool sees = a && a->sees;
    if (sees) {
        seen_at_ = now;
    }
    // Its one schedule (SCHED_VCAMERA_WAIT_INFINITE, 0x156) waits for a new
    // enemy, and keeps it: from its own look, or from its squad's memory
    // (BestEnemy takes the player from it, whoever saw them; and a member
    // that finds the player gives it to the rest, SquadNewEnemy,
    // 0x103161a0). It forgets them when the memory does, a minute unseen
    // (AI_DEF_ENEMY_DISCARD_TIME); in no squad the memory is its own.
    Squads& squads = world.squads();
    const bool known =
        sees || (squads.squad_of(id()).empty() ? seen_at_ >= 0 && now - seen_at_ <= Squads::kDiscard
                                               : squads.recall(id(), p->id()) != nullptr);
    const bool found = known && !enemy_;
    enemy_ = known;
    // What it sees, its squad knows (its own report place only).
    if (enemy_ && sees) {
        squads.report_seen(id(), p->id(), p->feet(), p->velocity(), now);
    }
    return found;
}

void NpcCamera::save_state(formats::KvNode& out) const {
    Entity::save_state(out);
    if (enemy_) {
        formats::add_value(out, "enemy", "1");
    }
    if (seen_at_ >= 0) {
        formats::add_number(out, "seen_at", seen_at_);
    }
}

void NpcCamera::load_state(World& world, const formats::KvNode& in) {
    Entity::load_state(world, in);
    enemy_ = formats::value_of(in, "enemy") == "1";
    seen_at_ = in.find("seen_at") ? formats::number_of(in, "seen_at") : -1;
}

void add_npc_camera_classes(EntityClasses& classes) {
    classes["npc_vcamera"] = make<NpcCamera>();
    classes["npc_vcamerasecurity"] = make<NpcCamera>();
}

} // namespace openbl::sim
