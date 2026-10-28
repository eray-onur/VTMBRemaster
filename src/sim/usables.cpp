// Things the player uses: door knobs, buttons, switches and items lying about.

#include "classes.hpp"

#include "openbl/sim/player.hpp"
#include "openbl/sim/sound.hpp"

#include <algorithm>
#include <array>

namespace openbl::sim {

namespace {

// Small props used from close by (the use ray passes within this of them).
constexpr float kPropUseRadius = 12.0f;

// prop_doorknob, prop_doorknob_electronic: using one uses the door it is
// parented to. (Lockpicking, keys and hacking come with the game rules.)
class DoorKnob final : public Entity {
public:
    using Entity::Entity;
    float use_radius() const override { return kPropUseRadius; }
    bool can_use() const override { return parent() != kNoEntity; }
    bool is_locked(const World& world) const override {
        const Entity* door = world.entity(parent());
        return door && door->is_locked(world);
    }
    bool use(World& world, EntityId activator) override {
        fire_output(world, "OnUseBegin", activator);
        Entity* door = world.entity(parent());
        const bool used = door && !door->removed() && door->use(world, activator);
        fire_output(world, "OnUseEnd", activator);
        return used;
    }
};

// item_* (the item's class, as vdata/items names it): lying in the world,
// the player picks it up by using it (it joins their inventory) and it goes.
// OnPlayerPickup fires.
class ItemPickup final : public Entity {
public:
    using Entity::Entity;
    float use_radius() const override { return 16.0f; }
    bool can_use() const override { return !hidden(); }
    bool use(World& world, EntityId activator) override {
        Player* player = world.player();
        Character* c = player ? player->character() : nullptr;
        if (hidden() || !c) {
            return false;
        }
        ++c->items[classname()];
        // Its "pickup" sound, from the player (the item goes now).
        play_item_sound(world, classname(), "pickup", player->id());
        fire_output(world, "OnPlayerPickup", activator);
        world.remove(id());
        return true;
    }
};

// func_button: OnPressed and OnIn when used, OnOut when it comes back after
// "wait" seconds (-1: it stays in, and cannot be pressed again). Spawnflag
// 2048 starts it locked: then it fires OnUseLocked. Lock and Unlock.
class FuncButton final : public Entity {
public:
    FuncButton(EntityId id, formats::BspEntityPairs kv) : Entity(id, std::move(kv)) {
        locked_ = (spawnflags() & 2048) != 0;
    }
    bool can_use() const override { return true; }
    bool use(World& world, EntityId activator) override {
        if (locked_) {
            fire_output(world, "OnUseLocked", activator);
            world.play_sound(id(), std::string(value("locked_sound")));
            return true;
        }
        if (in_) {
            return true;
        }
        in_ = true;
        // Its sound: "sounds" (a file), else its "soundgroup"'s switch on.
        if (const std::string_view file = value("sounds"); !file.empty() && file != "0") {
            world.play_sound(id(), std::string(file));
        } else if (const std::string_view group = value("soundgroup"); !group.empty()) {
            world.play_sound(id(), world.scheme_sound("usable/switches/" + std::string(group), "on"));
        }
        activator_ = activator;
        fire_output(world, "OnPressed", activator);
        fire_output(world, "OnIn", activator);
        if (const float wait = number("wait", 1.0f); wait >= 0) {
            set_next_think(world.time() + std::max(wait, 0.1f));
        }
        return true;
    }
    void think(World& world) override {
        in_ = false;
        fire_output(world, "OnOut", activator_);
    }
    void save_state(formats::KvNode& out) const override {
        Entity::save_state(out);
        formats::add_value(out, "locked", locked_ ? "1" : "0");
        formats::add_value(out, "in", in_ ? "1" : "0");
        formats::add_number(out, "activator", activator_);
    }
    void load_state(World& world, const formats::KvNode& in) override {
        Entity::load_state(world, in);
        locked_ = formats::value_of(in, "locked") == "1";
        in_ = formats::value_of(in, "in") == "1";
        activator_ = static_cast<EntityId>(formats::number_of(in, "activator", kNoEntity));
    }
    bool input(World& world, std::string_view name, std::string_view, EntityId activator, EntityId) override {
        if (iequals(name, "Lock")) {
            locked_ = true;
        } else if (iequals(name, "Unlock")) {
            locked_ = false;
        } else if (iequals(name, "Press")) {
            use(world, activator);
        } else {
            return false;
        }
        return true;
    }

private:
    bool locked_;

public:
    bool is_locked(const World&) const override { return locked_; }
    bool in_ = false;
    EntityId activator_ = kNoEntity;
};

// prop_button: OnPressed (OnPressedLocked when locked); prop_switch: OnUse.
class PropButton final : public Entity {
public:
    PropButton(EntityId id, formats::BspEntityPairs kv) : Entity(id, std::move(kv)) {
        locked_ = (spawnflags() & 2048) != 0;
    }
    float use_radius() const override { return kPropUseRadius; }
    bool can_use() const override { return true; }
    bool use(World& world, EntityId activator) override {
        const std::string_view group = value("soundgroup");
        const std::string folder = "usable/switches/" + std::string(group);
        if (classname() == "prop_switch") {
            fire_output(world, "OnUse", activator);
            // A switch turns on and off in turn.
            on_ = !on_;
            if (!group.empty()) {
                world.play_sound(id(), world.scheme_sound(folder, on_ ? "on" : "off"));
            }
        } else {
            if (!group.empty() && !locked_) {
                world.play_sound(id(), world.scheme_sound(folder, "on"));
            }
            fire_output(world, locked_ ? "OnPressedLocked" : "OnPressed", activator);
        }
        return true;
    }
    void save_state(formats::KvNode& out) const override {
        Entity::save_state(out);
        formats::add_value(out, "locked", locked_ ? "1" : "0");
    }
    void load_state(World& world, const formats::KvNode& in) override {
        Entity::load_state(world, in);
        locked_ = formats::value_of(in, "locked") == "1";
    }
    bool input(World&, std::string_view name, std::string_view, EntityId, EntityId) override {
        if (iequals(name, "Lock") || iequals(name, "Unlock")) {
            locked_ = iequals(name, "Lock");
            return true;
        }
        return false;
    }

private:
    bool locked_;

public:
    bool is_locked(const World&) const override { return locked_; }
    bool on_ = false; // A prop_switch: on after an odd number of uses.
};

} // namespace

std::unique_ptr<Entity> make_item(EntityId id, formats::BspEntityPairs kv) {
    return std::make_unique<ItemPickup>(id, std::move(kv));
}

void add_usable_classes(EntityClasses& classes) {
    classes["prop_doorknob"] = make<DoorKnob>();
    classes["prop_doorknob_electronic"] = make<DoorKnob>();
    classes["func_button"] = make<FuncButton>();
    classes["prop_button"] = make<PropButton>();
    classes["prop_switch"] = make<PropButton>();
}

namespace {

// The icons by number, as entities' use_icon, locked_icon and key_icon give
// them (client.dll's table at 0x102700b0; 0 none).
constexpr std::array<std::string_view, 73> kUseIcons = {
    "", "CarryBody", "Hacking", "Intrusion", "Key", "accesscard", "Lootable", "Monitor", "Phone", "PhysicsHand",
    "Portal", "Stakeable", "Switchable", "Sewer", "Talk_Female", "Talk_Male", "Nosferatu_Warning", "Use_Bomb", "Note",
    "stealth_succeed", "stealth_chance", "Button_1", "Button_2", "Button_3", "Button_4", "Button_5", "Button_6",
    "Button_7", "Button_8", "Button_G", "Button_Locked", "Button_Up", "Button_Down", "stop", "drop", "arrowright",
    "arrowleft", "sconce", "reeltoreel", "key", "clipboard", "printedpapers", "spotlight", "phonograph", "phonograph",
    "cashregister", "giovanbook", "payphone", "webcam", "button_penthouse", "bustopmap", "sewermap", "deadbody",
    "electroniclock", "electroniclocked", "breakable", "bustopmap", "sewerlines", "door_playerwanted",
    "door_transition", "sewer_transition", "pedestal", "dance_male", "dance_female", "switch", "valve", "malkchaos",
    "malkkey", "malkmind", "malkorder", "malksight", "malktime", "push",
};

std::string icon_material(int n) {
    return n > 0 && n < static_cast<int>(kUseIcons.size()) ? "hud/context_icons/" + std::string(kUseIcons[static_cast<std::size_t>(n)])
                                                           : std::string();
}

} // namespace

std::optional<World::UseIcon> World::use_icon(EntityId target) const {
    const Entity* e = entity(target);
    if (!e || e->removed() || !e->can_use()) {
        return std::nullopt;
    }
    // Someone to talk to: their gender's mouth (the footage; no glow).
    if (e->talks()) {
        UseIcon icon;
        icon.material = icon_material(npc_female(*this, target) ? 14 : 15);
        icon.talk = true;
        return icon;
    }
    UseIcon icon;
    // Door knobs glow by their lock (client.dll's hud/LockHighlight_*);
    // the rest highlights/default.
    if (e->classname().starts_with("prop_doorknob")) {
        icon.highlight = e->is_locked(*this) ? "hud/LockHighlight_LOCKED" : "hud/LockHighlight_OPEN";
    } else {
        icon.highlight = "highlights/default";
    }
    // What the map gives it: locked, its locked_icon; else its use_icon.
    // (key_icon, for a locked one whose key the player carries, waits for keys.)
    const auto number = [&](std::string_view key) { return std::atoi(std::string(e->value(key)).c_str()); };
    if (!e->value("use_icon").empty() || !e->value("locked_icon").empty()) {
        icon.material = icon_material(e->is_locked(*this) && !e->value("locked_icon").empty() ? number("locked_icon")
                                                                                           : number("use_icon"));
    } else if (e->classname() == "prop_hacking") {
        icon.material = icon_material(2); // Computers: Hacking (the footage).
    } else if (rules_ && e->classname().starts_with("item_")) {
        // An item lying about: its picture (the inventory's selected tile)
        // and its name; weapons glow red.
        if (const auto it = rules_->item_defs.find(std::string(e->classname())); it != rules_->item_defs.end()) {
            icon.material = it->second.sprite;
            icon.label = it->second.print_name;
        }
        if (e->classname().starts_with("item_w_")) {
            icon.highlight = "highlights/weapon";
        }
    }
    if (icon.material.empty()) {
        return std::nullopt;
    }
    return icon;
}

} // namespace openbl::sim
