#pragma once

// Native window and input, backed by SDL3. Graphics-API handles are passed as
// opaque integers so that this header does not depend on Vulkan or D3D.

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

struct SDL_Window;

namespace openbl::platform {

enum class Key : std::uint8_t {
    W, A, S, D, Q, E, C, F, I, L, P, R, V, Z, Space, Ctrl, Shift, Escape, Tab, F1, F2, F3, F4, F8, F9, F12, Backspace, Enter,
    Num1, Num2, Num3, Num4, Num5, Num6, Num7, Num8, Num9, // The number row (and keypad).
    Count
};

// Where OpenBL keeps what it writes for the user (its saves): the system's
// per-user application data folder (%APPDATA%/OpenBL/OpenBL on Windows),
// created if missing; empty if there is none.
std::filesystem::path user_data_dir();

enum class MouseButton : std::uint8_t { Left, Right, Middle, Count };

class Input {
public:
    bool down(Key k) const { return keys_[static_cast<std::size_t>(k)]; }
    bool pressed(Key k) const { return pressed_[static_cast<std::size_t>(k)]; }
    bool down(MouseButton b) const { return buttons_[static_cast<std::size_t>(b)]; }
    // Went down since the previous poll.
    bool pressed(MouseButton b) const { return buttons_pressed_[static_cast<std::size_t>(b)]; }
    // Mouse movement since the previous poll, in pixels.
    float mouse_dx() const { return mouse_dx_; }
    float mouse_dy() const { return mouse_dy_; }
    float wheel() const { return wheel_; }
    // Where the cursor is, in window pixels from the top left.
    float mouse_x() const { return mouse_x_; }
    float mouse_y() const { return mouse_y_; }
    // Text typed since the previous poll (UTF-8), while text input is on.
    const std::string& text() const { return text_; }
    // Holds a key down as if it were (scripted runs).
    void hold(Key k) { keys_[static_cast<std::size_t>(k)] = true; }
    // Presses a key as if it went down this frame (scripted runs).
    void press(Key k) {
        keys_[static_cast<std::size_t>(k)] = true;
        pressed_[static_cast<std::size_t>(k)] = true;
    }
    // Turns the mouse wheel this frame (scripted runs; positive: up).
    void scroll(float amount) { wheel_ += amount; }
    // Presses a mouse button as if it went down this frame (scripted runs).
    void press(MouseButton b) {
        buttons_[static_cast<std::size_t>(b)] = true;
        buttons_pressed_[static_cast<std::size_t>(b)] = true;
    }

private:
    friend class Window;
    std::array<bool, static_cast<std::size_t>(Key::Count)> keys_{};
    std::array<bool, static_cast<std::size_t>(Key::Count)> pressed_{};
    std::array<bool, static_cast<std::size_t>(MouseButton::Count)> buttons_{};
    std::array<bool, static_cast<std::size_t>(MouseButton::Count)> buttons_pressed_{};
    float mouse_dx_ = 0;
    float mouse_dy_ = 0;
    float wheel_ = 0;
    float mouse_x_ = 0, mouse_y_ = 0;
    std::string text_;
};

struct WindowDesc {
    std::string title = "OpenBL";
    std::uint32_t width = 1600;
    std::uint32_t height = 900;
};

class Window {
public:
    // Throws std::runtime_error.
    explicit Window(const WindowDesc& desc);
    ~Window();
    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    // Processes pending events. Returns false once the user asked to quit.
    bool poll_events();

    const Input& input() const { return input_; }
    std::pair<std::uint32_t, std::uint32_t> framebuffer_size() const;
    // In window points, as the mouse position is (the framebuffer may be larger).
    std::pair<int, int> size() const;
    bool minimized() const;
    void set_title(const std::string& title);
    // Hides the cursor and reports unbounded relative motion while enabled.
    void set_relative_mouse(bool enabled);
    // Typing into a field: Input::text() gets what is typed.
    void set_text_input(bool enabled);
    // Puts UTF-8 text on the system clipboard. Returns false on failure.
    bool set_clipboard_text(const std::string& text);

    // Vulkan integration.
    std::vector<const char*> vulkan_instance_extensions() const;
    // Returns a VkSurfaceKHR for the given VkInstance. Throws on failure.
    std::uint64_t create_vulkan_surface(void* vk_instance) const;

private:
    SDL_Window* window_ = nullptr;
    Input input_;
};

} // namespace openbl::platform
