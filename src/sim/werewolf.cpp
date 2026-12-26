#include "openbl/sim/werewolf.hpp"

#include "classes.hpp"
#include "openbl/sim/player.hpp"

#include <cstdlib>
#include <string>

namespace openbl::sim {

WerewolfHint::WerewolfHint(EntityId id, formats::BspEntityPairs kv) : Entity(id, std::move(kv)) {
    // The hint-type check (0x102d7d30): a werewolf hint keeps its type only
    // if it is one of the werewolf's.
    const int type = static_cast<int>(number("hinttype", 0.0f));
    if (type >= static_cast<int>(WerewolfHintType::RoofJumpDown) &&
        type <= static_cast<int>(WerewolfHintType::ObsDoorSqueeze)) {
        type_ = static_cast<WerewolfHintType>(type);
    }
    enabled_ = number("StartHintDisabled", 0.0f) == 0.0f;
    user_data_ = number("UserData", 0.0f);
    group_ = static_cast<int>(number("group_id", 0.0f));
}

bool WerewolfHint::input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
                         EntityId caller) {
    if (iequals(name, "EnableHint")) {
        enabled_ = true;
    } else if (iequals(name, "DisableHint")) {
        enabled_ = false;
    } else if (iequals(name, "SetUserData")) {
        user_data_ = static_cast<float>(std::atof(std::string(parameter).c_str()));
    } else {
        if (iequals(name, "ScriptHide") || iequals(name, "ScriptUnhide")) {
            // CAI_Hint's ScriptHide and ScriptUnhide (0x102d0860,
            // 0x102d0890): disabled with the one, enabled with the other.
            enabled_ = iequals(name, "ScriptUnhide");
        }
        return Entity::input(world, name, parameter, activator, caller);
    }
    world.touch();
    return true;
}

void WerewolfHint::fire_anim_event(World& world, int n, EntityId npc) {
    if (n >= 1 && n <= 8 && !removed()) {
        fire_output(world, "OnAnimEvent" + std::to_string(n), npc);
    }
}

void WerewolfHint::save_state(formats::KvNode& out) const {
    Entity::save_state(out);
    formats::add_value(out, "enabled", enabled_ ? "1" : "0");
    formats::add_number(out, "user_data", user_data_);
    formats::add_number(out, "group", group_);
}

void WerewolfHint::load_state(World& world, const formats::KvNode& in) {
    Entity::load_state(world, in);
    enabled_ = formats::value_of(in, "enabled") != "0";
    user_data_ = static_cast<float>(formats::number_of(in, "user_data", user_data_));
    group_ = static_cast<int>(formats::number_of(in, "group", group_));
}

bool WerewolfZone::active_for_npcs() const {
    // Touch is past the trigger's filters: whatever touches it.
    return enabled() && !hidden() && !removed();
}

std::uint32_t WerewolfZone::bit_for(const World& world, EntityId who) const {
    const Player* p = world.player();
    const bool player = p && who == p->id();
    const bool wolf = !player && who == the_werewolf(world);
    if (!player && !wolf) {
        return 0;
    }
    using namespace werewolf_zone;
    switch (zone_type()) {
    case 0:
        // The two big zones, told apart by name.
        if (iequals(targetname(), "player_outside_trigger")) {
            return player ? PlayerOutside : WolfOutside;
        }
        if (iequals(targetname(), "player_inside_trigger")) {
            return player ? PlayerInside : WolfInside;
        }
        return 0;
    case 1:
        return wolf ? NoTallAnims : 0;
    case 2:
        return player ? PlayerOnBreakable : 0;
    case 3:
        return player ? PlayerOnPlatform : WolfOnPlatform;
    case 4:
        return wolf ? Type4 : 0;
    case 5:
        return wolf ? Type5 : 0;
    case 6:
        return wolf ? Underground : 0;
    case 7:
        return player ? PlayerInBathroom : 0;
    case 8:
        return player ? PlayerInStation : 0;
    default:
        return 0;
    }
}

void WerewolfZone::start_touch(World& world, EntityId activator) {
    const Player* p = world.player();
    if (p && activator == p->id()) {
        player_inside_ = true;
        if (active()) {
            Trigger::start_touch(world, activator); // The trigger's own outputs, for the player.
        }
    }
    touching(world, activator);
}

void WerewolfZone::touching(World& world, EntityId activator) {
    reports_ |= bit_for(world, activator); // Re-asserted every tick while inside.
}

void WerewolfZone::end_touch(World& world, EntityId activator) {
    const Player* p = world.player();
    const bool player = p && activator == p->id();
    if (player) {
        player_inside_ = false;
        if (active()) {
            Trigger::end_touch(world, activator);
        }
    }
    const std::uint32_t bit = bit_for(world, activator);
    // The werewolf leaving a platform or underground zone sets its bit again.
    if (!player && (zone_type() == 3 || zone_type() == 6)) {
        reports_ |= bit;
    } else {
        reports_ &= ~bit;
    }
}

EntityId the_werewolf(const World& world) {
    for (const EntityId id : world.find_by_class("npc_VWerewolf")) {
        const Entity* e = world.entity(id);
        if (e && !e->removed()) {
            return id;
        }
    }
    return kNoEntity;
}

bool in_brush(const World& world, EntityId brush, const formats::Vec3& point) {
    const Entity* e = world.entity(brush);
    if (!e) {
        return false;
    }
    const std::string_view model = e->value("model");
    if (model.size() < 2 || model[0] != '*') {
        return false;
    }
    const auto index = static_cast<std::size_t>(std::strtoul(std::string(model.substr(1)).c_str(), nullptr, 10));
    Transform pose = Transform::translate(e->origin());
    if (const auto carried = world.render_transform(brush)) {
        pose = carried->after(pose);
    }
    return world.collision().trace_moved(index, pose, point, point, {0, 0, 0}, {0, 0, 0}, contents::Any).start_solid;
}

void add_werewolf_classes(EntityClasses& classes) {
    classes["info_node_werewolf_hint"] = make<WerewolfHint>();
    classes["trigger_werewolf_zone"] = make<WerewolfZone>();
}

} // namespace openbl::sim
