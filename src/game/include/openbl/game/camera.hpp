#pragma once

// A camera running a camera shot (formats::CameraShot), as the original's
// camera_cinematic (vampire.dll's CBaseCineCam) places its points and
// client.dll's C_BaseCineCamera moves and turns: from where the view is
// (or the shot's start point), accelerating to the shot's end point and
// braking to stop on it, each angle turning at its own limited rate (or in
// step with the move), both holding still within their tolerances once
// settled. Dialogue opens with one and cuts back to the eyes at the end; a
// stealth kill's flies back. See docs/formats/camera_shots.md.

#include "openbl/formats/camera_shot.hpp"

#include <array>
#include <functional>
#include <optional>
#include <vector>

namespace openbl::game {

// Where a shot point's attach position is now, and the facing (yaw, degrees)
// a "Follow" offset turns with.
struct ShotPlacement {
    formats::Vec3 position{};
    float yaw = 0.0f;
};
// Finds a shot point's placement; nullopt if its entity, bone or attachment
// is not there.
using ShotLocator = std::function<std::optional<ShotPlacement>(const formats::ShotPoint&)>;

// A view: position, pitch (up positive) and yaw in degrees, and the vertical
// field of view.
struct CameraView {
    formats::Vec3 position{};
    float pitch = 0.0f;
    float yaw = 0.0f;
    float fov = 75.0f;
};

class ShotCamera {
public:
    // Starts at the shot's start point, looking at its target, if it has
    // one; otherwise from `from`, as it looks. `shot_fov` is the shot's field
    // of view in the caller's terms (the shot's is horizontal at 4:3); the
    // view takes it at once. `snap`: a shot taking over another with
    // SnapOnShotChange set starts on its end point.
    ShotCamera(formats::CameraShot shot, CameraView from, float shot_fov, bool snap = false);

    // Moves and turns for `seconds`.
    void update(float seconds, const ShotLocator& locate);
    // Leaves for `to` (the player's eyes): cut there at once (a
    // conversation's end; the original deletes its camera), or flown back at
    // the shot's speed, turning and widening as it goes; returning() from
    // then on.
    void leave(CameraView to, bool cut);

    const CameraView& view() const { return view_; }
    const formats::CameraShot& shot() const { return shot_; }
    // Where it is heading: the end point as placed now (DialogPOV makes NPCs
    // look there); nullopt before the first update or without an end point.
    const std::optional<formats::Vec3>& goal() const { return goal_; }
    // At the end point (within the shot's distance tolerance).
    bool arrived() const { return arrived_; }
    // Has got there once (the end point, or back), whatever it does after.
    bool reached() const { return reached_; }
    // Counts as having got there already: a shot taking over from one that
    // had (the dialogue box stays up while it moves).
    void keep_reached() { reached_ = true; }
    bool returning() const { return leaving_.has_value(); }

    // Where a point is: its placement plus its offset ([forward, left, up]),
    // turned by the facing for Follow and FollowEntAngles, in world axes for
    // None and FollowNoAngles (CBaseCineCam, 0x1006f43c).
    static formats::Vec3 place(const formats::ShotPoint& point, const ShotPlacement& at);
    // C_BaseCineCamera's time to cover `distance` from `speed` at the shot's
    // acceleration, never faster than `top`: what a SyncRotateOnMove turn
    // spreads itself over.
    static float time_to_arrive(float speed, float top, float accel, float distance);

private:
    std::optional<formats::Vec3> point(std::size_t i, const formats::ShotPoint& p, const ShotLocator& locate);
    void move_towards(const formats::Vec3& to, float seconds);
    void turn_towards(const formats::Vec3& look, float seconds, float distance);

    formats::CameraShot shot_;
    CameraView view_;
    CameraView from_;
    float shot_fov_;
    bool snap_ = false;
    float start_distance_ = 0.0f;
    std::optional<formats::Vec3> goal_;
    // A shot whose start point is placed once (AttachType None) keeps all
    // its points where they were when it started (0x1006f010); others follow.
    bool frozen_ = false;
    std::array<std::optional<formats::Vec3>, 6> cached_{}; // Start, end, targets.
    std::optional<CameraView> leaving_;
    float speed_ = 0.0f;
    std::array<float, 2> turn_rate_{};     // Pitch, yaw.
    std::array<bool, 2> settled_{};
    bool arrived_ = false;
    bool reached_ = false;
    bool started_ = false;
};

} // namespace openbl::game
