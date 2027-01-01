#pragma once

// Touch triggers: a brush volume the world checks the player against after
// each move (World::update_touches), and the NPCs against as they are moved
// (docs/scripting/triggers.md#npcs). Enable, Disable, Toggle; StartDisabled;
// hidden triggers do not fire.

#include "openbl/sim/entity.hpp"

namespace openbl::sim {

class Trigger : public Entity {
public:
    Trigger(EntityId id, formats::BspEntityPairs kv);

    // Whether the player can touch it now (spawnflag 1).
    virtual bool active() const;
    // Whether NPCs can (spawnflag 2).
    virtual bool active_for_npcs() const;
    // Whether every NPC is checked against it, whatever its spawnflags (a
    // werewolf zone's Touch is past the filters).
    virtual bool sees_all_npcs() const { return false; }
    // Whether physics objects can (spawnflag 8: a prop flying into it).
    bool active_for_props() const;
    // Whether moving brushes can (spawnflag 4: a lift, a cable car).
    bool active_for_movers() const;
    // Whether `activator` passes its filter ("filtername"; none: everyone).
    bool accepts(World& world, EntityId activator) const;
    // Whether the player can use it from a distance (looking at its volume
    // and pressing use), as Bloodlines' doors to other maps.
    // A trigger_changelevel: arriving inside one does not touch it.
    virtual bool changes_level() const { return false; }
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override;
    // m_bDisabled.
    void restore(World& world, const SavedFields& saved) override;
    void save_state(formats::KvNode& out) const override;
    void load_state(World& world, const formats::KvNode& in) override;

    // The player (or an NPC) entered, is still inside (each check), left.
    virtual void start_touch(World& world, EntityId activator);
    virtual void touching(World& world, EntityId activator);
    virtual void end_touch(World& world, EntityId activator);

protected:
    bool enabled() const { return enabled_; }

private:
    bool enabled_ = true;
};

} // namespace openbl::sim
