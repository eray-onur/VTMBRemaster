#pragma once

// *OpenBL's own:* the player taking cover at the end of a wall with a gun in
// third person, and leaning out from it to shoot (docs/scripting/wall_cover.md).
// The original has this for its gunmen alone, at the maps' cover hints
// (docs/scripting/melee.md#taking-cover); the player's body has the same moves.

#include "openbl/formats/bsp.hpp"
#include "openbl/game/weapon_stances.hpp"

#include <array>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace openbl::game {

// The whole of it, on or off. False: no key, no option, no cover, and
// everything it touches is as it is without it.
inline constexpr bool kWallCover = true;

// What a trace of the world met, as the cover asks: the player's own body and
// other characters left out.
struct CoverHit {
    float fraction = 1.0f;
    formats::Vec3 normal{};
    bool start_solid = false;
};
// Of a box from `from` to `to`: what stops a bullet (`walls`), or what stops
// the player walking.
using CoverTrace = std::function<CoverHit(const formats::Vec3& from, const formats::Vec3& to, const formats::Vec3& mins,
                                          const formats::Vec3& maxs, bool walls)>;

// A place at the end of a wall: where the player's feet go, close to it and
// kInside short of its end, and the way they face there, at the wall.
struct CoverSpot {
    formats::Vec3 feet{};
    float yaw = 0;      // Degrees.
    float off = 0;      // From the feet to the wall.
    bool left = false;  // The wall ends to the left: they lean out that way.
    // Not a wall's end but something low (furniture_cover.hpp): they crouch
    // behind it, half or low down, and rise to shoot over it.
    bool over = false, low = false;
};

// How far to the outside of the wall's face `yaw` looks, in degrees: 0
// straight at the wall, 90 along it past its end, below 0 the other way.
float cover_outward(const CoverSpot& spot, float yaw);

// The best place within reach of a player standing at `feet` and looking
// along `yaw`: near, with what they look at past the wall's end. The wall
// must hide a standing player (taller than kTall) and there must be room to
// lean out. `side`: only one that ends to the left (true) or right (false).
std::optional<CoverSpot> find_wall_cover(const formats::Vec3& feet, float yaw, const CoverTrace& trace,
                                         std::optional<bool> side = std::nullopt);
// The wall is still there and still ends there (a door opens, a crate breaks).
bool wall_cover_holds(const CoverSpot& spot, const CoverTrace& trace);

// The body's moves there, by activity: hidden, stepping out, out, the shot
// and stepping back in. By the gun's own, else those of a gun held alike.
struct CoverMoves {
    std::string hidden, out, aim, attack, in;
    explicit operator bool() const { return !aim.empty(); }
};
CoverMoves cover_moves(std::string_view item, bool left, bool female, const ActivitySet& have);
// The same behind something low: crouched, risen half crouched to shoot over it.
CoverMoves over_cover_moves(std::string_view item, bool low, const ActivitySet& have);

class WallCover {
public:
    enum class Step {
        None,
        Going,  // On the way to the spot.
        Hidden, // Behind the wall, or stepping back in.
        Out,    // Out past its end, or stepping out.
    };
    struct Controls {
        formats::Vec3 feet{};
        float yaw = 0;                 // The view's.
        float forward = 0, side = 0;   // The movement keys, -1 to 1.
        bool out = false;              // The attack held, or a shot waiting.
        float seconds = 0;
        bool gone = false;             // What they crouch behind has moved, or broken.
    };

    // Takes cover at the end of a wall within reach; false if there is none.
    bool take(const formats::Vec3& feet, float yaw, const CoverTrace& trace);
    void take(const CoverSpot& spot, const formats::Vec3& feet, float yaw);
    void leave();
    // One frame. False once the cover is over: walked out of, the wall gone,
    // the player moved from it, or a shot wanted at what is behind them.
    bool update(const Controls& c, const CoverTrace& trace);

    Step step() const { return step_; }
    bool active() const { return step_ != Step::None; }
    const CoverSpot& spot() const { return spot_; }
    // Wholly out: a shot leaves now.
    bool may_fire() const { return step_ == Step::Out && share_ >= 1.0f; }
    // How far out, 0 to 1.
    float share() const { return share_; }
    // The player's velocity over the ground meanwhile.
    std::array<float, 2> drive() const { return drive_; }
    // The way the body faces.
    float body_yaw() const { return body_yaw_; }
    // How far the eyes are from where they are standing.
    formats::Vec3 lean() const;
    // How far the feet have stepped out of the spot with it, over the ground:
    // the camera stays.
    formats::Vec3 stepped() const;
    // The camera's side meanwhile: the wall's end's.
    bool left() const { return spot_.left; }
    bool over() const { return spot_.over; }

    static constexpr float kReach = 72.0f;    // How far off a place is looked for.
    static constexpr float kInside = 22.0f;   // From the wall's end to the player's middle.
    static constexpr float kTall = 64.0f;     // What hides a standing player.
    static constexpr float kOutSeconds = 0.25f, kInSeconds = 0.3f;
    static constexpr float kLinger = 0.5f;    // Out for this long after the attack is let go.
    static constexpr float kLeanSide = 22.0f, kLeanDown = 10.0f; // Of the moves' own heads.
    // The feet step out as well, from where the wall hides the player from
    // those somewhat aside of it too. Further where it ends to the left: the
    // gun is in the right hand, and its muzzle would be behind the wall still.
    static constexpr float kStepRight = 8.0f, kStepLeft = 20.0f;
    static constexpr float kCameraSide = 46.0f; // The camera's arm begins this far aside: past the wall's end.
    // Looked further than these from the wall, a shot leaves the cover.
    static constexpr float kFarthestOut = 100.0f, kFarthestIn = -50.0f;
    // Behind something low: how far down the eyes are, half crouched, low
    // down, and risen to shoot; and how far aside a shot may go.
    static constexpr float kDownHalf = 24.0f, kDownLow = 42.0f, kDownOut = 6.0f, kFarthestOver = 75.0f;

private:
    Step step_ = Step::None;
    CoverSpot spot_;
    float ducked_ = 0; // Down behind something low, 0 to 1.
    float share_ = 0, body_yaw_ = 0, since_ = 0, linger_ = 0, check_ = 0, stuck_ = 0;
    bool keys_up_ = false; // The movement keys were let go since the cover was taken.
    std::array<float, 2> drive_{};
    formats::Vec3 last_{};
};

} // namespace openbl::game
