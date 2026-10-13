#pragma once

// A camera running a camera shot (formats::CameraShot): it starts where the
// view is, moves to the shot's end point at the shot's speed, slowing as it
// arrives, and keeps looking at the shot's target. Dialogue opens with one;
// when the talk ends, the camera flies back to the player's eyes the same way.

#include "openbl/formats/camera_shot.hpp"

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
    // The shot's start point, if it has one, is where it starts; otherwise
    // `from`. `shot_fov` is the shot's field of view in the caller's terms
    // (the shot's is horizontal at 4:3).
    ShotCamera(formats::CameraShot shot, CameraView from, float shot_fov);

    // Moves and turns for `seconds`.
    void update(float seconds, const ShotLocator& locate);
    // Heads back to `to` (the player's eyes), at the shot's speed, turning
    // and widening as it goes; returning() from then on.
    void leave(CameraView to);

    const CameraView& view() const { return view_; }
    const formats::CameraShot& shot() const { return shot_; }
    // At the end point (within the shot's distance tolerance).
    bool arrived() const { return arrived_; }
    // Has got there once (the end point, or back), whatever it does after.
    bool reached() const { return reached_; }
    // Counts as having got there already: a shot taking over from one that
    // had (the dialogue box stays up while it moves).
    void keep_reached() { reached_ = true; }
    bool returning() const { return leaving_.has_value(); }

    // Where a point is: its placement plus its offset, turned by the facing
    // for the attach types that follow angles.
    static formats::Vec3 place(const formats::ShotPoint& point, const ShotPlacement& at);

private:
    std::optional<formats::Vec3> locate_point(const formats::ShotPoint& point, std::optional<formats::Vec3>& fixed,
                                              const ShotLocator& locate) const;
    void move_towards(const formats::Vec3& to, float seconds);

    formats::CameraShot shot_;
    CameraView view_;
    CameraView from_;
    float shot_fov_;
    float start_distance_ = 0.0f;   // From the start to the end point, for the zoom.
    std::optional<formats::Vec3> fixed_end_; // AttachType None: placed once.
    std::vector<std::optional<formats::Vec3>> fixed_targets_;
    std::optional<CameraView> leaving_;
    bool arrived_ = false;
    bool reached_ = false;
    bool started_ = false;
};

} // namespace openbl::game
