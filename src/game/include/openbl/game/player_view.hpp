#pragma once

// Where the player's view is drawn from: the eyes (first person) or a camera
// behind and above the player (third person), as client.dll places it
// (docs/CAMERA.md). Which of the two follows the wielded weapon's
// "camera_class" and the camera_prefs choices; togglecamera (Z) flips it.

#include "openbl/formats/bsp.hpp"
#include "openbl/game/camera.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <string_view>

namespace openbl::game {

// An item's "camera_class", as the client keeps it: a bit per class.
enum class CameraClass : std::uint32_t {
    NoSwitch = 0,    // Keeps the view (unarmed, most items and disciplines).
    Ranged = 2,
    Thrown = 4,
    ForceFirst = 8,  // Always first person (lockpicks, the physics hand).
    Melee = 0x10,    // Always third person (fists and melee weapons).
};
// NoSwitch for an empty or unknown name.
CameraClass parse_camera_class(std::string_view name);

// Whether the view is first or third person, as the client switches it.
class CameraMode {
public:
    // camera_prefs: a set bit puts that class in first person. The client's
    // default is 6 (ranged and thrown); the shipped default.cfg sets 7.
    explicit CameraMode(std::uint32_t prefs = 7) : prefs_(prefs) {}

    bool third_person() const { return third_person_; }
    void set_third_person(bool on) { third_person_ = on; }
    std::uint32_t prefs() const { return prefs_; }

    // togglecamera: the other view, kept as the class's preference. A melee
    // weapon stays in third person and a force_1st one in first person.
    void toggle(CameraClass wielded);
    // A weapon readied (camera_weaponswitch 1): its class's view. NoSwitch
    // keeps the view as it is.
    void wield(CameraClass wielded);

private:
    std::uint32_t prefs_;
    bool third_person_ = false;
};

// What the camera's traces report: how far along they got, and the surface
// they hit (fraction < 1).
struct CameraHit {
    float fraction = 1.0f;
    formats::Vec3 normal{};
};
// A trace from `from` to `to` of a box `radius` units each way (0: a point)
// through what stops the camera.
using CameraTrace = std::function<CameraHit(const formats::Vec3& from, const formats::Vec3& to, float radius)>;

// client.dll's camera ConVars.
struct ThirdPersonSettings {
    float ideal_distance = 85.0f; // cam_idealdist: the arm from the eyes.
    float target_angle = 15.0f;   // cam_targetangle: the eyes' line of sight seen from the camera, in degrees.
    float trace_radius = 9.0f;    // cam_trace_radius.
    float fade_start = 32.0f;     // cam_fadestart: the player fades out as the camera
    float fade_end = 18.0f;       // cam_fadeend: comes within these of the eyes.
    float aim_distance = 2000.0f; // How far along the line of sight the aim point is.
    float transition_speed = 2.0f; // The views blend over 1/this seconds.
    // Off the ground, the camera's height follows on a spring, as footage of
    // the original's jumps shows it (cdamp_on 1): this stiff
    // (cdamp_hookesconstant), stiffer while the arm is pulled in
    // (cdamp_hookesconstantwall), critically damped, at most max apart.
    // On the ground it moves with the eyes, and what lag is left settles.
    float spring = 4.0f;
    float spring_wall = 15.0f;
    float spring_max = 50.0f; // cdamp_maxdist.
};

class ThirdPersonCamera {
public:
    explicit ThirdPersonCamera(ThirdPersonSettings settings = {}) : settings_(settings) {}

    // One frame: the eyes and where they look (pitch up positive, degrees),
    // `third_person` the view wanted. Returns the view to draw from.
    CameraView update(const formats::Vec3& eye, float pitch, float yaw, bool third_person, float seconds,
                      const CameraTrace& trace);

    // How far the view is into third person, 0 to 1 (before easing).
    float transition() const { return transition_; }
    // The player's model is drawn while the view is not wholly first person,
    // this opaque (0 to 1): it fades out as the camera closes in.
    bool body_visible() const { return transition_ > 0.0f; }
    float body_alpha() const { return body_alpha_; }
    // Whether the player is off the ground (a jump or a fall): the camera's
    // height trails on its spring meanwhile.
    void set_airborne(bool airborne) { airborne_ = airborne; }
    // The camera jumps to its place next frame instead of easing there.
    void snap() {
        smoothed_.reset();
        height_.reset();
    }
    // Wholly in first or third person at once, without the blend.
    void settle(bool third_person) {
        transition_ = third_person ? 1.0f : 0.0f;
        smoothed_.reset();
        height_.reset();
    }

    const ThirdPersonSettings& settings() const { return settings_; }

private:
    struct Smoothed {
        float arm_pitch = 0, arm_yaw = 0; // Source angles (pitch down positive).
        float distance = 0;
        float half_angle = 0; // Turned from the arm towards the line of sight.
    };
    ThirdPersonSettings settings_;
    float transition_ = 0.0f;
    float body_alpha_ = 1.0f;
    std::optional<Smoothed> smoothed_;
    // The sprung height of the camera; its speed, of its own in the air and
    // of its lag behind the eyes on the ground.
    struct Height {
        float z = 0, speed = 0;
        float last_target = 0; // Where it would be without the spring, last frame.
        float ground_speed = 0; // How fast that moved, last frame on the ground.
        bool air = false;
    };
    std::optional<Height> height_;
    bool airborne_ = false;
};

// client.dll's easing towards a target (0x100fc000): moves `current` by
// `seconds / time_constant` of the way (all of it past that), at most
// `speed * seconds`, and never leaves it more than `tolerance` behind.
// Angles go the short way round.
float camera_approach(float current, float target, float tolerance, float speed, float time_constant, float seconds,
                      bool angles);

} // namespace openbl::game
