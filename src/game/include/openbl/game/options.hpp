#pragma once

// The player's options (the options menu, docs/UI.md#options), with the
// original's defaults (cfg/default.cfg), and the key bindings it lists.

#include "openbl/vfs/game_filesystem.hpp"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace openbl::game {

struct Settings {
    // Mouse.
    bool reverse_mouse = false;
    bool mouse_look = true;
    bool mouse_filter = false; // m_filter.
    float sensitivity = 3.0f;  // 1..20; the view turns m_yaw (0.022) degrees times this per pixel.
    // Audio.
    float volume = 1.0f;       // 0..1.
    bool subtitles = false;    // cl_captions: the NPC's line stays on screen while it is said.
    bool environmental_effects = true; // dsp_on.
    bool high_quality_audio = true;    // hisound.
    // Video.
    int resolution = 0; // Into the menu's list of screen sizes.
    bool bump_mapping = true;
    // Visual.
    int shadows = 0;              // None, Simple, Complex, Soft.
    float geometric_detail = 1.0f; // 0..1: Low..High.
    bool combat_effects = true;
    float gamma = 1.5f;           // 1..3.
    float particles = 1.0f;       // 0..1: Min..Normal.
    // Gameplay.
    bool auto_renew_disciplines = false;
    bool damage_floaters = true; // The original's damage_floaters, "1" by default.

    bool operator==(const Settings&) const = default;
};

// How far the view turns per pixel of mouse motion, in degrees (m_yaw x
// sensitivity), down positive when the mouse is reversed.
inline float degrees_per_pixel(const Settings& s) { return 0.022f * s.sensitivity; }

struct KeyBinding {
    std::string command; // "+forward".
    std::string action;  // "Move forward".
    std::string key;     // "UPARROW"; empty if unbound.
    std::string alternate;
};

// The key bindings (docs/UI.md#options): each key's command, by the
// original's key names (scripts/kb_keys.lst), compared without case; as
// the console's bind, unbind and unbindall leave them.
class Bindings {
public:
    // cfg/default.cfg's (its unbindall, then its binds).
    static Bindings defaults(const vfs::GameFileSystem& files);
    // A config file's lines run over these and over `settings` (null: not
    // read): unbindall, bind KEY COMMAND, unbind KEY, and the options'
    // cvars (config_text's).
    void run(std::string_view text, Settings* settings);
    // The command `key` runs; empty if none.
    std::string command(std::string_view key) const;
    // The keys bound to `command`, in the order they were bound.
    std::vector<std::string> keys(std::string_view command) const;
    void bind(std::string_view key, std::string_view command);
    void unbind(std::string_view key);
    void unbind_all() { binds_.clear(); }
    const std::vector<std::pair<std::string, std::string>>& all() const { return binds_; }
    bool operator==(const Bindings&) const = default;

private:
    std::vector<std::pair<std::string, std::string>> binds_; // Key, command.
};

// What the original's host_writeconfig puts in cfg/config.cfg, for these
// bindings and options: unbindall, a bind per key, then the options'
// cvars by the names gameui.dll's pages give them (sensitivity, m_pitch,
// m_filter, volume, cl_captions, dsp_on, hisound, cl_v_bump_mapping,
// cl_v_shadows, cl_v_geometric_detail, cl_v_combat_effects, cl_v_gamma,
// particle_scale, vdiscipline_allow_renewables, damage_floaters; Mouse
// look is +mlook held, in_mlook here).
std::string config_text(const Bindings& bindings, const Settings& settings);

// The Keyboard tab's rows: scripts/kb_act.lst's actions, in order, each
// with the first two keys bound to it, the higher key number first
// (scripts/kb_keys.lst: UPARROW, then w).
struct KeyTable {
    std::vector<std::pair<std::string, std::string>> actions; // Command, action.
    std::vector<std::pair<std::string, int>> numbers;          // Key name (lower case), number.
    static KeyTable load(const vfs::GameFileSystem& files);
};
std::vector<KeyBinding> key_bindings(const KeyTable& table, const Bindings& bindings);
// The rows for cfg/default.cfg's bindings.
std::vector<KeyBinding> key_bindings(const vfs::GameFileSystem& files);

} // namespace openbl::game
