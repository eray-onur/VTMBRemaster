#pragma once

// Where an NPC's eyes look, as vampire.dll moves them: at whom it talks to,
// eased there at its disposition's eye turn rate, glancing aside now and
// then (CAI_BaseNPCTroika's eye fidget, 0x102c0010; CAI_BaseNPC's look,
// 0x1026b810). See docs/ANIMATION.md#eyes.

#include "openbl/formats/bsp.hpp"
#include "openbl/game/conversation_body.hpp"

#include <cstdint>
#include <optional>

namespace openbl::game {

class EyeGaze {
public:
    explicit EyeGaze(std::uint32_t seed) : seed_(seed) {}

    // The disposition's eye settings: turn rates, glance points, intervals,
    // holds, resting direction.
    void set_disposition(const DispositionParams& d);

    // To `now`, `dt` seconds after the last update: where the eyes look, in
    // the world. `eyes`: the point between them and the way the head faces
    // (a unit vector); `partner`: the eyes of whom the NPC talks to (the
    // player's: its feet + 64), looked at while within 30 degrees of the
    // head's facing; else 25 units straight ahead.
    formats::Vec3 update(float now, float dt, const formats::Vec3& eyes, const formats::Vec3& forward,
                         const std::optional<formats::Vec3>& partner);

    // A keypad direction (1-9, 5 straight ahead; 7 8 9 up, 1 4 7 to the
    // NPC's left) from `eyes` facing `forward`: 20 degrees off in pitch and
    // yaw, 25 units out (0x1026b580).
    static formats::Vec3 keypad_point(const formats::Vec3& eyes, const formats::Vec3& forward, int key);

    // The direction looked in now (0: the partner), for tests.
    int direction() const { return relative_; }

private:
    float random(float lo, float hi);
    int fidget_point(int step);

    DispositionParams d_;
    std::uint32_t seed_;
    std::optional<formats::Vec3> current_, goal_;
    float rate_ = 0.9f;  // The fraction of the way to its goal per 0.03 s.
    int relative_ = 0;   // m_RelativeEyeTarget: a keypad direction, 0 for the partner.
    int step_ = 0;       // m_nEyeFidgetStep.
    std::optional<float> fidget_time_; // m_flEyeFidgetTime; none: none due (FLT_MAX).
    float step_time_ = 0;              // m_flEyeFidgetStepTime: held until then.
    bool started_ = false;
};

} // namespace openbl::game
