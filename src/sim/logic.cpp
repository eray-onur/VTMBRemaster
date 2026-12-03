// Entity classes that are pure logic: map-load events, relays, timers,
// lights that scripts switch on and off, and NPC makers.

#include "classes.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/disciplines.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <string>
#include <utility>

namespace openbl::sim {

namespace {

// logic_auto: fires when the map starts. OnMapLoad, the only output the
// shipped maps use (438 times), fires every time the map is entered, so hub
// scripts run again on each visit; OnMapSpawn when it first spawns, and
// OnNewGame when it starts a game. Spawnflag 1 removes it after firing.
// Loading a save (OnLoadGame) comes with saves (Phase 3).
class LogicAuto final : public Entity {
public:
    using Entity::Entity;
    void activate(World& world) override {
        fire_output(world, "OnMapSpawn", id());
        if (world.new_game()) {
            fire_output(world, "OnNewGame", id());
        }
        revisit(world);
    }
    void revisit(World& world) override {
        fire_output(world, "OnMapLoad", id());
        if (spawnflags() & 1) {
            world.remove(id());
        }
    }
};

// logic_relay: Trigger fires OnTrigger, unless disabled. Spawnflag 1: only once.
class LogicRelay final : public Entity {
public:
    LogicRelay(EntityId id, formats::BspEntityPairs kv) : Entity(id, std::move(kv)), enabled_(number("StartDisabled") == 0) {}
    void spawn(World& world) override {
        fire_output(world, "OnSpawn", id());
    }
    void restore(World& world, const SavedFields& saved) override {
        Entity::restore(world, saved);
        enabled_ = saved_int(saved, "m_bDisabled") == 0;
    }
    void save_state(formats::KvNode& out) const override {
        Entity::save_state(out);
        if (enabled_ != (number("StartDisabled") == 0)) {
            formats::add_value(out, "enabled", enabled_ ? "1" : "0");
        }
    }
    void load_state(World& world, const formats::KvNode& in) override {
        Entity::load_state(world, in);
        if (const std::string_view v = formats::value_of(in, "enabled"); !v.empty()) {
            enabled_ = v == "1";
        }
    }
    bool input(World& world, std::string_view name, std::string_view, EntityId activator, EntityId) override {
        if (iequals(name, "Trigger")) {
            if (enabled_) {
                fire_output(world, "OnTrigger", activator);
                if (spawnflags() & 1) {
                    world.remove(id());
                }
            }
        } else if (iequals(name, "Enable")) {
            enabled_ = true;
        } else if (iequals(name, "Disable")) {
            enabled_ = false;
        } else if (iequals(name, "Toggle")) {
            enabled_ = !enabled_;
        } else if (iequals(name, "CancelPending")) {
            world.cancel_pending(id());
        } else {
            return false;
        }
        return true;
    }

private:
    bool enabled_;
};

// logic_timer: fires OnTimer every RefireTime seconds while enabled (or after
// a random time between LowerRandomBound and UpperRandomBound with
// UseRandomTime). Spawnflag 1 makes it an oscillator, alternating OnTimerHigh
// and OnTimerLow instead.
class LogicTimer final : public Entity {
public:
    LogicTimer(EntityId id, formats::BspEntityPairs kv)
        : Entity(id, std::move(kv)), enabled_(number("StartDisabled") == 0), refire_(number("RefireTime")),
          random_(number("UseRandomTime") != 0), lower_(number("LowerRandomBound")),
          upper_(number("UpperRandomBound")), rng_(id) {}
    void spawn(World& world) override {
        if (enabled_) {
            schedule(world);
        }
    }
    void think(World& world) override {
        fire(world);
        schedule(world);
    }
    // m_iDisabled; a running timer starts its wait again.
    void restore(World& world, const SavedFields& saved) override {
        Entity::restore(world, saved);
        enabled_ = saved_int(saved, "m_iDisabled") == 0;
        if (enabled_) {
            schedule(world);
        } else {
            set_next_think(std::nullopt);
        }
    }
    // Its settings as inputs left them; its next firing is the base's think.
    void save_state(formats::KvNode& out) const override {
        Entity::save_state(out);
        formats::add_value(out, "enabled", enabled_ ? "1" : "0");
        formats::add_number(out, "refire", refire_);
        formats::add_number(out, "lower", lower_);
        formats::add_number(out, "upper", upper_);
        formats::add_value(out, "high", high_ ? "1" : "0");
    }
    void load_state(World& world, const formats::KvNode& in) override {
        Entity::load_state(world, in);
        enabled_ = formats::value_of(in, "enabled") == "1";
        refire_ = static_cast<float>(formats::number_of(in, "refire", refire_));
        lower_ = static_cast<float>(formats::number_of(in, "lower", lower_));
        upper_ = static_cast<float>(formats::number_of(in, "upper", upper_));
        high_ = formats::value_of(in, "high") != "0";
    }
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId, EntityId) override {
        if (iequals(name, "Enable") || (iequals(name, "Toggle") && !enabled_)) {
            if (!enabled_) {
                enabled_ = true;
                schedule(world);
            }
        } else if (iequals(name, "Disable") || iequals(name, "Toggle")) {
            enabled_ = false;
            set_next_think(std::nullopt);
        } else if (iequals(name, "FireTimer")) {
            fire(world);
        } else if (iequals(name, "RefireTime")) {
            refire_ = std::strtof(std::string(parameter).c_str(), nullptr);
            if (enabled_) {
                schedule(world);
            }
        } else if (iequals(name, "ResetTimer")) {
            if (enabled_) {
                schedule(world);
            }
        } else if (iequals(name, "LowerRandomBound")) {
            lower_ = std::strtof(std::string(parameter).c_str(), nullptr);
        } else if (iequals(name, "UpperRandomBound")) {
            upper_ = std::strtof(std::string(parameter).c_str(), nullptr);
        } else {
            return false;
        }
        return true;
    }

private:
    void schedule(World& world) {
        double wait = refire_;
        if (random_) {
            std::uniform_real_distribution<double> d(std::min(lower_, upper_), std::max(lower_, upper_));
            wait = d(rng_);
        }
        // A zero refire time would fire every step; the original's timers
        // think at least once per tick (0.1 s at its default tick rate).
        set_next_think(world.time() + std::max(wait, 0.1));
    }
    void fire(World& world) {
        if (spawnflags() & 1) {
            fire_output(world, high_ ? "OnTimerHigh" : "OnTimerLow", id());
            high_ = !high_;
        } else {
            fire_output(world, "OnTimer", id());
        }
    }

    bool enabled_;
    float refire_;
    bool random_;
    float lower_, upper_;
    bool high_ = true;
    std::mt19937 rng_; // Seeded per entity: runs repeat exactly.
};

// light, light_spot: TurnOn, TurnOff and Toggle switch the light style the map
// compiler gave it (32 and up; lights without one cannot be switched).
// SetPattern gives the style a pattern of brightness (World::light_pattern),
// as the light's "pattern" key does from the start. Source's CLight.
class SwitchableLight final : public Entity {
public:
    using Entity::Entity;
    void spawn(World& world) override {
        Entity::spawn(world);
        if (const std::string_view pattern = value("pattern"); !pattern.empty()) {
            world.set_light_pattern(static_cast<std::size_t>(number("style")), pattern);
        }
    }
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId, EntityId) override {
        const auto style = static_cast<std::size_t>(number("style"));
        if (iequals(name, "SetPattern")) {
            world.set_light_pattern(style, parameter);
        } else if (iequals(name, "TurnOn")) {
            world.set_light_style(style, true);
        } else if (iequals(name, "TurnOff")) {
            world.set_light_style(style, false);
        } else if (iequals(name, "Toggle")) {
            world.set_light_style(style, !world.light_style_on(style));
        } else {
            return false;
        }
        return true;
    }
};

// events_player: the player's events and a few orders for the player.
// MakePlayerUnkillable (the tutorial, on loading) keeps damage short of
// death; MakePlayerKillable ends that. CreateControllerNPC puts an unseen
// NPC in the player's place for scripts to move (World::create_player_controller),
// RemoveControllerNPC takes it away; ImmobilizePlayer and MobilizePlayer
// stop and free the player's legs. The player fires its outputs
// (OnPlayerTookDamage, OnPlayerKilled: Player::hurt).
class EventsPlayer final : public Entity {
public:
    using Entity::Entity;
    bool input(World& world, std::string_view name, std::string_view, EntityId, EntityId) override {
        Player* player = world.player();
        if (iequals(name, "MakePlayerUnkillable") || iequals(name, "MakePlayerKillable")) {
            if (player) {
                player->unkillable = iequals(name, "MakePlayerUnkillable");
            }
            return true;
        }
        if (iequals(name, "RemoveDisciplines") || iequals(name, "RemoveDisciplinesNow")) {
            // Before a scene: the player's disciplines in force end at once
            // (0x10147a60). Now ends a frenzy and a wolf's form too, and with
            // them the controller NPC (0x1016bd50); OpenBL has neither form
            // to end, and takes the controller away.
            if (Character* c = player ? player->character() : nullptr) {
                end_all_disciplines(*c);
                world.touch();
            }
            if (iequals(name, "RemoveDisciplinesNow")) {
                world.remove_player_controller();
            }
            return true;
        }
        if (iequals(name, "CreateControllerNPC")) {
            world.create_player_controller();
            return true;
        }
        if (iequals(name, "RemoveControllerNPC")) {
            world.remove_player_controller();
            return true;
        }
        if (iequals(name, "ImmobilizePlayer") || iequals(name, "MobilizePlayer")) {
            if (player) {
                player->immobile = iequals(name, "ImmobilizePlayer");
            }
            return true;
        }
        if (iequals(name, "ClearDialogCombatTimers")) {
            // The original forgets the player's last fights, so that an
            // unforced conversation can start (0x10178140). OpenBL keeps no
            // such timers: StartPlayerDialogUnforced is not held back.
            return true;
        }
        return false;
    }
};

// events_world (one a map, targetname "world"; docs/scripting/reactions.md#cops):
// the map's standing with the law and the Masquerade, and the outputs the
// cops' response fires (OnCopsOutside, OnCopsComing, OnStart/EndCopPursuitMode,
// OnStart/EndCopAlertMode; CopResponse). Keys: copwaitarea and copwaitgrace
// (a wait area's cops come later, outside), nosferatu_tolerrant,
// nofrenzyarea, the wetness fades. Inputs: SetSafeArea (0 combat, 1 safe, 2
// elysium; the original keeps it here, OpenBL on worldspawn's safearea,
// which the reactions and the HUD read), SetCopWaitArea, SetCopGrace,
// SetNosferatuTolerant (worldspawn's nosferatu_tolerrant), SetNoFrenzyArea.
// Taken and left: AIEnable, FadeGlobalWetness, HideCutsceneInterferingEntities,
// UnhideCutsceneInterferingEntities, PlayEndCredits.
class EventsWorld final : public Entity {
public:
    using Entity::Entity;
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override {
        const auto worldspawn = [&]() -> Entity* {
            const auto ids = world.find_by_class("worldspawn");
            return ids.empty() ? nullptr : world.entity(ids.front());
        };
        if (iequals(name, "SetSafeArea")) {
            const int level = std::clamp(std::atoi(std::string(parameter).c_str()), 0, 2);
            if (Entity* ws = worldspawn()) {
                ws->set_value("safearea", std::to_string(level));
            }
            return true;
        }
        if (iequals(name, "SetNosferatuTolerant")) {
            if (Entity* ws = worldspawn()) {
                ws->set_value("nosferatu_tolerrant", std::atoi(std::string(parameter).c_str()) != 0 ? "1" : "0");
            }
            return true;
        }
        if (iequals(name, "SetCopWaitArea")) {
            set_value("copwaitarea", std::atoi(std::string(parameter).c_str()) != 0 ? "1" : "0");
            return true;
        }
        if (iequals(name, "SetCopGrace")) {
            set_value("copwaitgrace", std::string(parameter));
            return true;
        }
        if (iequals(name, "SetNoFrenzyArea")) {
            set_value("nofrenzyarea", std::atoi(std::string(parameter).c_str()) != 0 ? "1" : "0");
            return true;
        }
        if (iequals(name, "AIEnable") || iequals(name, "FadeGlobalWetness") ||
            iequals(name, "HideCutsceneInterferingEntities") || iequals(name, "UnhideCutsceneInterferingEntities") ||
            iequals(name, "PlayEndCredits")) {
            return true; // Nothing of theirs is built.
        }
        return Entity::input(world, name, parameter, activator, caller);
    }
};

} // namespace

// npc_maker, npc_maker_zombie: makes the NPC whose keys it carries (its
// model, stattemplate, additionalequipment, outputs...), of class NPCType
// named NPCTargetname, where it stands. Spawn makes one now; enabled (not
// Flag_StartDisabled, or Enable), it makes one every SpawnFrequency
// seconds. Never more than MaxLiveChildren alive at once, nor more than
// MaxNPCCount in all unless Flag_InfChild. OnSpawnNPC fires for each.
class NpcMaker final : public Entity {
public:
    NpcMaker(EntityId id, formats::BspEntityPairs kv) : Entity(id, std::move(kv)) {
        enabled_ = value("Flag_StartDisabled") != "1";
    }
    void activate(World& world) override {
        Entity::activate(world);
        schedule(world);
    }
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override {
        if (iequals(name, "Spawn")) {
            make_npc(world);
            return true;
        }
        if (iequals(name, "Enable") || iequals(name, "Disable") || iequals(name, "Toggle")) {
            enabled_ = iequals(name, "Enable") || (iequals(name, "Toggle") && !enabled_);
            schedule(world);
            return true;
        }
        return Entity::input(world, name, parameter, activator, caller);
    }
    void think(World& world) override {
        if (enabled_) {
            make_npc(world);
            schedule(world);
        }
    }
    const std::vector<EntityId>& children() const { return children_; }
    // One now; `force` past its limits (the cops' CopGenerator).
    EntityId make_npc(World& world, bool force = false) {
        std::size_t alive = 0;
        for (const EntityId child : children_) {
            const Entity* e = world.entity(child);
            const Character* c = world.character(child);
            alive += e && !e->removed() && !(c && dead(*c)) ? 1 : 0;
        }
        if (!force && (alive >= static_cast<std::size_t>(std::max(number("MaxLiveChildren", 1.0f), 0.0f)) ||
                       (value("Flag_InfChild") != "1" && made_ >= static_cast<int>(number("MaxNPCCount", 1.0f))))) {
            return kNoEntity;
        }
        static constexpr std::string_view kOwn[] = {"classname", "targetname", "spawnflags", "MaxNPCCount",
                                                    "SpawnFrequency", "MaxLiveChildren", "NPCType", "NPCTargetname"};
        formats::BspEntityPairs pairs;
        pairs.emplace_back("classname", std::string(value("NPCType")));
        if (!value("NPCTargetname").empty()) {
            pairs.emplace_back("targetname", std::string(value("NPCTargetname")));
        }
        for (const auto& [key, v] : keyvalues()) {
            const bool own = std::any_of(std::begin(kOwn), std::end(kOwn), [&](std::string_view k) { return iequals(k, key); });
            if (!own && !std::string_view(key).starts_with("Flag_")) {
                pairs.emplace_back(key, v);
            }
        }
        const EntityId child = world.create(std::move(pairs));
        world.spawn(child);
        children_.push_back(child);
        ++made_;
        fire_output(world, "OnSpawnNPC", child);
        return child;
    }

private:
    void schedule(World& world) {
        const float every = number("SpawnFrequency", 0.0f);
        set_next_think(enabled_ && every > 0 ? std::optional<double>(world.time() + every) : std::nullopt);
    }

    bool enabled_ = true;
    int made_ = 0;
    std::vector<EntityId> children_;
};

namespace {

// logic_case (15 maps): InValue fires OnCaseNN for the first CaseNN equal to
// the parameter (without case), else OnDefault; PickRandom fires one of the
// sixteen OnCaseNN outputs that have a connection, at random (CLogicCase,
// 0x10134420; with none it warns, as vampire.dll does).
class LogicCase final : public Entity {
public:
    LogicCase(EntityId id, formats::BspEntityPairs kv) : Entity(id, std::move(kv)), rng_(id) {}
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId) override {
        char key[16];
        if (iequals(name, "InValue")) {
            for (int i = 1; i <= 16; ++i) {
                std::snprintf(key, sizeof(key), "Case%02d", i);
                const std::string_view v = value(key);
                if (!v.empty() && iequals(v, parameter)) {
                    std::snprintf(key, sizeof(key), "OnCase%02d", i);
                    fire_output(world, key, activator);
                    return true;
                }
            }
            fire_output(world, "OnDefault", activator, parameter);
        } else if (iequals(name, "PickRandom")) {
            std::vector<int> cases;
            for (int i = 1; i <= 16; ++i) {
                std::snprintf(key, sizeof(key), "OnCase%02d", i);
                if (output_connections(key) > 0) {
                    cases.push_back(i);
                }
            }
            if (cases.empty()) {
                std::fprintf(stderr, "Firing PickRandom input on logic_case %s with no cases set up\n",
                             targetname().c_str());
                return true;
            }
            const int pick = cases[std::uniform_int_distribution<std::size_t>(0, cases.size() - 1)(rng_)];
            std::snprintf(key, sizeof(key), "OnCase%02d", pick);
            fire_output(world, key, activator);
        } else {
            return false;
        }
        return true;
    }

private:
    std::mt19937 rng_; // Seeded per entity: runs repeat exactly.
};

// math_counter (29 in 13 maps: the deaths that end a fight, the switches
// thrown): a number, "startvalue", kept within "min" and "max" unless both
// are 0. Add, Subtract, Multiply, Divide and SetValue change it; OutValue
// fires with each new value, OnHitMax when it comes to the maximum and
// OnHitMin to the minimum, once until it has been between the two again
// (vampire.dll's CMathCounter, 0x10133950).
class MathCounter final : public Entity {
public:
    MathCounter(EntityId id, formats::BspEntityPairs kv)
        : Entity(id, std::move(kv)), min_(number("min")), max_(number("max")), value_(number("startvalue")) {
        if (bounded()) {
            value_ = std::clamp(value_, min_, max_);
        }
    }
    float count() const { return value_; }
    void save_state(formats::KvNode& out) const override {
        Entity::save_state(out);
        formats::add_number(out, "value", value_);
        formats::add_value(out, "hit", hit_max_ ? "max" : hit_min_ ? "min" : "");
    }
    void load_state(World& world, const formats::KvNode& in) override {
        Entity::load_state(world, in);
        value_ = static_cast<float>(formats::number_of(in, "value", value_));
        hit_max_ = formats::value_of(in, "hit") == "max";
        hit_min_ = formats::value_of(in, "hit") == "min";
    }
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId) override {
        const float by = std::strtof(std::string(parameter).c_str(), nullptr);
        if (iequals(name, "Add")) {
            set(world, value_ + by, activator);
        } else if (iequals(name, "Subtract")) {
            set(world, value_ - by, activator);
        } else if (iequals(name, "Multiply")) {
            set(world, value_ * by, activator);
        } else if (iequals(name, "Divide")) {
            if (by != 0) {
                set(world, value_ / by, activator);
            }
        } else if (iequals(name, "SetValue")) {
            set(world, by, activator);
        } else {
            return false;
        }
        return true;
    }

private:
    bool bounded() const { return min_ != 0 || max_ != 0; }
    void set(World& world, float value, EntityId activator) {
        if (bounded()) {
            // UpdateOutValue (0x10133950): at the maximum, else at the
            // minimum, else between, where both may be reached anew.
            if (value >= max_) {
                if (!std::exchange(hit_max_, true)) {
                    fire_output(world, "OnHitMax", activator);
                }
            } else if (value <= min_) {
                if (!std::exchange(hit_min_, true)) {
                    fire_output(world, "OnHitMin", activator);
                }
            } else {
                hit_max_ = hit_min_ = false;
            }
            value = std::clamp(value, min_, max_);
        }
        value_ = value;
        char text[32];
        std::snprintf(text, sizeof(text), "%g", value_);
        fire_output(world, "OutValue", activator, text);
    }

    float min_, max_, value_;
    bool hit_max_ = false, hit_min_ = false;
};

// logic_pythoncheck (Bloodlines', 51 in 19 maps): Test evaluates its
// python_script ("G.Kiki_Rescued == 1", "IsDead(\"Chunk\")") and fires
// OnTrue or OnFalse; a script that raises fires neither (the traceback
// goes to the script output).
class LogicPythonCheck final : public Entity {
public:
    using Entity::Entity;
    bool input(World& world, std::string_view name, std::string_view, EntityId activator, EntityId caller) override {
        if (!iequals(name, "Test")) {
            return false;
        }
        if (const auto truth = world.check_script(value("python_script"), {caller, activator})) {
            fire_output(world, *truth ? "OnTrue" : "OnFalse", activator);
        }
        return true;
    }
};

// logic_npc_condition (Bloodlines', hw_tawni_1 and la_ventruetower_1b):
// Test asks whether "target_npc" has "condition" now: COND_SEE_PLAYER (it
// sees the player) or COND_HEAR_PLAYER (it heard them within half a
// second), as its senses have it; OnTrue or OnFalse. Other conditions are
// reported ("%s has invalid condition %s!").
class LogicNpcCondition final : public Entity {
public:
    using Entity::Entity;
    bool input(World& world, std::string_view name, std::string_view, EntityId activator, EntityId) override {
        if (!iequals(name, "Test")) {
            return false;
        }
        const std::string_view condition = value("condition");
        const bool see = iequals(condition, "COND_SEE_PLAYER"), hear = iequals(condition, "COND_HEAR_PLAYER");
        if (!see && !hear) {
            std::fprintf(stderr, "%s has invalid condition %s!\n", targetname().c_str(), std::string(condition).c_str());
            return true;
        }
        bool truth = false;
        for (const EntityId npc : world.find_by_name(value("target_npc"))) {
            if (const Awareness* a = world.perception().awareness(npc)) {
                truth = truth || (see ? a->sees : a->heard_player_at >= 0 && world.time() - a->heard_player_at < 0.5);
            }
        }
        fire_output(world, truth ? "OnTrue" : "OnFalse", activator);
        return true;
    }
};

} // namespace

EntityId spawn_from_maker(World& world, EntityId maker, bool force) {
    auto* m = dynamic_cast<NpcMaker*>(world.entity(maker));
    return m ? m->make_npc(world, force) : kNoEntity;
}

void add_logic_classes(EntityClasses& classes) {
    classes["npc_maker"] = make<NpcMaker>();
    classes["npc_maker_zombie"] = make<NpcMaker>();
    classes["events_player"] = make<EventsPlayer>();
    classes["events_world"] = make<EventsWorld>();
    classes["logic_auto"] = make<LogicAuto>();
    classes["logic_relay"] = make<LogicRelay>();
    classes["logic_timer"] = make<LogicTimer>();
    classes["logic_case"] = make<LogicCase>();
    classes["math_counter"] = make<MathCounter>();
    classes["logic_pythoncheck"] = make<LogicPythonCheck>();
    classes["logic_npc_condition"] = make<LogicNpcCondition>();
    classes["light"] = make<SwitchableLight>();
    classes["light_spot"] = make<SwitchableLight>();
}

} // namespace openbl::sim
