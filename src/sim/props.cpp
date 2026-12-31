// Props that do things: switches, buttons, the prop_dynamics maps animate,
// and the ornaments NPCs wear (docs/scripting/props.md). Read from vampire.dll's CPropSwitch
// (vtable 0x104862fc), CPropButton (0x10489724) and CDynamicProp.

#include "classes.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/filters.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/sound.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <utility>

namespace openbl::sim {

namespace {

// Small props used from close by (the use ray passes within this of them).
constexpr float kPropUseRadius = 12.0f;
// A prop_button's: a lift's button is 1.4 units in radius, its panel's
// others (most of them painted on, not there to press) 5 apart. *OpenBL's:*
// the original takes any within 15 degrees of the view. Larger ones (the
// sewer maps, an intercom) are used by their bounds (World::use_target).
constexpr float kButtonUseRadius = 2.5f;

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
    // Entered again by a level change: "reset_state" 1 puts it off, 2 on
    // (0x1020e100; a loaded game keeps it as saved).
    void revisit(World& world, bool level_change) override {
        if (!level_change) {
            return;
        }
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

    // The original's save: m_bActivated and m_bLocked; it stands as it
    // rests (a turn under way is finished).
    void restore(World& world, const SavedFields& saved) override {
        Entity::restore(world, saved);
        active_ = saved_int(saved, "m_bActivated") != 0;
        locked_ = saved_int(saved, "m_bLocked") != 0;
        turning_.reset();
        set_next_think(std::nullopt);
        rest(world);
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
    float use_radius() const override { return kButtonUseRadius; }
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
    // The original's save: m_bLocked, and the skin it shows (m_nSkin; its
    // m_nState stays the map's, as the presses count from it).
    void restore(World& world, const SavedFields& saved) override {
        Entity::restore(world, saved);
        locked_ = saved_int(saved, "m_bLocked") != 0;
        set_skin(world, saved_int(saved, "m_nSkin"));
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
// prop_dynamic (CDynamicProp, over CBreakableProp: its RTTI): an animated
// prop, and a breakable one, as prop_physics is
// (docs/scripting/props.md#breaking): CDynamicProp's Spawn (0x101905e0)
// runs CBreakableProp's first (0x1018f340), and it keeps CBreakableProp's
// OnTakeDamage (0x1018f400), Event_Killed (0x1018f580) and Break
// (0x1018fb90). With "health" it loses blows' and shots' points and
// breaks into its model's gibs; Break and the health inputs work on any.
class PropDynamic : public Entity {
public:
    using Entity::Entity;

    void spawn(World& world) override {
        Entity::spawn(world);
        // CBreakableProp's Spawn: with health it takes damage, without only
        // its events (OnHealthChanged).
        health_ = static_cast<int>(number("health"));
        takes_ = health_ > 0 ? Takes::Yes : Takes::EventsOnly;
    }

    // Swings gather it (its flag 0x20000000, which CBreakableProp's Spawn
    // sets on every one) by the box about its shape. *OpenBL's:* only those
    // with health left, the ones a blow does something to (no map listens
    // to a health-less one's OnHealthChanged).
    bool breakable() const override { return takes_ == Takes::Yes && !removed(); }
    // CBreakableProp::ReceivesImpactDamage (0x1018fe50): m_takedamage 2,
    // with health. Its VPhysicsCollision (0x1018fe80) hands a striker's blow
    // to TakeDamageFromCollision (PhysicsProps::impact_damage).
    bool receives_impact_damage() const override { return takes_ == Takes::Yes && !removed(); }

    // CBreakableProp::OnTakeDamage (0x1018f400): the health lost (whole
    // points, cut short), OnHealthChanged with what is left (0 without
    // health); at 0 it breaks a moment later. (No body to push: its
    // VPhysics object is static.)
    bool take_damage(World& world, const Damage& d) override {
        if (takes_ == Takes::No || removed()) {
            return false;
        }
        const bool takes = takes_ == Takes::Yes;
        if (takes) {
            health_ = static_cast<int>(static_cast<float>(health_) - d.points);
            if (health_ <= 0) {
                killed(world, d.attacker);
            }
        }
        fire_output(world, "OnHealthChanged", d.attacker, std::to_string(health_));
        return takes;
    }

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
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator, EntityId) override {
        // CBreakableProp's (0x1058d340-0x1058d41c): Break at once, whatever
        // its health (la_hospital_1's button breaks its boards so);
        // SetHealth, AddHealth and RemoveHealth fire OnHealthChanged and
        // break it at 0 or less.
        if (iequals(name, "Break")) {
            if (!removed()) {
                takes_ = Takes::No;
                breaking_ = false;
                break_apart(world, activator);
            }
            return true;
        }
        if (iequals(name, "SetHealth") || iequals(name, "AddHealth") || iequals(name, "RemoveHealth")) {
            const int n = std::atoi(std::string(parameter).c_str());
            health_ = iequals(name, "SetHealth") ? n : iequals(name, "AddHealth") ? health_ + n : health_ - n;
            fire_output(world, "OnHealthChanged", activator, std::to_string(health_));
            if (health_ <= 0 && takes_ != Takes::No && !removed()) {
                takes_ = Takes::No;
                break_apart(world, activator);
            }
            return true;
        }
        // FadeOutKill (0x1018f890, 0x1018f9f0), CBreakableProp's too: drawn
        // whole until the delay given is over, then fading out over one to
        // two seconds (RandomFloat(1, 2)), then removed.
        if (iequals(name, "FadeOutKill")) {
            const double seconds = std::uniform_real_distribution<double>(1.0, 2.0)(world.sound_rng());
            fade_ = Fade{world.time() + std::max(std::atof(std::string(parameter).c_str()), 0.0), seconds};
            wait_for_fade();
            return true;
        }
        // SetDebris, CBreakableProp's (0x1018f920): its collision group
        // debris (1) for a number that is not 0, else none (0): the player
        // and NPCs pass through debris.
        if (iequals(name, "SetDebris")) {
            const bool debris = std::atoi(std::string(parameter).c_str()) != 0;
            set_value("debris", debris ? "1" : "0");
            world.physics().set_debris_entity(id(), debris);
            return true;
        }
        if (!iequals(name, "SetAnimation")) {
            return false;
        }
        if (world.sequence_seconds(value("model"), parameter)) {
            start(world, parameter);
        }
        return true;
    }
    float alpha(double time) const override {
        if (!fade_ || time < fade_->start) {
            return 1.0f;
        }
        return std::clamp(1.0f - static_cast<float>((time - fade_->start) / fade_->seconds), 0.0f, 1.0f);
    }
    void think(World& world) override {
        if (fade_ && world.time() >= fade_->start + fade_->seconds) {
            world.remove(id()); // Faded out (CBreakablePropFadeOut, 0x1018fa70).
            return;
        }
        if (std::exchange(breaking_, false)) {
            break_apart(world, breaker_);
        } else if (std::exchange(starting_, false)) {
            start(world, value("LoopSequence"));
        } else if (std::exchange(playing_, false)) {
            fire_output(world, "OnAnimationDone", id());
        }
        wait_for_fade();
    }
    // An original save's sequence (m_nSequence, the model's index; left out
    // for the first) and how far through it (m_flCycle, 0 to 1): what an
    // input set it playing before the save, which the map does not do again
    // (sp_theatre's stakes at sire_post, the Giovanni yard's truck shut).
    // One that ends and had not got there plays on to its end, then
    // OnAnimationDone; none is begun again (no OnAnimationBegun). One the
    // map has it in already is left as it goes.
    void restore(World& world, const SavedFields& saved) override {
        Entity::restore(world, saved);
        const int index = saved_int(saved, "m_nSequence", -1);
        if (index < 0) {
            return;
        }
        const std::string model(value("model"));
        if (const auto it = saved.find("m_ModelName");
            it != saved.end() && formats::normalize_game_path(it->second->as_string()) != formats::normalize_game_path(model)) {
            return; // Another model set by script: not followed.
        }
        const auto label = world.sequence_label(model, index);
        if (!label || (animation() && iequals(animation()->sequence, *label))) {
            return;
        }
        const float seconds = world.sequence_seconds(model, *label).value_or(0.0f);
        const bool loops = world.sequence_loops(model, *label);
        const float cycle = std::clamp(saved_float(saved, "m_flCycle"), 0.0f, 1.0f);
        set_animation(world, Animation{*label, world.time() - static_cast<double>(cycle * seconds), seconds, {}, loops});
        starting_ = false;
        playing_ = !loops && cycle < 1.0f && seconds > 0;
        set_next_think(playing_ ? std::optional(world.time() + played_after(seconds * (1.0f - cycle))) : std::nullopt);
    }
    void save_state(formats::KvNode& out) const override {
        Entity::save_state(out);
        if (playing_) {
            formats::add_value(out, "playing", "1");
        }
        if (starting_) {
            formats::add_value(out, "starting", "1");
        }
        formats::add_number(out, "prop_health", health_);
        formats::add_number(out, "takes_damage", static_cast<int>(takes_));
        if (breaking_) {
            formats::add_number(out, "breaker", breaker_);
        }
        if (fade_) {
            formats::add_number(out, "fade_start", fade_->start);
            formats::add_number(out, "fade_seconds", fade_->seconds);
        }
    }
    void load_state(World& world, const formats::KvNode& in) override {
        Entity::load_state(world, in);
        playing_ = formats::value_of(in, "playing") == "1";
        starting_ = formats::value_of(in, "starting") == "1";
        if (in.find("prop_health")) {
            health_ = static_cast<int>(formats::number_of(in, "prop_health"));
            takes_ = static_cast<Takes>(static_cast<int>(formats::number_of(in, "takes_damage", 1)));
        }
        breaking_ = in.find("breaker") != nullptr;
        breaker_ = breaking_ ? static_cast<EntityId>(formats::number_of(in, "breaker")) : kNoEntity;
        world.physics().set_debris_entity(id(), value("debris") == "1"); // (SetDebris.)
        fade_.reset();
        if (in.find("fade_start")) {
            fade_ = Fade{formats::number_of(in, "fade_start"), formats::number_of(in, "fade_seconds", 1.0)};
        }
    }

private:
    enum class Takes { No = 0, EventsOnly = 1, Yes = 2 }; // m_takedamage.
    struct Fade {
        double start = 0;   // When it begins to fade.
        double seconds = 1; // Over how long.
    };

    // The fade's end is thought of, whatever else the prop waits for.
    void wait_for_fade() {
        if (fade_ && !removed() && (!next_think() || *next_think() > fade_->start + fade_->seconds)) {
            set_next_think(fade_->start + fade_->seconds);
        }
    }

    // Event_Killed (0x1018f580): it takes no more damage, and breaks at its
    // next think, 0.001 s on (CBreakablePropBreakThink).
    void killed(World& world, EntityId breaker) {
        takes_ = Takes::No;
        breaker_ = breaker;
        breaking_ = true;
        set_next_think(world.time() + 0.001);
    }

    // Break (0x1018fb90): OnBreak, its gibs, its explosion (the
    // params_explosion named, set off at its middle), and it is gone.
    void break_apart(World& world, EntityId breaker) {
        fire_output(world, "OnBreak", breaker);
        spawn_prop_gibs(world, *this, breaker);
        if (const std::string_view params = value("explosion_params"); !params.empty()) {
            formats::Vec3 middle = position();
            if (const auto box = world.prop_box(id())) {
                for (int k = 0; k < 3; ++k) {
                    middle[k] = (box->first[k] + box->second[k]) * 0.5f;
                }
            }
            world.explode(params, middle, id());
        }
        world.remove(id());
    }

    void start(World& world, std::string_view sequence) {
        const float seconds = world.sequence_seconds(value("model"), sequence).value_or(0.0f);
        const bool loops = world.sequence_loops(value("model"), sequence);
        set_animation(world, Animation{std::string(sequence), world.time(), seconds, {}, loops});
        fire_output(world, "OnAnimationBegun", kNoEntity);
        starting_ = false;
        playing_ = !loops;
        set_next_think(playing_ ? std::optional(world.time() + played_after(seconds)) : std::nullopt);
        wait_for_fade();
    }

    std::optional<Fade> fade_; // FadeOutKill's.
    bool starting_ = false; // Its LoopSequence is about to start.
    bool playing_ = false;  // A sequence that ends plays: OnAnimationDone at its end.
    int health_ = 0;
    Takes takes_ = Takes::EventsOnly;
    bool breaking_ = false; // Killed: it breaks at its next think.
    EntityId breaker_ = kNoEntity;
};

// prop_destructable (CPropDestructable, vampire.dll vtable 0x10476094,
// datadesc 0x1058dc3c; over CBreakableProp, not CDynamicProp): a prop that
// breaks by stages, one model to the next (docs/scripting/props.md#destructable-props):
// the cemetery's gates, Zhao's crates, the Fu lab's coils and power panels.
// Its models: its own, then dmg_model_1 to dmg_model_7 (m_DmgModels; Spawn
// 0x10193a50 puts the model in the first), the last level the last of those
// given without a gap (Activate 0x10193be0). Killed (Event_Killed
// 0x10194080) short of the last level, it goes to the next (SetLevel
// 0x10193cc0: its gibs as the model it had, OnBreakLevelN, the next model)
// and gets its health back (m_iMaxHealth, kept at Spawn); at the last it
// fires OnBreakLastLevel, then breaks as CBreakableProp does with
// break_on_end, else stays, taking damage still.
class PropDestructable final : public Entity {
public:
    using Entity::Entity;
    static constexpr int kLevels = 8;

    void spawn(World& world) override {
        Entity::spawn(world);
        // CBreakableProp's Spawn (0x1018f340) first: with health it takes damage.
        health_ = static_cast<int>(number("health"));
        max_health_ = health_;
        takes_ = health_ > 0 ? Takes::Yes : Takes::EventsOnly;
        level_ = 0;
        initial_model_ = std::string(value("model"));
    }

    // As a prop_dynamic's: swings gather it while it takes damage, unless
    // only inputs hurt it.
    bool breakable() const override { return takes_ == Takes::Yes && !removed() && number("only_dmg_on_input") == 0; }
    bool receives_impact_damage() const override { return breakable(); }

    // OnTakeDamage (0x10193fb0): nothing with only_dmg_on_input (m_bOnlyDmgOnInput),
    // nor at damage_absorption or less (m_nDamageAbsorbtion), which comes
    // off the rest; then CBreakableProp's (0x1018f400): its damage filter
    // (dmg_filter_name), the health lost (CBaseEntity's, 0x100a0e40, which
    // kills it at 0), then OnHealthChanged with what is left.
    bool take_damage(World& world, const Damage& d) override {
        if (number("only_dmg_on_input") != 0 || takes_ == Takes::No || removed()) {
            return false;
        }
        const float absorbs = static_cast<float>(static_cast<int>(number("damage_absorption")));
        if (!(d.points > absorbs)) {
            return false;
        }
        if (const std::string_view filter = value("dmg_filter_name");
            !filter.empty() && !passes_filter(world, filter, d.attacker)) {
            return true; // Taken, and nothing done.
        }
        if (takes_ == Takes::Yes) {
            health_ = static_cast<int>(static_cast<float>(health_) - (d.points - absorbs));
            if (health_ <= 0) {
                killed(world, d.attacker);
            }
        }
        fire_output(world, "OnHealthChanged", d.attacker, std::to_string(health_));
        return true;
    }

    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override {
        const int n = std::atoi(std::string(parameter).c_str());
        if (iequals(name, "RemoveHealth")) {
            // InputRemoveHealth (0x10193ea0): what passes damage_absorption,
            // whatever only_dmg_on_input says; OnHealthChanged; at 0 or less
            // killed, the activator its attacker.
            const int absorbs = static_cast<int>(number("damage_absorption"));
            if (n > absorbs && !removed()) {
                health_ -= n - absorbs;
                fire_output(world, "OnHealthChanged", activator, std::to_string(health_));
                if (health_ <= 0) {
                    killed(world, activator);
                }
            }
            return true;
        }
        if (iequals(name, "SetToDamageLevel")) {
            // InputSetToDamageLevel (0x10193c30): levels counted from 1.
            // *OpenBL's:* no further than its last model (the original
            // takes up to 8, a level without a model emptying it; no map
            // sends it).
            set_level(world, std::clamp(n - 1, 0, last_level()), activator);
            return true;
        }
        if (iequals(name, "PlayAnimation")) {
            // InputPlayAnimation (0x10194160): the sequence named, if the
            // model has it (no longer a static prop, FL_STATICPROP off).
            if (const auto seconds = world.sequence_seconds(value("model"), parameter)) {
                set_animation(world, Animation{std::string(parameter), world.time(), *seconds, {},
                                               world.sequence_loops(value("model"), parameter)});
            }
            return true;
        }
        // CBreakableProp's: Break at once; SetHealth and AddHealth fire
        // OnHealthChanged and break it at 0 or less.
        if (iequals(name, "Break")) {
            if (!removed()) {
                takes_ = Takes::No;
                breaking_ = false;
                break_apart(world, activator);
            }
            return true;
        }
        if (iequals(name, "SetHealth") || iequals(name, "AddHealth")) {
            health_ = iequals(name, "SetHealth") ? n : health_ + n;
            fire_output(world, "OnHealthChanged", activator, std::to_string(health_));
            if (health_ <= 0 && takes_ != Takes::No && !removed()) {
                takes_ = Takes::No;
                break_apart(world, activator);
            }
            return true;
        }
        return Entity::input(world, name, parameter, activator, caller);
    }

    void think(World& world) override {
        if (std::exchange(breaking_, false)) {
            break_apart(world, breaker_);
        }
    }

    int level() const { return level_; }
    int health() const { return health_; }

    void save_state(formats::KvNode& out) const override {
        Entity::save_state(out);
        formats::add_number(out, "prop_health", health_);
        formats::add_number(out, "max_health", max_health_);
        formats::add_number(out, "takes_damage", static_cast<int>(takes_));
        formats::add_number(out, "damage_level", level_);
        formats::add_value(out, "initial_model", initial_model_);
        if (breaking_) {
            formats::add_number(out, "breaker", breaker_);
        }
    }
    void load_state(World& world, const formats::KvNode& in) override {
        Entity::load_state(world, in);
        if (in.find("prop_health")) {
            health_ = static_cast<int>(formats::number_of(in, "prop_health"));
            max_health_ = static_cast<int>(formats::number_of(in, "max_health", health_));
            takes_ = static_cast<Takes>(static_cast<int>(formats::number_of(in, "takes_damage", 1)));
            level_ = static_cast<int>(formats::number_of(in, "damage_level"));
            initial_model_ = std::string(formats::value_of(in, "initial_model"));
        }
        breaking_ = in.find("breaker") != nullptr;
        breaker_ = breaking_ ? static_cast<EntityId>(formats::number_of(in, "breaker")) : kNoEntity;
        if (level_ > 0) {
            world.reshape_prop_collision(id()); // Its model (a key, restored) is the level's.
        }
    }

private:
    enum class Takes { No = 0, EventsOnly = 1, Yes = 2 }; // m_takedamage.

    // m_DmgModels: its own model first (as Spawn puts it), then the keys.
    std::string model_of(int level) const {
        if (level == 0) {
            return initial_model_.empty() ? std::string(value("model")) : initial_model_;
        }
        return std::string(value("dmg_model_" + std::to_string(level)));
    }
    // Activate (0x10193be0): the last of the models given from the first on.
    int last_level() const {
        int last = 0;
        for (int i = 1; i < kLevels && !model_of(i).empty(); ++i) {
            last = i;
        }
        return last;
    }

    // Event_Killed (0x10194080).
    void killed(World& world, EntityId attacker) {
        if (level_ != last_level()) {
            set_level(world, level_ + 1, attacker);
            health_ = max_health_;
            return;
        }
        fire_output(world, "OnBreakLastLevel", attacker);
        if (number("break_on_end") != 0) {
            // CBreakableProp's (0x1018f580): no more damage, broken at its
            // next think (0.001 s on).
            takes_ = Takes::No;
            breaker_ = attacker;
            breaking_ = true;
            set_next_think(world.time() + 0.001);
        }
        // Else it lives on (m_lifeState 0, m_takedamage 2), its health at
        // or below 0: each blow after kills it again, OnBreakLastLevel and all.
    }

    // SetLevel (0x10193cc0): the gibs of the model it had
    // (PropBreakableCreateAll, moving as it moved), OnBreakLevelN for the
    // level it leaves (the first, OnBreakLevel1), the next model.
    // *OpenBL's:* its collision is the new model's. Not built: physics_level
    // (m_nPhysicsMoveOnLevel), the level from which it would be a physics
    // object that falls; every map gives 9999, so it stays static.
    void set_level(World& world, int level, EntityId activator) {
        if (level == level_ || removed()) {
            return;
        }
        if (initial_model_.empty()) {
            initial_model_ = std::string(value("model"));
        }
        spawn_prop_gibs(world, *this, activator);
        fire_output(world, "OnBreakLevel" + std::to_string(level_ + 1), activator);
        level_ = level;
        if (world.set_model(id(), model_of(level))) {
            world.reshape_prop_collision(id());
        }
    }

    // Break (0x1018fb90): OnBreak, its gibs, and it is gone.
    void break_apart(World& world, EntityId breaker) {
        fire_output(world, "OnBreak", breaker);
        spawn_prop_gibs(world, *this, breaker);
        world.remove(id());
    }

    int health_ = 0, max_health_ = 0, level_ = 0;
    Takes takes_ = Takes::EventsOnly;
    bool breaking_ = false;
    EntityId breaker_ = kNoEntity;
    std::string initial_model_; // Its own model (m_DmgModels[0]).
};

// prop_slashable: a painting cut with a knife (CPropSlashable, datadesc
// 0x1058dba8; Gallery Noir's four, sm_gallery_1). Only a blow from someone
// whose weapon in hand is item_w_knife touches it (OnTakeDamage,
// 0x10193390, GetActiveWeapon); it costs health, and at none it takes
// "damaged_skin" and fires OnSlashed, the attacker its activator. Its
// health is never given back, so every cut after fires again (the level
// script's healer gives the skin back, not the health). Swings reach it as
// they do breakables.
class PropSlashable final : public PropDynamic {
public:
    using PropDynamic::PropDynamic;
    bool breakable() const override { return true; }
    bool take_damage(World& world, const Damage& damage) override {
        const Entity* by = world.entity(damage.attacker);
        // The player's weapon in hand; an NPC's is not known here (*OpenBL's*:
        // no NPC cuts the paintings).
        const auto* player = dynamic_cast<const Player*>(by);
        if (!player || player->active_weapon() != "item_w_knife") {
            return false;
        }
        health_ -= std::lround(damage.points);
        if (health_ > 0) {
            return false;
        }
        set_skin(world, static_cast<std::int32_t>(number("damaged_skin")));
        fire_output(world, "OnSlashed", damage.attacker);
        return true;
    }
    void spawn(World& world) override {
        PropDynamic::spawn(world);
        health_ = static_cast<long>(number("health"));
    }
    void save_state(formats::KvNode& out) const override {
        PropDynamic::save_state(out);
        formats::add_number(out, "slash_health", static_cast<double>(health_));
    }
    void load_state(World& world, const formats::KvNode& in) override {
        PropDynamic::load_state(world, in);
        health_ = static_cast<long>(formats::number_of(in, "slash_health", static_cast<double>(health_)));
    }

private:
    long health_ = 0;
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
    // *OpenBL's:* swings do not gather it (17 of the maps' 28 have health):
    // its box would be the map's spot, not on whoever wears it. Shots meet
    // the wearer, not it. Break and the health inputs still break it.
    bool breakable() const override { return false; }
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

// Takes hold of a body with the physics hand where the player's eyes meet
// it (docs/scripting/physics.md#the-physics-hand).
bool grab_with_hand(World& world, EntityId id, EntityId activator) {
    const Player* player = world.player();
    if (!player || activator != player->id() || !world.physics().has(id)) {
        return false;
    }
    const formats::Vec3 eye = player->eye(), dir = player->view_direction();
    const formats::Vec3 far{eye[0] + dir[0] * 128.0f, eye[1] + dir[1] * 128.0f, eye[2] + dir[2] * 128.0f};
    const Trace t = world.trace_prop(id, eye, far);
    const formats::Vec3 at = t.fraction < 1.0f ? t.end : world.physics().body(id)->x;
    return world.physics().grab(world, id, at);
}

} // namespace

// A prop that moves (docs/scripting/physics.md): its body is the world's
// (World::physics, made with its collision); these are the inputs the maps
// send it. It is also a breakable prop (CBreakableProp, datadesc
// 0x1058d20c): damage pushes it, and one with "health" loses it and breaks
// into the gibs its model's .phy lists (docs/scripting/physics.md#breaking).
// PropBreakableCreateAll (0x10192130): each "break" block of the model's
// .phy a prop_physics of its model, at its offset in this prop's frame,
// turned as this prop is, with the health it gives; moving as this
// prop's body moved at that point, turning as it turned. Its collision
// by "collideable_gibs" (m_CollideableGibs, 2 unless given): 0 debris,
// 1 solid (and spawnflag 2), 2 debris if it fades, else solid. One with
// a fadetime fades out after it (as FadeOutKill).
void spawn_prop_gibs(World& world, const Entity& prop, EntityId breaker, std::string_view stand_in) {
    const vfs::GameFileSystem* files = world.files();
    if (!files) {
        return;
    }
    const PhysicsShape* shape = world.physics_shape(prop.value("model"));
    if ((!shape || shape->breaks.empty()) && !stand_in.empty()) {
        shape = world.physics_shape(stand_in);
    }
    if (!shape || shape->breaks.empty()) {
        return;
    }
    formats::Vec3 angles{};
    std::sscanf(std::string(prop.value("angles")).c_str(), "%f %f %f", &angles[0], &angles[1], &angles[2]);
    Transform pose = angle_pose(prop.origin(), angles);
    if (const auto moved = world.render_transform(prop.id())) {
        pose = moved->after(pose);
    }
    const formats::Vec3 turned = rotation_angles(pose.rotation);
    int collideable = prop.value("collideable_gibs").empty() ? 2 : static_cast<int>(prop.number("collideable_gibs"));
    if (collideable < 0 || collideable > 2) {
        collideable = 2; // "Invalid collision type %d set on : %s"
    }
    PhysicsProps& physics = world.physics();
    const PhysicsProps::Body* body = physics.body(prop.id());
    const PhysicsProps::Vec3 spin = body ? body->w : PhysicsProps::Vec3{};
    for (const formats::PhyBreak& brk : shape->breaks) {
        std::string model = brk.model;
        std::replace(model.begin(), model.end(), '\\', '/');
        // "models/" before it and ".mdl" after, each unless the name has it
        // (0x10191e90): the security cameras' pieces are named with it.
        if (!iequals(std::string_view(model).substr(0, 7), "models/")) {
            model = "models/" + model;
        }
        if (!iequals(std::string_view(model).substr(model.size() - std::min<std::size_t>(model.size(), 4)), ".mdl")) {
            model += ".mdl";
        }
        const formats::Vec3 at = pose.apply(brk.offset);
        char origin_text[96], angles_text[96], health_text[32];
        std::snprintf(origin_text, sizeof origin_text, "%g %g %g", at[0], at[1], at[2]);
        std::snprintf(angles_text, sizeof angles_text, "%g %g %g", turned[0], turned[1], turned[2]);
        std::snprintf(health_text, sizeof health_text, "%d", static_cast<int>(brk.health));
        formats::BspEntityPairs pairs{{"classname", "prop_physics"},
                                      {"model", model},
                                      {"origin", origin_text},
                                      {"angles", angles_text},
                                      {"health", health_text},
                                      {"physdamagescale", std::string(prop.value("physdamagescale"))}};
        // Debris as spawnflag 4 (with an AddFlag2(1) not read); collision
        // type 1 as spawnflag 2.
        const bool debris = collideable == 0 || (collideable == 2 && brk.fade_time > 0);
        if (debris || collideable == 1) {
            pairs.emplace_back("spawnflags", debris ? "4" : "2");
        }
        const EntityId gib = world.create(std::move(pairs));
        world.spawn(gib);
        if (!physics.has(gib)) {
            world.remove(gib); // No hull to stand on.
            continue;
        }
        const formats::Vec3 v = physics.velocity_at(prop.id(), at);
        physics.set_velocity(gib, {v[0], v[1], v[2]}, spin);
        if (brk.fade_time > 0) {
            world.fire_input(gib, "FadeOutKill", std::to_string(brk.fade_time), breaker, prop.id());
        }
    }
}

namespace {

class PhysicsProp final : public Entity {
public:
    PhysicsProp(EntityId id, formats::BspEntityPairs kv) : Entity(id, std::move(kv)) {
        contested_ = classname() == "prop_physics_contested";
    }

    void spawn(World& world) override {
        Entity::spawn(world);
        // CBreakableProp's Spawn (0x1018f340): with health it takes damage,
        // without only its events (pushed, OnHealthChanged).
        health_ = static_cast<int>(number("health"));
        takes_ = health_ > 0 ? Takes::Yes : Takes::EventsOnly;
        // Made while the map runs (a gib): solid, with a body. The map's own
        // get theirs from World::load_prop_collision.
        if (created()) {
            world.add_prop_collision(id());
        }
    }

    // CBreakableProp::OnTakeDamage (0x1018f400), through CBaseEntity's
    // (0x100a0e40): the push, the health lost (whole points, cut short),
    // OnHealthChanged with what is left; at 0 it breaks a moment later.
    bool take_damage(World& world, const Damage& d) override {
        if (takes_ == Takes::No || removed()) {
            return false;
        }
        push(world, d);
        if (takes_ == Takes::Yes) {
            health_ = static_cast<int>(static_cast<float>(health_) - d.points);
            if (health_ <= 0) {
                killed(world, d.attacker);
            }
        }
        fire_output(world, "OnHealthChanged", d.attacker, std::to_string(health_));
        return true;
    }

    // CPhysicsProp (0x10191770): spawnflag 2 (SetCausesImpactDamage) makes
    // it hurt what it strikes; CBreakableProp (0x1018fe50): one with health
    // left is hurt by what strikes it.
    bool causes_impact_damage() const override { return (spawnflags() & 2) != 0; }
    bool receives_impact_damage() const override { return takes_ == Takes::Yes; }

    float alpha(double time) const override {
        if (!fade_ || time < fade_->start) {
            return 1.0f;
        }
        return std::clamp(1.0f - static_cast<float>((time - fade_->start) / fade_->seconds), 0.0f, 1.0f);
    }

    void think(World& world) override {
        if (breaking_) {
            breaking_ = false;
            break_apart(world, breaker_);
        } else if (fade_ && world.time() >= fade_->start + fade_->seconds) {
            world.remove(id()); // Faded out (CBreakablePropFadeOut, 0x1018fa70).
        } else if (fade_ && world.time() >= fade_->start) {
            // Fading, it is debris (the fade's think sets the collision
            // group of one that has none).
            world.physics().set_debris(id(), true);
            set_next_think(fade_->start + fade_->seconds);
        } else if (fade_) {
            set_next_think(fade_->start);
        }
    }

    void save_state(formats::KvNode& out) const override {
        Entity::save_state(out);
        formats::add_number(out, "health", health_);
        formats::add_number(out, "takes_damage", static_cast<int>(takes_));
        if (contested_broken_) {
            formats::add_number(out, "constraint_broken", 1);
        }
        if (breaking_) {
            formats::add_number(out, "breaker", breaker_);
        }
        if (fade_) {
            formats::add_number(out, "fade_start", fade_->start);
            formats::add_number(out, "fade_seconds", fade_->seconds);
        }
    }
    void load_state(World& world, const formats::KvNode& in) override {
        Entity::load_state(world, in);
        if (in.find("health")) {
            health_ = static_cast<int>(formats::number_of(in, "health"));
            takes_ = static_cast<Takes>(static_cast<int>(formats::number_of(in, "takes_damage", 1)));
        }
        contested_broken_ = in.find("constraint_broken") != nullptr;
        breaking_ = in.find("breaker") != nullptr;
        breaker_ = breaking_ ? static_cast<EntityId>(formats::number_of(in, "breaker")) : kNoEntity;
        fade_.reset();
        if (in.find("fade_start")) {
            fade_ = Fade{formats::number_of(in, "fade_start"), formats::number_of(in, "fade_seconds", 1.0)};
        }
    }

    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override {
        PhysicsProps& physics = world.physics();
        // CBreakableProp's inputs (0x1058d340-0x1058d41c): Break at once;
        // SetHealth, AddHealth and RemoveHealth fire OnHealthChanged and
        // break it at 0 or less; FadeOutKill fades it out after the delay
        // given, over one to two seconds, and removes it.
        if (iequals(name, "Break")) {
            takes_ = Takes::No;
            breaking_ = false;
            break_apart(world, activator);
            return true;
        }
        if (iequals(name, "SetHealth") || iequals(name, "AddHealth") || iequals(name, "RemoveHealth")) {
            const int n = std::atoi(std::string(parameter).c_str());
            health_ = iequals(name, "SetHealth") ? n : iequals(name, "AddHealth") ? health_ + n : health_ - n;
            fire_output(world, "OnHealthChanged", activator, std::to_string(health_));
            if (health_ <= 0 && takes_ != Takes::No) {
                takes_ = Takes::No;
                break_apart(world, activator);
            }
            return true;
        }
        if (iequals(name, "FadeOutKill")) {
            fade_out(world, static_cast<float>(std::atof(std::string(parameter).c_str())));
            return true;
        }
        if (iequals(name, "SetDebris")) {
            physics.set_debris(id(), std::atoi(std::string(parameter).c_str()) != 0);
            return true;
        }
        if (iequals(name, "SetCausesImpactDamage")) {
            // 0x10191720: spawnflag 2, what makes it cause impact damage.
            const int flags = spawnflags();
            set_value("spawnflags", std::to_string(std::atoi(std::string(parameter).c_str()) != 0 ? flags | 2 : flags & ~2));
            return true;
        }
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
    // prop_physics_contested (CPhysicsPropContested, vtable 0x1047568c;
    // the rusted handrails of sm_hub_1 and la_abandoned_building_1): held
    // still from its Spawn (0x10192ab0: motion disabled) until used. Its
    // OnUseBegin (vtable 0x9c, 0x10192e60) asks the user's Strength (stat 1
    // of their sheet): under "required_strength", the infobar's
    // Physics_Hand_Object_Too_Heavy and the use ends; at it or over, it is
    // pulled free (pull_free) and the hand takes it as any physics prop's.
    // Until then the HUD shows the hand over it whatever the Strength
    // (vtable 0x8c, 0x10193130: context icon 9; World::use_icon).
    bool can_use() const override { return true; }
    bool use(World& world, EntityId activator) override {
        if (contested_ && !contested_broken_) {
            const Player* p = world.player();
            if (!p || activator != p->id()) {
                return false;
            }
            const Character* c = p->character();
            if ((c ? c->current("Strength") : 0) < static_cast<int>(number("required_strength"))) {
                world.infobar("Physics_Hand_Object_Too_Heavy");
                return true;
            }
            pull_free(world, activator);
        }
        return grab_with_hand(world, id(), activator);
    }

    int health() const { return health_; }

private:
    enum class Takes { No = 0, EventsOnly = 1, Yes = 2 }; // m_takedamage.
    struct Fade {
        double start = 0;  // When it begins to fade.
        double seconds = 1; // Over how long.
    };

    // VPhysicsTakeDamage (0x100a1580): PhysicsProps::push_by_damage.
    void push(World& world, const Damage& d) {
        world.physics().push_by_damage(world, id(), d.points, d.bits, d.from, d.attacker);
    }

    // A contested prop pulled free (0x10192b50): its motion enabled and
    // woken; the puller's view punched by a random angle of up to 6 x
    // required_strength on each axis (CBasePlayer::ViewPunch, the roll
    // dropped: OpenBL's punch has none) and their velocity given 60 x
    // required_strength back from where their body faces (ApplyAbsVelocity-
    // Impulse along -BodyDirection3D; OpenBL takes the body's yaw, level);
    // OnBreakConstraint, with them the activator; its "break_sound".
    void pull_free(World& world, EntityId puller) {
        contested_broken_ = true;
        PhysicsProps& physics = world.physics();
        physics.set_frozen(id(), false);
        physics.wake(id());
        const float strength = static_cast<float>(number("required_strength"));
        if (Player* p = world.player(); p && p->id() == puller) {
            const float most = 6.0f * std::fabs(strength);
            const auto random = [&] {
                return most > 0 ? std::uniform_real_distribution<float>(-most, most)(world.sound_rng()) : 0.0f;
            };
            const float pitch = random(), yaw = random();
            world.request_view_kick(pitch, yaw);
            const float facing = p->body_yaw() * 3.14159265f / 180.0f;
            formats::Vec3 v = p->velocity();
            v[0] -= std::cos(facing) * 60.0f * strength;
            v[1] -= std::sin(facing) * 60.0f * strength;
            p->set_velocity(v);
        }
        fire_output(world, "OnBreakConstraint", puller);
        if (const std::string_view sound = value("break_sound"); !sound.empty()) {
            world.play_sound(id(), std::string(sound));
        }
        world.touch();
    }

    // Event_Killed (0x1018f580): it takes no more damage, and breaks at its
    // next think, 0.001 s on (CBreakablePropBreakThink).
    void killed(World& world, EntityId breaker) {
        takes_ = Takes::No;
        breaker_ = breaker;
        breaking_ = true;
        set_next_think(world.time() + 0.001);
    }

    // Break (0x1018fb90): OnBreak, its gibs, and it is gone.
    void break_apart(World& world, EntityId breaker) {
        fire_output(world, "OnBreak", breaker);
        spawn_gibs(world);
        // Its explosion: the params_explosion named, set off at its middle.
        if (const std::string_view params = value("explosion_params"); !params.empty()) {
            const PhysicsProps::Body* b = world.physics().body(id());
            world.explode(params, b ? formats::Vec3{b->x[0], b->x[1], b->x[2]} : position(), id());
        }
        world.remove(id());
    }

    void spawn_gibs(World& world) { spawn_prop_gibs(world, *this, breaker_); }

    // 0x1018f9f0: drawn whole until `delay` from now, then fading out over
    // one to two seconds (RandomFloat(1, 2)), then removed.
    void fade_out(World& world, float delay) {
        const double seconds = std::uniform_real_distribution<double>(1.0, 2.0)(world.sound_rng());
        fade_ = Fade{world.time() + std::max(delay, 0.0f), seconds};
        if (!breaking_) {
            set_next_think(fade_->start);
        }
    }

    int health_ = 0;
    Takes takes_ = Takes::EventsOnly;
    bool breaking_ = false;
    bool contested_ = false, contested_broken_ = false; // m_bConstraintBroken.
    EntityId breaker_ = kNoEntity;
    std::optional<Fade> fade_;
};

// func_physbox (CPhysBox, over CBaseEntity alone in Bloodlines; datadesc 0x1053cf74): a brush
// that moves as a physics object (docs/scripting/physics.md#func_physbox).
// Its body is made with the props' (World::load_prop_collision). Damage
// only pushes it and fires OnDamaged (its OnTakeDamage, 0x1004e970; the
// maps give none health); Wake wakes it; the physics hand takes it,
// firing OnPhysGunPickup.
class PhysBox final : public Entity {
public:
    using Entity::Entity;

    // 0x1004e8a0: spawnflag 8 makes it hurt what it strikes; it is hurt by nothing.
    bool causes_impact_damage() const override { return (spawnflags() & 8) != 0; }

    bool take_damage(World& world, const Damage& d) override {
        world.physics().push_by_damage(world, id(), d.points, d.bits, d.from, d.attacker);
        if (d.attacker != kNoEntity) {
            fire_output(world, "OnDamaged", d.attacker);
        }
        return true;
    }
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override {
        if (iequals(name, "Wake")) {
            world.physics().wake(id());
            return true;
        }
        return Entity::input(world, name, parameter, activator, caller);
    }
    bool can_use() const override { return true; }
    bool use(World& world, EntityId activator) override {
        if (!grab_with_hand(world, id(), activator)) {
            return false;
        }
        fire_output(world, "OnPhysGunPickup", activator);
        return true;
    }
};

// func_pushable (CPushable, over CBreakable; vampire.dll 0x1010f130 to
// 0x1010f470): a brush that moves as a physics object, with its own "mass"
// (30), "speed_damp" and "rotate_damp" (0.1), which PhysicsProps::add
// reads; the vases of ch_temple_2, each a prop parented to one. It hurts
// nothing it strikes and is hurt by nothing (vt+0x124, +0x128). Only
// spawnflag 128 makes it a breakable as well (no map has one).
// docs/scripting/physics.md#func_pushable
class Pushable final : public Entity {
public:
    using Entity::Entity;

    bool can_use() const override { return true; }
    bool use(World& world, EntityId activator) override { return grab_with_hand(world, id(), activator); }
};

// phys_convert (CPhysConvert, datadesc 0x1053d364): ConvertTarget makes the
// entities "target" names physics objects where they stand (InputConvertTarget,
// 0x100502b0; World::convert_to_physics), debris if "makedebris", and fires
// OnConvert. Not built: "swapmodel" (no map sets it).
class PhysConvert final : public Entity {
public:
    using Entity::Entity;

    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override {
        if (!iequals(name, "ConvertTarget")) {
            return Entity::input(world, name, parameter, activator, caller);
        }
        fire_output(world, "OnConvert", activator);
        for (const EntityId t : world.find(value("target"))) {
            world.convert_to_physics(t, number("makedebris") != 0);
        }
        return true;
    }
};

// phys_ballsocket, phys_constraint and phys_hinge (CPhysConstraint, datadesc
// built at 0x1002a500; docs/scripting/physics.md#constraints): they hold the
// bodies "attach1" and "attach2" name (the world for none) at their origin
// once the map runs (ActivateConstraint, 0x1002b4c0). Spawnflag 1: the two
// pass through each other while it holds; 4: made inactive, holding nothing
// until TurnOn; 8: not made until TurnOn (Source's meanings for 4 and 8).
// "forcelimit" and "torquelimit" are pounds (lbs2kg); broken it fires
// OnBreak and plays "breaksound". Inputs: Break, TurnOn, TurnOff.
class PhysConstraint final : public Entity {
public:
    using Entity::Entity;

    void activate(World& world) override {
        Entity::activate(world);
        if (!(spawnflags() & 8)) {
            make(world, !(spawnflags() & 4));
        }
    }
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override {
        PhysicsProps& physics = world.physics();
        if (iequals(name, "Break") || iequals(name, "ConstraintBroken")) {
            if (!broken_) {
                broken_ = true;
                physics.remove_constraint(id());
                if (const std::string_view sound = value("breaksound"); !sound.empty()) {
                    world.play_sound(id(), std::string(sound));
                }
                fire_output(world, "OnBreak", activator);
            }
        } else if (iequals(name, "TurnOn")) {
            if (!broken_ && !physics.has_constraint(id())) {
                make(world, true);
            } else {
                physics.set_constraint_active(id(), true);
            }
        } else if (iequals(name, "TurnOff")) {
            physics.set_constraint_active(id(), false);
        } else {
            return Entity::input(world, name, parameter, activator, caller);
        }
        return true;
    }
    void save_state(formats::KvNode& out) const override {
        Entity::save_state(out);
        if (broken_) {
            formats::add_value(out, "broken", "1");
        }
    }
    void load_state(World& world, const formats::KvNode& in) override {
        Entity::load_state(world, in);
        broken_ = formats::value_of(in, "broken") == "1";
        if (broken_) {
            world.physics().remove_constraint(id());
        }
    }

private:
    void make(World& world, bool active) {
        PhysicsProps& physics = world.physics();
        // The first entity of each name with a body; a name for something
        // without one (a light, a torch) holds to it as to the world.
        const auto body_named = [&](std::string_view name) {
            if (name.empty()) {
                return PhysicsProps::kWorld;
            }
            for (const EntityId e : world.find_by_name(name)) {
                if (physics.has(e) && !world.entity(e)->removed()) {
                    return e;
                }
            }
            return PhysicsProps::kWorld;
        };
        EntityId a = body_named(value("attach1")), b = body_named(value("attach2"));
        if (a == PhysicsProps::kWorld) {
            std::swap(a, b);
        }
        if (a == PhysicsProps::kWorld) {
            return; // Nothing to hold.
        }
        PhysicsProps::ConstraintSpec spec;
        spec.entity = id();
        spec.kind = classname() == "phys_hinge"      ? PhysicsProps::ConstraintKind::Hinge
                    : classname() == "phys_constraint" ? PhysicsProps::ConstraintKind::Fixed
                                                       : PhysicsProps::ConstraintKind::BallSocket;
        spec.a = a;
        spec.b = b;
        spec.origin = origin();
        if (spec.kind == PhysicsProps::ConstraintKind::Hinge) {
            // "hingeaxis": a second point on the axis.
            formats::Vec3 to{};
            std::sscanf(std::string(value("hingeaxis")).c_str(), "%f %f %f", &to[0], &to[1], &to[2]);
            formats::Vec3 d{to[0] - spec.origin[0], to[1] - spec.origin[1], to[2] - spec.origin[2]};
            const float len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            spec.axis = len > 1e-3f ? formats::Vec3{d[0] / len, d[1] / len, d[2] / len} : formats::Vec3{0, 0, 1};
        }
        // Pounds as kilograms, held against sv_gravity (OpenBL's reading).
        constexpr float kPound = 0.45359237f, kGravity = PhysicsProps::kGravity;
        spec.force_limit = number("forcelimit") * kPound * kGravity;
        spec.torque_limit = number("torquelimit") * kPound * kGravity;
        spec.active = active;
        spec.no_collide = (spawnflags() & 1) != 0;
        physics.add_constraint(spec);
    }

    bool broken_ = false;
};

// env_physimpact (CPhysImpact, datadesc 0x1053d298; InputImpact,
// 0x1004f030; docs/scripting/physics.md#env_physimpact): Impact pushes the
// physics object a line from it meets, along "directionentityname" (to its
// middle; the line as long as to its origin) or towards "target_position"
// (as far as that), against the surface it meets at the point it meets
// it: "magnitude" (less as far along the line as it met it, unless
// spawnflag 1), times the object's mass with spawnflag 4. Spawnflag 2: the
// line goes on far (56,756 units), no falloff; spawnflag 8 (with a
// direction entity): no line, that entity pushed at its middle, back
// along the direction, as the code has it.
// phys_thruster (CPhysThruster over CPhysForce; docs/scripting/physics.md#thrusters):
// a steady push on the physics object "attach1" names, along the thruster's
// angles, at the thruster's place on the object. Activate (ForceOn,
// 0x100278e0) starts it, unless it is on already, and "forcetime" seconds
// later it stops by itself (0: it stays on); Deactivate (ForceOff,
// 0x10027a70) stops it; scale multiplies it, starting it if it is off.
// The push (SetupForces, 0x10027de0) is "force" along the angles, times the
// object's mass with spawnflag 16; spawnflag 2 gives its push on the mass
// centre and 4 its turn about it; with 32 it acts at the object's own
// origin. Spawnflag 1 starts it on.
class PhysThruster final : public Entity {
public:
    using Entity::Entity;

    void activate(World& world) override {
        Entity::activate(world);
        if (spawnflags() & 1) {
            // On from the start: at its first think, once the objects have their bodies.
            starting_ = true;
            set_next_think(world.time());
        }
    }
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override {
        if (iequals(name, "Activate")) {
            force_on(world);
        } else if (iequals(name, "Deactivate")) {
            force_off();
        } else if (iequals(name, "scale")) {
            if (!on_) {
                force_on(world);
            }
            scale_ = static_cast<float>(std::atof(std::string(parameter).c_str()));
        } else {
            return Entity::input(world, name, parameter, activator, caller);
        }
        return true;
    }
    void think(World& world) override {
        if (starting_) {
            starting_ = false;
            force_on(world);
            return;
        }
        if (!on_) {
            return;
        }
        const double now = world.time();
        if (off_at_ >= 0 && now >= off_at_) {
            push(world, static_cast<float>(off_at_ - last_));
            force_off();
            return;
        }
        push(world, static_cast<float>(now - last_));
        last_ = now;
        set_next_think(now + kTick);
    }
    void save_state(formats::KvNode& out) const override {
        Entity::save_state(out);
        if (on_) {
            formats::add_number(out, "on_since", last_);
            formats::add_number(out, "off_at", off_at_);
            formats::add_number(out, "scale", scale_);
            formats::add_number(out, "object", object_);
            char text[128];
            std::snprintf(text, sizeof(text), "%.9g %.9g %.9g %.9g %.9g %.9g", force_[0], force_[1], force_[2], at_[0],
                          at_[1], at_[2]);
            formats::add_value(out, "push", text);
        }
    }
    void load_state(World& world, const formats::KvNode& in) override {
        Entity::load_state(world, in);
        on_ = false;
        if (const std::string_view text = formats::value_of(in, "push"); !text.empty()) {
            on_ = true;
            last_ = formats::number_of(in, "on_since", 0.0);
            off_at_ = formats::number_of(in, "off_at", -1.0);
            scale_ = static_cast<float>(formats::number_of(in, "scale", 1.0));
            object_ = static_cast<EntityId>(formats::number_of(in, "object", kNoEntity));
            std::sscanf(std::string(text).c_str(), "%f %f %f %f %f %f", &force_[0], &force_[1], &force_[2], &at_[0],
                        &at_[1], &at_[2]);
        }
    }
    bool on() const { return on_; }

private:
    using Vec3 = formats::Vec3;
    static Vec3 turned(const PhysicsProps::Quat& q, const Vec3& v) {
        const Vec3 u{q[0], q[1], q[2]};
        const Vec3 t{2 * (u[1] * v[2] - u[2] * v[1]), 2 * (u[2] * v[0] - u[0] * v[2]), 2 * (u[0] * v[1] - u[1] * v[0])};
        return {v[0] + q[3] * t[0] + (u[1] * t[2] - u[2] * t[1]), v[1] + q[3] * t[1] + (u[2] * t[0] - u[0] * t[2]),
                v[2] + q[3] * t[2] + (u[0] * t[1] - u[1] * t[0])};
    }
    void force_on(World& world) {
        if (on_) {
            return;
        }
        const auto found = world.find_by_name(value("attach1"));
        const PhysicsProps::Body* body = found.empty() ? nullptr : world.physics().body(found.front());
        if (!body) {
            return; // (No physics object: ActivateForce makes nothing.)
        }
        object_ = found.front();
        Vec3 angles{};
        std::sscanf(std::string(value("angles")).c_str(), "%f %f %f", &angles[0], &angles[1], &angles[2]);
        const float pitch = angles[0] * 0.017453292f, yaw = angles[1] * 0.017453292f;
        float size = number("force", 0.0f);
        if (spawnflags() & 16) {
            size *= body->mass; // It is an acceleration.
        }
        const Vec3 push{std::cos(pitch) * std::cos(yaw) * size, std::cos(pitch) * std::sin(yaw) * size,
                        -std::sin(pitch) * size};
        // Kept as the object carries them: the thruster turns with it.
        const PhysicsProps::Quat back{-body->q[0], -body->q[1], -body->q[2], body->q[3]};
        force_ = turned(back, push);
        const Vec3 p = position();
        // Spawnflag 32: at the object's own origin (its place less its mass centre's part).
        at_ = spawnflags() & 32 ? Vec3{-body->com[0], -body->com[1], -body->com[2]}
                                : turned(back, {p[0] - body->x[0], p[1] - body->x[1], p[2] - body->x[2]});
        on_ = true;
        scale_ = 1.0f;
        last_ = world.time();
        const float seconds = number("forcetime", 0.0f);
        off_at_ = seconds != 0.0f ? last_ + seconds : -1.0;
        world.physics().set_thrust(object_);
        world.physics().wake(object_);
        set_next_think(last_ + kTick);
    }
    void force_off() {
        on_ = false;
        set_next_think(std::nullopt);
    }
    void push(World& world, float seconds) {
        PhysicsProps& physics = world.physics();
        const PhysicsProps::Body* body = physics.body(object_);
        if (!body || seconds <= 0.0f) {
            return;
        }
        const Vec3 f = turned(body->q, force_);
        const Vec3 impulse{f[0] * scale_ * seconds, f[1] * scale_ * seconds, f[2] * scale_ * seconds};
        const Vec3 arm = turned(body->q, at_);
        const Vec3 middle{body->x[0], body->x[1], body->x[2]};
        const Vec3 point{middle[0] + arm[0], middle[1] + arm[1], middle[2] + arm[2]};
        const bool pushes = (spawnflags() & 2) != 0, turns = (spawnflags() & 4) != 0;
        if (pushes && turns) {
            physics.push(object_, point, impulse);
        } else if (pushes) {
            physics.push(object_, middle, impulse);
        } else if (turns) {
            // The turn alone: the push at its place, and its opposite at the mass centre.
            physics.push(object_, point, impulse);
            physics.push(object_, middle, {-impulse[0], -impulse[1], -impulse[2]});
        }
    }

    static constexpr double kTick = 0.015; // How often it pushes (the original's tick).
    bool on_ = false;
    bool starting_ = false;
    EntityId object_ = kNoEntity;
    Vec3 force_{}, at_{}; // Along the object's axes: the push, and where from its mass centre.
    float scale_ = 1.0f;
    double last_ = 0, off_at_ = -1;
};

class PhysImpact final : public Entity {
public:
    using Entity::Entity;

    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override {
        if (!iequals(name, "Impact")) {
            return Entity::input(world, name, parameter, activator, caller);
        }
        impact(world);
        return true;
    }

private:
    void impact(World& world) {
        PhysicsProps& physics = world.physics();
        const formats::Vec3 at = position();
        const int flags = spawnflags();
        const auto middle = [&](EntityId id) {
            if (const PhysicsProps::Body* b = physics.body(id)) {
                return formats::Vec3{b->x[0], b->x[1], b->x[2]};
            }
            return world.entity(id)->position();
        };
        formats::Vec3 dir{}, to{};
        float distance = 0;
        bool direct = false;
        EntityId towards = kNoEntity;
        if (const std::string_view name = value("directionentityname"); !name.empty()) {
            const auto found = world.find_by_name(name);
            if (found.empty()) {
                return;
            }
            towards = found.front();
            to = middle(towards);
            const formats::Vec3 o = world.entity(towards)->position();
            distance = std::sqrt((o[0] - at[0]) * (o[0] - at[0]) + (o[1] - at[1]) * (o[1] - at[1]) + (o[2] - at[2]) * (o[2] - at[2]));
            direct = (flags & 8) != 0;
        } else {
            std::sscanf(std::string(value("target_position")).c_str(), "%f %f %f", &to[0], &to[1], &to[2]);
            distance = std::sqrt((to[0] - at[0]) * (to[0] - at[0]) + (to[1] - at[1]) * (to[1] - at[1]) + (to[2] - at[2]) * (to[2] - at[2]));
        }
        dir = {to[0] - at[0], to[1] - at[1], to[2] - at[2]};
        const float len = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
        if (len < 1e-4f) {
            return;
        }
        dir = {dir[0] / len, dir[1] / len, dir[2] / len};
        if (flags & 2) {
            distance = 56755.84f;
        }
        EntityId hit = towards;
        formats::Vec3 point = to, push = dir;
        float along = 0;
        if (!direct) {
            const formats::Vec3 end{at[0] + dir[0] * distance, at[1] + dir[1] * distance, at[2] + dir[2] * distance};
            const Trace t = world.trace(at, end, {0, 0, 0}, {0, 0, 0},
                                        contents::Solid | contents::Window | contents::Grate | contents::Moveable |
                                            contents::Monster | contents::Debris,
                                        id());
            if (t.fraction >= 1.0f || t.entity < 0) {
                return;
            }
            hit = static_cast<EntityId>(t.entity);
            point = t.end;
            push = {-t.normal[0], -t.normal[1], -t.normal[2]};
            along = t.fraction;
        } else {
            push = {-dir[0], -dir[1], -dir[2]};
        }
        const PhysicsProps::Body* b = physics.body(hit);
        if (!b) {
            return;
        }
        float damage = number("magnitude");
        if (!(flags & 1) && !(flags & 2) && !direct) {
            damage *= 1.0f - along;
        }
        if (flags & 4) {
            damage *= b->mass;
        }
        physics.push(hit, point, {push[0] * damage, push[1] * damage, push[2] * damage});
    }
};

// func_breakable (CBreakable, vampire.dll 0x1010d3a0; docs/scripting/props.md#func_breakable):
// a brush that breaks. "material" 0 to 9 (glass, wood, metal, flesh, cinder
// block, ceiling tile, computer, unbreakable glass, rocks, none; anything
// else wood: its KeyValue, 0x1010d590); without the key glass, the
// entity's zeroed memory (the constructor does not set m_Material). Damage (OnTakeDamage, 0x1010e100), unless its dmg_filter_name
// refuses the attacker or it is unbreakable glass (7): its points (the
// blow's dice, as the original's CVDmg_t gives them) off its health,
// truncated, OnHealthChanged with what is left; at 0 or less it breaks.
// Spawnflag 1: only Break and the health inputs break it. Break breaks it
// whatever its health; SetHealth, AddHealth and RemoveHealth change it
// (breaking it at 0 or less). Breaking (Die, 0x1010e750): OnBreak (the
// breaker the activator), its params_explosion (explosion_params) set off at
// its middle, and it is gone 0.1 s later. SetDamageable sets m_takedamage
// (1 or 2), which nothing in the original reads; *OpenBL's:* as Source
// means it, 0 takes the blow without loss of health, so the observatory's
// stairs are damageable only while the player is on them, as the map's
// zones intend (docs/scripting/werewolf.md#the-stairs).
// Breaking also throws its material's pieces (te->BreakModel:
// World::BreakModel, thrown by game::BreakShards); its sound (the
// debris/bust files) is not in the game. Touched by the player (its
// BreakTouch, 0x1010d990, set by Spawn unless spawnflag 1): spawnflag 2
// breaks it if the player's speed × 0.01 is at least its health, the player
// taking a quarter of that; spawnflag 4 breaks it PressureDelay seconds
// after the player stands on it, whatever its health.
class FuncBreakable final : public Entity {
public:
    FuncBreakable(EntityId id, formats::BspEntityPairs kv) : Entity(id, std::move(kv)) {
        const int material = static_cast<int>(number("material", 0.0f));
        material_ = material >= 0 && material <= 9 ? material : 1;
        health_ = static_cast<int>(number("health", 0.0f));
    }
    void spawn(World& world) override {
        Entity::spawn(world);
        // SetTouch(BreakTouch), none with spawnflag 1 (Spawn, 0x1010d7bc).
        touchable_ = !(spawnflags() & 1);
    }
    bool breakable() const override { return !broken_ && material_ != 7 && !(spawnflags() & 1); }
    bool receives_impact_damage() const override { return !broken_ && material_ != 7; }
    bool take_damage(World& world, const Damage& d) override {
        if (broken_ || (spawnflags() & 1)) {
            return false;
        }
        if (const std::string_view filter = value("dmg_filter_name");
            !filter.empty() && !passes_filter(world, filter, d.attacker)) {
            return true; // Taken, and nothing done.
        }
        if (material_ == 7 || !damageable_) {
            return true;
        }
        health_ -= static_cast<int>(d.points);
        fire_output(world, "OnHealthChanged", d.attacker, std::to_string(health_));
        if (health_ <= 0) {
            // For its pieces: flung along the blow at 500, by a blast at
            // 3000 from where it went off (func_breakable_surf's).
            const formats::Vec3 at = d.line ? (*d.line)[1] : middle(world);
            const formats::Vec3 from = d.line ? (*d.line)[0] : d.from;
            formats::Vec3 way{at[0] - from[0], at[1] - from[1], at[2] - from[2]};
            const float length = std::sqrt(way[0] * way[0] + way[1] * way[1] + way[2] * way[2]);
            const float speed = length > 1e-3f ? ((d.bits & damage_bits::Blast) ? 3000.0f : 500.0f) / length : 0.0f;
            struck_ = at;
            force_ = {way[0] * speed, way[1] * speed, way[2] * speed};
            break_apart(world, d.attacker);
        }
        return true;
    }
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override {
        const int amount = std::atoi(std::string(parameter).c_str());
        if (iequals(name, "Break")) {
            break_apart(world, activator);
        } else if (iequals(name, "SetHealth") || iequals(name, "AddHealth") || iequals(name, "RemoveHealth")) {
            health_ = iequals(name, "SetHealth") ? amount : iequals(name, "AddHealth") ? health_ + amount : health_ - amount;
            if (health_ <= 0) {
                break_apart(world, activator);
            }
        } else if (iequals(name, "SetDamageable")) {
            damageable_ = amount != 0;
        } else {
            return Entity::input(world, name, parameter, activator, caller);
        }
        return true;
    }
    void think(World& world) override {
        if (broken_) {
            world.remove(id());
            return;
        }
        if (break_at_ >= 0 && world.time() >= break_at_) {
            // Stood on: Die, its think (0x1010daea).
            break_at_ = -1;
            break_apart(world, breaker_);
        } else if (break_at_ >= 0) {
            set_next_think(break_at_);
        }
    }
    void save_state(formats::KvNode& out) const override {
        Entity::save_state(out);
        formats::add_number(out, "health", health_);
        formats::add_value(out, "broken", broken_ ? "1" : "0");
        formats::add_value(out, "damageable", damageable_ ? "1" : "0");
        formats::add_value(out, "touchable", touchable_ ? "1" : "0");
        if (break_at_ >= 0) {
            formats::add_number(out, "break_at", break_at_);
            formats::add_number(out, "breaker", breaker_);
        }
    }
    void load_state(World& world, const formats::KvNode& in) override {
        Entity::load_state(world, in);
        health_ = static_cast<int>(formats::number_of(in, "health", health_));
        broken_ = formats::value_of(in, "broken") == "1";
        damageable_ = formats::value_of(in, "damageable") != "0";
        if (const std::string_view touch = formats::value_of(in, "touchable"); !touch.empty()) {
            touchable_ = touch == "1";
        }
        break_at_ = formats::number_of(in, "break_at", -1.0);
        breaker_ = static_cast<EntityId>(formats::number_of(in, "breaker", static_cast<double>(kNoEntity)));
        if (broken_) {
            world.remove(id());
        } else if (break_at_ >= 0) {
            set_next_think(break_at_);
        }
    }
    // BreakTouch (0x1010d990), for the player alone: its +0xa8, tested
    // first, is set only by CBasePlayer's constructor, to itself.
    void player_touch(World& world, EntityId by, const formats::Vec3& velocity) override {
        Player* player = world.player();
        if (!touchable_ || broken_ || material_ == 7 || !player || player->id() != by) {
            return;
        }
        if (spawnflags() & 2) {
            // Run into: its speed (m_vecVelocity, as it struck) × 0.01 at
            // least its health.
            const float points =
                std::sqrt(velocity[0] * velocity[0] + velocity[1] * velocity[1] + velocity[2] * velocity[2]) * 0.01f;
            if (points >= static_cast<float>(health_)) {
                touchable_ = false; // SetTouch(NULL).
                // OnTakeDamage, a crush, called straight: no filter.
                health_ -= static_cast<int>(points);
                fire_output(world, "OnHealthChanged", by, std::to_string(health_));
                if (health_ <= 0) {
                    break_apart(world, by);
                }
                // A quarter of it on the player, a slash (0x1010da64).
                player->hurt(world, points * 0.25f, damage_bits::Slash, by);
            }
        }
        // Stood on: the player's feet no lower than 2 under its top (its
        // box's). Die PressureDelay seconds on, the player its breaker; no
        // more touches.
        if ((spawnflags() & 4) && !broken_) {
            const auto box = bounds(world);
            if (box && player->feet()[2] >= box->second[2] - 2.0f) {
                touchable_ = false;
                breaker_ = by;
                break_at_ = world.time() + std::max(0.0f, number("PressureDelay"));
                set_next_think(break_at_);
            }
        }
    }
    bool broken() const { return broken_; }

private:
    void break_apart(World& world, EntityId breaker) {
        if (broken_ || material_ == 7) {
            return;
        }
        broken_ = true;
        touchable_ = false;
        break_at_ = -1;
        // Not solid from here on (AddSolidFlags(4), 0x1010ec25), though gone
        // only 0.1 s later: ch_temple_2's spikes shoot out through their
        // panel in the frame it breaks.
        world.set_brush_solid(id(), false);
        throw_pieces(world);
        fire_output(world, "OnBreak", breaker);
        if (const std::string_view params = value("explosion_params"); !params.empty()) {
            world.explode(params, middle(world), id());
        }
        set_next_think(world.time() + 0.1);
        world.touch();
    }
    // Die's te->BreakModel (0x1010eb03 to 0x1010eb8e), unless its material
    // is none (9): from its middle (WorldSpaceCenter) over its box
    // (WorldAlignSize), the count left to the client (0), scattered by 100,
    // living 2.5 s. The model is "gibmodel" (m_iszGibModel), else its
    // material's (Precache, 0x1010d8c0); the flags its material's break
    // type (Die's switch). Its velocity is a vector Die never sets (Troika
    // cut m_Explosion's directed throw and kept the variable): *OpenBL's:*
    // none, so the pieces have only the client's scatter.
    void throw_pieces(World& world) const {
        if (material_ == 9) {
            return;
        }
        static constexpr const char* kModels[9] = {
            "models/gibs/glass_shard.mdl", "models/gibs/woodgibs.mdl",   "models/gibs/metalgibs.mdl",
            "models/gibs/fleshgibs.mdl",   "models/gibs/concgibs.mdl",   "models/gibs/ceilinggibs.mdl",
            "models/computergibs.mdl",     "models/gibs/glass_shard.mdl", "models/gibs/rockgibs.mdl"};
        // Glass 1, wood 8, metal and computer 2, flesh 4, cinder block and
        // rocks 0x40 (concrete), ceiling tile and unbreakable glass none.
        static constexpr int kFlags[9] = {1, 8, 2, 4, 0x40, 0, 2, 0, 0x40};
        World::BreakModel b;
        b.origin = middle(world);
        if (const auto box = bounds(world)) {
            for (int k = 0; k < 3; ++k) {
                b.size[k] = box->second[k] - box->first[k];
            }
        }
        const std::string_view gib = value("gibmodel");
        b.model = gib.empty() ? kModels[material_] : std::string(gib);
        b.flags = kFlags[material_];
        b.source = id();
        b.struck = struck_;
        b.force = force_;
        world.note_break_model(std::move(b));
    }
    formats::Vec3 middle(const World& world) const {
        if (const auto box = bounds(world)) {
            return {(box->first[0] + box->second[0]) * 0.5f, (box->first[1] + box->second[1]) * 0.5f,
                    (box->first[2] + box->second[2]) * 0.5f};
        }
        return position();
    }
    // Its brush model's bounds where it stands.
    std::optional<std::pair<formats::Vec3, formats::Vec3>> bounds(const World& world) const {
        const std::string_view model = value("model");
        if (model.size() > 1 && model[0] == '*') {
            const auto index = static_cast<std::size_t>(std::strtoul(std::string(model.substr(1)).c_str(), nullptr, 10));
            if (index < world.bsp().models.size()) {
                const auto& m = world.bsp().models[index];
                const formats::Vec3 at = position();
                return std::pair{formats::Vec3{m.mins[0] + at[0], m.mins[1] + at[1], m.mins[2] + at[2]},
                                 formats::Vec3{m.maxs[0] + at[0], m.maxs[1] + at[1], m.maxs[2] + at[2]}};
            }
        }
        return std::nullopt;
    }
    int material_ = 1;
    int health_ = 0;
    bool broken_ = false;
    bool damageable_ = true; // SetDamageable (OpenBL's reading; above).
    bool touchable_ = false; // Its BreakTouch set.
    std::optional<formats::Vec3> struck_; // The blow that broke it (World::BreakModel).
    formats::Vec3 force_{};
    double break_at_ = -1;   // Stood on: when it breaks.
    EntityId breaker_ = kNoEntity;
};

// point_explosion (CPointExplosion, 0x10104650): Explode sets off the
// params_explosion "explosion_params" names where it stands (World::explode);
// with spawnflag 1 it is then removed.
class PointExplosion final : public Entity {
public:
    using Entity::Entity;

    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override {
        if (!iequals(name, "Explode")) {
            return Entity::input(world, name, parameter, activator, caller);
        }
        world.explode(value("explosion_params"), position(), id());
        if (spawnflags() & 1) {
            world.remove(id());
        }
        return true;
    }
};

// env_physexplosion (CPhysExplosion, datadesc 0x1053d174): Explode
// (0x1004ec60) gathers the entities "targetentityname" names, else those
// whose box meets a sphere of "radius" about it (the magnitude times 2.5
// when 0; FindEntityInSphere, 0x100f79b0) (0x1004ebb0). Of those it hurts
// what takes damage and is MOVETYPE_VPHYSICS or has a physics object, the
// player aside (World::phys_blast_target): "magnitude" less 0.4 for each
// unit from it to the thing's body target (BodyTarget, noisy), not below
// 0, skipping those beyond "radius" when there is one. The damage is
// plain, a blast's (DMG_BLAST), from the explosion's place: physics
// objects are pushed, breakables lose it, NPCs take its points unsoaked.
class PhysExplosion final : public Entity {
public:
    using Entity::Entity;

    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override {
        if (!iequals(name, "Explode")) {
            return Entity::input(world, name, parameter, activator, caller);
        }
        explode(world);
        return true;
    }

    void explode(World& world) {
        const float magnitude = number("magnitude"), radius = number("radius");
        const float reach = radius > 0 ? radius : magnitude * 2.5f;
        const formats::Vec3 at = position();
        const std::string_view target = value("targetentityname");
        std::vector<EntityId> found;
        if (!target.empty()) {
            found = world.find_by_name(target);
        } else {
            for (EntityId i = 0; i < world.entity_count(); ++i) {
                if (const auto t = world.phys_blast_target(i); t && meets(t->lo, t->hi, at, reach)) {
                    found.push_back(i);
                }
            }
        }
        for (const EntityId i : found) {
            // (Hidden ones too: the original's damage reaches them, and the
            // push, its line meeting nothing, comes at their middle.)
            const auto t = world.phys_blast_target(i);
            if (!t) {
                continue;
            }
            float d = 0;
            for (int k = 0; k < 3; ++k) {
                d += (t->target[k] - at[k]) * (t->target[k] - at[k]);
            }
            d = std::sqrt(d);
            if (radius > 0 && d > radius) {
                continue;
            }
            const float points = std::max(0.0f, magnitude - d * 0.4f);
            if (t->npc) {
                // What a map sets off so in the werewolf's is what it smashes
                // itself (doors, walls, skylights), and the original's takes
                // no damage at all: OpenBL's, which can be killed, takes none
                // of its own (docs/scripting/werewolf.md#it-can-be-killed).
                if (const Entity* npc = world.entity(i); npc && werewolf_class(npc->classname())) {
                    continue;
                }
                world.hurt_npc(i, points, damage_bits::Blast, id(), {false, false, std::nullopt, at});
            } else {
                world.damage(i, {points, damage_bits::Blast, at, id()});
            }
        }
    }

private:
    // IsBoxIntersectingSphere: the box's nearest point within `r` of `at`.
    static bool meets(const formats::Vec3& lo, const formats::Vec3& hi, const formats::Vec3& at, float r) {
        float sum = 0;
        for (int k = 0; k < 3; ++k) {
            const float out = std::clamp(at[k], lo[k], hi[k]) - at[k];
            sum += out * out;
        }
        return sum <= r * r;
    }
};

} // namespace

namespace {

// prop_base as CBaseCombatCharacter::SpawnStaticCorpse (0x1032be80) makes
// it: a character's body held as its last sequence left it, not solid
// (a zombie's played death; docs/scripting/zombies.md#death). Keys: its
// model, origin, angles and skin, and corpse_sequence.
class StaticCorpse final : public Entity {
public:
    using Entity::Entity;
    void activate(World& world) override {
        Entity::activate(world);
        const std::string sequence(value("corpse_sequence"));
        if (sequence.empty() || animation()) {
            return;
        }
        const float seconds = world.sequence_seconds(value("model"), sequence).value_or(0.0f);
        set_animation(world, Animation{sequence, world.time() - seconds - 1.0, seconds, {}, false});
    }
};

} // namespace

namespace {

// prop_haunted (vampire.dll's CPropHaunted, datadesc built at 0x102130a0;
// docs/scripting/physics.md#haunted-props): the Ocean House's ghost throws
// it. A physics prop held still (its Spawn, 0x10213ae0, makes its body with
// motion disabled) until flung. Inputs: ShakeAndFling shakes it (its "spin"
// sequence, looping; "shake_sound", "shake_particle") for min_shake to
// max_shake seconds (0x10214780), then flings it (HauntedThink, 0x102143e0);
// StartShaking shakes it until told otherwise; StopShaking stops (the
// sequence back to "idle", the shake sound fading over stop_shake_fadeout
// seconds, 0x10214480) and never flings; FlingNow stops and flings at once.
// The fling (0x10214a20): the body's motion on, sent from its middle towards
// the player's (target_player) or "fling_dest" at "velocity", turning at a
// random -180 to 180 degrees a second about each axis times spin_yaw_scale,
// spin_pitch_scale and spin_roll_scale; OnFling (the player its activator),
// "fling_sound", "fling_particle" for 10 s where it was flung from. Flying
// faster than haunted_break_speed (150; FlyingThink, 0x10214300, a tenth of
// a second apart) it hurts what it strikes by "damage" (DMG_CRUSH,
// 0x10213ef0), and first breaks against it (Break, vtable 0x428): one with
// "health" left (0x10214010) stops thinking and its shake sound, plays
// "break_sound", and breaks as a breakable prop does (OnBreak, its gibs).
class PropHaunted final : public Entity {
public:
    using Entity::Entity;

    static constexpr float kBreakSpeed = 150.0f; // haunted_break_speed.

    void activate(World& world) override {
        Entity::activate(world);
        rng_.seed(20031116u + id());
    }
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override {
        if (iequals(name, "ShakeAndFling")) {
            begin_shake(world);
        } else if (iequals(name, "StartShaking")) {
            begin_shake(world);
            fling_at_.reset();
        } else if (iequals(name, "StopShaking")) {
            end_shake(world);
            fling_at_.reset();
        } else if (iequals(name, "FlingNow")) {
            end_shake(world);
            fling(world);
        } else if (iequals(name, "Break")) {
            // CBreakableProp's input (0x1018f720) calls the class's Break,
            // here its own (0x10214010): nothing without health.
            request_break(world, activator);
        } else {
            return Entity::input(world, name, parameter, activator, caller);
        }
        return true;
    }
    void think(World& world) override {
        const double now = world.time();
        if (breaking_) {
            break_apart(world);
            return;
        }
        if (shaking_ && fling_at_ && now >= *fling_at_) {
            end_shake(world);
            fling(world);
        }
        if (shake_sound_ && shake_stop_at_ >= 0) {
            // The fade-out (0x10214480): from full volume to none over
            // stop_shake_fadeout seconds, then stopped.
            const double fade = std::max(static_cast<double>(number("stop_shake_fadeout")), 0.0);
            if (now >= shake_stop_at_ + fade) {
                world.stop_sound(*shake_sound_);
                shake_sound_.reset();
                shake_stop_at_ = -1;
            } else {
                world.set_sound_volume(*shake_sound_, static_cast<float>(1.0 - (now - shake_stop_at_) / fade));
            }
        }
        if (flying_) {
            const PhysicsProps::Body* body = world.physics().body(id());
            const float speed = body ? std::sqrt(body->v[0] * body->v[0] + body->v[1] * body->v[1] + body->v[2] * body->v[2])
                                     : 0.0f;
            if (speed <= kBreakSpeed) {
                flying_ = false;
            }
        }
        if (shaking_ || flying_ || shake_sound_) {
            set_next_think(now + 0.1);
        }
    }
    void struck_character(World& world, EntityId victim) override {
        if (!flying_ || !struck_.insert(victim).second) {
            return; // *OpenBL's:* once a flight each.
        }
        const auto points = static_cast<float>(number("damage"));
        if (Player* player = world.player(); player && player->id() == victim) {
            player->hurt(world, points, 1 /* DMG_CRUSH */, id());
        } else {
            world.hurt_npc(victim, points, 1, id());
        }
        request_break(world, victim);
    }
    // VPhysicsCollision while it can hurt: it breaks against what it struck.
    // (It hurts itself by "damage" too, which breaks nothing more: its Break
    // asks for health left.) *OpenBL's:* a contact closing slower than
    // 50 units a second is a resting one, not a collision.
    void struck(World& world, EntityId other, float speed) override {
        if (flying_ && speed >= 50.0f) {
            request_break(world, other);
        }
    }
    void save_state(formats::KvNode& out) const override {
        Entity::save_state(out);
        if (fling_at_) {
            formats::add_number(out, "fling_at", *fling_at_);
        }
        formats::add_number(out, "shaking", shaking_ ? 1 : 0);
        formats::add_number(out, "flying", flying_ ? 1 : 0);
    }
    void load_state(World& world, const formats::KvNode& in) override {
        Entity::load_state(world, in);
        fling_at_.reset();
        if (in.find("fling_at")) {
            fling_at_ = formats::number_of(in, "fling_at");
        }
        shaking_ = formats::number_of(in, "shaking", 0) != 0;
        flying_ = formats::number_of(in, "flying", 0) != 0;
        if (shaking_ || flying_) {
            set_next_think(world.time());
        }
        shake_fx_.reset();
        if (shaking_ && !value("shake_particle").empty()) {
            shake_fx_ = world.attach_particle(id(), std::string(value("shake_particle")));
        }
    }

private:
    float random(float lo, float hi) { return std::uniform_real_distribution<float>(lo, hi)(rng_); }
    // A particle effect set where its body is now, for `seconds`.
    void particle(World& world, std::string_view definition, float seconds) {
        if (definition.empty()) {
            return;
        }
        World::ExplosionEffect fx;
        const PhysicsProps::Body* body = world.physics().body(id());
        fx.origin = body ? body->x : position();
        fx.particle = std::string(definition);
        fx.particle_seconds = seconds;
        world.request_explosion_effect(std::move(fx));
    }
    void begin_shake(World& world) {
        const float lo = static_cast<float>(number("min_shake")), hi = static_cast<float>(number("max_shake"));
        fling_at_ = world.time() + (hi > lo ? random(lo, hi) : lo);
        if (!shaking_) {
            shaking_ = true;
            if (const auto seconds = world.sequence_seconds(value("model"), "spin")) {
                set_animation(world, Animation{"spin", world.time(), *seconds, {}, true});
            }
            if (const std::string_view sound = value("shake_sound"); !sound.empty()) {
                if (shake_sound_) {
                    world.stop_sound(*shake_sound_);
                }
                shake_sound_ = world.play_sound(id(), std::string(sound));
                shake_stop_at_ = -1;
            }
            // Its particle, following it (0x10014c5e: parented, MOVETYPE_FOLLOW).
            if (const std::string_view fx = value("shake_particle"); !fx.empty()) {
                shake_fx_ = world.attach_particle(id(), std::string(fx));
            }
        }
        set_next_think(world.time() + 0.1);
    }
    void end_shake(World& world) {
        if (!shaking_) {
            return;
        }
        shaking_ = false;
        set_animation(world, Animation{"idle", world.time(), 0.0f, {}, false});
        shake_stop_at_ = world.time(); // m_flStopShakeTime: its sound fades from now.
        stop_shake_particle(world);
        set_next_think(world.time() + 0.1);
    }
    void fling(World& world) {
        PhysicsProps& physics = world.physics();
        const PhysicsProps::Body* body = physics.body(id());
        if (!body) {
            return; // No body (0x10214a46: nothing without one).
        }
        const formats::Vec3 from = body->x;
        formats::Vec3 to{};
        const Player* player = world.player();
        if (number("target_player") != 0 && player) {
            const formats::Vec3 f = player->feet();
            to = {f[0] + (player->mins()[0] + player->maxs()[0]) * 0.5f, f[1] + (player->mins()[1] + player->maxs()[1]) * 0.5f,
                  f[2] + (player->mins()[2] + player->maxs()[2]) * 0.5f};
        } else {
            std::sscanf(std::string(value("fling_dest")).c_str(), "%f %f %f", &to[0], &to[1], &to[2]);
        }
        formats::Vec3 d{to[0] - from[0], to[1] - from[1], to[2] - from[2]};
        const float length = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        const float speed = static_cast<float>(number("velocity"));
        if (length > 1e-3f) {
            d = {d[0] / length * speed, d[1] / length * speed, d[2] / length * speed};
        } else {
            d = {0, 0, 0};
        }
        // Its turning: Source's angular impulse (pitch, yaw, roll) as degrees
        // a second about the y, z and x axes.
        constexpr float kRadians = 0.017453292519943295f;
        const float pitch = random(-180.0f, 180.0f) * static_cast<float>(number("spin_pitch_scale"));
        const float yaw = random(-180.0f, 180.0f) * static_cast<float>(number("spin_yaw_scale"));
        const float roll = random(-180.0f, 180.0f) * static_cast<float>(number("spin_roll_scale"));
        set_animation(world, Animation{"idle", world.time(), 0.0f, {}, false});
        physics.set_frozen(id(), false);
        physics.set_velocity(id(), {d[0], d[1], d[2]}, {roll * kRadians, pitch * kRadians, yaw * kRadians});
        fling_at_.reset();
        flying_ = true;
        struck_.clear();
        fire_output(world, "OnFling", player ? player->id() : kNoEntity);
        if (shake_sound_) {
            world.stop_sound(*shake_sound_);
            shake_sound_.reset();
            shake_stop_at_ = -1;
        }
        if (const std::string_view sound = value("fling_sound"); !sound.empty()) {
            world.play_sound(id(), std::string(sound));
        }
        particle(world, value("fling_particle"), 10.0f);
        set_next_think(world.time() + 0.1);
    }

    // Its shake particle turned off (vfunc 0x3c8, TurnOff), removed 5 s on
    // (0x1000c93c): what it gave off finishes.
    void stop_shake_particle(World& world) {
        if (shake_fx_) {
            world.detach_particle(*shake_fx_, 5.0f);
            shake_fx_.reset();
        }
    }
    void request_break(World& world, EntityId breaker) {
        if (breaking_ || number("health") <= 0) {
            return; // 0x10214010: nothing without health.
        }
        breaking_ = true;
        breaker_ = breaker;
        set_next_think(world.time()); // *OpenBL's:* at its think, out of the physics step.
    }
    // 0x10214010, then CBreakableProp's Break (0x1018fb90): OnBreak, its
    // gibs, its explosion; gone, its particle let finish (UpdateOnRemove,
    // 0x10213b70).
    void break_apart(World& world) {
        breaking_ = shaking_ = flying_ = false;
        fling_at_.reset();
        if (shake_sound_) {
            world.stop_sound(*shake_sound_);
            shake_sound_.reset();
        }
        if (const std::string_view sound = value("break_sound"); !sound.empty()) {
            world.play_sound(id(), std::string(sound));
        }
        stop_shake_particle(world);
        fire_output(world, "OnBreak", breaker_);
        spawn_prop_gibs(world, *this, breaker_);
        if (const std::string_view params = value("explosion_params"); !params.empty()) {
            const PhysicsProps::Body* b = world.physics().body(id());
            world.explode(params, b ? b->x : position(), id());
        }
        world.remove(id());
    }

    std::mt19937 rng_;
    std::optional<double> fling_at_;
    bool shaking_ = false, flying_ = false, breaking_ = false;
    EntityId breaker_ = kNoEntity;
    std::optional<std::uint32_t> shake_fx_;
    std::optional<SoundId> shake_sound_;
    double shake_stop_at_ = -1;
    std::set<EntityId> struck_;
};

} // namespace

void add_prop_classes(EntityClasses& classes) {
    classes["prop_haunted"] = make<PropHaunted>();
    classes["prop_base"] = make<StaticCorpse>();
    classes["prop_switch"] = make<PropSwitch>();
    classes["prop_button"] = make<PropButton>();
    classes["prop_dynamic"] = make<PropDynamic>();
    classes["dynamic_prop"] = make<PropDynamic>();
    classes["prop_dynamic_ornament"] = make<OrnamentProp>();
    classes["prop_slashable"] = make<PropSlashable>();
    classes["prop_destructable"] = make<PropDestructable>();
    classes["prop_physics"] = make<PhysicsProp>();
    classes["prop_physics_contested"] = make<PhysicsProp>();
    classes["env_physexplosion"] = make<PhysExplosion>();
    classes["func_physbox"] = make<PhysBox>();
    classes["func_pushable"] = make<Pushable>();
    classes["func_breakable"] = make<FuncBreakable>();
    classes["phys_convert"] = make<PhysConvert>();
    classes["point_explosion"] = make<PointExplosion>();
    classes["env_physimpact"] = make<PhysImpact>();
    classes["phys_ballsocket"] = make<PhysConstraint>();
    classes["phys_constraint"] = make<PhysConstraint>();
    classes["phys_hinge"] = make<PhysConstraint>();
    classes["phys_thruster"] = make<PhysThruster>();
}

} // namespace openbl::sim
