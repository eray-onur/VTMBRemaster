#pragma once

// A camera running a camera shot (formats::CameraShot), as the original's
// camera_cinematic (vampire.dll's CBaseCineCam) places its points and
// client.dll's C_BaseCineCamera moves and turns: from where the view is
// (or the shot's start point), accelerating to the shot's end point and
// braking to stop on it, each angle turning at its own limited rate (or in
// step with the move), both holding still within their tolerances once
// settled. Dialogue opens with one, a stealth kill plays one, and both cut back at
// the end. See docs/formats/camera_shots.md.

#include "openbl/formats/camera_shot.hpp"

#include <array>
#include <functional>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <vector>

namespace openbl::game {

// Where a shot point's attach position is now, and the facing (yaw, degrees)
// a "Follow" offset turns with.
struct ShotPlacement {
    formats::Vec3 position{};
    float yaw = 0.0f;
};
// Which of a shot's points is placed. A camera_cinematic names an entity for
// each (startent, endent, target1, target2: CBaseCineCam's 0x1006ef50 binds
// them by this index), which its Named points follow.
enum class ShotSlot { Start, End, Target1, Target2 };
// Finds a shot point's placement; nullopt if its entity, bone or attachment
// is not there.
using ShotLocator = std::function<std::optional<ShotPlacement>(const formats::ShotPoint&, ShotSlot)>;

// A shot found by its name; null: no such shot.
using ShotFinder = std::function<const formats::CameraShot*(std::string_view)>;
// Whether nothing solid is in the way of a small box from one place to
// another.
using ShotClear = std::function<bool(const formats::Vec3& from, const formats::Vec3& to)>;
// Whether a shot can be used here (vampire.dll 0x1006d9d0, 0x1006db10): all
// it is placed by is there, and from where it starts and from where it ends
// what it looks at is in the clear, so it is neither in a wall nor behind one.
bool shot_fits(const formats::CameraShot& shot, const ShotLocator& locate, const ShotClear& clear);
// One of a set of shots (0x1006e4c0, the event 4050's): of `<name>_1`,
// `<name>_2` and so on to the first there is none of, one at random of those
// that fit; null when none does, and then there is no shot at all.
const formats::CameraShot* pick_shot(std::string_view name, const ShotFinder& find, const ShotLocator& locate,
                                     const ShotClear& clear, std::mt19937& rng);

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
    // view takes it at once. A shot with SnapOnShotChange starts on its end
    // point, looking at its target.
    ShotCamera(formats::CameraShot shot, CameraView from, float shot_fov);

    // Places the shot's points, then moves and turns for `seconds`, in steps
    // of 0.01 s.
    void update(float seconds, const ShotLocator& locate);
    // Leaves for `to` (the player's eyes): cut there at once (a
    // conversation's end; the original deletes its camera), or flown back at
    // the shot's speed, turning and widening as it goes; returning() from
    // then on.
    void leave(CameraView to, bool cut);

    const CameraView& view() const { return view_; }
    // Where it is drawn from. *OpenBL's*: stepping 100 times a second, it
    // stands still on some frames and moves on others at any other frame
    // rate; drawn between the view before its last step and after it, as
    // far as the time not yet stepped is into the next, it moves on every
    // frame, a step behind. Only drawing: the rest goes by view().
    CameraView drawn_view() const;
    const formats::CameraShot& shot() const { return shot_; }
    // Where it is heading: the end point as placed now (DialogPOV makes NPCs
    // look there); nullopt before the first update or without an end point.
    const std::optional<formats::Vec3>& goal() const { return goal_; }
    // At the end point (within 1 unit; once there, within the shot's
    // distance tolerance), as of the last step.
    bool arrived() const { return stepped_ && near_; }
    // Has got there once (the end point, or back), whatever it does after.
    bool reached() const { return reached_; }
    // Counts as having got there already: a shot taking over from one that
    // had (the dialogue box stays up while it moves).
    void keep_reached() { reached_ = true; }
    bool returning() const { return leaving_.has_value(); }
    // Whether the first-person view model is drawn from it (client.dll
    // 0x100019a0, asked by the view's setup at 0x1018e370): only with the
    // shot's DrawViewmodel, and only while it is not moving, its move speed
    // (+0x4a4) at most 1 unit a second. That is before it sets off and once
    // it has arrived, which zeroes the speed. Turning does not count.
    bool draws_view_model() const { return shot_.draw_viewmodel && speed_ <= 1.0f; }

    // Where a point is: its placement plus its offset ([forward, left, up]),
    // turned by the facing for Follow and FollowEntAngles, in world axes for
    // None and FollowNoAngles (CBaseCineCam, 0x1006f43c).
    static formats::Vec3 place(const formats::ShotPoint& point, const ShotPlacement& at);
    // How far a held angle of a conversation's shot may be off for longer
    // than kAimPatience before it is brought back, no faster than kAimRate
    // (OpenBL's; degrees, seconds, degrees a second).
    static constexpr float kAimSlack = 3.0f, kAimPatience = 1.0f, kAimRate = 12.0f;
    // What a SyncRotateOnMove turn spreads itself over: the client's time
    // to cover `distance` from `speed` (0x100010f0, as coded).
    static float time_to_arrive(float speed, float top, float accel, float distance);
    // AutoPositionFromTarget: `goal` backed off along the line from `look`
    // until the lower of the targets `a` and `b` is in the shot's field of
    // view (degrees, the shot's own).
    static formats::Vec3 auto_position(const formats::Vec3& goal, const formats::Vec3& look, const formats::Vec3& a,
                                       const formats::Vec3& b, float shot_fov);

private:
    std::optional<formats::Vec3> point(std::size_t i, const formats::ShotPoint& p, const ShotLocator& locate);
    float move_towards(const formats::Vec3& to); // One step; the distance before it.
    void turn_towards(const formats::Vec3& look, float remaining);

    // Flying back: the angles and field of view in step with the distance
    // covered (all there once `there`).
    void aim_back(CameraView& v, bool there) const;

    formats::CameraShot shot_;
    CameraView view_;
    CameraView before_; // The view as its last step began (drawn_view).
    bool before_near_ = true;
    CameraView from_;
    float shot_fov_;
    bool snap_ = false;
    float accumulator_ = 0.0f;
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
    // A shot of the one talked to (a DialogTarget among its targets) ends up
    // aimed at them (OpenBL's; turn_towards): how long each angle, held, has
    // been off by more than kAimSlack.
    bool aims_ = false;
    std::array<float, 2> off_for_{};
    std::array<bool, 2> coming_back_{}; // Being brought back so.
    bool near_ = true; // The client's "arrived": true at a restart (0x10002210).
    bool stepped_ = false;
    bool reached_ = false;
    bool started_ = false;
};

} // namespace openbl::game
