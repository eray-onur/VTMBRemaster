// Things the player uses: door knobs, buttons, switches and items lying about.

#include "classes.hpp"

#include "openbl/sim/player.hpp"

#include <algorithm>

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

} // namespace openbl::sim
