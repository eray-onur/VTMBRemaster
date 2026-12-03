#pragma once

// Camera shots (vdata/camerashots/*.txt, "CameraShotTable"): where a scripted
// camera starts, where it moves to, what it looks at and how fast it gets
// there. Dialogue opens with the NPC's "default_camera" shot. See
// docs/formats/camera_shots.md.

#include "openbl/formats/bsp.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace openbl::formats {

// Whose position a point of the shot is taken from.
enum class ShotAnchor { Player, DialogTarget, GrappleTarget, GrappleAttacker, GrappleVictim, World, Named };

// How the point follows that entity.
enum class ShotAttach {
    Follow,          // Moves with it; the offset turns with the attachment's facing.
    FollowNoAngles,  // Moves with it; the offset stays in world axes.
    None,            // Placed once, when the shot starts.
    FollowEntAngles, // Moves with it; the offset turns with the entity's facing.
};

struct ShotPoint {
    ShotAnchor anchor = ShotAnchor::Player;
    // "Origin", "Center", "EyePosition", "Bottom", "Top", "AbsMin", "AbsMax",
    // "Bone: <name>" or "Attachment: <name>", as written.
    std::string attach_pos = "Origin";
    ShotAttach attach = ShotAttach::None;
    // [forward, left, up] from the attach position: in the facing for Follow
    // and FollowEntAngles, in world axes for None and FollowNoAngles.
    Vec3 offset{};
};

struct CameraShot {
    std::string name;
    std::optional<ShotPoint> start; // None: from wherever the camera is.
    std::optional<ShotPoint> end;   // None: the camera does not move.
    std::vector<ShotPoint> targets; // Looks at the one, or halfway between two.
    // CameraConstraints, with the DLLs' defaults for those a shot leaves
    // out (client.dll's reader, 0x10028e7c).
    float move_speed = 150.0f;  // Units per second.
    float move_accel = 50.0f;   // Units per second per second.
    float turn_accel = 30.0f;   // Degrees per second per second.
    Vec3 max_turn_rate{90.0f, 90.0f, 90.0f}; // Degrees per second: pitch, yaw, roll.
    float distance_tolerance = 10.0f;
    Vec3 angular_tolerance{1.0f, 1.0f, 1.0f};
    float fov = 75.0f;            // Degrees, 20 to 120.
    bool dialog_pov = false;      // NPCs look at the camera, not the player's eyes.
    bool auto_position = false;   // AutoPositionFromTarget.
    bool show_hud = false;
    bool draw_viewmodel = false;
    bool snap_on_shot_change = false;
    bool sync_rotate_on_move = false;
};

// The shots of one file. Vectors may be quoted ("[40, 0, 65]") or not; never
// throws, unreadable values keep their defaults.
std::vector<CameraShot> parse_camera_shots(std::string_view text);

// The point names: "DialogTarget" -> ShotAnchor::DialogTarget, and so on.
std::optional<ShotAnchor> shot_anchor(std::string_view name);
std::optional<ShotAttach> shot_attach(std::string_view name);

} // namespace openbl::formats
