#pragma once

// The security cameras (docs/scripting/cameras.md#the-security-cameras):
// security_camera, vampire.dll's CSecCamera, a breakable prop
// (CBreakableProp). A camera on the wall that pans between its two angles,
// pausing at each, and looks for the player in a narrow cone. Finding them
// it stops and zooms in; seeing them still when the zoom is done, it sounds
// its alarm (OnPlayerDiscovered) and watches them; else it zooms out and
// pans on. Shot or struck it breaks as a breakable prop does. An
// npc_VCameraSecurity (openbl/sim/npc_camera.hpp) sees through one that
// has sounded its alarm.
//
// Threading (docs/ARCHITECTURE.md, decision 7): it thinks as every entity
// does, in the world's time order, and writes only itself (its outputs and
// its sound go through the world as any entity's); the npc_VCameraSecurity
// looking through it only reads it.

#include "openbl/sim/entity.hpp"
#include "openbl/sim/sound.hpp"

#include <optional>
#include <string>
#include <string_view>

namespace openbl::sim {

class World;

class SecurityCamera final : public Entity {
public:
    SecurityCamera(EntityId id, formats::BspEntityPairs kv);

    void spawn(World& world) override;
    void activate(World& world) override;
    void think(World& world) override;
    // Enable, Disable and Toggle; CBreakableProp's Break, SetHealth,
    // AddHealth and RemoveHealth.
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override;
    bool take_damage(World& world, const Damage& d) override;
    // Every breakable prop is (CBreakableProp's Spawn adds the flag
    // 0x20000000): melee swings and blasts reach it until it breaks.
    bool breakable() const override { return takes_ != Takes::No; }
    void save_state(formats::KvNode& out) const override;
    void load_state(World& world, const formats::KvNode& in) override;

    // InViewCone (0x1020cc60): `target` (the player's eyes) within its cone,
    // across the ground: the way to it, flat, against the way the camera
    // faces, pitch and all (so a camera tipped down sees a narrower cone).
    bool in_view_cone(const World& world, const formats::Vec3& target) const;
    // LookForPlayer (0x1020cd30): the player within its radius and not in
    // its blind spot, across the ground; in its cone; not hidden by
    // Obfuscate; and nothing opaque between it and their eyes.
    bool looks_at_player(World& world) const;
    // 0x1020cd00: it has spotted the player (its alarm) and sees them still.
    bool watches_player(World& world) const { return spotted_ && looks_at_player(world); }
    bool spotted() const { return spotted_; }
    bool enabled() const { return enabled_; }
    // Its state (m_nState): 0 paused at its first angle, 1 at its second,
    // 2 panning to the second, 3 to the first, 4 zooming in, 5 zooming out,
    // 6 alarmed, 7 off, 8 panning to the second after a zoom or Enable.
    int state() const { return state_; }
    // Where it faces at `time` (turning, between its angles).
    formats::Vec3 angles_at(double time) const;

private:
    enum class Takes { No = 0, EventsOnly = 1, Yes = 2 }; // m_takedamage.
    struct Turn {
        formats::Vec3 from{}, to{};
        double start = 0, seconds = 0;
    };

    void brain(World& world);
    void update_state(World& world);
    void set_state(World& world, int state);
    void angular_move(World& world, const formats::Vec3& to);
    void stop_rotation(World& world);
    void move_done(World& world);
    void update_motion(World& world);
    void play(World& world, const std::string& path);
    void stop_sound(World& world);
    void set_sequence(World& world, std::string_view label);
    void advance_frame(World& world);
    void publish(World& world);
    void killed(World& world, EntityId breaker);
    void break_apart(World& world, EntityId breaker);
    void schedule(World& world);

    // Its keys (CSecCamera's datadesc): turntime, pausetime, rotdegrees,
    // radius, blindspot, fieldofview (its cosine of the half angle once
    // spawned), zoom_time; the four sounds.
    float turn_time_ = 0, pause_time_ = 0, rot_degrees_ = 0, rot_speed_ = 0;
    float range_ = 0, blind_ = 0, cos_fov_ = 0, zoom_time_ = 1.5f;
    std::string pan_sound_, zoom_in_sound_, zoom_out_sound_, alarm_sound_;

    bool enabled_ = false;
    bool spotted_ = false;
    int state_ = 0;
    double state_timer_ = 0;
    double look_timer_ = 0;
    double next_brain_ = -1; // Its think (every 0.1 s); -1: none.
    formats::Vec3 home_{}, idle1_{}, idle2_{}, angles_{}, final_{};
    std::optional<Turn> turn_;
    std::string sound_; // The one sound it plays (m_iszCurrentSound).
    SoundId sound_id_ = 0;

    // Its sequence, as CBaseAnimating keeps it: the cycle carries over
    // from one sequence to the next.
    std::string sequence_;
    bool loops_ = false;
    float cycle_ = 0;
    float playback_ = 0;
    double anim_time_ = 0, prev_anim_time_ = 0;
    bool finished_ = false;

    int health_ = 0;
    Takes takes_ = Takes::EventsOnly;
    bool breaking_ = false;
    double break_at_ = 0;
    EntityId breaker_ = kNoEntity;
};

} // namespace openbl::sim
