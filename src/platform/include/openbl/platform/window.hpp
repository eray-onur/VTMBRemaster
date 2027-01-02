#pragma once

// Native window and input, backed by SDL3. Graphics-API handles are passed as
// opaque integers so that this header does not depend on Vulkan or D3D.

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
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
    // Keys and buttons by the original's names (scripts/kb_keys.lst: "w",
    // "UPARROW", "SHIFT", "MOUSE1", "MWHEELUP"...), compared without case,
    // for the key bindings: held now, and gone down since the previous poll
    // (the wheel's two only that).
    bool down(std::string_view name) const;
    bool pressed(std::string_view name) const;
    const std::vector<std::string>& pressed_names() const { return pressed_names_; }
    // Keys gone down since the previous poll and keys repeating as they are
    // held, by name, in order: a text field's editing keys (Backspace, the
    // arrows) repeat as typing does.
    const std::vector<std::string>& typed_names() const { return typed_names_; }
    // This input without its keyboard (keys, names, text); the mouse kept.
    Input without_keyboard() const {
        Input out;
        out.buttons_ = buttons_;
        out.buttons_pressed_ = buttons_pressed_;
        out.mouse_dx_ = mouse_dx_;
        out.mouse_dy_ = mouse_dy_;
        out.wheel_ = wheel_;
        out.mouse_x_ = mouse_x_;
        out.mouse_y_ = mouse_y_;
        for (const std::string& n : pressed_names_) {
            if (n.rfind("MOUSE", 0) == 0 || n.rfind("MWHEEL", 0) == 0) {
                out.pressed_names_.push_back(n);
            }
        }
        for (const std::string& n : down_names_) {
            if (n.rfind("MOUSE", 0) == 0) {
                out.down_names_.push_back(n);
            }
        }
        return out;
    }
    // The mouse's buttons as if let go: one held down counts again once it
    // is pressed anew.
    void let_go_buttons() {
        buttons_.fill(false);
        buttons_pressed_.fill(false);
        const auto mouse = [](const std::string& n) { return n.rfind("MOUSE", 0) == 0; };
        std::erase_if(pressed_names_, mouse);
        std::erase_if(down_names_, mouse);
    }
    static std::string_view name_of(Key k);
    static std::string_view name_of(MouseButton b);
    // Holds a key down as if it were (scripted runs).
    void hold(Key k) {
        keys_[static_cast<std::size_t>(k)] = true;
        name_down(name_of(k), false);
    }
    // Presses a key as if it went down this frame (scripted runs).
    void press(Key k) {
        keys_[static_cast<std::size_t>(k)] = true;
        pressed_[static_cast<std::size_t>(k)] = true;
        name_down(name_of(k), true);
    }
    // A key by the original's name held, or gone down this frame (scripted
    // runs: keys the Key list lacks, "h", "LEFTARROW", "\\").
    void hold(std::string_view name) { name_down(name, false); }
    // One the Key list has goes down there too, as a key pressed does.
    void press(std::string_view name);
    // Text typed this frame (scripted runs).
    void type(std::string_view text) { text_ += text; }
    // Moves the mouse this frame, in pixels (scripted runs).
    void move(float dx, float dy) {
        mouse_dx_ += dx;
        mouse_dy_ += dy;
    }
    // Turns the mouse wheel this frame (scripted runs; positive: up).
    void scroll(float amount) {
        wheel_ += amount;
        if (amount != 0) {
            pressed_names_.emplace_back(amount > 0 ? "MWHEELUP" : "MWHEELDOWN");
        }
    }
    // Presses a mouse button as if it went down this frame (scripted runs).
    void press(MouseButton b) {
        buttons_[static_cast<std::size_t>(b)] = true;
        buttons_pressed_[static_cast<std::size_t>(b)] = true;
        name_down(name_of(b), true);
    }

private:
    friend class Window;
    void name_down(std::string_view name, bool pressed);
    void name_up(std::string_view name);
    std::vector<std::string> down_names_, pressed_names_, typed_names_;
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

// Waits `seconds` as closely as the system allows: short sleeps, then a
// spin for the last of it (the frame rate limit's; needs a Window made).
void wait_precisely(double seconds);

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

    // Shown each event of the system's (an SDL_Event) before poll_events takes
    // it: for an interface with input of its own (the mod editor's).
    void set_event_hook(std::function<void(const void* sdl_event)> hook) { event_hook_ = std::move(hook); }
    // Processes pending events. Returns false once the user asked to quit.
    bool poll_events();
    // Takes what the system has for the window without looking at it: the
    // next poll_events() does. For a long load, so that the system does not
    // take the program for hung.
    void pump_events();

    const Input& input() const { return input_; }
    // Input::let_go_buttons, kept until the next press.
    void let_go_buttons() { input_.let_go_buttons(); }
    std::pair<std::uint32_t, std::uint32_t> framebuffer_size() const;
    // In window points, as the mouse position is (the framebuffer may be larger).
    std::pair<int, int> size() const;
    bool minimized() const;
    void set_title(const std::string& title);
    // The screen (the options' Resolution and Fullscreen; OpenBL's).
    // Sizes are in pixels. The full-screen sizes the window's display
    // offers, largest first, each once; and its desktop's.
    std::vector<std::pair<std::uint32_t, std::uint32_t>> display_sizes() const;
    std::pair<std::uint32_t, std::uint32_t> desktop_size() const;
    // In a window: its size.
    void set_size(std::uint32_t width, std::uint32_t height);
    // The whole screen: borderless at the desktop's size when width x height
    // is 0 x 0 or the desktop's, else in that display mode (the nearest the
    // display offers). Off: a window again.
    void set_fullscreen(bool on, std::uint32_t width = 0, std::uint32_t height = 0);
    bool fullscreen() const;
    // Alt+Enter went down since the previous poll (the Enter is not pressed).
    bool fullscreen_toggled() const { return fullscreen_toggled_; }
    // Hides the cursor and reports unbounded relative motion while enabled.
    void set_relative_mouse(bool enabled);
    // Typing into a field: Input::text() gets what is typed.
    void set_text_input(bool enabled);
    // While held, text input stays on whatever set_text_input asks (the
    // console, over screens that turn it off each frame).
    void hold_text_input(bool held);
    // The system clipboard's text (UTF-8); empty if none.
    std::string clipboard_text() const;
    // Puts UTF-8 text on the system clipboard. Returns false on failure.
    bool set_clipboard_text(const std::string& text);

    // Vulkan integration.
    std::vector<const char*> vulkan_instance_extensions() const;
    // Returns a VkSurfaceKHR for the given VkInstance. Throws on failure.
    std::uint64_t create_vulkan_surface(void* vk_instance) const;

    SDL_Window* handle() const { return window_; }

private:
    SDL_Window* window_ = nullptr;
    Input input_;
    std::function<void(const void*)> event_hook_;
    bool fullscreen_toggled_ = false;
    bool text_input_ = false, text_input_held_ = false;
};

} // namespace openbl::platform
