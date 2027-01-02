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
    // OpenBL's: a weapon taken back into empty hands (holster, lastinv, a
    // click). It leaves the view as it is and keeps it as its class's
    // preference; a melee weapon and a force_1st item go by their class.
    void take_back(CameraClass wielded);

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
    float fade_end = 18.0f;       // cam_fadeend: comes within these of the eyes (camera_body_fade).
    float aim_distance = 2000.0f; // How far along the line of sight the aim point is.
    float transition_speed = 2.0f; // The views blend over 1/this seconds.
    // The camera's spring (client.dll 0x100fd0b0 from the think 0x100fd350;
    // docs/CAMERA.md): cdamp_on, cdamp_hookesconstant, and
    // cdamp_hookesconstantwall while a wall holds the camera in.
    bool damping = true;
    float hookes_constant = 4.0f;
    float hookes_constant_wall = 15.0f;
    // Over the shoulder (OpenBL's; docs/CAMERA.md#over-the-shoulder): how
    // far beside the eyes the arm begins, and what it and its angle are of
    // ideal_distance and target_angle there.
    float shoulder_side = 22.0f;
    float shoulder_arm = 0.8f;
    float shoulder_angle = 0.45f;
    float shoulder_speed = 260.0f, shoulder_ease = 0.07f; // The side's moves: units a second at most; seconds.
    float shoulder_ahead = 0.2f; // How far ahead of a moving player room is looked for, in seconds.
};

// How opaque client.dll draws the player with a camera `gap` units from the
// eyes (0x100ff4f2..0x100ff6a9, then the draw's 0x100a195f): opaque from
// min(cam_fadestart, cam_idealdist) out, gone at cam_fadeend (held within 0
// and that start) or nearer, a smoothstep between; under 0.15 it is not
// drawn at all. `whole` (in a conversation, m_idxDialogNPC, or while the
// cinematic bars show, 0x100ff6ac): wholly drawn above 0.1, else not at all.
float camera_body_fade(float gap, const ThirdPersonSettings& settings, bool whole = false);

class ThirdPersonCamera {
public:
    explicit ThirdPersonCamera(ThirdPersonSettings settings = {}) : settings_(settings) {}

    // One frame: the eyes and where they look (pitch up positive, degrees),
    // `third_person` the view wanted. Returns the view to draw from.
    CameraView update(const formats::Vec3& eye, float pitch, float yaw, bool third_person, float seconds,
                      const CameraTrace& trace);

    // OpenBL's: over the shoulder (a gun in hand), the right one or the
    // left, from the next update. The view glides there and back as between
    // first and third person; coming out of first person it goes straight to
    // it, and going in it stays as it is.
    void set_shoulder(bool on, bool left) {
        shoulder_wanted_ = on;
        shoulder_left_ = left;
    }
    // Over the shoulder, the arm begins this far beside the eyes in place of
    // shoulder_side (in cover at a wall's end: docs/scripting/wall_cover.md).
    void set_shoulder_side(std::optional<float> side) { shoulder_side_ = side; }
    // How far the view is over the shoulder, 0 to 1 (before easing).
    float shoulder() const { return transition_ > 0.0f ? shoulder_ : 0.0f; }

    // How far the view is into third person, 0 to 1 (before easing).
    float transition() const { return transition_; }
    // The player's model is drawn while the view is not wholly first person,
    // this opaque (0 to 1): it fades out as the camera closes in. The gun of
    // the first-person view is not drawn meanwhile (CAM_IsThirdPerson,
    // client.dll 0x100ffa20, is true while any of the blend is left).
    bool body_visible() const { return transition_ > 0.0f; }
    float body_alpha() const { return body_alpha_; }
    // camera_body_fade's `whole`, for the frames from the next update.
    void set_whole_fade(bool whole) { whole_fade_ = whole; }
    // The camera jumps to its place next frame instead of easing there.
    void snap() {
        smoothed_.reset();
        damp_.reset();
    }
    // The player was teleported, `from` to `to` and turned by `turn` degrees
    // about it: the camera and its spring go with them, so that the new place
    // is seen from where the old one was (OpenBL's: docs/CAMERA.md).
    void carry(const formats::Vec3& from, const formats::Vec3& to, float turn);
    // Wholly in first or third person at once, without the blend.
    void settle(bool third_person) {
        transition_ = third_person ? 1.0f : 0.0f;
        shoulder_settles_ = true;
        smoothed_.reset();
        damp_.reset();
    }

    const ThirdPersonSettings& settings() const { return settings_; }
    // cam_idealdist and cam_targetangle, as the console has them.
    void set_arm(float ideal_distance, float target_angle) {
        settings_.ideal_distance = ideal_distance;
        settings_.target_angle = target_angle;
    }

private:
    struct Smoothed {
        float arm_pitch = 0, arm_yaw = 0; // Source angles (pitch down positive).
        float distance = 0;
        float half_angle = 0; // Turned from the arm towards the line of sight.
    };
    ThirdPersonSettings settings_;
    float transition_ = 0.0f;
    float body_alpha_ = 1.0f;
    bool whole_fade_ = false;
    bool shoulder_wanted_ = false, shoulder_left_ = false;
    std::optional<float> shoulder_side_;
    bool shoulder_settles_ = true; // At once where it is wanted, with the next update.
    float shoulder_ = 0.0f;
    std::optional<formats::Vec3> last_eye_; // The eyes last frame.
    float side_ = 0.0f; // How far to the right of the eyes the arm begins now.
    std::optional<Smoothed> smoothed_;
    // The spring's state: the eyes as last frame left them, less the lag
    // the camera had (CInput +0x8), and the camera last frame (+0x14).
    struct Damp {
        formats::Vec3 eye{}, camera{};
    };
    std::optional<Damp> damp_;
};

// client.dll's easing towards a target (0x100fc000): moves `current` by
// `seconds / time_constant` of the way (all of it past that), at most
// `speed * seconds`, and never leaves it more than `tolerance` behind.
// Angles go the short way round.
float camera_approach(float current, float target, float tolerance, float speed, float time_constant, float seconds,
                      bool angles);

// The first-person view's bob as the player moves (CViewRender::CalcBob,
// client.dll 0x1018ffd0; cl_bob 0.01, cl_bobcycle 0.8, cl_bobup 0.5): the
// height added to the eyes. Its clock runs only while it bobs. A cycle
// rises over its first half (cl_bobup) and falls over the rest, as the
// sine of a phase that covers its first pi there and its second over the
// rest; the bob is the speed across the ground times cl_bob, times
// 0.3 + 0.7 sin(phase), kept within -7 to 4. None in third person or off
// the ground; a frame with no time keeps the last. *OpenBL's:* the speed it
// goes by is eased (kEase, seconds), so that a stop against a wall, a jump
// or a landing does not move the view, and with it the gun on the screen,
// by up to 2 units from one frame to the next.
class ViewBob {
public:
    static constexpr float kEase = 0.07f;

    float update(float seconds, float ground_speed, bool first_person, bool on_ground);

private:
    double time_ = 0.0;
    float bob_ = 0.0f, speed_ = 0.0f;
};

// The view model's idle drift (CViewRender::CalcViewModelAngle, client.dll
// 0x1018fcb0), at the game's time: HL's idle sway of the gun's angles,
// put on its origin instead, along the world's axes, in units:
// x -= sin(t v_ipitch_cycle) v_ipitch_level 0.5 * 4, y -= sin(t
// v_iyaw_cycle) v_iyaw_level * 4, z -= sin(t v_iroll_cycle) v_iroll_level
// * 4 (cycles 1, 2, 0.5; levels 0.3, 0.3, 0.1).
formats::Vec3 view_model_idle(double time);

// How Obfuscate shows on the player, as the client keeps it
// (docs/scripting/disciplines.md#obfuscate; client.dll 0x10099880,
// 0x10099ac0): an alpha of 255 that eases to (12 - level) * 16 while the
// discipline is at work and its cover holds (m_bMeetsObfuscateRules), and
// back to 255 when either ends. The body, the view model and the screen's
// overlay all follow it, so a broken cover shows the player as ever within
// a tenth of a second, and the cover coming back hides it as fast.
class ObfuscateLook {
public:
    // One frame: the level at work (Active_Obfuscate; 0: none) and whether
    // its cover holds.
    void update(int level, bool cover, float seconds);
    // The eased alpha, 0 to 1 (1: as ever): how opaque the player's body,
    // what it holds and the view model are drawn.
    float alpha() const { return alpha_ / 255.0f; }
    // How far under cover, 0 to 1: one less the alpha's way from
    // (12 - level) * 16 to 255. The screen's overlay shows by it, and the
    // refracting highlights/Obfuscate_character drawn over the player.
    float hidden() const;

    // Alpha a second. The original moves 17 a frame (170 a second over a
    // frame time it takes as no less than 0.1 s); OpenBL's is that at 60
    // frames a second, whatever the frame rate.
    static constexpr float kRate = 1020.0f;

private:
    float alpha_ = 255.0f;
    int level_ = 0;
};

// The renderer's night vision (docs/RENDERING.md#night-vision): how far the
// world's lightmaps are brightened and their colours deepened; 0 is none.
// The original's client sets it each frame (CViewRender::RenderView,
// client.dll 0x1019dd26) from the player's m_nightvision_level, to the power
// 1.5 and times 5; the server keeps that level as Active_Auspex within 0 and
// 5, or 5 while Protean is at work (vampire.dll 0x10052845). Obfuscate's
// cover adds cl_obfuscate_nightvision (20) by how far under cover the player
// is (ObfuscateLook::hidden). A whole number, cut short.
int night_vision(int auspex, bool protean, float hidden);

// Auspex's focus (docs/scripting/disciplines.md#auspex-focus): the client's
// insight drawing, which the original never sets off, set off by OpenBL.
// How strongly it shows is client.dll's GetInsightAmount (0x100a7990): once a
// frame it moves toward intensity / 255 x 0.8 while there is a target, and
// toward 0 when there is none, at 0.8 a second; under 0.1 it shows nothing.
// What lies behind the target is blurred by it (*OpenBL's:* the original's
// overlay blurs the whole view), and the target drawn again in
// highlights/insight at a quarter of it.
class InsightFocus {
public:
    // One frame: whom the player looks at (nullopt: no one) and how intensely
    // (m_nInsightIntensity, 0 to 255).
    void update(std::optional<std::uint32_t> target, int intensity, float seconds);
    // How strongly it shows, 0 to 0.8 (0 under 0.1).
    float amount() const { return amount_ > kFloor ? amount_ : 0.0f; }
    // The one drawn again (m_idxInsightTarget): the target now; nullopt as
    // soon as there is none, while the blur still fades.
    std::optional<std::uint32_t> target() const { return target_; }
    // *OpenBL's:* how far off the view is sharp, given how far the target is
    // now: that, eased over a moment from one target to another's distance.
    float sharp_to(float distance);
    // The same with no target any more: where it was.
    float sharp_to() const { return sharp_to_; }

    static constexpr float kScale = 0.8f; // Of intensity / 255 (0x1022e900).
    static constexpr float kRate = 0.8f;  // A second (0x100cd9e0's rate).
    static constexpr float kFloor = 0.1f; // Under it, nothing (0x10224050).

private:
    float amount_ = 0.0f;
    float sharp_to_ = 0.0f;
    float since_ = 0.0f; // Seconds since sharp_to's last.
    std::optional<std::uint32_t> target_;
};
// *OpenBL's:* the intensity Auspex looks with, by its level (Active_Auspex):
// a fifth of 255 a level, whole at 5.
int insight_intensity(int auspex);

} // namespace openbl::game
