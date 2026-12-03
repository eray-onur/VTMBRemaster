#pragma once

// The player's options (the options menu, docs/UI.md#options), with the
// original's defaults (cfg/default.cfg), and the key bindings it lists.

#include "openbl/vfs/game_filesystem.hpp"

#include <string>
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

// scripts/kb_act.lst's actions, in order, each with the first two keys
// cfg/default.cfg binds to it (the Keyboard tab: UPARROW, then w).
std::vector<KeyBinding> key_bindings(const vfs::GameFileSystem& files);

} // namespace openbl::game
