// Entity classes that are pure logic: map-load events, relays, timers,
// lights that scripts switch on and off, and NPC makers.

#include "classes.hpp"
#include "openbl/sim/area.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/disciplines.hpp"
#include "openbl/sim/perception.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace openbl::sim {

namespace {

// logic_auto: fires when the map starts. OnMapLoad, the only output the
// shipped maps use (438 times; Bloodlines' CLogicAuto has no other), fires
// when the map spawns (its Spawn, 0x10130d10, thinks in 0.2 s; the think,
// 0x10130db0, fires it) and each time it is entered again by a level change,
// so hub scripts run again on each visit. A game loaded from a save fires it
// only with spawnflag 2 (the restore hook, 0x10130d40): the tutorial's,
// without, would silence Jack again (its "Jack,WillTalk,0"). OnMapSpawn and
// OnNewGame are Source's, kept by OpenBL. Spawnflag 1 removes it after firing.
//
// One that starts hidden does not fire as the map spawns: DispatchSpawn
// (0x101d1280) runs PostSpawn (0x100aaf30) after Spawn, whose ScriptHide
// (0x100a8710) for StartHidden puts the next think off for good (+0x17c =
// FLT_MAX), and nothing thinks for it before then. ScriptUnhide (0x100a8990)
// sets the next think to now, so it fires as it is shown; and the restore
// hook arms the think without asking whether it is hidden, so entering the
// map again fires it all the same. Prelude II's two start maps hold such a
// one (PrepareDisciplineSelection(), which its Embrace's end is to call),
// its opium den a test left in, sm_asylum_1 its argument_save_logic.
class LogicAuto final : public Entity {
public:
    using Entity::Entity;
    void activate(World& world) override {
        if (script_hidden()) {
            return;
        }
        fire_output(world, "OnMapSpawn", id());
        if (world.new_game()) {
            fire_output(world, "OnNewGame", id());
        }
        fire(world);
    }
    void revisit(World& world, bool level_change) override {
        if (!level_change && !(spawnflags() & 2)) {
            return;
        }
        fire(world);
    }
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override {
        if (script_hidden() && iequals(name, "ScriptUnhide")) {
            show(world, true);
            fire(world);
            return true;
        }
        return Entity::input(world, name, parameter, activator, caller);
    }

private:
    void fire(World& world) {
        fire_output(world, "OnMapLoad", id());
        if (spawnflags() & 1) {
            world.remove(id());
        }
    }
};

// logic_relay: Trigger fires OnTrigger, unless disabled. Spawnflag 1: only once.
// ai_changetarget (CAI_ChangeTarget; Activate, vampire.dll 0x101c99c0): each
// entity its `target` names gets `m_iszNewTarget` for its own `target`, and
// an NPC among them forgets the goal it had. The original reads an NPC's
// target once, as it is made ready (ReadyNPC, 0x10273b9c), so nothing more
// follows there; nor here.
class AiChangeTarget final : public Entity {
public:
    using Entity::Entity;
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override {
        if (!iequals(name, "Activate")) {
            return Entity::input(world, name, parameter, activator, caller);
        }
        const std::string to(value("m_iszNewTarget"));
        for (const EntityId id : world.find(value("target"))) {
            if (Entity* e = world.entity(id)) {
                e->set_value("target", to);
            }
        }
        return true;
    }
};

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
            // Enable (vampire.dll 0x10131750): its wait starts again, enabled or not.
            enabled_ = true;
            schedule(world);
        } else if (iequals(name, "Disable") || iequals(name, "Toggle")) {
            enabled_ = false;
            set_next_think(std::nullopt);
        } else if (iequals(name, "FireTimer")) {
            // FireTimer (0x101317d0, the think's own function): nothing
            // while it is disabled; fired, its wait starts again.
            if (enabled_) {
                fire(world);
                if (enabled_) {
                    schedule(world);
                }
            }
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
// as the light's "pattern" key does from the start, and turns it on
// (0x10130780). FadeToPattern walks the brightness a letter at a time, one
// every fade_time seconds, from the first letter of the light's pattern to
// the first letter of the new one, then plays the new pattern
// (0x10130800, CLightFadeThink 0x101308d0): the Ocean House's Blackout Room.
class SwitchableLight final : public Entity {
public:
    using Entity::Entity;
    void spawn(World& world) override {
        Entity::spawn(world);
        pattern_ = std::string(value("pattern"));
        if (!pattern_.empty()) {
            world.set_light_pattern(static_cast<std::size_t>(number("style")), pattern_);
        }
    }
    void think(World& world) override {
        const auto style = static_cast<std::size_t>(number("style"));
        if (fade_ < target_) {
            ++fade_;
        } else if (fade_ > target_) {
            --fade_;
        }
        if (fade_ == target_) {
            world.set_light_pattern(style, pattern_);
            set_next_think(std::nullopt);
            return;
        }
        world.set_light_pattern(style, std::string(1, fade_));
        // The original thinks again next frame without a fade_time; OpenBL's
        // clock needs a step, a tick.
        set_next_think(world.time() + std::max<double>(number("fade_time"), 0.015));
    }
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId, EntityId) override {
        const auto style = static_cast<std::size_t>(number("style"));
        if (iequals(name, "SetPattern")) {
            pattern_ = std::string(parameter);
            world.set_light_pattern(style, parameter);
            world.set_light_style(style, true);
        } else if (iequals(name, "FadeToPattern")) {
            // A light without a pattern starts from steady: 'm' lit, 'a'
            // dark (*OpenBL's*; the original starts from no letter at all).
            fade_ = !pattern_.empty() ? pattern_[0] : world.light_style_on(style) ? 'm' : 'a';
            target_ = !parameter.empty() ? parameter[0] : 'm';
            pattern_ = std::string(parameter);
            world.set_light_style(style, true);
            set_next_think(world.time());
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
    void save_state(formats::KvNode& out) const override {
        Entity::save_state(out);
        formats::add_value(out, "light_pattern", pattern_);
        formats::add_value(out, "fade", std::string(1, fade_));
        formats::add_value(out, "fade_target", std::string(1, target_));
    }
    void load_state(World& world, const formats::KvNode& in) override {
        Entity::load_state(world, in);
        pattern_ = std::string(formats::value_of(in, "light_pattern"));
        const std::string_view fade = formats::value_of(in, "fade");
        const std::string_view target = formats::value_of(in, "fade_target");
        fade_ = fade.empty() ? 'm' : fade[0];
        target_ = target.empty() ? 'm' : target[0];
    }

private:
    std::string pattern_; // The light's pattern (m_iszPattern): a fade's end.
    char fade_ = 'm';     // The letter a fade shows now, and its last.
    char target_ = 'm';
};

// events_player: the player's events and a few orders for the player.
// MakePlayerUnkillable (the tutorial, on loading) keeps damage short of
// death; MakePlayerKillable ends that. CreateControllerNPC puts an unseen
// NPC in the player's place for scripts to move (World::create_player_controller),
// RemoveControllerNPC takes it away; ImmobilizePlayer and MobilizePlayer
// stop and free the player's legs; AwardExp pays an award. The player fires its outputs
// (OnPlayerTookDamage, OnPlayerKilled: Player::hurt).
class EventsPlayer final : public Entity {
public:
    using Entity::Entity;
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override {
        Player* player = world.player();
        if (iequals(name, "AwardExp")) {
            // An award by its name in experience_table.txt (0x10227320), as
            // the player's AwardExperience pays it: the werewolf's crush
            // (Alliance04), la_museum_1.
            if (player) {
                player->input(world, "AwardExperience", parameter, activator, caller);
            }
            return true;
        }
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
        if (iequals(name, "EnableOutputs") || iequals(name, "DisableOutputs")) {
            // m_bEnabled (0x10227210, 0x10227230): whether it fires its
            // outputs. sm_oceanhouse_2's lift tells of the player's death
            // only once its vent door is broken.
            set_value("enabled", iequals(name, "EnableOutputs") ? "1" : "0");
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

// hud_timer (CHudTimer, vampire.dll 0x1012cfd0; docs/UI.md#the-countdown): a
// clock for the HUD. count_time seconds, counting down (count_type -1, or
// anything but 1) or up (1). RestartTimer and ResetTimer set it to
// count_time and start it (0x1012d480); StartTimer runs it on from where it
// is (0x1012d4e0), PauseTimer stops it, Show and Hide put it on the screen
// or take it off. At 0 it fires OnTimerComplete (the timer the activator)
// and stops. It starts paused and hidden, and at 0 (the constructor reads
// count_time before the keys come), so a StartTimer before any restart
// completes at once. sp_observatory_2's cable car, the cemetery, the
// warehouse, the Society of Leopold, the Shrek hub. A script reads
// remaining_time and sets count_time (the datadesc at 0x105739b8):
// leopold.py carries the seconds left from sp_soc_4 to sp_soc_3.
class HudTimer final : public Entity {
public:
    HudTimer(EntityId id, formats::BspEntityPairs kv) : Entity(id, std::move(kv)) {
        count_time_ = number("count_time", 0.0f);
        count_type_ = static_cast<int>(number("count_type", 0.0f));
        remaining_ = number("remaining_time", 0.0f);
    }
    bool input(World& world, std::string_view name, std::string_view, EntityId, EntityId) override {
        if (iequals(name, "RestartTimer") || iequals(name, "ResetTimer")) {
            remaining_ = count_time_;
            start(world);
        } else if (iequals(name, "StartTimer")) {
            start(world);
        } else if (iequals(name, "PauseTimer")) {
            running_ = false;
            set_next_think(std::nullopt);
        } else if (iequals(name, "Show")) {
            shown_ = true;
        } else if (iequals(name, "Hide")) {
            shown_ = false;
        } else {
            return false;
        }
        world.touch();
        return true;
    }
    void think(World& world) override {
        if (!running_) {
            return;
        }
        remaining_ -= static_cast<float>(world.time() - last_);
        last_ = world.time();
        if (remaining_ <= 0.0f) {
            remaining_ = 0.0f;
            running_ = false;
            fire_output(world, "OnTimerComplete", id());
            return;
        }
        set_next_think(world.time() + kTick);
    }
    std::optional<float> script_field(std::string_view name) const override {
        if (iequals(name, "remaining_time")) {
            return remaining_;
        }
        return iequals(name, "count_time") ? std::optional(count_time_) : std::nullopt;
    }
    bool set_script_field(std::string_view name, float value) override {
        if (iequals(name, "remaining_time")) {
            remaining_ = value;
        } else if (iequals(name, "count_time")) {
            count_time_ = value;
        } else {
            return false;
        }
        return true;
    }
    bool shown() const { return shown_ && !removed(); }
    float elapsed() const { return count_time_ - remaining_; }
    // What it reads: the time gone by (count_type 1) or the time left.
    float reading() const {
        const float v = count_type_ == 1 ? count_time_ - remaining_ : remaining_;
        return std::clamp(v, 0.0f, std::max(count_time_, 0.0f));
    }
    void save_state(formats::KvNode& out) const override {
        Entity::save_state(out);
        formats::add_number(out, "remaining", remaining_);
        formats::add_number(out, "count_time", count_time_);
        formats::add_value(out, "running", running_ ? "1" : "0");
        formats::add_value(out, "shown", shown_ ? "1" : "0");
    }
    void load_state(World& world, const formats::KvNode& in) override {
        Entity::load_state(world, in);
        remaining_ = static_cast<float>(formats::number_of(in, "remaining"));
        if (!formats::value_of(in, "count_time").empty()) { // Not in saves before 2027-01-02.
            count_time_ = static_cast<float>(formats::number_of(in, "count_time"));
        }
        shown_ = formats::value_of(in, "shown") == "1";
        running_ = false;
        if (formats::value_of(in, "running") == "1") {
            start(world);
        }
    }

private:
    static constexpr double kTick = 0.01; // It thinks every hundredth of a second.
    void start(World& world) {
        running_ = true;
        last_ = world.time();
        set_next_think(world.time() + kTick);
    }
    float count_time_ = 0, remaining_ = 0;
    int count_type_ = 0;
    bool running_ = false, shown_ = false;
    double last_ = 0;
};


// events_world (one a map, targetname "world"; docs/scripting/reactions.md#cops):
// the map's standing with the law and the Masquerade, and the outputs the
// cops' response fires (OnCopsOutside, OnCopsComing, OnStart/EndCopPursuitMode,
// OnStart/EndCopAlertMode; CopResponse). Its inputs set the map's own keys,
// worldspawn's: SetSafeArea (safearea: 0 combat, 1 safe, 2 elysium),
// SetCopWaitArea and SetCopGrace (copwaitarea, copwaitgrace: a wait area's
// cops come later, outside), SetNosferatuTolerant (nosferatu_tolerrant),
// SetNoFrenzyArea (kept here in OpenBL; Frenzy reads both),
// FadeGlobalWetness (World::fade_wetness), PlayEndCredits (World::play_credits).
// Taken and left: AIEnable, HideCutsceneInterferingEntities,
// UnhideCutsceneInterferingEntities.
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
            // Another one than it was: the player's weapon and disciplines
            // (0x1023ddc9 to 0x1023decf; docs/scripting/areas.md).
            if (Entity* ws = worldspawn(); ws && static_cast<int>(area_type(world)) != level) {
                ws->set_value("safearea", std::to_string(level));
                area_changed(world);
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
            if (Entity* ws = worldspawn()) {
                ws->set_value("copwaitarea", std::atoi(std::string(parameter).c_str()) != 0 ? "1" : "0");
            }
            return true;
        }
        if (iequals(name, "SetCopGrace")) {
            if (Entity* ws = worldspawn()) {
                ws->set_value("copwaitgrace", std::string(parameter));
            }
            return true;
        }
        if (iequals(name, "SetNoFrenzyArea")) {
            set_value("nofrenzyarea", std::atoi(std::string(parameter).c_str()) != 0 ? "1" : "0");
            return true;
        }
        if (iequals(name, "PlayEndCredits")) {
            // (The server sends the client its command: "credits %s", 0x1023e2f9.)
            // sp_epilogue and sp_endsequences_b give the file in quotes.
            std::string file(parameter);
            std::erase(file, '"');
            world.play_credits(std::move(file));
            return true;
        }
        if (iequals(name, "FadeGlobalWetness")) {
            world.fade_wetness(static_cast<float>(std::atof(std::string(parameter).c_str())));
            return true;
        }
        if (iequals(name, "AIEnable") ||
            iequals(name, "HideCutsceneInterferingEntities") || iequals(name, "UnhideCutsceneInterferingEntities")) {
            // Of the cutscene's hiding only this is kept: the makers make
            // nothing meanwhile (0x106c8a41, read by CanMakeNPC).
            if (iequals(name, "HideCutsceneInterferingEntities")) {
                world.set_cutscene_hiding(true);
            } else if (iequals(name, "UnhideCutsceneInterferingEntities")) {
                world.set_cutscene_hiding(false);
            }
            return true; // Nothing else of theirs is built.
        }
        return Entity::input(world, name, parameter, activator, caller);
    }
};

} // namespace

std::vector<HudTimerReading> hud_timers(const World& world) {
    std::vector<HudTimerReading> out;
    for (const EntityId id : world.find_by_class("hud_timer")) {
        if (const auto* t = dynamic_cast<const HudTimer*>(world.entity(id))) {
            out.push_back({id, t->shown(), t->reading(), t->elapsed()});
        }
    }
    return out;
}

// npc_maker, npc_maker_zombie (docs/scripting/zombies.md#the-makers;
// vampire.dll's CNPCMaker, vtable 0x1049f404, and CNPCMaker_Zombie,
// 0x104a0bbc): makes the NPC whose keys it carries (its model, stattemplate,
// outputs...), of class NPCType named NPCTargetname, where it stands.
//
// Enabled (not Flag_StartDisabled, or Enable, which makes one at once), it
// makes one every SpawnFrequency seconds until MaxNPCCount are made
// (Flag_InfChild: for ever). Spawn makes one now, whatever MaxNPCCount says.
// Before each (CanMakeNPC, 0x1034b580): no more than MaxLiveChildren alive
// (0: any number); not while a cutscene hides what is in its way;
// Flag_NPCClip: not where the player's PVS reaches; Flag_ViewCone: not in
// the player's view cone; the player at least MinPCDistance away; nobody
// standing on the spot. A zombie maker also wants the player within its
// remove_distance. Held up by anything but MaxLiveChildren, it tries again
// in one to two seconds.
//
// npc_maker_fleshpile (CNPCMaker_Fleshpile, vtable 0x1049ffe4; hw_609_1's
// pipe mouths; docs/scripting/andrei_blood.md#the-summon-the-piles-the-runners): its own
// think (CNPCMaker_FleshpileMakerThink, 0x1034c8b0) makes nothing. Its
// runners come one at a time as Andrei summons them (summon_from_fleshpile):
// its MakeNPC (0x1034c2d0) wants him in the map and fewer than two of the
// piles' children alive, and nobody in a flat box 34 units each way at its
// height (Flag_NoDrop; else down to the floor under it); MaxLiveChildren
// and MaxNPCCount are not asked. Its child takes a fixed few of its keys
// (kFleshpileCopied), its place and facing, no name but NPCTargetname,
// spawnflags 4 and 0x200 when it fades (Flag_InfChild sets Flag_Fade).
// Without a model key it removes itself (its Precache, 0x1034c180).
class NpcMaker final : public Entity {
public:
    NpcMaker(EntityId id, formats::BspEntityPairs kv) : Entity(id, std::move(kv)) {
        zombie_ = iequals(classname(), "npc_maker_zombie");
        fleshpile_ = iequals(classname(), "npc_maker_fleshpile");
        enabled_ = value("Flag_StartDisabled") != "1";
        left_ = static_cast<int>(number("MaxNPCCount", 1.0f));
        // Its StartHidden is its children's: it still takes Spawn, Enable and
        // the rest (World::fire_input). The maps need it: sp_tutorial_1's
        // disc2_maker and disc3_maker, la_ventruetower_1b's floor_2_spawner_2
        // and _3. Why the original's maker is not refused (it is a Troika NPC,
        // its ScriptHide 0x102c1ce0) was not read.
        set_script_hidden(false);
    }
    void spawn(World& world) override {
        Entity::spawn(world);
        if (fleshpile_ && value("model").empty()) {
            std::fprintf(stderr, "%s at %.0f %.0f %.0f missing modelname\n", classname().c_str(), origin()[0],
                         origin()[1], origin()[2]);
            world.remove(id());
        }
    }
    bool fleshpile() const { return fleshpile_; }
    void activate(World& world) override {
        Entity::activate(world);
        if (enabled_ && !fleshpile_) {
            // (The zombie maker's Spawn, 0x1034cc60, adds one to two seconds.)
            set_next_think(world.time() + frequency() + (zombie_ ? pause(world) : 0.0));
        }
    }
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override {
        if (iequals(name, "Spawn")) {
            make_npc(world); // (0x1034b500: MaxNPCCount is not asked.)
            return true;
        }
        const bool toggle = iequals(name, "Toggle");
        if (iequals(name, "Enable") || (toggle && !enabled_)) {
            prune(world);
            if (!depleted()) { // Enable, 0x1034b490: it thinks at once.
                enabled_ = true;
                // (A flesh pile's think becomes the base's, whose MakeNPC is the pile's.)
                base_think_ = true;
                set_next_think(world.time());
            }
            return true;
        }
        if (iequals(name, "Disable") || toggle) {
            enabled_ = false;
            set_next_think(std::nullopt);
            return true;
        }
        return Entity::input(world, name, parameter, activator, caller);
    }
    void think(World& world) override {
        if (!enabled_ || (fleshpile_ && !base_think_)) {
            return;
        }
        // MakerThink (0x1034bbf0): again after SpawnFrequency when it made
        // one or has all it may have alive; sooner when something else was
        // in the way. (Never twice in a tick: OpenBL's, the original thinks
        // once a frame.)
        const EntityId child = make_npc(world);
        if (depleted()) {
            return;
        }
        const int most = max_live();
        const bool wait = child != kNoEntity || (most > 0 && live(world) >= most);
        set_next_think(world.time() + std::max(wait ? frequency() : pause(world), kTick));
    }
    // One now; `force` past every check (the cops' CopGenerator, a saved
    // game's NPCs).
    EntityId make_npc(World& world, bool force = false) {
        prune(world);
        if (fleshpile_) {
            return make_runner(world, force);
        }
        if (!force && !can_make(world)) {
            return kNoEntity;
        }
        static constexpr std::string_view kOwn[] = {"classname", "targetname", "spawnflags", "MaxNPCCount",
                                                    "SpawnFrequency", "MaxLiveChildren", "NPCType", "NPCTargetname",
                                                    "MinPCDistance", "NPCSquadname"};
        formats::BspEntityPairs pairs;
        pairs.emplace_back("classname", std::string(value("NPCType")));
        // (The original spawns it under the maker's name and renames it after.)
        pairs.emplace_back("targetname",
                           std::string(value("NPCTargetname").empty() ? value("targetname") : value("NPCTargetname")));
        // It falls to the ground, and with Flag_Fade (or Flag_InfChild, which
        // sets it: 0x1034cc60) its corpse fades: spawnflags 4 and 0x200.
        const bool fade = value("Flag_Fade") == "1" || value("Flag_InfChild") == "1";
        pairs.emplace_back("spawnflags", fade ? "516" : "4");
        for (const auto& [key, v] : keyvalues()) {
            const bool own = std::any_of(std::begin(kOwn), std::end(kOwn), [&](std::string_view k) { return iequals(k, key); });
            if (own || std::string_view(key).starts_with("Flag_")) {
                continue;
            }
            if (zombie_ && (iequals(key, "additionalequipment") || iequals(key, "StartHidden") ||
                            iequals(key, "think_disabled") || iequals(key, "ZombieAIType"))) {
                continue;
            }
            pairs.emplace_back(key, v);
        }
        pairs.emplace_back("made_by", std::to_string(id()));
        if (zombie_) {
            // CNPCMaker_Zombie::MakeNPC (0x1034d140): its fists whatever the
            // map names (58 makers name item_w_fists_zombie, which is no
            // item), its AI type (4: one of 1 to 3, as SetZombieAIType has
            // it), shown and thinking, in a burst of earth.
            pairs.emplace_back("additionalequipment", "item_w_zombie_fists");
            int type = static_cast<int>(number("Flag_ZombieAIType", 0.0f));
            if (type == 4) {
                type = std::uniform_int_distribution<int>(1, 3)(world.sound_rng());
            }
            pairs.emplace_back("ZombieAIType", std::to_string(type));
            World::ExplosionEffect fx;
            fx.origin = origin();
            fx.particle = "Zombies_spawning_emitter";
            fx.particle_seconds = 15.0f;
            world.request_explosion_effect(std::move(fx));
        }
        // OnSpawnNPC, from the maker (before the child spawns: 0x1034b7b0).
        fire_output(world, "OnSpawnNPC", id());
        const EntityId child = world.create(std::move(pairs));
        world.spawn(child);
        children_.push_back(child);
        primed_ = true;
        if (value("Flag_InfChild") != "1") {
            --left_;
            if (depleted()) {
                set_next_think(std::nullopt);
            }
        }
        return child;
    }
    // Its children alive.
    int live(World& world) {
        prune(world);
        return static_cast<int>(children_.size());
    }
    // A flesh pile's MakeNPC(bForce) (0x1034c2d0).
    EntityId make_runner(World& world, bool force) {
        if (!force) {
            if (world.find_by_class("npc_VAndreiBlood").empty() ||
                fleshpile_runners(world) >= kFleshpileMost) {
                return kNoEntity;
            }
            // Nobody (the player, an NPC) in a flat box 34 units each way at
            // its height, or with Flag_NoDrop 0 down to the floor 2048 units
            // under it at most (UTIL_EntitiesInBox, FL_CLIENT | FL_NPC).
            const formats::Vec3 at = origin();
            float bottom = at[2];
            if (value("Flag_NoDrop") != "1") {
                const Trace t = world.trace(
                    at, {at[0], at[1], at[2] - 2048.0f}, {0, 0, 0}, {0, 0, 0},
                    contents::Solid | contents::Window | contents::Grate | contents::Moveable, id());
                bottom = t.end[2];
            }
            const auto in_box = [&](const formats::Vec3& mins, const formats::Vec3& maxs) {
                return maxs[0] >= at[0] - kFleshpileBox && mins[0] <= at[0] + kFleshpileBox &&
                       maxs[1] >= at[1] - kFleshpileBox && mins[1] <= at[1] + kFleshpileBox &&
                       maxs[2] >= bottom && mins[2] <= at[2];
            };
            if (const Player* p = world.player()) {
                const formats::Vec3 f = p->feet(), lo = p->mins(), hi = p->maxs();
                if (in_box({f[0] + lo[0], f[1] + lo[1], f[2] + lo[2]},
                           {f[0] + hi[0], f[1] + hi[1], f[2] + hi[2]})) {
                    return kNoEntity;
                }
            }
            for (EntityId other = 0; other < world.entity_count(); ++other) {
                const Entity* e = world.entity(other);
                if (!e || e->removed() || !npc_character_class(e->classname())) {
                    continue;
                }
                const NpcHull hull = npc_hull(*e);
                const formats::Vec3 p = e->position();
                if (in_box({p[0] + hull.mins[0], p[1] + hull.mins[1], p[2] + hull.mins[2]},
                           {p[0] + hull.maxs[0], p[1] + hull.maxs[1], p[2] + hull.maxs[2]})) {
                    return kNoEntity;
                }
            }
        }
        formats::BspEntityPairs pairs;
        pairs.emplace_back("classname", std::string(value("NPCType")));
        if (!value("NPCTargetname").empty()) {
            pairs.emplace_back("targetname", std::string(value("NPCTargetname")));
        }
        const bool fade = value("Flag_Fade") == "1" || value("Flag_InfChild") == "1";
        pairs.emplace_back("spawnflags", fade ? "516" : "4");
        for (const std::string_view key : kFleshpileCopied) {
            if (const std::string_view v = value(key); !v.empty()) {
                pairs.emplace_back(std::string(key), std::string(v));
            }
        }
        pairs.emplace_back("origin", std::string(value("origin")));
        pairs.emplace_back("angles", std::string(value("angles")));
        pairs.emplace_back("made_by", std::to_string(id()));
        fire_output(world, "OnSpawnNPC", id());
        const EntityId child = world.create(std::move(pairs));
        world.spawn(child);
        children_.push_back(child);
        return child;
    }
    // The flesh piles' children alive: Andrei's m_iActiveRunnerCount (one
    // more as a pile makes one, one fewer at its DeathNotice).
    static int fleshpile_runners(World& world) {
        int n = 0;
        for (const EntityId pile : world.find_by_class("npc_maker_fleshpile")) {
            if (auto* m = dynamic_cast<NpcMaker*>(world.entity(pile))) {
                n += m->live(world);
            }
        }
        return n;
    }
    static constexpr int kFleshpileMost = 2;      // 2.0 (0x10452dc4).
    static constexpr float kFleshpileBox = 34.0f; // 0x1049ffac.
    // What a pile's child takes of its keys (the copies in 0x1034c2d0).
    static constexpr std::string_view kFleshpileCopied[] = {"model",
                                                            "npc_perception",
                                                            "vision",
                                                            "hearing",
                                                            "times_talked",
                                                            "default_disposition",
                                                            "default_camera",
                                                            "interesting_place_groups",
                                                            "investigate_mode",
                                                            "investigate_mode_combat",
                                                            "bright_route_penalty",
                                                            "pl_investigate",
                                                            "pl_criminal_flee",
                                                            "pl_criminal_attack",
                                                            "pl_supernatural_flee",
                                                            "pl_supernatural_attack",
                                                            "player_reaction",
                                                            "use_interesting",
                                                            "skin",
                                                            "stattemplate",
                                                            "additionalequipment",
                                                            "squadname"};

    // A child killed (DeathNotice, 0x1034bc90): OnNPCDied, and OnLastNPCDied
    // once no more are to come.
    void child_died(World& world, EntityId child) {
        const auto it = std::find(children_.begin(), children_.end(), child);
        if (it == children_.end()) {
            return;
        }
        children_.erase(it);
        fire_output(world, "OnNPCDied", child);
        if (depleted()) {
            fire_output(world, "OnLastNPCDied", child);
        }
    }

    void save_state(formats::KvNode& out) const override {
        Entity::save_state(out);
        formats::add_value(out, "maker_enabled", enabled_ ? "1" : "0");
        formats::add_number(out, "maker_left", left_);
        formats::add_value(out, "maker_primed", primed_ ? "1" : "0");
        if (base_think_) {
            formats::add_value(out, "maker_base_think", "1");
        }
        std::string ids;
        for (const EntityId child : children_) {
            ids += (ids.empty() ? "" : " ") + std::to_string(child);
        }
        formats::add_value(out, "maker_children", ids);
    }
    void load_state(World& world, const formats::KvNode& in) override {
        Entity::load_state(world, in);
        if (formats::value_of(in, "maker_enabled").empty()) {
            return; // A save from before the maker kept its state.
        }
        enabled_ = formats::value_of(in, "maker_enabled") == "1";
        left_ = static_cast<int>(formats::number_of(in, "maker_left", left_));
        primed_ = formats::value_of(in, "maker_primed") == "1";
        base_think_ = formats::value_of(in, "maker_base_think") == "1";
        children_.clear();
        const std::string ids(formats::value_of(in, "maker_children"));
        for (std::size_t at = 0; at < ids.size();) {
            const std::size_t end = std::min(ids.find(' ', at), ids.size());
            children_.push_back(static_cast<EntityId>(std::strtoul(ids.substr(at, end - at).c_str(), nullptr, 10)));
            at = end + 1;
        }
    }

private:
    static constexpr double kTick = 1.0 / 66.0;

    double frequency() const { return std::max(number("SpawnFrequency", 0.0f), 0.0f); }
    double pause(World& world) const { return std::uniform_real_distribution<double>(1.0, 2.0)(world.sound_rng()); }
    int max_live() const { return static_cast<int>(number("MaxLiveChildren", 0.0f)); }
    // IsDepleted (0x1034b430).
    bool depleted() const { return value("Flag_InfChild") != "1" && left_ <= 0; }
    // The children gone: one removed while it lived gives its place back
    // (DeathNotice's refund); the dead were told of as they died.
    void prune(World& world) {
        for (auto it = children_.begin(); it != children_.end();) {
            const Entity* e = world.entity(*it);
            const Character* c = world.character(*it);
            if (e && !e->removed() && !(c && dead(*c))) {
                ++it;
                continue;
            }
            if (!(c && dead(*c)) && value("Flag_InfChild") != "1") {
                ++left_;
            }
            it = children_.erase(it);
        }
    }
    bool can_make(World& world) {
        const int most = max_live();
        if (most > 0 && static_cast<int>(children_.size()) >= most) {
            return false;
        }
        const formats::Vec3 at = origin();
        const Player* p = world.player();
        if (zombie_ && p) {
            // CNPCMaker_Zombie::CanMakeNPC (0x1034d0a0): the player within
            // its remove_distance, the three distances summed, times 0.9.
            const formats::Vec3 feet = p->feet();
            const float sum = std::abs(feet[0] - at[0]) + std::abs(feet[1] - at[1]) + std::abs(feet[2] - at[2]);
            if (sum * 0.9f > number("remove_distance", 1024.0f)) {
                return false;
            }
        }
        if (world.cutscene_hiding()) {
            return false;
        }
        if (p) {
            const formats::Vec3 eye = p->eye();
            // Flag_NPCClip: not within the player's PVS: the maker's bounds,
            // which for this point entity are its origin (0x101d1a90).
            if (value("Flag_NPCClip") == "1") {
                const formats::BspFile& bsp = world.bsp();
                if (bsp.visibility.clusters > 0 && !bsp.leafs.empty()) {
                    const std::int32_t mine = bsp.leafs[bsp.leaf_at(eye)].cluster;
                    const std::int32_t its = bsp.leafs[bsp.leaf_at(at)].cluster;
                    if (mine >= 0 && its >= 0) {
                        const std::vector<std::uint8_t> bits = bsp.visibility.decompress(mine);
                        if (static_cast<std::size_t>(its >> 3) < bits.size() &&
                            ((bits[static_cast<std::size_t>(its >> 3)] >> (its & 7)) & 1) != 0) {
                            return false;
                        }
                    }
                } else {
                    return false; // No visibility data: all of the map is seen.
                }
            }
            // Flag_ViewCone: not in the player's view cone (FInViewCone's 3D
            // test, 0x103264d0: ahead of the eyes, and within a cone of 0.5
            // from 40 units behind them; no line of sight is asked). (The
            // original's cone factor is 0 until the maker has made one, so
            // its first may appear in view: OpenBL leaves that out.)
            if (value("Flag_ViewCone") == "1") {
                const formats::Vec3 f = p->view_direction();
                const formats::Vec3 t{at[0], at[1], at[2] + 36.0f};
                const float ahead = (t[0] - eye[0]) * f[0] + (t[1] - eye[1]) * f[1] + (t[2] - eye[2]) * f[2];
                if (ahead > 0) {
                    const formats::Vec3 d{t[0] - (eye[0] - f[0] * 40.0f), t[1] - (eye[1] - f[1] * 40.0f),
                                          t[2] - (eye[2] - f[2] * 40.0f)};
                    const float length = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                    if (length > 0 && (d[0] * f[0] + d[1] * f[1] + d[2] * f[2]) / length > 0.5f) {
                        return false;
                    }
                }
            }
            // MinPCDistance (0 in every shipped map).
            if (const int least = static_cast<int>(number("MinPCDistance", 0.0f)); least > 0) {
                const formats::Vec3 feet = p->feet();
                const float d = std::sqrt((feet[0] - at[0]) * (feet[0] - at[0]) + (feet[1] - at[1]) * (feet[1] - at[1]) +
                                          (feet[2] - at[2]) * (feet[2] - at[2]));
                if (static_cast<int>(d) < least) {
                    return false;
                }
            }
        }
        // Nobody on the spot: a flat box 34 units each way at its height,
        // against the player's and the living NPCs' boxes.
        const auto on_spot = [&](const formats::Vec3& feet, float height) {
            return std::abs(feet[0] - at[0]) <= 34.0f + 16.0f && std::abs(feet[1] - at[1]) <= 34.0f + 16.0f &&
                   at[2] >= feet[2] && at[2] <= feet[2] + height;
        };
        if (p && on_spot(p->feet(), p->maxs()[2])) {
            return false;
        }
        for (EntityId other = 0; other < world.entity_count(); ++other) {
            const Entity* e = world.entity(other);
            if (other == id() || !e || e->removed() || e->hidden() || !npc_character_class(e->classname())) {
                continue;
            }
            const Character* c = world.character(other);
            if (c && !dead(*c) && on_spot(e->position(), 72.0f)) {
                return false;
            }
        }
        return true;
    }

    bool zombie_ = false;
    bool fleshpile_ = false;
    bool base_think_ = false; // A flesh pile enabled: the base's think (Enable, 0x1034b490).
    bool enabled_ = true;
    bool primed_ = false; // It has made one: its view cone counts from now on.
    int left_ = 0;        // m_iMaxNumNPCs: how many it may still make.
    std::vector<EntityId> children_; // Those alive.
};

namespace {

// logic_case (15 maps): InValue fires OnCaseNN for the first CaseNN equal to
// the parameter (without case), else OnDefault; PickRandom fires one of the
// sixteen OnCaseNN outputs that have a connection, at random (CLogicCase,
// 0x10134420; with none it warns, as vampire.dll does).
class LogicCase : public Entity {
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

// logic_case_toggle (vampire.dll's CLogicCaseToggle, the tutorial's
// warehouse and lift: 8 in sp_tutorial_1): a logic_case that keeps a current
// case (m_iCurrentCase, "InitialCase", an index: 1 is Case02). InValue
// (0x10134780) makes the case matching the parameter current and fires it,
// else makes none current (-1) and fires OnDefault with it. InValueDelta
// (0x101348a0) steps the current case on by an integer, round the sixteen
// and counting only those set (0x101346e0), then fires it (OnDefault when
// none is current). PickRandom is logic_case's.
class LogicCaseToggle final : public LogicCase {
public:
    LogicCaseToggle(EntityId id, formats::BspEntityPairs kv) : LogicCase(id, std::move(kv)) {
        current_ = static_cast<int>(number("InitialCase"));
    }
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override {
        char key[16];
        if (iequals(name, "InValue")) {
            for (int i = 0; i < 16; ++i) {
                std::snprintf(key, sizeof(key), "Case%02d", i + 1);
                const std::string_view v = value(key);
                if (!v.empty() && iequals(v, parameter)) {
                    current_ = i;
                    std::snprintf(key, sizeof(key), "OnCase%02d", i + 1);
                    fire_output(world, key, activator);
                    return true;
                }
            }
            current_ = -1;
            fire_output(world, "OnDefault", activator, parameter);
            return true;
        }
        if (iequals(name, "InValueDelta")) {
            const int delta = std::atoi(std::string(parameter).c_str());
            if (delta == 0) {
                std::fprintf(stderr, "WARNING: logic_case_toggle (%s) called Input ValueDelta with 0 delta.\n",
                             targetname().c_str());
            }
            step(delta);
            if (current_ >= 0 && current_ < 16) {
                std::snprintf(key, sizeof(key), "OnCase%02d", current_ + 1);
                fire_output(world, key, activator);
            } else {
                fire_output(world, "OnDefault", activator, parameter);
            }
            return true;
        }
        return LogicCase::input(world, name, parameter, activator, caller);
    }
    void save_state(formats::KvNode& out) const override {
        LogicCase::save_state(out);
        formats::add_number(out, "case", current_);
    }
    void load_state(World& world, const formats::KvNode& in) override {
        LogicCase::load_state(world, in);
        current_ = static_cast<int>(formats::number_of(in, "case", current_));
    }
    void restore(World& world, const SavedFields& saved) override {
        LogicCase::restore(world, saved);
        current_ = saved_int(saved, "m_iCurrentCase");
    }

private:
    bool set(int i) const {
        char key[16];
        std::snprintf(key, sizeof(key), "Case%02d", i + 1);
        return !value(key).empty();
    }
    void step(int delta) {
        // (With no case set the original goes round for ever; OpenBL stops.)
        bool any = false;
        for (int i = 0; i < 16; ++i) {
            any = any || set(i);
        }
        if (!any) {
            return;
        }
        while (delta > 0) {
            current_ = current_ + 1 < 0 || current_ + 1 >= 16 ? 0 : current_ + 1;
            delta -= set(current_) ? 1 : 0;
        }
        while (delta < 0) {
            current_ = current_ - 1 < 0 || current_ - 1 >= 16 ? 15 : current_ - 1;
            delta += set(current_) ? 1 : 0;
        }
    }
    int current_ = 0;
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
    // The original's save: m_OutValue's value, m_bHitMax and m_bHitMin.
    void restore(World& world, const SavedFields& saved) override {
        Entity::restore(world, saved);
        if (const auto v = saved_output_value(saved, "m_OutValue")) {
            value_ = *v;
        }
        hit_max_ = saved_int(saved, "m_bHitMax") != 0;
        hit_min_ = saved_int(saved, "m_bHitMin") != 0;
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

// logic_squad_condition (CLogicSquadCondition, la_ventruetower_1b's
// floor_2_vis_check): Test asks whether any member listed in the squad
// "squad_name" has "condition" now (0x10135c10), with the conditions
// logic_npc_condition reads; OnTrue, else OnFalse (0x10135d00). An unknown
// condition ("%s has invalid condition %s!") or squad ("%s was unable to
// find squad: %s") is reported, and is false.
class LogicSquadCondition final : public Entity {
public:
    using Entity::Entity;
    bool input(World& world, std::string_view name, std::string_view, EntityId activator, EntityId) override {
        if (!iequals(name, "Test")) {
            return false;
        }
        fire_output(world, test(world) ? "OnTrue" : "OnFalse", activator);
        return true;
    }

private:
    bool test(World& world) const {
        const std::string_view condition = value("condition");
        const bool see = iequals(condition, "COND_SEE_PLAYER"), hear = iequals(condition, "COND_HEAR_PLAYER");
        if (!see && !hear) {
            std::fprintf(stderr, "%s has invalid condition %s!\n", targetname().c_str(),
                         std::string(condition).c_str());
            return false;
        }
        if (!world.squads().exists(value("squad_name"))) {
            std::fprintf(stderr, "%s was unable to find squad: %s\n", targetname().c_str(),
                         std::string(value("squad_name")).c_str());
            return false;
        }
        for (const EntityId npc : world.squads().listed(value("squad_name"))) {
            if (const Awareness* a = world.perception().awareness(npc)) {
                if (see ? a->sees : a->heard_player_at >= 0 && world.time() - a->heard_player_at < 0.5) {
                    return true;
                }
            }
        }
        return false;
    }
};

} // namespace

EntityId spawn_from_maker(World& world, EntityId maker, bool force) {
    auto* m = dynamic_cast<NpcMaker*>(world.entity(maker));
    return m ? m->make_npc(world, force) : kNoEntity;
}

EntityId summon_from_fleshpile(World& world, const formats::Vec3& from) {
    // FindEntityByClassnameNearest (0x100f7d50): the least distance under
    // 1024 units (3D).
    NpcMaker* nearest = nullptr;
    float best = 1024.0f * 1024.0f;
    for (const EntityId pile : world.find_by_class("npc_maker_fleshpile")) {
        auto* m = dynamic_cast<NpcMaker*>(world.entity(pile));
        if (!m || m->removed()) {
            continue;
        }
        const formats::Vec3 o = m->origin();
        const float d = (o[0] - from[0]) * (o[0] - from[0]) + (o[1] - from[1]) * (o[1] - from[1]) +
                        (o[2] - from[2]) * (o[2] - from[2]);
        if (d < best) {
            best = d;
            nearest = m;
        }
    }
    return nearest ? nearest->make_npc(world, false) : kNoEntity;
}

int fleshpile_runners(World& world) {
    return NpcMaker::fleshpile_runners(world);
}

void maker_child_died(World& world, EntityId child) {
    const Entity* e = world.entity(child);
    if (!e || e->value("made_by").empty()) {
        return;
    }
    if (auto* m = dynamic_cast<NpcMaker*>(world.entity(static_cast<EntityId>(e->number("made_by"))))) {
        m->child_died(world, child);
    }
}

// logic_visibility_test (CLogicVisible; ch_glaze_1's logic_see_ricky,
// sm_medical_1's guard_sees_player): CheckVisibility (0x1020fe70) asks
// whether any of "source_ent" sees any of "target_ent" ("!player": the
// player). The names are looked up once, at the first check (0x1020fad0),
// and it removes itself then if either names nobody. OnCanSeeTarget at the
// first pair that does, else OnNotSeeTarget (+0x474: left out of its
// datadesc's table, added to it by hand at 0x1020f90d).
//
// A pair sees (0x10210250, 0x102102e0) when the source stands within
// "radius" of the target counted along the axes (|dx| + |dy| + |dz|, origin
// to origin), and a sight trace (0x2804091, past the source) from the
// source's eyes meets nothing, or the target, on its way to the target's
// centre, or else to its box's lower or upper corner. When every source
// and target is a character (+0x9c set; the player always counts), the
// source must also have the target in its view cone (FInViewCone, vtable
// 0x5ac) and the target must not be hidden from it by Obfuscate
// (0x10146b20), between the distance and the trace.
//
// OpenBL's: the original first asks that the source stand in the target's
// PVS (0x101d20a0); the clear sight line within the radius stands for it
// here. A player as source (no map has one) has no view cone to ask.
class LogicVisibilityTest final : public Entity {
public:
    using Entity::Entity;
    bool input(World& world, std::string_view name, std::string_view, EntityId activator, EntityId) override {
        if (!iequals(name, "CheckVisibility")) {
            return false;
        }
        look_up(world);
        for (const EntityId target : targets_) {
            for (const EntityId source : sources_) {
                if (alive(world, source) && alive(world, target) && sees(world, source, target)) {
                    fire_output(world, "OnCanSeeTarget", activator);
                    return true;
                }
            }
        }
        fire_output(world, "OnNotSeeTarget", activator);
        return true;
    }

private:
    static constexpr std::int32_t kSight = 0x2804091;

    std::vector<EntityId> named(const World& world, std::string_view name) const {
        if (iequals(name, "!player")) {
            const Player* p = world.player();
            return p ? std::vector<EntityId>{p->id()} : std::vector<EntityId>{};
        }
        return world.find_by_name(name);
    }

    void look_up(World& world) {
        if (looked_up_) {
            return;
        }
        looked_up_ = true;
        sources_ = named(world, value("source_ent"));
        targets_ = named(world, value("target_ent"));
        characters_ = true;
        for (const auto* list : {&sources_, &targets_}) {
            for (const EntityId id : *list) {
                characters_ = characters_ && character(world, id);
            }
        }
        if (sources_.empty() || targets_.empty()) {
            world.remove(id());
        }
    }

    static bool alive(const World& world, EntityId id) {
        const Entity* e = world.entity(id);
        return e && !e->removed();
    }
    static bool character(const World& world, EntityId id) {
        const Player* p = world.player();
        const Entity* e = world.entity(id);
        return (p && id == p->id()) || (e && npc_character_class(e->classname()));
    }
    static const Player* as_player(const World& world, EntityId id) {
        const Player* p = world.player();
        return p && p->id() == id ? p : nullptr;
    }
    static formats::Vec3 origin(const World& world, EntityId id) {
        const Player* p = as_player(world, id);
        return p ? p->feet() : world.entity(id)->position();
    }
    static formats::Vec3 eye(const World& world, EntityId id) {
        if (const Player* p = as_player(world, id)) {
            return p->eye();
        }
        const Entity& e = *world.entity(id);
        return npc_character_class(e.classname()) ? npc_eye(world, e) : e.position();
    }
    static std::pair<formats::Vec3, formats::Vec3> box(const World& world, EntityId id) {
        if (const Player* p = as_player(world, id)) {
            const formats::Vec3 f = p->feet(), lo = p->mins(), hi = p->maxs();
            return {{f[0] + lo[0], f[1] + lo[1], f[2] + lo[2]}, {f[0] + hi[0], f[1] + hi[1], f[2] + hi[2]}};
        }
        if (const auto b = world.entity_box(id)) {
            return *b;
        }
        const formats::Vec3 o = world.entity(id)->position();
        return {o, o};
    }

    bool sees(World& world, EntityId source, EntityId target) const {
        const formats::Vec3 from = origin(world, source), to = origin(world, target);
        const float distance =
            std::abs(to[0] - from[0]) + std::abs(to[1] - from[1]) + std::abs(to[2] - from[2]);
        if (distance > static_cast<float>(number("radius"))) {
            return false;
        }
        const auto [lo, hi] = box(world, target);
        const formats::Vec3 centre{(lo[0] + hi[0]) / 2, (lo[1] + hi[1]) / 2, (lo[2] + hi[2]) / 2};
        if (characters_ && !as_player(world, source)) {
            Perception& senses = world.perception();
            const bool player = as_player(world, target) != nullptr;
            if (player ? !senses.player_in_view_cone(world, source) : !senses.in_view_cone_of(world, source, centre)) {
                return false;
            }
            if (player && senses.obfuscated(world) && !senses.sees_through(world, source)) {
                return false;
            }
        }
        const formats::Vec3 at = eye(world, source);
        const auto reaches = [&](const formats::Vec3& point) {
            const Trace t = world.trace(at, point, {0, 0, 0}, {0, 0, 0}, kSight, source);
            if (t.fraction >= 1.0f) {
                return true;
            }
            for (int i = 0; i < 3; ++i) {
                if (t.end[i] < lo[i] - 1 || t.end[i] > hi[i] + 1) {
                    return false;
                }
            }
            return true; // It met the target itself.
        };
        return reaches(centre) || reaches(lo) || reaches(hi);
    }

    bool looked_up_ = false;
    bool characters_ = false;
    std::vector<EntityId> sources_, targets_;
};

// game_text (CGameText, vampire.dll; sm_warehouse_1's explosion_event_text,
// the lever's "This lever will set off the explosion event", and two
// sm_pawnshop_1 ones nothing sends to): Bloodlines' inputs put its
// "message" in the player's info window (client.dll's CHudInfo) rather than
// Source's HUD text. DisplayWindow (0x1020e4f0) sends the activator, if it
// is the player, the "InfoCtrl" message (1, the text), and, with a
// "holdtime" above 0, queues CloseWindow on itself that much later;
// CloseWindow (0x1020e3c0) sends it (0): the window fades away. Its x, y,
// colours, fades and channel are Source's HUD text's, which DisplayWindow
// does not use. Source's Display (0x1020e3a0, 0x1020e6b0) is still there,
// for mods (no map sends it): the text itself on the screen, by those keys,
// for every player with spawnflag 1, else for the activator.
class GameText final : public Entity {
public:
    using Entity::Entity;
    bool input(World& world, std::string_view name, std::string_view, EntityId activator, EntityId) override {
        if (iequals(name, "Display")) {
            const Player* player = world.player();
            if (player && ((spawnflags() & 1) != 0 || activator == player->id())) {
                world.show_text(id());
            }
            return true;
        }
        const bool display = iequals(name, "DisplayWindow");
        if (!display && !iequals(name, "CloseWindow")) {
            return false;
        }
        const Player* p = world.player();
        if (!p || activator != p->id()) {
            return true;
        }
        if (!display) {
            world.info_window(false);
            return true;
        }
        world.info_window(true, std::string(value("message")));
        if (const double hold = number("holdtime"); hold > 0) {
            world.queue_input("!self", "CloseWindow", {}, hold, activator, id());
        }
        return true;
    }
};

// env_fog_controller (CFogController, vampire.dll 0x10625e58): its inputs
// change the world's own fog, worldspawn's (each looks the world up and
// writes its field, 0x1034e520 on); it has none of its own. No shipped map
// has one; mods' do (Bloodlines Prelude II).
class FogController final : public Entity {
public:
    using Entity::Entity;
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId, EntityId) override {
        const char* key = iequals(name, "SetStartDist")          ? "fogstart"
                          : iequals(name, "SetEndDist")          ? "fogend"
                          : iequals(name, "SetColor")            ? "fogcolor"
                          : iequals(name, "SetColorSecondary")   ? "fogcolor2"
                          : iequals(name, "TurnOn") || iequals(name, "TurnOff") ? "fogenable"
                                                                 : nullptr;
        if (!key) {
            return false;
        }
        const auto ids = world.find_by_class("worldspawn");
        if (Entity* ws = ids.empty() ? nullptr : world.entity(ids.front())) {
            ws->set_value(key, iequals(name, "TurnOn")    ? std::string("1")
                               : iequals(name, "TurnOff") ? std::string("0")
                                                          : std::string(parameter));
        }
        return true;
    }
};

// game_ui (CGameUI, vampire.dll; la_hub_1's pc_control, which opens the
// Nines cinematic's placeholder sign and closes it on attack): Activate
// (0x10118cc0) by the player, unless another player holds it, makes them
// its player, fires PlayerOn and starts its think; Deactivate (0x10118b40)
// by its player fires PlayerOff and XAxis, YAxis, AttackAxis and
// Attack2Axis at 0, and stops it. Its think (0x10118db0), each step while
// it has a player:
// - "FieldOfView" above -1: the player looking away from it (the cosine
//   between the view and the line from the eyes to it under that) deactivates it;
// - any button newly pressed: PressedAny; use with spawnflag 128, or jump
//   with 256: deactivated;
// - newly pressed: PressedMoveLeft, PressedMoveRight, PressedForward,
//   PressedBack, PressedAttack, PressedAttack2, PressedFeed;
// - XAxis (right 1, left -1), YAxis (forward 1, back -1), AttackAxis and
//   Attack2Axis (1 held), each with its value, every step.
// Bloodlines' game_ui does not freeze the player nor hide the weapon:
// Source's spawnflags 32 and 64 (pc_control's 96) are read by no code.
class GameUi final : public Entity {
public:
    GameUi(EntityId id, formats::BspEntityPairs kv) : Entity(id, std::move(kv)) {
        read_outputs({"PlayerOn", "PlayerOff", "PressedAny", "PressedMoveLeft", "PressedMoveRight", "PressedForward",
                      "PressedBack", "PressedAttack", "PressedAttack2", "PressedFeed", "XAxis", "YAxis",
                      "AttackAxis", "Attack2Axis"});
    }
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override {
        if (iequals(name, "Activate")) {
            const Player* p = world.player();
            if ((player_ == kNoEntity || player_ == activator) && p && activator == p->id()) {
                player_ = activator;
                fire_output(world, "PlayerOn", activator);
                set_next_think(world.time());
                frame_ = world.frames() - 1;
            }
            return true;
        }
        if (iequals(name, "Deactivate")) {
            deactivate(world, activator);
            return true;
        }
        return Entity::input(world, name, parameter, activator, caller);
    }
    void think(World& world) override {
        const Player* p = world.player();
        if (player_ == kNoEntity || !p || p->id() != player_) {
            player_ = kNoEntity;
            return;
        }
        // Each step of the world once (its thinks come 1 ms apart, so that a
        // frame of any length is one step).
        set_next_think(world.time() + 0.001);
        if (frame_ == world.frames()) {
            return;
        }
        frame_ = world.frames();
        const float fov = static_cast<float>(number("FieldOfView"));
        if (fov > -1.0f) {
            const formats::Vec3 eye = p->eye(), at = position(), view = p->view_direction();
            formats::Vec3 to{at[0] - eye[0], at[1] - eye[1], at[2] - eye[2]};
            const float len = std::sqrt(to[0] * to[0] + to[1] * to[1] + to[2] * to[2]);
            if (len > 0) {
                to = {to[0] / len, to[1] / len, to[2] / len};
            }
            if (to[0] * view[0] + to[1] * view[1] + to[2] * view[2] < fov) {
                deactivate(world, player_);
                return;
            }
        }
        const std::uint32_t pressed = world.player_buttons_pressed(), held = world.player_buttons_held();
        if (pressed != 0) {
            fire_output(world, "PressedAny", player_);
        }
        if (((pressed & World::kButtonUse) && (spawnflags() & 128)) ||
            ((pressed & World::kButtonJump) && (spawnflags() & 256))) {
            deactivate(world, player_);
            return;
        }
        static constexpr std::pair<std::uint32_t, const char*> kPresses[] = {
            {World::kButtonMoveLeft, "PressedMoveLeft"}, {World::kButtonMoveRight, "PressedMoveRight"},
            {World::kButtonForward, "PressedForward"},   {World::kButtonBack, "PressedBack"},
            {World::kButtonAttack, "PressedAttack"},     {World::kButtonAttack2, "PressedAttack2"},
            {World::kButtonFeed, "PressedFeed"}};
        for (const auto& [bit, output] : kPresses) {
            if (pressed & bit) {
                fire_output(world, output, player_);
            }
        }
        const float x = (held & World::kButtonMoveRight) ? 1.0f : (held & World::kButtonMoveLeft) ? -1.0f : 0.0f;
        const float y = (held & World::kButtonForward) ? 1.0f : (held & World::kButtonBack) ? -1.0f : 0.0f;
        axes(world, player_, x, y, (held & World::kButtonAttack) ? 1.0f : 0.0f,
             (held & World::kButtonAttack2) ? 1.0f : 0.0f);
    }
    void save_state(formats::KvNode& out) const override {
        Entity::save_state(out);
        formats::add_value(out, "player", std::to_string(player_ == kNoEntity ? -1 : static_cast<long long>(player_)));
    }
    void load_state(World& world, const formats::KvNode& in) override {
        Entity::load_state(world, in);
        const long long id = std::atoll(std::string(formats::value_of(in, "player")).c_str());
        player_ = id < 0 || formats::value_of(in, "player").empty() ? kNoEntity : static_cast<EntityId>(id);
        frame_ = world.frames() - 1;
    }

private:
    void deactivate(World& world, EntityId activator) {
        if (player_ == kNoEntity || activator != player_) {
            return;
        }
        fire_output(world, "PlayerOff", activator);
        axes(world, activator, 0, 0, 0, 0);
        player_ = kNoEntity;
        set_next_think(std::nullopt);
    }
    void axes(World& world, EntityId activator, float x, float y, float attack, float attack2) {
        const std::pair<const char*, float> values[] = {
            {"XAxis", x}, {"YAxis", y}, {"AttackAxis", attack}, {"Attack2Axis", attack2}};
        for (const auto& [output, v] : values) {
            char text[32];
            std::snprintf(text, sizeof text, "%g", v);
            fire_output(world, output, activator, text);
        }
    }

    EntityId player_ = kNoEntity;
    std::uint64_t frame_ = 0;
};

void add_logic_classes(EntityClasses& classes) {
    classes["npc_maker"] = make<NpcMaker>();
    classes["npc_maker_zombie"] = make<NpcMaker>();
    classes["npc_maker_fleshpile"] = make<NpcMaker>();
    classes["events_player"] = make<EventsPlayer>();
    classes["hud_timer"] = make<HudTimer>();
    classes["events_world"] = make<EventsWorld>();
    classes["logic_auto"] = make<LogicAuto>();
    classes["logic_relay"] = make<LogicRelay>();
    classes["ai_changetarget"] = make<AiChangeTarget>();
    classes["logic_timer"] = make<LogicTimer>();
    classes["logic_case"] = make<LogicCase>();
    classes["logic_case_toggle"] = make<LogicCaseToggle>();
    classes["math_counter"] = make<MathCounter>();
    classes["logic_pythoncheck"] = make<LogicPythonCheck>();
    classes["logic_npc_condition"] = make<LogicNpcCondition>();
    classes["logic_squad_condition"] = make<LogicSquadCondition>();
    classes["logic_visibility_test"] = make<LogicVisibilityTest>();
    classes["game_text"] = make<GameText>();
    classes["game_ui"] = make<GameUi>();
    classes["env_fog_controller"] = make<FogController>();
    // The frenzy's, for scripts (Frenzy::begin): no body and no AI here.
    classes["npc_vfrenzyshadow"] = make<Entity>();
    classes["light"] = make<SwitchableLight>();
    classes["light_spot"] = make<SwitchableLight>();
}

} // namespace openbl::sim
