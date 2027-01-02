#include "openbl/platform/window.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <iterator>
#include <stdexcept>

namespace openbl::platform {

namespace {

int key_index(SDL_Scancode code) {
    switch (code) {
    case SDL_SCANCODE_W: return static_cast<int>(Key::W);
    case SDL_SCANCODE_A: return static_cast<int>(Key::A);
    case SDL_SCANCODE_S: return static_cast<int>(Key::S);
    case SDL_SCANCODE_D: return static_cast<int>(Key::D);
    case SDL_SCANCODE_Q: return static_cast<int>(Key::Q);
    case SDL_SCANCODE_E: return static_cast<int>(Key::E);
    case SDL_SCANCODE_C: return static_cast<int>(Key::C);
    case SDL_SCANCODE_I: return static_cast<int>(Key::I);
    case SDL_SCANCODE_L: return static_cast<int>(Key::L);
    case SDL_SCANCODE_P: return static_cast<int>(Key::P);
    case SDL_SCANCODE_V: return static_cast<int>(Key::V);
    case SDL_SCANCODE_Z: return static_cast<int>(Key::Z);
    case SDL_SCANCODE_F: return static_cast<int>(Key::F);
    case SDL_SCANCODE_SPACE: return static_cast<int>(Key::Space);
    case SDL_SCANCODE_LCTRL: return static_cast<int>(Key::Ctrl);
    case SDL_SCANCODE_LSHIFT: return static_cast<int>(Key::Shift);
    case SDL_SCANCODE_ESCAPE: return static_cast<int>(Key::Escape);
    case SDL_SCANCODE_TAB: return static_cast<int>(Key::Tab);
    case SDL_SCANCODE_F1: return static_cast<int>(Key::F1);
    case SDL_SCANCODE_F2: return static_cast<int>(Key::F2);
    case SDL_SCANCODE_F3: return static_cast<int>(Key::F3);
    case SDL_SCANCODE_F4: return static_cast<int>(Key::F4);
    case SDL_SCANCODE_F8: return static_cast<int>(Key::F8);
    case SDL_SCANCODE_F9: return static_cast<int>(Key::F9);
    case SDL_SCANCODE_F12: return static_cast<int>(Key::F12);
    case SDL_SCANCODE_BACKSPACE: return static_cast<int>(Key::Backspace);
    case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: return static_cast<int>(Key::Enter);
    case SDL_SCANCODE_1: case SDL_SCANCODE_KP_1: return static_cast<int>(Key::Num1);
    case SDL_SCANCODE_2: case SDL_SCANCODE_KP_2: return static_cast<int>(Key::Num2);
    case SDL_SCANCODE_3: case SDL_SCANCODE_KP_3: return static_cast<int>(Key::Num3);
    case SDL_SCANCODE_4: case SDL_SCANCODE_KP_4: return static_cast<int>(Key::Num4);
    case SDL_SCANCODE_5: case SDL_SCANCODE_KP_5: return static_cast<int>(Key::Num5);
    case SDL_SCANCODE_6: case SDL_SCANCODE_KP_6: return static_cast<int>(Key::Num6);
    case SDL_SCANCODE_7: case SDL_SCANCODE_KP_7: return static_cast<int>(Key::Num7);
    case SDL_SCANCODE_8: case SDL_SCANCODE_KP_8: return static_cast<int>(Key::Num8);
    case SDL_SCANCODE_9: case SDL_SCANCODE_KP_9: return static_cast<int>(Key::Num9);
    case SDL_SCANCODE_R: return static_cast<int>(Key::R);
    default: return -1;
    }
}

// A key's name as the original's (scripts/kb_keys.lst); null: none it names.
const char* key_name(SDL_Scancode code) {
    static constexpr const char* kLetters[] = {"a", "b", "c", "d", "e", "f", "g", "h", "i", "j", "k", "l", "m",
                                               "n", "o", "p", "q", "r", "s", "t", "u", "v", "w", "x", "y", "z"};
    static constexpr const char* kDigits[] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "0"};
    static constexpr const char* kFunction[] = {"F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10", "F11", "F12"};
    if (code >= SDL_SCANCODE_A && code <= SDL_SCANCODE_Z) {
        return kLetters[code - SDL_SCANCODE_A];
    }
    if (code >= SDL_SCANCODE_1 && code <= SDL_SCANCODE_0) {
        return kDigits[code - SDL_SCANCODE_1];
    }
    if (code >= SDL_SCANCODE_KP_1 && code <= SDL_SCANCODE_KP_0) {
        return kDigits[code - SDL_SCANCODE_KP_1]; // (The list names no keypad keys.)
    }
    if (code >= SDL_SCANCODE_F1 && code <= SDL_SCANCODE_F12) {
        return kFunction[code - SDL_SCANCODE_F1];
    }
    switch (code) {
    case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: return "ENTER";
    case SDL_SCANCODE_ESCAPE: return "ESCAPE";
    case SDL_SCANCODE_BACKSPACE: return "BACKSPACE";
    case SDL_SCANCODE_TAB: return "TAB";
    case SDL_SCANCODE_SPACE: return "SPACE";
    case SDL_SCANCODE_MINUS: return "-";
    case SDL_SCANCODE_EQUALS: return "=";
    case SDL_SCANCODE_LEFTBRACKET: return "[";
    case SDL_SCANCODE_RIGHTBRACKET: return "]";
    case SDL_SCANCODE_BACKSLASH: return "\\";
    case SDL_SCANCODE_SEMICOLON: return ";";
    case SDL_SCANCODE_APOSTROPHE: return "'";
    case SDL_SCANCODE_GRAVE: return "`";
    case SDL_SCANCODE_COMMA: return ",";
    case SDL_SCANCODE_PERIOD: return ".";
    case SDL_SCANCODE_SLASH: return "/";
    case SDL_SCANCODE_PAUSE: return "PAUSE";
    case SDL_SCANCODE_INSERT: return "INS";
    case SDL_SCANCODE_DELETE: return "DEL";
    case SDL_SCANCODE_HOME: return "HOME";
    case SDL_SCANCODE_END: return "END";
    case SDL_SCANCODE_PAGEUP: return "PGUP";
    case SDL_SCANCODE_PAGEDOWN: return "PGDN";
    case SDL_SCANCODE_UP: return "UPARROW";
    case SDL_SCANCODE_DOWN: return "DOWNARROW";
    case SDL_SCANCODE_LEFT: return "LEFTARROW";
    case SDL_SCANCODE_RIGHT: return "RIGHTARROW";
    case SDL_SCANCODE_LALT: case SDL_SCANCODE_RALT: return "ALT";
    case SDL_SCANCODE_LCTRL: case SDL_SCANCODE_RCTRL: return "CTRL";
    case SDL_SCANCODE_LSHIFT: case SDL_SCANCODE_RSHIFT: return "SHIFT";
    default: return nullptr;
    }
}

bool same(std::string_view a, std::string_view b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
               return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
           });
}

int button_index(Uint8 button) {
    switch (button) {
    case SDL_BUTTON_LEFT: return static_cast<int>(MouseButton::Left);
    case SDL_BUTTON_RIGHT: return static_cast<int>(MouseButton::Right);
    case SDL_BUTTON_MIDDLE: return static_cast<int>(MouseButton::Middle);
    default: return -1;
    }
}

} // namespace

bool Input::down(std::string_view name) const {
    return std::any_of(down_names_.begin(), down_names_.end(), [&](const std::string& n) { return same(n, name); });
}

bool Input::pressed(std::string_view name) const {
    return std::any_of(pressed_names_.begin(), pressed_names_.end(), [&](const std::string& n) { return same(n, name); });
}

void Input::name_down(std::string_view name, bool pressed) {
    if (name.empty()) {
        return;
    }
    if (!down(name)) {
        down_names_.emplace_back(name);
    }
    if (pressed) {
        pressed_names_.emplace_back(name);
    }
}

void Input::press(std::string_view name) {
    for (std::size_t k = 0; k < keys_.size(); ++k) {
        const std::string_view key = name_of(static_cast<Key>(k));
        if (std::equal(key.begin(), key.end(), name.begin(), name.end(), [](char a, char b) {
                return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
            })) {
            keys_[k] = pressed_[k] = true;
        }
    }
    name_down(name, true);
}

void Input::name_up(std::string_view name) {
    std::erase_if(down_names_, [&](const std::string& n) { return same(n, name); });
}

std::string_view Input::name_of(Key k) {
    static constexpr const char* kNames[] = {"w", "a", "s", "d", "q", "e", "c", "f", "i", "l", "p", "r", "v", "z",
                                             "SPACE", "CTRL", "SHIFT", "ESCAPE", "TAB", "F1", "F2", "F3", "F4", "F8",
                                             "F9", "F12", "BACKSPACE", "ENTER", "1", "2", "3", "4", "5", "6", "7",
                                             "8", "9"};
    static_assert(std::size(kNames) == static_cast<std::size_t>(Key::Count));
    return kNames[static_cast<std::size_t>(k)];
}

std::string_view Input::name_of(MouseButton b) {
    static constexpr const char* kNames[] = {"MOUSE1", "MOUSE2", "MOUSE3"};
    return kNames[static_cast<std::size_t>(b)];
}

std::filesystem::path user_data_dir() {
    char* path = SDL_GetPrefPath("OpenBL", "OpenBL");
    if (!path) {
        return {};
    }
    std::filesystem::path out(reinterpret_cast<const char8_t*>(path));
    SDL_free(path);
    return out;
}

void wait_precisely(double seconds) {
    if (seconds > 0.0) {
        SDL_DelayPrecise(static_cast<Uint64>(seconds * 1e9));
    }
}

Window::Window(const WindowDesc& desc) {
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        throw std::runtime_error(std::string("SDL_Init failed: ") + SDL_GetError());
    }
    window_ = SDL_CreateWindow(desc.title.c_str(), static_cast<int>(desc.width), static_cast<int>(desc.height),
                               SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!window_) {
        const std::string error = SDL_GetError();
        SDL_Quit();
        throw std::runtime_error("SDL_CreateWindow failed: " + error);
    }
}

Window::~Window() {
    SDL_DestroyWindow(window_);
    SDL_Quit();
}

bool Window::poll_events() {
    input_.pressed_.fill(false);
    input_.buttons_pressed_.fill(false);
    input_.mouse_dx_ = 0;
    input_.mouse_dy_ = 0;
    input_.wheel_ = 0;
    input_.text_.clear();
    input_.pressed_names_.clear();
    input_.typed_names_.clear();
    fullscreen_toggled_ = false;
    bool keep_running = true;
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        if (event_hook_) {
            event_hook_(&event);
        }
        switch (event.type) {
        case SDL_EVENT_QUIT:
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
            keep_running = false;
            break;
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP: {
            // Alt+Enter: the whole screen or a window (OpenBL's), not an Enter.
            if (event.type == SDL_EVENT_KEY_DOWN && (event.key.mod & SDL_KMOD_ALT) &&
                (event.key.scancode == SDL_SCANCODE_RETURN || event.key.scancode == SDL_SCANCODE_KP_ENTER)) {
                fullscreen_toggled_ = fullscreen_toggled_ || !event.key.repeat;
                break;
            }
            if (const char* name = key_name(event.key.scancode)) {
                if (event.type == SDL_EVENT_KEY_DOWN) {
                    input_.name_down(name, !event.key.repeat);
                    input_.typed_names_.emplace_back(name);
                } else {
                    input_.name_up(name);
                }
            }
            const int k = key_index(event.key.scancode);
            if (k >= 0) {
                const bool down = event.type == SDL_EVENT_KEY_DOWN;
                if (down && !event.key.repeat) {
                    input_.pressed_[static_cast<std::size_t>(k)] = true;
                }
                input_.keys_[static_cast<std::size_t>(k)] = down;
            }
            break;
        }
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP: {
            const int b = button_index(event.button.button);
            if (b >= 0) {
                input_.buttons_[static_cast<std::size_t>(b)] = event.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
                const std::string_view name = Input::name_of(static_cast<MouseButton>(b));
                if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
                    input_.buttons_pressed_[static_cast<std::size_t>(b)] = true;
                    input_.name_down(name, true);
                } else {
                    input_.name_up(name);
                }
            }
            break;
        }
        case SDL_EVENT_MOUSE_MOTION:
            input_.mouse_dx_ += event.motion.xrel;
            input_.mouse_dy_ += event.motion.yrel;
            input_.mouse_x_ = event.motion.x;
            input_.mouse_y_ = event.motion.y;
            break;
        case SDL_EVENT_MOUSE_WHEEL:
            input_.wheel_ += event.wheel.y;
            if (event.wheel.y != 0) {
                input_.pressed_names_.emplace_back(event.wheel.y > 0 ? "MWHEELUP" : "MWHEELDOWN");
            }
            break;
        case SDL_EVENT_TEXT_INPUT:
            input_.text_ += event.text.text;
            break;
        case SDL_EVENT_WINDOW_FOCUS_LOST:
            input_.keys_.fill(false);
            input_.buttons_.fill(false);
            input_.down_names_.clear();
            break;
        default:
            break;
        }
    }
    return keep_running;
}

std::pair<int, int> Window::size() const {
    int w = 0, h = 0;
    SDL_GetWindowSize(window_, &w, &h);
    return {w, h};
}

std::pair<std::uint32_t, std::uint32_t> Window::framebuffer_size() const {
    int w = 0;
    int h = 0;
    SDL_GetWindowSizeInPixels(window_, &w, &h);
    return {static_cast<std::uint32_t>(w), static_cast<std::uint32_t>(h)};
}

void Window::pump_events() {
    SDL_PumpEvents();
}

bool Window::minimized() const {
    return (SDL_GetWindowFlags(window_) & SDL_WINDOW_MINIMIZED) != 0;
}

void Window::set_title(const std::string& title) {
    SDL_SetWindowTitle(window_, title.c_str());
}

std::vector<std::pair<std::uint32_t, std::uint32_t>> Window::display_sizes() const {
    std::vector<std::pair<std::uint32_t, std::uint32_t>> sizes;
    int count = 0;
    SDL_DisplayMode** modes = SDL_GetFullscreenDisplayModes(SDL_GetDisplayForWindow(window_), &count);
    if (!modes) {
        return sizes;
    }
    for (int i = 0; i < count; ++i) {
        const std::pair size{static_cast<std::uint32_t>(static_cast<float>(modes[i]->w) * modes[i]->pixel_density + 0.5f),
                             static_cast<std::uint32_t>(static_cast<float>(modes[i]->h) * modes[i]->pixel_density + 0.5f)};
        if (std::find(sizes.begin(), sizes.end(), size) == sizes.end()) {
            sizes.push_back(size);
        }
    }
    SDL_free(modes);
    std::sort(sizes.begin(), sizes.end(), [](const auto& a, const auto& b) {
        return a.first != b.first ? a.first > b.first : a.second > b.second;
    });
    return sizes;
}

std::pair<std::uint32_t, std::uint32_t> Window::desktop_size() const {
    const SDL_DisplayMode* mode = SDL_GetDesktopDisplayMode(SDL_GetDisplayForWindow(window_));
    if (!mode) {
        return {0, 0};
    }
    return {static_cast<std::uint32_t>(static_cast<float>(mode->w) * mode->pixel_density + 0.5f),
            static_cast<std::uint32_t>(static_cast<float>(mode->h) * mode->pixel_density + 0.5f)};
}

void Window::set_size(std::uint32_t width, std::uint32_t height) {
    // SDL sizes a window in points.
    const float density = std::max(SDL_GetWindowPixelDensity(window_), 0.01f);
    SDL_SetWindowSize(window_, static_cast<int>(static_cast<float>(width) / density + 0.5f),
                      static_cast<int>(static_cast<float>(height) / density + 0.5f));
}

void Window::set_fullscreen(bool on, std::uint32_t width, std::uint32_t height) {
    if (!on) {
        SDL_SetWindowFullscreen(window_, false);
        return;
    }
    const auto desktop = desktop_size();
    const SDL_DisplayMode* chosen = nullptr; // Borderless at the desktop's size.
    SDL_DisplayMode** modes = nullptr;
    if (width && height && std::pair{width, height} != desktop) {
        int count = 0;
        modes = SDL_GetFullscreenDisplayModes(SDL_GetDisplayForWindow(window_), &count);
        // The size's mode at its highest refresh rate (listed first), else the nearest.
        long best = -1;
        for (int i = 0; modes && i < count; ++i) {
            const long w = static_cast<long>(static_cast<float>(modes[i]->w) * modes[i]->pixel_density + 0.5f);
            const long h = static_cast<long>(static_cast<float>(modes[i]->h) * modes[i]->pixel_density + 0.5f);
            const long off = std::abs(w - static_cast<long>(width)) + std::abs(h - static_cast<long>(height));
            if (best < 0 || off < best) {
                best = off;
                chosen = modes[i];
            }
        }
    }
    SDL_SetWindowFullscreenMode(window_, chosen);
    SDL_SetWindowFullscreen(window_, true);
    SDL_free(modes);
}

bool Window::fullscreen() const {
    return (SDL_GetWindowFlags(window_) & SDL_WINDOW_FULLSCREEN) != 0;
}

void Window::set_relative_mouse(bool enabled) {
    SDL_SetWindowRelativeMouseMode(window_, enabled);
}

void Window::set_text_input(bool enabled) {
    enabled = enabled || text_input_held_;
    if (enabled == text_input_ && enabled == SDL_TextInputActive(window_)) {
        return;
    }
    text_input_ = enabled;
    if (enabled) {
        SDL_StartTextInput(window_);
    } else {
        SDL_StopTextInput(window_);
    }
}

void Window::hold_text_input(bool held) {
    text_input_held_ = held;
    set_text_input(held || text_input_);
}

std::string Window::clipboard_text() const {
    char* text = SDL_GetClipboardText();
    if (!text) {
        return {};
    }
    std::string out(text);
    SDL_free(text);
    return out;
}

bool Window::set_clipboard_text(const std::string& text) {
    return SDL_SetClipboardText(text.c_str());
}

std::vector<const char*> Window::vulkan_instance_extensions() const {
    Uint32 count = 0;
    const char* const* names = SDL_Vulkan_GetInstanceExtensions(&count);
    if (!names) {
        throw std::runtime_error(std::string("SDL_Vulkan_GetInstanceExtensions failed: ") + SDL_GetError());
    }
    return {names, names + count};
}

std::uint64_t Window::create_vulkan_surface(void* vk_instance) const {
    VkSurfaceKHR surface{};
    if (!SDL_Vulkan_CreateSurface(window_, static_cast<VkInstance>(vk_instance), nullptr, &surface)) {
        throw std::runtime_error(std::string("SDL_Vulkan_CreateSurface failed: ") + SDL_GetError());
    }
    return reinterpret_cast<std::uint64_t>(surface);
}

} // namespace openbl::platform
