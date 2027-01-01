// Entity classes that move: doors that slide or swing, spinning brushes, and
// the area portals doors open and close.

#include "classes.hpp"
#include "openbl/sim/player.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace openbl::sim {

namespace {

// Movement is stepped at the original's tick rate.
constexpr double kMoveStep = 1.0 / 66.0;

// How long ago the last step was, for one due to take its next: what
// Entity::glide adds to it, so that a lift and who rides it move with every
// frame and not with some (docs/scripting/movement.md#between-two-steps).
double since_step(const World& world, const Entity& e) {
    return e.next_think() ? std::clamp(world.time() - (*e.next_think() - kMoveStep), 0.0, kMoveStep) : 0.0;
}

// Source's angle convention: pitch down positive, yaw about +z.
formats::Vec3 angle_forward(const formats::Vec3& angles) {
    const float p = angles[0] * 3.14159265f / 180.0f, y = angles[1] * 3.14159265f / 180.0f;
    return {std::cos(p) * std::cos(y), std::cos(p) * std::sin(y), -std::sin(p)};
}

formats::Vec3 parse_vec3(std::string_view text) {
    formats::Vec3 v{};
    const std::string s(text);
    std::sscanf(s.c_str(), "%f %f %f", &v[0], &v[1], &v[2]);
    return v;
}

// The sounds of a func_movelinear's or a func_elevator's way (both
// CFuncMoveLinear's, vampire.dll): "startsound" (its channel 4) and
// "loopsound" (channel 3) as it sets off (LinearMove, 0x10116570); as it
// arrives both are stopped and "stopsound" plays (StopMoveSound,
// 0x101169a0, a tenth of a second later; OpenBL's at once). A lift's
// startsound is up to 25 seconds long, whatever its way takes. Found by
// their files, so a sound kept over a load is stopped too.
void stop_move_sounds(World& world, const Entity& e, bool arrived) {
    std::vector<SoundId> over;
    for (const auto& [sound, s] : world.sounds()) {
        if (s.source == e.id() && !s.path.empty() &&
            (iequals(s.path, e.value("startsound")) || iequals(s.path, e.value("loopsound")))) {
            over.push_back(sound);
        }
    }
    for (const SoundId sound : over) {
        world.stop_sound(sound);
    }
    if (arrived) {
        world.play_sound(e.id(), std::string(e.value("stopsound")));
    }
}

void start_move_sounds(World& world, const Entity& e) {
    stop_move_sounds(world, e, false); // Sent back on its way: once, not over itself.
    world.play_sound(e.id(), std::string(e.value("startsound")));
    world.play_sound(e.id(), std::string(e.value("loopsound")));
}

// A door: moves between its closed position (0) and its open one (1) at a
// constant speed. Open, Close and Toggle move it; it closes again `wait`
// seconds after opening fully (-1: it stays). Fires OnOpen and OnClose when
// it starts to move, OnFullyOpen and OnFullyClosed when it arrives. Opening
// opens the area portals that name it as their target; closing fully closes
// them. A "linked_door" opens and closes with it. Lock and Unlock only stop
// the player using it (the original's inputs still move a locked door).
class Door : public Entity {
public:
    Door(EntityId id, formats::BspEntityPairs kv) : Entity(id, std::move(kv)) {
        speed_ = std::max(number("speed", 100.0f), 1e-3f);
        wait_ = (spawnflags() & kToggle) ? -1.0f : number("wait", 4.0f);
        locked_ = (spawnflags() & kStartsLocked) != 0;
        if (spawnflags() & kStartsOpen) {
            position_ = 1.0;
            target_ = 1.0;
        }
    }

    void spawn(World& world) override {
        travel_ = travel(world);
        update_motion(world);
    }
    // After every portal has spawned (they set their own start state).
    void activate(World& world) override {
        if (position_ != framed()) {
            set_portals(world, true);
        }
    }

    bool input(World& world, std::string_view name, std::string_view, EntityId activator, EntityId) override {
        if (iequals(name, "Open")) {
            move(world, 1.0, activator);
        } else if (iequals(name, "Close")) {
            move(world, 0.0, activator);
        } else if (iequals(name, "Toggle")) {
            move(world, target_ > 0.5 ? 0.0 : 1.0, activator);
        } else if (iequals(name, "Lock")) {
            locked_ = true;
        } else if (iequals(name, "Unlock")) {
            locked_ = false;
        } else {
            return false;
        }
        return true;
    }

    void think(World& world) override {
        if (position_ == target_) {
            // Waited out the time open: close again.
            move(world, 0.0, activator_);
            return;
        }
        const double step = kMoveStep * speed_ / std::max(travel_, 1e-3);
        position_ = target_ > position_ ? std::min(position_ + step, target_) : std::max(position_ - step, target_);
        update_motion(world);
        if (position_ != target_) {
            set_next_think(world.time() + kMoveStep);
            return;
        }
        arrived(world, target_ == 1.0);
    }
    void glide(World& world) override {
        if (position_ != target_) {
            set_motion(world, motion_at(position_now(world)));
        }
    }

    bool locked() const { return locked_; }
    std::optional<Doorway> doorway() const override {
        return Doorway{static_cast<float>(std::abs(position_ - framed())), motion_at(framed())};
    }
    // To the player (the use icon, the knob's glow).
    bool is_locked(const World& world) const override {
        return locked_for(world, world.player() ? world.player()->id() : kNoEntity);
    }
    // Locked to whoever would open it (CBaseDoor's, 0x100eec70): a door
    // with a knob is as locked as its knob, the nearer of its two to them
    // (0x100ee950: the knobs parented to it, two at most, 0x100ee630, by
    // the distance along each axis); its own lock (spawnflag 2048, Lock and
    // Unlock) counts only without one, or with nobody asking. So a picked
    // knob opens a door the map locked (the tutorial's office door).
    // Not done: the police pursuit's lock, and spawnflag 512's against NPCs.
    bool locked_for(const World& world, EntityId activator) const {
        if (const Entity* knob = knob_for(world, activator)) {
            return knob->is_locked(world);
        }
        return locked_;
    }

    // Moving into someone and unable to push them clear. As a blocking
    // begins (CBaseDoor::StartBlocked, vampire.dll 0x100f1340):
    // OnBlockedClosing while it closes (m_toggle_state 3), else
    // OnBlockedOpening, the blocker the activator. Each time
    // (CBaseDoor::Blocked, 0x100f14b0): one with a wait (m_flWait >= 0)
    // that is not opening (state 2) goes back open (its virtual +0x3cc, read
    // as that; a flag at +0x654, 1 from its constructor, also asks for it);
    // a swinging one goes by its own rule (turns_back). Then each other door
    // of its class and name with a wait goes the way it now goes (0x100f12a0
    // on): the two halves of a lift's. An opening one blocked is let be by
    // NPCs for a while (0x1027de00, 0x1027dfb0).
    void blocked(World& world, EntityId other) override {
        const bool closing = target_ == 0.0 && position_ > 0.0;
        if (world.time() - blocked_at_ > 2.5 * kMoveStep) {
            fire_output(world, closing ? "OnBlockedClosing" : "OnBlockedOpening", other);
        }
        blocked_at_ = world.time();
        if (target_ == position_) {
            return;
        }
        if (!closing && other == activator_) {
            // Who opened it does not hold it up (OpenBL's: the original's
            // NPC steps back and tries it again, 0x1027dfb0, schedule 0x34;
            // the walkers here have no such step).
            return;
        }
        if (!closing) {
            npcs_wait_until_ = world.time() + kNpcsWait;
        }
        if (turns_back(world, other, closing)) {
            move(world, closing ? 1.0 : 0.0, activator_);
        }
        if (wait_ < 0 || targetname().empty()) {
            return;
        }
        for (const EntityId id : world.find_by_name(targetname())) {
            Entity* e = world.entity(id);
            Door* d = e && e != this && !e->removed() && e->classname() == classname() ? dynamic_cast<Door*>(e) : nullptr;
            if (d && d->wait_ >= 0) {
                d->move(world, target_, activator_);
            }
        }
    }
    float crush_damage() const override { return number("dmg", 0.0f); }

    // Where the save has it, and which way it was going (m_toggle_state:
    // Source's 0 open, 1 closed, 2 opening, 3 closing). How far open comes
    // from the saved origin or angles.
    void restore(World& world, const SavedFields& saved) override {
        Entity::restore(world, saved);
        const int state = saved_int(saved, "m_toggle_state");
        target_ = state == 0 || state == 2 ? 1.0 : 0.0;
        position_ = std::clamp(saved_position(saved).value_or(target_), 0.0, 1.0);
        if (state == 0) {
            position_ = 1.0;
        } else if (state == 1) {
            position_ = 0.0;
        }
        locked_ = saved_int(saved, "m_bLocked") != 0 || locked_;
        update_motion(world);
        set_portals(world, position_ != framed());
        if (position_ != target_) {
            set_next_think(world.time() + kMoveStep);
        } else if (position_ == 1.0 && wait_ >= 0) {
            set_next_think(world.time() + wait_);
        } else {
            set_next_think(std::nullopt);
        }
    }

    // OpenBL's saves: how far open, where it is going, locked, who opened it.
    // (The portals are the world's.)
    void save_state(formats::KvNode& out) const override {
        Entity::save_state(out);
        formats::add_number(out, "position", position_);
        formats::add_number(out, "target", target_);
        formats::add_value(out, "locked", locked_ ? "1" : "0");
        formats::add_number(out, "activator", activator_);
        if (swapped_) {
            formats::add_value(out, "swapped", "1");
        }
    }
    void load_state(World& world, const formats::KvNode& in) override {
        Entity::load_state(world, in);
        position_ = formats::number_of(in, "position");
        target_ = formats::number_of(in, "target");
        if (swapped_ && formats::value_of(in, "swapped") != "1") {
            // A save from before 2026-12-29, which has it the other way round.
            position_ = 1.0 - position_;
            target_ = 1.0 - target_;
        }
        locked_ = formats::value_of(in, "locked") == "1";
        activator_ = static_cast<EntityId>(formats::number_of(in, "activator", kNoEntity));
        update_motion(world);
    }

    // Doors with "use opens" (spawnflag 256): toggled by the player, unless
    // locked (the original then plays the locked sound). A door with knobs
    // opens through them whatever its flags (CBaseDoor::DoorknobUse,
    // 0x100eef50: the knob on the player's side, unlocked, activates the
    // door, 0x3c8): the Ocean House's rooms 218 and 318, the Lucky Star's
    // rooms, eight doors in all with knobs and no spawnflag 256.
    bool can_use() const override { return (spawnflags() & kUseOpens) != 0; }
    // A door with knobs is used through them: aimed at anywhere, it stands
    // for its knob on the activator's side (CBaseDoor's virtual 0x98,
    // 0x100ef030, the knob 0x100ee950 picks). So that knob glows, shows its
    // icon, and is picked or opens the door, wherever on the door the
    // player looks; the far side's knob is never the one.
    EntityId use_entity(const World& world, EntityId activator) const override {
        const Entity* knob = knob_for(world, activator);
        return knob ? knob->id() : id();
    }
    bool use(World& world, EntityId activator) override {
        if (!(spawnflags() & kUseOpens) && !knob_for(world, activator)) {
            return false;
        }
        if (locked_for(world, activator)) {
            fire_output(world, "OnLockedUse", activator);
            door_sound(world, "locked");
            return true;
        }
        move(world, target_ > 0.5 ? 0.0 : 1.0, activator);
        return true;
    }

    bool open_for(World& world, EntityId activator) override {
        if (!(spawnflags() & kUseOpens) || locked_for(world, activator) || world.time() < npcs_wait_until_) {
            return false;
        }
        // Not for an NPC told AllowOpenDoors 0 (0x1027f550).
        if (const Entity* who = world.entity(activator); who && who->value("allow_open_doors") == "0") {
            return false;
        }
        // Out of its frame (OpenBL's, for one that starts open: its "open"
        // may be shut in the frame).
        const double out = 1.0 - framed();
        if (std::abs(target_ - out) > 0.5) {
            move(world, out, activator);
        }
        return true;
    }

protected:
    // Its knobs: the first two parented to it (0x100ee630).
    std::array<Entity*, 2> knobs_of(World& world) const {
        std::array<Entity*, 2> knobs{};
        std::size_t count = 0;
        for (EntityId e = 0; e < world.entity_count() && count < knobs.size(); ++e) {
            Entity* k = world.entity(e);
            if (k && !k->removed() && k->parent() == id() && k->classname().starts_with("prop_doorknob")) {
                knobs[count++] = k;
            }
        }
        return knobs;
    }
    // Its knob that answers for `activator` (none for nobody).
    const Entity* knob_for(const World& world, EntityId activator) const {
        if (activator == kNoEntity) {
            return nullptr;
        }
        const std::array<Entity*, 2> knobs = knobs_of(const_cast<World&>(world));
        if (!knobs[1]) {
            return knobs[0];
        }
        formats::Vec3 from{};
        if (const Player* p = world.player(); p && p->id() == activator) {
            from = p->eye();
        } else if (const Entity* a = const_cast<World&>(world).entity(activator)) {
            from = a->position();
        } else {
            return knobs[0];
        }
        const auto apart = [&](const Entity* k) {
            formats::Vec3 at = k->origin();
            if (const auto moved = world.render_transform(k->id())) {
                at = moved->apply(at);
            }
            return std::abs(from[0] - at[0]) + std::abs(from[1] - at[1]) + std::abs(from[2] - at[2]);
        };
        return apart(knobs[1]) <= apart(knobs[0]) ? knobs[1] : knobs[0]; // A tie: the second.
    }

    // Blocked by `other`: whether it turns back.
    virtual bool turns_back(World&, EntityId /*other*/, bool closing) const { return closing && wait_ >= 0; }

    // How long NPCs let a door be whose opening was blocked. (The original:
    // 5 s for one it was blocked by, and 20 for the one who opened it, or 5;
    // *OpenBL's*: 5 for all.)
    static constexpr double kNpcsWait = 5.0;
    static constexpr int kStartsOpen = 1;
    static constexpr int kOneWay = 16;
    static constexpr int kUseOpens = 256;
    // Before opening from closed: which way, given who opens it.
    virtual void choose_direction(World&, EntityId) {}
    static constexpr int kToggle = 32;
    static constexpr int kStartsLocked = 2048;

    // How far the door moves between its two positions (units or degrees).
    virtual double travel(World& world) const = 0;
    // The motion at `position` (0 closed, 1 open).
    virtual Transform motion_at(double position) const = 0;
    // How far open a saved door is, from its saved place.
    virtual std::optional<double> saved_position(const SavedFields& saved) const = 0;
    // The position at which it stands shut in its frame: 0, but for a
    // rotating door that starts open (swapped_). Area portals and sounds go
    // by it (OpenBL's); the outputs by the position, as the original's.
    virtual double framed() const { return 0.0; }
    // As it sets off (`open`: toward open): the outputs and sounds.
    virtual void started(World& world, bool open) {
        fire_output(world, open ? "OnOpen" : "OnClose", activator_);
        if ((open ? 1.0 : 0.0) != framed()) {
            set_portals(world, true);
            door_sound(world, "open");
        } else {
            door_sound(world, "swing");
        }
    }
    // As it arrives.
    virtual void arrived(World& world, bool open) {
        if (open) {
            fire_output(world, "OnFullyOpen", activator_);
            if (wait_ >= 0) {
                set_next_think(world.time() + wait_);
            }
        } else {
            fire_output(world, "OnFullyClosed", activator_);
        }
        if ((open ? 1.0 : 0.0) == framed()) {
            set_portals(world, false);
            door_sound(world, "close");
        }
    }

    // Where it is between two steps.
    double position_now(const World& world) const {
        const double on = since_step(world, *this) * speed_ / std::max(travel_, 1e-3);
        return target_ > position_ ? std::min(position_ + on, target_) : std::max(position_ - on, target_);
    }

    void move(World& world, double target, EntityId activator) {
        if (target == target_) {
            return;
        }
        if (position_ != target_) {
            position_ = position_now(world); // Turned round on its way.
        }
        if (target == 1.0 && position_ == 0.0) {
            choose_direction(world, activator);
        }
        target_ = target;
        activator_ = activator;
        if (target == 1.0) {
            // As it sets off open, whoever opens it, both its knobs unlock
            // (CRotDoor::DoorGoUp, 0x100f31d2, and CBaseDoor's, 0x100f075f:
            // 0x100ee810): picked from one side, it is open from the other.
            for (Entity* knob : knobs_of(world)) {
                if (knob) {
                    knob->input(world, "Unlock", "", activator, id());
                }
            }
        }
        started(world, target == 1.0);
        // The linked door: the first entity of that targetname
        // (FindEntityByName, 0x100ef9ce, kept as one handle), never a
        // classname. Mercurio's door in sm_hub_1 names "func_door_rotating",
        // which so links nothing (as an I/O target it opened every rotating
        // door in the hub, the gallery's with its level change).
        if (const std::string_view linked = value("linked_door"); !linked.empty()) {
            if (const auto named = world.find_by_name(linked); !named.empty() && named.front() != id()) {
                world.fire_input(named.front(), target == 1.0 ? "Open" : "Close", "", activator, id());
            }
        }
        set_next_think(world.time() + kMoveStep);
    }

    // Its "soundgroup"'s sound (usable/openable/<group>): open as it starts
    // to open, swing as it starts to close, close once shut, locked when
    // used locked.
    void door_sound(World& world, std::string_view name) const {
        if (const std::string_view group = value("soundgroup"); !group.empty()) {
            world.play_sound(id(), world.scheme_sound("usable/openable/" + std::string(group), name));
        }
    }

    void update_motion(World& world) {
        set_motion(world, position_ > 0 || swapped_ ? std::optional<Transform>(motion_at(position_)) : std::nullopt);
    }

    void set_portals(World& world, bool open) {
        if (targetname().empty()) {
            return;
        }
        for (EntityId id : world.find("func_areaportal")) {
            const Entity* portal = world.entity(id);
            if (iequals(portal->value("target"), targetname())) {
                world.set_portal_open(static_cast<int>(portal->number("portalnumber")), open);
            }
        }
    }

    double speed_;
    double travel_ = 0;
    float wait_;
    bool locked_;
    double position_ = 0.0; // 0 closed, 1 open.
    // A rotating door that starts open: its two places are swapped, so that
    // it counts as closed standing open (FuncDoorRotating).
    bool swapped_ = false;
    double target_ = 0.0;
    EntityId activator_ = kNoEntity;
    double blocked_at_ = -1e9; // When it was last blocked.
    double npcs_wait_until_ = -1e9; // NPCs let it be until then (its opening was blocked).
};

// func_door: slides along its "angles" direction by its size along that
// direction, less "lip", as Source's doors do (2 units of the size overlap).
class FuncDoor final : public Door {
public:
    using Door::Door;

protected:
    double travel(World& world) const override {
        dir_ = angle_forward(parse_vec3(value("angles")));
        const std::string_view model = value("model");
        formats::Vec3 size{};
        if (model.size() > 1 && model[0] == '*') {
            const auto index = static_cast<std::size_t>(std::strtoul(std::string(model.substr(1)).c_str(), nullptr, 10));
            if (index < world.bsp().models.size()) {
                const auto& m = world.bsp().models[index];
                size = {m.maxs[0] - m.mins[0], m.maxs[1] - m.mins[1], m.maxs[2] - m.mins[2]};
            }
        }
        double d = 0;
        for (int k = 0; k < 3; ++k) {
            d += std::abs(dir_[k] * (size[k] - 2.0f));
        }
        distance_ = static_cast<float>(std::max(d - number("lip"), 0.0));
        return distance_;
    }
    Transform motion_at(double position) const override {
        const float d = static_cast<float>(position) * distance_;
        return Transform::translate({dir_[0] * d, dir_[1] * d, dir_[2] * d});
    }
    std::optional<double> saved_position(const SavedFields& saved) const override {
        const auto at = saved_vec3(saved, "m_vecAbsOrigin");
        if (!at || distance_ <= 0) {
            return std::nullopt;
        }
        const formats::Vec3 o = origin();
        const double along = dir_[0] * ((*at)[0] - o[0]) + dir_[1] * ((*at)[1] - o[1]) + dir_[2] * ((*at)[2] - o[2]);
        return along / distance_;
    }

private:
    mutable formats::Vec3 dir_{};
    mutable float distance_ = 0;
};

// func_movelinear: a brush moved "movedistance" units along its "angles"
// direction at "speed" from "startposition" (0 to 1) of the way; Open and
// Close send it to either end, SetPosition to a fraction, SetSpeed changes
// its speed, ToggleMovement sends it back from the end and out from the
// start (not while going out), StopMoving stops it; it never comes back by
// itself. OnMoveTowardsEnd and
// OnMoveTowardsStart as it sets off; OnReachEnd, OnReachStart and OnStop as
// it arrives; "startsound" and "loopsound" as it sets off, both cut as it
// arrives, with "stopsound" (start_move_sounds). The shipped maps' 33 are lifts and
// platforms (ch_fulab_1's ten, la_museum_1's eight, the sewer's train).
class FuncMoveLinear final : public Door {
public:
    FuncMoveLinear(EntityId id, formats::BspEntityPairs kv) : Door(id, std::move(kv)) {
        wait_ = -1.0f;
        locked_ = false;
        position_ = target_ = std::clamp(static_cast<double>(number("startposition", 0.0f)), 0.0, 1.0);
    }

    std::optional<Doorway> doorway() const override { return std::nullopt; } // In no frame.
    // CFuncMoveLinear's own Blocked (0x101174a0): "blockdamage", no more.
    void blocked(World&, EntityId) override {}
    float crush_damage() const override { return number("blockdamage", 0.0f); }

    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override {
        if (iequals(name, "SetPosition")) {
            stopped_heading_ = std::clamp(std::atof(std::string(parameter).c_str()), 0.0, 1.0);
            move(world, stopped_heading_, activator);
            return true;
        }
        if (iequals(name, "SetSpeed")) {
            speed_ = std::max(std::atof(std::string(parameter).c_str()), 1e-3);
            return true;
        }
        if (iequals(name, "ToggleMovement")) {
            // CFuncMoveLinear (0x10116ff0): at the end, back to the start; at
            // the start, or on its way back, to the end; on its way to the
            // end, nothing. (Stopped part way, it counts as still going
            // where it went.)
            const double heading = target_ != position_ ? target_ : stopped_heading_;
            if (position_ >= 1.0) {
                move(world, 0.0, activator);
            } else if (position_ <= 0.0 || heading < position_) {
                move(world, 1.0, activator);
            }
            return true;
        }
        if (iequals(name, "StartMoving")) {
            // 0x10117310: one stopped goes on where it was going; else back
            // to its start, or, there already, to its end.
            if (target_ != position_) {
                return true; // On its way.
            }
            if (stopped_heading_ != position_ && position_ > 0.0 && position_ < 1.0) {
                move(world, stopped_heading_, activator);
            } else {
                move(world, position_ > 0.0 ? 0.0 : 1.0, activator);
            }
            return true;
        }
        if (iequals(name, "StopMoving")) {
            // 0x10117470: it stops where it is (no arrival outputs).
            if (target_ != position_) {
                stopped_heading_ = target_;
                target_ = position_ = position_now(world);
                set_next_think(std::nullopt);
                stop_move_sounds(world, *this, false); // (OpenBL's: the original's plays on.)
            }
            return true;
        }
        return Door::input(world, name, parameter, activator, caller);
    }

protected:
    double travel(World&) const override {
        dir_ = angle_forward(parse_vec3(value("angles")));
        distance_ = std::max(number("movedistance", 0.0f), 0.0f);
        return distance_;
    }
    Transform motion_at(double position) const override {
        const float d = static_cast<float>(position) * distance_;
        return Transform::translate({dir_[0] * d, dir_[1] * d, dir_[2] * d});
    }
    std::optional<double> saved_position(const SavedFields& saved) const override {
        const auto at = saved_vec3(saved, "m_vecAbsOrigin");
        if (!at || distance_ <= 0) {
            return std::nullopt;
        }
        const formats::Vec3 o = origin();
        const double along = dir_[0] * ((*at)[0] - o[0]) + dir_[1] * ((*at)[1] - o[1]) + dir_[2] * ((*at)[2] - o[2]);
        return along / distance_;
    }
    void started(World& world, bool open) override {
        fire_output(world, open ? "OnMoveTowardsEnd" : "OnMoveTowardsStart", activator_);
        start_move_sounds(world, *this);
    }
    void arrived(World& world, bool) override {
        if (position_ >= 1.0) {
            fire_output(world, "OnReachEnd", activator_);
        } else if (position_ <= 0.0) {
            fire_output(world, "OnReachStart", activator_);
        }
        fire_output(world, "OnStop", activator_);
        stop_move_sounds(world, *this, true);
    }

private:
    mutable formats::Vec3 dir_{};
    mutable float distance_ = 0;
    double stopped_heading_ = 0.0; // Where it was going when StopMoving stopped it.
};

// func_door_rotating: swings "distance" degrees about its origin: about z, or
// x with spawnflag 64, or y with 128; spawnflag 2 swings the other way. Shut,
// it stands turned by its "angles" (CRotDoor::Spawn, 0x100f1c60, keeps them as
// its shut angles, +0x520, and adds the swing for the open ones, +0x52c), so
// the axis it swings about is turned with it: Entity::rest is the turn,
// the motion the swing (docs/scripting/locks.md#a-door-the-map-turns).
//
// One that starts open (spawnflag 1) is turned to its open angles as it
// spawns, and the two are swapped (0x100f1ea4 to 0x100f1f2f; its state stays
// 1, closed): it counts as closed standing there, and Open, or a use, swings
// it to the angles the map gives it, with OnOpen.
class FuncDoorRotating final : public Door {
public:
    FuncDoorRotating(EntityId id, formats::BspEntityPairs kv) : Door(id, std::move(kv)) {
        swapped_ = (spawnflags() & kStartsOpen) != 0;
        if (swapped_) {
            position_ = target_ = 0.0;
        }
    }

    void spawn(World& world) override {
        Door::spawn(world);
        if (swapped_) {
            world.tie_open(id());
        }
    }

    // Swings away from whoever opens it (the player), unless one-way: the
    // side its centre would move to is checked against where they stand.
    void choose_direction(World& world, EntityId activator) override {
        swing_ = -degrees_;
        const Entity* who = world.entity(activator);
        if (!who || (spawnflags() & kOneWay) || (swapped_ && !as_built())) {
            return; // (One that swings into its frame has one way to go.)
        }
        const std::string_view model = value("model");
        if (model.size() < 2 || model[0] != '*') {
            return;
        }
        const auto index = static_cast<std::size_t>(std::strtoul(std::string(model.substr(1)).c_str(), nullptr, 10));
        if (index >= world.bsp().models.size()) {
            return;
        }
        const auto& m = world.bsp().models[index];
        const formats::Vec3 o = origin();
        formats::Vec3 centre{o[0] + (m.mins[0] + m.maxs[0]) * 0.5f, o[1] + (m.mins[1] + m.maxs[1]) * 0.5f,
                             o[2] + (m.mins[2] + m.maxs[2]) * 0.5f};
        if (rest()) {
            centre = rest()->apply(centre);
        }
        if (swapped_) {
            centre = motion_at(0.0).apply(centre);
        }
        const formats::Vec3 arm{centre[0] - pivot_[0], centre[1] - pivot_[1], centre[2] - pivot_[2]};
        // Where the centre goes when the angle grows: axis x arm.
        const formats::Vec3 swing{axis_[1] * arm[2] - axis_[2] * arm[1], axis_[2] * arm[0] - axis_[0] * arm[2],
                                  axis_[0] * arm[1] - axis_[1] * arm[0]};
        const formats::Vec3 p = world.player() && activator == world.player()->id() ? world.player()->feet() : who->position();
        const float toward = swing[0] * (p[0] - centre[0]) + swing[1] * (p[1] - centre[1]);
        (swapped_ ? swing_ : degrees_) = (toward > 0 ? -1.0f : 1.0f) * std::abs(degrees_);
    }

    // A swinging door's own rule (CRotDoor::Blocked, 0x100f3900): opening or
    // closing, with a wait or without, it turns back if who blocks it is
    // ahead of it, nearer than it is, by the angle about its axis, to where
    // it is going. One behind it does not turn it. (The original then holds
    // it still, and turns it at the fifteenth try; here it goes on through
    // them, as through the player: World::push_characters.)
    bool turns_back(World& world, EntityId other, bool closing) const override {
        const Entity* who = world.entity(other);
        const std::string_view model = value("model");
        if (!who || model.size() < 2 || model[0] != '*') {
            return false;
        }
        const auto index = static_cast<std::size_t>(std::strtoul(std::string(model.substr(1)).c_str(), nullptr, 10));
        if (index >= world.bsp().models.size()) {
            return false;
        }
        const auto& m = world.bsp().models[index];
        const formats::Vec3 o = origin();
        formats::Vec3 centre{o[0] + (m.mins[0] + m.maxs[0]) * 0.5f, o[1] + (m.mins[1] + m.maxs[1]) * 0.5f,
                             o[2] + (m.mins[2] + m.maxs[2]) * 0.5f};
        if (rest()) {
            centre = rest()->apply(centre);
        }
        const formats::Vec3 p = world.player() && other == world.player()->id() ? world.player()->feet() : who->position();
        const formats::Vec3 goal = motion_at(closing ? 0.0 : 1.0).apply(centre);
        return angle_between(p, goal) < angle_between(motion_at(position_).apply(centre), goal);
    }

    // Which way it swings, as the last opening chose (before the door's own
    // state, which places it).
    void save_state(formats::KvNode& out) const override {
        Door::save_state(out);
        formats::add_number(out, "degrees", degrees_);
        if (swapped_) {
            formats::add_number(out, "swing", swing_);
        }
    }
    void load_state(World& world, const formats::KvNode& in) override {
        degrees_ = static_cast<float>(formats::number_of(in, "degrees", degrees_));
        swing_ = static_cast<float>(formats::number_of(in, "swing", -degrees_));
        Door::load_state(world, in);
    }

protected:
    double travel(World&) const override {
        // As the angle of its axis grows (z: yaw, x: roll, y: pitch), with
        // the others as the map has them: yaw turns about the world's z,
        // pitch about y as the yaw turns it, roll about x as both turn it.
        axis_ = {0, 0, 1};
        const formats::Vec3 angles = parse_vec3(value("angles"));
        if (spawnflags() & 64) {
            axis_ = rest() ? angle_forward(angles) : formats::Vec3{1, 0, 0};
        } else if (spawnflags() & 128) {
            const float yaw = angles[1] * 3.14159265f / 180.0f;
            axis_ = rest() ? formats::Vec3{-std::sin(yaw), std::cos(yaw), 0} : formats::Vec3{0, 1, 0};
        }
        degrees_ = number("distance", 90.0f) * ((spawnflags() & 2) ? -1.0f : 1.0f);
        swing_ = -degrees_;
        pivot_ = origin();
        return std::abs(degrees_);
    }
    // The angle about its axis between two points, in radians.
    float angle_between(const formats::Vec3& a, const formats::Vec3& b) const {
        const auto arm = [&](const formats::Vec3& p) {
            formats::Vec3 d{p[0] - pivot_[0], p[1] - pivot_[1], p[2] - pivot_[2]};
            const float along = d[0] * axis_[0] + d[1] * axis_[1] + d[2] * axis_[2];
            return formats::Vec3{d[0] - axis_[0] * along, d[1] - axis_[1] * along, d[2] - axis_[2] * along};
        };
        const formats::Vec3 u = arm(a), v = arm(b);
        const float size = std::sqrt((u[0] * u[0] + u[1] * u[1] + u[2] * u[2]) * (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]));
        return size < 1e-3f ? 0.0f : std::acos(std::clamp((u[0] * v[0] + u[1] * v[1] + u[2] * v[2]) / size, -1.0f, 1.0f));
    }
    // Whether one that starts open stands as its brushes were built, turned
    // by the map and swung back: shut in its frame, for all it is "open"
    // (the Unofficial Patch's g8 in sp_giovanni_2b).
    bool as_built() const {
        const formats::Vec3 angles = parse_vec3(value("angles"));
        const float standing = angles[turned_angle()] + degrees_;
        return rest() && std::abs(std::remainder(standing, 360.0f)) < 1.0f;
    }
    double framed() const override { return swapped_ && !as_built() ? 1.0 : 0.0; }
    // Which of its angles the swing is added to: yaw, roll or pitch.
    std::size_t turned_angle() const { return (spawnflags() & 64) ? 2 : (spawnflags() & 128) ? 0 : 1; }
    // The saved angles against the map's, about its axis (z: yaw, x: roll,
    // y: pitch); the way it swung sets the direction.
    std::optional<double> saved_position(const SavedFields& saved) const override {
        const auto at = saved_vec3(saved, "m_angAbsRotation");
        if (!at || degrees_ == 0) {
            return std::nullopt;
        }
        const formats::Vec3 map = parse_vec3(value("angles"));
        const std::size_t k = turned_angle();
        double delta = std::fmod((*at)[k] - map[k] + 540.0, 360.0) - 180.0;
        if (swapped_) {
            // From where it stands open; past it, it swung the other way.
            const double from = 1.0 - delta / degrees_;
            swing_ = from < -0.01 ? degrees_ : -degrees_;
            return std::abs(from);
        }
        if (std::abs(delta) < 1e-3) {
            return 0.0;
        }
        degrees_ = static_cast<float>(delta > 0 ? std::abs(degrees_) : -std::abs(degrees_));
        return std::abs(delta) / std::abs(degrees_);
    }
    Transform motion_at(double position) const override {
        const float at = static_cast<float>(position);
        return Transform::rotate(axis_, swapped_ ? degrees_ + at * swing_ : at * degrees_, pivot_);
    }

private:
    mutable formats::Vec3 axis_{0, 0, 1};
    mutable float degrees_ = 90;
    mutable float swing_ = -90; // Of one that starts open: from there to its "open" place.
    mutable formats::Vec3 pivot_{};
};

// func_rotating: spins about its origin at "maxspeed" degrees a second while
// on (spawnflag 1 starts it): about z, or x with spawnflag 4, or y with 8;
// spawnflag 2 reverses it. Start, Stop, Toggle, Reverse, SetSpeed (a fraction
// of maxspeed). The original eases speed changes by "fanfriction"; this
// changes it at once.
class FuncRotating final : public Entity {
public:
    FuncRotating(EntityId id, formats::BspEntityPairs kv) : Entity(id, std::move(kv)) {
        axis_ = (spawnflags() & 4) ? formats::Vec3{1, 0, 0} : (spawnflags() & 8) ? formats::Vec3{0, 1, 0}
                                                                                 : formats::Vec3{0, 0, 1};
        max_speed_ = number("maxspeed", 100.0f) * ((spawnflags() & 2) ? -1.0f : 1.0f);
        speed_ = (spawnflags() & 1) ? max_speed_ : 0.0f;
    }
    void spawn(World& world) override {
        pivot_ = origin();
        if (speed_ != 0) {
            set_next_think(world.time() + kMoveStep);
        }
    }
    void think(World& world) override {
        angle_ = std::fmod(angle_ + speed_ * kMoveStep, 360.0);
        set_motion(world, Transform::rotate(axis_, static_cast<float>(angle_), pivot_));
        if (speed_ != 0) {
            set_next_think(world.time() + kMoveStep);
        }
    }
    void glide(World& world) override {
        set_motion(world, Transform::rotate(axis_, static_cast<float>(angle_ + speed_ * since_step(world, *this)), pivot_));
    }
    void save_state(formats::KvNode& out) const override {
        Entity::save_state(out);
        formats::add_number(out, "speed", speed_);
        formats::add_number(out, "max_speed", max_speed_);
        formats::add_number(out, "angle", angle_);
    }
    void load_state(World& world, const formats::KvNode& in) override {
        Entity::load_state(world, in);
        speed_ = static_cast<float>(formats::number_of(in, "speed", speed_));
        max_speed_ = static_cast<float>(formats::number_of(in, "max_speed", max_speed_));
        angle_ = formats::number_of(in, "angle", angle_);
    }
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId, EntityId) override {
        const double now = std::fmod(angle_ + speed_ * since_step(world, *this), 360.0);
        if (iequals(name, "Start")) {
            speed_ = max_speed_;
        } else if (iequals(name, "Stop")) {
            speed_ = 0;
        } else if (iequals(name, "Toggle")) {
            speed_ = speed_ != 0 ? 0.0f : max_speed_;
        } else if (iequals(name, "Reverse")) {
            max_speed_ = -max_speed_;
            speed_ = -speed_;
        } else if (iequals(name, "SetSpeed")) {
            // InputSetSpeed (0x100c0b40): a share of its maxspeed, 1 at most,
            // whatever is asked; under 0 it turns the other way. The
            // temple's blades are sent 600: once a 600-fold speed here, of
            // which a picture shows nothing but jumps.
            const float share = std::strtof(std::string(parameter).c_str(), nullptr);
            max_speed_ = share < 0.0f ? -std::abs(max_speed_) : std::abs(max_speed_);
            speed_ = max_speed_ * std::min(std::abs(share), 1.0f);
        } else {
            return false;
        }
        if (angle_ != now) {
            angle_ = now; // On from where it has got to.
            set_motion(world, Transform::rotate(axis_, static_cast<float>(angle_), pivot_));
        }
        set_next_think(speed_ != 0 ? std::optional<double>(world.time() + kMoveStep) : std::nullopt);
        return true;
    }

    // CFuncRotating::Blocked (0x100c0cd0): "dmg".
    float crush_damage() const override { return number("dmg", 0.0f); }

private:
    formats::Vec3 axis_;
    formats::Vec3 pivot_{};
    float max_speed_;
    float speed_;
    double angle_ = 0;
};

// prop_mover (vampire.dll's CPropMover; docs/scripting/props.md#prop_mover):
// a model moved to "move_dest" at "move_speed" units a second (MoveToDest;
// MoveToHome back to where the map put it), or turned "rot_dist" degrees on
// its angle "rot_axis" (0 pitch, 1 yaw, 2 roll) at "rot_speed" degrees a
// second (RotateToDest; RotateToHome back): the inputs (0x101c1b40 on) go
// through 0x101c1bc0 to CBaseToggle's LinearMove (0x101c1520) and
// AngularMove, at a constant speed, through whatever is in the way
// (MOVETYPE_NOCLIP, 0x101c1cb0). A move that ends lands on its goal; a
// linear one fires OnLinearMoveDone (0x101c1790; the angular one's output
// has no name to connect). 3 in the maps: the beach house's table, which a
// kick tips over (info_node_kick_over), the falling elevator cage in
// sm_oceanhouse_2, a car stereo in sm_oceanhouse_1.
class PropMover final : public Entity {
public:
    PropMover(EntityId id, formats::BspEntityPairs kv) : Entity(id, std::move(kv)) {
        home_ = origin();
        dest_ = parse_vec3(value("move_dest"));
        if (const std::string_view a = value("angles"); !a.empty()) {
            home_angles_ = parse_vec3(a);
        } else {
            home_angles_[1] = number("angle");
        }
        // Spawn: the far angles are the map's with rot_dist added to one.
        dest_angles_ = home_angles_;
        const int axis = std::clamp(static_cast<int>(number("rot_axis")), 0, 2);
        dest_angles_[static_cast<std::size_t>(axis)] += number("rot_dist");
        move_speed_ = number("move_speed");
        rot_speed_ = number("rot_speed");
        pos_ = home_;
        angles_ = home_angles_;
    }

    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override {
        if (iequals(name, "MoveToDest") || iequals(name, "MoveToHome")) {
            start(world, linear_, pos_, iequals(name, "MoveToDest") ? dest_ : home_, move_speed_, true);
        } else if (iequals(name, "RotateToDest") || iequals(name, "RotateToHome")) {
            start(world, angular_, angles_, iequals(name, "RotateToDest") ? dest_angles_ : home_angles_, rot_speed_,
                  false);
        } else {
            return Entity::input(world, name, parameter, activator, caller);
        }
        return true;
    }

    void think(World& world) override {
        step(world, linear_, pos_, true);
        step(world, angular_, angles_, false);
        update_motion(world);
        if (linear_ || angular_) {
            set_next_think(world.time() + kMoveStep);
        }
    }

    // Where it is and what it is doing: a loaded game carries on.
    void save_state(formats::KvNode& out) const override {
        Entity::save_state(out);
        formats::add_value(out, "pos", text(pos_));
        formats::add_value(out, "angles_now", text(angles_));
        for (const auto& [key, move] : {std::pair{"linear", &linear_}, std::pair{"angular", &angular_}}) {
            if (*move) {
                char line[256];
                std::snprintf(line, sizeof(line), "%s %s %.17g %.17g", text((*move)->from).c_str(),
                              text((*move)->to).c_str(), (*move)->start, (*move)->duration);
                formats::add_value(out, key, line);
            }
        }
    }
    void load_state(World& world, const formats::KvNode& in) override {
        Entity::load_state(world, in);
        pos_ = parse_vec3(formats::value_of(in, "pos"));
        angles_ = parse_vec3(formats::value_of(in, "angles_now"));
        for (const auto& [key, move] : {std::pair{"linear", &linear_}, std::pair{"angular", &angular_}}) {
            move->reset();
            Move m;
            const std::string line(formats::value_of(in, key));
            if (std::sscanf(line.c_str(), "%f %f %f %f %f %f %lf %lf", &m.from[0], &m.from[1], &m.from[2], &m.to[0],
                            &m.to[1], &m.to[2], &m.start, &m.duration) == 8) {
                *move = m;
            }
        }
        update_motion(world);
        set_next_think(linear_ || angular_ ? std::optional<double>(world.time() + kMoveStep) : std::nullopt);
    }
    // An original save: where it is (m_vecAbsOrigin, m_angAbsRotation), and
    // a move under way (m_movementType 1 linear, 2 angular) carried on to
    // its goal (m_vecFinalDest, m_vecFinalAngle).
    void restore(World& world, const SavedFields& saved) override {
        Entity::restore(world, saved);
        pos_ = saved_vec3(saved, "m_vecAbsOrigin").value_or(pos_);
        angles_ = saved_vec3(saved, "m_angAbsRotation").value_or(angles_);
        linear_.reset();
        angular_.reset();
        if (const int type = saved_int(saved, "m_movementType"); type == 1) {
            if (const auto to = saved_vec3(saved, "m_vecFinalDest")) {
                start(world, linear_, pos_, *to, move_speed_, true);
            }
        } else if (type == 2) {
            if (const auto to = saved_vec3(saved, "m_vecFinalAngle")) {
                start(world, angular_, angles_, *to, rot_speed_, false);
            }
        }
        update_motion(world);
    }

private:
    struct Move {
        formats::Vec3 from{}, to{};
        double start = 0, duration = 0;
    };

    static std::string text(const formats::Vec3& v) {
        char s[96];
        std::snprintf(s, sizeof(s), "%.9g %.9g %.9g", v[0], v[1], v[2]);
        return s;
    }

    // A move from where it is to `to` at `speed` (its length, or for angles
    // the length of the turn's three angles, over the speed); already there,
    // it is done at once.
    void start(World& world, std::optional<Move>& move, const formats::Vec3& from, const formats::Vec3& to, float speed,
               bool linear) {
        const float length = std::hypot(to[0] - from[0], to[1] - from[1], to[2] - from[2]);
        if (length <= 0.0f) {
            move.reset();
            arrived(world, linear);
            return;
        }
        if (speed <= 0.0f) {
            return; // No speed: it never sets off.
        }
        move = Move{from, to, world.time(), length / speed};
        set_next_think(world.time() + kMoveStep);
    }
    void step(World& world, std::optional<Move>& move, formats::Vec3& now, bool linear) {
        if (!move) {
            return;
        }
        const double t = std::clamp((world.time() - move->start) / std::max(move->duration, 1e-6), 0.0, 1.0);
        for (std::size_t k = 0; k < 3; ++k) {
            now[k] = move->from[k] + (move->to[k] - move->from[k]) * static_cast<float>(t);
        }
        if (t >= 1.0) {
            now = move->to;
            move.reset();
            arrived(world, linear);
        }
    }
    void arrived(World& world, bool linear) {
        if (linear) {
            fire_output(world, "OnLinearMoveDone", kNoEntity);
        }
    }
    void update_motion(World& world) {
        if (pos_ == home_ && angles_ == home_angles_) {
            set_motion(world, std::nullopt);
            return;
        }
        set_motion(world, angle_pose(pos_, angles_).after(inverse(angle_pose(home_, home_angles_))));
        world.note_moved(id());
    }

    formats::Vec3 home_{}, dest_{}, home_angles_{}, dest_angles_{}, pos_{}, angles_{};
    float move_speed_ = 0, rot_speed_ = 0;
    std::optional<Move> linear_, angular_;
};

// mover_keyframe (CMoverKeyFrame): a point on a func_keyframed_mover's line;
// NextKey names the next one. Fires OnReached as a mover arrives at it.
class MoverKeyframe final : public Entity {
public:
    using Entity::Entity;
};

// func_keyframed_mover (CFuncKeyframedMover, vampire.dll 0x10223940 on;
// docs/scripting/werewolf.md#the-cable-car): a brush moved along a line of
// mover_keyframes at a constant speed. It starts at start_key (its origin is
// there in the maps). MoveForwards heads for each keyframe's NextKey in
// turn, MoveBackwards for the keyframe whose NextKey names the one it left;
// the way it already goes again does nothing; StopMoving stops it.
// SetSpeed sets the speed (a leg under way goes on at the new one);
// SnapToKeyframe puts it at a keyframe at once. At each keyframe it fires
// OnReachedKeyframe and the keyframe's OnReached; with none beyond,
// OnReachedEnd (forwards) or OnReachedBeginning (backwards), and it stops.
// Its children (parentname) ride with it. The observatory's cable car, the
// sewer train, the Giovanni truck, the taxi ride's scenery.
class FuncKeyframedMover final : public Entity {
public:
    FuncKeyframedMover(EntityId id, formats::BspEntityPairs kv) : Entity(id, std::move(kv)) {
        speed_ = number("speed", 0.0f);
    }
    void spawn(World& world) override {
        at_key_ = std::string(value("start_key"));
        pos_ = origin();
        update(world);
    }
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId) override {
        if (iequals(name, "MoveForwards")) {
            set_direction(world, 1, activator);
        } else if (iequals(name, "MoveBackwards")) {
            set_direction(world, -1, activator);
        } else if (iequals(name, "StopMoving")) {
            set_direction(world, 0, activator);
        } else if (iequals(name, "SetSpeed")) {
            speed_ = static_cast<float>(std::atof(std::string(parameter).c_str()));
        } else if (iequals(name, "SnapToKeyframe")) {
            if (const Entity* k = keyframe(world, parameter)) {
                at_key_ = std::string(k->targetname());
                pos_ = k->origin();
                heading_.clear();
                direction_ = 0;
                set_next_think(std::nullopt);
                update(world);
            }
        } else {
            return false;
        }
        return true;
    }
    void think(World& world) override {
        const Entity* to = keyframe(world, heading_);
        if (direction_ == 0 || !to) {
            return;
        }
        const formats::Vec3 goal = to->origin();
        const float dx = goal[0] - pos_[0], dy = goal[1] - pos_[1], dz = goal[2] - pos_[2];
        const float left = std::sqrt(dx * dx + dy * dy + dz * dz);
        const float step = static_cast<float>(std::max(speed_, 0.0f) * kMoveStep);
        if (left > step) {
            pos_ = {pos_[0] + dx / left * step, pos_[1] + dy / left * step, pos_[2] + dz / left * step};
            update(world);
            set_next_think(world.time() + kMoveStep);
            return;
        }
        // At the keyframe (0x10223a80): its outputs, then on to the next.
        pos_ = goal;
        update(world);
        at_key_ = heading_;
        fire_output(world, "OnReachedKeyframe", activator_);
        if (Entity* k = world.entity(to->id())) {
            k->fire_output(world, "OnReached", activator_);
        }
        heading_ = next_key(world, direction_);
        if (heading_.empty()) {
            // None beyond (0x10223b90).
            fire_output(world, direction_ > 0 ? "OnReachedEnd" : "OnReachedBeginning", activator_);
            direction_ = 0;
            return;
        }
        set_next_think(world.time() + kMoveStep);
    }
    void glide(World& world) override { update(world, on_its_way(world)); }
    void save_state(formats::KvNode& out) const override {
        Entity::save_state(out);
        formats::add_value(out, "at_key", at_key_);
        formats::add_value(out, "heading", heading_);
        formats::add_number(out, "direction", direction_);
        formats::add_number(out, "speed", speed_);
        formats::add_number(out, "x", pos_[0]);
        formats::add_number(out, "y", pos_[1]);
        formats::add_number(out, "z", pos_[2]);
    }
    void load_state(World& world, const formats::KvNode& in) override {
        Entity::load_state(world, in);
        at_key_ = std::string(formats::value_of(in, "at_key"));
        heading_ = std::string(formats::value_of(in, "heading"));
        direction_ = static_cast<int>(formats::number_of(in, "direction"));
        speed_ = static_cast<float>(formats::number_of(in, "speed", speed_));
        pos_ = {static_cast<float>(formats::number_of(in, "x", pos_[0])),
                static_cast<float>(formats::number_of(in, "y", pos_[1])),
                static_cast<float>(formats::number_of(in, "z", pos_[2]))};
        update(world);
        if (direction_ != 0 && !heading_.empty()) {
            set_next_think(world.time() + kMoveStep);
        }
    }

private:
    const Entity* keyframe(const World& world, std::string_view name) const {
        if (name.empty()) {
            return nullptr;
        }
        for (const EntityId id : world.find(name)) {
            const Entity* e = world.entity(id);
            if (e && iequals(e->classname(), "mover_keyframe") && !e->removed()) {
                return e;
            }
        }
        return nullptr;
    }
    // The keyframe after the one it is at, that way; empty if none (a
    // NextKey naming no keyframe ends the line).
    std::string next_key(const World& world, int direction) const {
        if (direction > 0) {
            const Entity* at = keyframe(world, at_key_);
            const Entity* next = at ? keyframe(world, at->value("NextKey")) : nullptr;
            return next ? std::string(next->targetname()) : std::string();
        }
        for (const EntityId id : world.find_by_class("mover_keyframe")) {
            const Entity* e = world.entity(id);
            if (e && !e->removed() && iequals(e->value("NextKey"), at_key_)) {
                return std::string(e->targetname());
            }
        }
        return {};
    }
    // SetDirection: the way it goes already, nothing; a new one, a leg from
    // where it is to the keyframe that way; 0 stops it.
    void set_direction(World& world, int direction, EntityId activator) {
        if (direction == direction_) {
            return;
        }
        activator_ = activator;
        pos_ = on_its_way(world);
        const bool turned = direction_ != 0;
        direction_ = direction;
        if (direction == 0) {
            set_next_think(std::nullopt);
            return;
        }
        // Turned round mid-leg: back to the keyframe it left.
        heading_ = turned && !heading_.empty() && heading_ != at_key_ ? at_key_ : next_key(world, direction);
        if (heading_.empty()) {
            direction_ = 0;
            return;
        }
        set_next_think(world.time() + kMoveStep);
    }
    // Where it is between two steps: on toward its keyframe, not past it.
    formats::Vec3 on_its_way(const World& world) const {
        const Entity* to = direction_ != 0 ? keyframe(world, heading_) : nullptr;
        if (!to) {
            return pos_;
        }
        const formats::Vec3 goal = to->origin();
        const float dx = goal[0] - pos_[0], dy = goal[1] - pos_[1], dz = goal[2] - pos_[2];
        const float left = std::sqrt(dx * dx + dy * dy + dz * dz);
        const float on = static_cast<float>(std::max(speed_, 0.0f) * since_step(world, *this));
        if (left <= on) {
            return goal;
        }
        return {pos_[0] + dx / left * on, pos_[1] + dy / left * on, pos_[2] + dz / left * on};
    }
    void update(World& world) { update(world, pos_); }
    void update(World& world, const formats::Vec3& at) {
        const formats::Vec3 o = origin();
        const formats::Vec3 d{at[0] - o[0], at[1] - o[1], at[2] - o[2]};
        set_motion(world, d[0] == 0 && d[1] == 0 && d[2] == 0 ? std::nullopt
                                                           : std::optional<Transform>(Transform::translate(d)));
        world.note_moved(id());
    }

    float speed_ = 0;
    int direction_ = 0;
    std::string at_key_, heading_;
    formats::Vec3 pos_{};
    EntityId activator_ = kNoEntity;
};

// prop_clockhand (CPropClockHand, vampire.dll 0x1012d950; docs/scripting/werewolf.md#the-cable-car):
// a model turned like a clock's hand by a hud_timer (timer_entity): about its
// angle rotational_axis (0 pitch, 1 yaw, 2 roll, the default) by the time
// gone on the timer, in units (0 seconds, 1 minutes, 2 hours), times 360
// over units_per_rot (60). With no timer, by the time since it spawned. Each
// tick (0x1012dbd0). (timer_elapsed is read by nothing.) The observatory
// station's two clocks turn once over the cable car's 240 seconds.
class PropClockHand final : public Entity {
public:
    using Entity::Entity;
    void spawn(World& world) override {
        home_ = parse_vec3(value("angles"));
        spawned_ = world.time();
        set_next_think(world.time() + kMoveStep);
    }
    void think(World& world) override {
        float elapsed = static_cast<float>(world.time() - spawned_);
        if (const std::string_view timer = value("timer_entity"); !timer.empty()) {
            const auto ids = world.find(timer);
            for (const HudTimerReading& r : hud_timers(world)) {
                if (!ids.empty() && r.id == ids.front()) {
                    elapsed = r.elapsed;
                }
            }
        }
        const int units = static_cast<int>(number("units", 0.0f));
        const float per = units == 2 ? 3600.0f : units == 1 ? 60.0f : 1.0f;
        const float per_rot = std::max(number("units_per_rot", 60.0f), 1e-3f);
        formats::Vec3 angles = home_;
        const int axis = std::clamp(static_cast<int>(number("rotational_axis", 2.0f)), 0, 2);
        angles[static_cast<std::size_t>(axis)] += elapsed / per * 360.0f / per_rot;
        const formats::Vec3 o = origin();
        set_motion(world, angle_pose(o, angles).after(inverse(angle_pose(o, home_))));
        set_next_think(world.time() + kMoveStep);
    }

private:
    formats::Vec3 home_{};
    double spawned_ = 0;
};

// prop_largehull_ignore (CPropLargeHullIgnore, 0x10194270): a model prop
// the werewolf walks through (its second flag word's 0x8, which the
// werewolf's ShouldIgnoreCollision and NavIgnoreCollision skip). Its other
// flags (not sound-occluding, NPC-transparent) are a prop's. 31 in
// sp_observatory_2 (the stairs' broken pieces, the signs).
class PropLargeHullIgnore final : public Entity {
public:
    using Entity::Entity;
};

// func_areaportal: its portal starts closed unless StartOpen is 1 (or the key
// is missing, the editor's default); Open and Close set it. Doors naming it
// set it too.
class FuncAreaPortal final : public Entity {
public:
    using Entity::Entity;
    void spawn(World& world) override {
        const std::string_view start = value("StartOpen");
        world.set_portal_open(portal(), start.empty() || start == "1");
    }
    bool input(World& world, std::string_view name, std::string_view, EntityId, EntityId) override {
        if (iequals(name, "Open") || iequals(name, "Close")) {
            world.set_portal_open(portal(), iequals(name, "Open"));
            return true;
        }
        if (iequals(name, "Toggle")) {
            world.set_portal_open(portal(), !world.portal_open(portal()));
            return true;
        }
        return false;
    }

private:
    int portal() const { return static_cast<int>(number("portalnumber")); }
};

// func_elevator (CFuncElevator, vampire.dll; docs/scripting/elevators.md):
// a brush moved straight up or down between up to eight floors, "floor1" to
// "floor8" the world heights of its origin at each, "numfloors" of them used,
// at "speed". It spawns at floor 1, unlocked (0x1020f220: the "locked" key
// is overwritten there). GotoFloor N (0x1020f3f0), unless it is moving or
// locked: at floor N already, that floor's outputs again; else it sets off,
// OnMoveStart (the input's activator) and "startsound", and as it arrives
// "stopsound" in its place, then OnReachFloorAny and OnReachFloorN, itself the activator
// (0x1020f6c0, 0x1020f700). OnPassFloorAny and OnPassFloorN as it goes by a
// floor between (its think, 0x1020f5d0). SnapToFloor N puts it there at
// once, no outputs (0x1020f330); Lock and Unlock (0x1020f2c0, 0x1020f2e0);
// CallCurrentFloorOutputs, not while moving (0x1020f300).
class FuncElevator final : public Entity {
public:
    FuncElevator(EntityId id, formats::BspEntityPairs kv) : Entity(id, std::move(kv)) {
        speed_ = std::max(number("speed", 100.0f), 1e-3f);
        floors_ = std::clamp(static_cast<int>(number("numfloors", 0.0f)), 0, 8);
        for (int i = 0; i < 8; ++i) {
            height_[static_cast<std::size_t>(i)] = number("floor" + std::to_string(i + 1), 0.0f);
        }
    }

    void spawn(World& world) override {
        z_ = origin()[2];
        current_ = 0;
        target_ = 0;
        locked_ = false;
        update_motion(world);
    }

    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId) override {
        const int floor = std::atoi(std::string(parameter).c_str()) - 1;
        if (iequals(name, "GotoFloor")) {
            go_to(world, floor, activator);
        } else if (iequals(name, "SnapToFloor")) {
            if (valid(floor) && floor != current_) {
                set_next_think(std::nullopt);
                current_ = target_ = floor;
                z_ = height(floor);
                update_motion(world);
            }
        } else if (iequals(name, "Lock")) {
            locked_ = true;
        } else if (iequals(name, "Unlock")) {
            locked_ = false;
        } else if (iequals(name, "CallCurrentFloorOutputs")) {
            if (current_ >= 0) {
                reach(world, current_);
            }
        } else {
            return false;
        }
        return true;
    }

    void think(World& world) override {
        if (current_ >= 0) {
            return;
        }
        const double goal = height(target_);
        const double step = kMoveStep * speed_;
        const bool up = goal > z_;
        z_ = up ? std::min(z_ + step, goal) : std::max(z_ - step, goal);
        update_motion(world);
        // The floors gone by (OpenBL: only those strictly between where it
        // set off and where it goes; the original's think also fires them
        // for unused floors, heights left at 0, below a lift going up).
        for (int i = 1; i < floors_; ++i) {
            auto& passed = passed_[static_cast<std::size_t>(i)];
            if (!passed && (up ? z_ > height(i) : z_ < height(i))) {
                passed = true;
                fire_output(world, "OnPassFloorAny", id());
                fire_output(world, "OnPassFloor" + std::to_string(i + 1), id());
            }
        }
        if (z_ != goal) {
            set_next_think(world.time() + kMoveStep);
            return;
        }
        stop_move_sounds(world, *this, true);
        reach(world, target_);
    }
    void glide(World& world) override {
        if (current_ < 0) {
            const double goal = height(target_), on = since_step(world, *this) * speed_;
            move_to(world, goal > z_ ? std::min(z_ + on, goal) : std::max(z_ - on, goal));
        }
    }

    bool is_locked(const World&) const override { return locked_; }

    // OpenBL's saves: where it is, the floor it is at (-1 moving) and is
    // going to, locked.
    void save_state(formats::KvNode& out) const override {
        Entity::save_state(out);
        formats::add_number(out, "z", z_);
        formats::add_number(out, "current", current_);
        formats::add_number(out, "target", target_);
        formats::add_value(out, "locked", locked_ ? "1" : "0");
    }
    void load_state(World& world, const formats::KvNode& in) override {
        Entity::load_state(world, in);
        z_ = formats::number_of(in, "z", origin()[2]);
        current_ = static_cast<int>(formats::number_of(in, "current"));
        target_ = static_cast<int>(formats::number_of(in, "target"));
        locked_ = formats::value_of(in, "locked") == "1";
        update_motion(world);
        set_next_think(current_ < 0 ? std::optional<double>(world.time() + kMoveStep) : std::nullopt);
    }
    // The original's saves: m_nCurrFloor, m_nTargetFloor, m_bLocked, and
    // where it stood.
    void restore(World& world, const SavedFields& saved) override {
        Entity::restore(world, saved);
        current_ = saved_int(saved, "m_nCurrFloor", 0);
        target_ = saved_int(saved, "m_nTargetFloor", current_ < 0 ? 0 : current_);
        locked_ = saved_int(saved, "m_bLocked") != 0;
        if (const auto at = saved_vec3(saved, "m_vecAbsOrigin")) {
            z_ = (*at)[2];
        } else if (current_ >= 0) {
            z_ = height(current_);
        }
        update_motion(world);
        set_next_think(current_ < 0 ? std::optional<double>(world.time() + kMoveStep) : std::nullopt);
    }

private:
    // Floors past numfloors are refused (OpenBL; the original lets one more
    // through, to whatever height that unused floor has, 0 if unset).
    bool valid(int floor) const { return floor >= 0 && floor < floors_; }
    double height(int floor) const { return height_[static_cast<std::size_t>(std::clamp(floor, 0, 7))]; }

    void go_to(World& world, int floor, EntityId activator) {
        if (current_ < 0 || locked_) {
            return;
        }
        if (floor == current_) {
            reach(world, floor);
            return;
        }
        if (!valid(floor)) {
            std::fprintf(stderr, "Elevator asked to go to invalid floor %d\n", floor);
            return;
        }
        const double from = z_, goal = height(floor);
        for (int i = 0; i < 8; ++i) {
            const double h = height(i);
            passed_[static_cast<std::size_t>(i)] = !(std::min(from, goal) < h && h < std::max(from, goal));
        }
        target_ = floor;
        current_ = -1;
        fire_output(world, "OnMoveStart", activator);
        start_move_sounds(world, *this);
        set_next_think(world.time() + kMoveStep);
    }

    void reach(World& world, int floor) {
        fire_output(world, "OnReachFloorAny", id());
        fire_output(world, "OnReachFloor" + std::to_string(floor + 1), id());
        current_ = floor;
    }

    void update_motion(World& world) { move_to(world, z_); }
    void move_to(World& world, double z) {
        const float dz = static_cast<float>(z - origin()[2]);
        set_motion(world, dz != 0.0f ? std::optional<Transform>(Transform::translate({0.0f, 0.0f, dz})) : std::nullopt);
    }

    double speed_ = 100.0;
    int floors_ = 0;
    std::array<float, 8> height_{};
    std::array<bool, 8> passed_{};
    double z_ = 0.0;
    int current_ = 0; // -1 while moving.
    int target_ = 0;
    bool locked_ = false;
};

} // namespace

void add_mover_classes(EntityClasses& classes) {
    classes["func_door"] = make<FuncDoor>();
    classes["func_door_rotating"] = make<FuncDoorRotating>();
    classes["func_movelinear"] = make<FuncMoveLinear>();
    classes["func_rotating"] = make<FuncRotating>();
    classes["prop_mover"] = make<PropMover>();
    classes["func_areaportal"] = make<FuncAreaPortal>();
    classes["func_keyframed_mover"] = make<FuncKeyframedMover>();
    classes["func_elevator"] = make<FuncElevator>();
    classes["mover_keyframe"] = make<MoverKeyframe>();
    classes["prop_clockhand"] = make<PropClockHand>();
    classes["prop_largehull_ignore"] = make<PropLargeHullIgnore>();
}

} // namespace openbl::sim
