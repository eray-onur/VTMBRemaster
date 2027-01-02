#include "camera.hpp"

#include "openbl/render/projection.hpp"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>

namespace openbl::app {

using platform::Key;

glm::vec3 Camera::forward() const {
    const float y = glm::radians(yaw);
    const float p = glm::radians(pitch);
    return {std::cos(p) * std::cos(y), std::cos(p) * std::sin(y), std::sin(p)};
}

glm::mat4 Camera::view() const {
    const float py = glm::radians(yaw + punch_yaw + holy_yaw), pp = glm::radians(pitch + punch_pitch + holy_pitch);
    glm::vec3 f{std::cos(pp) * std::cos(py), std::cos(pp) * std::sin(py), std::sin(pp)};
    if (render_from) {
        const float y = glm::radians(render_from->yaw);
        const float p = glm::radians(render_from->pitch);
        f = {std::cos(p) * std::cos(y), std::cos(p) * std::sin(y), std::sin(p)};
    }
    const glm::vec3 eye = view_position();
    glm::vec3 up(0, 0, 1);
    const float roll = shake_roll + (render_from ? render_from->roll : 0.0f);
    if (roll != 0.0f) {
        // Rolled about the view's direction (Rodrigues' rotation of up).
        const float r = glm::radians(roll);
        const glm::vec3 k = glm::normalize(f);
        up = up * std::cos(r) + glm::cross(k, up) * std::sin(r) + k * glm::dot(k, up) * (1.0f - std::cos(r));
    }
    return glm::lookAt(eye, eye + f, up);
}

glm::mat4 Camera::projection(float aspect, float z_near) const {
    const float angle = widen == 1.0f ? glm::radians(fov) : 2.0f * std::atan(std::tan(glm::radians(fov) * 0.5f) * widen);
    glm::mat4 p = render::perspective(angle, aspect, z_near, 65536.0f);
    p[1][1] *= -1.0f; // Vulkan clip space has +Y down.
    return p;
}

void Camera::look(const platform::Input& input, bool always) {
    // client.dll's AdjustYaw (0x101025f0) puts the view's yaw through
    // anglemod every frame, before the mouse turns it: 0 to 360 in steps of
    // 360/65536 (the truncation to int at 0x101d0ed4). The server takes the
    // yaw as sent, so scripts reading the player's GetAngles see that range
    // (the tutorial's jackflashChopshopDoor and jackflashChopshopOffice).
    yaw = 360.0f / 65536.0f * static_cast<float>(static_cast<int>(yaw * (65536.0f / 360.0f)) & 0xffff);
    mouse_forward = 0.0f;
    mouse_side = 0.0f;
    if (always || input.down(platform::MouseButton::Right)) {
        float dx = input.mouse_dx(), dy = input.mouse_dy();
        if (mouse_filter) {
            const float fx = (dx + last_dx) * 0.5f, fy = (dy + last_dy) * 0.5f;
            last_dx = dx;
            last_dy = dy;
            dx = fx;
            dy = fy;
        } else {
            last_dx = dx;
            last_dy = dy;
        }
        // The motion scaled by sensitivity (m_yaw is 0.022 a unit).
        const float sensitivity = degrees_per_pixel / 0.022f;
        const bool strafing = strafe && always;
        if (strafing) {
            mouse_side = dx * 0.8f * sensitivity / 400.0f; // m_side over cl_sidespeed.
        } else {
            yaw -= dx * degrees_per_pixel;
        }
        if ((mouse_look && !strafing) || !always) {
            pitch = std::clamp(pitch - dy * degrees_per_pixel * (reverse ? -1.0f : 1.0f), -89.0f, 89.0f);
        } else {
            // m_forward (1) x the motion scaled by sensitivity (m_yaw is
            // 0.022), over cl_forwardspeed.
            mouse_forward = -dy * sensitivity / 400.0f;
        }
    }
}

void Camera::update(const platform::Input& input, float dt) {
    look(input);
    if (input.wheel() != 0) {
        speed = std::clamp(speed * std::pow(1.25f, input.wheel()), 25.0f, 10000.0f);
    }
    const glm::vec3 f = forward();
    const glm::vec3 right = glm::normalize(glm::cross(f, glm::vec3(0, 0, 1)));
    glm::vec3 move(0.0f);
    if (input.down(Key::W)) move += f;
    if (input.down(Key::S)) move -= f;
    if (input.down(Key::D)) move += right;
    if (input.down(Key::A)) move -= right;
    if (input.down(Key::E) || input.down(Key::Space)) move.z += 1;
    if (input.down(Key::Q) || input.down(Key::Ctrl)) move.z -= 1;
    if (glm::dot(move, move) > 0) {
        const float boost = input.down(Key::Shift) ? 4.0f : 1.0f;
        position += glm::normalize(move) * speed * boost * dt;
    }
}

} // namespace openbl::app
