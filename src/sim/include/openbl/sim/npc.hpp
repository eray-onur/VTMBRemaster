#pragma once

// NPC entities (npc_VHumanCombatant, npc_VPedestrian, ...: every class
// npc_character_class names). Alive, they are the game's: fighting
// (game::NpcCombat), reacting (game::NpcReactions), talking (the viewer's
// dialogue). Dead, the body is loot (docs/scripting/containers.md#bodies):
// what it still carries, looted as a container is (Entity::contents,
// take_item); the HUD's Lootable icon while there is something.

#include "openbl/sim/entity.hpp"

#include <string>
#include <vector>

namespace openbl::sim {

class Npc final : public Entity {
public:
    using Entity::Entity;

    // Dead (World::hurt_npc): what the body holds from now on. Its
    // additionalequipment when it was not dropped on the floor (`dropped`:
    // World::drop_weapon made a pickup of it) and is a real item (not the
    // hidden fists and claws), its alternateequipment likewise, and the
    // items its character was given.
    void fill_loot(World& world, bool dropped);
    const std::vector<std::string>& loot() const { return loot_; }

    bool can_use() const override { return !loot_.empty() || Entity::can_use(); }
    float use_radius() const override { return loot_.empty() ? Entity::use_radius() : 32.0f; }
    formats::Vec3 use_point() const override;
    // Looting the body: the loot screen (World::request_loot).
    bool use(World& world, EntityId activator) override;
    const std::vector<std::string>* contents() const override { return loot_.empty() ? nullptr : &loot_; }
    bool take_item(World& world, std::size_t index, EntityId taker) override;
    // Nothing goes into a body.
    bool give_item(World&, std::string_view, EntityId) override { return false; }

    void save_state(formats::KvNode& out) const override;
    void load_state(World& world, const formats::KvNode& in) override;

private:
    std::vector<std::string> loot_;
};

} // namespace openbl::sim
