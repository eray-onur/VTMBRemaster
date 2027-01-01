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
    // How fast a chain runs against the world's clock. In the original
    // (footage of the Embrace and the courtroom, sp_theatre) the tracks run
    // 2.0% fast against everything else: 40 cuts over 210 s fall at 0.980
    // of their keys' times, while the music, the I/O's sounds and 10 of the
    // scenes' lines keep real time to 0.1%, and so do the actors. Outputs
    // the keys fire come on the track's time. Why is not known: the walk
    // (0x100cc430) times itself by the engine's server clock
    // (IVEngineServer slot 0x1dc, Time(false)), the clock gpGlobals->curtime
    // is copied from. Without this, the courtroom's cuts come 3 s late
    // against its lines by the end, and the Embrace's stake blows land
    // before the shots that show them.
    static constexpr double kRate = 1.02;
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
