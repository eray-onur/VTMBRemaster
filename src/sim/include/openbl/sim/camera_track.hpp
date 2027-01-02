#pragma once

// camera_track and camera_keyframe (docs/scripting/camera_tracks.md): the
// cutscene camera's paths. A track is the first key of a chain of keyframes
// ("NextKey"); played as the camera's position or as what it looks at, it
// runs along the chain from key to key: a hold at each ("Pause"), then the
// way to the next in "MoveTime" seconds (or at "MoveSpeed"), eased by
// "RateOut" and "RateIn", on a Catmull-Rom spline through the keys around
// (a "Corner" key ends one). vampire.dll's CCameraKeyFrame and CCameraTrack
// (the walk: 0x100cc430). Which tracks the player's camera is on, and how
// much of the view they have, is the world's (World::camera_override).

#include "openbl/sim/entity.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace openbl::sim {

class CameraKey final : public Entity {
public:
    CameraKey(EntityId id, formats::BspEntityPairs kv);

    // Finds its next key and tells it who comes before; a key whose
    // "MoveTime" is 0.05 s or less is a cut (0x100cb750).
    void activate(World& world) override;
    // A track's: PlayAsCameraPosition, PlayAsCameraTarget (the player's
    // camera takes it in that role) and RestoreCameraToPlayerControl (the
    // camera goes back to the player, if this is its position track; over
    // the parameter's seconds or a track's "ToPlayerTime").
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override;
    // The outputs due: OnReachedKeyframe as a key is come to (the track's
    // own as it starts), OnLeavingKeyframe when its pause is over, the
    // track's OnAnimationCompleted after the last key's. Each once, and
    // only while the camera still has the track in that role.
    void think(World& world) override;

    bool is_track() const;
    // Its chain played as the camera's position has not come to its end yet.
    bool running() const { return plays_[0].on && (plays_[0].steps.empty() || plays_[0].fired < plays_[0].steps.size()); }
    // The two tracks cut together (0x100cc6aa to 0x100cc7f9): once the track
    // in one role has made a cut, each walk of its chain asks the other for
    // its place this far ahead, and a cut of the other's due by then is made
    // now, the rest of its chain coming that much sooner. So with cuts on
    // both, nearly every cut comes up to a tenth of a second early, and the
    // next ones with it: 2% over the Embrace and the courtroom
    // (docs/scripting/camera_tracks.md#cuts-come-early).
    static constexpr double kCutAhead = 0.1;
    // Whether the chain in a role has made a cut.
    bool has_cut(bool as_target) const;
    // Makes its next cut in a role now, if it is due within kCutAhead and
    // the chain stands at its key or is on the way there.
    void cut_ahead(World& world, bool as_target);
    // Starts the chain from this track in a role (World::play_camera).
    void play(World& world, bool as_target);
    // Where the chain is `time` seconds on the world's clock, in a role it
    // plays: the place, the field of view (degrees, horizontal at 4:3) and
    // the roll (degrees). nullopt when it does not play in that role.
    struct Sample {
        formats::Vec3 position{};
        float fov = 0;
        float roll = 0;
    };
    std::optional<Sample> sample(const World& world, bool as_target, double time) const;

    // The field of view of a lens (0x100cce10): 4 asin(8.95 / focal length)
    // in degrees, within 2 and 170; 28.2, the maps' usual, is 74.
    static float fov_of(float focal_length);
    // How far along a segment a camera is, `f` of its time gone (0 to 1):
    // the speed it leaves with, `rate_out` of the mean, and arrives with,
    // `rate_in` (1 and 1: steady; 0 and 0: eased both ways).
    static float ease(float f, float rate_out, float rate_in);
    // A Catmull-Rom spline through b and c, a before and d after, at s (0 to 1).
    static float spline(float a, float b, float c, float d, float s);

    EntityId next() const { return next_; }
    float pause() const { return pause_; }
    float move_time() const { return move_time_; }
    bool corner() const { return corner_; }

    void save_state(formats::KvNode& out) const override;
    void load_state(World& world, const formats::KvNode& in) override;

private:
    struct Step {
        double time = 0;
        EntityId key = kNoEntity;
        int kind = 0; // 0 reached, 1 leaving, 2 the chain completed.
        bool cut = false; // Leaving, to be at the next key in no time.
    };
    struct Play {
        bool on = false;
        double start = 0;
        std::size_t fired = 0;   // Steps whose outputs have fired.
        std::vector<Step> steps; // Made when first needed.
    };
    // The outputs' times for a chain started at `start`.
    std::vector<Step> schedule(const World& world, double start) const;
    // Seconds from this key to `next`, `distance` apart.
    float travel_time(const CameraKey& next, float distance) const;
    void schedule_think(World& world);

    EntityId next_ = kNoEntity, prev_ = kNoEntity;
    float roll_ = 0, fov_ = 0;
    float move_speed_ = 0, move_time_ = 0, pause_ = 0;
    float rate_in_ = 1, rate_out_ = 1;
    bool time_control_ = false, corner_ = false;
    std::array<Play, 2> plays_; // As the position, as the target.
};

} // namespace openbl::sim
