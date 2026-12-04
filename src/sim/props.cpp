// Props that do things: switches, buttons, the prop_dynamics maps animate,
// and the ornaments NPCs wear (docs/scripting/props.md). Read from vampire.dll's CPropSwitch
// (vtable 0x104862fc), CPropButton (0x10489724) and CDynamicProp.

#include "classes.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/sound.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <optional>
#include <string>
#include <utility>

namespace openbl::sim {

namespace {

// Small props used from close by (the use ray passes within this of them).
constexpr float kPropUseRadius = 12.0f;

// The switch or button's sound, of its "soundgroup" (usable/switches/<group>/on, off).
void switch_sound(World& world, const Entity& e, std::string_view name) {
    const std::string_view group = e.value("soundgroup");
    if (!group.empty()) {
        world.play_sound(e.id(), world.scheme_sound("usable/switches/" + std::string(group), name));
    }
}

// How long the original takes to notice a sequence has played: its props
// think every 0.1 s.
double played_after(float seconds) {
    return 0.1 * std::max(1.0, std::ceil(static_cast<double>(seconds) / 0.1 - 1e-3));
}

// prop_switch: a lever, a valve, a manhole. Used, it fires OnUse (OnLockedUse
// when locked) and turns on or off: its "on" or "off" sound, its "activate"
// or "deactivate" sequence, and when that has played (CPropSwitchSwitchThink,
// 0x1020dd70) its skin (1 on, 0 off), OnActivate or OnDeactivate, and its
// "idle_on" or "idle_off" pose. Its "linkedswitch" turns with it. Spawnflag
// 8192 starts it on, 16384 locked. Toggle uses it; Activate and Deactivate
// turn it if it is not so already; Lock and Unlock.
class PropSwitch final : public Entity {
public:
    PropSwitch(EntityId id, formats::BspEntityPairs kv) : Entity(id, std::move(kv)) {
        locked_ = (spawnflags() & 16384) != 0;
        active_ = (spawnflags() & 8192) != 0;
    }
    void spawn(World& world) override {
        Entity::spawn(world);
        rest(world);
    }
    void activate(World& world) override {
        Entity::activate(world);
        if (const std::string_view name = value("linkedswitch"); !name.empty()) {
            for (const EntityId id : world.find_by_name(name)) {
                if (id != this->id() && dynamic_cast<PropSwitch*>(world.entity(id))) {
                    linked_ = id;
                    break;
                }
            }
        }
    }
    // Entered again: "reset_state" 1 puts it off, 2 on (0x1020e100).
    void revisit(World& world) override {
        const int reset = static_cast<int>(number("reset_state"));
        if (reset == 1 || reset == 2) {
            active_ = reset == 2;
            turning_.reset();
            set_next_think(std::nullopt);
            rest(world);
        }
    }
    float use_radius() const override { return kPropUseRadius; }
    bool can_use() const override { return true; }
    bool is_locked(const World&) const override { return locked_; }
    bool active() const { return active_; }

    bool use(World& world, EntityId activator) override {
        if (locked_) {
            fire_output(world, "OnLockedUse", activator);
            return true;
        }
        fire_output(world, "OnUse", activator);
        const bool on = !active_;
        turn(world, on, activator);
        if (auto* other = dynamic_cast<PropSwitch*>(world.entity(linked_)); other && !other->removed()) {
            other->turn(world, on, activator);
        }
        return true;
    }
    bool input(World& world, std::string_view name, std::string_view, EntityId activator, EntityId) override {
        if (iequals(name, "Toggle")) {
            use(world, activator);
        } else if (iequals(name, "Activate")) {
            if (!active_) {
                turn(world, true, activator);
            }
        } else if (iequals(name, "Deactivate")) {
            if (active_) {
                turn(world, false, activator);
            }
        } else if (iequals(name, "Lock") || iequals(name, "Unlock")) {
            locked_ = iequals(name, "Lock");
            world.touch();
        } else {
            return false;
        }
        return true;
    }
    void think(World& world) override {
        if (!turning_) {
            return;
        }
        const bool on = *turning_;
        turning_.reset();
        set_skin(world, on ? 1 : 0);
        fire_output(world, on ? "OnActivate" : "OnDeactivate", activator_);
    }
    void save_state(formats::KvNode& out) const override {
        Entity::save_state(out);
        formats::add_value(out, "locked", locked_ ? "1" : "0");
        formats::add_value(out, "active", active_ ? "1" : "0");
        if (turning_) {
            formats::add_value(out, "turning", *turning_ ? "1" : "0");
            formats::add_number(out, "activator", activator_);
        }
    }
    void load_state(World& world, const formats::KvNode& in) override {
        Entity::load_state(world, in);
        locked_ = formats::value_of(in, "locked") == "1";
        active_ = formats::value_of(in, "active") == "1";
        turning_.reset();
        if (const std::string_view t = formats::value_of(in, "turning"); !t.empty()) {
            turning_ = t == "1";
            activator_ = static_cast<EntityId>(formats::number_of(in, "activator", kNoEntity));
        }
    }

private:
    // SetActive (0x1020dce0): the sound and the sequence now; the rest when
    // the sequence has played (at once for a model without it).
    void turn(World& world, bool on, EntityId activator) {
        switch_sound(world, *this, on ? "on" : "off");
        active_ = on;
        activator_ = activator;
        turning_ = on;
        const std::string sequence = on ? "activate" : "deactivate";
        const float seconds = world.sequence_seconds(value("model"), sequence).value_or(0.0f);
        set_animation(world, Animation{sequence, world.time(), seconds, on ? "idle_on" : "idle_off"});
        // Nothing is known of a model that cannot be read: then at once.
        set_next_think(world.time() + (seconds > 0 ? played_after(seconds) : 0.0));
    }
    // As it stands when nothing turns it.
    void rest(World& world) {
        set_skin(world, active_ ? 1 : 0);
        set_animation(world, Animation{active_ ? "idle_on" : "idle_off", world.time(), 0.0f, {}});
    }

    bool locked_ = false;
    bool active_ = false;
    std::optional<bool> turning_; // Its sequence plays: on or off when it ends.
    EntityId activator_ = kNoEntity;
    EntityId linked_ = kNoEntity;
};

// prop_button: an elevator's button, a keypad's key. Pressed, it fires
// OnPressed and goes to the state after its "current_state" (back to the
// first past "max_states"); locked ("locked" 1), OnPressedLocked and its
// "off" sound. A state set (0x10215ad0) fires OnSetState<state + 1>, shows
// as that skin, and plays its "on" sound. The SetState input counts states
// from 1, within the button's. The state the presses count from stays the
// map's, as the original never writes it: a two-state button lights
// (OnSetState2) at every press, and the map puts it out again (SetState 1).
class PropButton final : public Entity {
public:
    PropButton(EntityId id, formats::BspEntityPairs kv) : Entity(id, std::move(kv)) {
        locked_ = value("locked") == "1";
        max_states_ = std::clamp(static_cast<int>(number("max_states")), 0, 7);
        state_ = std::clamp(static_cast<int>(number("current_state")), 0, max_states_);
    }
    void spawn(World& world) override {
        Entity::spawn(world);
        set_skin(world, state_);
    }
    float use_radius() const override { return kPropUseRadius; }
    bool can_use() const override { return true; }
    bool is_locked(const World&) const override { return locked_; }
    bool use(World& world, EntityId activator) override {
        if (locked_) {
            fire_output(world, "OnPressedLocked", activator);
            switch_sound(world, *this, "off");
            return true;
        }
        fire_output(world, "OnPressed", activator);
        set_state(world, state_ >= max_states_ ? 0 : state_ + 1, activator);
        return true;
    }
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator, EntityId) override {
        if (iequals(name, "Lock") || iequals(name, "Unlock")) {
            locked_ = iequals(name, "Lock");
            world.touch();
        } else if (iequals(name, "ToggleLock")) {
            locked_ = !locked_;
            world.touch();
        } else if (iequals(name, "Use")) {
            use(world, activator);
        } else if (iequals(name, "SetState")) {
            // A button with no states has none to set (the original then
            // reads before its outputs' table).
            if (max_states_ > 0) {
                const int state = std::atoi(std::string(parameter).c_str()) - 1;
                set_state(world, std::clamp(state, 0, max_states_ - 1), activator);
            }
        } else {
            return false;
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

private:
    void set_state(World& world, int state, EntityId activator) {
        fire_output(world, "OnSetState" + std::to_string(state + 1), activator);
        set_skin(world, state);
        switch_sound(world, *this, "on");
    }

    bool locked_ = false;
    int max_states_ = 0;
    int state_ = 0;
};

// prop_dynamic: a model that can play its sequences (vampire.dll's
// CDynamicProp, datadesc 0x1058d53c). Its "LoopSequence" starts within a
// second of the map (0x101906c0). SetAnimation (0x10190a00) plays a sequence
// by its label from the start: OnAnimationBegun at once; one that does not
// loop fires OnAnimationDone at the first tenth of a second past its end,
// and the prop holds its last frame; one that loops never does. A name the
// model lacks does nothing.
class PropDynamic : public Entity {
public:
    using Entity::Entity;

    void activate(World& world) override {
        Entity::activate(world);
        const std::string_view loop = value("LoopSequence");
        if (!loop.empty() && world.sequence_seconds(value("model"), loop)) {
            // RandomFloat(0.1, 0.99) on: OpenBL's is the same for a prop every time.
            const double roll = static_cast<double>(id()) * 0.6180339887;
            starting_ = true;
            set_next_think(world.time() + 0.1 + 0.89 * (roll - std::floor(roll)));
        }
    }
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId, EntityId) override {
        if (!iequals(name, "SetAnimation")) {
            return false;
        }
        if (world.sequence_seconds(value("model"), parameter)) {
            start(world, parameter);
        }
        return true;
    }
    void think(World& world) override {
        if (std::exchange(starting_, false)) {
            start(world, value("LoopSequence"));
        } else if (std::exchange(playing_, false)) {
            fire_output(world, "OnAnimationDone", id());
        }
    }
    void save_state(formats::KvNode& out) const override {
        Entity::save_state(out);
        if (playing_) {
            formats::add_value(out, "playing", "1");
        }
        if (starting_) {
            formats::add_value(out, "starting", "1");
        }
    }
    void load_state(World& world, const formats::KvNode& in) override {
        Entity::load_state(world, in);
        playing_ = formats::value_of(in, "playing") == "1";
        starting_ = formats::value_of(in, "starting") == "1";
    }

private:
    void start(World& world, std::string_view sequence) {
        const float seconds = world.sequence_seconds(value("model"), sequence).value_or(0.0f);
        const bool loops = world.sequence_loops(value("model"), sequence);
        set_animation(world, Animation{std::string(sequence), world.time(), seconds, {}, loops});
        fire_output(world, "OnAnimationBegun", kNoEntity);
        starting_ = false;
        playing_ = !loops;
        set_next_think(playing_ ? std::optional(world.time() + played_after(seconds)) : std::nullopt);
    }

    bool starting_ = false; // Its LoopSequence is about to start.
    bool playing_ = false;  // A sequence that ends plays: OnAnimationDone at its end.
};

// prop_dynamic_ornament: a prop worn or held by someone (COrnamentProp,
// datadesc 0x1058d7a4): Romero's shotgun, the prophet's sign. It is merged
// onto its "InitialOwner" as the map starts (the first entity of that name;
// with none, it removes itself), or by SetAttached; Detach takes it off.
// Worn by nobody it is not drawn.
class OrnamentProp final : public PropDynamic {
public:
    using PropDynamic::PropDynamic;

    EntityId worn_by() const override { return owner_; }
    void activate(World& world) override {
        PropDynamic::activate(world);
        if (const std::string_view owner = value("InitialOwner"); !owner.empty()) {
            attach(world, owner);
        }
    }
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override {
        if (iequals(name, "SetAttached")) {
            attach(world, parameter);
        } else if (iequals(name, "Detach")) {
            owner_ = kNoEntity;
            world.touch();
        } else if (iequals(name, "SetParent")) {
            // The maps send it with SetAttached: wearing it follows already.
        } else {
            return PropDynamic::input(world, name, parameter, activator, caller);
        }
        return true;
    }
    void save_state(formats::KvNode& out) const override {
        PropDynamic::save_state(out);
        if (owner_ != kNoEntity) {
            formats::add_number(out, "owner", owner_);
        }
    }
    void load_state(World& world, const formats::KvNode& in) override {
        PropDynamic::load_state(world, in);
        owner_ = in.find("owner") ? static_cast<EntityId>(formats::number_of(in, "owner")) : kNoEntity;
    }

private:
    void attach(World& world, std::string_view name) {
        owner_ = kNoEntity;
        for (const EntityId id : world.find_by_name(name)) {
            if (const Entity* e = world.entity(id); e && !e->removed() && id != this->id()) {
                owner_ = id;
                break;
            }
        }
        if (owner_ == kNoEntity) {
            world.remove(id()); // "could not find entity to attach to, deleting..."
        }
        world.touch();
    }

    EntityId owner_ = kNoEntity;
};

// A prop that moves (docs/scripting/physics.md): its body is the world's
// (World::physics, made with its collision); these are the inputs the maps
// send it.
class PhysicsProp final : public Entity {
public:
    using Entity::Entity;

    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override {
        PhysicsProps& physics = world.physics();
        if (iequals(name, "Wake")) {
            physics.wake(id());
        } else if (iequals(name, "Sleep")) {
            physics.sleep(id());
        } else if (iequals(name, "EnableMotion")) {
            physics.set_frozen(id(), false);
        } else if (iequals(name, "DisableMotion")) {
            physics.set_frozen(id(), true);
        } else {
            return Entity::input(world, name, parameter, activator, caller);
        }
        world.touch();
        return true;
    }

    // The physics hand (docs/scripting/physics.md#the-physics-hand): use
    // takes hold of it where the player's eyes meet it, if their Strength
    // lifts it. (Whether it can be is the HUD's to show: World::use_icon.)
    bool can_use() const override { return true; }
    bool use(World& world, EntityId activator) override {
        const Player* player = world.player();
        if (!player || activator != player->id() || !world.physics().has(id())) {
            return false;
        }
        const formats::Vec3 eye = player->eye(), dir = player->view_direction();
        const formats::Vec3 far{eye[0] + dir[0] * 128.0f, eye[1] + dir[1] * 128.0f, eye[2] + dir[2] * 128.0f};
        const Trace t = world.trace_prop(id(), eye, far);
        const formats::Vec3 at = t.fraction < 1.0f ? t.end : world.physics().body(id())->x;
        return world.physics().grab(world, id(), at);
    }
};

} // namespace

void add_prop_classes(EntityClasses& classes) {
    classes["prop_switch"] = make<PropSwitch>();
    classes["prop_button"] = make<PropButton>();
    classes["prop_dynamic"] = make<PropDynamic>();
    classes["dynamic_prop"] = make<PropDynamic>();
    classes["prop_dynamic_ornament"] = make<OrnamentProp>();
    classes["prop_physics"] = make<PhysicsProp>();
}

} // namespace openbl::sim
