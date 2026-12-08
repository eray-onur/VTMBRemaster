// Touch triggers: brush volumes that fire outputs when the player enters,
// stays in and leaves them.

#include "classes.hpp"
#include "openbl/sim/filters.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/triggers.hpp"

#include <cmath>
#include <cstdlib>
#include <string>

namespace openbl::sim {

Trigger::Trigger(EntityId id, formats::BspEntityPairs kv) : Entity(id, std::move(kv)) {
    enabled_ = number("StartDisabled") == 0;
}

bool Trigger::active() const {
    // Spawnflag 1: clients (the player) touch it.
    return enabled_ && !hidden() && !removed() && (spawnflags() & 1);
}

bool Trigger::active_for_npcs() const {
    // Spawnflag 2: NPCs do (Source's PassesTriggerFilters).
    return enabled_ && !hidden() && !removed() && (spawnflags() & 2);
}

bool Trigger::active_for_props() const {
    // Spawnflag 8: physics objects do (Source's SF_TRIGGER_ALLOW_PHYSICS).
    return enabled_ && !hidden() && !removed() && (spawnflags() & 8);
}

bool Trigger::accepts(World& world, EntityId activator) const {
    const std::string_view filter = value("filtername");
    return filter.empty() || passes_filter(world, filter, activator);
}

void Trigger::restore(World& world, const SavedFields& saved) {
    Entity::restore(world, saved);
    enabled_ = saved_int(saved, "m_bDisabled") == 0;
}

void Trigger::save_state(formats::KvNode& out) const {
    Entity::save_state(out);
    formats::add_value(out, "enabled", enabled_ ? "1" : "0");
}

void Trigger::load_state(World& world, const formats::KvNode& in) {
    Entity::load_state(world, in);
    enabled_ = formats::value_of(in, "enabled") != "0";
}

bool Trigger::input(World& world, std::string_view name, std::string_view, EntityId, EntityId) {
    if (iequals(name, "Enable")) {
        enabled_ = true;
    } else if (iequals(name, "Disable")) {
        enabled_ = false;
    } else if (iequals(name, "Toggle")) {
        enabled_ = !enabled_;
    } else {
        return false;
    }
    if (enabled_) {
        world.retouch_npcs(); // Whoever stands in it now touches it.
    }
    return true;
}

void Trigger::start_touch(World& world, EntityId activator) {
    fire_output(world, "OnStartTouch", activator);
}

void Trigger::touching(World&, EntityId) {}

void Trigger::end_touch(World& world, EntityId activator) {
    fire_output(world, "OnEndTouch", activator);
}

namespace {

// trigger_multiple: OnTrigger on entering and again every "wait" seconds
// while touched.
class TriggerMultiple final : public Trigger {
public:
    using Trigger::Trigger;
    void start_touch(World& world, EntityId activator) override {
        Trigger::start_touch(world, activator);
        touching(world, activator);
    }
    void touching(World& world, EntityId activator) override {
        if (world.time() < next_trigger_) {
            return;
        }
        fire_output(world, "OnTrigger", activator);
        next_trigger_ = world.time() + std::max(number("wait", 1.0f), 0.0f);
    }
    void save_state(formats::KvNode& out) const override {
        Trigger::save_state(out);
        formats::add_number(out, "next_trigger", next_trigger_);
    }
    void load_state(World& world, const formats::KvNode& in) override {
        Trigger::load_state(world, in);
        next_trigger_ = formats::number_of(in, "next_trigger");
    }

private:
    double next_trigger_ = 0;
};

// trigger_once: OnStartTouch and OnTrigger on entering, then it is gone.
class TriggerOnce final : public Trigger {
public:
    using Trigger::Trigger;
    void start_touch(World& world, EntityId activator) override {
        Trigger::start_touch(world, activator);
        fire_output(world, "OnTrigger", activator);
        world.remove(id());
    }
};

// trigger_inventory_check (CTriggerInventory, vampire.dll): as one touches
// it, OnStartTouch, then OnPlayerHasItem (the toucher its activator) if what
// touches it has an inventory holding its "itemname" (its StartTouch,
// 0x10216d60: the item looked for by name, then among the weapons). The
// tutorial's asks for the tire iron (trig_popup_tireiron_check).
class TriggerInventoryCheck final : public Trigger {
public:
    using Trigger::Trigger;
    void start_touch(World& world, EntityId activator) override {
        Trigger::start_touch(world, activator);
        Player* player = world.player();
        const Character* c = player && activator == player->id() ? player->character() : world.character(activator);
        if (!c) {
            return;
        }
        const auto it = c->items.find(std::string(value("itemname")));
        if (it != c->items.end() && it->second > 0) {
            fire_output(world, "OnPlayerHasItem", activator);
        }
    }
};

// trigger_player_activity_level (CTriggerPlayerActivityLevel, 0x102108e0):
// a zone where being is an act: its criminal_level, supernatural_level and
// investigate_level (-1: none) are the player's while it is inside, cleared
// as it leaves (docs/scripting/reactions.md).
class TriggerPlayerActivityLevel final : public Trigger {
public:
    using Trigger::Trigger;
    void start_touch(World& world, EntityId activator) override {
        Trigger::start_touch(world, activator);
        if (!world.player() || activator != world.player()->id()) {
            return;
        }
        const auto level = [&](std::string_view key) { return static_cast<int>(number(key, -1.0f)); };
        if (const int n = level("criminal_level"); n >= 0) {
            world.criminal_act(n, 1e9, "Zone");
        }
        if (const int n = level("supernatural_level"); n >= 0) {
            world.supernatural_act(n, 1e9, "Zone");
        }
        if (const int n = level("investigate_level"); n >= 0) {
            world.acts().investigate = n;
        }
    }
    void end_touch(World& world, EntityId activator) override {
        Trigger::end_touch(world, activator);
        if (!world.player() || activator != world.player()->id()) {
            return;
        }
        if (number("criminal_level", -1.0f) >= 0) {
            world.criminal_act(0, -1, "Clear");
        }
        if (number("supernatural_level", -1.0f) >= 0) {
            world.supernatural_act(0, -1, "Clear");
        }
        if (number("investigate_level", -1.0f) >= 0) {
            world.acts().investigate = 0;
        }
    }
};

// trigger_stealth_mod (CStealthModifier, vampire.dll): a volume that makes
// whoever is in it harder to see. Its StartTouch (0x101cba00) passes the
// touch to the base trigger's, then adds its "stealth_modifier" (its
// m_nStealthMod) to the character's stealth bonus; its EndTouch
// (0x101cba40) takes it off again. The Sneaking feat counts the bonus, so
// the stealth tables read a higher column inside (sp_tutorial_1's sneaking
// yard: 2; docs/scripting/perception.md#stealth). The original adds it for
// any character touching, past the trigger's filters; OpenBL gives it to
// those its spawnflags let touch (the tutorial's: the player).
class TriggerStealthMod final : public Trigger {
public:
    using Trigger::Trigger;
    void start_touch(World& world, EntityId activator) override {
        Trigger::start_touch(world, activator);
        if (Character* c = character_of(world, activator)) {
            c->stealth_bonus += modifier();
        }
    }
    void end_touch(World& world, EntityId activator) override {
        Trigger::end_touch(world, activator);
        if (Character* c = character_of(world, activator)) {
            c->stealth_bonus -= modifier();
        }
    }

private:
    int modifier() const { return static_cast<int>(number("stealth_modifier")); }
    static Character* character_of(World& world, EntityId id) {
        Player* player = world.player();
        return player && id == player->id() ? player->character() : world.character(id);
    }
};

// trigger_teleport: moves the player to its target's origin (an
// info_teleport_destination), an NPC there facing as the target does. The
// landmark offset and the destination's angles for the player wait for the
// player's view to live on the server.
class TriggerTeleport final : public Trigger {
public:
    using Trigger::Trigger;
    void start_touch(World& world, EntityId activator) override {
        Trigger::start_touch(world, activator);
        const auto targets = world.find(value("target"));
        if (targets.empty()) {
            return;
        }
        const Entity& to = *world.entity(targets.front());
        Player* player = world.player();
        if (player && activator == player->id()) {
            player->teleport(world, to.origin());
        } else if (Entity* e = world.entity(activator); e && npc_character_class(e->classname())) {
            e->place(world, to.origin(), to.yaw());
        }
    }
};

// trigger_hurt: "damage" a second to the player inside, of the bits
// "damagetype" (8, a burn, is aggravated), as vampire.dll hurts: its think
// runs HurtAllTouchers(3.0) every 3 s, so three seconds' worth at once, on
// entering and every 3 s while inside (the tutorial's fire, 5, takes 15 a
// hit in the original); each hurt fires OnHurtPlayer. Negative damage heals.
// An NPC inside is hurt likewise (OnHurt, Source's output for the others).
// The push away (damagevelocitymag) waits for knockbacks.
class TriggerHurt final : public Trigger {
public:
    using Trigger::Trigger;
    void start_touch(World& world, EntityId activator) override {
        Trigger::start_touch(world, activator);
        hurt(world, activator);
    }
    void touching(World& world, EntityId activator) override {
        if (world.time() >= next_hurt_) {
            hurt(world, activator);
        }
    }
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override {
        if (iequals(name, "SetDamage")) {
            set_value("damage", std::string(parameter));
            return true;
        }
        return Trigger::input(world, name, parameter, activator, caller);
    }
    void save_state(formats::KvNode& out) const override {
        Trigger::save_state(out);
        formats::add_number(out, "next_hurt", next_hurt_);
    }
    void load_state(World& world, const formats::KvNode& in) override {
        Trigger::load_state(world, in);
        next_hurt_ = formats::number_of(in, "next_hurt");
    }

private:
    static constexpr double kInterval = 3.0;
    void hurt(World& world, EntityId activator) {
        next_hurt_ = world.time() + kInterval;
        Player* player = world.player();
        const float amount = number("damage") * static_cast<float>(kInterval);
        if (!player || activator != player->id()) {
            if (const Entity* e = world.entity(activator); e && amount > 0 && npc_character_class(e->classname())) {
                world.hurt_npc(activator, amount, static_cast<int>(number("damagetype")), id());
                fire_output(world, "OnHurt", activator);
            }
            return;
        }
        if (amount < 0) {
            if (Character* c = player->character()) {
                heal(*c, static_cast<int>(-amount));
            }
        } else {
            // The trigger is the damage's inflictor and attacker: a blast's
            // throw (docs/scripting/damage.md#damage-effects) is away from it.
            player->hurt(world, amount, static_cast<int>(number("damagetype")), id());
        }
        fire_output(world, "OnHurtPlayer", activator);
    }
    double next_hurt_ = 0;
};

// trigger_look (47 in the maps; Source's CTriggerLook): OnTrigger once the
// player, inside it, has looked at its "target" for "LookTime" seconds on
// end: the view within "FieldOfView" of the line from the eyes to the
// target, as the cosine of the angle between them. Looking away starts the
// count again. Spawnflag 128: once, then it is gone.
class TriggerLook final : public Trigger {
public:
    using Trigger::Trigger;
    void start_touch(World& world, EntityId activator) override {
        Trigger::start_touch(world, activator);
        looked_ = 0;
        last_ = world.time();
    }
    void touching(World& world, EntityId activator) override {
        const Player* player = world.player();
        if (!player || activator != player->id()) {
            return;
        }
        const double dt = world.time() - last_;
        last_ = world.time();
        const auto targets = world.find(value("target"));
        if (targets.empty()) {
            return;
        }
        const formats::Vec3 at = world.entity(targets.front())->position(), eye = player->eye(),
                            view = player->view_direction();
        const formats::Vec3 to{at[0] - eye[0], at[1] - eye[1], at[2] - eye[2]};
        const float length = std::sqrt(to[0] * to[0] + to[1] * to[1] + to[2] * to[2]);
        const float dot = length > 0 ? (view[0] * to[0] + view[1] * to[1] + view[2] * to[2]) / length : 1.0f;
        if (dot < number("FieldOfView")) {
            looked_ = 0;
            return;
        }
        looked_ += dt;
        if (looked_ >= number("LookTime")) {
            looked_ = 0;
            fire_output(world, "OnTrigger", activator);
            if (spawnflags() & 128) {
                world.remove(id());
            }
        }
    }
    void save_state(formats::KvNode& out) const override {
        Trigger::save_state(out);
        formats::add_number(out, "looked", looked_);
    }
    void load_state(World& world, const formats::KvNode& in) override {
        Trigger::load_state(world, in);
        looked_ = formats::number_of(in, "looked");
        last_ = world.time();
    }

private:
    double looked_ = 0; // Seconds looked at the target on end.
    double last_ = 0;   // When it was last checked.
};

// trigger_changelevel: takes the player to another map ("map"), at the same
// place relative to "landmark" (an info_landmark both maps have). Spawnflag 2
// (284 of 331) turns touching off: those are fired, never used (the player
// cannot use a trigger): doors to other maps send ChangeNow as they open
// (OnFullyOpen), scripts' ChangeMap ChangeLevel, the cab's and the sewers'
// maps theirs. Hidden ones (StartHidden) wait for ScriptUnhide.
class TriggerChangeLevel final : public Trigger {
public:
    using Trigger::Trigger;
    bool active() const override {
        return enabled() && !hidden() && !removed() && (spawnflags() & 2) == 0;
    }
    bool changes_level() const override { return true; }
    void start_touch(World& world, EntityId activator) override {
        Trigger::start_touch(world, activator);
        change(world, activator, {});
    }
    // ChangeLevel: the parameter, if any, names the landmark instead (ChangeMap).
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override {
        if (iequals(name, "ChangeLevel")) {
            change(world, activator, parameter);
            return true;
        }
        if (iequals(name, "ChangeNow")) { // A door to another map, opened.
            change(world, activator, {});
            return true;
        }
        return Trigger::input(world, name, parameter, activator, caller);
    }

private:
    void change(World& world, EntityId activator, std::string_view landmark) {
        fire_output(world, "OnChangeLevel", activator);
        world.request_level_change(value("map"), landmark.empty() ? value("landmark") : landmark);
    }
};

} // namespace

void add_trigger_classes(EntityClasses& classes) {
    classes["trigger_changelevel"] = make<TriggerChangeLevel>();
    classes["trigger_hurt"] = make<TriggerHurt>();
    classes["trigger_inventory_check"] = make<TriggerInventoryCheck>();
    classes["trigger_look"] = make<TriggerLook>();
    classes["trigger_multiple"] = make<TriggerMultiple>();
    classes["trigger_once"] = make<TriggerOnce>();
    classes["trigger_player_activity_level"] = make<TriggerPlayerActivityLevel>();
    classes["trigger_stealth_mod"] = make<TriggerStealthMod>();
    classes["trigger_teleport"] = make<TriggerTeleport>();
}

} // namespace openbl::sim
