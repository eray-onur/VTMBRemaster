// Touch triggers: brush volumes that fire outputs when the player enters,
// stays in and leaves them.

#include "classes.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/filters.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/physics.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/reactions.hpp"
#include "openbl/sim/triggers.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <random>
#include <string>
#include <tuple>
#include <utility>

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

bool Trigger::active_for_movers() const {
    // Spawnflag 4: pushers, brush entities that move (PassesTriggerFilters,
    // vampire.dll 0x101c5460: 0x101c53d0, SOLID_BSP and MOVETYPE_PUSH).
    return enabled_ && !hidden() && !removed() && (spawnflags() & 4);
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
    // Who may touch it, changed as the game runs (CBaseTrigger's six flag
    // inputs, vampire.dll 0x101c57e0 to 0x101c58d0: spawnflag 1 is clients,
    // 2 NPCs). sp_soc_2's light beams take turns at the player and the NPCs.
    for (const auto& [input, bit, to] :
         {std::tuple{"EnableFlagClient", 1, 1},  std::tuple{"DisableFlagClient", 1, 0},
          std::tuple{"ToggleFlagClient", 1, -1}, std::tuple{"EnableFlagNPC", 2, 1},
          std::tuple{"DisableFlagNPC", 2, 0},    std::tuple{"ToggleFlagNPC", 2, -1}}) {
        if (iequals(name, input)) {
            const int flags = spawnflags();
            const bool on = to < 0 ? !(flags & bit) : to != 0;
            if (on != ((flags & bit) != 0)) {
                set_value("spawnflags", std::to_string(on ? flags | bit : flags & ~bit));
                world.trigger_flags_changed(*this);
            }
            return true;
        }
    }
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

// trigger_teleport (CTriggerTeleport, vampire.dll 0x101c92c0): moves who
// touches it to its target (an info_teleport_destination), facing as the
// target does. With a landmark they keep their place from it at the target,
// and their facing and speed, turned by the angle between the two. The
// player's crossfade: World::start_crossfade
// (docs/scripting/triggers.md#a-teleports-crossfade).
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
        const std::string_view name = value("landmark");
        const auto landmarks = name.empty() ? std::vector<EntityId>{} : world.find(name);
        const Entity* landmark = landmarks.empty() ? nullptr : world.entity(landmarks.front());
        const formats::Vec3 there = to.position();
        const auto place = [&](const formats::Vec3& at) {
            const formats::Vec3 from = landmark ? landmark->position() : at;
            return formats::Vec3{there[0] + at[0] - from[0], there[1] + at[1] - from[1], there[2] + at[2] - from[2]};
        };
        Player* player = world.player();
        if (player && activator == player->id()) {
            const formats::Vec3 feet = player->feet();
            formats::Vec3 speed = player->velocity();
            const float facing = player->angles()[1];
            const float turn = to.yaw() - (landmark ? landmark->yaw() : facing);
            player->teleport(world, place(feet));
            if (landmark) {
                const float a = turn / 57.2957795f, c = std::cos(a), s = std::sin(a);
                speed = {speed[0] * c - speed[1] * s, speed[0] * s + speed[1] * c, speed[2]};
            }
            player->set_velocity(speed);
            // (With a landmark the pitch is kept, OpenBL's: the original
            // gives the view the body's angles.)
            if (!landmark) {
                player->turn_view(to.yaw(), std::remainder(world.world_angles(to.id())[0], 360.0f));
            } else if (turn != 0.0f) {
                player->turn_view(facing + turn, std::nullopt);
            }
            world.start_crossfade(landmark ? landmark->position() : feet, there, turn,
                                  static_cast<float>(number("crossfade")));
        } else if (Entity* e = world.entity(activator); e && npc_character_class(e->classname())) {
            e->place(world, place(e->position()), landmark ? e->yaw() + to.yaw() - landmark->yaw() : to.yaw());
        }
    }
};

// trigger_hurt: "damage" a second to the player inside, of the bits
// "damagetype" (8, a burn, is aggravated), as vampire.dll hurts: its think
// runs HurtAllTouchers(3.0) every 3 s, so three seconds' worth at once, on
// entering and every 3 s while inside (the tutorial's fire, 5, takes 15 a
// hit in the original); each hurt fires OnHurtPlayer. Negative damage heals.
// An NPC inside is hurt likewise (OnHurt, Source's output for the others).
// Its push (damagevelocitymag) is for physics objects alone, and not built.
class TriggerHurt final : public Trigger {
public:
    using Trigger::Trigger;
    void start_touch(World& world, EntityId activator) override {
        Trigger::start_touch(world, activator);
        if (!striking_) {
            hurt(world, activator, kInterval);
        }
    }
    void touching(World& world, EntityId activator) override {
        if (!striking_ && world.time() >= next_hurt_) {
            hurt(world, activator, kInterval);
        }
    }
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override {
        if (iequals(name, "SetDamage")) {
            set_value("damage", std::string(parameter));
            return true;
        }
        // HurtNow (InputHurtNow, vampire.dll 0x101c6670). Enabled: everyone
        // inside is hurt a second's worth at once (HurtAllTouchers(1.0)).
        // Disabled: it is enabled, a tenth of a second later hurts everyone
        // inside three seconds' worth (the think at 0x101c63d0) and is
        // disabled again; a touch in between does not hurt (Touch, 0x101c6630,
        // only brings a later think forward). ch_fulab_1's lightning strikes
        // through one that starts disabled.
        if (iequals(name, "HurtNow")) {
            if (enabled()) {
                for (const EntityId who : world.touchers(*this)) {
                    hurt(world, who, 1.0);
                }
            } else {
                Trigger::input(world, "Enable", {}, activator, caller);
                striking_ = true;
                set_next_think(world.time() + 0.1);
            }
            return true;
        }
        return Trigger::input(world, name, parameter, activator, caller);
    }
    void think(World& world) override {
        if (std::exchange(striking_, false)) {
            for (const EntityId who : world.touchers(*this)) {
                hurt(world, who, kInterval);
            }
            Trigger::input(world, "Disable", {}, kNoEntity, kNoEntity);
        }
    }
    void save_state(formats::KvNode& out) const override {
        Trigger::save_state(out);
        formats::add_number(out, "next_hurt", next_hurt_);
        if (striking_) {
            formats::add_value(out, "striking", "1");
        }
    }
    void load_state(World& world, const formats::KvNode& in) override {
        Trigger::load_state(world, in);
        next_hurt_ = formats::number_of(in, "next_hurt");
        striking_ = formats::value_of(in, "striking") == "1";
    }

private:
    static constexpr double kInterval = 3.0;
    bool striking_ = false; // HurtNow on a disabled one: its one hurt is due.
    void hurt(World& world, EntityId activator, double seconds) {
        next_hurt_ = world.time() + kInterval;
        Player* player = world.player();
        const float amount = number("damage") * static_cast<float>(seconds);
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
            player->hurt_unsoaked(world, amount, static_cast<int>(number("damagetype")), id());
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
// maps theirs. Hidden ones (StartHidden) are not touched, and take neither
// ChangeNow nor ChangeLevel until ScriptUnhide (World::fire_input, as
// CBaseEntity::AcceptInput): la_hub_1's tower doors fire both theirs, the
// endgame's hidden. ChangeMap's reaches them all the same (a call).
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

// trigger_bomb_site (CTriggerBombSite, vampire.dll vtable 0x104883bc): where
// the player plants astrolite (sm_warehouse_1's, docs/scripting/triggers.md#bomb-sites).
// Touching it makes it the player's bomb site (0x102110e0; 0x10211160 clears
// it on leaving). Use with nothing else to use begins planting (CanUse
// 0x10211280: enabled, the player's site, nobody else planting; StartUse
// 0x102113c0): the player is held (+0x19f7, +0x1d60 bit 1), its body plays
// ACT_PLACE_BOMB (0x102111f0) and the HUD's bar arms the explosive over six
// seconds (0x10211480). Use again stops it (StopUse 0x10211410). Done
// (0x102116c0): the site disables itself, one item_g_astrolite leaves the
// inventory and is put down 20 units ahead of the player, turned back to
// face them, for good; then OnBombPlaced.
class TriggerBombSite final : public Trigger {
public:
    using Trigger::Trigger;
    static constexpr double kSeconds = 6.0; // 100 x 1/6 a second (0x10488874).
    // The original counts each frame (the player's use, 0x10167e00); OpenBL
    // each fiftieth of a second.
    static constexpr double kStep = 0.02;

    void start_touch(World& world, EntityId activator) override {
        Trigger::start_touch(world, activator);
        if (world.player() && activator == world.player()->id()) {
            world.set_bomb_site(id());
        }
    }
    void touching(World& world, EntityId activator) override {
        // A save made in the site loads with the touch begun already (the
        // player's +0x1cb8 is the world's here, which no save holds).
        if (world.bomb_site() == kNoEntity && world.player() && activator == world.player()->id()) {
            world.set_bomb_site(id());
        }
    }
    void end_touch(World& world, EntityId activator) override {
        Trigger::end_touch(world, activator);
        if (world.bomb_site() == id()) {
            world.set_bomb_site(kNoEntity);
        }
        if (world.planting() == id()) {
            stop(world); // No longer the player's site: CanUse fails, the use ends.
        }
    }
    bool can_use() const override { return enabled(); }
    bool use(World& world, EntityId activator) override {
        if (world.planting() == id()) {
            stop(world); // Use again (the base's 0xb0: always).
            return true;
        }
        if (!enabled() || world.bomb_site() != id() || !world.player() || activator != world.player()->id() ||
            world.planting() != kNoEntity) {
            return false;
        }
        started_ = world.time();
        percent_ = 0;
        world.set_planting(id());
        set_next_think(world.time());
        return true;
    }
    void think(World& world) override {
        if (world.planting() != id()) {
            return;
        }
        // The percent as a byte, (now - start) x 100 / 6, held to 0..100.
        percent_ = static_cast<int>(std::clamp((world.time() - started_) * 100.0 / kSeconds, 0.0, 100.0));
        if (percent_ >= 100) {
            place(world);
            stop(world);
            return;
        }
        send_bar(world, World::kBarExplosive | World::kBarShown);
        set_next_think(world.time() + kStep);
    }
    void save_state(formats::KvNode& out) const override {
        Trigger::save_state(out);
        formats::add_number(out, "started", started_);
        formats::add_number(out, "percent", percent_);
        formats::add_value(out, "planting", next_think() ? "1" : "0"); // Thinks only while planting.
    }
    void load_state(World& world, const formats::KvNode& in) override {
        Trigger::load_state(world, in);
        started_ = formats::number_of(in, "started");
        percent_ = static_cast<int>(formats::number_of(in, "percent"));
        if (formats::value_of(in, "planting") == "1") {
            world.set_planting(id());
            world.set_bomb_site(id());
            set_next_think(world.time());
        }
    }

private:
    void send_bar(World& world, int flags) const {
        World::ProgressBarMessage m;
        m.flags = flags;
        m.percent = percent_;
        world.send_progress_bar(m);
    }
    // StopUse: the player let go; the bar goes, "Explosive Armed" if it
    // got there.
    void stop(World& world) {
        world.set_planting(kNoEntity);
        set_next_think(std::nullopt);
        send_bar(world, World::kBarExplosive | World::kBarHidden | (percent_ >= 100 ? World::kBarArmed : 0));
    }
    // 0x102116c0.
    void place(World& world) {
        Trigger::input(world, "Disable", {}, kNoEntity, kNoEntity); // CBaseTrigger::Disable.
        world.set_bomb_site(kNoEntity);
        Player* player = world.player();
        if (!player) {
            return;
        }
        if (Character* c = player->character()) {
            if (const auto it = c->items.find("item_g_astrolite"); it != c->items.end() && --it->second <= 0) {
                c->items.erase(it);
            }
        }
        // EyeDirection2D x 20 from its origin; the yaw its angles' plus 180.
        const float yaw = player->body_yaw();
        const float r = yaw * 3.14159265f / 180.0f;
        const formats::Vec3& feet = player->feet();
        char origin[96], angles[48];
        std::snprintf(origin, sizeof origin, "%g %g %g", feet[0] + 20.0f * std::cos(r), feet[1] + 20.0f * std::sin(r),
                      feet[2]);
        std::snprintf(angles, sizeof angles, "0 %g 0", yaw + 180.0f);
        // Planted (CItemGAstrolite 0x103f6800: +0x914 set, not solid): it
        // cannot be taken back.
        const EntityId bomb = world.create({{"classname", "item_g_astrolite"},
                                            {"origin", origin},
                                            {"angles", angles},
                                            {"planted", "1"}});
        world.spawn(bomb);
        fire_output(world, "OnBombPlaced", player->id());
    }

    double started_ = 0;
    int percent_ = 0;
};

// trigger_electric_bugaloo (CTriggerElectricBugaloo, vampire.dll vtable
// 0x1048e714, datadesc 0x105b5960): a dance floor, player_dance_trigger in
// sm_asylum_1, hw_asphole_1 and la_confession_1
// (docs/scripting/triggers.md#dance-floors). Touching it makes it the
// player's dance floor (+0x1cbc; StartTouch 0x10231370, cleared on leaving
// by EndTouch 0x102313f0). Use with nothing else to use, and no bomb site
// stood in, dances (the player's use and target info fall back to the bomb
// site, then the floor: 0x10167a26, 0x10174899), its icon the player's
// gender's dance_male or dance_female (0x102314a0). CanUse (0x10231520):
// enabled, the player's floor, nobody else on it; asked again each frame
// (0x101678e5), so leaving the floor or a Disable ends the dance. BeginUse
// (0x10231640): OnUseBegin, the player held (0x1015ef40, +0x1d60 bit 1) and
// its body playing ACT_DANCE (0x10231480), the dance's start kept
// (m_flDanceTime). Use again stops it (the base's 0xb0: always); EndUse
// (0x10231690) lets the player go, then OnUseEnd. Touched by the dancer
// (0x102316d0): five minutes after the dance began, once ever
// (m_bGaveReward), a point of Humanity (0x10231790: HumanityAdd, doubled by
// Fx_Humanity_Mods_Doubled).
class TriggerElectricBugaloo final : public Trigger {
public:
    using Trigger::Trigger;
    static constexpr double kRewardSeconds = 300.0; // 0x1048e708.
    // The original asks CanUse each frame; OpenBL each fiftieth of a second.
    static constexpr double kStep = 0.02;

    void start_touch(World& world, EntityId activator) override {
        Trigger::start_touch(world, activator);
        if (world.player() && activator == world.player()->id()) {
            world.set_dance_floor(id());
        }
    }
    void touching(World& world, EntityId activator) override {
        // (A save made on the floor: as at the bomb site.)
        if (world.dance_floor() == kNoEntity && world.player() && activator == world.player()->id()) {
            world.set_dance_floor(id());
        }
        if (world.dancing() != id() || !world.player() || activator != world.player()->id()) {
            return;
        }
        if (!gave_reward_ && world.time() >= dance_time_ + kRewardSeconds) {
            humanity_add(world, 1);
            gave_reward_ = true;
        }
    }
    // *OpenBL's:* OnEndTouch on leaving. The original's EndTouch fires
    // OnStartTouch again (its +0x568, where CBaseTrigger::EndTouch fires
    // +0x580); no map listens to either.
    void end_touch(World& world, EntityId activator) override {
        Trigger::end_touch(world, activator);
        if (world.dance_floor() == id()) {
            world.set_dance_floor(kNoEntity);
        }
        if (world.dancing() == id()) {
            stop(world); // No longer the player's floor: CanUse fails.
        }
    }
    bool can_use() const override { return enabled(); }
    bool use(World& world, EntityId activator) override {
        if (world.dancing() == id()) {
            stop(world);
            return true;
        }
        if (!enabled() || world.dance_floor() != id() || !world.player() || activator != world.player()->id() ||
            world.dancing() != kNoEntity) {
            return false;
        }
        fire_output(world, "OnUseBegin", activator);
        world.set_dancing(id());
        dance_time_ = world.time();
        set_next_think(world.time() + kStep);
        return true;
    }
    void think(World& world) override {
        if (world.dancing() != id()) {
            return;
        }
        if (!enabled() || world.dance_floor() != id()) {
            stop(world);
            return;
        }
        set_next_think(world.time() + kStep);
    }
    void save_state(formats::KvNode& out) const override {
        Trigger::save_state(out);
        formats::add_number(out, "dance_time", dance_time_);
        formats::add_value(out, "gave_reward", gave_reward_ ? "1" : "0");
        formats::add_value(out, "dancing", next_think() ? "1" : "0"); // Thinks only while danced on.
    }
    void load_state(World& world, const formats::KvNode& in) override {
        Trigger::load_state(world, in);
        dance_time_ = formats::number_of(in, "dance_time");
        gave_reward_ = formats::value_of(in, "gave_reward") == "1";
        if (formats::value_of(in, "dancing") == "1") {
            world.set_dancing(id());
            world.set_dance_floor(id());
            set_next_think(world.time());
        }
    }

private:
    void stop(World& world) {
        world.set_dancing(kNoEntity);
        set_next_think(std::nullopt);
        fire_output(world, "OnUseEnd", world.player() ? world.player()->id() : kNoEntity);
    }

    double dance_time_ = 0;
    bool gave_reward_ = false;
};

// trigger_small_hull (CSmallHullTrigger, vtable 0x10482a8c): the runners'
// pipes (docs/scripting/andrei_blood.md#the-pipes). Every NPC touching it
// is told, whatever the spawnflags (StartTouch 0x101cbda0: the base's, then
// NotifyChangeSizeSmall; EndTouch 0x101cbde0: the base's, then, unless the
// toucher is being removed, NotifyChangeSizeNormal); the spawnflags only
// say whose touch fires its outputs (CBaseTrigger::StartTouch 0x101c5590).
// Only a runner makes anything of it (Npc::notify_small). hw_609_1 has one
// for the player alone (spawnflags 1) in the pipe upstairs: it shrinks the
// runners all the same.
class TriggerSmallHull final : public Trigger {
public:
    using Trigger::Trigger;
    bool sees_all_npcs() const override { return true; }
    bool active_for_npcs() const override { return enabled() && !hidden() && !removed(); }
    void start_touch(World& world, EntityId activator) override {
        Npc* npc = dynamic_cast<Npc*>(world.entity(activator));
        if (!npc || Trigger::active_for_npcs()) {
            Trigger::start_touch(world, activator);
        }
        if (npc) {
            npc->notify_small(world);
        }
    }
    void end_touch(World& world, EntityId activator) override {
        Npc* npc = dynamic_cast<Npc*>(world.entity(activator));
        if (!npc || Trigger::active_for_npcs()) {
            Trigger::end_touch(world, activator);
        }
        if (npc && !npc->removed()) {
            npc->notify_normal(world);
        }
    }
};

// trigger_push (CTriggerPush, vampire.dll; Touch 0x101c8c40, Spawn
// 0x101c8aa0; docs/scripting/triggers.md#pushes): what touches it is pushed
// at "speed" along its "angles" (none: yaw 360, along +X), each step it is
// inside (its first too, with OnStartTouch, as every trigger's):
// - the player: its base velocity (Player::add_base_velocity); in water
//   (FL_INWATER or FL_SWIM) its velocity is set to the push instead, while
//   the speed is 0.1 or more. *OpenBL's:* two at once act together there
//   (Player::push_in_water): by the one that sets it last alone, the pull
//   down hw_warrens_1's drain held whoever came in from the side on the
//   shaft's rim, its push towards the middle lost, until they drowned or
//   gave up (the owner's report);
// - a physics object (spawnflag 8): a force at its mass centre of the push
//   x 100 x the step (IPhysicsObject::ApplyForceCenter, an impulse: as much
//   as the push's speed each second to a 100 kg body);
// - spawnflag 128 (push once): the push added to its velocity, then the
//   trigger is gone (no shipped one).
// SetSpeed sets the speed; SetTargetSpeed eases it there at "accel" units a
// second each second (CTriggerPushAccelThink 0x101c8b60: a step each 0.1 s,
// the time since the last taken between 0.001 and 0.2 s); SetAcceleration
// sets "accel". *OpenBL's:* NPCs are not pushed (one shipped trigger lets
// them in, hw_warrens_2's Flow_Push); its think stops once the speed is
// reached (the original's compares the speed with its next think time, so
// it runs on, changing nothing).
class TriggerPush final : public Trigger {
public:
    TriggerPush(EntityId id, formats::BspEntityPairs kv) : Trigger(id, std::move(kv)) {
        float a[3] = {0, 0, 0};
        std::sscanf(std::string(value("angles")).c_str(), "%f %f %f", &a[0], &a[1], &a[2]);
        if (a[0] == 0 && a[1] == 0 && a[2] == 0) {
            a[1] = 360.0f;
        }
        const float pitch = a[0] * 3.14159265f / 180.0f, yaw = a[1] * 3.14159265f / 180.0f;
        dir_ = {std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw), -std::sin(pitch)};
        speed_ = number("speed");
        target_ = speed_;
        accel_ = number("accel");
    }
    float speed() const { return speed_; }
    const formats::Vec3& direction() const { return dir_; }
    void start_touch(World& world, EntityId activator) override {
        Trigger::start_touch(world, activator);
        push(world, activator);
    }
    void touching(World& world, EntityId activator) override {
        Trigger::touching(world, activator);
        push(world, activator);
    }
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override {
        const float v = static_cast<float>(std::atof(std::string(parameter).c_str()));
        if (iequals(name, "SetSpeed")) {
            speed_ = v;
            return true;
        }
        if (iequals(name, "SetTargetSpeed")) {
            if (v != speed_) {
                target_ = v;
                last_ = world.time();
                set_next_think(world.time() + 0.01);
            }
            return true;
        }
        if (iequals(name, "SetAcceleration")) {
            accel_ = v;
            return true;
        }
        return Trigger::input(world, name, parameter, activator, caller);
    }
    void think(World& world) override {
        const double dt = std::clamp(world.time() - last_, 0.001, 0.2);
        last_ = world.time();
        const float step = accel_ * static_cast<float>(dt);
        speed_ = speed_ > target_ ? std::max(speed_ - step, target_) : std::min(speed_ + step, target_);
        if (speed_ != target_) {
            set_next_think(world.time() + 0.1);
        }
    }
    void restore(World& world, const SavedFields& saved) override {
        Trigger::restore(world, saved);
        speed_ = saved_float(saved, "m_flSpeed");
        target_ = saved_float(saved, "m_flTargetSpeed");
        accel_ = saved_float(saved, "m_flAccel");
    }
    void save_state(formats::KvNode& out) const override {
        Trigger::save_state(out);
        formats::add_number(out, "push_speed", speed_);
        formats::add_number(out, "push_target", target_);
        formats::add_number(out, "push_accel", accel_);
    }
    void load_state(World& world, const formats::KvNode& in) override {
        Trigger::load_state(world, in);
        speed_ = static_cast<float>(formats::number_of(in, "push_speed"));
        target_ = static_cast<float>(formats::number_of(in, "push_target"));
        accel_ = static_cast<float>(formats::number_of(in, "push_accel"));
    }

private:
    void push(World& world, EntityId activator) {
        const formats::Vec3 v{speed_ * dir_[0], speed_ * dir_[1], speed_ * dir_[2]};
        Player* player = world.player();
        if (player && activator == player->id()) {
            if (spawnflags() & 128) {
                const formats::Vec3& now = player->velocity();
                const formats::Vec3 after{now[0] + v[0], now[1] + v[1], now[2] + v[2]};
                if (after[2] > 0) {
                    player->launch(after);
                } else {
                    player->set_velocity(after);
                }
                world.remove(id());
                return;
            }
            if (player->water_level() >= 1) {
                if (std::abs(speed_) >= 0.1f) {
                    player->push_in_water(v);
                }
                return;
            }
            player->add_base_velocity(world, v);
            return;
        }
        if (const PhysicsProps::Body* b = world.physics().body(activator)) {
            const float k = 100.0f * static_cast<float>(world.frame_seconds());
            world.physics().push(activator, b->x, {v[0] * k, v[1] * k, v[2] * k});
            if (spawnflags() & 128) {
                world.remove(id());
            }
        }
    }
    formats::Vec3 dir_{1, 0, 0};
    float speed_ = 0, target_ = 0, accel_ = 0;
    double last_ = 0;
};

// trigger_environmental_audio (CTriggerEnvAudio, vampire.dll; 252 in 20
// maps): the room the player is in, for the room DSP. Each frame the player
// touches it (Touch 0x101cbbc0, after Source's StartTouch) it sets the
// player's room type to its "room_type" (m_nRoomType: a preset of
// scripts/dsp_presets.txt: 0-29 Source's rooms, 102 up Troika's); leaving
// it (EndTouch 0x101cbc10) sets it to -1 if it is still this one's.
// Only the player has a room type (the toucher's +0xa8).
class TriggerEnvAudio final : public Trigger {
public:
    using Trigger::Trigger;
    void start_touch(World& world, EntityId activator) override {
        Trigger::start_touch(world, activator);
        touching(world, activator);
    }
    void touching(World& world, EntityId activator) override {
        if (Player* p = world.player(); p && activator == p->id()) {
            p->set_room_type(world, static_cast<int>(number("room_type")));
        }
    }
    void end_touch(World& world, EntityId activator) override {
        Trigger::end_touch(world, activator);
        if (Player* p = world.player();
            p && activator == p->id() && p->room_type() == static_cast<int>(number("room_type"))) {
            p->set_room_type(world, -1);
        }
    }
};

// trigger_checkvolume (CTriggerCheckVolume; sm_warehouse_1's
// explosion_playervolume, whose OnEntityInVolume whites the screen and
// starts the blast's HUD emitter): CheckNow (vtable 0x3ec, 0x101cb7d0) fires
// OnEntityInVolume once for each entity within its box that passes its
// trigger filters (the toucher its activator), unless it is disabled. The
// box is the brush's world bounds (UTIL_EntitiesInBox on its collision
// box), the entities' theirs: here the player (spawnflag 1) and the NPCs
// (spawnflag 2). Otherwise it is a trigger like any.
class TriggerCheckVolume final : public Trigger {
public:
    using Trigger::Trigger;
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override {
        if (!iequals(name, "CheckNow")) {
            return Trigger::input(world, name, parameter, activator, caller);
        }
        const auto box = world.entity_box(id());
        if (!enabled() || !box) {
            return true;
        }
        const auto overlaps = [&](const formats::Vec3& lo, const formats::Vec3& hi) {
            for (int i = 0; i < 3; ++i) {
                if (hi[i] < box->first[i] || lo[i] > box->second[i]) {
                    return false;
                }
            }
            return true;
        };
        if (const Player* p = world.player(); p && (spawnflags() & 1) && accepts(world, p->id())) {
            const formats::Vec3 f = p->feet(), lo = p->mins(), hi = p->maxs();
            if (overlaps({f[0] + lo[0], f[1] + lo[1], f[2] + lo[2]}, {f[0] + hi[0], f[1] + hi[1], f[2] + hi[2]})) {
                fire_output(world, "OnEntityInVolume", p->id());
            }
        }
        if (spawnflags() & 2) {
            for (std::size_t i = 0; i < world.entity_count(); ++i) {
                const auto npc = static_cast<EntityId>(i);
                const Entity* e = world.entity(npc);
                if (!e || e->removed() || !npc_character_class(e->classname()) || !accepts(world, npc)) {
                    continue;
                }
                const formats::Vec3 o = e->position();
                const NpcHull hull = npc_hull(e->classname());
                if (overlaps({o[0] + hull.mins[0], o[1] + hull.mins[1], o[2] + hull.mins[2]},
                             {o[0] + hull.maxs[0], o[1] + hull.maxs[1], o[2] + hull.maxs[2]})) {
                    fire_output(world, "OnEntityInVolume", npc);
                }
            }
        }
        return true;
    }
};

// trigger_autosave (CTriggerSave; sm_pawnshop_1's and sp_tutorial_1's
// trig_autosave): the player touching it (its Touch, 0x101c9810, asks only
// that the toucher be the player, whatever the spawnflags: neither map
// sets any) removes it and saves the game ("autosave", the engine's
// command). It fires nothing.
class TriggerAutosave final : public Trigger {
public:
    using Trigger::Trigger;
    bool active() const override { return enabled() && !hidden() && !removed(); }
    bool active_for_npcs() const override { return false; }
    void start_touch(World& world, EntityId activator) override {
        if (const Player* p = world.player(); p && activator == p->id()) {
            world.remove(id());
            world.request_autosave();
        }
    }
};

// trigger_impact (CTriggerImpact, vtable 0x1048178c; la_malkavian_4's
// teleport_explosion_impact, the blast at the Malkavian's teleport): disabled
// from its Spawn (0x101cb210) on, whatever StartDisabled says. Impact
// (0x101cb250; its parameter unused) fires ImpactForce, its angles' forward
// times "Magnitude" (output +0x5bc), and enables it for 0.1 s. Its StartTouch
// (vtable 0x2b8, 0x101cb340, in place of the trigger's: no filters, no
// OnStartTouch), for each thing it then touches:
// - a physics object: its angles' forward, each axis moved by a random
//   amount within "noise", times the magnitude, as a force at its mass
//   centre (ApplyForceCenter: an impulse);
// - the player, if the magnitude is not 0: a view punch of (forward.y,
//   0, forward.x) x -"viewkick" x magnitude x 0.1 (pitch, yaw, roll).
// SetMagnitude sets the magnitude. *OpenBL's:* what is inside as Impact
// comes is hit at once, not what comes in over the next 0.1 s; the punch's
// roll is dropped (the view punch has none; the one map's is 0).
class TriggerImpact final : public Trigger {
public:
    TriggerImpact(EntityId id, formats::BspEntityPairs kv) : Trigger(id, std::move(kv)) {
        float a[3] = {0, 0, 0};
        std::sscanf(std::string(value("angles")).c_str(), "%f %f %f", &a[0], &a[1], &a[2]);
        const float pitch = a[0] * 3.14159265f / 180.0f, yaw = a[1] * 3.14159265f / 180.0f;
        forward_ = {std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw), -std::sin(pitch)};
        magnitude_ = number("Magnitude");
        noise_ = number("noise");
        viewkick_ = number("viewkick");
    }
    bool active() const override { return false; }
    bool active_for_npcs() const override { return false; }
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override {
        if (iequals(name, "SetMagnitude")) {
            magnitude_ = static_cast<float>(std::atof(std::string(parameter).c_str()));
            return true;
        }
        if (!iequals(name, "Impact")) {
            return Trigger::input(world, name, parameter, activator, caller);
        }
        char force[96];
        std::snprintf(force, sizeof force, "%g %g %g", forward_[0] * magnitude_, forward_[1] * magnitude_,
                      forward_[2] * magnitude_);
        fire_output(world, "ImpactForce", activator, force);
        const auto box = world.entity_box(id());
        if (hidden() || removed() || !box) {
            return true;
        }
        const auto overlaps = [&](const formats::Vec3& lo, const formats::Vec3& hi) {
            for (int i = 0; i < 3; ++i) {
                if (hi[i] < box->first[i] || lo[i] > box->second[i]) {
                    return false;
                }
            }
            return true;
        };
        auto& physics = world.physics();
        for (std::size_t i = 0; i < world.entity_count(); ++i) {
            const auto prop = static_cast<EntityId>(i);
            const Entity* e = world.entity(prop);
            const auto pb = e && !e->removed() && physics.has(prop) ? world.entity_box(prop) : std::nullopt;
            if (!pb || !overlaps(pb->first, pb->second)) {
                continue;
            }
            formats::Vec3 dir = forward_;
            for (float& d : dir) {
                d += noise_ > 0 ? std::uniform_real_distribution<float>(-noise_, noise_)(world.sound_rng()) : 0.0f;
            }
            physics.push(prop, physics.body(prop)->x, {dir[0] * magnitude_, dir[1] * magnitude_, dir[2] * magnitude_});
        }
        if (const Player* p = world.player(); p && std::fabs(magnitude_) > 0) {
            const formats::Vec3 f = p->feet(), lo = p->mins(), hi = p->maxs();
            if (overlaps({f[0] + lo[0], f[1] + lo[1], f[2] + lo[2]}, {f[0] + hi[0], f[1] + hi[1], f[2] + hi[2]})) {
                const float k = -viewkick_ * magnitude_ * 0.1f;
                world.request_view_kick(forward_[1] * k, 0.0f);
            }
        }
        return true;
    }

private:
    formats::Vec3 forward_{1, 0, 0};
    float magnitude_ = 0, noise_ = 0, viewkick_ = 0;
};

} // namespace

void add_trigger_classes(EntityClasses& classes) {
    classes["trigger_autosave"] = make<TriggerAutosave>();
    classes["trigger_bomb_site"] = make<TriggerBombSite>();
    classes["trigger_electric_bugaloo"] = make<TriggerElectricBugaloo>();
    classes["trigger_environmental_audio"] = make<TriggerEnvAudio>();
    classes["trigger_changelevel"] = make<TriggerChangeLevel>();
    classes["trigger_checkvolume"] = make<TriggerCheckVolume>();
    classes["trigger_hurt"] = make<TriggerHurt>();
    classes["trigger_impact"] = make<TriggerImpact>();
    classes["trigger_inventory_check"] = make<TriggerInventoryCheck>();
    classes["trigger_look"] = make<TriggerLook>();
    classes["trigger_multiple"] = make<TriggerMultiple>();
    classes["trigger_once"] = make<TriggerOnce>();
    classes["trigger_player_activity_level"] = make<TriggerPlayerActivityLevel>();
    classes["trigger_push"] = make<TriggerPush>();
    classes["trigger_small_hull"] = make<TriggerSmallHull>();
    classes["trigger_stealth_mod"] = make<TriggerStealthMod>();
    classes["trigger_teleport"] = make<TriggerTeleport>();
}

} // namespace openbl::sim
