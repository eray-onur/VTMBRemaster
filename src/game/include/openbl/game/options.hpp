#pragma once

// The player's options (the options menu, docs/UI.md#options), with the
// original's defaults (cfg/default.cfg), and the key bindings it lists.

#include "openbl/vfs/game_filesystem.hpp"

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace openbl::game {

inline constexpr float kMinFov = 60.0f, kMaxFov = 110.0f;

struct Settings {
    // The player's name (name): the last character's, as the original's
    // config.cfg keeps it. Character creation's name field starts with it.
    std::string player_name = "unnamed";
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
    // OpenBL's: the other sounds lowered under a conversation's lines
    // (audio::Mixer::set_ducking; saved as snd_duck_dialogue).
    bool dialogue_ducking = true;
    // OpenBL's: surround on four speakers or more, sounds behind muffled a
    // little on two (audio::Mixer::set_3d; saved as snd_3d).
    bool sound_3d = true;
    // OpenBL's: the reverb of the room the player is in, where the map names
    // none (game::RoomProbe; saved as snd_room_reverb).
    bool room_reverb = true;
    // OpenBL's: far sounds duller, and a moving one's pitch
    // (game::distance_muffle, Doppler; saved as snd_distance_effects).
    bool distance_effects = true;
    // OpenBL's: the characters' voices at one level (game::VoiceLevels;
    // saved as snd_even_voices).
    bool even_voices = true;
    // OpenBL's: sounds placed round the head, for headphones only
    // (audio::Mixer::set_headphones; saved as snd_headphones).
    bool headphones = false;
    // OpenBL's: rain heard from where it lands and thunder after the flashes
    // (SoundPlayer::set_storm_sounds; saved as snd_storm_sounds).
    bool storm_sounds = true;
    // OpenBL's: a loud mix turned down round its peaks, not cut off, and a
    // fight's music nearer the calm music's level (audio::Mixer::set_limiter,
    // SoundPlayer::set_balanced_music; saved as snd_balanced_mix).
    bool balanced_mix = true;
    // OpenBL's: music and backgrounds the maps name and the game never
    // shipped (sim::sound_stand_in; saved as snd_restored_sounds).
    bool restored_sounds = true;
    // OpenBL's: the music changes on the beat and is taken up where it was
    // (game::Music; saved as snd_music_on_beat).
    bool music_on_beat = true;
    // OpenBL's: creaks, drips and draughts in the maps that have next to no
    // sounds of their own (game::SmallSounds; saved as snd_small_sounds).
    bool small_sounds = true;
    // OpenBL's: the music dull and low over a rumble while someone looks for
    // the player (SoundPlayer::set_hunted_music; saved as snd_hunted_music).
    bool hunted_music = true;
    // OpenBL's: the hearts of the living heard by a player with next to no
    // blood (game::HungryHearts; saved as snd_hungry_hearts).
    bool hungry_hearts = true;
    // Video.
    int resolution = 0; // Into the menu's list of screen sizes (not saved: screen_width and screen_height are).
    bool bump_mapping = true;
    // OpenBL's: the screen (saved as screen_width, screen_height and
    // screen_windowed; the original keeps its video mode out of config.cfg).
    // 0 x 0: the size the window was made at. Not windowed: the whole
    // screen, borderless at the desktop's size, else in that display mode.
    std::uint32_t screen_width = 0, screen_height = 0;
    bool windowed = true;
    // OpenBL's: the view's field of view, horizontal at 4:3 as the game's
    // default_fov (75, the original's fixed view; saved under that name),
    // kMinFov..kMaxFov.
    float fov = 75.0f;
    // OpenBL's: anti-aliasing, into Off, 2x, 4x, 8x (msaa_samples; saved as
    // mat_antialias, the sample count: the original multisamples only when
    // started with -mat_antialias).
    int antialias = 2;
    // The frame rate limit: the original's fps_max (engine.dll's "Frame rate
    // limiter", "300"; 0: none), chosen on the Video page (OpenBL's: the
    // original has no control for it and keeps it out of config.cfg).
    float fps_max = 300.0f;
    // OpenBL's: vertical sync (saved as mat_vsync; the original syncs unless
    // started with -mat_novsync).
    bool vsync = true;
    // OpenBL's: the maps' cubemaps drawn again from the map as it starts, at
    // 256 texels a side, in place of the stored 32 (saved as
    // mat_sharp_reflections; docs/RENDERING.md#cubemaps-drawn-from-the-map).
    bool sharp_reflections = true;
    // OpenBL's: polished floors mirror what stands on them and over them,
    // by screen-space reflections (saved as mat_floor_reflections;
    // docs/RENDERING.md#floor-reflections).
    bool floor_reflections = true;
    // OpenBL's: blood pools spread under the dead and stay (saved as
    // mat_lasting_blood; docs/RENDERING.md#lasting-blood).
    bool lasting_blood = true;
    // OpenBL's: dust drifts in the light of the lamps indoors (saved as
    // mat_dust_in_light; docs/RENDERING.md#dust-in-the-light).
    bool dust_in_light = true;
    // Visual. Defaults and ranges are client.dll's cvars' and gameui.dll's
    // sliders' (docs/UI.md#options).
    int shadows = 3;               // None, Simple, Complex, Soft (cl_v_shadows "3").
    float geometric_detail = 5.0f; // 0..5: Low..High (cl_v_geometric_detail "5").
    bool combat_effects = true;
    // OpenBL's: the view's bright parts glow (saved as mat_bloom;
    // docs/RENDERING.md#bloom).
    bool bloom = true;
    // OpenBL's: corners, creases and the ground under things darkened by
    // the geometry near them (saved as mat_ambient_occlusion;
    // docs/RENDERING.md#ambient-occlusion).
    bool ambient_occlusion = true;
    // OpenBL's: the air round the lamps near the view lit, shadowed by the
    // brushes in the way (saved as mat_light_shafts;
    // docs/RENDERING.md#light-shafts).
    bool light_shafts = true;
    // OpenBL's: water with two layers of waves, soft shores, the lamps' glints,
    // and a sea under the Santa Monica pier (saved as mat_enhanced_water;
    // docs/RENDERING.md#enhanced-water).
    bool enhanced_water = true;
    // OpenBL's: rain drawn as streaks lined up with their motion, lit by the
    // lamps, with splashes and curtains, kept off roofs and out of doors,
    // and lightning flashing in the sky, in place of the maps' rain that
    // follows the player (saved as mat_enhanced_rain;
    // docs/RENDERING.md#enhanced-rain).
    bool enhanced_rain = true;
    // OpenBL's: the view drawn past white and brought into the screen's
    // range by a curve, so lights and glows roll off with their colour kept
    // instead of being clipped (saved as mat_tone_mapping;
    // docs/RENDERING.md#tone-mapping).
    bool tone_mapping = true;
    // OpenBL's: the float view brought to the screen's 256 levels through a
    // fixed noise of at most one level, so that dark skies, fog and the
    // lamps' falloff shade smoothly instead of in bands (saved as
    // mat_smooth_gradients; docs/RENDERING.md#smooth-gradients). It works
    // on the view Tone Mapping draws: without that one the view is drawn
    // at the screen's levels, as the original's, and stays as it is.
    bool smooth_gradients = true;
    // OpenBL's: rain-wet streets and paving mirror the lamps, signs and
    // buildings over them (saved as mat_wet_reflections;
    // docs/RENDERING.md#wet-reflections).
    bool wet_reflections = true;
    // OpenBL's: puddles on flat ground once it is wet, mirroring sharply,
    // the rain's drops ringing them (saved as mat_puddles;
    // docs/RENDERING.md#puddles).
    bool puddles = true;
    // OpenBL's: the lamps near the eye cast the shadows of props (railings,
    // benches, cars) onto the world (saved as mat_lamp_shadows;
    // docs/RENDERING.md#lamp-shadows).
    bool lamp_shadows = true;
    // OpenBL's: props and characters lit at each pixel where the original
    // lights them at each vertex, and a character's light eased from one
    // reading to the next (saved as mat_model_lighting;
    // docs/RENDERING.md#model-lighting).
    bool model_lighting = true;
    // OpenBL's: skin lit through its edge, reddened, with a faint sheen,
    // and eyes that catch the light (saved as mat_skin_shading;
    // docs/RENDERING.md#skin-and-eyes).
    bool skin_shading = true;
    // OpenBL's: the one the player talks to has their head shaded by its
    // key light's own depth map (under the chin, beside the nose, under the
    // hair), their eyes shaded under the lids and their lenses giving light
    // back as glass does (saved as mat_conversation_face;
    // docs/RENDERING.md#the-conversation-face).
    bool conversation_face = true;
    // OpenBL's: characters out in the rain get wet, their skin glistening
    // and their clothes and hair soaking dark, then dry under cover (saved
    // as mat_wet_characters; docs/RENDERING.md#wet-characters).
    bool wet_characters = true;
    // OpenBL's: the light baked into the maps' surfaces filtered by a
    // smoother curve, so shadows' edges lose their steps (saved as
    // mat_smooth_lightmaps; docs/RENDERING.md#smooth-lighting).
    bool smooth_lighting = true;
    // OpenBL's: walls, floors and posters seen close up drawn by a smoother
    // filter, with their textures' own grain finer than their texels (saved
    // as mat_surface_detail; docs/RENDERING.md#surface-detail).
    bool surface_detail = true;
    // OpenBL's: smoke, steam and flames fade out where they meet walls and
    // floors, glows and beams of light likewise, and candle flames turn from
    // one frame into the next (saved as mat_soft_particles;
    // docs/RENDERING.md#soft-particles).
    bool soft_particles = true;
    // OpenBL's: trees, weeds, hanging lanterns and cables move in the wind
    // outdoors (saved as mat_wind; docs/RENDERING.md#wind).
    bool wind = true;
    // OpenBL's: wet feet leave prints on dry floors, and splash in puddles
    // and shallow water (saved as mat_wet_footsteps;
    // docs/RENDERING.md#wet-footsteps).
    bool wet_footsteps = true;
    // OpenBL's: glass with reflections of the view, frosted panes that blur,
    // and cracks where it is hit (saved as mat_realistic_glass;
    // docs/RENDERING.md#realistic-glass).
    bool realistic_glass = true;
    // OpenBL's: the sky and the rain flash with the maps' lightning (part of
    // the enhanced rain; saved as mat_sky_flashes).
    bool sky_flashes = true;
    // OpenBL's: Original look, the Remaster page's first box: while set,
    // none of OpenBL's own visual options above is drawn, whatever each is
    // set to (drawn_settings); they keep their values for when it is cleared
    // (saved as mat_original_look; docs/UI.md#original-look).
    bool original_look = false;
    float gamma = 1.5f;            // 1..3.
    float particles = 1.0f;        // 0.2..1: Min..Normal (particle_scale).
    // Gameplay.
    bool auto_renew_disciplines = false;
    bool damage_floaters = true; // The original's damage_floaters, "1" by default.
    // OpenBL's: in third person a gun aims at what the crosshair covers, not
    // along the eyes' own line (cl_tp_crosshair_aim; docs/CAMERA.md#aiming-in-third-person).
    bool third_person_crosshair_aim = true;
    // OpenBL's: with a gun in hand the third-person view is over the
    // shoulder (cl_tp_shoulder; docs/CAMERA.md#over-the-shoulder), and which
    // one, that swapshoulder changes (cl_tp_shoulder_left; on no page).
    bool shoulder_view = true;
    bool shoulder_left = false;
    // OpenBL's: takecover puts the player at the end of a wall, a gun in hand
    // in third person (cl_tp_cover; docs/scripting/wall_cover.md; nothing
    // with game::kWallCover false).
    bool wall_cover = true;
    // OpenBL's: the empty hands' ring in third person as in first, where by
    // default it shows only when it is needed to aim (cl_tp_ring;
    // docs/UI.md#the-ring-in-third-person).
    bool third_person_ring = false;
    // OpenBL's: rules of the fight beyond the original's, new ones from
    // 2026-12-31 on (sv_alternative_balancing; docs/UI.md#alternative-balancing):
    // enemy vampires use their disciplines (game::NpcPowers).
    bool alternative_balancing = true;

    bool operator==(const Settings&) const = default;
};

// How far the view turns per pixel of mouse motion, in degrees (m_yaw x
// sensitivity), down positive when the mouse is reversed.
inline float degrees_per_pixel(const Settings& s) { return 0.022f * s.sensitivity; }

// The exponent the hardware gamma ramp raises each encoded output value
// to, for the options' Gamma: engine.dll (0x200718d0) hands the material
// system 2.45 - 0.5 x clamp(cl_v_gamma - 1, 0, 3) as the monitor's gamma,
// and shaderapidx9.dll's ramp (0x2a023260) is (i / 255) ^ (that / 2.2): 1
// (unchanged) at the default 1.5, 0.66 (brighter) at 3.
inline float output_gamma(const Settings& s) {
    const float g = 2.45f - 0.5f * std::clamp(s.gamma - 1.0f, 0.0f, 3.0f);
    return g / 2.2f;
}

// OpenBL's own visual options: the Remaster page's boxes, in its order
// (kOwnVisualColumns of them a column; docs/UI.md#options), and what
// Original look turns off together. A new one goes here to get its box and
// to come under the switch.
struct OwnVisualOption {
    bool Settings::* value;
    const char* label;
};
inline constexpr OwnVisualOption kOwnVisualOptions[] = {
    // Light.
    {&Settings::tone_mapping, "Tone Mapping"},
    {&Settings::smooth_gradients, "Smooth Gradients"},
    {&Settings::bloom, "Bloom"},
    {&Settings::light_shafts, "Light Shafts"},
    {&Settings::ambient_occlusion, "Ambient Occlusion"},
    {&Settings::smooth_lighting, "Smooth Lighting"},
    {&Settings::lamp_shadows, "Lamp Shadows"},
    {&Settings::dust_in_light, "Dust in the Light"},
    // Surfaces and characters.
    {&Settings::surface_detail, "Surface Detail"},
    {&Settings::sharp_reflections, "Sharp Reflections"},
    {&Settings::floor_reflections, "Floor Reflections"},
    {&Settings::realistic_glass, "Realistic Glass"},
    {&Settings::model_lighting, "Model Lighting"},
    {&Settings::skin_shading, "Skin and Eyes"},
    {&Settings::conversation_face, "Conversation Face"},
    {&Settings::lasting_blood, "Lasting Blood"},
    {&Settings::soft_particles, "Soft Particles"},
    {&Settings::wind, "Wind"},
    // Water and weather.
    {&Settings::enhanced_water, "Enhanced Water"},
    {&Settings::enhanced_rain, "Enhanced Rain"},
    {&Settings::wet_reflections, "Wet Reflections"},
    {&Settings::puddles, "Puddles"},
    {&Settings::wet_characters, "Wet Characters"},
    {&Settings::wet_footsteps, "Wet Footsteps"},
    {&Settings::sky_flashes, "Sky Flashes"},
};
// The boxes in each of the page's columns: the groups above.
inline constexpr std::size_t kOwnVisualColumns[] = {8, 9, 8};
static_assert(kOwnVisualColumns[0] + kOwnVisualColumns[1] + kOwnVisualColumns[2] == std::size(kOwnVisualOptions));

// The settings a frame is drawn with: these, and with Original look set,
// every one of OpenBL's own visual options off. The display's (the screen,
// the field of view, anti-aliasing, vertical sync) and the sound's are not
// its to change.
inline Settings drawn_settings(Settings s) {
    if (s.original_look) {
        for (const OwnVisualOption& option : kOwnVisualOptions) {
            s.*option.value = false;
        }
    }
    return s;
}

// The samples a pixel the Anti-aliasing choice asks for: 1, 2, 4 or 8.
inline std::uint32_t msaa_samples(const Settings& s) { return 1u << std::clamp(s.antialias, 0, 3); }

// The size the maps' cubemaps are drawn at (render::MaterialSystem::set_cubemap_size); 0: as stored.
inline std::uint32_t cubemap_size(const Settings& s) { return s.sharp_reflections ? 256u : 0u; }

// The Video page's frame rate limits (OpenBL's choices; 0: Unlimited, last).
inline constexpr float kFrameRateLimits[] = {30, 60, 75, 90, 120, 144, 165, 240, 300, 0};

// The least time between frames fps_max asks for, in seconds; 0 for none.
// engine.dll's frame filter (0x2008ba30) holds fps_max to 0.1..1000 and
// lets a frame run only once 1 / that has passed since the last one.
inline double frame_interval(const Settings& s) {
    return s.fps_max > 0.0f ? 1.0 / std::clamp(static_cast<double>(s.fps_max), 0.1, 1000.0) : 0.0;
}

// The geometric detail's LOD scale: engine.dll (0x200a4500) hands
// StudioRender 2 - clamp(cl_v_geometric_detail, 0, 5) / 5, which stretches
// a model's LOD metric past its first switch point (StudioRender.dll
// 0x2c004b50): 1 at High, 2 at Low.
inline float lod_scale(const Settings& s) { return 2.0f - std::clamp(s.geometric_detail, 0.0f, 5.0f) / 5.0f; }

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
    // cfg/default.cfg's (its unbindall, then its binds), and add_own's.
    static Bindings defaults(const vfs::GameFileSystem& files);
    // The command a mod casts the discipline in hand with, in place of the
    // game's vdiscipline_last (its casting hands start from there): what its
    // cfg/config.cfg or cfg/default.cfg binds to the game's casting key,
    // MOUSE2, where its Keyboard page (scripts/kb_act.lst) lists that and
    // not the game's. Empty: none.
    static std::string mod_cast(const vfs::GameFileSystem& files);
    // The keys bound to the game's cast run `cast` (mod_cast's) instead; nothing
    // if it is empty.
    void use_cast(std::string_view cast);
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
    // The keys of OpenBL's own commands, that no file of the game's binds:
    // x swaps the shoulder, and y takes cover (with game::kWallCover),
    // unless the key or the command is bound already. Each if asked. Cover
    // takes q where y is not free, or a mod's cfg/autoexec.cfg or user.cfg,
    // which run at each start, bind it (`files`; null: not looked at).
    void add_own(bool shoulder = true, bool cover = true, const vfs::GameFileSystem* files = nullptr);
    // Settings from when cover was on q (without kCoverKeyMark): from q, or
    // from no key because a mod has q, to add_own's. Another key stays, and
    // so does none where q is free: the player cleared it.
    void move_cover(const vfs::GameFileSystem& files);
    // The keys the mods' cfg/default.cfg gives to commands the game itself
    // has on no key and no Keyboard page (the Unofficial Patch's skip on p),
    // over bindings that came from the game without mods: where the command
    // has no key yet, and its key none of the player's choice: it is free,
    // or still has what the game gives it and the Keyboard page does not
    // list (p's vphysicshand). Returns how many.
    int add_mod_keys(const vfs::GameFileSystem& files);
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
// In every config.cfg written since 2027-01-01: the mods' keys are in it
// (Bindings::add_mod_keys) but for those the player took away.
inline constexpr std::string_view kModKeysMark = "// The mods' own keys are in.";
// In every one written since cover moved from q to y (Bindings::move_cover).
inline constexpr std::string_view kCoverKeyMark = "// Take Cover has its new key.";

// The Keyboard tab's rows: scripts/kb_act.lst's actions, in order, and
// after togglecamera OpenBL's own swapshoulder and takecover, each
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
