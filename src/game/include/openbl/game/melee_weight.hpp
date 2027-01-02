#pragma once

// *OpenBL's own:* the weight of a blow (docs/scripting/melee.md#the-weight-of-a-blow).
// As one lands, whoever strikes and whoever is struck stop for a few
// hundredths of a second and the camera jolts, more for a heavier blow. The
// rest of the world goes on. Nothing in the original does this.

#include <algorithm>

namespace openbl::game {

// The whole of it, on or off. False: nothing stops and the camera is still.
inline constexpr bool kMeleeWeight = true;

// How hard a blow is felt.
struct BlowWeight {
    float hold = 0;  // Seconds the two stand still.
    float jolt = 0;  // Degrees the camera is knocked.
};
// How heavy a weapon is, 0 to 1: its BaseLethality (7 for a tire iron, 16 for
// a great sword) or its knockback_chance (0.9 for the sledgehammer), whichever
// says more.
float weapon_heaviness(int lethality, float knockback_chance);
// A blow of the player's that lands. `heavy`: weapon_heaviness; `throws`: one made to throw, a combo's last;
// `killed`: its victim's end; `harmless`: soaked to nothing.
BlowWeight landed_weight(float heavy, bool throws, bool killed, bool harmless);
// One of the player's that is blocked.
BlowWeight blocked_weight();
// One the player blocks: just in time, the most there is.
BlowWeight guard_weight(bool timed);
// One the player takes, by the share of their full health it costs and the
// attacker's Potence.
BlowWeight taken_weight(float share, int potence = 0);

constexpr float kMostHold = 0.12f, kMostJolt = 2.0f;

// The player's side of it: their swing held back, and the camera's jolt.
class BlowFeel {
public:
    // `side`: the way the blow goes across the view, -1 (right) to 1 (left);
    // `down`: over it, -1 (up) to 1 (down). Several at once (a swing through
    // three of them) are felt as the heaviest, not one after another.
    void land(const BlowWeight& weight, float side, float down);
    // A frame of `seconds`: how much of it the player's swing moves on.
    float step(float seconds);
    bool holding() const { return hold_ > 0.0f; }
    // Off the view's own angles, degrees (pitch up positive, yaw to the left).
    float pitch() const { return pitch_; }
    float yaw() const { return yaw_; }
    void reset() { *this = {}; }

private:
    float hold_ = 0, pitch_ = 0, yaw_ = 0;
};

} // namespace openbl::game
