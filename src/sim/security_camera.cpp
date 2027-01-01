// security_camera (docs/scripting/cameras.md#the-security-cameras):
// vampire.dll's CSecCamera, read from its functions at 0x1020c010 to
// 0x1020d0c0 and the CBreakableProp and CBaseAnimating code they call.

#include "openbl/sim/security_camera.hpp"

#include "classes.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/state_tree.hpp"
#include "openbl/sim/perception.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>

namespace openbl::sim {

namespace {

constexpr double kThinkEvery = 0.1; // SecCameraThink's next think.
constexpr double kLookEvery = 0.25; // m_nLookTimer.
// Its turn is moved each tick, as the movers' (World's clock in 66ths).
constexpr double kMoveStep = 1.0 / 66.0;
// A timer due now is due: the clock's tenths are summed in doubles
// (*OpenBL's*; the original's float clock ticks past them).
constexpr double kEpsilon = 1e-6;
constexpr int kChannel = 3; // CHAN_ITEM: its one sound at a time.
// What hides the player from it: MASK_OPAQUE (solid, slime, opaque and
// moveable). Not windows, nor characters.
constexpr std::int32_t kOpaqueMask = 0x4091;

formats::Vec3 parse_vec3(std::string_view text) {
    formats::Vec3 v{};
    std::sscanf(std::string(text).c_str(), "%f %f %f", &v[0], &v[1], &v[2]);
    return v;
}

std::string vec3_text(const formats::Vec3& v) {
    char s[96];
    std::snprintf(s, sizeof s, "%.9g %.9g %.9g", v[0], v[1], v[2]);
    return s;
}

enum State {
    kPausedAtFirst = 0,
    kPausedAtSecond = 1,
    kPanToSecond = 2,
    kPanToFirst = 3,
    kZoomIn = 4,
    kZoomOut = 5,
    kAlarm = 6,
    kOff = 7,
    kResume = 8,
};

} // namespace

SecurityCamera::SecurityCamera(EntityId id, formats::BspEntityPairs kv) : Entity(id, std::move(kv)) {
    turn_time_ = number("turntime");
    pause_time_ = number("pausetime");
    rot_degrees_ = number("rotdegrees");
    range_ = number("radius");
    blind_ = number("blindspot");
    zoom_time_ = number("zoom_time", 1.5f);
    pan_sound_ = value("pansnd");
    zoom_in_sound_ = value("zoominsnd");
    zoom_out_sound_ = value("zoomoutsnd");
    alarm_sound_ = value("alarmsnd");
    if (const std::string_view a = value("angles"); !a.empty()) {
        home_ = parse_vec3(a);
    } else {
        home_[1] = number("angle");
    }
    angles_ = home_;
}

void SecurityCamera::spawn(World& world) {
    Entity::spawn(world);
    // CBreakableProp's Spawn (0x1018f340): with health it takes damage,
    // without only its events. CBaseProp's (0x1018df70): its sequence's
    // clock started now, played at no rate, at its start.
    health_ = static_cast<int>(number("health"));
    takes_ = health_ > 0 ? Takes::Yes : Takes::EventsOnly;
    anim_time_ = world.time();
    // Its own (0x1020c0d0): it flies free (MOVETYPE_NOCLIP), turning the
    // whole degrees of rotdegrees in turntime; its first angles the map's,
    // its second turned rotdegrees about its height (m_vecMoveDir 0 1 0);
    // paused at its first; its cone the cosine of half its fieldofview;
    // on.
    rot_speed_ = static_cast<float>(std::abs(static_cast<int>(rot_degrees_))) / turn_time_;
    idle1_ = home_;
    idle2_ = home_;
    idle2_[1] += rot_degrees_;
    set_state(world, kPausedAtFirst);
    cos_fov_ = std::cos(number("fieldofview") * 0.5f * 0.0174533f);
    enabled_ = true;
}

void SecurityCamera::activate(World& world) {
    Entity::activate(world);
    // 0x1020c250: it thinks a tenth of a second on, its state due at once.
    state_timer_ = 0;
    next_brain_ = world.time() + kThinkEvery;
    schedule(world);
}

void SecurityCamera::think(World& world) {
    const double now = world.time();
    // Its turn, moved each tick as the engine moves it; at its end MoveDone
    // (before its think, as a tick's movement comes before the think due
    // then: the turns end between the tenths in the original).
    if (turn_) {
        if (now + kEpsilon >= turn_->start + turn_->seconds) {
            move_done(world);
        } else {
            angles_ = angles_at(now);
            update_motion(world);
        }
    }
    // Killed: CBreakablePropBreakThink, in place of its own.
    if (breaking_ && now + kEpsilon >= break_at_) {
        breaking_ = false;
        break_apart(world, breaker_);
        return;
    }
    if (next_brain_ >= 0 && now + kEpsilon >= next_brain_) {
        brain(world);
    }
    publish(world);
    schedule(world);
}

// SecCameraThink (0x1020c2a0), every tenth of a second, on or off: on, its
// state moves on when due; every quarter of a second it looks, and seeing
// the player, unless zooming in or alarmed, zooms in; zooming in or out,
// its sequence plays over zoom_time, and played to its end it holds the
// zoomed pose (zoom_idle) or its idle.
void SecurityCamera::brain(World& world) {
    const double now = world.time();
    if (enabled_) {
        update_state(world);
        if (look_timer_ < now) {
            const bool seen = looks_at_player(world);
            look_timer_ = now + kLookEvery;
            if (seen && state_ != kZoomIn && state_ != kAlarm) {
                set_state(world, kZoomIn);
            }
        }
        if (state_ == kZoomIn || state_ == kZoomOut) {
            playback_ = 1.0f / zoom_time_;
            advance_frame(world);
            if (finished_ && state_ == kZoomOut) {
                set_sequence(world, "idle");
            }
            if (finished_ && state_ == kZoomIn) {
                set_sequence(world, "zoom_idle");
            }
        }
    }
    next_brain_ = now + kThinkEvery;
}

// UpdateState (0x1020c3d0): its state's time up, the next. Paused, it pans
// to the other angle; at the end of a pan (OnPanToEnd at the second,
// OnPanToStart at the first, itself the activator) it pauses; zoomed in, it
// sounds its alarm if it sees the player still, else zooms out; zoomed out
// it pans back to its second angle, and from there pauses.
void SecurityCamera::update_state(World& world) {
    if (state_timer_ > world.time() + kEpsilon) {
        return;
    }
    switch (state_) {
    case kPausedAtFirst:
        set_state(world, kPanToSecond);
        break;
    case kPausedAtSecond:
        set_state(world, kPanToFirst);
        break;
    case kPanToSecond:
        fire_output(world, "OnPanToEnd", id());
        set_state(world, kPausedAtSecond);
        break;
    case kPanToFirst:
        fire_output(world, "OnPanToStart", id());
        set_state(world, kPausedAtFirst);
        break;
    case kZoomIn:
        set_state(world, looks_at_player(world) ? kAlarm : kZoomOut);
        break;
    case kZoomOut:
        set_state(world, kResume);
        break;
    case kAlarm:
    case kOff:
        break;
    case kResume:
        set_state(world, kPausedAtSecond);
        break;
    default:
        enabled_ = false; // "Security Camera has unrecognized state!"
        break;
    }
}

// SetState (0x1020c4f0). Its pans' timers are set after the move starts,
// so a move already at its end (done at once, its state moved on) has its
// new state's timer overwritten, as the original's.
void SecurityCamera::set_state(World& world, int state) {
    if (state < kPausedAtFirst || state > kResume) {
        state = kOff; // "Security Camera wants unrecognized state!"
    }
    state_ = state;
    const double now = world.time();
    switch (state) {
    case kPausedAtFirst:
    case kPausedAtSecond:
        state_timer_ = now + pause_time_;
        break;
    case kPanToSecond:
        angular_move(world, idle2_);
        state_timer_ = now + turn_time_;
        play(world, pan_sound_);
        break;
    case kPanToFirst:
        angular_move(world, idle1_);
        state_timer_ = now + turn_time_;
        play(world, pan_sound_);
        break;
    case kZoomIn:
        state_timer_ = now + zoom_time_;
        stop_rotation(world);
        set_sequence(world, "zoom_in");
        play(world, zoom_in_sound_);
        set_skin(world, 2);
        break;
    case kZoomOut:
        state_timer_ = now + zoom_time_;
        set_sequence(world, "zoom_out");
        play(world, zoom_out_sound_);
        break;
    case kAlarm: {
        state_timer_ = 0;
        stop_rotation(world);
        const Player* p = world.player();
        fire_output(world, "OnPlayerDiscovered", p ? p->id() : kNoEntity);
        play(world, alarm_sound_);
        set_skin(world, 1);
        enabled_ = false;
        spotted_ = true;
        break;
    }
    case kOff:
        state_timer_ = 0;
        stop_rotation(world);
        enabled_ = false;
        stop_sound(world);
        set_skin(world, 0);
        spotted_ = false;
        break;
    case kResume: {
        set_skin(world, 0);
        angular_move(world, idle2_);
        // Its timer: the whole degrees of yaw left over its speed.
        const int left = std::abs(static_cast<int>(idle2_[1] - angles_[1]));
        state_timer_ = now + static_cast<double>(static_cast<float>(left) / rot_speed_);
        play(world, pan_sound_);
        break;
    }
    }
}

formats::Vec3 SecurityCamera::angles_at(double time) const {
    if (!turn_) {
        return angles_;
    }
    const double t = turn_->seconds > 0 ? std::clamp((time - turn_->start) / turn_->seconds, 0.0, 1.0) : 1.0;
    formats::Vec3 a{};
    for (std::size_t k = 0; k < 3; ++k) {
        a[k] = turn_->from[k] + (turn_->to[k] - turn_->from[k]) * static_cast<float>(t);
    }
    return a;
}

// AngularMove (CBaseToggle's, 0x101c17e0): to `to` at its speed, its angles
// turning evenly over the length of the turn by the speed; already there,
// done at once (MoveDone). No speed (a turntime of 0 or rotdegrees of 0
// besides), it never sets off; its state's timer moves it on.
void SecurityCamera::angular_move(World& world, const formats::Vec3& to) {
    angles_ = angles_at(world.time());
    turn_.reset();
    final_ = to;
    if (angles_ == to) {
        move_done(world);
        return;
    }
    const float length = std::hypot(to[0] - angles_[0], to[1] - angles_[1], to[2] - angles_[2]);
    const float seconds = length / rot_speed_;
    if (std::isfinite(seconds)) {
        turn_ = Turn{angles_, to, world.time(), seconds};
    }
}

// 0x1020c820: it stops where it is.
void SecurityCamera::stop_rotation(World& world) {
    angles_ = angles_at(world.time());
    turn_.reset();
    update_motion(world);
}

// MoveDone (0x1020c850): its sound stopped; at its final angles, still
// (AngularMoveDone, 0x101c19e0); its state due now.
void SecurityCamera::move_done(World& world) {
    stop_sound(world);
    angles_ = final_;
    turn_.reset();
    update_motion(world);
    state_timer_ = world.time();
    update_state(world);
}

void SecurityCamera::update_motion(World& world) {
    if (angles_ == home_) {
        set_motion(world, std::nullopt);
    } else {
        const formats::Vec3 o = origin();
        set_motion(world, angle_pose(o, angles_).after(inverse(angle_pose(o, home_))));
    }
    world.note_moved(id());
}

// PlaySound (0x1020c9a0): the last stopped; the alarm at full volume,
// heard to twice its radius; the rest at 0.6, to 1.25 times it.
void SecurityCamera::play(World& world, const std::string& path) {
    stop_sound(world);
    sound_ = path;
    if (path.empty()) {
        return;
    }
    const bool alarm = path == alarm_sound_;
    const float radius = (alarm ? 2.0f : 1.25f) * range_;
    sound_id_ =
        world.play_on_channel(id(), kChannel, path, alarm ? 1.0f : 0.6f, soundlevel_for_radius(radius));
}

// StopSound (0x1020c890).
void SecurityCamera::stop_sound(World& world) {
    if (sound_id_ != 0) {
        world.stop_sound(sound_id_);
        sound_id_ = 0;
    }
    sound_.clear();
}

// SetSequence (0x1020cbf0): by its label, else the model's first ("Security
// Camera no sequence named:%s": cam.mdl has only its idle).
// ResetSequenceInfo (0x10090950): at the normal rate, not finished. The
// cycle is not reset: it carries on from the last sequence's.
void SecurityCamera::set_sequence(World& world, std::string_view label) {
    const std::string_view model = value("model");
    sequence_ = world.sequence_seconds(model, label) ? std::string(label) : std::string("#0");
    loops_ = world.sequence_loops(model, sequence_);
    playback_ = 1.0f;
    finished_ = false;
}

// StudioFrameAdvance (0x1008f120), as the camera calls it (an interval of
// 0, which is a tenth of a second): the cycle moves on by the time since it
// last did, plus that tenth, at the sequence's rate times the playback's.
// Past its end it wraps if it loops, else stays at its end; either way the
// sequence is finished. So only the first zoom plays: the cycle stays at
// the end of the idle after it, and with the time since then the next
// zoom in, and every zoom out, are at their ends at once.
void SecurityCamera::advance_frame(World& world) {
    const double now = world.time();
    if (prev_anim_time_ == 0) {
        prev_anim_time_ = now;
        anim_time_ = now;
    }
    const double interval = kThinkEvery + now - anim_time_;
    if (interval <= 0.001) {
        return;
    }
    prev_anim_time_ = anim_time_;
    const float seconds = world.sequence_seconds(value("model"), sequence_).value_or(0.0f);
    const float rate = seconds > 0 ? 1.0f / seconds : 0.0f;
    cycle_ += rate * playback_ * static_cast<float>(interval);
    anim_time_ += interval;
    if (cycle_ < 0.0f || cycle_ >= 1.0f) {
        cycle_ =
            loops_ ? cycle_ - static_cast<float>(static_cast<int>(cycle_)) : (cycle_ < 0.0f ? 0.0f : 1.0f);
        finished_ = true;
    }
}

// For the client to pose it by (Entity::animation). Zooming, its cycle's
// line as it moves on, passing each value a tenth of a second after the
// camera reached it (the client draws what it was sent a tenth ago); else
// held where it stopped. Before its first zoom it has none: its first
// sequence at its start, as the renderer draws it.
void SecurityCamera::publish(World& world) {
    if (sequence_.empty()) {
        return;
    }
    const float seconds = world.sequence_seconds(value("model"), sequence_).value_or(0.0f);
    const bool moving = enabled_ && (state_ == kZoomIn || state_ == kZoomOut) && seconds > 0;
    Animation a;
    a.sequence = sequence_;
    a.loops = loops_;
    if (moving) {
        a.seconds = seconds * zoom_time_;
        a.started = anim_time_ - static_cast<double>(cycle_) * a.seconds;
    } else {
        a.seconds = seconds;
        a.held = world.time();
        a.started = a.held - static_cast<double>(cycle_) * seconds;
    }
    // Only a change: the same sequence moving on, or held at the same cycle.
    if (const auto& was = animation();
        was && was->sequence == a.sequence && was->loops == a.loops && (was->held >= 0) == (a.held >= 0)) {
        const bool same = moving ? was->started == a.started && was->seconds == a.seconds
                                 : was->held - was->started == a.held - a.started;
        if (same) {
            return;
        }
    }
    set_animation(world, std::move(a));
}

bool SecurityCamera::in_view_cone(const World& world, const formats::Vec3& target) const {
    const formats::Vec3 a = angles_at(world.time());
    const float pitch = a[0] * 0.0174533f, yaw = a[1] * 0.0174533f;
    const float fx = std::cos(pitch) * std::cos(yaw), fy = std::cos(pitch) * std::sin(yaw);
    const formats::Vec3 o = origin();
    const float dx = target[0] - o[0], dy = target[1] - o[1];
    const float length = std::sqrt(dx * dx + dy * dy);
    if (length == 0.0f) {
        return 0.0f > cos_fov_;
    }
    return dx / length * fx + dy / length * fy > cos_fov_;
}

bool SecurityCamera::looks_at_player(World& world) const {
    // Spawnflag 1: it never looks (the Ventrue tower's).
    Player* p = world.player();
    if ((spawnflags() & 1) != 0 || !p) {
        return false;
    }
    // Obfuscated (0x10146a80: the power in force and its cover holding).
    if (world.perception().obfuscated(world)) {
        return false;
    }
    // Within its radius and out of its blind spot, across the ground, from
    // its origin to theirs.
    const formats::Vec3 o = origin(), feet = p->feet();
    const float distance =
        std::sqrt((feet[0] - o[0]) * (feet[0] - o[0]) + (feet[1] - o[1]) * (feet[1] - o[1]));
    if (distance > range_ || distance < blind_) {
        return false;
    }
    const formats::Vec3 eye = p->eye();
    if (!in_view_cone(world, eye)) {
        return false;
    }
    // Its PVS holding them (0x101d1800) is left to the line (*OpenBL's*):
    // nothing opaque from its origin to their eyes, itself not in the way.
    return world.trace(o, eye, {0, 0, 0}, {0, 0, 0}, kOpaqueMask, id()).fraction >= 1.0f;
}

// CBreakableProp::OnTakeDamage (0x1018f400), through CBaseEntity's: the
// health lost (whole points, cut short), OnHealthChanged with what is
// left; at 0 it breaks a moment later. (Its push is nothing: it has no
// body that moves.)
bool SecurityCamera::take_damage(World& world, const Damage& d) {
    if (takes_ == Takes::No || removed()) {
        return false;
    }
    if (takes_ == Takes::Yes) {
        health_ = static_cast<int>(static_cast<float>(health_) - d.points);
        if (health_ <= 0) {
            killed(world, d.attacker);
        }
    }
    fire_output(world, "OnHealthChanged", d.attacker, std::to_string(health_));
    schedule(world);
    return true;
}

// Event_Killed (0x1018f580): it takes no more damage, and its think is now
// CBreakablePropBreakThink, 0.001 s on: it no longer looks nor moves its
// state on.
void SecurityCamera::killed(World& world, EntityId breaker) {
    takes_ = Takes::No;
    breaker_ = breaker;
    breaking_ = true;
    break_at_ = world.time() + 0.001;
    next_brain_ = -1;
}

// Break (0x1020c7f0): its sound stopped, then CBreakableProp's
// (0x1018fb90): OnBreak, its gibs, its explosion, and it is gone.
void SecurityCamera::break_apart(World& world, EntityId breaker) {
    stop_sound(world);
    takes_ = Takes::No;
    fire_output(world, "OnBreak", breaker);
    // *OpenBL's:* a camera whose model lists no gibs (cam.mdl, the Ventrue
    // tower's and the clinic's) leaves the museum camera's; the original's
    // vanishes.
    spawn_prop_gibs(world, *this, breaker, "models/scenery/furniture/securitycam/securitycam.mdl");
    if (const std::string_view params = value("explosion_params"); !params.empty()) {
        world.explode(params, world.world_center(id()), id());
    }
    world.remove(id());
}

bool SecurityCamera::input(World& world, std::string_view name, std::string_view parameter,
                           EntityId activator, EntityId caller) {
    // Enable (0x1020d080) turns it on and back to its second angle; Disable
    // (0x1020d0b0) off where it is; Toggle (0x1020d050) the one it is not.
    if (formats::iequals(name, "Toggle")) {
        return input(world, enabled_ ? "Disable" : "Enable", parameter, activator, caller);
    }
    if (formats::iequals(name, "Enable")) {
        enabled_ = true;
        set_state(world, kResume);
    } else if (formats::iequals(name, "Disable")) {
        enabled_ = false;
        set_state(world, kOff);
    } else if (formats::iequals(name, "Break")) {
        // CBreakableProp's inputs (0x1058d340 on): Break at once; SetHealth,
        // AddHealth and RemoveHealth fire OnHealthChanged and break it at 0
        // or less.
        breaking_ = false;
        break_apart(world, activator);
        return true;
    } else if (formats::iequals(name, "SetHealth") || formats::iequals(name, "AddHealth") ||
               formats::iequals(name, "RemoveHealth")) {
        const int n = std::atoi(std::string(parameter).c_str());
        health_ = formats::iequals(name, "SetHealth")   ? n
                  : formats::iequals(name, "AddHealth") ? health_ + n
                                                        : health_ - n;
        fire_output(world, "OnHealthChanged", activator, std::to_string(health_));
        if (health_ <= 0 && takes_ != Takes::No) {
            breaking_ = false;
            break_apart(world, activator);
            return true;
        }
    } else {
        return Entity::input(world, name, parameter, activator, caller);
    }
    publish(world);
    schedule(world);
    return true;
}

// Its next think: its own every tenth, its turn each tick and at its end,
// its break.
void SecurityCamera::schedule(World& world) {
    double next = std::numeric_limits<double>::infinity();
    if (next_brain_ >= 0) {
        next = next_brain_;
    }
    if (turn_) {
        next = std::min({next, world.time() + kMoveStep, turn_->start + turn_->seconds});
    }
    if (breaking_) {
        next = std::min(next, break_at_);
    }
    set_next_think(std::isfinite(next) ? std::optional<double>(next) : std::nullopt);
}

void SecurityCamera::save_state(formats::KvNode& out) const {
    Entity::save_state(out);
    formats::add_value(out, "enabled", enabled_ ? "1" : "0");
    formats::add_value(out, "spotted", spotted_ ? "1" : "0");
    formats::add_number(out, "state", state_);
    formats::add_number(out, "state_timer", state_timer_);
    formats::add_number(out, "look_timer", look_timer_);
    formats::add_number(out, "next_think_own", next_brain_);
    formats::add_value(out, "angles_now", vec3_text(angles_));
    formats::add_value(out, "final_angles", vec3_text(final_));
    if (turn_) {
        char line[256];
        std::snprintf(line, sizeof line, "%s %s %.17g %.17g", vec3_text(turn_->from).c_str(),
                      vec3_text(turn_->to).c_str(), turn_->start, turn_->seconds);
        formats::add_value(out, "turn", line);
    }
    formats::add_value(out, "sound", sound_);
    formats::add_value(out, "sequence", sequence_);
    formats::add_value(out, "sequence_loops", loops_ ? "1" : "0");
    formats::add_number(out, "cycle", cycle_);
    formats::add_number(out, "playback", playback_);
    formats::add_number(out, "anim_time", anim_time_);
    formats::add_number(out, "prev_anim_time", prev_anim_time_);
    formats::add_value(out, "sequence_finished", finished_ ? "1" : "0");
    formats::add_number(out, "health", health_);
    formats::add_number(out, "takes_damage", static_cast<int>(takes_));
    if (breaking_) {
        formats::add_number(out, "breaker", breaker_);
        formats::add_number(out, "break_at", break_at_);
    }
}

void SecurityCamera::load_state(World& world, const formats::KvNode& in) {
    Entity::load_state(world, in);
    if (!in.find("state")) {
        return;
    }
    enabled_ = formats::value_of(in, "enabled") == "1";
    spotted_ = formats::value_of(in, "spotted") == "1";
    state_ = static_cast<int>(formats::number_of(in, "state"));
    state_timer_ = formats::number_of(in, "state_timer");
    look_timer_ = formats::number_of(in, "look_timer");
    next_brain_ = formats::number_of(in, "next_think_own", -1);
    angles_ = parse_vec3(formats::value_of(in, "angles_now"));
    final_ = parse_vec3(formats::value_of(in, "final_angles"));
    turn_.reset();
    Turn t;
    const std::string line(formats::value_of(in, "turn"));
    if (std::sscanf(line.c_str(), "%f %f %f %f %f %f %lf %lf", &t.from[0], &t.from[1], &t.from[2], &t.to[0],
                    &t.to[1], &t.to[2], &t.start, &t.seconds) == 8) {
        turn_ = t;
    }
    sequence_ = std::string(formats::value_of(in, "sequence"));
    loops_ = formats::value_of(in, "sequence_loops") == "1";
    cycle_ = static_cast<float>(formats::number_of(in, "cycle"));
    playback_ = static_cast<float>(formats::number_of(in, "playback"));
    anim_time_ = formats::number_of(in, "anim_time");
    prev_anim_time_ = formats::number_of(in, "prev_anim_time");
    finished_ = formats::value_of(in, "sequence_finished") == "1";
    health_ = static_cast<int>(formats::number_of(in, "health"));
    takes_ = static_cast<Takes>(static_cast<int>(formats::number_of(in, "takes_damage", 1)));
    breaking_ = in.find("breaker") != nullptr;
    breaker_ = breaking_ ? static_cast<EntityId>(formats::number_of(in, "breaker")) : kNoEntity;
    break_at_ = formats::number_of(in, "break_at");
    update_motion(world);
    // Its sound again, if it was one that loops; a sound played once and over
    // is not. The maps' camera sounds, the alarm too, carry no loop.
    sound_id_ = 0;
    if (const std::string sound = sound_; !sound.empty()) {
        sound_.clear();
        if (const auto file = world.sound_file(sound); file && file->loops) {
            play(world, sound);
        } else {
            sound_ = sound;
        }
    }
    schedule(world);
}

void add_security_camera_classes(EntityClasses& classes) {
    classes["security_camera"] = make<SecurityCamera>();
}

} // namespace openbl::sim
