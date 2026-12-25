#pragma once

// Where an NPC's eyes look, as vampire.dll moves them: at whom it talks to,
// eased there at its disposition's eye turn rate, glancing aside now and
// then (CAI_BaseNPCTroika's eye fidget, 0x102c0010; CAI_BaseNPC's look,
// 0x1026b810). See docs/ANIMATION.md#eyes.

#include "openbl/formats/bsp.hpp"
#include "openbl/game/conversation_body.hpp"
#include "openbl/sim/entity.hpp"

#include <cstdint>
#include <optional>
#include <span>

namespace openbl::game {

// Something an idle NPC's eyes may settle on: another NPC or the player, by
// its eyes and where it stands.
struct LookCandidate {
    sim::EntityId id = sim::kNoEntity;
    formats::Vec3 eye{}, origin{};
};

// An idle NPC's random look (vampire.dll 0x1026ba90): of the candidates
// standing within 300 units of the point 300 units ahead of its body
// (`body_yaw`, degrees, from `eye`), and within 30 degrees of the way its
// head faces, the one whose eyes are nearest to where it stands
// (`origin`); kNoEntity if none. Not itself. No line of sight is asked.
sim::EntityId pick_look(const formats::Vec3& eye, const formats::Vec3& head_forward, float body_yaw,
                        const formats::Vec3& origin, std::span<const LookCandidate> candidates, sim::EntityId self);

// What an NPC may look at, first to last: whom it talks to, its enemy (each
// only within the cone), where it walks to next (wherever that is), else a
// random look among the candidates.
struct Look {
    std::optional<formats::Vec3> partner, enemy, waypoint;
    // A map's look (the LookAtEntity inputs): the point its eyes are held
    // on, before all the rest; its own looks and glances do not run
    // meanwhile.
    std::optional<formats::Vec3> scripted;
    std::span<const LookCandidate> candidates;
    formats::Vec3 origin{};
    float body_yaw = 0;
    sim::EntityId self = sim::kNoEntity;
};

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
    // The same with all it may look at (CAI_BaseNPC's look, 0x1026b810).
    // With neither partner nor enemy in the cone it looks at a candidate
    // picked by pick_look, held 1 to 5 whole seconds (or until it leaves the
    // cone); with none to pick, ahead, picking again after 0.5 s. A partner
    // keeps random looks off until 2 s after it has gone.
    formats::Vec3 update(float now, float dt, const formats::Vec3& eyes, const formats::Vec3& forward,
                         const Look& look);
    // Whom a random look has settled on (kNoEntity: no one), for tests.
    sim::EntityId looking_at() const { return look_target_; }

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
    sim::EntityId look_target_ = sim::kNoEntity; // The random look's.
    float look_until_ = -1e30f;
    float suppress_until_ = -1e30f;
};

} // namespace openbl::game
