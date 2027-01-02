#pragma once

// Free-fly camera in Source coordinates: +Z up, yaw around Z, pitch up positive.

#include "openbl/platform/window.hpp"
#include "openbl/render/projection.hpp"

#include <glm/glm.hpp>

#include <optional>

namespace openbl::app {

struct Camera {
    glm::vec3 position{0.0f};
    float yaw = 0.0f;   // Degrees; 0 looks along +X.
    float pitch = 0.0f; // Degrees.
    float speed = 400.0f; // Units per second.
    float fov = 75.0f;
    float degrees_per_pixel = 0.15f; // Mouse look (the options' sensitivity).
    bool reverse = false;            // Mouse up looks down (the options' Reverse mouse).
    // The options' Mouse filter (m_filter): each frame's motion is the mean
    // of its own and the last frame's (client.dll 0x10106410).
    bool mouse_filter = false;
    float last_dx = 0.0f, last_dy = 0.0f;
    // The options' Mouse look (+mlook held): off, the mouse's up and down
    // walks instead of pitching the view while walking (CInput::ApplyMouse,
    // client.dll 0x10106560: forwardmove -= m_forward x the scaled motion).
    bool mouse_look = true;
    // That walk this frame, as a share of a held +forward (cl_forwardspeed
    // 400); set by look().
    float mouse_forward = 0.0f;
    // +strafe held (in_strafe, client.dll 0x104d3978): the mouse's left and
    // right steps aside instead of turning (sidemove += m_side, 0.8, x the
    // scaled motion: 0x101065c8), and its up and down walks instead of
    // pitching, mouse look or not (0x1010660b). Set each frame.
    bool strafe = false;
    // That step this frame, as a share of a held +moveright (cl_sidespeed
    // 400); set by look().
    float mouse_side = 0.0f;

    // Where the picture is drawn from when that is not the camera itself
    // (the third-person camera behind the player, while the camera stays at
    // the eyes); empty: the camera.
    struct Eye {
        glm::vec3 position{0.0f};
        float pitch = 0.0f, yaw = 0.0f;
        float roll = 0.0f; // Degrees about the view's direction (a camera track's).
    };
    std::optional<Eye> render_from;
    // A screen shake (game::ScreenShake): moves the picture's viewpoint and
    // rolls it about the view's direction (degrees).
    glm::vec3 shake{0.0f};
    float shake_roll = 0.0f;
    // The player's view punch (sim::ViewPunch; pitch up positive), added to
    // the view drawn from the camera itself (client.dll's normal view adds
    // it, 0x10191427), not to forward().
    float punch_pitch = 0.0f, punch_yaw = 0.0f;
    // Bach's holy light pulling the view (game::Bach::take_holy_light_pull;
    // pitch up positive): added to the view drawn from the camera itself
    // alone, not to forward() nor to what the player aims at.
    float holy_pitch = 0.0f, holy_yaw = 0.0f;

    // The picture's tangents of half its angles times this (OpenBL's:
    // game::CelerityFeel::widen); nothing but the picture is wider.
    float widen = 1.0f;

    glm::vec3 forward() const;
    // The view drawn: from render_from when set.
    glm::mat4 view() const;
    glm::vec3 view_position() const { return (render_from ? render_from->position : position) + shake; }
    glm::mat4 projection(float aspect, float z_near = render::kNear) const;

    // Right mouse: look (the caller captures the cursor). WASD: move. E/Q or Space/Ctrl: up/down. Shift: fast.
    // Wheel: speed.
    void update(const platform::Input& input, float dt);
    // Only the mouse look (while walking, the player moves the camera).
    // Mouse movement turns the view: always (walking, as the game does), or
    // while the right button is held (flying, where Mouse look is always on).
    void look(const platform::Input& input, bool always = false);
};

} // namespace openbl::app
